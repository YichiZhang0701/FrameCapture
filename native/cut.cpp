#include "cut.h"
#include "encoder.h"

namespace fc {
namespace {
constexpr DWORD videoStream=DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr DWORD audioStream=DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
constexpr int perFrame=sampleRate/fps;
static_assert(perFrame*fps==sampleRate);
using Bytes=std::vector<BYTE>;

struct DecoderRuntime {
    DecoderRuntime(){check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),L"无法启动媒体线程");}
    ~DecoderRuntime(){CoUninitialize();}
};
struct Buffer {
    ComPtr<IMFMediaBuffer> b;
    BYTE* data{};
    DWORD length{};
    explicit Buffer(IMFSample* sample) {
        check(sample->ConvertToContiguousBuffer(&b),L"无法合并视频数据");
        check(b->Lock(&data,nullptr,&length),L"无法读取媒体数据");
    }
    ~Buffer(){if(data)b->Unlock();}
    Buffer(const Buffer&)=delete;
};
struct Reader {
    ComPtr<ID3D11Device> gpu;
    ComPtr<IMFDXGIDeviceManager> manager;
    ComPtr<ID3D11Texture2D> staging;
    ComPtr<IMFSourceReader> source;
    ComPtr<IMFMediaType> native;
    ComPtr<IMFSample> sample;
    DWORD stream{};
    Ticks stamp{};
    bool eof{},sound{};
    int width{},height{};
    Reader(const Take& t,bool audio,bool decode,ID3D11Device* device=nullptr):stream(audio?audioStream:videoStream) {
        ComPtr<IMFAttributes> config;
        check(MFCreateAttributes(&config,2),L"无法创建读取参数");
        config->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN,TRUE);
        if(device) {
            UINT reset{};
            gpu=device;
            check(MFCreateDXGIDeviceManager(&reset,&manager),L"创建视频设备管理器失败");
            check(manager->ResetDevice(device,reset),L"初始化视频设备失败");
            config->SetUnknown(MF_SOURCE_READER_D3D_MANAGER,manager.Get());
            config->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS,TRUE);
        }
        // Full-resolution video is decoded only near the cut and for thumbnails.
        check(MFCreateSourceReaderFromURL(t.path.c_str(),config.Get(),&source),L"无法打开录像，请确认文件仍在原位置");
        check(source->GetNativeMediaType(stream,0,&native),L"无法读取录像格式");
        GUID type{};native->GetGUID(MF_MT_SUBTYPE,&type);
        if(audio) {
            if(type!=MFAudioFormat_AAC||MFGetAttributeUINT32(native.Get(),MF_MT_AUDIO_SAMPLES_PER_SECOND,0)!=sampleRate||
               MFGetAttributeUINT32(native.Get(),MF_MT_AUDIO_NUM_CHANNELS,0)!=2)
                fail(L"声音格式与原录像不符");
        } else {
            UINT32 w{},h{},n{},d{};
            MFGetAttributeSize(native.Get(),MF_MT_FRAME_SIZE,&w,&h);
            MFGetAttributeRatio(native.Get(),MF_MT_FRAME_RATE,&n,&d);
            width=int(w);height=int(h);
            if(type!=MFVideoFormat_H264 || (t.width&&(width!=t.width || height!=t.height)) ||
               w>maxEdge||h>maxEdge||!Bounds{0,0,width,height}.usable(width,height)||
               (d&&std::abs(double(n)/d-fps)>.1))fail(L"文件格式或尺寸已改变，请选择原始录像");
            ComPtr<IMFMediaType> a;
            auto hr=source->GetNativeMediaType(audioStream,0,&a);
            if(FAILED(hr)&&hr!=MF_E_INVALIDSTREAMNUMBER)check(hr,L"无法读取声音轨道");
            sound=SUCCEEDED(hr);
        }
        check(source->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS),FALSE),L"无法选择媒体轨");
        check(source->SetStreamSelection(stream,TRUE),L"无法选择录像轨道");
        if(decode) {
            ComPtr<IMFMediaType> out;
            check(MFCreateMediaType(&out),L"创建解码格式失败");
            out->SetGUID(MF_MT_MAJOR_TYPE,audio?MFMediaType_Audio:MFMediaType_Video);
            out->SetGUID(MF_MT_SUBTYPE,audio?MFAudioFormat_PCM:MFVideoFormat_NV12);
            if(audio) {
                out->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16);
                out->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,sampleRate);
                out->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,2);
                out->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT,4);
                out->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,sampleRate*4);
            }
            check(source->SetCurrentMediaType(stream,nullptr,out.Get()),audio?L"无法解码 AAC":L"无法解码 H.264");
        } else check(source->SetCurrentMediaType(stream,nullptr,native.Get()),L"无法读取 H.264 码流");
    }
    void seek(Ticks target) {
        sample.Reset();eof=false;
        PROPVARIANT p{};
        p.vt=VT_I8;p.hVal.QuadPart=std::max<Ticks>(0,target);
        check(source->SetCurrentPosition(GUID_NULL,p),L"无法定位到所选时间");
    }
    bool next() {
        sample.Reset();
        while(!eof) {
            DWORD flags{};
            check(source->ReadSample(stream,0,nullptr,&flags,&stamp,&sample),L"无法读取录像片段");
            if(flags&MF_SOURCE_READERF_ERROR)fail(L"录像数据损坏");
            eof=(flags&MF_SOURCE_READERF_ENDOFSTREAM)!=0;
            if(sample)return true;
        }
        return false;
    }
    int frame() const {return int((stamp*fps+second/2)/second);}
    bool key() const {return sample&&MFGetAttributeUINT32(sample.Get(),MFSampleExtension_CleanPoint,FALSE);}
    void toFrame(int index,bool jump) {
        if(jump)seek(frameTime(index));
        while(!sample||frame()<index)if(!next())fail(L"录像长度已改变，找不到所选帧");
        if(frame()!=index)fail(L"帧时间与录像记录不匹配");
    }
    Bytes header()const {
        UINT32 n{};
        check(native->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER,&n),L"无法获取 H.264 参数");
        if(!n||n>65536)fail(L"视频头无效");
        Bytes data(n);
        check(native->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER,data.data(),n,nullptr),L"无法读取视频头");
        return data;
    }
    ComPtr<ID3D11Texture2D> surface(UINT& index) const {
        if(!gpu)return {};
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFDXGIBuffer> dx;
        ComPtr<ID3D11Texture2D> texture;
        if(FAILED(sample->GetBufferByIndex(0,&buffer))||FAILED(buffer.As(&dx))||
           FAILED(dx->GetResource(IID_PPV_ARGS(&texture)))||FAILED(dx->GetSubresourceIndex(&index)))return {};
        D3D11_TEXTURE2D_DESC d{};texture->GetDesc(&d);
        if(d.Format!=DXGI_FORMAT_NV12||int(d.Width)<width||int(d.Height)<height)return {};
        return texture;
    }
    void unpack(Bytes& pixels) {
        DWORD n=DWORD(width*height*3/2);
        pixels.resize(n);
        UINT sub{};
        if(auto texture=surface(sub)) {
            if(!staging) {
                D3D11_TEXTURE2D_DESC d{};
                d.Width=width;d.Height=height;d.Format=DXGI_FORMAT_NV12;
                d.SampleDesc.Count=d.ArraySize=d.MipLevels=1;
                d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                check(gpu->CreateTexture2D(&d,nullptr,&staging),L"创建预览表面失败");
            }
            ComPtr<ID3D11DeviceContext> ctx;
            gpu->GetImmediateContext(&ctx);
            D3D11_BOX box{0,0,0,UINT(width),UINT(height),1};
            ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,texture.Get(),sub,&box);
            D3D11_MAPPED_SUBRESOURCE m{};
            check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m),L"无法读取预览画面");
            for(int y=0;y<height*3/2;++y)
                memcpy(pixels.data()+y*width,static_cast<BYTE*>(m.pData)+y*m.RowPitch,width);
            ctx->Unmap(staging.Get(),0);
            return;
        }
        ComPtr<IMFMediaBuffer> block;
        check(sample->ConvertToContiguousBuffer(&block),L"读取图像缓冲失败");
        ComPtr<IMF2DBuffer> plane;
        DWORD bytes{};
        if(SUCCEEDED(block.As(&plane))&&SUCCEEDED(plane->GetContiguousLength(&bytes))&&bytes==n) {
            check(plane->ContiguousCopyTo(pixels.data(),n),L"复制视频帧失败");
        } else {
            Buffer lock(sample.Get());
            if(lock.length==n)memcpy(pixels.data(),lock.data,n);
            else {
                // The system H.264 decoder exposes complete macroblocks for
                // non-aligned crops. Remove padding on BOTH planes before NVENC.
                int pitch=(width+15)&~15,rows=(height+15)&~15;
                if(lock.length!=DWORD(pitch*rows*3/2))fail(L"无法读取画面的有效范围");
                for(int y=0;y<height;++y)memcpy(pixels.data()+y*width,lock.data+y*pitch,width);
                for(int y=0;y<height/2;++y)
                    memcpy(pixels.data()+(height+y)*width,lock.data+(rows+y)*pitch,width);
            }
        }
    }
};
std::unique_ptr<Reader> openPictures(const Take& take,bool accelerated) {
#ifdef FC_TEST
    if(GetEnvironmentVariableW(L"FC_TEST_SOFTWARE",nullptr,0))accelerated=false;
#endif
    if(accelerated&&take.width*take.height>=1280*720) {
        try {
            auto device=makeGPU(true);
            auto reader=std::make_unique<Reader>(take,false,true,device.Get());
            if(reader->next())return reader;
        }catch(const Failure&) {} // Some display drivers do not expose a DXVA decoder.
    }
    return std::make_unique<Reader>(take,false,true);
}
Pixels resize(const Bytes& src,int width,int height,int w,int h,bool fill) {
    // Bilinear sampling on the two NV12 planes avoids turning thin strokes
    // into flashes during scrubbing. No export frame ever passes through RGB.
    Pixels out(w*h,0xff20222c);
    const double scale=fill?std::max(double(w)/width,double(h)/height):std::min(double(w)/width,double(h)/height);
    struct Tap {int a,b,weight;};
    auto axis=[](double at,int count,int stride) {
        double p=std::clamp(at-.5,0.,double(count-1));
        int i=int(p);
        return Tap{i*stride,std::min(i+1,count-1)*stride,int((p-i)*256+.5)};
    };
    auto interpolate=[](const BYTE* data,Tap x,Tap y) {
        auto blend=[&](int i){
            auto p=data+i;
            return p[x.a]*(256-x.weight)+p[x.b]*x.weight;
        };
        return (blend(y.a)*(256-y.weight)+blend(y.b)*y.weight+32768)>>16;
    };
    auto rgb=[](int c){return uint32_t(std::clamp((c+128)>>8,0,255));};
    struct Column {Tap luma,chroma;};
    std::vector<Column> columns(w);
    int first=w,end=0;
    for(int x=0;x<w;++x) {
        auto at=(x+.5-w*.5)/scale+width*.5;
        if(at<0||at>=width)continue;
        columns[x]={axis(at,width,1),axis(at*.5,width/2,2)};
        first=std::min(first,x);end=x+1;
    }
    auto yPlane=src.data(),uvPlane=yPlane+width*height;
    for(int y=0;y<h;++y) {
        auto at=(y+.5-h*.5)/scale+height*.5;
        if(at<0||at>=height)continue;
        auto line=axis(at,height,width),chroma=axis(at*.5,height/2,width);
        for(int x=first;x<end;++x) {
            const auto& col=columns[x];
            int l=298*(interpolate(yPlane,col.luma,line)-16);
            int u=interpolate(uvPlane,col.chroma,chroma)-128;
            int v=interpolate(uvPlane+1,col.chroma,chroma)-128;
            out[y*w+x]=0xff000000u|(rgb(l+459*v)<<16)|(rgb(l-55*u-136*v)<<8)|rgb(l+541*u);
        }
    }
    return out;
}
struct AudioCopy {
    Reader reader;
    int64_t position{};
    std::array<short,perFrame*2> pcm{};
    explicit AudioCopy(const Take& t,int first):reader(t,true,true),position(int64_t(first)*perFrame) {
        if(first>15)reader.seek(frameTime(first-15));
    }
    void write(Movie& movie) {
        auto end=position+perFrame;
        int filled=0;
        pcm.fill(0);
        while(position<end) {
            if(!reader.sample&&!reader.next())break;
            int64_t at=(reader.stamp*sampleRate+second/2)/second;
            Buffer buffer(reader.sample.Get());
            int64_t next=at+buffer.length/4;
            if(next<=position) {reader.sample.Reset();continue;}
            if(at>=end)break;
            if(at>position) {filled+=int(at-position);position=at;}
            int n=int(std::min(end,next)-position);
            memcpy(pcm.data()+2*filled,buffer.data+4*(position-at),4*n);
            filled+=n;position+=n;
            if(next<=position)reader.sample.Reset();
        }
        position=end;
        movie.samples(pcm.data(),perFrame);
    }
};

Bytes normalizedHeader(const Bytes& src) {
    Bytes out;
    for(size_t i=0;i<src.size();++i) {
        // MF returns 3-byte start codes, NVENC uses 4-byte start codes.
        if(i+3<src.size()&&!src[i]&&!src[i+1]&&!src[i+2]&&src[i+3]==1)continue;
        out.push_back(src[i]);
    }
    return out;
}
bool hasIdr(const BYTE* data,size_t n) {
    for(size_t i=0;i+3<n;++i)
        if(!data[i]&&!data[i+1]&&data[i+2]==1&&(data[i+3]&31)==5)return true;
    return false;
}
}
Result saveClip(const Take& t,ClipRange range,CutStatus& status) {
    if(!range.valid(t.frames)||!t.path.is_absolute()||_wcsicmp(t.path.extension().c_str(),L".mp4"))fail(L"请选择有效的裁切范围");
    if(status.cancel.load())fail(L"已取消保存");
    auto stem=t.path.stem().wstring();
    // Reserve space for "_clip_9999.mp4" even after a long F2 rename.
    auto folderChars=t.path.parent_path().wstring().size();
    if(folderChars+16>=MAX_PATH)fail(L"原录像目录过长，请移动到较短的目录");
    auto limit=std::min<size_t>(241,MAX_PATH-folderChars-16);
    if(stem.size()>limit) {
        stem.resize(limit);
        if(stem.back()>=0xd800&&stem.back()<=0xdbff)stem.pop_back();
    }
    DecoderRuntime runtime;
    Media media;
    prepareDirectory(t.path.parent_path());
    // Keep the original stable for all three readers, including while publishing.
    Handle lock(CreateFileW(t.path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
    if(lock.h==INVALID_HANDLE_VALUE)fail(L"无法读取原录像，请检查文件是否已移动或被占用");
    Reader packets(t,false,false);
    packets.toFrame(range.first,range.first>0);
    Bytes header=packets.header(),pixels;
    auto decode=openPictures(t,!packets.key());
    decode->toFrame(range.first,range.first>0);
    decode->unpack(pixels);
    if(status.cancel.load())fail(L"已取消保存");
    Result r;r.width=t.width;r.height=t.height;r.region=t.region;r.frames=range.size();
    r.thumb=resize(pixels,t.width,t.height,156,88,false);
    bool compatible=true;
    auto clean=[&] {
        if(!packets.key())return false;
        Buffer sample(packets.sample.Get());
        return hasIdr(sample.data,sample.length);
    };
    std::unique_ptr<Encoder> encoder;
    if(!clean()) {
        encoder=std::make_unique<Encoder>();
        auto gpu=decode->gpu?decode->gpu:makeGPU();
        auto fresh=encoder->open(gpu.Get(),{0,0,t.width,t.height});
        // Mixing parameter sets from different encoder/driver versions isn't
        // safe in a single avc1 track. In that case encode the selected range.
        compatible=normalizedHeader(header)==normalizedHeader(fresh);
#ifdef FC_TEST
        if(GetEnvironmentVariableW(L"FC_TEST_RECODE",nullptr,0))compatible=false;
        if(!compatible){
            printf("source header: ");for(auto v:header)printf("%02x",v);
            printf("\nencoder header: ");for(auto v:fresh)printf("%02x",v);
            printf("\n");
        }
#endif
        header=std::move(fresh);
    }
    std::unique_ptr<AudioCopy> audio;
    if(packets.sound)audio=std::make_unique<AudioCopy>(t,range.first);
    Movie movie(true);
    movie.open(t.path.parent_path(),t.width,t.height,!!audio,header);
    for(int i=range.first;i<range.end;++i) {
        if(status.cancel.load())fail(L"已取消保存");
        if(i!=range.first&&compatible)packets.toFrame(i,false);
        if(encoder&&compatible&&i>range.first&&clean()) {
            encoder->finish(movie);
            encoder.reset();
        }
        if(encoder) {
            if(i!=range.first)decode->toFrame(i,false);
            UINT sub{};
            if(auto surface=decode->surface(sub))encoder->pushSurface(surface.Get(),sub,movie);
            else {
                if(i!=range.first)decode->unpack(pixels);
                encoder->pushNV12(pixels.data(),movie);
            }
            ++status.encoded;
        } else {
            if(decode)decode.reset();
            Buffer packet(packets.sample.Get());
            movie.picture(packet.data,packet.length,packets.key());
            ++status.copied;
        }
        if(audio)audio->write(movie);
        status.completed.store(i-range.first+1);
#ifdef FC_TEST
        if(status.cancelAfter==i-range.first+1)status.cancel=true;
#endif
    }
    if(encoder)encoder->finish(movie);
    if(status.cancel.load())fail(L"已取消保存");
    GetLocalTime(&r.local);
    r.file=movie.finish(stem+L"_clip");
    return r;
}
// A CLI input may have been moved or may come from another machine. Inspect
// the actual video stream. AAC padding can extend the container past the last
// picture, so use the duration only as a seek hint and read the packet tail.
Result trimFile(const fs::path& path,ClipRange range,bool region,CutStatus& status) {
    Handle lock(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
    if(lock.h==INVALID_HANDLE_VALUE)fail(L"无法读取原录像，请检查路径和文件占用");
    Take t{};
    t.path=path;t.region=region;
    {
        DecoderRuntime runtime;
        Media media;
        Reader stream(t,false,false);
        t.width=stream.width;t.height=stream.height;
        PROPVARIANT length{};
        check(stream.source->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE),MF_PD_DURATION,&length),
              L"无法读取视频长度");
        const auto duration=length.vt==VT_UI8?length.uhVal.QuadPart:0;
        PropVariantClear(&length);
        if(!duration||duration>UINT64(frameTime(INT_MAX-1)))fail(L"无效的视频长度");
        if(duration>2*second)stream.seek(Ticks(duration)-2*second);
        while(stream.next()) {
            if(status.cancel.load())fail(L"已取消保存");
            if(stream.stamp<0||stream.stamp>frameTime(INT_MAX-1))fail(L"无效的视频帧时间");
            t.frames=stream.frame()+1;
        }
    }
    if(range.end<0)range.end=t.frames;
    return saveClip(t,range,status);
}
struct StillReader::State {
    // 16 RGB previews occupy less than 32 MiB even for a 4K original. A
    // shared reference lets paint use a hit without copying it under the lock.
    struct Slot { Frame frame; uint64_t use{}; };
    struct Request {
        int index=-1,step{};
        bool dragging{};
        uint64_t serial{},gesture{};
    } wanted;
    std::array<Slot,16> cache{};
    uint64_t clock{};
    Frame visible;
    std::vector<Pixels> tiles;
    std::mutex gate;
    std::condition_variable wake;
    bool quit{},failed{};

    explicit State(int count):tiles(count) {}
    // Caller holds gate. No decoding, resizing or window calls under gate.
    Slot* find(int index) {
        for(auto& slot:cache)if(slot.frame.index==index&&slot.frame.pixels)return &slot;
        return nullptr;
    }
    void put(Frame frame) {
        Slot* oldest=nullptr;
        for(auto& slot:cache) {
            if(slot.frame.index==frame.index) {oldest=&slot;break;}
            if(slot.frame.index==wanted.index&&slot.frame.pixels)continue;
            if(!oldest||slot.use<oldest->use)oldest=&slot;
        }
        *oldest={std::move(frame),++clock};
    }
    bool select(int index,bool dragging) {
        std::lock_guard lock(gate);
        auto slot=find(index);
        if(slot) {
            visible=slot->frame;
            slot->use=++clock;
        }
        if(wanted.index==index&&wanted.dragging==dragging)return slot!=nullptr;
        bool start=dragging&&!wanted.dragging;
        int step=index>=0&&wanted.index>=0&&!start?index-wanted.index:0;
        bool reversed=step&&wanted.step&&((step<0)!=(wanted.step<0));
        // Keep the last completed preview available to paint through a burst
        // of misses. An exact hit takes priority over anything still in flight.
        if(!dragging||start||slot||reversed) {
            ++wanted.gesture;
            if(!slot)visible={};
        }
        if(step||start||index<0)wanted.step=step;
        wanted.index=index;
        wanted.dragging=dragging;
        ++wanted.serial;
        wake.notify_one();
        return slot!=nullptr;
    }
    bool stale(const Request& job,bool foreground) {
        std::lock_guard lock(gate);
        if(quit)return true;
        if(wanted.serial==job.serial)return false;
        // Keep delivering progress during a long drag even if cursor events
        // arrive faster than the decoder. Never do this after release.
        if(!job.dragging||!wanted.dragging)return true;
        if(foreground)return wanted.gesture!=job.gesture;
        // Allow a sequential refill to continue while nearby hits are
        // satisfying the cursor. A miss always takes priority over prefetch.
        return !find(wanted.index)||std::abs(wanted.index-job.index)>12||
               (job.step&&wanted.step&&((job.step<0)!=(wanted.step<0)));
    }

    void run(const Take& take,const std::function<void(Update)>& notify) {
        DecoderRuntime runtime;
        Media media;
        auto source=openPictures(take,true);
        auto& decoder=*source;
        Bytes pixels;
        uint64_t handled=0;
        int tile=0;
        const int count=int(tiles.size());
        while(true) {
            Request job;
            bool hit;
            {
                std::unique_lock lock(gate);
                wake.wait(lock,[&]{return quit||(wanted.index>=0&&wanted.serial!=handled);});
                if(quit)return;
                job=wanted;handled=job.serial;
                hit=find(job.index)!=nullptr;
            }
            auto read=[&](int index,bool foreground) {
                if(stale(job,foreground))return false;
                bool jump=decoder.sample?(decoder.frame()>index||index-decoder.frame()>fps)
                                          :index!=0||decoder.eof;
                if(jump)decoder.seek(frameTime(index));
                while(!decoder.sample||decoder.frame()<index) {
                    if(!decoder.next())fail(L"找不到指定帧");
                    if(stale(job,foreground))return false;
                }
                if(decoder.frame()!=index)fail(L"预览时间不连续");
                decoder.unpack(pixels);
                return !stale(job,foreground);
            };
            auto render=[&](int index,bool foreground) {
                if(!read(index,foreground))return false;
                Frame frame{index,std::make_shared<const Pixels>(
                    resize(pixels,take.width,take.height,width,height,false))};
                bool show=false;
                {
                    std::lock_guard lock(gate);
                    if(quit)return false;
                    put(frame);
                    bool progress=foreground&&job.dragging&&wanted.dragging&&
                        job.gesture==wanted.gesture&&visible.index!=wanted.index;
                    show=wanted.index==index||(progress&&(index==job.index||index>wanted.index));
                    if(show)visible=std::move(frame);
                }
                if(show)notify(Update::Preview);
                return true;
            };
            const int at=job.index;
            const int stride=job.dragging&&std::abs(job.step)<=6?std::max(1,std::abs(job.step)):1;
            if(!hit) {
                // On a short backward miss that requires a seek, land a few
                // frames early. One forward decode supplies the next steps.
                // If the cursor catches up with that span, stop there.
                if(job.dragging&&job.step<0&&job.step>=-6&&decoder.sample&&decoder.frame()>at) {
                    bool superseded=false;
                    try {
                        for(int i=at-3*stride;i<at;i+=stride) {
                            if(i<0)continue;
                            {
                                std::lock_guard lock(gate);
                                if(find(i))continue;
                            }
                            if(!render(i,true)) {superseded=true;break;}
                            std::lock_guard lock(gate);
                            if(wanted.index<=i) {superseded=true;break;}
                        }
                    } catch(const Failure&) {} // Optional look-behind only.
                    if(superseded)continue;
                }
                if(!render(at,true))continue;
            }

            // A short debounce prevents an unrelated seek while stepping or
            // jumping across the strip. Refill nearby hits without a delay.
            if(!job.dragging||!hit||std::abs(job.step)>6) {
                std::unique_lock lock(gate);
                if(wake.wait_for(lock,std::chrono::milliseconds(6),
                     [&]{return quit||wanted.serial!=handled;}))continue;
            }
            // Decode a missing span in forward order, including when preparing
            // the frames behind the cursor. Refill in batches instead of
            // seeking back to a keyframe for each single backward step.
            auto warm=[&](int start,int end,int stride=1) {
                for(int i=start;i<=end;i+=stride) {
                    if(i<0||i>=take.frames)continue;
                    {
                        std::lock_guard lock(gate);
                        if(quit)return false;
                        if(find(i))continue;
                    }
                    if(!render(i,false))return false;
                }
                return true;
            };
            auto needs=[&](int first,int step,int n) {
                std::lock_guard lock(gate);
                for(int i=0;i<n;++i,first+=step)
                    if(first>=0&&first<take.frames&&!find(first))return true;
                return false;
            };
            try {
                if(at==0) {
                    // The two handles start at opposite ends of the file.
                    if(!warm(1,4)||!warm(std::max(0,take.frames-10),take.frames-1))continue;
                } else {
                    const bool back=job.step<0||at==take.frames-1;
                    const int behind=back?10:4,ahead=back?3:8;
                    auto earlier=[&] {
                        return !needs(at-stride,-stride,back?4:2)||
                                warm(at-behind*stride,at-stride,stride);
                    };
                    auto later=[&] {
                        return !needs(at+stride,stride,back?1:3)||
                                warm(at+stride,at+ahead*stride,stride);
                    };
                    if(back) {if(!earlier()||!later())continue;}
                    else if(!later()||!earlier())continue;
                }
            } catch(const Failure&) {
                // A speculative frame is optional. Keep serving exact seeks.
            }
            if(job.dragging)continue;
            // Filmstrip work is last and can yield at any decoded sample.
            // Reusing the reader avoids opening a second GPU/decoder on entry.
            try {
                while(tile<count) {
                    int i=int(int64_t(2*tile+1)*take.frames/(2*count));
                    if(!read(i,false))break;
                    auto image=resize(pixels,take.width,take.height,160,112,true);
                    {
                        std::lock_guard lock(gate);
                        if(quit)return;
                        tiles[tile++]=std::move(image);
                    }
                    notify(Update::Tile);
                }
            } catch(const Failure&) {tile=count;} // The filmstrip is optional.
        }
    }
};

StillReader::StillReader(const Take& take,int tiles,std::function<void(Update)> notify)
    :state(std::make_unique<State>(tiles)) {
    worker=std::thread([s=state.get(),take,notify=std::move(notify)] {
        try {s->run(take,notify);}
        catch(...) {
            {
                std::lock_guard lock(s->gate);
                if(s->quit)return;
                s->failed=true;
            }
            notify(Update::Failed);
        }
    });
}
StillReader::~StillReader() {
    {
        std::lock_guard lock(state->gate);
        state->quit=true;
    }
    state->wake.notify_one();
    if(worker.joinable())worker.join();
}
bool StillReader::request(int index,bool dragging) {return state->select(index,dragging);}
void StillReader::suspend() {state->select(-1,false);}
StillReader::Frame StillReader::current() const {
    std::lock_guard lock(state->gate);
    return state->visible;
}
Pixels StillReader::takeTile(int index) {
    std::lock_guard lock(state->gate);
    return std::move(state->tiles[index]);
}
bool StillReader::failed() const {
    std::lock_guard lock(state->gate);
    return state->failed;
}
} // namespace fc
