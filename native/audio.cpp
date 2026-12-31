#include "audio.h"
#include "movie.h"

namespace fc {
Mixer::Input::~Input() { if(client) client->Stop(); }
void Mixer::Input::open(IMMDeviceEnumerator* devices,bool microphone) {
    mic=microphone;
    ComPtr<IMMDevice> endpoint;
    check(devices->GetDefaultAudioEndpoint(mic?eCapture:eRender,eConsole,&endpoint),
          mic?L"未找到默认麦克风，请检查设备或关闭麦克风":L"未找到默认播放设备，请检查设备或关闭系统声音");
    check(endpoint->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,
          reinterpret_cast<void**>(client.GetAddressOf())),L"无法访问音频设备");
    WAVEFORMATEX fmt{WAVE_FORMAT_PCM,2,sampleRate,sampleRate*4,4,16,0};
    const DWORD flags=AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
        |(mic?0:AUDCLNT_STREAMFLAGS_LOOPBACK);
    check(client->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,second/2,0,&fmt,nullptr),
          mic?L"无法启用麦克风，请检查权限或关闭麦克风":L"无法采集系统播放声音，请检查默认播放设备");
    check(client->GetService(IID_PPV_ARGS(&reader)),L"无法创建音频输入");
    ring.resize(2*capacity);
}
void Mixer::start() {
    // Don't collect samples while the driver, capture session or file is
    // still being prepared. Both clients stay on the capture thread.
    if(system.client)check(system.client->Start(),L"系统声音启动失败");
    if(mic.client)check(mic.client->Start(),L"麦克风启动失败");
}
void Mixer::open(const Options& o) {
    enabled=o.loopback || o.mic;
#ifdef FC_TEST
    testTone=o.tone;
    enabled=enabled||testTone;
    if(testTone)pulses.ring.resize(2*capacity);
#endif
    if(!enabled) return;
    ComPtr<IMMDeviceEnumerator> devices;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&devices)),L"系统音频不可用");
    if(o.loopback)system.open(devices.Get(),false);
    if(o.mic)mic.open(devices.Get(),true);
}
// The loopback endpoint can return no packets at all during silence. Place each
// packet on the same QPC timeline as the video, leaving silence in the holes.
// Small timing jitter must not introduce discontinuities inside continuous audio.
void Mixer::Input::pump(Ticks zero,int64_t sent,Result& stats) {
    if(!reader)return;
    for(;;) {
        BYTE* buf=nullptr;
        UINT32 frames=0;
        DWORD flags=0;
        UINT64 qpc=0;
        auto hr=reader->GetBuffer(&buf,&frames,&flags,nullptr,&qpc);
        if(hr==AUDCLNT_S_BUFFER_EMPTY)break;
        check(hr,mic?L"麦克风已断开":L"播放设备已断开");
        ++stats.audioPackets;
        place(reinterpret_cast<const short*>(buf),frames,Ticks(qpc),flags,zero,sent,stats);
        check(reader->ReleaseBuffer(frames),L"读取声音失败");
    }
}
void Mixer::Input::place(const int16_t* pcm,UINT32 frames,Ticks qpc,DWORD flags,Ticks zero,int64_t sent,Result& stats) {
        int64_t position=((qpc-zero)*sampleRate)/second;
        if((flags&AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) || !qpc)
            position=next==INT64_MIN ? ((now()-zero)*sampleRate)/second-frames : next;
        if(next!=INT64_MIN && std::abs(position-next)<sampleRate/200)position=next;
        else if(next!=INT64_MIN && flags&AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY)++stats.audioGaps;
        next=position+frames;
        if(!(flags&AUDCLNT_BUFFERFLAGS_SILENT) && pcm) {
            int64_t start=std::max(position,sent);
            auto stop=std::min(next,sent+capacity);
            while(start<stop) {
                int offset=int(start%capacity);
                int n=int(std::min<int64_t>(stop-start,capacity-offset));
                memcpy(ring.data()+2*offset,pcm+2*(start-position),n*4);
                start+=n;
            }
        }
}
void Mixer::feed(Movie& movie,Ticks zero,int frames,Result& stats,bool end) {
    if(!enabled)return;
    system.pump(zero,sent,stats);
    mic.pump(zero,sent,stats);
#ifdef FC_TEST
    // Schedule 10 ms packets separated by long loopback gaps. Test the same
    // ring, timestamp mapping and silence handling as real endpoint packets.
    if(testTone) {
        while(syntheticPosition<int64_t(frames)*(sampleRate/fps)) {
            int pos=int(syntheticPosition%sampleRate);
            if(pos<2400) {
                short chunk[960];
                for(int k=0;k<480;++k)chunk[2*k]=chunk[2*k+1]=short(7000*sin((pos+k)*6.283185307179586*880/sampleRate));
                pulses.place(chunk,480,zero+syntheticPosition*second/sampleRate,0,zero,sent,stats);
            }
            syntheticPosition+=480;
        }
    }
#endif
    const int64_t to=int64_t(frames)*(sampleRate/fps)-(end?0:sampleRate/10);
    std::array<int16_t,2*1600> pcm;
    // Output no more than a few blocks at a time. The 100 ms cushion accounts
    // for device packet latency, it does not shift the timestamps of the sound.
    while(sent<to) {
        int index=int(sent%capacity);
        int n=int(std::min<int64_t>(std::min(capacity-index,1600),to-sent));
        if(!end && n<1600)break;
        auto mix=[&](Input& src,int i) {
            if(src.ring.empty())return 0;
            auto& sample=src.ring[2*index+i];
            int v=sample;sample=0;return v;
        };
        for(int i=0;i<2*n;++i) {
            int v=mix(system,i)+mix(mic,i);
#ifdef FC_TEST
            if(testTone)v=mix(pulses,i);
#endif
            pcm[i]=int16_t(std::clamp(v,-32768,32767));
        }
        movie.samples(pcm.data(),n);
        sent+=n;
    }
}
}
