#pragma once
#include "base.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

namespace fc {
struct Media {
    Media() { check(MFStartup(MF_VERSION),L"系统媒体组件启动失败"); }
    ~Media() { MFShutdown(); }
};

class Movie {
    fs::path temp;
    ComPtr<IMFByteStream> stream;
    ComPtr<IMFSinkWriter> sink;
    DWORD video{}, audio{};
    bool writing=false;
    bool disposable{};
    int64_t videoFrames{},audioFrames{};
    void write(DWORD index, const void* data, DWORD size, int64_t from, int64_t to, bool key);
public:
    explicit Movie(bool discardIncomplete=false):disposable(discardIncomplete){}
    void open(const fs::path& folder,int w,int h,bool sound,const std::vector<uint8_t>& sps);
    void picture(const void* data, DWORD size, bool key);
    void samples(const short* data, int count);
    fs::path finish(const wstring& name);
    ~Movie();
};
}
