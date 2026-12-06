#include "settings.h"
#include "../platform_compat.h"
#include "../core/win_handle.h"
#include <shlobj.h>
#include <cerrno>
#include <climits>
#include <string_view>

namespace {
constexpr wchar_t RunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RunName[] = L"WirelessBatteryHub";

bool FileExists(const std::wstring& path) {
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring SafeLabel(std::wstring text) {
    for (auto& ch : text) if (ch < 32) ch = L' ';
    if (text.size() > 80) text.resize(80);
    return text;
}

class Fields {
public:
    explicit Fields(std::wstring_view line) : line_(line) {}

    std::wstring_view Word() {
        Trim();
        const auto end = line_.find_first_of(L" \t\r");
        const auto token = line_.substr(0, end);
        line_.remove_prefix(token.size());
        return token;
    }

    bool Number(int& out) {
        const std::wstring token(Word());
        if (token.empty()) return false;
        wchar_t* end = nullptr;
        errno = 0;
        const long value = wcstol(token.c_str(), &end, 10);
        if (end != token.data() + token.size() || errno == ERANGE || value < INT_MIN || value > INT_MAX) return false;
        out = static_cast<int>(value);
        return true;
    }

    bool Quoted(std::wstring& out) {
        Trim();
        if (line_.empty()) return false;
        if (line_.front() != L'"') {
            out = Word();
            return true;
        }
        bool escaped = false;
        for (std::size_t i = 1; i < line_.size(); ++i) {
            const auto ch = line_[i];
            if (!escaped && ch == L'"') {
                line_.remove_prefix(i + 1);
                return true;
            }
            if (escaped || ch != L'\\') out += ch;
            escaped = !escaped && ch == L'\\';
        }
        return false;
    }

private:
    void Trim() { line_.remove_prefix(std::min(line_.size(), line_.find_first_not_of(L" \t\r"))); }
    std::wstring_view line_;
};

void AppendQuoted(std::wstring& out, const std::wstring& field) {
    out += L'"';
    for (wchar_t ch : field) {
        if (ch == L'\\' || ch == L'"') out += L'\\';
        out += ch;
    }
    out += L'"';
}
}

Preferences Settings::Decode(const std::wstring& text) {
    Preferences result;
    std::wstring_view remaining(text);
    while (!remaining.empty()) {
        const auto end = remaining.find(L'\n');
        Fields value(remaining.substr(0, end));
        remaining.remove_prefix(end == std::wstring_view::npos ? remaining.size() : end + 1);
        const auto field = value.Word();
        if (field.empty() || field.front() == L'#') continue;
        int n = 0;
        if (field == L"monitor") {
            std::wstring monitor;
            if (value.Quoted(monitor) && monitor.size() <= 512) result.monitor = std::move(monitor);
        } else if (field == L"device") {
            std::wstring key, name;
            int hidden = 0, order = 0;
            if (value.Quoted(key) && value.Number(hidden) && value.Number(order) && value.Quoted(name) &&
                !key.empty() && key.size() <= 1024 && result.devices.size() < 1024) {
                result.devices[key] = {SafeLabel(std::move(name)), hidden != 0, order};
            }
        } else if (value.Number(n)) {
            if (field == L"interval" && n >= 30 && n <= 1800) result.interval = n;
            if (field == L"threshold" && n >= 1 && n <= 100) result.threshold = n;
            if (field == L"notifications") result.notifications = n != 0;
            if (field == L"language" && n >= 0 && n <= 2) result.language = static_cast<Language>(n);
            if (field == L"theme" && n >= 0 && n <= 2) result.theme = static_cast<Theme>(n);
            if (field == L"display" && n >= 0 && n <= 2) result.display = static_cast<Display>(n);
        }
    }
    return result;
}

std::wstring Settings::Encode(const Preferences& p) {
    std::wstring out;
    const auto number = [&](const wchar_t* field, int n) {
        out += field;
        out += std::to_wstring(n);
        out += L'\n';
    };
    number(L"interval ", p.interval);
    number(L"threshold ", p.threshold);
    number(L"notifications ", p.notifications);
    number(L"language ", static_cast<int>(p.language));
    number(L"theme ", static_cast<int>(p.theme));
    number(L"display ", static_cast<int>(p.display));
    out += L"monitor ";
    AppendQuoted(out, p.monitor);
    out += L'\n';
    for (const auto& [key, rule] : p.devices) {
        out += L"device ";
        AppendQuoted(out, key);
        out += L' ' + std::to_wstring(rule.hidden) + L' ' + std::to_wstring(rule.order) + L' ';
        AppendQuoted(out, SafeLabel(rule.name));
        out += L'\n';
    }
    return out;
}

void Settings::Load() {
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) return;
    path.resize(length);
    executable_ = path;
    const auto folder = path.substr(0, path.find_last_of(L"\\/") + 1);
    if (FileExists(folder + L"portable.ini")) {
        configPath_ = folder + L"portable.ini";
    } else {
        PWSTR local = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return;
        std::wstring directory = std::wstring(local) + L"\\WirelessBatteryHub";
        CoTaskMemFree(local);
        configPath_ = directory + L"\\settings.ini";
    }

    WinHandle file(CreateFileW(configPath_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0 || size.QuadPart > 2 * 1024 * 1024) return;
    std::string bytes(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD got = 0;
    if (ReadFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) && got == bytes.size()) {
        if (bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) bytes.erase(0, 3);
        prefs_ = Decode(Utf8ToWide(bytes));
    }
}

bool Settings::Save() const {
    if (configPath_.empty()) return false;
    const auto folder = configPath_.substr(0, configPath_.find_last_of(L'\\'));
    if (!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    const auto bytes = WideToUtf8(Encode(prefs_));
    if (bytes.empty() || bytes.size() > 2 * 1024 * 1024) return false;
    const auto temp = configPath_ + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    WinHandle file(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return false;
    DWORD written = 0;
    const bool saved = WriteFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                       written == bytes.size() && FlushFileBuffers(file.get());
    file.reset();
    if (saved && MoveFileExW(temp.c_str(), configPath_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(temp.c_str());
    return false;
}

bool Settings::AutoStart() const {
    if (executable_.empty()) return false;
    wchar_t current[2048]{};
    DWORD size = sizeof(current);
    if (RegGetValueW(HKEY_CURRENT_USER, RunKey, RunName, RRF_RT_REG_SZ, nullptr, current, &size) != ERROR_SUCCESS) return false;
    return (L"\"" + executable_ + L"\" --background") == current;
}

bool Settings::SetAutoStart(bool enabled) const {
    if (executable_.empty()) return false;
    if (enabled) {
        const auto command = L"\"" + executable_ + L"\" --background";
        return RegSetKeyValueW(HKEY_CURRENT_USER, RunKey, RunName, REG_SZ, command.c_str(),
                               static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }
    const auto result = RegDeleteKeyValueW(HKEY_CURRENT_USER, RunKey, RunName);
    return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND;
}
