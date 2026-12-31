#pragma once
#include "capture.h"
#include <mmdeviceapi.h>
#include <audioclient.h>
namespace fc {
class Movie;
class Mixer {
    static constexpr int capacity=sampleRate*2;
    struct Input {
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> reader;
        int64_t next=INT64_MIN;
        std::vector<int16_t> ring;
        bool mic{};
        ~Input();
        void open(IMMDeviceEnumerator*,bool microphone);
        void place(const int16_t* data,UINT32 frames,Ticks time,DWORD flags,Ticks zero,int64_t sent,Result&);
        void pump(Ticks zero,int64_t sent,Result&);
    } system,mic;
    bool enabled=false;
    int64_t sent=0;
#ifdef FC_TEST
    bool testTone=false;
    Input pulses;
    int64_t syntheticPosition=0;
#endif
public:
    void open(const Options&);
    void start();
    void feed(Movie&,Ticks zero,int frames,Result&,bool end=false);
};
}
