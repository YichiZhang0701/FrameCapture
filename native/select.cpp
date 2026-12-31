#include "paint.h"
#include <windowsx.h>

namespace fc {
namespace {
enum Drag : int {NewBox=0,Left=1,RightEdge=2,Top=4,Bottom=8,Move=16,Accept=32,Cancel=64};
struct Picker {
    HWND wnd{};
    Canvas c;
    Bounds display{},area{},start{};
    float scale=1;
    bool active{},confirmed{},done{};
    int drag{},downX{},downY{},hover{};
    Box ok{},cancel{};
    wstring error,warning;

    bool valid()const{return area.usable(display.w,display.h)&&area.w<=maxEdge&&area.h<=maxEdge;}
    int hit(int x,int y)const {
        if(!valid())return NewBox;
        if(ok.hit(x/scale,y/scale))return Accept;
        if(cancel.hit(x/scale,y/scale))return Cancel;
        const int r=int(7*scale);
        auto [x0,y0,w,h]=area;
        if(x<x0-r || x>x0+w+r || y<y0-r || y>y0+h+r)return NewBox;
        int hittest=0;
        if(abs(x-x0)<=r)hittest|=Left;
        else if(abs(x-(x0+w))<=r)hittest|=RightEdge;
        if(abs(y-y0)<=r)hittest|=Top;
        else if(abs(y-(y0+h))<=r)hittest|=Bottom;
        return hittest?hittest:Move;
    }
    void mouseMove(int x,int y) {
        if(!active) {
            auto over=hit(x,y);
            if(over!=hover) {hover=over;InvalidateRect(wnd,nullptr,FALSE);}
            return;
        }
        x=std::clamp(x,0,display.w); y=std::clamp(y,0,display.h);
        int dx=x-downX,dy=y-downY;
        int x1=start.x,y1=start.y,x2=x1+start.w,y2=y1+start.h;
        if(drag==Move) {
            area.x=std::clamp(x1+dx,0,display.w-start.w);
            area.y=std::clamp(y1+dy,0,display.h-start.h);
        } else if(drag==NewBox) {
            area={std::min(x,downX),std::min(y,downY),std::abs(dx)&~1,std::abs(dy)&~1};
        } else {
            if(drag&Left)x1=std::clamp(x1+dx,std::max(0,x2-maxEdge),x2-minW);
            if(drag&RightEdge)x2=std::clamp(x2+dx,x1+minW,std::min(display.w,x1+maxEdge));
            if(drag&Top)y1=std::clamp(y1+dy,std::max(0,y2-maxEdge),y2-minH);
            if(drag&Bottom)y2=std::clamp(y2+dy,y1+minH,std::min(display.h,y1+maxEdge));
            area={x1,y1,(x2-x1)&~1,(y2-y1)&~1};
        }
        InvalidateRect(wnd,nullptr,FALSE);
    }
    void updateCursor(int at) {
        LPCWSTR id=IDC_CROSS;
        switch(at) {
        case Move: id=IDC_SIZEALL;break;
        case Accept:case Cancel:id=IDC_HAND;break;
        case Left:case RightEdge:id=IDC_SIZEWE;break;
        case Top:case Bottom:id=IDC_SIZENS;break;
        case Top|Left:case Bottom|RightEdge:id=IDC_SIZENWSE;break;
        case Bottom|Left:case Top|RightEdge:id=IDC_SIZENESW;break;
        }
        SetCursor(LoadCursorW(nullptr,id));
    }
    void paint() {
        c.begin(display.w,display.h,scale);
        float w=display.w/scale,h=display.h/scale;
        Box b{area.x/scale,area.y/scale,area.w/scale,area.h/scale};
        const unsigned shade=0x0a1020;
        ok=cancel={};
        if(b.w>=2&&b.h>=2) {
            c.fill({0,0,w,b.y},shade,.41f);
            c.fill({0,b.y+b.h,w,h-b.y-b.h},shade,.41f);
            c.fill({0,b.y,b.x,b.h},shade,.41f);
            c.fill({b.x+b.w,b.y,w-b.x-b.w,b.h},shade,.41f);
            // Nonzero alpha lets the user move the selection without clicking through.
            c.fill(b,0,1.f/255);
            c.stroke(b,0x007cff,1,1,2.8f);
            c.stroke(b,white,1,0,1);
            for(int i=0;i<3;++i)for(int j=0;j<3;++j) {
                if(i==1&&j==1)continue;
                Box grip{b.x+i*b.w/2-4,b.y+j*b.h/2-4,8,8};
                c.fill(grip,white,1,2);c.stroke(grip,blue,.89f,2);
            }
            float l=std::clamp(b.x+b.w/2-138,8.f,w-284);
            float y=b.y+b.h+12;
            if(y>h-54)y=(b.y>=64?b.y-56:std::clamp(b.y+b.h-56,8.f,h-54));
            c.fill({l,y+2,276,44},shade,.18f,22);
            c.fill({l,y,276,44},white,.98f,22);
            c.text(dimensions(area.w,area.h),{l+8,y,118,44},14,ink,600,1,true);
            c.line(l+132,y+11,l+132,y+33,ink,.14f);
            cancel={l+138,y+5,58,34};
            ok={l+201,y+5,69,34};
            if(hover==Cancel)c.fill(cancel,ink,.08f,17);
            c.text(L"取消",cancel,13,ink,400,1);
            c.fill(ok,hover==Accept?0x0060eb:blue,valid()?1:.35f,17);
            c.text(L"完成",ok,13,white,600,1);
        } else {
            c.fill({0,0,w,h},shade,.41f);
            Box guide{w/2-157,40,314,44};
            c.fill(guide,white,.96f,22);
            c.icon(Area,guide.x+27,guide.y+22,20,1);
            c.text(L"拖动框选录制区域，按 Esc 取消",{guide.x+34,guide.y,266,44},14,ink,500,1);
        }
        if(!warning.empty()) {
            Box toast{w/2-165,h-90,330,40};
            c.fill(toast,ink,.95f,20);
            c.text(warning,toast,13,white,500,1);
        }
        c.end();c.layer(wnd);
    }

    void close(bool okPressed) {
        if(done)return;
        if(okPressed&&!valid())return;
        confirmed=okPressed;done=true;
        if(active) {active=false;ReleaseCapture();}
    }
    LRESULT message(UINT msg,WPARAM wp,LPARAM lp) {
        const int x=GET_X_LPARAM(lp),y=GET_Y_LPARAM(lp);
        switch(msg) {
        case WM_ERASEBKGND:return TRUE;
        case WM_PAINT:ValidateRect(wnd,nullptr);paint();return 0;
        case WM_SETCURSOR: {
            POINT pointer{};GetCursorPos(&pointer);ScreenToClient(wnd,&pointer);
            updateCursor(active?drag:hit(pointer.x,pointer.y));return TRUE;
        }
        case WM_LBUTTONDOWN:
            warning.clear();
            downX=x;downY=y;
            drag=hit(x,y);
            if(drag==Accept || drag==Cancel){close(drag==Accept);return 0;}
            active=true;start=area;
            SetCapture(wnd);
            return 0;
        case WM_MOUSEMOVE:
            mouseMove(x,y); updateCursor(active?drag:hit(x,y));return 0;
        case WM_LBUTTONUP:
            if(active){
                mouseMove(x,y);active=false;ReleaseCapture();
                if(!valid()) {
                    warning=area.w>maxEdge||area.h>maxEdge ? L"长边最多 4096 像素，请缩小范围" :
                        L"选区至少需要 "+dimensions(minW,minH)+L" 像素，请重新拖动";
                    area=start;
                }
                InvalidateRect(wnd,nullptr,FALSE);
            }
            return 0;
        case WM_LBUTTONDBLCLK:if(valid()&&area.contains(x,y))close(true);return 0;
        case WM_CAPTURECHANGED:active=false;return 0;
        case WM_KEYDOWN:
            if(wp==VK_ESCAPE)close(false);
            else if(wp==VK_RETURN)close(true);
            else if(valid()&&wp>=VK_LEFT && wp<=VK_DOWN) {
                int step=(GetKeyState(VK_SHIFT)&0x8000)?10:1;
                area.x=std::clamp(area.x+step*((wp==VK_RIGHT)-(wp==VK_LEFT)),0,display.w-area.w);
                area.y=std::clamp(area.y+step*((wp==VK_DOWN)-(wp==VK_UP)),0,display.h-area.h);
                InvalidateRect(wnd,nullptr,FALSE);
            }
            return 0;
        case WM_KILLFOCUS:
        case WM_DISPLAYCHANGE:
        case WM_RBUTTONDOWN:
        case WM_CLOSE:close(false);return 0;
        }
        return DefWindowProcW(wnd,msg,wp,lp);
    }
    static LRESULT CALLBACK route(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
        auto* self=reinterpret_cast<Picker*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE) {
            self=static_cast<Picker*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->wnd=hwnd;SetWindowLongPtrW(hwnd,GWLP_USERDATA,LONG_PTR(self));
        }
        if(!self)return DefWindowProcW(hwnd,msg,wp,lp);
        try {return self->message(msg,wp,lp);}
        catch(const Failure& e){self->error=e.message;self->close(false);}
        catch(...){self->error=L"无法显示框选区域";self->close(false);}
        return 0;
    }
};
}
bool selectArea(HWND parent,HMONITOR monitor,Bounds& crop) {
    Picker picker;
    const auto d=screen(monitor);
    picker.display=d;
    if(crop.usable(d.w,d.h))picker.area=crop;
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc=Picker::route;
    wc.style=CS_DBLCLKS;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"FrameCapture.SelectArea";
    RegisterClassExW(&wc);
    auto window=CreateWindowExW(WS_EX_LAYERED|WS_EX_TOPMOST|WS_EX_APPWINDOW,
        wc.lpszClassName,L"框选录制区域",WS_POPUP,d.x,d.y,d.w,d.h,
        nullptr,nullptr,wc.hInstance,&picker);
    must(window!=nullptr,L"无法创建选区");
    picker.scale=GetDpiForWindow(window)/96.f;
    bool minimized=!!IsIconic(parent);
    if(!minimized)ShowWindow(parent,SW_HIDE);
    ShowWindow(window,SW_SHOW);
    SetForegroundWindow(window);
    InvalidateRect(window,nullptr,FALSE);
    MSG msg{};
    while(!picker.done) {
        int got=GetMessageW(&msg,nullptr,0,0);
        if(got<=0) { if(!got)PostQuitMessage(int(msg.wParam));break; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DestroyWindow(window);
    if(!minimized) {
        ShowWindow(parent,SW_SHOWNOACTIVATE);
        SetForegroundWindow(parent);
    }
    if(!picker.error.empty())fail(picker.error);
    if(picker.confirmed)crop=picker.area;
    return picker.confirmed;
}
}
