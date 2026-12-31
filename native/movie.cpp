#include "movie.h"

namespace fc {
static ComPtr<IMFMediaType> soundType(bool aac) {
    ComPtr<IMFMediaType> t;
    check(MFCreateMediaType(&t),L"初始化声音格式失败");
    t->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio);
    t->SetGUID(MF_MT_SUBTYPE,aac?MFAudioFormat_AAC:MFAudioFormat_PCM);
    t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,2);
    t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16);
    t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,sampleRate);
    t->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,aac?24000:sampleRate*4);
    if(aac) {
        t->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE,0);
        t->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION,0x29);
    } else {
        t->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT,4);
        t->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT,TRUE);
    }
    return t;
}
void Movie::open(const fs::path& folder,int w,int h,bool sound,const std::vector<uint8_t>& sps) {
    auto file=folder/(L".fc-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(now())+L".partial.mp4");
    check(MFCreateFile(MF_ACCESSMODE_WRITE,MF_OPENMODE_FAIL_IF_EXIST,MF_FILEFLAGS_NONE,file.c_str(),&stream),
          L"无法创建录像，请检查目录写入权限");
    temp=std::move(file);
    ComPtr<IMFAttributes> attr;
    check(MFCreateAttributes(&attr,4),L"初始化 MP4 失败");
    attr->SetGUID(MF_TRANSCODE_CONTAINERTYPE,MFTranscodeContainerType_MPEG4);
    attr->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING,TRUE);
    attr->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS,TRUE);
    check(MFCreateSinkWriterFromURL(nullptr,stream.Get(),attr.Get(),&sink),L"打开 MP4 写入器失败");
    ComPtr<IMFMediaType> t;
    check(MFCreateMediaType(&t),L"初始化视频格式失败");
    t->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video);
    t->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_H264);
    t->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive);
    t->SetUINT32(MF_MT_AVG_BITRATE,rateBudget(w,h));
    t->SetUINT32(MF_MT_MPEG2_PROFILE,100);
    t->SetUINT32(MF_MT_YUV_MATRIX,MFVideoTransferMatrix_BT709);
    t->SetUINT32(MF_MT_VIDEO_PRIMARIES,MFVideoPrimaries_BT709);
    t->SetUINT32(MF_MT_TRANSFER_FUNCTION,MFVideoTransFunc_709);
    t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE,MFNominalRange_16_235);
    MFSetAttributeSize(t.Get(),MF_MT_FRAME_SIZE,w,h);
    MFSetAttributeRatio(t.Get(),MF_MT_FRAME_RATE,fps,1);
    MFSetAttributeRatio(t.Get(),MF_MT_PIXEL_ASPECT_RATIO,1,1);
    check(t->SetBlob(MF_MT_MPEG_SEQUENCE_HEADER,sps.data(),UINT32(sps.size())),L"设置视频头失败");
    check(sink->AddStream(t.Get(),&video),L"添加 H.264 视频轨失败");
    check(sink->SetInputMediaType(video,t.Get(),nullptr),L"设置 H.264 输入失败");
    if(sound) {
        check(sink->AddStream(soundType(true).Get(),&audio),L"添加 AAC 声音轨失败");
        check(sink->SetInputMediaType(audio,soundType(false).Get(),nullptr),L"无法初始化系统 AAC 编码");
    }
    check(sink->BeginWriting(),L"无法开始写入 MP4");
    writing=true;
}
void Movie::write(DWORD index,const void* data,DWORD size,int64_t from,int64_t to,bool key) {
    ComPtr<IMFSample> sample;
    ComPtr<IMFMediaBuffer> block;
    check(MFCreateSample(&sample),L"创建媒体样本失败");
    check(MFCreateMemoryBuffer(size,&block),L"分配媒体缓冲区失败");
    BYTE* p{};
    check(block->Lock(&p,nullptr,nullptr),L"访问媒体缓冲区失败");
    memcpy(p,data,size);
    block->Unlock();
    block->SetCurrentLength(size);
    check(sample->AddBuffer(block.Get()),L"处理媒体样本失败");
    sample->SetSampleTime(from);
    sample->SetSampleDuration(to-from);
    if(key)sample->SetUINT32(MFSampleExtension_CleanPoint,TRUE);
    check(sink->WriteSample(index,sample.Get()),L"保存录像失败，请检查可用空间");
}
void Movie::picture(const void* data,DWORD size,bool key) {
    write(video,data,size,frameTime(videoFrames),frameTime(videoFrames+1),key);
    ++videoFrames;
}
void Movie::samples(const short* data,int count) {
    write(audio,data,DWORD(count*4),audioFrames*second/sampleRate,(audioFrames+count)*second/sampleRate,true);
    audioFrames+=count;
}
fs::path Movie::finish(const wstring& name) {
    writing=false;
    auto hr=sink->Finalize();
    sink.Reset();
    stream->Close();
    stream.Reset();
    if(FAILED(hr)) fail(wstring(disposable?L"保存片段失败 (":L"MP4 封装失败，临时文件已保留 (")+hex(hr)+L")");
    if(!videoFrames) fail(L"未采集到画面");
    disposable=false; // The complete file is recoverable if publication fails.
    auto filename=publish(temp,name);
    temp.clear();
    return filename;
}
Movie::~Movie() {
    if(writing) sink->Finalize();
    sink.Reset();
    if(stream) stream->Close();
    stream.Reset();
    if(!temp.empty() && (!videoFrames||disposable)) DeleteFileW(temp.c_str());
}
}
