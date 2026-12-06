// Windows HID backend. Modified for Wireless Battery Hub, 2026-12-06.
#ifdef _WIN32

#include "hid.h"
#include "core/win_handle.h"

#include <setupapi.h>
#include <winioctl.h>
#include <hidclass.h>
#include <objbase.h>
#include <initguid.h>
#include <devpkey.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwctype>

namespace {
thread_local HANDLE stopEvent = nullptr;

struct DeviceInfoList {
    HDEVINFO value;
    ~DeviceInfoList() { if (value != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(value); }
};

struct PreparsedData {
    PHIDP_PREPARSED_DATA value = nullptr;
    ~PreparsedData() { if (value) HidD_FreePreparsedData(value); }
};

bool HasBatteryCaps(const HidColl& c, PHIDP_PREPARSED_DATA pp) {
    for (auto type : {HidP_Feature, HidP_Input}) {
        USHORT count = type == HidP_Feature ? c.caps.NumberFeatureValueCaps : c.caps.NumberInputValueCaps;
        if (!count) continue;
        std::vector<HIDP_VALUE_CAPS> caps(count);
        if (HidP_GetValueCaps(type, caps.data(), &count, pp) != HIDP_STATUS_SUCCESS) continue;
        for (USHORT i = 0; i < count; ++i) {
            const auto& v = caps[i];
            const USHORT usage = v.UsagePage == 0x06 ? 0x20 : 0x65;
            if ((v.UsagePage == 0x06 || v.UsagePage == 0x85) &&
                (v.IsRange ? v.Range.UsageMin <= usage && usage <= v.Range.UsageMax : v.NotRange.Usage == usage))
                return true;
        }
    }
    return false;
}

bool FinishIo(HANDLE dev, OVERLAPPED& ov, DWORD& bytes, int timeout, bool preserveCompleted = false) {
    HANDLE events[]{ov.hEvent, stopEvent};
    DWORD wait = WaitForMultipleObjects(stopEvent ? 2 : 1, events, FALSE, static_cast<DWORD>(std::max(timeout, 0)));
    if (wait == WAIT_OBJECT_0) return GetOverlappedResult(dev, &ov, &bytes, FALSE) != FALSE;
    CancelIoEx(dev, &ov);
    const bool completed = GetOverlappedResult(dev, &ov, &bytes, TRUE) != FALSE;
    return preserveCompleted && wait == WAIT_TIMEOUT && completed && !HidStopping();
}
}

void SetHidStopEvent(HANDLE stop) { stopEvent = stop; }
bool HidStopping() { return stopEvent && WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0; }

bool EnumHid(std::vector<HidColl>& out) {
    GUID hidGuid;
    HidD_GetHidGuid(&hidGuid);
    DeviceInfoList list{SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE)};
    const auto di = list.value;
    if (di == INVALID_HANDLE_VALUE) return false;
    std::vector<HidColl> next;
    for (DWORD i = 0; !HidStopping(); ++i) {
        SP_DEVICE_INTERFACE_DATA ifd{sizeof(ifd)};
        if (!SetupDiEnumDeviceInterfaces(di, nullptr, &hidGuid, i, &ifd)) {
            if (GetLastError() != ERROR_NO_MORE_ITEMS) return false;
            out.swap(next);
            return true;
        }
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(di, &ifd, nullptr, 0, &need, nullptr);
        if (!need) continue;
        std::vector<BYTE> buf(need);
        auto det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        SP_DEVINFO_DATA dd{sizeof(dd)};
        if (!SetupDiGetDeviceInterfaceDetailW(di, &ifd, det, need, nullptr, &dd)) continue;
        HidColl c;
        c.path = det->DevicePath;
        const auto old = std::find_if(out.begin(), out.end(), [&](const HidColl& item) { return item.path == c.path; });
        if (old != out.end()) {
            next.push_back(*old);
            continue;
        }
        WinHandle h(CreateFileW(c.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        if (!h) continue;
        HIDD_ATTRIBUTES a{sizeof(a)};
        PreparsedData pp;
        if (!HidD_GetAttributes(h.get(), &a) || !HidD_GetPreparsedData(h.get(), &pp.value) ||
            HidP_GetCaps(pp.value, &c.caps) != HIDP_STATUS_SUCCESS) continue;
        c.vid = a.VendorID;
        c.pid = a.ProductID;
        c.standardBattery = HasBatteryCaps(c, pp.value);
        for (bool manufacturer : {false, true}) {
            wchar_t name[128]{};
            const auto getString = manufacturer ? HidD_GetManufacturerString : HidD_GetProductString;
            if (!getString(h.get(), name, sizeof(name) - sizeof(wchar_t))) continue;
            auto& target = manufacturer ? c.manufacturer : c.product;
            target = name;
            while (!target.empty() && iswspace(target.back())) target.pop_back();
        }
        std::wstring lower = c.path;
        for (auto& ch : lower) ch = towlower(ch);
        const size_t mi = lower.find(L"&mi_");
        if (mi != std::wstring::npos) c.iface = static_cast<int>(wcstol(lower.c_str() + mi + 4, nullptr, 16));
        GUID container{};
        DEVPROPTYPE type = 0;
        wchar_t id[40]{};
        if (SetupDiGetDevicePropertyW(di, &dd, &DEVPKEY_Device_ContainerId, &type,
                                      reinterpret_cast<PBYTE>(&container), sizeof(container), nullptr, 0) &&
            type == DEVPROP_TYPE_GUID && StringFromGUID2(container, id, ARRAYSIZE(id)) &&
            wcscmp(id, L"{00000000-0000-0000-FFFF-FFFFFFFFFFFF}") != 0 &&
            wcscmp(id, L"{00000000-0000-0000-0000-000000000000}") != 0) {
            c.physical = id;
        } else {
            const auto col = lower.find(L"&col");
            if (col != std::wstring::npos) lower.erase(col, 6);
            c.physical = std::move(lower);
        }
        next.push_back(std::move(c));
    }
    return false;
}

// ---- HidDev -----------------------------------------------------------------------------------

bool HidDev::Open(const HidColl& c) {
    Close();
    if (HidStopping()) return false;
    c_ = c;
    h_ = CreateFileW(c.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                     FILE_FLAG_OVERLAPPED, nullptr);
    overlapped_ = true;
    return ok();
}

bool HidDev::OpenReadOnly(const HidColl& c) {
    Close();
    if (HidStopping()) return false;
    c_ = c;
    h_ = CreateFileW(c.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    overlapped_ = true;
    return ok();
}

bool HidDev::OpenFeatureOnly(const HidColl& c) {
    Close();
    if (HidStopping()) return false;
    c_ = c;
    h_ = CreateFileW(c.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    overlapped_ = false;
    return ok();
}

void HidDev::Close() {
    if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
    h_ = INVALID_HANDLE_VALUE;
}

bool HidDev::Write(const std::vector<BYTE>& data, int timeoutMs) {
    if (HidStopping() || !ok() || !overlapped_ || !c_.outLen() || data.empty()) return false;
    std::vector<BYTE> buf(c_.outLen(), 0);
    memcpy(buf.data(), data.data(), std::min(buf.size(), data.size()));
    OVERLAPPED ov{};
    WinHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event) return false;
    ov.hEvent = event.get();
    DWORD n = 0;
    const bool immediate = WriteFile(h_, buf.data(), (DWORD)buf.size(), nullptr, &ov) != FALSE;
    const bool done = immediate ? GetOverlappedResult(h_, &ov, &n, FALSE) != FALSE :
                      GetLastError() == ERROR_IO_PENDING && FinishIo(h_, ov, n, timeoutMs);
    return done && n == buf.size();
}

int HidDev::Read(std::vector<BYTE>& buf, int timeoutMs) {
    if (HidStopping() || !ok() || !overlapped_ || !c_.inLen()) return -1;
    std::vector<BYTE> tmp(c_.inLen(), 0);
    OVERLAPPED ov{};
    WinHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event) return -1;
    ov.hEvent = event.get();
    DWORD got = 0;
    const bool immediate = ReadFile(h_, tmp.data(), (DWORD)tmp.size(), nullptr, &ov) != FALSE;
    const bool done = immediate ? GetOverlappedResult(h_, &ov, &got, FALSE) != FALSE :
                      GetLastError() == ERROR_IO_PENDING && FinishIo(h_, ov, got, timeoutMs, true);
    if (!done || !got || got > tmp.size()) return -1;
    size_t off = tmp[0] == 0 ? 1 : 0;  // hidapi semantics: drop the "no report ID" byte
    buf.assign(tmp.begin() + off, tmp.begin() + got);
    return (int)buf.size();
}

int HidDev::SetOutputAndRead(const std::vector<BYTE>& data, std::vector<BYTE>& buf, int timeoutMs) {
    if (HidStopping() || !ok() || !overlapped_ || !c_.inLen() || !c_.outLen() || data.empty()) return -1;
    std::vector<BYTE> out(c_.outLen(), 0);
    memcpy(out.data(), data.data(), std::min(out.size(), data.size()));
    std::vector<BYTE> tmp(c_.inLen(), 0);
    OVERLAPPED ov{};
    WinHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event) return -1;
    ov.hEvent = event.get();
    DWORD got = 0;
    const bool immediate = ReadFile(h_, tmp.data(), (DWORD)tmp.size(), nullptr, &ov) != FALSE;
    if (!immediate && GetLastError() != ERROR_IO_PENDING) return -1;
    const bool sent = !HidStopping() && HidD_SetOutputReport(h_, out.data(), (ULONG)out.size());
    const bool done = immediate ? GetOverlappedResult(h_, &ov, &got, FALSE) != FALSE :
                      FinishIo(h_, ov, got, sent ? timeoutMs : 0, sent);
    if (!sent || !done || !got || got > tmp.size()) return -1;
    size_t off = tmp[0] == 0 ? 1 : 0;
    buf.assign(tmp.begin() + off, tmp.begin() + got);
    return (int)buf.size();
}

void HidDev::Flush() {
    if (ok() && !HidStopping()) HidD_FlushQueue(h_);
}

bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    if (HidStopping() || !ok() || !c_.featLen() || data.empty()) return false;
    std::vector<BYTE> buf(c_.featLen(), 0);
    memcpy(buf.data(), data.data(), std::min(buf.size(), data.size()));
    return HidD_SetFeature(h_, buf.data(), (ULONG)buf.size()) != FALSE;
}

bool HidDev::GetFeature(BYTE reportId, std::vector<BYTE>& out) {
    if (HidStopping() || !ok() || !c_.featLen()) return false;
    out.assign(c_.featLen(), 0);
    out[0] = reportId;
    return HidD_GetFeature(h_, out.data(), (ULONG)out.size()) != FALSE;
}

bool HidDev::GetInputReport(BYTE reportId, std::vector<BYTE>& out) {
    if (HidStopping() || !ok() || !c_.inLen()) return false;
    out.assign(c_.inLen(), 0);
    out[0] = reportId;
    return HidD_GetInputReport(h_, out.data(), (ULONG)out.size()) != FALSE;
}

bool HidDev::GetFeatureByte(BYTE reportId, BYTE& value) {
    if (HidStopping() || !ok() || !overlapped_ || !reportId || c_.featLen() < 2) return false;
    BYTE report[] = {reportId, 0xff};
    OVERLAPPED ov{};
    WinHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event) return false;
    ov.hEvent = event.get();
    DWORD received = 0;
    BOOL done = DeviceIoControl(h_, IOCTL_HID_GET_FEATURE, report, sizeof(report),
                                report, sizeof(report), &received, &ov);
    if (!done && GetLastError() == ERROR_IO_PENDING) done = FinishIo(h_, ov, received, 200);
    if (!done || received != sizeof(report) || report[0] != reportId) return false;
    value = report[1];
    return true;
}

// ---- helpers ----------------------------------------------------------------------------------

std::wstring HidProduct(const HidColl& c) {
    return c.product;
}

std::wstring HidLiveProduct(const HidColl& c) {
    if (HidStopping()) return {};
    WinHandle h(CreateFileW(c.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
    wchar_t name[128]{};
    if (!h || !HidD_GetProductString(h.get(), name, sizeof(name) - sizeof(wchar_t))) return {};
    return name;
}

std::wstring Hex4(USHORT v) {
    wchar_t b[8];
    swprintf(b, 8, L"%04X", v);
    return b;
}

int Clamp100(int v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }

int MapTo100(int v, int lo, int hi) {
    if (hi <= lo) return Clamp100(v);
    return Clamp100((v - lo) * 100 / (hi - lo));
}

int Interpolate(int mv, const int* mvTable, const int* pctTable, int n) {
    if (mv >= mvTable[0]) return pctTable[0];
    for (int i = 1; i < n; i++) {
        if (mv >= mvTable[i]) {
            int span = mvTable[i - 1] - mvTable[i];
            return pctTable[i] + (pctTable[i - 1] - pctTable[i]) * (mv - mvTable[i]) / (span ? span : 1);
        }
    }
    return pctTable[n - 1];
}

DeviceKind GuessKind(const std::wstring& name) {
    std::wstring n = name;
    for (auto& ch : n) ch = towlower(ch);
    auto has = [&](const wchar_t* s) { return n.find(s) != std::wstring::npos; };
    if (has(L"mouse") || has(L"mice") || has(L"trackball")) return DeviceKind::Mouse;
    if (has(L"keyboard") || has(L"keys")) return DeviceKind::Keyboard;
    if (has(L"controller") || has(L"gamepad") || has(L"xbox") || has(L"dualsense") || has(L"dualshock") || has(L"joy-con"))
        return DeviceKind::Gamepad;
    if (has(L"head") || has(L"buds") || has(L"pods") || has(L"ear") || has(L"wh-") || has(L"wf-") || has(L"audio") ||
        has(L"speaker") || has(L"arctis") || has(L"cloud") || has(L"void") || has(L"virtuoso"))
        return DeviceKind::Headset;
    return DeviceKind::Other;
}

DeviceKind KindFromCollections(const std::vector<HidColl>& all, USHORT vid, USHORT pid) {
    bool mouse = false, pad = false, kbd = false;
    for (const auto& c : all) {
        if (c.vid != vid || c.pid != pid || c.page() != 0x01) continue;
        mouse |= c.usage() == 0x02;
        pad |= c.usage() == 0x04 || c.usage() == 0x05;
        kbd |= c.usage() == 0x06;
    }
    if (mouse) return DeviceKind::Mouse;
    if (pad) return DeviceKind::Gamepad;
    if (kbd) return DeviceKind::Keyboard;
    return DeviceKind::Other;
}

#endif  // _WIN32
