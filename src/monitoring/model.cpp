#include "model.h"
#include <algorithm>
#include <tuple>

namespace {
bool HasLevel(const DeviceStatus& d) { return d.percent >= 0 || !d.levelText.empty(); }

auto DisplayFields(const Reading& r) {
    const auto& d = r.device;
    return std::tie(d.key, d.name, d.maker, d.via, d.kind, d.percent, d.levelText,
                    d.charging, d.detail, r.availability, r.stale);
}
}

int NextPollSeconds(int base, int minimum, unsigned missed, unsigned unchanged, bool charging) {
    base = std::clamp(base, 30, 1800);
    if (missed) return std::max({minimum, 300, std::min(1800, base * (1 << std::min(missed, 4u)))});
    if (charging) return std::max(minimum, base / 2);
    return std::max(minimum, std::min(1800, base * (1 << std::min(unchanged / 4, 2u))));
}

bool SameReadings(const std::vector<Reading>& a, const std::vector<Reading>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
        [](const Reading& x, const Reading& y) { return DisplayFields(x) == DisplayFields(y); });
}

void ReadingHistory::Apply(std::vector<DeviceStatus> devices, std::uint64_t now, bool present) {
    std::vector<Reading> next;
    std::vector<std::uint64_t> seen;
    next.reserve(items_.size() + devices.size());
    seen.reserve(next.capacity());
    for (auto& d : devices) {
        if (d.key.empty() || !present) continue;
        if (std::any_of(next.begin(), next.end(), [&](const Reading& r) { return r.device.key == d.key; })) continue;
        if (d.percent < 0 || d.percent > 100) d.percent = -1;
        const auto prior = std::find_if(items_.begin(), items_.end(), [&](const Reading& r) { return r.device.key == d.key; });
        const auto state = !d.connected ? Availability::Disconnected :
                           d.asleep ? Availability::Sleeping : Availability::Current;
        const bool valid = state == Availability::Current && HasLevel(d);
        std::uint64_t at = valid ? now : 0;
        if (!valid) {
            d.percent = -1;
            d.levelText.clear();
            if (prior != items_.end() && HasLevel(prior->device)) {
                d.percent = prior->device.percent;
                d.levelText = prior->device.levelText;
                at = prior->lastReading;
            }
        }
        if (!d.connected && prior == items_.end()) continue;
        if (state != Availability::Current) d.charging = false;
        const bool stale = !valid && HasLevel(d);
        const auto priorSeen = prior == items_.end() ? now : lastSeen_[prior - items_.begin()];
        const auto lastSeen = (valid || (state == Availability::Current && d.charging)) ? now : priorSeen;
        const auto limit = static_cast<std::uint64_t>(std::max(900, d.graceSec)) * 1000;
        if (state == Availability::Disconnected && now - lastSeen >= limit) continue;
        if (stale && now - at >= limit) {
            d.percent = -1;
            d.levelText.clear();
            at = 0;
        }
        const bool kept = stale && HasLevel(d);
        next.push_back({std::move(d), state, kept, at});
        seen.push_back(lastSeen);
    }

    for (std::size_t i = 0; i < items_.size(); ++i) {
        const auto& old = items_[i];
        if (std::any_of(devices.begin(), devices.end(), [&](const DeviceStatus& d) { return d.key == old.device.key; }))
            continue;
        if (std::any_of(next.begin(), next.end(), [&](const Reading& r) { return r.device.key == old.device.key; }))
            continue;
        const auto retention = static_cast<std::uint64_t>(std::max(900, old.device.graceSec)) * 1000;
        if (now - lastSeen_[i] >= retention) continue;
        next.push_back(old);
        auto& retained = next.back();
        retained.availability = present ? Availability::Unavailable : Availability::Disconnected;
        retained.device.charging = false;
        retained.device.detail.clear();
        retained.stale = HasLevel(retained.device);
        seen.push_back(lastSeen_[i]);
    }
    items_ = std::move(next);
    lastSeen_ = std::move(seen);
}
