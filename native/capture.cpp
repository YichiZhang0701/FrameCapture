#include "capture.h"
#include "encoder.h"
#include "audio.h"
#include "movie.h"
#include <avrt.h>
#include <latch>
#include <d3d11_4.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>
#ifdef FC_TEST
#include "displays.h"
#endif
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

namespace fc {
using namespace winrt::Windows::Graphics::Capture;
namespace dx=winrt::Windows::Graphics::DirectX;
namespace dx3d=winrt::Windows::Graphics::DirectX::Direct3D11;

namespace {
struct Runtime {
    Runtime() { winrt::init_apartment(winrt::apartment_type::multi_threaded); }
    ~Runtime() { winrt::uninit_apartment(); }
};
struct Scheduler {
    DWORD index{};
    HANDLE task{AvSetMmThreadCharacteristicsW(L"Capture",&index)};
    Handle timer{CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS)};
    Scheduler() {
        if(!timer.h) timer.h=CreateWaitableTimerW(nullptr,FALSE,nullptr);
        must(timer.h!=nullptr,L"创建录制定时器失败");
    }
    ~Scheduler() { if(task)AvRevertMmThreadCharacteristics(task); }
    void wait(Ticks until,HANDLE stopEvent) {
        Ticks dt=until-now();
        if(dt<=0)return;
        LARGE_INTEGER due{};due.QuadPart=-dt;
        must(SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE),L"录制定时器出错");
        HANDLE handles[]={stopEvent,timer.h};
        must(WaitForMultipleObjects(2,handles,FALSE,INFINITE)!=WAIT_FAILED,L"录制定时失败");
    }
};
class ScreenSource {
    GraphicsCaptureItem item{nullptr};
    Direct3D11CaptureFramePool pool{nullptr};
    GraphicsCaptureSession session{nullptr};
    Direct3D11CaptureFrame frame{nullptr};
    Direct3D11CaptureFrame lookahead{nullptr};
    ComPtr<ID3D11Texture2D> pixels;
    winrt::Windows::Graphics::SizeInt32 size{};
    std::shared_ptr<std::atomic<bool>> closed=std::make_shared<std::atomic<bool>>(false);
    winrt::event_token token{};
    bool promptForBorder{};
public:
    ~ScreenSource() {
        try {
            pixels.Reset();
            if(lookahead)lookahead.Close();
            if(frame) frame.Close();
            if(session)session.Close();
            if(pool)pool.Close();
            if(item&&token.value)item.Closed(token);
        } catch(...) {}
    }
    void select(const Options& o,int w,int h) {
        if(!GraphicsCaptureSession::IsSupported()) fail(L"系统不支持 Windows 图形捕获");
        auto factory=winrt::get_activation_factory<GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
#ifdef FC_TEST
        if(o.fixture) {
            check(factory->CreateForWindow(o.fixture,winrt::guid_of<GraphicsCaptureItem>(),winrt::put_abi(item)),
                L"无法访问测试窗口");
        } else
#endif
        check(factory->CreateForMonitor(o.monitor,winrt::guid_of<GraphicsCaptureItem>(),winrt::put_abi(item)),
              L"无法捕获此屏幕");
        size=item.Size();
        if(size.Width!=w || size.Height!=h)
            fail(L"显示尺寸已改变，请重新选择录制范围");
        token=item.Closed([state=closed](auto&&,auto&&){state->store(true);});
        // Check access during target selection. Only ask for a prompt on a
        // session that actually supports changing its border.
        using namespace winrt::Windows::Security::Authorization::AppCapabilityAccess;
        try {
            auto access=AppCapability::Create(L"graphicsCaptureWithoutBorder").CheckAccess();
            promptForBorder=access==AppCapabilityAccessStatus::UserPromptRequired;
#ifdef FC_TEST
            printf("borderless access=%d allowed=%d ",int(access),int(access==AppCapabilityAccessStatus::Allowed));
#endif
        } catch(const winrt::hresult_error&) {}
    }
    void attach(ID3D11Device* gpu,const Options& o) {
        ComPtr<IDXGIDevice> dev;
        check(gpu->QueryInterface(IID_PPV_ARGS(&dev)),L"创建图形设备失败");
        winrt::com_ptr<IInspectable> inspectable;
        check(CreateDirect3D11DeviceFromDXGIDevice(dev.Get(),inspectable.put()),L"初始化屏幕捕获失败");
        pool=Direct3D11CaptureFramePool::CreateFreeThreaded(inspectable.as<dx3d::IDirect3DDevice>(),
            dx::DirectXPixelFormat::B8G8R8A8UIntNormalized,4,size);
        session=pool.CreateCaptureSession(item);
        session.IsCursorCaptureEnabled(o.cursor);
        // This is a per-session request. Leave the user's global privacy
        // settings alone. Windows can still impose a border by policy.
        if(auto border=session.try_as<IGraphicsCaptureSession3>()) {
            if(promptForBorder) {
                try {GraphicsCaptureAccess::RequestAccessAsync(GraphicsCaptureAccessKind::Borderless).get();}
                catch(const winrt::hresult_error&) {}
            }
            try {
                border.IsBorderRequired(false);
#ifdef FC_TEST
                printf("borderRequired=%d\n",int(border.IsBorderRequired()));
#endif
            } catch(const winrt::hresult_error&) {}
        }
        if(auto rate=session.try_as<IGraphicsCaptureSession5>()) {
            // Leave the compositor free to supply a fresh sample on 120 Hz displays.
            rate.MinUpdateInterval(std::chrono::milliseconds(4));
        }
    }
    void begin() { session.StartCapture(); }
    Ticks stamp() const {return frame.SystemRelativeTime().count();}
    bool update(Ticks target=INT64_MAX) {
        if(closed->load())fail(L"显示器已断开，录制结束");
        bool fresh=false;
        for(int i=0;i<4;++i) {
            auto next=lookahead?std::exchange(lookahead,nullptr):pool.TryGetNextFrame();
            if(!next)break;
            const auto s=next.ContentSize();
            if(size.Width!=s.Width || size.Height!=s.Height)
                fail(L"屏幕分辨率已改变，录制结束");
            // Choose the nearest presentation in capture time, not the newest
            // surface that happened to arrive before this thread woke up.
            const Ticks t=next.SystemRelativeTime().count();
            const bool future=t>target;
            if(future && (t-target>frameTime(1)/2 || t-target>target-stamp())) {
                lookahead=std::move(next);
                break;
            }
            pixels.Reset();
            if(frame)frame.Close();
            frame=std::move(next);
            fresh=true;
            if(future)break;
        }
        if(fresh) {
            auto surface=frame.Surface().as<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            check(surface->GetInterface(IID_PPV_ARGS(&pixels)),L"读取桌面帧失败");
        }
        return fresh;
    }
    ID3D11Texture2D* image() {return pixels.Get();}
};
struct Effects {
    Ticks start{};
    int previous{};
    POINT p{};
    Click get(Ticks qpc,Bounds region) {
        int buttons=((GetAsyncKeyState(VK_LBUTTON)&0x8000)?1:0)|((GetAsyncKeyState(VK_RBUTTON)&0x8000)?2:0);
        if((buttons&~previous) && GetCursorPos(&p)) start=qpc;
        previous=buttons;
        float t=float(qpc-start)/3000000.f;
        if(t>=1 || t<0 || !region.contains(p.x,p.y))return {};
        return {float(p.x-region.x),float(p.y-region.y),10.f+21.f*t,1.f-t*t};
    }
};
} // namespace

#ifdef FC_TEST
// Explicit single-frame exclusion probe. Only sample thin lines within a
// temporary, opaque test pattern belonging to this process. No encoder, sound,
// screenshots or files, and no CPU access to any surrounding desktop pixels.
int countPanelDifferences(HWND testWindow,HMONITOR monitor,Bounds crop,COLORREF reference) {
    auto d=screen(monitor);
    RECT r{};
    DWORD pid{};
    GetWindowThreadProcessId(testWindow,&pid);
    if(pid!=GetCurrentProcessId()||!GetWindowRect(testWindow,&r)||!IsWindowVisible(testWindow)||
       !crop.usable(d.w,d.h)||r.left!=d.x+crop.x||r.top!=d.y+crop.y||
       r.right-r.left!=crop.w||r.bottom-r.top!=crop.h)
        fail(L"无效的测试图范围");
    Options o;
    o.monitor=monitor;o.cursor=false;
    auto gpu=makeGPU();
    ScreenSource source;
    source.select(o,d.w,d.h);
    source.attach(gpu.Get(),o);
    source.begin();
    auto limit=now()+2*second;
    while(!source.update()) {
        if(now()>limit)fail(L"未收到测试帧");
        Sleep(2);
    }
    ComPtr<ID3D11DeviceContext> ctx;
    gpu->GetImmediateContext(&ctx);
    int mismatches=0;
    int black=0,blue=0;
    // Both top/bottom and both sides plus a scan through the timer and buttons.
    auto [x,y,w,h]=crop;
    for(auto strip:{Bounds{x,y,w,2},Bounds{x,y+h-2,w,2},Bounds{x,y+17,w,2},
                    Bounds{x,y,2,h},Bounds{x+w-2,y,2,h}}) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=strip.w;desc.Height=strip.h;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        desc.SampleDesc.Count=desc.MipLevels=desc.ArraySize=1;
        ComPtr<ID3D11Texture2D> staging;
        check(gpu->CreateTexture2D(&desc,nullptr,&staging),L"测试纹理创建失败");
        D3D11_BOX box{UINT(strip.x),UINT(strip.y),0,UINT(strip.x+strip.w),UINT(strip.y+strip.h),1};
        ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,source.image(),0,&box);
        D3D11_MAPPED_SUBRESOURCE data{};
        check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&data),L"测试纹理映射失败");
        for(int row=0;row<strip.h;row++) {
            auto p=static_cast<const BYTE*>(data.pData)+data.RowPitch*row;
            for(int col=0;col<strip.w;++col,p+=4)
                if(abs(p[2]-GetRValue(reference))>6||abs(p[1]-GetGValue(reference))>6||
                   abs(p[0]-GetBValue(reference))>6) {
                    ++mismatches;
                    black+=p[0]<10&&p[1]<10&&p[2]<10;
                    blue+=p[0]>200&&p[2]<90;
                }
        }
        ctx->Unmap(staging.Get(),0);
    }
    printf("  mismatch=%d black=%d blue=%d\n",mismatches,black,blue);
    return mismatches;
}
#endif

void Capture::start(Options options) {
    if(worker.joinable() || ended)fail(L"录制任务正在运行");
    must(stopEvent.h!=nullptr,L"无法创建录制任务");
    worker=std::thread([this,o=std::move(options)] {
        try { record(o); }
        catch(const Failure& e) { result.error=e.message; }
        catch(const winrt::hresult_error& e) { result.error=L"系统录屏错误 ("+hex(e.code())+L")"; }
        catch(...) { result.error=L"录制失败，请检查设备和保存目录"; }
        ended.store(true);
        if(o.onStateChange)o.onStateChange();
    });
}
void Capture::record(const Options& o) {
    const Ticks request=now();
    if(stopping())return;
    GetLocalTime(&result.local);
    Runtime rt;
    prepareDirectory(o.folder);
    auto desktop=screen(o.monitor);
#ifdef FC_TEST
    if(o.fixture) {
        RECT r{};GetWindowRect(o.fixture,&r);
        desktop={r.left,r.top,r.right-r.left,r.bottom-r.top};
    }
#endif
    auto crop=o.region?o.crop:Bounds{0,0,desktop.w&~1,desktop.h&~1};
    result.width=crop.w;result.height=crop.h;result.region=o.region;
    if(!crop.usable(desktop.w,desktop.h)) fail(L"录制范围无效，请重新框选");
    if(crop.w>maxEdge || crop.h>maxEdge) fail(L"录制范围过大，请将长边限制在 4096 像素内");
    Bounds actual{desktop.x+crop.x,desktop.y+crop.y,crop.w,crop.h};
    Media media;
    bool sound=o.loopback||o.mic;
#ifdef FC_TEST
    if(!o.fixture)fail(L"缺少测试源");
    sound=sound||o.tone;
#endif
    ComPtr<ID3D11Device> gpu;
    ScreenSource source;
    Encoder encoder;
    Movie movie;
    Mixer mixer;
    // The capture item and audio devices don't need a D3D device. Prepare
    // them while the driver loads, then build the frame pool alongside NVENC.
    // This thread exists only between the request and StartCapture.
    // Join on every path before any of these stack-owned objects is destroyed.
    std::latch deviceReady{1};
    std::exception_ptr setupFailure;
    std::jthread setup([&] {
        try {
            Runtime threadRt;
            gpu=makeGPU();
            deviceReady.count_down();
            if(stopping())return;
            auto header=encoder.open(gpu.Get(),crop);
            if(stopping())return;
            movie.open(o.folder,crop.w,crop.h,sound,header);
        } catch(...) {
            setupFailure=std::current_exception();
            if(!gpu)deviceReady.count_down();
        }
    });
    source.select(o,desktop.w,desktop.h);
    if(!stopping())mixer.open(o);
    deviceReady.wait();
    if(gpu&&!stopping())source.attach(gpu.Get(),o);
    setup.join();
    if(setupFailure)std::rethrow_exception(setupFailure);
    if(stopping())return;
#ifdef FC_TEST
    if(o.checkDisplay) {
        // Exercise monitor selection and device/size validation, without ever
        // starting desktop capture. Only the synthetic fixture will be recorded.
        for(const auto& d:connectedDisplays()) {
            ScreenSource probe;
            auto options=o;
            options.fixture=nullptr;
            options.monitor=d.handle;
            printf("display %d: %dx%d @ %d,%d ",d.number,d.bounds.w,d.bounds.h,d.bounds.x,d.bounds.y);
            probe.select(options,d.bounds.w,d.bounds.h);
            probe.attach(gpu.Get(),options);
        }
    }
#endif
    Scheduler clock;
    Effects effects;
    mixer.start();
    source.begin();
    Ticks waitUntil=now()+second*4;
    while(!source.update()) {
        if(stopping())return;
        if(now()>waitUntil)fail(L"没有收到桌面画面，请确认屏幕已解锁");
        clock.wait(now()+20000,stopEvent);
    }
    if(stopping())return;
    const Ticks arrived=now();
    const Ticks sourceEpoch=source.stamp();
    const bool timed=sourceEpoch>=request && sourceEpoch<=arrived && arrived-sourceEpoch<second/10;
    const Ticks zero=timed?sourceEpoch:arrived;
    const Ticks cushion=timed?std::clamp<Ticks>(arrived-zero+60000,115000,180000):0;
    started.store(zero);
    result.firstFrameMs=(arrived-request)/10000;
    if(o.onStateChange)o.onStateChange();
    bool lastWasFresh=true;
    try {
        while(true) {
            auto next=zero+frameTime(result.frames);
            const Ticks due=next+(result.frames?cushion:0);
            clock.wait(due,stopEvent);
            if(Ticks stop=stopAt.load();stop && next>=stop && result.frames)break;
            if(o.frameLimit && result.frames>=o.frameLimit) {
                result.limitReached=true;
                stop();
                if(o.onStateChange)o.onStateChange();
                break;
            }
            auto lag=now()-due;
            result.maxLagMs=std::max(result.maxLagMs,int(lag/10000));
            if(lag>frameTime(1))++result.late;
            if(lag>second*2)fail(L"录制长时间中断，已停止");
            if(result.frames) {
                const Ticks target=timed?next:INT64_MAX;
                bool fresh=source.update(target);
                // A compositor frame can land just after our tick. Give a moving
                // source a bounded grace period before reusing the old surface.
                // Keep all following deadlines fixed. Static screens only poll once.
                if(!fresh && lastWasFresh && !stopping()) {
                    for(Ticks offset:{20000,50000}) {
                        if(now()>=due+50000 || stopping())break;
                        clock.wait(due+offset,stopEvent);
                        if(source.update(target)) {fresh=true;break;}
                    }
                }
                if(!fresh)++result.repeats;
                lastWasFresh=fresh;
            }
            const auto fx=o.clicks ? effects.get(now(),actual):Click{};
            encoder.push(source.image(),fx,movie);
            ++result.frames;
            mixer.feed(movie,zero,result.frames,result);
            if(result.frames%(fps*2)==0) {
                ULARGE_INTEGER free{};
                if(GetDiskFreeSpaceExW(o.folder.c_str(),&free,nullptr,nullptr)&&free.QuadPart<96ull*1024*1024)
                    fail(L"保存盘剩余空间不足，已提前停止");
            }
        }
    } catch(const Failure& error) {
        result.error=error.message;
    } catch(const winrt::hresult_error& error) {
        result.error=L"屏幕采集意外结束 ("+hex(error.code())+L")";
    }
    auto after=now();
    if(!result.frames) return;
    encoder.finish(movie);
    try {mixer.feed(movie,zero,result.frames,result,true);}
    catch(const Failure& e) { if(result.error.empty())result.error=e.message; }
    result.file=movie.finish(o.name.empty()?timestamp(result.local):o.name);
    result.thumb=encoder.thumbnail();
    result.finalizeMs=(now()-after)/10000;
}
}
