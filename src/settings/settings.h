#pragma once
#include <map>
#include <string>

enum class Language { System, English, Russian };
enum class Theme { System, Light, Dark };
enum class Display { Summary, Devices, Widget };

struct DevicePreference {
    std::wstring name;
    bool hidden = false;
    int order = 0;
};

struct Preferences {
    int interval = 120;
    int threshold = 20;
    bool notifications = true;
    Language language = Language::System;
    Theme theme = Theme::System;
    Display display = Display::Summary;
    std::wstring monitor;
    std::map<std::wstring, DevicePreference> devices;
};

class Settings {
public:
    const Preferences& Get() const { return prefs_; }
    Preferences& Edit() { return prefs_; }
    void Load();
    bool Save() const;
    bool AutoStart() const;
    bool SetAutoStart(bool enabled) const;

    static Preferences Decode(const std::wstring& text);
    static std::wstring Encode(const Preferences& prefs);

private:
    Preferences prefs_;
    std::wstring configPath_, executable_;
};
