#include "encoder.h"
#include <d3d11_4.h>
#include "movie.h"
#include "vertex.inc"
#include "luma.inc"
#include "chroma.inc"
#include "preview.inc"

namespace fc {
ComPtr<ID3D11Device> makeGPU(bool video) {
    ComPtr<IDXGIFactory1> factory;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),L"无法访问显卡");
    for(UINT i=0;;++i) {
        ComPtr<IDXGIAdapter1> adapter;
        if(FAILED(factory->EnumAdapters1(i,&adapter)))break;
        DXGI_ADAPTER_DESC1 desc{};adapter->GetDesc1(&desc);
        if(desc.VendorId!=0x10DE || (desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        ComPtr<ID3D11Device> gpu;
        check(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT|(video?D3D11_CREATE_DEVICE_VIDEO_SUPPORT:0),
            nullptr,0,D3D11_SDK_VERSION,&gpu,nullptr,nullptr),
            L"创建 NVIDIA 图形设备失败");
        ComPtr<ID3D11Multithread> lock;
        if(SUCCEEDED(gpu.As(&lock)))lock->SetMultithreadProtected(TRUE);
        return gpu;
    }
    fail(L"本版需要支持 NVENC 的 NVIDIA 显卡");
}
void Encoder::nv(NVENCSTATUS s,const wchar_t* step) {
    if(s!=NV_ENC_SUCCESS) fail(wstring(step)+L" (NVENC "+std::to_wstring(int(s))+L")");
}
std::vector<uint8_t> Encoder::open(ID3D11Device* gpu, Bounds crop) {
    area=crop;
    device=gpu;
    device->GetImmediateContext(&ctx);
    dll=LoadLibraryExW(L"nvEncodeAPI64.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!dll) fail(L"未找到 NVIDIA 显卡编码驱动");
    using Entry=NVENCSTATUS(NVENCAPI*)(NV_ENCODE_API_FUNCTION_LIST*);
    auto api=reinterpret_cast<Entry>(GetProcAddress(dll,"NvEncodeAPICreateInstance"));
    if(!api) fail(L"请更新 NVIDIA 显卡驱动");
    fn.version=NV_ENCODE_API_FUNCTION_LIST_VER;
    nv(api(&fn),L"加载 NVENC 失败，请更新显卡驱动");
    NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS opt{};
    opt.version=NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
    opt.deviceType=NV_ENC_DEVICE_TYPE_DIRECTX;
    opt.device=gpu;
    opt.apiVersion=NVENCAPI_VERSION;
    nv(fn.nvEncOpenEncodeSessionEx(&opt,&session),L"无法使用 NVENC，请检查显卡驱动和正在进行的编码任务");

    NV_ENC_INITIALIZE_PARAMS init{};
    init.version=NV_ENC_INITIALIZE_PARAMS_VER;
    init.encodeGUID=NV_ENC_CODEC_H264_GUID;
    init.presetGUID=NV_ENC_PRESET_P3_GUID;
    init.tuningInfo=NV_ENC_TUNING_INFO_LOW_LATENCY;
    init.encodeWidth=init.darWidth=crop.w;
    init.encodeHeight=init.darHeight=crop.h;
    init.frameRateNum=fps; init.frameRateDen=1;
    init.enableEncodeAsync=1;
    init.enablePTD=1;

    NV_ENC_PRESET_CONFIG preset{};
    preset.version=NV_ENC_PRESET_CONFIG_VER;
    preset.presetCfg.version=NV_ENC_CONFIG_VER;
    nv(fn.nvEncGetEncodePresetConfigEx(session,init.encodeGUID,init.presetGUID,init.tuningInfo,&preset),
       L"读取编码预设失败");
    auto& cfg=preset.presetCfg;
    cfg.profileGUID=NV_ENC_H264_PROFILE_HIGH_GUID;
    cfg.gopLength=fps;
    cfg.frameIntervalP=1;
    cfg.rcParams={};
    auto& rc=cfg.rcParams;
    rc.version=NV_ENC_RC_PARAMS_VER;
    rc.rateControlMode=NV_ENC_PARAMS_RC_VBR;
    rc.targetQuality=19;
    rc.averageBitRate=rateBudget(crop.w,crop.h);
    rc.maxBitRate=rc.averageBitRate*8/5;
    rc.vbvBufferSize=rc.maxBitRate;
    rc.multiPass=NV_ENC_MULTI_PASS_DISABLED;
    auto& h=cfg.encodeCodecConfig.h264Config;
    h.idrPeriod=fps;
    h.repeatSPSPPS=0;
    h.chromaFormatIDC=1;
    h.sliceMode=0;
    h.sliceModeData=0;
    auto& v=h.h264VUIParameters;
    v.videoSignalTypePresentFlag=1;
    v.videoFormat=NV_ENC_VUI_VIDEO_FORMAT_UNSPECIFIED;
    v.videoFullRangeFlag=0;
    v.colourDescriptionPresentFlag=1;
    v.colourPrimaries=NV_ENC_VUI_COLOR_PRIMARIES_BT709;
    v.transferCharacteristics=NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
    v.colourMatrix=NV_ENC_VUI_MATRIX_COEFFS_BT709;
    init.encodeConfig=&cfg;
    nv(fn.nvEncInitializeEncoder(session,&init),L"无法创建录制编码器，请检查录制尺寸");
    std::vector<uint8_t> sps(4096);
    uint32_t bytes{};
    NV_ENC_SEQUENCE_PARAM_PAYLOAD header{};
    header.version=NV_ENC_SEQUENCE_PARAM_PAYLOAD_VER;
    header.spsppsBuffer=sps.data();
    header.inBufferSize=UINT(sps.size());
    header.outSPSPPSPayloadSize=&bytes;
    nv(fn.nvEncGetSequenceParams(session,&header),L"读取编码参数失败");
    sps.resize(bytes);

    initShaders();
    for(auto& s:ring) initSlot(s);
    return sps;
}
void Encoder::initShaders() {
    check(device->CreateVertexShader(g_vertex,sizeof(g_vertex),nullptr,&vs),L"初始化画面处理失败");
    check(device->CreatePixelShader(g_luma,sizeof(g_luma),nullptr,&yps),L"初始化亮度转换失败");
    check(device->CreatePixelShader(g_chroma,sizeof(g_chroma),nullptr,&uvps),L"初始化色度转换失败");
    check(device->CreatePixelShader(g_preview,sizeof(g_preview),nullptr,&smallps),L"初始化缩略图失败");
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD=D3D11_FLOAT32_MAX;
    check(device->CreateSamplerState(&sd,&sampler),L"初始化采样器失败");
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth=48;
    bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    check(device->CreateBuffer(&bd,nullptr,&params),L"初始化颜色转换失败");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=156;d.Height=88;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;
    check(device->CreateTexture2D(&d,nullptr,&thumbTex),L"创建缩略图失败");
    check(device->CreateRenderTargetView(thumbTex.Get(),nullptr,&smallTarget),L"创建缩略图视图失败");
    d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.BindFlags=0;
    check(device->CreateTexture2D(&d,nullptr,&readable),L"创建缩略图缓冲区失败");
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs.Get(),nullptr,0);
    ctx->PSSetConstantBuffers(0,1,params.GetAddressOf());
    ctx->PSSetSamplers(0,1,sampler.GetAddressOf());
}
void Encoder::initSlot(Slot& s) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width=area.w; d.Height=area.h;
    d.Format=DXGI_FORMAT_NV12;
    d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;
    check(device->CreateTexture2D(&d,nullptr,&s.nv12),L"创建显卡编码表面失败");
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    view.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
    view.Format=DXGI_FORMAT_R8_UNORM;
    check(device->CreateRenderTargetView(s.nv12.Get(),&view,&s.y),L"创建亮度视图失败");
    view.Format=DXGI_FORMAT_R8G8_UNORM;
    check(device->CreateRenderTargetView(s.nv12.Get(),&view,&s.uv),L"创建色度视图失败");
    NV_ENC_REGISTER_RESOURCE r{};
    r.version=NV_ENC_REGISTER_RESOURCE_VER;
    r.resourceType=NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
    r.resourceToRegister=s.nv12.Get();
    r.width=area.w; r.height=area.h;
    r.bufferFormat=NV_ENC_BUFFER_FORMAT_NV12;
    r.bufferUsage=NV_ENC_INPUT_IMAGE;
    nv(fn.nvEncRegisterResource(session,&r),L"映射显卡编码表面失败");
    s.registered=r.registeredResource;
    NV_ENC_CREATE_BITSTREAM_BUFFER b{};
    b.version=NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
    nv(fn.nvEncCreateBitstreamBuffer(session,&b),L"创建码流缓冲失败");
    s.output=b.bitstreamBuffer;
    s.ready.h=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    must(s.ready.h!=nullptr,L"创建同步事件失败");
    NV_ENC_EVENT_PARAMS evt{};
    evt.version=NV_ENC_EVENT_PARAMS_VER;
    evt.completionEvent=s.ready;
    nv(fn.nvEncRegisterAsyncEvent(session,&evt),L"启用异步编码失败");
    s.eventRegistered=true;
}
void Encoder::draw(ID3D11RenderTargetView* target,ID3D11PixelShader* shader,int w,int h) {
    D3D11_VIEWPORT vp={0,0,float(w),float(h),0,1};
    ctx->RSSetViewports(1,&vp);
    ctx->PSSetShader(shader,nullptr,0);
    ctx->OMSetRenderTargets(1,&target,nullptr);
    ctx->Draw(3,0);
}

void Encoder::convert(ID3D11Texture2D* tex,Slot& slot,Click click) {
    D3D11_TEXTURE2D_DESC d{};
    tex->GetDesc(&d);
    if(!(d.BindFlags&D3D11_BIND_SHADER_RESOURCE)) {
        if(!copy) {
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            d.MiscFlags=0; d.Usage=D3D11_USAGE_DEFAULT; d.CPUAccessFlags=0;
            check(device->CreateTexture2D(&d,nullptr,&copy),L"创建显卡中转纹理失败");
        }
        ctx->CopyResource(copy.Get(),tex);
        tex=copy.Get();
    }
    if(tex!=cached.Get()) {
        cached=tex;
        check(device->CreateShaderResourceView(tex,nullptr,source.ReleaseAndGetAddressOf()),L"读取录屏表面失败");
    }
    const float p[12]={float(area.x),float(area.y),1.f/d.Width,1.f/d.Height,
        click.x,click.y,click.radius,click.opacity,float(area.w),float(area.h),0,0};
    ctx->UpdateSubresource(params.Get(),0,nullptr,p,0,0);
    ctx->PSSetShaderResources(0,1,source.GetAddressOf());
    draw(slot.y.Get(),yps.Get(),area.w,area.h);
    draw(slot.uv.Get(),uvps.Get(),area.w/2,area.h/2);
    if(!submitted) {
        draw(smallTarget.Get(),smallps.Get(),156,88);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(readable.Get(),thumbTex.Get());
    }
    ID3D11ShaderResourceView* empty{};
    ctx->PSSetShaderResources(0,1,&empty);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
}
void Encoder::push(ID3D11Texture2D* tex,Click click,Movie& movie) {
    if(submitted-written>=depth) receive(movie);
    Slot& s=ring[submitted%depth];
    convert(tex,s,click);
    submit(s,movie);
}
void Encoder::pushNV12(const BYTE* nv12,Movie& movie) {
    if(submitted-written>=depth) receive(movie);
    Slot& s=ring[submitted%depth];
    ctx->UpdateSubresource(s.nv12.Get(),0,nullptr,nv12,area.w,0);
    submit(s,movie);
}
void Encoder::pushSurface(ID3D11Texture2D* nv12,UINT subresource,Movie& movie) {
    if(submitted-written>=depth)receive(movie);
    Slot& s=ring[submitted%depth];
    D3D11_BOX box{0,0,0,UINT(area.w),UINT(area.h),1};
    ctx->CopySubresourceRegion(s.nv12.Get(),0,0,0,0,nv12,subresource,&box);
    submit(s,movie);
}
void Encoder::submit(Slot& s,Movie& movie) {
    NV_ENC_MAP_INPUT_RESOURCE m{};
    m.version=NV_ENC_MAP_INPUT_RESOURCE_VER;
    m.registeredResource=s.registered;
    nv(fn.nvEncMapInputResource(session,&m),L"显卡编码表面不可用");
    s.mapped=m.mappedResource;
    NV_ENC_PIC_PARAMS pic{};
    pic.version=NV_ENC_PIC_PARAMS_VER;
    pic.inputBuffer=s.mapped;
    pic.bufferFmt=m.mappedBufferFmt;
    pic.inputWidth=area.w; pic.inputHeight=area.h;
    pic.pictureStruct=NV_ENC_PIC_STRUCT_FRAME;
    pic.inputTimeStamp=submitted;
    pic.inputDuration=1;
    pic.outputBitstream=s.output;
    pic.completionEvent=s.ready;
    nv(fn.nvEncEncodePicture(session,&pic),L"显卡编码出错");
    ++submitted;
    // Queue the new frame before waiting on any earlier work.
    while(submitted-written>=3) receive(movie);
}
void Encoder::receive(Movie& movie) {
    Slot& s=ring[written%depth];
    if(WaitForSingleObject(s.ready,4000)!=WAIT_OBJECT_0) fail(L"等待显卡编码超时");
    NV_ENC_LOCK_BITSTREAM bs{};
    bs.version=NV_ENC_LOCK_BITSTREAM_VER;
    bs.outputBitstream=s.output;
    nv(fn.nvEncLockBitstream(session,&bs),L"读取码流失败");
    try {
        movie.picture(bs.bitstreamBufferPtr,bs.bitstreamSizeInBytes,bs.pictureType==NV_ENC_PIC_TYPE_IDR);
    } catch(...) {
        fn.nvEncUnlockBitstream(session,s.output);
        throw;
    }
    fn.nvEncUnlockBitstream(session,s.output);
    fn.nvEncUnmapInputResource(session,s.mapped);
    s.mapped=nullptr;
    ++written;
}
void Encoder::finish(Movie& movie) {
    // NVENC also needs a registered completion event for the asynchronous EOS.
    Slot& sentinel=ring[submitted%depth];
    NV_ENC_PIC_PARAMS pic{};
    pic.version=NV_ENC_PIC_PARAMS_VER;
    pic.encodePicFlags=NV_ENC_PIC_FLAG_EOS;
    pic.completionEvent=sentinel.ready;
    nv(fn.nvEncEncodePicture(session,&pic),L"结束编码失败");
    while(written<submitted) receive(movie);
    if(WaitForSingleObject(sentinel.ready,4000)!=WAIT_OBJECT_0)fail(L"等待录制结束超时");
}
std::vector<uint32_t> Encoder::thumbnail() {
    std::vector<uint32_t> pixels(156*88);
    D3D11_MAPPED_SUBRESOURCE m{};
    if(FAILED(ctx->Map(readable.Get(),0,D3D11_MAP_READ,0,&m)))return {};
    for(int y=0;y<88;++y) memcpy(pixels.data()+y*156,static_cast<BYTE*>(m.pData)+y*m.RowPitch,156*4);
    ctx->Unmap(readable.Get(),0);
    return pixels;
}
Encoder::~Encoder() {
    if(session) {
        for(auto& s:ring) {
            if(s.mapped) fn.nvEncUnmapInputResource(session,s.mapped);
            if(s.eventRegistered) {
                NV_ENC_EVENT_PARAMS evt{};
                evt.version=NV_ENC_EVENT_PARAMS_VER;
                evt.completionEvent=s.ready;
                fn.nvEncUnregisterAsyncEvent(session,&evt);
            }
            if(s.registered) fn.nvEncUnregisterResource(session,s.registered);
            if(s.output) fn.nvEncDestroyBitstreamBuffer(session,s.output);
        }
        fn.nvEncDestroyEncoder(session);
    }
    if(dll) FreeLibrary(dll);
}
} // namespace fc
