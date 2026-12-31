#pragma once
#include "library.h"
#include "movie.h"
#include <mutex>
#include <condition_variable>

namespace fc {
using Pixels=std::vector<uint32_t>;
struct ClipRange {
    int first{},end{}; // Exact video frame boundaries, end is exclusive.
    int size()const{return end-first;}
    bool valid(int count)const{return first>=0&&first<end&&end<=count;}
};
struct CutStatus {
    std::atomic<int> completed{};
    std::atomic<bool> cancel{};
    int copied{},encoded{};
#ifdef FC_TEST
    int cancelAfter{}; // Exercise cleanup deterministically after the first writes.
#endif
};
Result saveClip(const Take& take,ClipRange range,CutStatus& status);
Result trimFile(const fs::path& path,ClipRange range,bool region,CutStatus& status);
// The editor owns one interruptible decoder for the exact frame, the nearby
// frame cache and the filmstrip. All media I/O stays off the UI thread.
class StillReader {
    struct State;
    std::unique_ptr<State> state;
    std::thread worker;
public:
    static constexpr int width=960,height=540;
    struct Frame {
        int index=-1;
        std::shared_ptr<const Pixels> pixels;
    };
    enum class Update { Preview, Tile, Failed };
    StillReader(const Take&,int tiles,std::function<void(Update)> notify);
    ~StillReader();
    bool request(int index,bool dragging=false); // A hit is ready to paint immediately.
    void suspend();
    Frame current() const;
    Pixels takeTile(int index);
    bool failed() const;
};
}
