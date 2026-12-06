#pragma once
#include "../monitoring/model.h"
#include "../settings/settings.h"
#include <windows.h>

namespace ui {
constexpr UINT Refresh = 101, Options = 102, DeviceOptions = 103;

struct Palette {
    COLORREF background, surface, text, muted, border, selection;
    bool dark, highContrast;
};

inline const wchar_t* Tr(bool ru, const wchar_t* en, const wchar_t* russian) { return ru ? russian : en; }
bool Russian(Language language);
Palette Colors(Theme theme);
int Scale(int dips, UINT dpi);
COLORREF LevelColor(const Reading& reading, const Palette& palette);
std::wstring Level(const Reading& reading, bool ru);
std::wstring State(const Reading& reading, bool ru);
std::wstring Manufacturer(const DeviceStatus& device, bool ru);
std::wstring Describe(const Reading& reading, bool ru);
std::wstring MenuText(std::wstring text);
void DrawGlyph(HDC dc, const RECT& box, DeviceKind kind, COLORREF foreground);

class Window {
public:
    ~Window();
    void Attach(HWND hwnd);
    void Apply(const std::vector<Reading>& readings, std::size_t hidden, bool ru, Theme theme);
    void Layout();
    void Paint();
    bool DrawRow(const DRAWITEMSTRUCT& row) const;
    HBRUSH Background() const { return background_; }
    std::wstring Selected() const;
    void Select(const std::wstring& key);
    void SelectAt(POINT screen);
    void Open();
    bool IsList(HWND hwnd) const { return hwnd == list_; }

private:
    HWND hwnd_ = nullptr, list_ = nullptr, refresh_ = nullptr, options_ = nullptr;
    HFONT font_ = nullptr, bold_ = nullptr, title_ = nullptr;
    HBRUSH background_ = nullptr;
    Palette palette_{};
    std::vector<Reading> rows_;
    std::size_t hidden_ = 0;
    bool ru_ = false, initialized_ = false;
    UINT dpi_ = 96;
};

bool Rename(HWND parent, bool ru, std::wstring& name);
}
