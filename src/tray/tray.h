#pragma once
#include "../ui/ui.h"
#include <shellapi.h>
#include <map>

namespace tray {
struct MonitorChoice {
    std::wstring id, label;
    HMONITOR handle;
};
std::vector<MonitorChoice> Monitors(bool ru);

class Tray {
public:
    static constexpr UINT Click = WM_APP + 2, Place = WM_APP + 3;
    static constexpr UINT Summary = 1;
    ~Tray() { Close(); }
    void Attach(HWND owner);
    void Apply(const std::vector<Reading>& visible, const Preferences& prefs, bool ru);
    void Restore();
    void Reposition();
    void Close();
    void Alert(const std::wstring& title, const std::wstring& body) const;
    POINT Anchor(UINT id) const;
    bool Available() const { return summary_.added; }

private:
    struct Icon {
        UINT id = 0;
        std::wstring tip, digits;
        COLORREF color = 0;
        UINT dpi = 0;
        HICON image = nullptr;
        bool added = false;
    };
    void UpdateIcon(Icon& icon, const std::wstring& tip, const std::wstring& digits, COLORREF color);
    void RemoveIcon(Icon& icon) const;
    void EnableWidget(bool enable);
    void DrawWidget();
    static LRESULT CALLBACK WidgetProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l);

    HWND owner_ = nullptr, widget_ = nullptr;
    HWINEVENTHOOK foreground_ = nullptr, location_ = nullptr;
    Icon summary_{Summary};
    std::map<std::wstring, Icon> icons_;
    std::vector<Reading> rows_;
    ui::Palette palette_{};
    std::wstring monitor_;
    bool ru_ = false, widgetWanted_ = false;
    UINT nextId_ = 2;
};
}
