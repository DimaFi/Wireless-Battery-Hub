// Wireless Battery Hub - native tray interface, GPL-3.0
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <dbt.h>
#include <hidsdi.h>
#include <algorithm>
#include <mutex>
#include <string>
#include <vector>
#include <cwchar>
#include "devices.h"

namespace {
constexpr UINT kTray = WM_APP + 1, kUpdated = WM_APP + 2;
constexpr UINT_PTR kDebounce = 1;
constexpr DWORD kPollMs = 120000;
constexpr UINT kRefresh = 100, kExit = 101;
HANDLE stopEvent = nullptr, refreshEvent = nullptr, worker = nullptr;
HDEVNOTIFY notification = nullptr;
HWND window = nullptr;
UINT taskbarCreated = 0;
std::mutex resultsMutex;
std::vector<DeviceStatus> pending, visible;
bool hasPending = false;
NOTIFYICONDATAW tray{};
bool trayAdded = false;
std::wstring lastTip;

std::wstring Label(const DeviceStatus& d) {
    std::wstring s = d.name + L": ";
    if (d.percent >= 0 && d.percent <= 100) s += std::to_wstring(d.percent) + L"%";
    else if (!d.levelText.empty()) s += d.levelText;
    else s += L"unknown";
    if (d.charging) s += L" (charging)";
    if (d.asleep) s += L" (sleeping; last reading)";
    return s;
}
std::wstring Tooltip() {
    std::wstring text = L"Wireless Battery Hub";
    for (const auto& d : visible) {
        if (!d.connected) continue;
        const auto line = Label(d);
        if (text.size() + 1 + line.size() >= ARRAYSIZE(tray.szTip)) {
            if (text.size() + 4 < ARRAYSIZE(tray.szTip)) text += L"\n...";
            break;
        }
        text += L"\n" + line;
    }
    if (visible.empty()) text += L"\nNo supported devices";
    return text;
}
void UpdateTray(bool force = false) {
    auto tip = Tooltip();
    if (!force && trayAdded && tip == lastTip) return;
    std::wmemset(tray.szTip, 0, ARRAYSIZE(tray.szTip));
    std::wmemcpy(tray.szTip, tip.c_str(), std::min(tip.size(), size_t(ARRAYSIZE(tray.szTip) - 1)));
    trayAdded = Shell_NotifyIconW(trayAdded ? NIM_MODIFY : NIM_ADD, &tray) != FALSE;
    if (trayAdded) lastTip = std::move(tip);
}
void MergeResults() {
    std::vector<DeviceStatus> next;
    {
        std::lock_guard<std::mutex> lock(resultsMutex);
        if (!hasPending) return;
        next.swap(pending);
        hasPending = false;
    }
    for (auto& d : next) {
        if (!d.connected || !d.asleep || d.percent >= 0) continue;
        const auto old = std::find_if(visible.begin(), visible.end(),
            [&](const DeviceStatus& v){ return v.key == d.key && v.connected; });
        if (old != visible.end()) d.percent = old->percent;
    }
    next.erase(std::remove_if(next.begin(), next.end(),
        [](const DeviceStatus& d){ return !d.connected; }), next.end());
    visible.swap(next);
    UpdateTray();
}
DWORD WINAPI PollWorker(void*) {
    HANDLE events[]{stopEvent, refreshEvent};
    while (WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0) {
        try {
            auto result = PollAllDevices();
            if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) break;
            { std::lock_guard<std::mutex> lock(resultsMutex); pending.swap(result); hasPending = true; }
            PostMessageW(window, kUpdated, 0, 0);
        } catch (...) {
            // Keep the last reading if the hardware backend fails.
        }
        const DWORD wait = WaitForMultipleObjects(2, events, FALSE, kPollMs);
        if (wait != WAIT_TIMEOUT && wait != WAIT_OBJECT_0 + 1) break;
    }
    return 0;
}
void ShowMenu(HWND h) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (visible.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"No supported devices");
    for (const auto& d : visible) {
        const auto line = Label(d);
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, line.c_str());
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kRefresh, L"Refresh now");
    AppendMenuW(menu, MF_STRING, kExit, L"Exit");
    POINT point{};
    GetCursorPos(&point);
    SetForegroundWindow(h);
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                        point.x, point.y, 0, h, nullptr);
    DestroyMenu(menu);
    PostMessageW(h, WM_NULL, 0, 0);
    if (command == kRefresh) SetEvent(refreshEvent);
    if (command == kExit) DestroyWindow(h);
}
LRESULT CALLBACK WindowProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == taskbarCreated && taskbarCreated != 0) {
        trayAdded = false; UpdateTray(true); return 0;
    }
    switch (msg) {
        case kTray:
            if (l == WM_RBUTTONUP || l == WM_LBUTTONUP) ShowMenu(h);
            return 0;
        case kUpdated: MergeResults(); return 0;
        case WM_DEVICECHANGE:
            if (w == DBT_DEVICEARRIVAL || w == DBT_DEVICEREMOVECOMPLETE ||
                w == DBT_DEVNODES_CHANGED) SetTimer(h, kDebounce, 2500, nullptr);
            return TRUE;
        case WM_POWERBROADCAST:
            if (w == PBT_APMRESUMEAUTOMATIC) SetTimer(h, kDebounce, 5000, nullptr);
            return TRUE;
        case WM_TIMER:
            if (w == kDebounce) { KillTimer(h, kDebounce); SetEvent(refreshEvent); }
            return 0;
        case WM_DESTROY:
            KillTimer(h, kDebounce);
            if (notification) UnregisterDeviceNotification(notification);
            SetEvent(stopEvent);
            if (trayAdded) Shell_NotifyIconW(NIM_DELETE, &tray);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    HANDLE singleton = CreateMutexW(nullptr, FALSE, L"Local\\WirelessBatteryHub");
    if (!singleton) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(singleton); return 0; }
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    refreshEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!stopEvent || !refreshEvent) {
        if (stopEvent) CloseHandle(stopEvent);
        if (refreshEvent) CloseHandle(refreshEvent);
        CloseHandle(singleton); return 1;
    }
    WNDCLASSW cls{};
    cls.hInstance = instance; cls.lpfnWndProc = WindowProc;
    cls.lpszClassName = L"WirelessBatteryHubWindow";
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (RegisterClassW(&cls)) {
        window = CreateWindowExW(0, cls.lpszClassName, L"Wireless Battery Hub",
            WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    }
    if (!window) { CloseHandle(refreshEvent); CloseHandle(stopEvent); CloseHandle(singleton); return 1; }
    DEV_BROADCAST_DEVICEINTERFACE_W filter{};
    filter.dbcc_size = sizeof(filter); filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    HidD_GetHidGuid(&filter.dbcc_classguid);
    notification = RegisterDeviceNotificationW(window, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
    tray.cbSize = sizeof(tray); tray.hWnd = window; tray.uID = 1;
    tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    tray.uCallbackMessage = kTray; tray.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    UpdateTray(true);
    worker = CreateThread(nullptr, 0, PollWorker, nullptr, 0, nullptr);
    if (!worker) { DestroyWindow(window); }
    else {
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message); DispatchMessageW(&message);
        }
        SetEvent(stopEvent);
        WaitForSingleObject(worker, INFINITE);
        CloseHandle(worker);
    }
    CloseHandle(refreshEvent); CloseHandle(stopEvent); CloseHandle(singleton);
    return worker ? 0 : 1;
}
