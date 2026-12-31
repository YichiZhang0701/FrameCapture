#include "overlay.h"
#include <dwmapi.h>
#include <roapi.h>
#include <wtsapi32.h>
#pragma comment(lib,"wtsapi32.lib")

namespace fc {
namespace {
void requireDesktop() {
    LPWSTR data{};
    DWORD bytes{};
    if(!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,WTSSessionInfoEx,&data,&bytes))
        fail(L"无法确认桌面状态，已跳过屏幕验证");
    auto state=reinterpret_cast<const WTSINFOEXW*>(data);
    bool unlocked=bytes>=sizeof(WTSINFOEXW)&&state->Level==1&&
        state->Data.WTSInfoExLevel1.SessionFlags==WTS_SESSIONSTATE_UNLOCK;
    WTSFreeMemory(data);
    if(!unlocked)fail(L"桌面已锁定，已跳过屏幕验证");
}
struct Panel {
    static constexpr auto base=RGB(210,220,230);
    HBRUSH brush=CreateSolidBrush(base);
    HWND hwnd{};
    Panel() {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpfnWndProc=DefWindowProcW;
        wc.hbrBackground=brush;
        wc.lpszClassName=L"FrameCapture.OpaqueTestStrip";
        must(!!RegisterClassExW(&wc),L"测试画布注册失败");
        hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,
            wc.lpszClassName,L"FrameCapture test",WS_POPUP,0,0,1,1,nullptr,nullptr,wc.hInstance,nullptr);
        must(hwnd!=nullptr,L"测试面板创建失败");
        const auto preference=DWMWCP_DONOTROUND;
        DwmSetWindowAttribute(hwnd,DWMWA_WINDOW_CORNER_PREFERENCE,&preference,sizeof(preference));
    }
    ~Panel() {
        DestroyWindow(hwnd);
        UnregisterClassW(L"FrameCapture.OpaqueTestStrip",GetModuleHandleW(nullptr));
        DeleteObject(brush);
    }
};
}
int probeOverlay() {
    requireDesktop();
    check(RoInitialize(RO_INIT_MULTITHREADED),L"测试环境初始化失败");
    struct Cleanup {~Cleanup(){RoUninitialize();}} cleanup;
    Panel panel;
    FloatingFrame frame;
    int errors=0;
    for(auto& d:connectedDisplays()) {
        requireDesktop();
        // Force the toolbar inside the recording bounds by filling the height.
        Bounds crop{d.bounds.w-570,0,520,d.bounds.h&~1};
        if(!crop.usable(d.bounds.w,d.bounds.h))continue;
        SetWindowPos(panel.hwnd,HWND_TOPMOST,d.bounds.x+crop.x,d.bounds.y,crop.w,crop.h,
            SWP_NOACTIVATE|SWP_SHOWWINDOW);
        RedrawWindow(panel.hwnd,nullptr,nullptr,RDW_ERASE|RDW_INVALIDATE|RDW_UPDATENOW);
        frame.show(nullptr,d.handle,crop,true,true,false,42);
        if(!frame.excluded())fail(L"悬浮框未排除");
        MSG m{};
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
        DwmFlush();DwmFlush();
        int initial=countPanelDifferences(panel.hwnd,d.handle,crop,Panel::base);
        printf("Initial exclusions: %d\n",initial);
        // Positive control: prove the same scan sees both the outline and the
        // toolbar when they are intentionally exposed on our test panel.
        frame.setTestExclusion(false);
        DwmFlush();DwmFlush();
        int visible=countPanelDifferences(panel.hwnd,d.handle,crop,Panel::base);
        if(visible<6*crop.w+4*crop.h-50)fail(L"未检测到完整测试边框和工具栏");
        frame.setTestExclusion(true);
        DwmFlush();DwmFlush();
        int bad=countPanelDifferences(panel.hwnd,d.handle,crop,Panel::base);
        printf("display %d: %d visible; %d/%d unexpected pixels under excluded frame and toolbar\n",
            d.number,visible,bad,6*crop.w+4*crop.h);
        requireDesktop();
        errors+=bad+initial;
        frame.hide();
        ShowWindow(panel.hwnd,SW_HIDE);
    }
    return errors==0?0:1;
}
}
