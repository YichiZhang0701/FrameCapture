#pragma once
#include "base.h"

namespace fc {
#ifdef FC_TEST
int probeOverlay();
int countPanelDifferences(HWND testWindow,HMONITOR monitor,Bounds crop,COLORREF reference);
#endif
struct Options {
    fs::path folder;
    wstring name;
    int frameLimit{}; // Zero leaves manual recording unlimited.
    HMONITOR monitor{};
    Bounds crop;  // Relative to the monitor, in physical pixels.
    bool region=false, loopback=true, mic=false, cursor=true, clicks=false;
    std::function<void()> onStateChange; // Signal only. Never wait on the UI thread.
#ifdef FC_TEST
    HWND fixture{};        // Only in the test binary. Never capture another app in tests.
    bool tone=false;
    bool checkDisplay=false;
#endif
};
struct Result {
    fs::path file;
    std::vector<uint32_t> thumb;
    wstring error;
    SYSTEMTIME local{};
    int width{},height{},frames{},repeats{},late{},maxLagMs{},audioGaps{},audioPackets{};
    int64_t firstFrameMs{},finalizeMs{};
    bool region{},limitReached{};
};
class Capture {
    Handle stopEvent{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    std::thread worker;
    std::atomic<Ticks> stopAt{};
    std::atomic<Ticks> started{};
    std::atomic<bool> ended{};
    Result result;
    void record(const Options&);
public:
    ~Capture() { stop(); join(); }
    void start(Options options);
    void stop() {
        Ticks expected=0;
        if(stopAt.compare_exchange_strong(expected,now())) SetEvent(stopEvent);
    }
    bool stopping() const { return stopAt.load()!=0; }
    Ticks startTime() const { return started.load(); }
    bool done() const { return ended.load(); }
    const Result& join() { if(worker.joinable())worker.join(); return result; }
};
} // namespace fc
