#include "overlay.h"
#include <windowsx.h>
#include <shellscalingapi.h>
#include <dwmapi.h>

namespace fc {
namespace {
using F=FrameAction;
constexpr int left=1,right=2,top=4,bottom=8;
constexpr wchar_t className[]=L"FrameCapture.Frame.3";
constexpr COLORREF activeColor=RGB(255,39,43),idleColor=RGB(35,126,234);
float dpi(HMONITOR monitor) {
    UINT dx=96,dy=96;
    if(FAILED(GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dx,&dy)))return 1;
    return std::max(1.f,dx/96.f);
}

void pointerStyle(int edge) {
    auto style=IDC_SIZEALL;
    switch(edge) {
    case left:case right:style=IDC_SIZEWE;break;
    case top:case bottom:style=IDC_SIZENS;break;
    case left|top:case right|bottom:style=IDC_SIZENWSE;break;
    case left|bottom:case right|top:style=IDC_SIZENESW;break;
    }
    SetCursor(LoadCursorW(nullptr,style));
}
}
Box FrameBar::button(FrameAction action)const {
    switch(action) {
    case F::Full:return {7,6,labels()?69.f:30.f,28};
    case F::Select:return {labels()?81.f:42.f,6,labels()?94.f:30.f,28};
    case F::Toggle:return {width-(labels()?144.f:77.f),5,labels()?99.f:32.f,30};
    case F::Close:return {width-37,6,29,28};
    default:return {};
    }
}
FrameAction FrameBar::hit(float x,float y)const {
    for(auto action:{F::Full,F::Select,F::Toggle,F::Close}) {
        if(busy && (action==F::Select || action==F::Full))continue;
        if(stopping && action==F::Toggle)continue;
        if(button(action).hit(x,y))return action;
    }
    return F::None;
}
void FrameBar::draw(Canvas& c)const {
    Box plate{0,0,width,height};
    c.gradient(plate,0,{{0.f,0xe7f2ff},{.54f,0xf7f6fd},{1.f,0xffeeea}},true);
    c.gradient(plate,0,{{0.f,white},{1.f,0xd4e1fc}},false,.2f);
    c.line(0,.5f,width,.5f,white,.96f);
    for(auto action:{F::Full,F::Select,F::Close}) {
        Box b=button(action);
        bool hot=hover==action;
        float opacity=busy&&action!=F::Close?.40f:1.f;
        if(action==F::Close) {
            if(hot)c.dot(b.x+b.w/2,20,13.5f,0xff4940);
            c.icon(XMark,b.x+b.w/2,20,16,hot?2:0);
        } else {
            c.fill({b.x,b.y+1,b.w,b.h},0x586887,.08f*opacity,14);
            c.fill(b,white,(hot?1:.76f)*opacity,14);
            c.stroke(b.inset(.5f),hot?blue:white,hot?.38f:.86f,13.5f);
            c.icon(action==F::Full?Full:Area,b.x+16,20,16.5f,1,opacity);
            if(labels())c.text(action==F::Full?L"全屏":L"重新框选",
                {b.x+29,0,b.w-29,height},12,hot?blue:ink,550,0,false,opacity);
        }
    }
    float l=labels()?178.f:74.f,r=labels()?147.f:79.f;
    float mid=std::clamp(width/2,l+44.f,std::max(l+44.f,width-r-44.f));
    const auto label=stopping?L"正在保存…":busy&&elapsed<0?L"正在启动…":
        busy?duration(elapsed,true):dimensions(area.w,area.h);
    c.text(label,{mid-47,0,94,height},13,busy?ink:0x48556d,600,1,true);
    if(width>=480) {
        if(busy)c.dot(mid-42,20,3.4f,0xff3f39);
        else for(int i=0;i<2;++i)for(int j=0;j<3;++j)
            c.dot(mid-55+i*4.f,16+j*4.f,1.1f,gray,.65f);
    }
    Box go=button(F::Toggle);
    c.fill({go.x,go.y+1.2f,go.w,go.h},0xfe5350,.17f,15);
    c.gradient(go,15,{{0.f,0xff594e},{1.f,0xff322f}});
    if(hover==F::Toggle)c.fill(go,white,.14f,15);
    float cx=go.x+(labels()?18.f:go.w/2);
    if(busy)c.fill({cx-4.6f,15.4f,9.2f,9.2f},white,1,2);
    else {
        c.ring(cx,20,6.1f,white,1.25f);
        c.dot(cx,20,4.25f,white);
    }
    if(labels())c.text(stopping?L"保存中":busy?L"停止录制":L"开始录制",
        {go.x+31,0,go.w-31,height},12.5f,white,650);
}

FrameLayout frameLayout(Bounds d,Bounds a,float scale) {
    int t=std::min({std::max(2,int(std::round(2.5f*scale))),a.w/3,a.h/3});
    int barW=std::min(d.w,std::max(a.w,int(std::ceil(FrameBar::minWidth*scale))));
    int barH=int(std::lround(FrameBar::height*scale));
    int x=std::clamp(a.x,d.x,d.x+d.w-barW);
    int y=a.y-barH;
    if(y<d.y) {
        // Tiny, top-aligned selections must retain a usable, click-through center.
        y=(a.h<barH+2*t+16 && a.y+a.h+barH<=d.y+d.h)?a.y+a.h:d.y+t;
    }
    // The entire outline, including the bottom/right pixels, is inside a.
    return {{{{a.x,a.y,a.w,t},{a.x,a.y+a.h-t,a.w,t},
              {a.x,a.y+t,t,a.h-2*t},{a.x+a.w-t,a.y+t,t,a.h-2*t}}},
            {x,y,barW,barH},t};
}
Bounds moveFrame(Bounds start,POINT origin,POINT cursor,Bounds d,int edges) {
    int dx=cursor.x-origin.x,dy=cursor.y-origin.y;
    if(!edges) {
        int w=std::min(start.w,d.w&~1),h=std::min(start.h,d.h&~1);
        return {std::clamp(start.x+dx,d.x,d.x+d.w-w),std::clamp(start.y+dy,d.y,d.y+d.h-h),w,h};
    }
    int x=start.x,y=start.y,r=x+start.w,b=y+start.h;
    if(edges&left)x=r-(std::clamp(start.w-dx,minW,std::min(maxEdge,r-d.x))&~1);
    if(edges&right)r=x+(std::clamp(start.w+dx,minW,std::min(maxEdge,d.x+d.w-x))&~1);
    if(edges&top)y=b-(std::clamp(start.h-dy,minH,std::min(maxEdge,b-d.y))&~1);
    if(edges&bottom)b=y+(std::clamp(start.h+dy,minH,std::min(maxEdge,d.y+d.h-y))&~1);
    return {x,y,r-x,b-y};
}

FloatingFrame::~FloatingFrame() {
    if(window)DestroyWindow(window);
}
void FloatingFrame::create() {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc=route;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=className;
    if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)fail(L"无法注册选区窗口");
    DWORD style=WS_EX_TOOLWINDOW|WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_LAYERED;
#ifdef FC_TEST
    if(inspectBar)style=WS_EX_TOPMOST|WS_EX_APPWINDOW|WS_EX_LAYERED;
#endif
    window=CreateWindowExW(style,className,L"FrameCapture 录制工具栏",
        WS_POPUP,0,0,1,1,nullptr,nullptr,wc.hInstance,this);
    must(window!=nullptr,L"无法创建选区悬浮框");
    const auto preference=DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(window,DWMWA_WINDOW_CORNER_PREFERENCE,&preference,sizeof(preference));
    must(SetLayeredWindowAttributes(window,0,238,LWA_ALPHA),L"无法初始化悬浮框");
#ifdef FC_TEST
    if(inspectBar)return;
#endif
    SetWindowDisplayAffinity(window,WDA_EXCLUDEFROMCAPTURE);
}
bool FloatingFrame::excluded()const {
    DWORD flags{};
    return !visible||(window&&GetWindowDisplayAffinity(window,&flags)&&flags==WDA_EXCLUDEFROMCAPTURE);
}
#ifdef FC_TEST
void FloatingFrame::setTestExclusion(bool enabled) {
    must(SetWindowDisplayAffinity(window,enabled?WDA_EXCLUDEFROMCAPTURE:WDA_NONE),L"悬浮框测试设置失败");
}
#endif
void FloatingFrame::hide() {
    if(!window||!visible)return;
    if(dragging||down!=F::None) {
        dragging=false;down=F::None;
        if(dragTimer.h)CancelWaitableTimer(dragTimer);
        if(GetCapture()==window)ReleaseCapture();
    }
    ShowWindow(window,SW_HIDE);
    visible=false;
}
void FloatingFrame::arrange() {
    auto layout=frameLayout(desktop,area,scale);
    auto b=withBar?layout.bar:Bounds{area.x,area.y,0,0};
    int x=std::min(area.x,b.x),y=std::min(area.y,b.y);
    Bounds bounds{x,y,std::max(area.x+area.w,b.x+b.w)-x,std::max(area.y+area.h,b.y+b.h)-y};
    Bounds shape{area.x-x,area.y-y,area.w,area.h},caption{b.x-x,b.y-y,b.w,b.h};
    auto same=[](Bounds p,Bounds q){return p.x==q.x&&p.y==q.y&&p.w==q.w&&p.h==q.h;};
    const bool resized=!visible||!same(outline,shape)||!same(barRect,caption)||lineWidth!=layout.lineWidth;
    if(!resized) {
        if(bounds.x!=outer.x||bounds.y!=outer.y) {
            // No region, bitmap, z-order or per-edge updates on the move path.
            constexpr UINT flags=SWP_NOACTIVATE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOOWNERZORDER;
            must(SetWindowPos(window,nullptr,x,y,0,0,flags),L"无法移动选区");
            outer=bounds;
        }
        if(dirtyBar)InvalidateRect(window,nullptr,FALSE);
        return;
    }
    outer=bounds;outline=shape;barRect=caption;lineWidth=layout.lineWidth;
#ifdef FC_TEST
    ++shapes;
#endif
    state.area=area;state.width=caption.w/scale;
    dirtyBar=withBar;
    RECT outside=outline.rect(),inside=outside;
    InflateRect(&inside,-lineWidth,-lineWidth);
    HRGN r=CreateRectRgnIndirect(&outside);
    HRGN hole=CreateRectRgnIndirect(&inside);
    int merged=CombineRgn(r,r,hole,RGN_DIFF);
    DeleteObject(hole);
    if(withBar&&merged!=ERROR) {
        auto rect=caption.rect();
        int radius=int(std::round(scale*14));
        HRGN strip=CreateRoundRectRgn(rect.left,rect.top,rect.right+1,rect.bottom+1,radius*2,radius*2);
        // Square off only the corners adjacent to the outline.
        bool below=caption.y>=outline.y+outline.h;
        HRGN join=CreateRectRgn(rect.left,rect.top+(below?0:radius),rect.right,rect.bottom-(below?radius:0));
        CombineRgn(strip,strip,join,RGN_OR);
        DeleteObject(join);
        merged=CombineRgn(r,r,strip,RGN_OR);
        DeleteObject(strip);
    }
    if(merged==ERROR||!SetWindowRgn(window,r,FALSE)) {DeleteObject(r);fail(L"无法显示选区轮廓");}
    UINT flags=SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW|SWP_NOCOPYBITS;
#ifdef FC_TEST
    if(offscreen)flags&=~SWP_SHOWWINDOW;
#endif
    must(SetWindowPos(window,HWND_TOPMOST,x,y,bounds.w,bounds.h,flags),L"无法调整悬浮框");
    visible=true;
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
}
void FloatingFrame::show(HWND parent,HMONITOR target,Bounds crop,bool toolbar,bool recording,
                         bool stopping,int seconds) {
    if(!window)create();
    owner=parent;
    monitor=target;
    desktop=screen(target);
    scale=dpi(target);
    withBar=toolbar;
    red=!toolbar;
    if(crop.w) {
        if(!crop.usable(desktop.w,desktop.h))fail(L"选区无效，请重新框选");
        area={desktop.x+crop.x,desktop.y+crop.y,crop.w,crop.h};
    } else area=desktop;
    if(withBar&&!canvas)canvas=std::make_unique<Canvas>();
    state.busy=recording;state.stopping=stopping;state.elapsed=seconds;
    state.hover=F::None;
    interactive=withBar&&!recording;
    auto style=GetWindowLongPtrW(window,GWL_EXSTYLE);
    auto next=withBar?style&~LONG_PTR(WS_EX_TRANSPARENT):style|WS_EX_TRANSPARENT;
    if(next!=style)SetWindowLongPtrW(window,GWL_EXSTYLE,next);
    dirtyBar=withBar;
    arrange();
}
void FloatingFrame::invalidateBar() {
    if(window&&visible&&withBar) {
        dirtyBar=true;
        auto r=barRect.rect();
        InvalidateRect(window,&r,FALSE);
    }
}
void FloatingFrame::update(bool stopping,int seconds) {
    state.stopping=stopping;state.elapsed=seconds;
    invalidateBar();
}
void FloatingFrame::post(FrameAction a)const {
    if(owner)PostMessageW(owner,frameCommand,WPARAM(a),0);
}
void FloatingFrame::paint(HWND w) {
    PAINTSTRUCT ps{};
    HDC dc=BeginPaint(w,&ps);
    try {
        SetDCBrushColor(dc,red?activeColor:idleColor);
        auto edge=outline.rect();
        // Windows clips drawing to the hollow shape. No desktop bitmap is read.
        FillRect(dc,&edge,HBRUSH(GetStockObject(DC_BRUSH)));
        if(withBar&&canvas&&barRect.w>0&&barRect.h>0) {
            if(dirtyBar) {
#ifdef FC_TEST
                ++renderedBars;
#endif
                canvas->begin(barRect.w,barRect.h,scale);
                state.draw(*canvas);
                canvas->end();dirtyBar=false;
            }
            canvas->blit(dc,barRect.x,barRect.y);
        }
    }catch(...) {EndPaint(w,&ps);throw;}
    EndPaint(w,&ps);
}
bool FloatingFrame::overBar(POINT p)const {
    return withBar&&barRect.contains(p.x-outer.x,p.y-outer.y);
}
int FloatingFrame::edgeAt(POINT p) const {
    int r=int(12*scale);
    return (p.x<=area.x+r?left:p.x>=area.x+area.w-r?right:0)|
           (p.y<=area.y+r?top:p.y>=area.y+area.h-r?bottom:0);
}
void FloatingFrame::drag(POINT p) {
    if(!edges) {
        auto m=desktop.contains(p.x,p.y)?monitor:MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
        if(m!=monitor) {
            desktop=screen(m);
            scale=dpi(m);
            monitor=m;
        }
    }
    auto next=moveFrame(start,origin,p,desktop,edges);
    if(next.x==area.x&&next.y==area.y&&next.w==area.w&&next.h==area.h)return;
    moved=true;area=next;arrange();
}
void FloatingFrame::waitForDrag() {
    if(!dragging)return;
    // WS_EX_NOACTIVATE: while another app has the foreground, a captured
    // pointer can move outside the narrow frame without delivering WM_MOUSEMOVE.
    // Only wait while dragging, and let all queued input preempt the wait.
    DWORD count=dragTimer.h?1:0;
    DWORD input=MsgWaitForMultipleObjectsEx(count,&dragTimer.h,count?50:8,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    if(input==WAIT_OBJECT_0+count)return;
    if(input==WAIT_FAILED) {finishDrag();return;}
    SendMessageW(window,WM_TIMER,1,0);
}
void FloatingFrame::finishDrag() {
    if(!dragging)return;
    if(dragTimer.h)CancelWaitableTimer(dragTimer);
    dragging=false;
    if(moved)post(F::Changed);
}
LRESULT FloatingFrame::message(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    auto at=[&](){return withBar?state.hit((GET_X_LPARAM(lp)-barRect.x)/scale,(GET_Y_LPARAM(lp)-barRect.y)/scale):F::None;};
    auto point=[](){POINT p{};GetCursorPos(&p);return p;};
    switch(msg) {
    case WM_ERASEBKGND:return TRUE;
    case WM_NCHITTEST:
        if(!interactive&&!overBar({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}))return HTTRANSPARENT;
        return HTCLIENT;
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_PAINT:paint(w);return 0;
    case WM_SETCURSOR:
        if(dragging)pointerStyle(edges);
        else if(!overBar(point()))pointerStyle(edgeAt(point()));
        else if(state.hover!=F::None)SetCursor(LoadCursorW(nullptr,IDC_HAND));
        else SetCursor(LoadCursorW(nullptr,interactive?IDC_SIZEALL:IDC_ARROW));
        return TRUE;
    case WM_MOUSEMOVE:
        if(dragging) {drag(point());return 0;}
        if(withBar&&state.hover!=at()) {
            state.hover=at();
            SetCursor(LoadCursorW(nullptr,state.hover!=F::None?IDC_HAND:interactive?IDC_SIZEALL:IDC_ARROW));
            TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,w,0};TrackMouseEvent(&event);
            invalidateBar();
        }
        return 0;
    case WM_MOUSELEAVE:
        if(state.hover!=F::None) {state.hover=F::None;invalidateBar();}
        return 0;
    case WM_LBUTTONDOWN:
        down=at();
        if(down==F::None) {
            if(!interactive)return 0;
            start=area;origin=point();
            edges=overBar(origin)?0:edgeAt(origin);
            dragging=true;moved=false;
            pointerStyle(edges);
            if(!dragTimer.h)dragTimer.h=CreateWaitableTimerExW(nullptr,nullptr,
                CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_MODIFY_STATE|SYNCHRONIZE);
            if(dragTimer.h) {
                LARGE_INTEGER due{};due.QuadPart=-80000;
                if(!SetWaitableTimer(dragTimer,&due,8,nullptr,nullptr,FALSE)) {
                    CloseHandle(dragTimer);dragTimer.h=nullptr;
                }
            }
        }
        SetCapture(w);
        return 0;
    case WM_TIMER:
        if(wp==1&&dragging) {
            drag(point());
            if(!(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON)?VK_RBUTTON:VK_LBUTTON)&0x8000)) {
                finishDrag();
                ReleaseCapture();
            }
        }
        return 0;
    case WM_CAPTURECHANGED:
        down=F::None;finishDrag();return 0;
    case WM_LBUTTONUP: {
        auto action=down;
        down=F::None;
        if(dragging)drag(point());
        finishDrag();
        if(GetCapture()==w)ReleaseCapture();
        if(action!=F::None&&action==at())post(action);
        return 0;
    }
    case WM_CLOSE:post(F::Close);return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
LRESULT CALLBACK FloatingFrame::route(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    auto* self=reinterpret_cast<FloatingFrame*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    if(msg==WM_NCCREATE) {
        self=static_cast<FloatingFrame*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(w,GWLP_USERDATA,LONG_PTR(self));
    }
    if(!self)return DefWindowProcW(w,msg,wp,lp);
    try {return self->message(w,msg,wp,lp);}
    catch(...) { self->post(F::Error);return 0; }
}
}
