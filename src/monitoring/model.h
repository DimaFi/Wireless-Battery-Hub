#pragma once
#include "../devices.h"

enum class Availability { Current, Sleeping, Unavailable, Disconnected };

struct Reading {
    DeviceStatus device;
    Availability availability = Availability::Unavailable;
    bool stale = false;
    std::uint64_t lastReading = 0;
};

int NextPollSeconds(int base, int minimum, unsigned missed, unsigned unchanged, bool charging);
bool SameReadings(const std::vector<Reading>& a, const std::vector<Reading>& b);

class ReadingHistory {
public:
    void Apply(std::vector<DeviceStatus> devices, std::uint64_t now, bool present);
    const std::vector<Reading>& items() const { return items_; }

private:
    std::vector<Reading> items_;
    std::vector<std::uint64_t> lastSeen_;
};
