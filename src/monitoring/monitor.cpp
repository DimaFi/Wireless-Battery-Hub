#include "monitor.h"
#include "../hid.h"
#include "../drivers/cache.h"
#include <process.h>
#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <string_view>

namespace {
using Tick = std::uint64_t;
constexpr Tick Never = std::numeric_limits<Tick>::max();
using UsbId = std::pair<USHORT, USHORT>;

std::vector<UsbId> IgnoredUsbIds() {
    wchar_t text[1024]{};
    DWORD length = sizeof(text);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WirelessBatteryHub", L"IgnoreDevices",
                     RRF_RT_REG_SZ, nullptr, text, &length) != ERROR_SUCCESS) return {};
    constexpr wchar_t separators[] = L" ,;\t\r\n";
    std::wstring_view input(text);
    std::vector<UsbId> ids;
    while (!input.empty()) {
        input.remove_prefix(std::min(input.size(), input.find_first_not_of(separators)));
        const auto item = input.substr(0, input.find_first_of(separators));
        input.remove_prefix(item.size());
        if (item.size() != 9 || item[4] != L':') continue;
        if (item.find_first_not_of(L"0123456789abcdefABCDEF", 5) != std::wstring::npos ||
            item.substr(0, 4).find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) continue;
        ids.emplace_back(static_cast<USHORT>(wcstoul(item.data(), nullptr, 16)),
                         static_cast<USHORT>(wcstoul(item.data() + 5, nullptr, 16)));
    }
    return ids;
}

int ManualMinimum(const std::vector<HidColl>& collections) {
    int minimum = 5;
    for (const auto& c : collections) {
        if (c.vid == 0x1532 && (c.pid == 0x057C || c.pid == 0x057D)) minimum = std::max(minimum, 300);
        else if (c.vid == 0x046D && c.pid != 0x0ADF) minimum = std::max(minimum, 30);
    }
    return minimum;
}

struct Scope {
    std::vector<HidColl> collections;
    DriverCache cache;
    ReadingHistory history;
    Tick due = 0;
    Tick lastPoll = 0;
    int minimum = 5;
    unsigned missed = 0, unchanged = 0;
    bool charging = false;
    bool present = true;
};
using Scopes = std::map<std::wstring, Scope>;

void UpdateTopology(Scopes& scopes, const std::vector<HidColl>& census, const std::vector<UsbId>& ignored, Tick now) {
    std::map<std::wstring, std::vector<HidColl>> groups;
    std::set<std::wstring> found;
    for (const auto& c : census) groups[Hex4(c.vid) + L":" + c.physical].push_back(c);
    for (auto& [key, collections] : groups) {
        const bool digitizer = std::any_of(collections.begin(), collections.end(), [](const HidColl& c) { return c.page() == 0x0D; });
        if (digitizer) {
            collections.clear();
            continue;
        }
        collections.erase(std::remove_if(collections.begin(), collections.end(), [&](const HidColl& c) {
            return std::find(ignored.begin(), ignored.end(), UsbId{c.vid, c.pid}) != ignored.end();
        }), collections.end());
        std::sort(collections.begin(), collections.end(), [](const HidColl& a, const HidColl& b) { return a.path < b.path; });
        if (collections.empty()) continue;
        found.insert(key);
        auto& scope = scopes[key];
        const bool same = scope.collections.size() == collections.size() &&
                          std::equal(collections.begin(), collections.end(), scope.collections.begin(),
                                     [](const HidColl& a, const HidColl& b) { return a.path == b.path; });
        if (!same) {
            scope.minimum = ManualMinimum(collections);
            scope.collections = std::move(collections);
            scope.cache = {};
            scope.due = scope.lastPoll ? std::max(now, scope.lastPoll + scope.minimum * 1000ull) : now;
        }
        scope.present = true;
    }
    for (auto& [key, scope] : scopes) {
        if (found.count(key)) continue;
        scope.present = false;
        scope.due = Never;
        scope.collections.clear();
        scope.cache = {};
        scope.history.Apply({}, now, false);
    }
}

void PollScope(Scope& scope, const std::wstring& key, int interval) {
    auto devices = PollHidDevices(scope.collections, scope.cache);
    for (auto& d : devices) {
        if (!d.vid) d.vid = scope.collections.front().vid;
        if (d.key.rfind(L"logi:unit:", 0) != 0) d.key += L"@" + key;
        const auto info = std::find_if(scope.collections.begin(), scope.collections.end(),
            [&](const HidColl& c) { return c.vid == d.vid && !c.manufacturer.empty(); });
        if (info != scope.collections.end()) d.maker = info->manufacturer;
    }
    const auto previous = scope.history.items();
    const bool responding = std::any_of(devices.begin(), devices.end(), [](const DeviceStatus& d) {
        return d.connected && !d.asleep && (d.percent >= 0 || !d.levelText.empty() || d.charging);
    });
    const auto now = GetTickCount64();
    scope.history.Apply(std::move(devices), now, true);
    scope.missed = responding ? 0u : std::min(scope.missed + 1, 4u);
    scope.unchanged = SameReadings(previous, scope.history.items()) ? std::min(scope.unchanged + 1, 8u) : 0u;
    scope.charging = std::any_of(scope.history.items().begin(), scope.history.items().end(),
        [](const Reading& r) { return r.device.charging; });
    scope.lastPoll = now;
    scope.due = now + static_cast<Tick>(NextPollSeconds(interval, scope.minimum, scope.missed, scope.unchanged, scope.charging)) * 1000;
}
}

bool Monitor::Start(HWND owner, int seconds) {
    owner_ = owner;
    seconds_ = seconds;
    stop_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    wake_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!stop_ || !wake_) return false;
    worker_.reset(reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, Entry, this, 0, nullptr)));
    return static_cast<bool>(worker_);
}

void Monitor::Wake(unsigned flags) {
    flags_.fetch_or(flags);
    if (wake_) SetEvent(wake_.get());
}

void Monitor::SetInterval(int seconds) {
    seconds_ = seconds;
    Wake(Reconfigure);
}

void Monitor::Stop() {
    if (!worker_) return;
    SetEvent(stop_.get());
    CancelSynchronousIo(worker_.get());
    WaitForSingleObject(worker_.get(), INFINITE);
    worker_.reset();
}

bool Monitor::Take(std::vector<Reading>& readings) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!posted_) return false;
    readings = latest_;
    posted_ = false;
    dirty_ = false;
    return true;
}

void Monitor::Publish(std::vector<Reading> readings) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!SameReadings(latest_, readings)) {
        latest_ = std::move(readings);
        dirty_ = true;
    }
    if (dirty_ && !posted_) posted_ = PostMessageW(owner_, Updated, 0, 0) != FALSE;
}

unsigned __stdcall Monitor::Entry(void* self) {
    static_cast<Monitor*>(self)->Run();
    return 0;
}

void Monitor::Run() {
    SetHidStopEvent(stop_.get());
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    std::vector<HidColl> census;
    Scopes scopes;
    ReadingHistory gamepads;
    Tick scanRetry = Never, gamepadDue = 0, gamepadLast = 0;
    const HANDLE events[]{stop_.get(), wake_.get()};
    while (!HidStopping()) {
        Tick deadline = Never;
        try {
            const auto now = GetTickCount64();
            const auto requests = flags_.exchange(0);
            const int interval = seconds_.load();
            if ((requests & (Topology | Resume)) || now >= scanRetry) {
                if (requests & Resume) census.clear(); // descriptors can change while the PC sleeps
                if (EnumHid(census)) {
                    UpdateTopology(scopes, census, IgnoredUsbIds(), now);
                    scanRetry = Never;
                } else {
                    scanRetry = now + 30000;
                }
                gamepadDue = std::min(gamepadDue, std::max(now, gamepadLast + 5000));
            }
            if (requests & (Refresh | Resume | Reconfigure)) {
                for (auto& [key, scope] : scopes) {
                    if (!scope.present) continue;
                    if (requests & (Refresh | Resume))
                        scope.due = std::min(scope.due, std::max(now, scope.lastPoll + scope.minimum * 1000ull));
                    else
                        scope.due = scope.lastPoll + NextPollSeconds(interval, scope.minimum, scope.missed, scope.unchanged, scope.charging) * 1000ull;
                }
                if (requests & (Refresh | Resume))
                    gamepadDue = std::min(gamepadDue, std::max(now, gamepadLast + 5000));
                else
                    gamepadDue = gamepadLast + std::max(120, interval) * 1000ull;
            }

            std::vector<Reading> combined;
            std::vector<DeviceStatus> hidGamepads;
            for (auto it = scopes.begin(); it != scopes.end() && !HidStopping();) {
                auto& [key, scope] = *it;
                if (scope.present && scope.due <= now) PollScope(scope, key, interval);
                if (!scope.present) {
                    scope.history.Apply({}, now, false);
                    if (scope.history.items().empty()) {
                        it = scopes.erase(it);
                        continue;
                    }
                }
                for (const auto& r : scope.history.items()) {
                    combined.push_back(r);
                    if (r.device.kind == DeviceKind::Gamepad && r.availability == Availability::Current)
                        hidGamepads.push_back(r.device);
                }
                deadline = std::min(deadline, scope.due);
                ++it;
            }
            if (!HidStopping() && gamepadDue <= now) {
                auto devices = PollSystemGamepads(hidGamepads);
                gamepadLast = GetTickCount64();
                gamepads.Apply(std::move(devices), gamepadLast, true);
                gamepadDue = gamepadLast + std::max(120, interval) * 1000ull;
            }
            combined.insert(combined.end(), gamepads.items().begin(), gamepads.items().end());
            // A stable Logitech unit identifier may be seen briefly on both cable and receiver.
            std::stable_sort(combined.begin(), combined.end(), [](const Reading& a, const Reading& b) {
                if (a.device.key != b.device.key) return a.device.key < b.device.key;
                if (a.availability != b.availability) return a.availability < b.availability;
                if (a.stale != b.stale) return !a.stale;
                return a.lastReading > b.lastReading;
            });
            combined.erase(std::unique(combined.begin(), combined.end(), [](const Reading& a, const Reading& b) {
                return a.device.key == b.device.key;
            }), combined.end());
            if (!HidStopping()) Publish(std::move(combined));
            deadline = std::min({deadline, scanRetry, gamepadDue});
        } catch (...) {
            // Keep the last published readings and retry at a bounded interval.
            deadline = GetTickCount64() + 30000;
            scanRetry = deadline;
        }
        if (HidStopping()) break;
        const auto now = GetTickCount64();
        const DWORD timeout = deadline == Never ? INFINITE :
                              deadline > now ? static_cast<DWORD>(std::min<Tick>(deadline - now, INFINITE - 1)) : 0;
        const auto wait = WaitForMultipleObjects(2, events, FALSE, timeout);
        if (wait != WAIT_TIMEOUT && wait != WAIT_OBJECT_0 + 1) break;
    }
    SetHidStopEvent(nullptr);
}
