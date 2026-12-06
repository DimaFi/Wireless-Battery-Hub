#pragma once
#include "../core/win_handle.h"
#include "model.h"
#include <atomic>
#include <mutex>

class Monitor {
public:
    static constexpr UINT Updated = WM_APP + 1;
    enum Request : unsigned { Refresh = 1, Topology = 2, Resume = 4, Reconfigure = 8 };

    ~Monitor() { Stop(); }
    bool Start(HWND owner, int seconds);
    void Wake(unsigned flags);
    void SetInterval(int seconds);
    void Stop();
    bool Take(std::vector<Reading>& readings);

private:
    static unsigned __stdcall Entry(void* self);
    void Run();
    void Publish(std::vector<Reading> readings);

    HWND owner_ = nullptr;
    WinHandle stop_, wake_, worker_;
    std::atomic<unsigned> flags_{Topology};
    std::atomic<int> seconds_{120};
    std::mutex mutex_;
    std::vector<Reading> latest_;
    bool posted_ = false;
    bool dirty_ = false;
};
