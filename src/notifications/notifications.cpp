#include "notifications.h"
#include <algorithm>

std::vector<std::wstring> LowBatteryAlerts::Update(const std::vector<Reading>& visible, bool enabled, int threshold) {
    if (!enabled) {
        Reset();
        return {};
    }
    std::vector<std::wstring> alerts;
    for (const auto& r : visible) {
        const auto& d = r.device;
        if (r.stale || r.availability != Availability::Current || d.percent < 0 || !d.levelText.empty()) continue;
        if (d.percent > threshold && d.percent >= std::min(threshold + 5, 100)) notified_.erase(d.key);
        if (!d.charging && d.percent <= threshold && notified_.insert(d.key).second)
            alerts.push_back(d.name + L" (" + std::to_wstring(d.percent) + L"%)");
    }
    for (auto it = notified_.begin(); it != notified_.end();) {
        const bool present = std::any_of(visible.begin(), visible.end(), [&](const Reading& r) { return r.device.key == *it; });
        if (present) ++it;
        else it = notified_.erase(it);
    }
    return alerts;
}
