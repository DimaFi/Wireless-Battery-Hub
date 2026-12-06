#include "ui.h"
#include "../../res/resource.h"
#include "../hid.h"
#include <dwmapi.h>
#include <algorithm>

namespace ui {
namespace {
void Fill(HDC dc, const RECT& rect, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

void Text(HDC dc, const std::wstring& text, RECT rect, HFONT font, COLORREF color, UINT flags = 0) {
    const auto previous = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect,
              DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | flags);
    SelectObject(dc, previous);
}

HFONT Font(int size, bool bold, UINT dpi) {
    return CreateFontW(-Scale(size, dpi), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL,
                       FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}

struct RenameState {
    bool ru;
    std::wstring& name;
};

INT_PTR CALLBACK RenameProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG) {
        auto* state = reinterpret_cast<RenameState*>(l);
        SetWindowLongPtrW(hwnd, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        SetWindowTextW(hwnd, Tr(state->ru, L"Rename device", L"Переименовать устройство"));
        SetDlgItemTextW(hwnd, IDC_RENAME_LABEL, Tr(state->ru, L"Display name (empty restores the original)",
                                                                   L"Имя (пустое поле возвращает исходное)"));
        SetDlgItemTextW(hwnd, IDCANCEL, Tr(state->ru, L"Cancel", L"Отмена"));
        SendDlgItemMessageW(hwnd, IDC_RENAME_EDIT, EM_SETLIMITTEXT, 80, 0);
        SetDlgItemTextW(hwnd, IDC_RENAME_EDIT, state->name.c_str());
        SendDlgItemMessageW(hwnd, IDC_RENAME_EDIT, EM_SETSEL, 0, -1);
        return TRUE;
    }
    if (msg == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
        if (LOWORD(w) == IDOK) {
            auto* state = reinterpret_cast<RenameState*>(GetWindowLongPtrW(hwnd, DWLP_USER));
            wchar_t name[81]{};
            GetDlgItemTextW(hwnd, IDC_RENAME_EDIT, name, ARRAYSIZE(name));
            state->name = name;
        }
        EndDialog(hwnd, LOWORD(w));
        return TRUE;
    }
    return FALSE;
}
}

bool Russian(Language language) {
    return language == Language::Russian || (language == Language::System && PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN);
}

Palette Colors(Theme theme) {
    HIGHCONTRASTW high{sizeof(high)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(high), &high, 0) && (high.dwFlags & HCF_HIGHCONTRASTON)) {
        return {GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOWTEXT),
                GetSysColor(COLOR_WINDOWTEXT), GetSysColor(COLOR_WINDOWTEXT), GetSysColor(COLOR_HIGHLIGHT), false, true};
    }
    DWORD light = 1, bytes = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes);
    if (theme == Theme::Dark || (theme == Theme::System && !light))
        return {RGB(20, 24, 31), RGB(28, 34, 43), RGB(239, 244, 251), RGB(172, 185, 202),
                RGB(53, 65, 81), RGB(43, 61, 82), true, false};
    return {RGB(245, 248, 252), RGB(255, 255, 255), RGB(22, 32, 46), RGB(70, 88, 110),
            RGB(219, 227, 236), RGB(222, 235, 250), false, false};
}

int Scale(int dips, UINT dpi) { return MulDiv(dips, dpi ? dpi : 96, 96); }

COLORREF LevelColor(const Reading& r, const Palette& p) {
    if (p.highContrast) return p.text;
    const auto& d = r.device;
    if (r.stale || r.availability != Availability::Current || d.percent < 0) return p.muted;
    if (d.charging) return p.dark ? RGB(113, 187, 255) : RGB(24, 93, 161);
    if (d.percent <= 20) return p.dark ? RGB(255, 149, 140) : RGB(176, 44, 49);
    if (d.percent <= 40) return p.dark ? RGB(247, 200, 107) : RGB(135, 85, 6);
    return p.dark ? RGB(111, 219, 162) : RGB(15, 112, 69);
}

std::wstring Level(const Reading& r, bool ru) {
    const auto& d = r.device;
    if (!d.levelText.empty()) {
        if (d.levelText == L"Empty") return Tr(ru, L"Empty", L"Разряжен");
        if (d.levelText == L"Low") return Tr(ru, L"Low", L"Низкий");
        if (d.levelText == L"Medium") return Tr(ru, L"Medium", L"Средний");
        if (d.levelText == L"Full") return Tr(ru, L"Full", L"Полный");
        return d.levelText;
    }
    return d.percent >= 0 ? std::to_wstring(d.percent) + L"%" : L"—";
}

std::wstring State(const Reading& r, bool ru) {
    std::wstring status;
    switch (r.availability) {
        case Availability::Sleeping: status = Tr(ru, L"Sleeping", L"Спит"); break;
        case Availability::Disconnected: status = Tr(ru, L"Disconnected", L"Отключено"); break;
        case Availability::Unavailable: status = Tr(ru, L"No response", L"Нет ответа"); break;
        case Availability::Current:
            if (r.device.charging) status = Tr(ru, L"Charging", L"Заряжается");
            else if (r.device.percent < 0 && r.device.levelText.empty()) status = Tr(ru, L"No reading", L"Нет данных о заряде");
            break;
    }
    if (r.stale) {
        if (!status.empty()) status += L" · ";
        status += Tr(ru, L"Last reading", L"Последний заряд");
    }
    return status;
}

std::wstring Manufacturer(const DeviceStatus& d, bool ru) {
    if (!d.maker.empty()) return d.maker;
    switch (d.vid) {
        case 0x046D: return L"Logitech";
        case 0x1038: return L"SteelSeries";
        case 0x1532: return L"Razer";
        case 0x3434: return L"Keychron";
        case 0x0951: case 0x03F0: return L"HyperX";
        case 0x1B1C: return L"Corsair";
        case 0x054C: return L"Sony";
        case 0x057E: return L"Nintendo";
        case 0x045E: return L"Microsoft";
        case 0x3537: return L"GameSir";
        default: break;
    }
    if (d.key.rfind(L"xinput:", 0) == 0) return L"Microsoft";
    return d.vid ? L"USB " + Hex4(d.vid) : Tr(ru, L"Unknown manufacturer", L"Неизвестный производитель");
}

std::wstring Describe(const Reading& r, bool ru) {
    auto text = r.device.name + L" · " + Level(r, ru);
    const auto state = State(r, ru);
    if (!state.empty()) text += L" · " + state;
    return text;
}

std::wstring MenuText(std::wstring text) {
    std::wstring escaped;
    for (wchar_t ch : text) {
        if (ch == L'&') escaped += L'&';
        escaped += ch < 32 ? L' ' : ch;
    }
    return escaped;
}

void DrawGlyph(HDC dc, const RECT& box, DeviceKind kind, COLORREF color) {
    const int size = std::min(box.right - box.left, box.bottom - box.top);
    const int x = box.left + (box.right - box.left - size) / 2;
    const int y = box.top + (box.bottom - box.top - size) / 2;
    const auto px = [&](int v) { return x + MulDiv(v, size, 24); };
    const auto py = [&](int v) { return y + MulDiv(v, size, 24); };
    HPEN pen = CreatePen(PS_SOLID, std::max(1, size / 13), color);
    const auto oldPen = SelectObject(dc, pen);
    const auto oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    const auto line = [&](int a, int b, int c, int d) { MoveToEx(dc, px(a), py(b), nullptr); LineTo(dc, px(c), py(d)); };
    const auto round = [&](int a, int b, int c, int d, int radius) {
        RoundRect(dc, px(a), py(b), px(c), py(d), MulDiv(radius, size, 24), MulDiv(radius, size, 24));
    };
    switch (kind) {
        case DeviceKind::Mouse:
            round(6, 2, 18, 22, 10); line(12, 3, 12, 9); line(6, 10, 18, 10); break;
        case DeviceKind::Headset:
            Arc(dc, px(3), py(2), px(21), py(22), px(21), py(12), px(3), py(12));
            round(3, 11, 8, 21, 5); round(16, 11, 21, 21, 5); break;
        case DeviceKind::Keyboard:
            round(2, 6, 22, 19, 4);
            for (int i = 5; i <= 17; i += 4) line(i, 10, i + 2, 10);
            line(7, 14, 17, 14); break;
        case DeviceKind::Gamepad:
            round(2, 7, 22, 18, 9); line(7, 10, 7, 16); line(4, 13, 10, 13);
            line(15, 13, 17, 13); line(18, 11, 20, 11); break;
        case DeviceKind::Phone:
            round(7, 2, 17, 22, 3); line(10, 18, 14, 18); break;
        default:
            round(3, 6, 20, 18, 4); line(21, 10, 21, 15); line(7, 12, 16, 12); break;
    }
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

Window::~Window() {
    for (auto font : {font_, bold_, title_}) if (font) DeleteObject(font);
    if (background_) DeleteObject(background_);
}

void Window::Attach(HWND hwnd) {
    hwnd_ = hwnd;
    list_ = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                           LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT,
                           0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(DeviceOptions), nullptr, nullptr);
    refresh_ = CreateWindowW(L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                             0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(Refresh), nullptr, nullptr);
    options_ = CreateWindowW(L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                             0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(Options), nullptr, nullptr);
}

void Window::Apply(const std::vector<Reading>& readings, std::size_t hidden, bool ru, Theme theme) {
    const auto p = Colors(theme);
    const bool appearance = !initialized_ || ru != ru_ || p.background != palette_.background ||
                            p.text != palette_.text || p.selection != palette_.selection || p.highContrast != palette_.highContrast;
    const bool changed = !SameReadings(rows_, readings);
    if (!appearance && !changed && hidden_ == hidden) return;
    const auto selected = Selected();
    const auto top = SendMessageW(list_, LB_GETTOPINDEX, 0, 0);
    if (appearance) {
        initialized_ = true;
        palette_ = p;
        ru_ = ru;
        if (background_) DeleteObject(background_);
        background_ = CreateSolidBrush(p.background);
        const BOOL dark = p.dark;
        if (FAILED(DwmSetWindowAttribute(hwnd_, 20, &dark, sizeof(dark))))
            DwmSetWindowAttribute(hwnd_, 19, &dark, sizeof(dark));
        SetWindowTextW(refresh_, Tr(ru, L"Refresh", L"Обновить"));
        SetWindowTextW(options_, Tr(ru, L"Settings", L"Настройки"));
    }
    hidden_ = hidden;
    if (changed || appearance) {
        rows_ = readings;
        SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list_, LB_RESETCONTENT, 0, 0);
        for (const auto& r : rows_) {
            const auto description = Describe(r, ru_);
            SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(description.c_str()));
        }
        Select(selected);
        if (top >= 0 && static_cast<std::size_t>(top) < rows_.size()) SendMessageW(list_, LB_SETTOPINDEX, top, 0);
        SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    }
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    InvalidateRect(list_, nullptr, TRUE);
}

void Window::Layout() {
    if (!list_) return;
    const auto dpi = GetDpiForWindow(hwnd_);
    if (!font_ || dpi_ != dpi) {
        dpi_ = dpi ? dpi : 96;
        const auto old = font_;
        font_ = Font(14, false, dpi_);
        for (auto control : {list_, refresh_, options_}) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
        if (old) DeleteObject(old);
        if (bold_) DeleteObject(bold_);
        if (title_) DeleteObject(title_);
        bold_ = Font(16, true, dpi_);
        title_ = Font(23, true, dpi_);
        SendMessageW(list_, LB_SETITEMHEIGHT, 0, Scale(67, dpi_));
    }
    RECT rect{};
    GetClientRect(hwnd_, &rect);
    const auto s = [&](int v) { return Scale(v, dpi_); };
    const int width = std::max(0L, rect.right - s(32));
    const int height = std::max(0L, rect.bottom - s(121));
    MoveWindow(list_, s(16), s(62), width, height, TRUE);
    ShowWindow(list_, rows_.empty() ? SW_HIDE : SW_SHOWNA);
    MoveWindow(refresh_, s(16), rect.bottom - s(45), s(113), s(30), TRUE);
    MoveWindow(options_, s(137), rect.bottom - s(45), s(113), s(30), TRUE);
}

void Window::Paint() {
    PAINTSTRUCT paint{};
    HDC dc = BeginPaint(hwnd_, &paint);
    RECT rect{};
    GetClientRect(hwnd_, &rect);
    FillRect(dc, &paint.rcPaint, background_ ? background_ : GetSysColorBrush(COLOR_WINDOW));
    const auto s = [&](int v) { return Scale(v, dpi_); };
    Text(dc, Tr(ru_, L"Wireless devices", L"Беспроводные устройства"),
         {s(16), s(9), rect.right - s(16), s(44)}, title_, palette_.text);
    auto summary = Tr(ru_, L"Shown: ", L"В списке: ") + std::to_wstring(rows_.size());
    if (hidden_) summary += Tr(ru_, L"  ·  Hidden: ", L"  ·  Скрыто: ") + std::to_wstring(hidden_);
    Text(dc, summary, {s(17), s(40), rect.right - s(16), s(60)}, font_, palette_.muted);
    if (rows_.empty()) {
        const auto prompt = hidden_ ? Tr(ru_, L"Manage hidden devices in Settings", L"Скрытые устройства доступны в настройках")
                                    : Tr(ru_, L"No supported devices detected", L"Поддерживаемые устройства не обнаружены");
        Text(dc, prompt, {s(16), s(78), rect.right - s(16), rect.bottom - s(60)}, font_, palette_.muted, DT_CENTER);
    }
    EndPaint(hwnd_, &paint);
}

bool Window::DrawRow(const DRAWITEMSTRUCT& row) const {
    if (row.hwndItem == refresh_ || row.hwndItem == options_) {
        RECT inner = row.rcItem;
        Fill(row.hDC, inner, palette_.border);
        InflateRect(&inner, -1, -1);
        const bool pressed = (row.itemState & ODS_SELECTED) != 0;
        Fill(row.hDC, inner, pressed ? palette_.selection : palette_.surface);
        wchar_t label[64]{};
        GetWindowTextW(row.hwndItem, label, ARRAYSIZE(label));
        const auto color = palette_.highContrast && pressed ? GetSysColor(COLOR_HIGHLIGHTTEXT) : palette_.text;
        Text(row.hDC, label, inner, font_, color, DT_CENTER);
        if (row.itemState & ODS_FOCUS) {
            InflateRect(&inner, -2, -2);
            DrawFocusRect(row.hDC, &inner);
        }
        return true;
    }
    if (row.hwndItem != list_ || row.itemID >= rows_.size()) return false;
    const auto& r = rows_[row.itemID];
    const auto& d = r.device;
    const auto s = [&](int v) { return Scale(v, dpi_); };
    auto rect = row.rcItem;
    const bool selected = (row.itemState & ODS_SELECTED) != 0;
    Fill(row.hDC, rect, selected ? palette_.selection : palette_.surface);
    const auto fore = palette_.highContrast && selected ? GetSysColor(COLOR_HIGHLIGHTTEXT) : palette_.text;
    const auto muted = palette_.highContrast && selected ? fore : palette_.muted;
    const auto level = palette_.highContrast && selected ? fore : LevelColor(r, palette_);
    DrawGlyph(row.hDC, {rect.left + s(12), rect.top + s(17), rect.left + s(42), rect.top + s(47)}, d.kind, fore);
    Text(row.hDC, d.name, {rect.left + s(52), rect.top + s(7), rect.right - s(116), rect.top + s(30)}, bold_, fore);
    auto manufacturer = Manufacturer(d, ru_);
    if (!d.via.empty()) manufacturer += L"  ·  " + d.via;
    Text(row.hDC, manufacturer, {rect.left + s(52), rect.top + s(30), rect.right - s(116), rect.top + s(52)}, font_, muted);
    Text(row.hDC, Level(r, ru_), {rect.right - s(119), rect.top + s(7), rect.right - s(11), rect.top + s(30)}, bold_, level, DT_RIGHT);
    const auto status = State(r, ru_);
    if (!status.empty())
        Text(row.hDC, status, {rect.left + s(52), rect.top + s(48), rect.right - s(11), rect.top + s(65)}, font_, muted);
    if (d.percent >= 0 && d.levelText.empty()) {
        const RECT track{rect.right - s(93), rect.top + s(39), rect.right - s(12), rect.top + s(43)};
        Fill(row.hDC, track, palette_.border);
        auto progress = track;
        progress.right = progress.left + MulDiv(track.right - track.left, d.percent, 100);
        Fill(row.hDC, progress, level);
    }
    Fill(row.hDC, {rect.left, rect.bottom - 1, rect.right, rect.bottom}, palette_.border);
    if (row.itemState & ODS_FOCUS) DrawFocusRect(row.hDC, &rect);
    return true;
}

std::wstring Window::Selected() const {
    const auto index = SendMessageW(list_, LB_GETCURSEL, 0, 0);
    return index >= 0 && static_cast<std::size_t>(index) < rows_.size() ? rows_[index].device.key : L"";
}

void Window::Select(const std::wstring& key) {
    const auto it = std::find_if(rows_.begin(), rows_.end(), [&](const Reading& r) { return r.device.key == key; });
    if (it != rows_.end()) SendMessageW(list_, LB_SETCURSEL, static_cast<WPARAM>(it - rows_.begin()), 0);
}

void Window::SelectAt(POINT screen) {
    ScreenToClient(list_, &screen);
    const auto index = SendMessageW(list_, LB_ITEMFROMPOINT, 0, MAKELPARAM(screen.x, screen.y));
    if (HIWORD(index) == 0) SendMessageW(list_, LB_SETCURSEL, LOWORD(index), 0);
}

void Window::Open() {
    ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(rows_.empty() ? refresh_ : list_);
}

bool Rename(HWND parent, bool ru, std::wstring& name) {
    RenameState state{ru, name};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_RENAME), parent,
                           RenameProc, reinterpret_cast<LPARAM>(&state)) == IDOK;
}
}
