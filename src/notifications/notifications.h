#pragma once
#include "../monitoring/model.h"
#include <set>

class LowBatteryAlerts {
public:
    std::vector<std::wstring> Update(const std::vector<Reading>& visible, bool enabled, int threshold);
    void Reset() { notified_.clear(); }

private:
    std::set<std::wstring> notified_;
};
