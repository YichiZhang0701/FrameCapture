#include "capture.h"
#include "cut.h"
#include "movie.h"
#include "fixture.h"
#include <d3d11_1.h>
#include <dwmapi.h>
#include <cstdio>
#include "vertex.inc"
#include "scrolling.inc"

using namespace fc;
namespace fc {int checkEditor(const Take&);int checkControls(bool,bool);}
namespace {
struct Pattern {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext1> ctx;
    ComPtr<IDXGISwapChain> swap;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> constants;
    HWND hwnd{};
    int w=2560,h=1440;
    int rendered=0,interval=1;
    bool detailed{};
    void create() {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc=DefWindowProcW;
        wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpszClassName=L"FrameCapture.TestPattern";
        RegisterClassExW(&wc);
        hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,wc.lpszClassName,L"FrameCapture 60 fps test",
            WS_POPUP,0,0,w,h,nullptr,nullptr,wc.hInstance,nullptr);
        must(hwnd!=nullptr,L"创建测试窗口失败");
        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Width=w;desc.BufferDesc.Height=h;
        desc.BufferDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount=2;
        desc.OutputWindow=hwnd;
        desc.SampleDesc.Count=1;
        desc.Windowed=TRUE;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        ComPtr<ID3D11DeviceContext> base;
        check(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,
            D3D11_SDK_VERSION,&desc,&swap,&gpu,nullptr,&base),L"创建图形测试失败");
        check(base.As(&ctx),L"读取设备失败");
        ComPtr<ID3D11Texture2D> back;
        check(swap->GetBuffer(0,IID_PPV_ARGS(&back)),L"读取渲染表面失败");
        check(gpu->CreateRenderTargetView(back.Get(),nullptr,&target),L"测试表面无效");
        if(detailed) {
            check(gpu->CreateVertexShader(g_vertex,sizeof(g_vertex),nullptr,&vs),L"测试顶点程序失败");
            check(gpu->CreatePixelShader(g_scrolling,sizeof(g_scrolling),nullptr,&ps),L"测试像素程序失败");
            D3D11_BUFFER_DESC bd{};bd.ByteWidth=16;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            check(gpu->CreateBuffer(&bd,nullptr,&constants),L"测试缓冲创建失败");
            D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
            ctx->RSSetViewports(1,&vp);
            ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
            ctx->PSSetConstantBuffers(0,1,constants.GetAddressOf());
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        }
        draw();
        SetWindowPos(hwnd,HWND_BOTTOM,0,0,w,h,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    }
    void box(int x,int y,int width,int height,float r,float g,float b) {
        RECT area{x,y,x+width,y+height};
        float c[4]={r,g,b,1.f};
        ctx->ClearView(target.Get(),c,&area,1);
    }
    void draw() {
        MSG msg;
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {TranslateMessage(&msg);DispatchMessageW(&msg);}
        float bg[4]={.07f,.13f,.23f,1.f};
        if(detailed) {
            float p[4]={float(rendered*interval),float(w),float(h),0};
            ctx->UpdateSubresource(constants.Get(),0,nullptr,p,0,0);
            ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
            ctx->Draw(3,0);
        } else ctx->ClearRenderTargetView(target.Get(),bg);
        if(!detailed)for(int i=0;i<20;i++) {
            int x=(i*162+rendered*9)%w;
            box(x,510,105,790,0.05f+i*.041f,.5f,.85f);
        }
        for(int pos=0;pos<2;pos++) {
            int x=pos?320:0,y=pos?180:0;
            for(int i=0;i<16;i++) {
                float v=float((rendered>>i)&1);
                box(x+16+36*i,y+16,32,44,v,v,v);
            }
            box(x+16,y+82,140,76,1,0,0);
            box(x+156,y+82,140,76,0,1,0);
            box(x+296,y+82,140,76,0,0,1);
            box(x+436,y+82,140,76,1,1,1);
        }
        auto hr=swap->Present(interval,0);
        check(hr,L"测试渲染失败");
        ++rendered;
        if(hr==DXGI_STATUS_OCCLUDED) DwmFlush();
    }
    ~Pattern() {if(hwnd) DestroyWindow(hwnd);}
};
}
int wmain(int argc,wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto arg=[&](const wchar_t* v) {return std::find_if(argv+1,argv+argc,[&](auto s){return !wcscmp(s,v);})!=argv+argc;};
    try {
        if((argc==8&&!wcscmp(argv[1],L"--cut"))||(argc==6&&!wcscmp(argv[1],L"--editor"))) {
            Take t{};t.path=fs::absolute(argv[2]);
            t.width=_wtoi(argv[3]);t.height=_wtoi(argv[4]);t.frames=_wtoi(argv[5]);
            if(argc==6)return checkEditor(t);
            ClipRange range{_wtoi(argv[6]),_wtoi(argv[7])};
            CutStatus status;auto begin=now();
            auto result=saveClip(t,range,status);
            auto file=result.file.filename().u8string();
            printf("file=%s frames=%d copied=%d encoded=%d thumb=%zu elapsed=%lldms\n",
                reinterpret_cast<const char*>(file.c_str()),result.frames,status.copied,status.encoded,
                result.thumb.size(),(now()-begin)/10000);
            return result.frames==range.size()&&result.thumb.size()==156*88?0:3;
        }
        if(arg(L"--controls"))return checkControls(arg(L"--local-drop"),arg(L"--trigger"));
        if(arg(L"--probe-overlay"))return probeOverlay();
        int duration=argc>1?std::clamp(_wtoi(argv[1]),1,600):4;
        Pattern pattern;
        pattern.detailed=arg(L"--detail");
        if(arg(L"--half"))pattern.interval=2;
        bool external=arg(L"--external");
        if(!external)pattern.create();
        if(arg(L"--serve")&&!external) {
            // Separate foreground target for testing global shortcuts. No key handling.
            HWND focus{};
            if(arg(L"--focus")) {
                focus=CreateWindowExW(WS_EX_APPWINDOW,L"STATIC",L"FrameCapture keyboard test",
                    WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|SS_CENTER|SS_CENTERIMAGE,
                    40,60,330,96,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
                if(focus)ShowWindow(focus,SW_SHOWNOACTIVATE);
            }
            auto start=now();
            while(now()-start<duration*second && (!focus||IsWindow(focus)))pattern.draw();
            printf("Synthetic source: %d total changes, %.2f per second.\n",pattern.rendered,double(pattern.rendered)*second/double(now()-start));
            if(focus && IsWindow(focus))DestroyWindow(focus);
            return 0;
        }
        Options o;
        o.folder=fs::current_path();
        o.monitor=primaryMonitor();
        o.fixture=external?testSource():pattern.hwnd;
        o.cursor=false;
        o.loopback=arg(L"--probe-output")&&!arg(L"--mute");
        o.tone=!arg(L"--mute");
        o.region=arg(L"--region");
        o.crop={320,180,1538,862};
        if(arg(L"--compact")){o.region=true;o.crop={320,180,968,556};}
        if(arg(L"--tiny")){o.region=true;o.crop={320,180,146,50};}
        o.checkDisplay=arg(L"--check-monitor");
        const bool cancel=arg(L"--cancel-start");
        const int runs=arg(L"--series")?4:1;
        // Match the application's STA lifetime across successive recordings.
        struct Apartment {~Apartment(){CoUninitialize();}};
        check(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),L"无法初始化录制测试");
        Apartment apartment;
        for(int run=0;run<runs;++run) {
            if(run)Sleep(250);
            Capture rec;
            Ticks begin=now();
            if(!external)for(int j=0;j<6;j++)pattern.draw();
            rec.start(o);
            if(cancel) {Sleep(25);rec.stop();}
            while(!rec.done()) {
                if(!external)pattern.draw();else Sleep(5);
                Ticks t=rec.startTime();
                if((t && now()-t>=second*duration) || now()-begin>second*(duration+10))rec.stop();
            }
            auto& r=rec.join();
            printf("source=%d encoded=%d size=%dx%d repeats=%d late=%d maxLag=%dms startup=%lldms tail=%lldms audioPackets=%d audioGaps=%d thumbnail=%zu\n",
                   pattern.rendered,r.frames,r.width,r.height,r.repeats,r.late,r.maxLagMs,r.firstFrameMs,r.finalizeMs,
                   r.audioPackets,r.audioGaps,r.thumb.size());
            if(!r.file.empty())printf("file=%s\n",r.file.filename().string().c_str());
            if(!r.error.empty()) {
                char msg[1024]{};
                WideCharToMultiByte(CP_UTF8,0,r.error.c_str(),-1,msg,1024,nullptr,nullptr);
                fprintf(stderr,"%s\n",msg);return 2;
            }
            if(cancel) {
                if(!r.file.empty()||r.frames||rec.startTime())return 4;
                puts("PASS: stopped during setup without publishing a file.");
            } else if(r.frames<duration*60 || r.thumb.size()!=156*88)return 3;
        }
        if(arg(L"--idle-after")) {
            puts("IDLE");fflush(stdout);
            Sleep(8000);
        }
        return 0;
    }catch(Failure& e) { char error[1024]{};WideCharToMultiByte(CP_UTF8,0,e.message.c_str(),-1,error,sizeof(error),nullptr,nullptr);fprintf(stderr,"%s\n",error);return 1; }
}
