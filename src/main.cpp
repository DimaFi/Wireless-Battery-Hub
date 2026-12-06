// Wireless Battery Hub - native Win32 entry point, GPL-3.0
#include "core/win_handle.h"
#include "hid.h"
#include "monitoring/monitor.h"
#include "notifications/notifications.h"
#include "settings/settings.h"
#include "tray/tray.h"
#include "ui/ui.h"
#include <dbt.h>
#include <windowsx.h>
#include <algorithm>
#include <tuple>

namespace {
constexpr wchar_t WindowClass[] = L"WirelessBatteryHubWindow";
constexpr wchar_t AppName[] = L"Wireless Battery Hub";
constexpr UINT OpenWindow = WM_APP + 4, QuitWindow = WM_APP + 5;
constexpr UINT_PTR TopologyTimer = 1, ResumeTimer = 2, TrayRetry = 3;
enum Command : UINT {
    Open = 200, Refresh, Exit, AutoStart, Notify, RenameDevice, HideDevice, MoveUp, MoveDown,
    Interval = 240, Threshold = 260, LanguageMode = 280, ThemeMode = 290, DisplayMode = 300,
    MonitorChoice = 340, RestoreHidden = 1000
};
constexpr int Intervals[]{30, 60, 120, 300, 600, 900, 1800};
constexpr int Thresholds[]{5, 10, 15, 20, 25, 30, 40, 50};

template<class T>
void Choice(HMENU menu, UINT id, const wchar_t* name, T value, T selected) {
    AppendMenuW(menu, MF_STRING | (value == selected ? MF_CHECKED : 0), id, name);
}

void MenuItem(HMENU menu, UINT id, const wchar_t* text, bool enabled = true) {
    AppendMenuW(menu, MF_STRING | (enabled ? 0 : MF_GRAYED), id, text);
}
HMENU Submenu(HMENU menu, const wchar_t* title) {
    HMENU sub = CreatePopupMenu();
    if (sub) AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), title);
    return sub;
}

class App {
public:
    bool Start(HINSTANCE instance, bool background);
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
    HWND Window() const { return hwnd_; }

private:
    const wchar_t* T(const wchar_t* en, const wchar_t* ru) const { return ui::Tr(ru_, en, ru); }
    void Update(bool notifications);
    void OpenUi();
    void Menu(POINT position, bool deviceMenu = false);
    void DeviceCommands(HMENU menu, const std::wstring& key, const std::vector<std::wstring>& order) const;
    void DoCommand(UINT command, const std::wstring& key, const std::vector<std::wstring>& order,
                   const std::vector<tray::MonitorChoice>& monitors, const std::vector<std::wstring>& hidden);
    void ReportSaveError();
    LRESULT Message(UINT msg, WPARAM w, LPARAM l);

    HWND hwnd_ = nullptr;
    HDEVNOTIFY hidNotification_ = nullptr;
    UINT taskbarCreated_ = 0;
    bool ru_ = false, trayRetry_ = false, uiCreated_ = false;
    Settings settings_;
    Monitor monitor_;
    ui::Window ui_;
    tray::Tray tray_;
    LowBatteryAlerts alerts_;
    std::vector<Reading> readings_, visible_;
};

bool App::Start(HINSTANCE instance, bool background) {
    settings_.Load();
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpszClassName = WindowClass;
    cls.lpfnWndProc = WndProc;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    if (!RegisterClassW(&cls)) return false;
    const UINT dpi = GetDpiForSystem();
    RECT rect{0, 0, ui::Scale(454, dpi), ui::Scale(370, dpi)};
    constexpr DWORD style = WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX;
    AdjustWindowRectExForDpi(&rect, style, FALSE, 0, dpi);
    hwnd_ = CreateWindowExW(0, WindowClass, AppName, style | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
                            nullptr, nullptr, instance, this);
    if (!hwnd_) return false;
    tray_.Attach(hwnd_);
    DEV_BROADCAST_DEVICEINTERFACE_W filter{};
    filter.dbcc_size = sizeof(filter);
    filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    HidD_GetHidGuid(&filter.dbcc_classguid);
    hidNotification_ = RegisterDeviceNotificationW(hwnd_, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (!monitor_.Start(hwnd_, settings_.Get().interval)) {
        DestroyWindow(hwnd_);
        return false;
    }
    Update(false);
    if (!background) OpenUi();
    return true;
}

void App::Update(bool notifications) {
    const auto& prefs = settings_.Get();
    ru_ = ui::Russian(prefs.language);
    visible_.clear();
    std::size_t hidden = 0;
    for (const auto& r : readings_) {
        const auto it = prefs.devices.find(r.device.key);
        if (it != prefs.devices.end() && it->second.hidden) {
            ++hidden;
            continue;
        }
        visible_.push_back(r);
        if (it != prefs.devices.end() && !it->second.name.empty()) visible_.back().device.name = it->second.name;
    }
    const auto rank = [&](const Reading& r) {
        const auto it = prefs.devices.find(r.device.key);
        return it == prefs.devices.end() ? 0 : it->second.order;
    };
    std::sort(visible_.begin(), visible_.end(), [&](const Reading& a, const Reading& b) {
        const auto rankA = rank(a), rankB = rank(b);
        return std::tie(rankA, a.device.name, a.device.key) < std::tie(rankB, b.device.name, b.device.key);
    });
    tray_.Apply(visible_, prefs, ru_);
    if (uiCreated_ && IsWindowVisible(hwnd_)) ui_.Apply(visible_, hidden, ru_, prefs.theme);
    if (!trayRetry_ && !tray_.Available()) trayRetry_ = SetTimer(hwnd_, TrayRetry, 3500, nullptr) != 0;
    if (notifications) {
        const auto low = alerts_.Update(visible_, prefs.notifications, prefs.threshold);
        std::wstring body;
        for (const auto& name : low) {
            if (!body.empty()) body += L"\n";
            body += name;
        }
        if (!body.empty()) tray_.Alert(T(L"Low battery", L"Низкий заряд"), body);
    }
}

void App::OpenUi() {
    if (!uiCreated_) {
        ui_.Attach(hwnd_);
        uiCreated_ = true;
    }
    const auto hidden = readings_.size() - visible_.size();
    ui_.Apply(visible_, hidden, ru_, settings_.Get().theme);
    ui_.Open();
    tray_.Reposition();
}

void App::DeviceCommands(HMENU menu, const std::wstring& key, const std::vector<std::wstring>& order) const {
    const auto it = std::find(order.begin(), order.end(), key);
    MenuItem(menu, RenameDevice, T(L"Rename…", L"Переименовать…"), it != order.end());
    MenuItem(menu, HideDevice, T(L"Hide", L"Скрыть"), it != order.end());
    MenuItem(menu, MoveUp, T(L"Move up", L"Переместить выше"), it != order.end() && it != order.begin());
    MenuItem(menu, MoveDown, T(L"Move down", L"Переместить ниже"), it != order.end() && std::next(it) != order.end());
}

void App::Menu(POINT position, bool deviceMenu) {
    const auto& p = settings_.Get();
    const auto key = ui_.Selected();
    std::vector<std::wstring> order, hidden;
    for (const auto& r : visible_) order.push_back(r.device.key);
    std::vector<tray::MonitorChoice> monitors;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (deviceMenu) DeviceCommands(menu, key, order);
    else {
        MenuItem(menu, Open, T(L"Open devices", L"Открыть список устройств"));
        MenuItem(menu, Refresh, T(L"Refresh now", L"Обновить сейчас"));
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (auto display = Submenu(menu, T(L"Tray display", L"Отображение в трее"))) {
            Choice(display, DisplayMode, T(L"One icon", L"Один значок"), Display::Summary, p.display);
            Choice(display, DisplayMode + 1, T(L"Device icons", L"Значки устройств"), Display::Devices, p.display);
            Choice(display, DisplayMode + 2, T(L"Widget", L"Виджет"), Display::Widget, p.display);
        }
        if (auto options = Submenu(menu, T(L"Widget monitor", L"Монитор виджета"))) {
            monitors = tray::Monitors(ru_);
            if (monitors.size() > 64) monitors.resize(64);
            for (std::size_t i = 0; i < monitors.size(); ++i)
                Choice(options, MonitorChoice + static_cast<UINT>(i), ui::MenuText(monitors[i].label).c_str(), monitors[i].id, p.monitor);
        }
        if (auto interval = Submenu(menu, T(L"Base refresh interval", L"Базовый интервал обновления"))) {
            for (UINT i = 0; i < ARRAYSIZE(Intervals); ++i) {
                const auto n = Intervals[i];
                const auto name = std::to_wstring(n < 60 ? n : n / 60) + (n < 60 ? T(L" sec", L" с") : T(L" min", L" мин"));
                Choice(interval, Interval + i, name.c_str(), n, p.interval);
            }
        }
        if (auto appearance = Submenu(menu, T(L"Theme", L"Тема"))) {
            Choice(appearance, ThemeMode, T(L"System", L"Системная"), Theme::System, p.theme);
            Choice(appearance, ThemeMode + 1, T(L"Light", L"Светлая"), Theme::Light, p.theme);
            Choice(appearance, ThemeMode + 2, T(L"Dark", L"Тёмная"), Theme::Dark, p.theme);
        }
        if (auto language = Submenu(menu, T(L"Language", L"Язык"))) {
            Choice(language, LanguageMode, T(L"System", L"Системный"), Language::System, p.language);
            Choice(language, LanguageMode + 1, L"English", Language::English, p.language);
            Choice(language, LanguageMode + 2, L"Русский", Language::Russian, p.language);
        }
        if (auto alerts = Submenu(menu, T(L"Low battery alerts", L"Уведомления о низком заряде"))) {
            Choice(alerts, Notify, T(L"Enabled", L"Включены"), true, p.notifications);
            AppendMenuW(alerts, MF_SEPARATOR, 0, nullptr);
            for (UINT i = 0; i < ARRAYSIZE(Thresholds); ++i)
                Choice(alerts, Threshold + i, (std::to_wstring(Thresholds[i]) + L"%").c_str(), Thresholds[i], p.threshold);
        }
        Choice(menu, AutoStart, T(L"Start with Windows", L"Запускать вместе с Windows"), true, settings_.AutoStart());
        if (!key.empty()) {
            if (auto device = Submenu(menu, T(L"Selected device", L"Выбранное устройство"))) DeviceCommands(device, key, order);
        }
        bool haveHidden = std::any_of(p.devices.begin(), p.devices.end(), [](const auto& d) { return d.second.hidden; });
        if (haveHidden) {
            if (auto restore = Submenu(menu, T(L"Show hidden device", L"Показать скрытое устройство"))) {
                for (const auto& [id, rule] : p.devices) {
                    if (!rule.hidden) continue;
                    const auto found = std::find_if(readings_.begin(), readings_.end(),
                        [&](const Reading& r) { return r.device.key == id; });
                    auto label = !rule.name.empty() ? rule.name : found != readings_.end() ? found->device.name : id;
                    if (label.size() > 70) label = label.substr(0, 67) + L"…";
                    MenuItem(restore, RestoreHidden + static_cast<UINT>(hidden.size()), ui::MenuText(label).c_str());
                    hidden.push_back(id);
                }
            }
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        MenuItem(menu, Exit, T(L"Exit", L"Выход"));
    }
    SetForegroundWindow(hwnd_);
    const auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                        position.x, position.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DoCommand(command, key, order, monitors, hidden);
}

void App::ReportSaveError() {
    MessageBoxW(hwnd_, T(L"Windows could not save the setting.", L"Windows не удалось сохранить настройку."),
                AppName, MB_OK | MB_ICONWARNING);
}

void App::DoCommand(UINT command, const std::wstring& key, const std::vector<std::wstring>& order,
                    const std::vector<tray::MonitorChoice>& monitors, const std::vector<std::wstring>& hidden) {
    switch (command) {
        case 0: return;
        case Open: OpenUi(); return;
        case Refresh: monitor_.Wake(Monitor::Refresh); return;
        case Exit: DestroyWindow(hwnd_); return;
        case AutoStart: if (!settings_.SetAutoStart(!settings_.AutoStart())) ReportSaveError(); return;
    }
    auto& p = settings_.Edit();
    auto old = p;
    if (command >= Interval && command < Interval + ARRAYSIZE(Intervals)) p.interval = Intervals[command - Interval];
    else if (command >= Threshold && command < Threshold + ARRAYSIZE(Thresholds)) p.threshold = Thresholds[command - Threshold];
    else if (command >= LanguageMode && command <= LanguageMode + 2) p.language = static_cast<Language>(command - LanguageMode);
    else if (command >= ThemeMode && command <= ThemeMode + 2) p.theme = static_cast<Theme>(command - ThemeMode);
    else if (command >= DisplayMode && command <= DisplayMode + 2) p.display = static_cast<Display>(command - DisplayMode);
    else if (command >= MonitorChoice && command < MonitorChoice + monitors.size()) p.monitor = monitors[command - MonitorChoice].id;
    else if (command >= RestoreHidden && command < RestoreHidden + hidden.size()) p.devices[hidden[command - RestoreHidden]].hidden = false;
    else if (command == Notify) p.notifications = !p.notifications;
    else if (command == HideDevice && !key.empty()) {
        auto& preference = p.devices[key];
        preference.hidden = true;
    } else if (command == RenameDevice && !key.empty()) {
        const auto it = p.devices.find(key);
        auto name = it == p.devices.end() ? std::wstring{} : it->second.name;
        if (!ui::Rename(hwnd_, ru_, name)) return;
        p.devices[key].name = std::move(name);
    } else if (command == MoveUp || command == MoveDown) {
        auto reordered = order;
        auto at = std::find(reordered.begin(), reordered.end(), key);
        if (at == reordered.end()) return;
        if (command == MoveUp && at != reordered.begin()) std::iter_swap(at, std::prev(at));
        if (command == MoveDown && std::next(at) != reordered.end()) std::iter_swap(at, std::next(at));
        for (std::size_t i = 0; i < reordered.size(); ++i) p.devices[reordered[i]].order = static_cast<int>(i + 1);
    } else return;

    if (!settings_.Save()) {
        p = std::move(old);
        ReportSaveError();
        return;
    }
    if (p.interval != old.interval) monitor_.SetInterval(p.interval);
    if (p.notifications != old.notifications || p.threshold != old.threshold) alerts_.Reset();
    Update(true);
    ui_.Select(key);
}

LRESULT CALLBACK App::WndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        app->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    return app ? app->Message(msg, w, l) : DefWindowProcW(hwnd, msg, w, l);
}

LRESULT App::Message(UINT msg, WPARAM w, LPARAM l) {
    if (taskbarCreated_ && msg == taskbarCreated_) { tray_.Restore(); Update(false); return 0; }
    switch (msg) {
        case WM_CLOSE: ShowWindow(hwnd_, SW_HIDE); return 0;
        case WM_DESTROY:
            KillTimer(hwnd_, TopologyTimer);
            KillTimer(hwnd_, ResumeTimer);
            KillTimer(hwnd_, TrayRetry);
            if (hidNotification_) UnregisterDeviceNotification(hidNotification_);
            tray_.Close();
            PostQuitMessage(0);
            return 0;
        case WM_ENDSESSION:
            if (w) DestroyWindow(hwnd_);
            return 0;
        case OpenWindow: OpenUi(); return 0;
        case QuitWindow: DestroyWindow(hwnd_); return 0;
        case Monitor::Updated:
            if (monitor_.Take(readings_)) Update(true);
            return 0;
        case tray::Tray::Click: {
            const UINT event = LOWORD(l), id = HIWORD(l);
            if (event == NIN_SELECT || event == NIN_KEYSELECT || (!id && event == WM_LBUTTONUP)) {
                OpenUi();
            } else if (event == WM_CONTEXTMENU || (!id && event == WM_RBUTTONUP)) {
                POINT point{GET_X_LPARAM(w), GET_Y_LPARAM(w)};
                if (!id || (point.x == -1 && point.y == -1)) point = tray_.Anchor(id ? id : tray::Tray::Summary);
                Menu(point);
            }
            return 0;
        }
        case tray::Tray::Place: tray_.Reposition(); return 0;
        case WM_COMMAND:
            if (LOWORD(w) == ui::Refresh) monitor_.Wake(Monitor::Refresh);
            if (LOWORD(w) == ui::Options) {
                RECT button{};
                GetWindowRect(reinterpret_cast<HWND>(l), &button);
                Menu({button.left, button.bottom});
            }
            if (LOWORD(w) == ui::DeviceOptions && HIWORD(w) == LBN_DBLCLK) {
                POINT p{};
                GetCursorPos(&p);
                Menu(p, true);
            }
            return 0;
        case WM_CONTEXTMENU:
            if (ui_.IsList(reinterpret_cast<HWND>(w))) {
                POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                if (p.x != -1 || p.y != -1) ui_.SelectAt(p);
                else {
                    RECT rect{};
                    GetWindowRect(reinterpret_cast<HWND>(w), &rect);
                    p = {rect.left + 20, rect.top + 20};
                }
                Menu(p, true);
            }
            return 0;
        case WM_DEVICECHANGE: {
            const auto* event = reinterpret_cast<const DEV_BROADCAST_HDR*>(l);
            if ((w == DBT_DEVICEARRIVAL || w == DBT_DEVICEREMOVECOMPLETE) && event && event->dbch_devicetype == DBT_DEVTYP_DEVICEINTERFACE)
                SetTimer(hwnd_, TopologyTimer, 1000, nullptr);
            if (!hidNotification_ && w == DBT_DEVNODES_CHANGED) SetTimer(hwnd_, TopologyTimer, 1000, nullptr);
            return TRUE;
        }
        case WM_POWERBROADCAST:
            if (w == PBT_APMRESUMEAUTOMATIC) SetTimer(hwnd_, ResumeTimer, 2500, nullptr);
            return TRUE;
        case WM_TIMER:
            KillTimer(hwnd_, w);
            if (w == TopologyTimer) monitor_.Wake(Monitor::Topology);
            if (w == ResumeTimer) { monitor_.Wake(Monitor::Resume); tray_.Restore(); }
            if (w == TrayRetry) {
                trayRetry_ = false;
                tray_.Restore();
                if (!tray_.Available() && !IsWindowVisible(hwnd_)) OpenUi();
            }
            return 0;
        case WM_SETTINGCHANGE: case WM_THEMECHANGED: case WM_SYSCOLORCHANGE: case WM_DISPLAYCHANGE:
            Update(false); tray_.Reposition(); return 0;
        case WM_DPICHANGED: {
            const auto& rect = *reinterpret_cast<const RECT*>(l);
            SetWindowPos(hwnd_, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            ui_.Layout();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(l);
            const auto dpi = GetDpiForWindow(hwnd_);
            info->ptMinTrackSize = {ui::Scale(418, dpi), ui::Scale(260, dpi)};
            return 0;
        }
        case WM_SIZE: ui_.Layout(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT:
            if (uiCreated_) { ui_.Paint(); return 0; }
            break;
        case WM_DRAWITEM:
            if (ui_.DrawRow(*reinterpret_cast<const DRAWITEMSTRUCT*>(l))) return TRUE;
            break;
        case WM_CTLCOLORLISTBOX:
            if (ui_.Background()) return reinterpret_cast<LRESULT>(ui_.Background());
            break;
    }
    return DefWindowProcW(hwnd_, msg, w, l);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    WinHandle singleton(CreateMutexW(nullptr, FALSE, L"Local\\WirelessBatteryHub"));
    if (!singleton) return 1;
    const DWORD createError = GetLastError();
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool background = false, quit = false;
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            background |= wcscmp(argv[i], L"--background") == 0;
            quit |= wcscmp(argv[i], L"--quit") == 0;
        }
        LocalFree(argv);
    }
    if (createError == ERROR_ALREADY_EXISTS) {
        if (const auto existing = FindWindowW(WindowClass, AppName)) {
            if (quit || !background) PostMessageW(existing, quit ? QuitWindow : OpenWindow, 0, 0);
        }
        return 0;
    }
    if (quit) return 0;
    App app;
    if (!app.Start(instance, background)) return 1;
    MSG message{};
    BOOL result;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (!IsDialogMessageW(app.Window(), &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return result < 0 ? 1 : static_cast<int>(message.wParam);
}
