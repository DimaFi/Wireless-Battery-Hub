#include "tray.h"
#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>

namespace tray {
namespace {
constexpr wchar_t WidgetClass[] = L"WirelessBatteryHubWidget";
HWND foregroundOwner = nullptr; // One tray instance on the UI thread.
bool placementQueued = false;

void CALLBACK WindowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (event == EVENT_OBJECT_LOCATIONCHANGE && (object != OBJID_WINDOW || child != CHILDID_SELF ||
        !window || window != GetForegroundWindow())) return;
    if (foregroundOwner && !placementQueued)
        placementQueued = PostMessageW(foregroundOwner, Tray::Place, 0, 0) != FALSE;
}

template <std::size_t N>
void CopyText(wchar_t (&target)[N], const std::wstring& text) {
    const auto count = std::min(N - 1, text.size());
    std::copy_n(text.begin(), count, target);
    target[count] = 0;
    if (count && target[count - 1] >= 0xD800 && target[count - 1] <= 0xDBFF) target[count - 1] = 0;
}

HICON MakeIcon(const std::wstring& digits, COLORREF color, UINT dpi) {
    const int size = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
    const int px = size > 0 ? size : 16;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return nullptr;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = px;
    info.bmiHeader.biHeight = -px;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP image = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HBITMAP mask = CreateBitmap(px, px, 1, 1, nullptr);
    HICON icon = nullptr;
    if (image && mask && bits) {
        auto* pixel = static_cast<DWORD*>(bits);
        std::fill_n(pixel, px * px, 0u);
        const auto old = SelectObject(dc, image);
        const auto previousPen = SelectObject(dc, GetStockObject(NULL_PEN));
        HBRUSH bg = CreateSolidBrush(color);
        const auto previousBrush = SelectObject(dc, bg);
        RoundRect(dc, 0, 0, px, px, std::max(3, px / 4), std::max(3, px / 4));
        SelectObject(dc, previousBrush);
        SelectObject(dc, previousPen);
        DeleteObject(bg);
        if (digits.empty()) {
            ui::DrawGlyph(dc, {1, 1, px - 1, px - 1}, DeviceKind::Other, RGB(255, 255, 255));
        } else {
            HFONT font = CreateFontW(-px * 8 / 10, digits.size() >= 3 ? std::max(3, px / 4) : 0,
                                     0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                                     NONANTIALIASED_QUALITY, 0, L"Segoe UI");
            const auto prior = SelectObject(dc, font);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));
            RECT rect{0, 0, px, px};
            DrawTextW(dc, digits.c_str(), static_cast<int>(digits.size()), &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, prior);
            DeleteObject(font);
        }
        GdiFlush();
        for (int i = 0; i < px * px; ++i) if (pixel[i] & 0x00FFFFFFu) pixel[i] |= 0xFF000000u;
        SelectObject(dc, old);
        ICONINFO ii{TRUE, 0, 0, mask, image};
        icon = CreateIconIndirect(&ii);
    }
    if (image) DeleteObject(image);
    if (mask) DeleteObject(mask);
    DeleteDC(dc);
    return icon;
}

NOTIFYICONDATAW Data(HWND owner, UINT id) {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = owner;
    data.uID = id;
    return data;
}

BOOL CALLBACK AddMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM context) {
    auto& out = *reinterpret_cast<std::vector<MonitorChoice>*>(context);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    DISPLAY_DEVICEW device{sizeof(device)};
    std::wstring id = info.szDevice;
    std::wstring name = info.szDevice;
    if (EnumDisplayDevicesW(info.szDevice, 0, &device, EDD_GET_DEVICE_INTERFACE_NAME)) {
        if (*device.DeviceID) id = device.DeviceID;
        if (*device.DeviceString) name = std::wstring(device.DeviceString) + L" (" + name + L")";
    }
    out.push_back({std::move(id), std::move(name), monitor});
    return TRUE;
}

bool FullscreenOn(HMONITOR monitor) {
    const auto foreground = GetForegroundWindow();
    if (!foreground || foreground == GetDesktopWindow() || foreground == GetShellWindow() ||
        MonitorFromWindow(foreground, MONITOR_DEFAULTTONULL) != monitor) return false;
    wchar_t kind[48]{};
    GetClassNameW(foreground, kind, ARRAYSIZE(kind));
    if (wcscmp(kind, L"Shell_TrayWnd") == 0 || wcscmp(kind, L"Shell_SecondaryTrayWnd") == 0 ||
        wcscmp(kind, L"Progman") == 0 || wcscmp(kind, L"WorkerW") == 0) return false;
    MONITORINFO info{sizeof(info)};
    RECT rect{};
    if (!GetMonitorInfoW(monitor, &info)) return false;
    if (FAILED(DwmGetWindowAttribute(foreground, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))) &&
        !GetWindowRect(foreground, &rect)) return false;
    return rect.left <= info.rcMonitor.left && rect.top <= info.rcMonitor.top &&
           rect.right >= info.rcMonitor.right && rect.bottom >= info.rcMonitor.bottom;
}

void Fill(HDC dc, const RECT& rect, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}
}

std::vector<MonitorChoice> Monitors(bool ru) {
    std::vector<MonitorChoice> monitors;
    EnumDisplayMonitors(nullptr, nullptr, AddMonitor, reinterpret_cast<LPARAM>(&monitors));
    monitors.insert(monitors.begin(), {L"", ui::Tr(ru, L"Primary display", L"Основной монитор"), MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY)});
    return monitors;
}

void Tray::Attach(HWND owner) { owner_ = owner; }

void Tray::UpdateIcon(Icon& icon, const std::wstring& tip, const std::wstring& digits, COLORREF color) {
    const auto dpi = GetDpiForSystem();
    const bool iconChanged = !icon.image || icon.color != color || icon.digits != digits || icon.dpi != dpi;
    if (icon.added && icon.tip == tip && !iconChanged) return;
    if (iconChanged) {
        if (const auto next = MakeIcon(digits, color, dpi)) {
            if (icon.image) DestroyIcon(icon.image);
            icon.image = next;
            icon.color = color;
            icon.digits = digits;
            icon.dpi = dpi;
        }
    }
    auto data = Data(owner_, icon.id);
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = Click;
    data.hIcon = icon.image ? icon.image : LoadIconW(nullptr, IDI_APPLICATION);
    CopyText(data.szTip, tip);
    icon.tip = tip;
    if (icon.added && Shell_NotifyIconW(NIM_MODIFY, &data)) return;
    icon.added = Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
    if (icon.added) {
        data.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &data);
    }
}

void Tray::RemoveIcon(Icon& icon) const {
    if (icon.added) {
        auto data = Data(owner_, icon.id);
        Shell_NotifyIconW(NIM_DELETE, &data);
    }
    if (icon.image) DestroyIcon(icon.image);
    icon.added = false;
    icon.image = nullptr;
}

void Tray::Apply(const std::vector<Reading>& visible, const Preferences& prefs, bool ru) {
    const auto nextPalette = ui::Colors(prefs.theme);
    const bool changed = !SameReadings(rows_, visible) || ru_ != ru || monitor_ != prefs.monitor ||
                         palette_.background != nextPalette.background || palette_.text != nextPalette.text ||
                         palette_.highContrast != nextPalette.highContrast;
    rows_ = visible;
    palette_ = nextPalette;
    monitor_ = prefs.monitor;
    ru_ = ru;
    std::wstring tip = L"Wireless Battery Hub";
    for (const auto& r : rows_) {
        const auto line = ui::Describe(r, ru_);
        if (tip.size() + 1 + line.size() >= 128) {
            tip += L"\n…";
            break;
        }
        tip += L"\n" + line;
    }
    if (rows_.empty()) tip += ui::Tr(ru_, L"\nNo supported devices", L"\nНет поддерживаемых устройств");
    UpdateIcon(summary_, tip, L"", RGB(38, 89, 143));

    for (auto it = icons_.begin(); it != icons_.end();) {
        const bool present = prefs.display == Display::Devices && std::any_of(rows_.begin(), rows_.end(),
            [&](const Reading& r) { return r.device.key == it->first; });
        if (present) ++it;
        else {
            RemoveIcon(it->second);
            it = icons_.erase(it);
        }
    }
    if (prefs.display == Display::Devices) {
        for (const auto& r : rows_) {
            const auto& d = r.device;
            auto& icon = icons_[d.key];
            if (!icon.id) {
                if (nextId_ > 0xFFFF) nextId_ = 2;
                while (std::any_of(icons_.begin(), icons_.end(), [&](const auto& pair) { return pair.second.id == nextId_; })) ++nextId_;
                icon.id = nextId_++;
            }
            const auto digits = !d.levelText.empty() ? L"~" : d.percent < 0 ? L"–" : std::to_wstring(d.percent);
            const COLORREF color = r.stale || r.availability != Availability::Current ? RGB(74, 84, 99) :
                                   d.charging ? RGB(30, 94, 160) :
                                   d.percent >= 0 && d.percent <= 20 ? RGB(162, 46, 49) : RGB(20, 107, 71);
            UpdateIcon(icon, ui::Describe(r, ru_), digits, color);
        }
    }
    const bool want = prefs.display == Display::Widget && !rows_.empty();
    const bool modeChanged = want != widgetWanted_;
    widgetWanted_ = want;
    EnableWidget(want);
    if (widget_ && (changed || modeChanged)) {
        Reposition();
        InvalidateRect(widget_, nullptr, FALSE);
    }
}

void Tray::Restore() {
    summary_.added = false;
    UpdateIcon(summary_, summary_.tip, summary_.digits, summary_.color);
    for (auto& [key, icon] : icons_) {
        icon.added = false;
        UpdateIcon(icon, icon.tip, icon.digits, icon.color);
    }
    Reposition();
}

void Tray::Alert(const std::wstring& title, const std::wstring& body) const {
    if (!summary_.added) return;
    auto data = Data(owner_, Summary);
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_WARNING | NIIF_RESPECT_QUIET_TIME | NIIF_NOSOUND;
    CopyText(data.szInfoTitle, title);
    CopyText(data.szInfo, body);
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

POINT Tray::Anchor(UINT id) const {
    NOTIFYICONIDENTIFIER ident{sizeof(ident), owner_, id, {}};
    RECT rect{};
    if (SUCCEEDED(Shell_NotifyIconGetRect(&ident, &rect))) return {rect.left, rect.top};
    POINT point{};
    GetCursorPos(&point);
    return point;
}

void Tray::EnableWidget(bool enable) {
    if (!enable) {
        foregroundOwner = nullptr;
        placementQueued = false;
        if (foreground_) UnhookWinEvent(foreground_);
        if (location_) UnhookWinEvent(location_);
        foreground_ = nullptr;
        location_ = nullptr;
        if (widget_) DestroyWindow(widget_);
        widget_ = nullptr;
        return;
    }
    if (widget_) return;
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpszClassName = WidgetClass;
    cls.lpfnWndProc = WidgetProc;
    cls.hCursor = LoadCursorW(nullptr, IDC_HAND);
    RegisterClassW(&cls);
    widget_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, WidgetClass,
                             L"Wireless Battery Hub", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, this);
    if (widget_) {
        foregroundOwner = owner_;
        foreground_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WindowEvent, 0, 0,
                                      WINEVENT_OUTOFCONTEXT);
        location_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, WindowEvent, 0, 0,
                                    WINEVENT_OUTOFCONTEXT);
    }
}

void Tray::Reposition() {
    placementQueued = false;
    if (!widget_) return;
    const auto monitors = Monitors(ru_);
    const auto requested = std::find_if(monitors.begin(), monitors.end(), [&](const MonitorChoice& m) { return m.id == monitor_; });
    const auto monitor = requested == monitors.end() ? monitors.front().handle : requested->handle;
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info) || FullscreenOn(monitor)) {
        ShowWindow(widget_, SW_HIDE);
        return;
    }
    const auto work = info.rcWork;
    // Move to the destination first so Win32 reports the destination's DPI.
    if (MonitorFromWindow(widget_, MONITOR_DEFAULTTONEAREST) != monitor)
        SetWindowPos(widget_, nullptr, work.left + 10, work.top + 10, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    const auto dpi = GetDpiForWindow(widget_);
    const int margin = ui::Scale(8, dpi), cell = ui::Scale(77, dpi);
    const int maxCells = std::max(1, std::min(6, static_cast<int>((work.right - work.left - margin * 2) / cell)));
    const int cells = std::min(maxCells, static_cast<int>(rows_.size()));
    const int width = cells * cell + (rows_.size() > static_cast<std::size_t>(cells) ? ui::Scale(36, dpi) : 0);
    const int height = ui::Scale(37, dpi);
    const bool taskbarTop = work.top > info.rcMonitor.top && work.bottom == info.rcMonitor.bottom;
    const bool taskbarLeft = work.left > info.rcMonitor.left && work.right == info.rcMonitor.right;
    const int x = taskbarLeft ? work.left + margin : std::max<long>(work.left, work.right - margin - width);
    const int y = taskbarTop ? work.top + margin : std::max<long>(work.top, work.bottom - margin - height);
    SetWindowPos(widget_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Tray::DrawWidget() {
    PAINTSTRUCT paint{};
    auto dc = BeginPaint(widget_, &paint);
    RECT rect{};
    GetClientRect(widget_, &rect);
    Fill(dc, rect, palette_.border);
    InflateRect(&rect, -1, -1);
    Fill(dc, rect, palette_.surface);
    const auto dpi = GetDpiForWindow(widget_);
    const int cell = ui::Scale(77, dpi);
    const int count = std::min(static_cast<int>(rows_.size()), (static_cast<int>(rect.right) + 1) / cell);
    HFONT font = CreateFontW(-ui::Scale(14, dpi), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    const auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < count; ++i) {
        const int x = i * cell;
        const auto& r = rows_[i];
        ui::DrawGlyph(dc, {x + ui::Scale(5, dpi), rect.top, x + ui::Scale(24, dpi), rect.bottom}, r.device.kind, palette_.muted);
        RECT label{x + ui::Scale(27, dpi), rect.top, x + cell - ui::Scale(3, dpi), rect.bottom};
        const auto text = r.device.levelText.empty() ? ui::Level(r, ru_) : L"~";
        SetTextColor(dc, ui::LevelColor(r, palette_));
        DrawTextW(dc, text.c_str(), -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    if (count < static_cast<int>(rows_.size())) {
        RECT more{count * cell - 1, rect.top, rect.right, rect.bottom};
        SetTextColor(dc, palette_.muted);
        const auto text = L"+" + std::to_wstring(rows_.size() - count);
        DrawTextW(dc, text.c_str(), -1, &more, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(dc, old);
    DeleteObject(font);
    EndPaint(widget_, &paint);
}

LRESULT CALLBACK Tray::WidgetProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<Tray*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<Tray*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return TRUE;
    }
    if (!self) return DefWindowProcW(hwnd, msg, w, l);
    switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_LBUTTONUP:
            PostMessageW(self->owner_, Click, 0, MAKELPARAM(NIN_SELECT, Summary));
            return 0;
        case WM_CONTEXTMENU:
            PostMessageW(self->owner_, Click, l, MAKELPARAM(WM_CONTEXTMENU, Summary));
            return 0;
        case WM_DPICHANGED:
            PostMessageW(self->owner_, Place, 0, 0);
            return 0;
        case WM_PAINT:
            if (self->widget_) { self->DrawWidget(); return 0; }
            break;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

void Tray::Close() {
    EnableWidget(false);
    RemoveIcon(summary_);
    for (auto& [key, icon] : icons_) RemoveIcon(icon);
    icons_.clear();
}
}
