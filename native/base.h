#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace fc {
using Microsoft::WRL::ComPtr;
using std::wstring;
namespace fs = std::filesystem;
using Ticks = int64_t;  // QPC, WASAPI and Media Foundation all expressed as 100 ns.
constexpr Ticks second = 10000000;
constexpr int fps = 60, sampleRate = 48000;
inline uint32_t rateBudget(int w,int h) {
    // A quality target for simple desktops, a bounded write rate for noisy motion.
    return static_cast<uint32_t>(std::clamp<int64_t>(int64_t(w)*h*11,3000000,80000000));
}
inline Ticks frameTime(int64_t n) { return (n * second + fps / 2) / fps; }
inline Ticks now() {
    static const auto hz = [] { LARGE_INTEGER t; QueryPerformanceFrequency(&t); return t.QuadPart; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (t.QuadPart / hz) * second + (t.QuadPart % hz) * second / hz;
}
inline wstring hex(HRESULT hr) {
    wchar_t b[16]; swprintf_s(b,L"0x%08X",static_cast<UINT>(hr)); return b;
}
struct Failure { wstring message; };
[[noreturn]] inline void fail(wstring message) { throw Failure{std::move(message)}; }
inline void check(HRESULT hr, const wchar_t* step) {
    if (FAILED(hr)) fail(wstring(step) + L" (" + hex(hr) + L")");
}
inline void must(BOOL ok, const wchar_t* step) {
    if (!ok) { auto code=GetLastError(); fail(wstring(step)+L" ("+std::to_wstring(code)+L")"); }
}
struct Handle {
    HANDLE h{};
    Handle() = default;
    explicit Handle(HANDLE v) : h(v) {}
    ~Handle() { if (h && h!=INVALID_HANDLE_VALUE) CloseHandle(h); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    operator HANDLE() const { return h; }
};
// Driver-reported H.264 limits on the target GPU are 145×49 to 4096×4096.
// NV12 chroma samples cover 2x2 pixels, so select even dimensions.
constexpr int minW=146,minH=50,maxEdge=4096;
struct Bounds {
    int x{}, y{}, w{}, h{};
    RECT rect() const { return {x,y,x+w,y+h}; }
    bool contains(int px, int py) const { return px>=x && py>=y && px<x+w && py<y+h; }
    bool usable(int width, int height) const {
        return x>=0 && y>=0 && w>=minW && h>=minH && w<=width && h<=height
            && x<=width-w && y<=height-h && !(w&1) && !(h&1);
    }
};
inline MONITORINFOEXW monitorInfo(HMONITOR m) {
    MONITORINFOEXW info{}; info.cbSize = sizeof(info);
    must(GetMonitorInfoW(m,&info),L"无法读取屏幕信息"); return info;
}
inline Bounds screen(HMONITOR m) {
    auto r=monitorInfo(m).rcMonitor;
    return {r.left,r.top,r.right-r.left,r.bottom-r.top};
}
inline HMONITOR primaryMonitor() { return MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY); }
inline wstring timestamp(SYSTEMTIME t) {
    wchar_t b[32];
    swprintf_s(b,L"%02d%02d%02d_%02d-%02d-%02d", t.wYear%100,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);
    return b;
}
inline fs::path publish(const fs::path& temp, const wstring& stem) {
    // No existence-check/rename race and no overwrite, even from a different process.
    for (int i=1; i<=9999; ++i) {
        wchar_t suffix[16]{};
        if(i>1) swprintf_s(suffix,L"_%02d",i);
        auto dest=temp.parent_path()/(stem+suffix+L".mp4");
        if(MoveFileExW(temp.c_str(),dest.c_str(),MOVEFILE_WRITE_THROUGH)) return dest;
        DWORD err=GetLastError();
        if(err!=ERROR_FILE_EXISTS && err!=ERROR_ALREADY_EXISTS)
            fail(L"文件改名失败，已保留在 "+temp.wstring()+L" ("+std::to_wstring(err)+L")");
    }
    fail(L"同名文件过多，已保留在 "+temp.wstring());
}
inline void prepareDirectory(const fs::path& path) {
    std::error_code ec;
    if(path.empty() || !path.is_absolute()) fail(L"请选择有效的保存目录");
    fs::create_directories(path,ec);
    if(ec) fail(L"无法创建保存目录，请重新选择");
    ULARGE_INTEGER free{};
    if(GetDiskFreeSpaceExW(path.c_str(),&free,nullptr,nullptr) && free.QuadPart<128ull*1024*1024)
        fail(L"可用空间不足 128 MB，请更换保存目录");
}
} // namespace fc
