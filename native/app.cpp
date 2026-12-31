#include "overlay.h"
#include "editor.h"
#include "share.h"
#include "tray.h"
#include "cli.h"
#include <utility>
#ifdef FC_TEST
#include "fixture.h"
#endif
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <dbt.h>

namespace fc {
namespace {
using A=Action;
#ifdef FC_TEST
constexpr wchar_t windowClass[]=L"FrameCapture.QA.2";
#else
constexpr wchar_t windowClass[]=L"FrameCapture.Main.1";
#endif
constexpr UINT msgShow=WM_APP+1,msgEdit=WM_APP+2,msgToggle=WM_APP+3,msgRecording=WM_APP+4;
constexpr UINT msgTrim=WM_APP+8;
constexpr UINT_PTR timerRecording=1,timerNotice=2,timerDisplays=3,timerTray=4;
constexpr wchar_t badTarget[]=L"原显示器或选区不可用，请重新选择";

struct Window {
    HWND hwnd{},edit{},tip{};
    HFONT editFont{};
    TOOLINFOW tipInfo{sizeof(tipInfo)};
    HINSTANCE instance{GetModuleHandleW(nullptr)};
    Canvas canvas;
    TrayIcon tray;
    UINT taskbarCreated{};
    unsigned trayRetries{};
    bool inTray{};
    wstring trayIssue;
    std::unique_ptr<ClipEditor> editor;
    View v;
    Library lib;
    std::unique_ptr<Capture> rec;
    cli::Session control;
    std::unique_ptr<cli::Trim> trimming;
    float scale=1;
    bool modal{},closing{},hotHeld{},scrolling{},fatal{},layingOut{};
    int wheel{};
    int editIndex=-1;
    POINT mainCenter{};
    Button pressed{};
    POINT dragOrigin{};
    uint64_t pressedTake{};
    wstring tooltip;
    int px(float n)const {return int(std::lround(scale*n));}
    void invalidate() {if(hwnd&&!inTray) InvalidateRect(hwnd,nullptr,FALSE);}
    FloatingFrame frame;
    bool closeFrameAfterStop{},selecting{};
    int monitorIndex()const {return v.current(lib).region?v.areaIndex:v.fullIndex;}
    bool haveTarget()const {
        const auto& s=v.current(lib);
        int i=monitorIndex();
        if(i<0||i>=int(v.displays.size()))return false;
        auto b=v.displays[i].bounds;
        return !s.region||s.crop.usable(b.w,b.h);
    }
    void mapDisplays() {
        auto& s=v.session?*v.session:lib.config;
        v.fullIndex=findDisplay(v.displays,s.fullId);
        v.areaIndex=findDisplay(v.displays,s.areaId,s.monitor);
        if(v.fullIndex>=0 && s.fullId.empty())s.fullId=v.displays[v.fullIndex].key;
        if(v.areaIndex>=0 && s.areaId.empty() && s.crop.w)s.areaId=v.displays[v.areaIndex].key;
        invalidate();
    }
    void refreshDisplays() {
        v.displays=connectedDisplays();
        mapDisplays();
    }
    void syncFrame() {
        if(closing || selecting || editor || (inTray&&!v.busy)) {frame.hide();return;}
        if(v.menu && v.menuCursor>=0) {
            const auto& d=v.displays.at(v.menuCursor);
            frame.show(hwnd,d.handle,{},false,false);
            return;
        }
        auto& s=v.current(lib);
        if(!s.region||!haveTarget()) {
            frame.hide();return;
        }
        auto& d=v.displays.at(monitorIndex());
        frame.show(hwnd,d.handle,s.crop,true,v.busy,v.stopping,v.elapsed);
    }
    void cursorDisplay(int index) {
        if(v.displays.empty())return;
        v.menuCursor=std::clamp(index,0,int(v.displays.size())-1);
        int rows=v.visibleDisplays();
        v.menuFirst=std::clamp(v.menuFirst,std::max(0,v.menuCursor-rows+1),
            std::min(v.menuCursor,int(v.displays.size())-rows));
        syncFrame();invalidate();
    }
    void menuOpen() {
        refreshDisplays();
        clearHover();v.menu=true;v.menuFirst=0;wheel=0;
        cursorDisplay(monitorIndex()<0?findDisplay(v.displays,{}):monitorIndex());
    }
    void menuClose() {
        if(!v.menu)return;
        v.menu=false;v.menuCursor=-1;wheel=0;clearHover();syncFrame();
    }
    void chooseFull(int index) {
        if(index<0||index>=int(v.displays.size()))return;
        auto& s=lib.config;
        v.menu=false;v.menuCursor=-1;wheel=0;
        v.fullIndex=index;
        s.fullId=v.displays[index].key;
        s.region=false;
        trayIssue.clear();updateTray();
        clearHover();syncFrame();lib.save();
    }
    void chooseArea(int index,Bounds crop) {
        auto& d=v.displays.at(index);
        if(!crop.usable(d.bounds.w,d.bounds.h))fail(L"选区无效，请重新框选");
        auto& s=lib.config;
        v.areaIndex=index;
        s.monitor=d.device;s.areaId=d.key;
        s.crop=crop;s.region=true;
        trayIssue.clear();updateTray();
        clearHover();syncFrame();lib.save();
    }
    void areaMode(bool reselect) {
        refreshDisplays();
        auto& s=lib.config;
        int i=monitorIndex();
        if(i<0)i=findDisplay(v.displays,{});
        if(i<0)fail(L"请选择已连接的显示器");
        auto d=v.displays[i];
        if(!reselect) {
            // Show the frame immediately, including on the very first use.
            auto b=d.bounds;
            auto crop=s.crop;
            if(i!=v.areaIndex||!crop.usable(b.w,b.h)) {
                int w=std::min(1280,b.w*2/3)&~1,h=std::min(720,b.h*2/3)&~1;
                crop={(b.w-w)/2,(b.h-h)/2,w,h};
            }
            chooseArea(i,crop);return;
        }
        Bounds crop{};
        selecting=modal=true;
        frame.hide();
        bool ok=false;
        try {ok=selectArea(hwnd,d.handle,crop);}
        catch(...) {selecting=modal=false;syncFrame();throw;}
        selecting=modal=false;
        clearHover();refreshDisplays();
        int index=findDisplay(v.displays,d.key);
        if(ok&&index>=0)chooseArea(index,crop);
        else syncFrame();
    }
    void onFrame(FrameAction a) {
        using F=FrameAction;
        if(closing||modal||selecting||editor)return;
        if(a==F::Error) {frame.hide();problem(L"悬浮框显示异常，请使用主界面控制录制");return;}
        if(v.menu||!v.current(lib).region)return;
        if(a==F::Close&&v.busy) {
            closeFrameAfterStop=!v.session;
            if(!v.stopping)toggle();
            return;
        }
        if(a==F::Toggle) {toggle();return;}
        if(v.busy)return;
        // Resolve the toolbar's screen, even if the main window is elsewhere.
        // Keep the last crop untouched for the next switch back to area mode.
        if(a==F::Select) {areaMode(true);return;}
        if(a==F::Full||a==F::Close||a==F::Changed) {
            for(int i=0;i<int(v.displays.size());++i) {
                if(v.displays[i].handle!=frame.display())continue;
                if(a==F::Changed)chooseArea(i,frame.crop());
                else chooseFull(i);
                return;
            }
            syncFrame();
        }
    }
    void askDelete(int index) {
        if(trimming||index<0||index>=int(lib.takes.size())||v.pending.id)return;
        choose(index);
        v.pending=lib.prepareDelete(size_t(index));
        v.notice.clear();
        clearHover();
        v.focus={{},A::Confirm};
    }
    void endDelete(bool confirmed) {
        if(!v.pending.id)return;
        auto target=std::exchange(v.pending,DeleteTarget{});
        clearHover();
        if(!confirmed)return;
        modal=true;
        int index{};
        try {index=int(lib.erase(target));}
        catch(...) {modal=false;throw;}
        modal=false;
        v.first=std::clamp(v.first,0,std::max(0,int(lib.takes.size())-v.rows));
        if(lib.takes.empty())v.selected=-1;
        else choose(index);
        hint(target.missing?L"已从列表移除":L"录像已移入回收站");
    }
    void openEditor(int index) {
        if(index<0||index>=int(lib.takes.size())||editor)return;
        if(rec||trimming){hint(L"请先等待当前任务结束");return;}
        choose(index);
        mainCenter=center();
        clearHover();v.notice.clear();
        frame.hide();
        try {
            editor=std::make_unique<ClipEditor>(hwnd,lib.takes[index]);
#ifdef FC_TEST
            editor->silenceTestPlayback();
#endif
            if(tip)SendMessageW(tip,TTM_ACTIVATE,FALSE,0);
            SetWindowTextW(hwnd,L"裁切   FrameCapture");
            layout(mainCenter);
            UpdateWindow(hwnd); // Show the cached cover before decoding completes.
        } catch(...) {
            editor.reset();
            SetWindowTextW(hwnd,L"FrameCapture");
            if(tip)SendMessageW(tip,TTM_ACTIVATE,TRUE,0);
            layout(mainCenter);
            syncFrame();
            throw;
        }
    }
    void leaveEditor() {
        auto r=editor->releaseResult();
        editor.reset();
        if(tip)SendMessageW(tip,TTM_ACTIVATE,TRUE,0);
        SetWindowTextW(hwnd,L"FrameCapture");
        clearHover();
        if(!r.file.empty()) {
            try {
                lib.add(r,canvas.wic.Get());
                v.first=0;v.selected=0;
                hint(L"已保存  "+r.file.filename().wstring());
            } catch(...) {hint(L"片段已保存到原目录，更新列表失败");}
        }
        layout(mainCenter);
        syncFrame();
    }
    void layout(POINT center) {
        if(layingOut)return;
        layingOut=true;
        HMONITOR mon=MonitorFromPoint(center,MONITOR_DEFAULTTONEAREST);
        auto work=monitorInfo(mon).rcWork;
        scale=GetDpiForWindow(hwnd)/96.f;
        float width=editor?float(Timeline::width):574.f,height=editor?float(Timeline::height):465.f;
        scale=std::min(scale,std::min((work.right-work.left-16)/width,(work.bottom-work.top-16)/height));
        v.rows=std::clamp(int(((work.bottom-work.top-16)/scale-339)/63),2,5);
        v.width=editor?Timeline::width:574;
        v.height=editor?Timeline::height:339+63*v.rows;
        const int w=px(float(v.width)),h=px(float(v.height)),r=px(56);
        const int x=std::clamp(int(center.x)-w/2,int(work.left),std::max(int(work.left),int(work.right)-w));
        const int y=std::clamp(int(center.y)-h/2,int(work.top),std::max(int(work.top),int(work.bottom)-h));
        SetWindowPos(hwnd,nullptr,x,y,w,h,SWP_NOACTIVATE|SWP_NOZORDER);
        HRGN region=CreateRoundRectRgn(0,0,w+1,h+1,r,r);
        if(!SetWindowRgn(hwnd,region,TRUE))DeleteObject(region);
        if(tip) {
            GetClientRect(hwnd,&tipInfo.rect);
            SendMessageW(tip,TTM_NEWTOOLRECTW,0,LPARAM(&tipInfo));
        }
        layingOut=false;
        if(editor)editor->layout(scale);
        invalidate();
    }
    POINT center()const {
        RECT r{};GetWindowRect(hwnd,&r);
        return {(r.left+r.right)/2,(r.top+r.bottom)/2};
    }
    void hint(const wstring& msg) {
        v.notice=msg;
        SetTimer(hwnd,timerNotice,3500,nullptr);
        invalidate();
    }
    // Visibility and capture lifetime are independent. The original HWND
    // remains the raw-input sink, even when it has no taskbar button.
    bool updateTray(bool force=false) {
        if(!tray.attached())return false;
        TrayStatus state=TrayStatus::Idle;
        wstring text=L"FrameCapture · 就绪";
        if(trimming) {
            state=TrayStatus::Saving;
            text=L"FrameCapture · 正在保存片段";
        } else if(v.stopping) {
            state=TrayStatus::Saving;
            text=L"FrameCapture · 保存中…";
        } else if(v.busy) {
            state=TrayStatus::Recording;
            text=v.elapsed<0?L"FrameCapture · 正在准备录制":L"正在录制 · "+duration(v.elapsed,true);
        } else if(!haveTarget()||!trayIssue.empty()) {
            state=TrayStatus::Warning;
            text=haveTarget()?trayIssue:badTarget;
        }
        if(tray.update(state,text,v.elapsed,force)) {
            if(trayRetries)KillTimer(hwnd,timerTray);
            trayRetries=0;
            return true;
        }
        // Explorer can be briefly unavailable during startup or a restart.
        // Only arm a bounded retry on failure, never an idle polling timer.
        if(!closing&&!trayRetries) {
            trayRetries=1;
            SetTimer(hwnd,timerTray,750,nullptr);
        }
        return false;
    }
    void retryTray() {
        KillTimer(hwnd,timerTray);
        if(!trayRetries||closing||updateTray(true))return;
        if(++trayRetries<=3) {
            SetTimer(hwnd,timerTray,750u*trayRetries,nullptr);
            return;
        }
        trayRetries=0;
        // Never leave the user with a hidden window and no way back.
        if(inTray) {
            inTray=false;
            ShowWindow(hwnd,SW_SHOWMINNOACTIVE);
            syncFrame();
        }
    }
    void restoreMain() {
        if(closing)return;
        const bool hidden=std::exchange(inTray,false);
        if(IsIconic(hwnd))ShowWindow(hwnd,SW_RESTORE);
        else if(hidden||!IsWindowVisible(hwnd))ShowWindow(hwnd,SW_SHOW);
        SetForegroundWindow(hwnd);
        if(hidden) {
            layout(center());
            syncFrame();
        }
        if(!trayIssue.empty()) {
            hint(trayIssue);
            trayIssue.clear();
            updateTray();
        } else if(hidden&&!haveTarget())hint(badTarget);
        invalidate();
    }
    void hideToTray() {
        if(inTray||closing)return;
        if(!updateTray(true)) {
            hint(L"系统托盘暂不可用，请稍后重试");
            return;
        }
        if(GetCapture()==hwnd)ReleaseCapture();
        clearHover();
        KillTimer(hwnd,timerNotice);
        v.notice.clear();
        inTray=true;
        ShowWindow(hwnd,SW_HIDE);
        if(!v.busy)frame.hide();
    }
    void problem(const wstring& message) {
        const bool notify=inTray||IsIconic(hwnd);
        trayIssue=message;
        bool ready=updateTray();
        if(notify&&!closing) {
            if(ready&&tray.warn(message))return;
            restoreMain();
        }
        if(closing||message.size()>32) {
            modal=true;
            MessageBoxW(hwnd,message.c_str(),L"FrameCapture",MB_OK|MB_ICONWARNING);
            modal=false;
        } else hint(message);
    }
    void stopRecording() {
        if(!rec||v.stopping)return;
        rec->stop();
        v.stopping=true;
        frame.update(true,v.elapsed);
        updateTray();
        invalidate();
    }
    void exitApp() {
        if(closing)return;
        closing=true;
        KillTimer(hwnd,timerTray);
        if(trimming) {
            trimming->status.cancel=true;
        } else if(rec) {
            // The capture completion message will publish the file and close.
            stopRecording();
        } else DestroyWindow(hwnd);
    }
    wstring trayTarget()const {
        if(!haveTarget())return L"请重新选择显示器或区域";
        const auto& display=v.displays[monitorIndex()];
        const auto& cfg=v.current(lib);
        auto bounds=cfg.region?cfg.crop:display.bounds;
        wstring mode=cfg.region?L"框选区域":L"全屏";
        return mode+L" · 显示器 "+std::to_wstring(display.number)+L"   "+dimensions(bounds.w,bounds.h);
    }
    void trayCommand(TrayAction action) {
        using T=TrayAction;
        if(action==T::None||closing||modal)return;
        if(action==T::Menu) {
            const bool available=!editor&&!edit&&!v.pending.id&&!v.menu&&!frame.inDrag()&&!trimming;
            action=tray.menu({trayTarget(),lib.config.shortcut.label(),
                available&&!v.learning&&haveTarget(),!lib.takes.empty(),available,
                !editor||!editor->isSaving()});
        }
        if(closing||modal||!IsWindow(hwnd))return;
        switch(action) {
        case T::Open:restoreMain();break;
        case T::Start:if(!rec)toggle();break;
        case T::Stop:stopRecording();break;
        case T::Play:if(!lib.takes.empty())play(hwnd,lib.takes.front().path);break;
        case T::Folder:openFolder();break;
        case T::Settings:
            if(!editor&&!v.pending.id&&!v.menu&&!edit) {
                restoreMain();
                showSettings(true);
            }
            break;
        case T::Exit:
            if(!editor||!editor->isSaving())exitApp();
            break;
        default:break;
        }
    }
    void openFolder() {
        const auto folder=v.current(lib).folder;
        fs::create_directories(folder);
        showFile(hwnd,folder);
    }
    void create(bool background=false) {
#ifdef FC_TEST
        lib.load(executable().parent_path()/L"qa");
        frame.inspectBar=true;
        frame.offscreen=background;
#else
        lib.load();
#endif
        refreshDisplays();
        v.selected=lib.takes.empty()?-1:0;
        WNDCLASSEXW wc{sizeof(wc)};
        wc.style=CS_DBLCLKS|CS_DROPSHADOW;
        wc.lpfnWndProc=route;
        wc.hInstance=instance;
        wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(101));
        wc.hIconSm=HICON(LoadImageW(instance,MAKEINTRESOURCEW(101),IMAGE_ICON,16,16,LR_SHARED));
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        wc.lpszClassName=windowClass;
        must(RegisterClassExW(&wc)!=0,L"注册窗口失败");
        auto r=monitorInfo(primaryMonitor()).rcWork;
        POINT pt{(r.left+r.right)/2,(r.top+r.bottom)/2};
        hwnd=CreateWindowExW(WS_EX_APPWINDOW,windowClass,L"FrameCapture",
            WS_POPUP|WS_MINIMIZEBOX|WS_SYSMENU|WS_CLIPCHILDREN,pt.x-287,pt.y-327,574,654,
            nullptr,nullptr,instance,this);
        must(hwnd!=nullptr,L"创建主窗口失败");
        tip=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,TOOLTIPS_CLASSW,nullptr,
            WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,0,0,0,0,hwnd,nullptr,instance,nullptr);
        if(tip) {
            tipInfo.uFlags=TTF_SUBCLASS;
            tipInfo.hwnd=hwnd;
            tipInfo.uId=1;
            tipInfo.lpszText=const_cast<LPWSTR>(L"");
            GetClientRect(hwnd,&tipInfo.rect);
            SendMessageW(tip,TTM_ADDTOOLW,0,LPARAM(&tipInfo));
            SendMessageW(tip,TTM_SETMAXTIPWIDTH,0,440);
            SendMessageW(tip,TTM_SETDELAYTIME,TTDT_INITIAL,650);
        }
        layout(pt);
        taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
        tray.attach(hwnd);
        updateTray();
        // A registered MOD_ALT hotkey also reserves the opposite Alt key.
        // Match only the configured key's make/break, never suppress input.
        RAWINPUTDEVICE keyboard{1,6,RIDEV_INPUTSINK,hwnd};
        if(!RegisterRawInputDevices(&keyboard,1,sizeof(keyboard)))hint(L"全局快捷键不可用，请使用录制按钮");
        if(background)inTray=updateTray(true);
        if(!inTray) {
            ShowWindow(hwnd,background?SW_SHOWMINNOACTIVE:SW_SHOWNORMAL);
            UpdateWindow(hwnd);
        }
        syncFrame();
        if(!haveTarget())hint(badTarget);
        SetPropW(hwnd,cli::readyProperty,HANDLE(cli::protocol));
    }
    void paint() {
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(hwnd,&ps);
        RECT client{};GetClientRect(hwnd,&client);
        try {
            if(!inTray && !IsIconic(hwnd) && client.right>0 && client.bottom>0) {
                canvas.begin(client.right,client.bottom,scale,editor?&ps.rcPaint:nullptr);
                if(editor)editor->draw(canvas);
                else v.draw(canvas,lib);
                canvas.end();
                canvas.blit(dc);
            }
        }catch(...) {EndPaint(hwnd,&ps);throw;}
        EndPaint(hwnd,&ps);
    }
    void clearHover() {
        if(tip)SendMessageW(tip,TTM_POP,0,0);
        tooltip.clear();
        v.hover={};pressed={};
        if(!v.pending.id)v.focus={};
        invalidate();
    }
    void showSettings(bool open) {
        if(open==v.settings)return;
        v.settings=open;
        v.learning=false;v.learnError.clear();v.notice.clear();
        // Keep the host window, selection and scroll offset intact.
        v.buttons.clear();
        clearHover();
        if(hwnd)UpdateWindow(hwnd);
    }
    Options captureOptions()const {
        const auto& cfg=v.current(lib);
        Options o;
        o.folder=cfg.folder;
        o.monitor=v.displays[monitorIndex()].handle;
        o.region=cfg.region;
        if(o.region)o.crop=cfg.crop;
        o.loopback=cfg.loopback;o.mic=cfg.mic;
        o.cursor=cfg.cursor;o.clicks=cfg.clicks;
        return o;
    }
    void toggle() {
        if(editor || modal || closing || trimming || frame.inDrag())return;
        if(rec) {stopRecording();return;}
        if(v.learning || edit || v.pending.id || v.menu)return;
        if(v.settings)showSettings(false);
        refreshDisplays();
        if(!haveTarget()) {
            frame.hide();problem(badTarget);return;
        }
        beginCapture(captureOptions());
    }
    void beginCapture(Options o) {
        o.onStateChange=[window=hwnd]() noexcept {PostMessageW(window,msgRecording,0,0);};
#ifdef FC_TEST
        o.fixture=testSource();
        o.tone=o.loopback||o.mic;
        o.loopback=false;
        o.mic=false;
        o.cursor=o.clicks=false;
#endif
        auto task=std::make_unique<Capture>();
        if(tip)SendMessageW(tip,TTM_POP,0,0);
        // This keeps the controls visible to the user but out of screen capture.
        const bool excluded=!!SetWindowDisplayAffinity(hwnd,WDA_EXCLUDEFROMCAPTURE);
#ifdef FC_TEST
        // The automated test needs to observe the recorder while it's running.
        SetWindowDisplayAffinity(hwnd,WDA_NONE);
#endif
        v.busy=true;v.stopping=false;v.elapsed=-1;
        trayIssue.clear();
        try {
            syncFrame();
#ifndef FC_TEST
            if(!frame.excluded())fail(L"无法从录制画面排除悬浮框，请检查系统版本");
#endif
            task->start(std::move(o));
        } catch(...) {
            v.busy=false;SetWindowDisplayAffinity(hwnd,WDA_NONE);syncFrame();throw;
        }
        rec=std::move(task);
        updateTray();
        v.notice.clear();
        clearHover();
        if(!excluded)hint(L"系统无法排除录屏窗口，可手动最小化");
        // Immediate start/finish notifications handle both transitions. The
        // timer updates whole seconds and covers missed or deferred messages.
        SetTimer(hwnd,timerRecording,1000,nullptr);
    }
    cli::Response currentStatus()const {
        using std::to_string;
        if(!rec) {
            if(trimming)return {0,R"({"success":true,"running":true,"state":"trimming","source":"cli"})"};
            if(editor)return {0,R"({"success":true,"running":true,"state":"editing","source":"manual"})"};
            return {0,R"({"success":true,"running":true,"state":"idle"})"};
        }
        const auto start=rec->startTime();
        const auto state=rec->stopping()||rec->done()?"saving":start?"recording":"starting";
        std::string json=R"({"success":true,"running":true,"state":")"+std::string(state)+"\"";
        if(!v.session)json+=",\"source\":\"manual\"";
        else json+=",\"source\":\"cli\",\"id\":"+cli::quote(control.id)+
                   ",\"max_duration\":"+cli::seconds(control.limit);
        if(haveTarget()) {
            const auto& d=v.displays[monitorIndex()];
            const auto& cfg=v.current(lib);
            const auto b=cfg.region?cfg.crop:Bounds{0,0,d.bounds.w&~1,d.bounds.h&~1};
            json+=",\"monitor\":"+to_string(d.number)+",\"x\":"+to_string(b.x)+",\"y\":"+to_string(b.y)+
                  ",\"width\":"+to_string(b.w)+",\"height\":"+to_string(b.h);
        }
        auto elapsed=start?std::max<Ticks>(0,now()-start):0;
        json+=",\"fps\":"+to_string(fps)+",\"duration\":"+cli::seconds(elapsed*fps/second)+"}";
        return {0,std::move(json)};
    }
    void startCommand(const cli::Request& request,const cli::Reply& reply) {
        refreshDisplays();
        Settings cfg=lib.config;
        int index=monitorIndex();
        if(request.monitor) {
            index=-1;
            for(int i=0;i<int(v.displays.size());++i)
                if(v.displays[i].number==request.monitor)index=i;
            // --monitor alone explicitly requests the entire display.
            cfg.region=false;
        }
        if(index<0)throw cli::error("INVALID_TARGET",L"找不到目标显示器，请先执行 displays",2);
        const auto& d=v.displays[index];
        if(request.region){cfg.region=true;cfg.crop=*request.region;}
        if(cfg.region) {cfg.areaId=d.key;cfg.monitor=d.device;}
        else cfg.fullId=d.key;
        const auto b=cfg.region?cfg.crop:Bounds{0,0,d.bounds.w&~1,d.bounds.h&~1};
        if(!b.usable(d.bounds.w,d.bounds.h)||b.w>maxEdge||b.h>maxEdge)
            throw cli::error("INVALID_TARGET",L"录制范围无效，请检查显示器尺寸、选区及 4096 像素限制",2);
        if(!request.folder.empty())cfg.folder=request.folder;
        cfg.loopback=request.audio.value_or(cfg.loopback);
        cfg.mic=request.mic.value_or(cfg.mic);
        cfg.cursor=request.cursor.value_or(cfg.cursor);
        cfg.clicks=request.clicks.value_or(cfg.clicks);
        const size_t stem=std::max<size_t>(15,request.name.size());
        if(stem>246||cfg.folder.native().size()+std::max<size_t>(54,stem+11)>=MAX_PATH)
            throw cli::error("INVALID_ARGUMENT",L"文件名或保存目录过长，请使用较短的路径",2);
        auto id=L"rec_"+cli::uniqueId();
        v.session=std::make_unique<Settings>(std::move(cfg));
        mapDisplays();
        try {
            auto options=captureOptions();
            options.name=request.name;
            options.frameLimit=request.frameLimit;
            if(request.verb==cli::Verb::Start)control.ready=reply;
            else control.finishing.push_back(reply);
            control.limit=options.frameLimit;
            control.id=std::move(id);
            beginCapture(std::move(options));
        } catch(...) {
            control.ready={};control.finishing.clear();control.id.clear();
            v.session.reset();mapDisplays();syncFrame();
            throw;
        }
    }
    void command(const cli::Request& request,const cli::Reply& reply) {
        using cli::Verb;
        if(request.verb==Verb::Status) {reply.send(currentStatus());return;}
        if(request.verb==Verb::Stop) {
            // Check the receipt first, even when another recording has begun.
            for(const auto& [id,response]:control.recent)
                if(request.id==id){reply.send(response);return;}
            if(rec&&!v.session)throw cli::error("MANUAL_RECORDING",L"不能通过命令停止手动录像",3,",\"source\":\"manual\"");
            if(!rec||control.id!=request.id)throw cli::error("UNKNOWN_ID",L"未找到匹配的录制任务",3);
            if(control.finishing.size()>=32)throw cli::error("BUSY",L"等待保存的请求过多",3);
            control.finishing.push_back(reply);
            stopRecording();return;
        }
        if(rec)throw cli::error("ALREADY_RECORDING",L"已有录制任务",3,
            v.session?",\"source\":\"cli\"":",\"source\":\"manual\"");
        if(closing||fatal||modal||editor||trimming||frame.inDrag()||v.learning||edit||v.pending.id||v.menu||v.settings||
           v.busy||v.session)
            throw cli::error("BUSY",L"当前操作尚未完成",3);
        if(request.verb==Verb::Start||request.verb==Verb::Record) {
            startCommand(request,reply);return;
        }
        if(request.verb!=Verb::Trim)throw cli::error("INVALID_ARGUMENT",L"无效的命令",2);
        bool region=false;
        for(const auto& t:lib.takes)if(!_wcsicmp(t.path.c_str(),request.input.c_str())) {region=t.region;break;}
        auto job=std::make_unique<cli::Trim>();
        job->reply=reply;
        job->worker=std::jthread([p=job.get(),window=hwnd,path=request.input,range=request.range,region] {
            try {p->result=trimFile(path,range,region,p->status);}
            catch(const Failure& e){p->result.error=e.message;}
            catch(...){p->result.error=L"保存片段失败";}
            PostMessageW(window,msgTrim,0,0);
        });
        trimming=std::move(job);
        updateTray();
    }
    void finishTrim() {
        if(!trimming)return;
        auto job=std::move(trimming);
        job->worker.join();
        auto& r=job->result;
        if(!r.file.empty()) {
            try {
                lib.add(r,canvas.wic.Get());
                v.first=0;v.selected=0;clearHover();
            } catch(...) {r.error=L"片段已保存，更新列表失败";}
        }
        job->reply.send(cli::saved({},r,r.error,true));
        if(closing)DestroyWindow(hwnd);
        else updateTray();
    }
    void tick() {
        if(!rec)return;
        if(!rec->done()) {
            if(rec->stopping()&&!v.stopping) {
                v.stopping=true;
                frame.update(true,v.elapsed);
                updateTray();invalidate();
            }
            auto start=rec->startTime();
            if(start&&control.ready.pipe&&!v.stopping) {
                control.ready.send(currentStatus());
                control.ready={};
            }
            int secs=start?int((now()-start)/second):-1;
            if(v.elapsed!=secs) {
                v.elapsed=secs;
                frame.update(v.stopping,secs);
                updateTray();
                SetWindowTextW(hwnd,(L"● "+duration(std::max(0,secs),true)+L"   FrameCapture").c_str());
                invalidate();
            }
            if(start) {
                const auto remaining=start+(Ticks(secs)+1)*second-now();
                const auto ms=std::clamp<Ticks>((remaining+9999)/10000,USER_TIMER_MINIMUM,1000);
                SetTimer(hwnd,timerRecording,UINT(ms),nullptr);
            }
            return;
        }
        KillTimer(hwnd,timerRecording);
        auto complete=std::move(rec);
        auto& r=complete->join();
        SetWindowDisplayAffinity(hwnd,WDA_NONE);
        SetWindowTextW(hwnd,L"FrameCapture");
        v.busy=v.stopping=false;v.elapsed=-1;
        clearHover();
        lib.diagnostics(r);
        wstring error=r.error;
        if(!r.file.empty()) {
            if(edit)endEdit(false);
            v.first=0;v.selected=0;
            try {lib.add(r,canvas.wic.Get());}
            catch(...) {error=L"录像已保存，更新列表失败";}
        }
        const bool automated=bool(v.session);
        if(automated) {
            control.finish(cli::saved(control.id,r,error));
            v.session.reset();
            mapDisplays();
        }
        if(!closing&&closeFrameAfterStop) {
            closeFrameAfterStop=false;
            chooseFull(monitorIndex());
        } else if(!closing)syncFrame();
        if(!error.empty()) {
            if(!r.file.empty())error+=L"。已保存可用部分";
            if(automated) {trayIssue=error;updateTray();if(!inTray)hint(error);}
            else problem(error);
        } else if(!closing)updateTray();
        if(closing)DestroyWindow(hwnd);
    }

    void choose(int pos) {
        if(lib.takes.empty())return;
        v.selected=std::clamp(pos,0,int(lib.takes.size())-1);
        if(v.selected<v.first)v.first=v.selected;
        if(v.selected>=v.first+v.rows)v.first=v.selected-v.rows+1;
        invalidate();
    }
    void scroll(int first) {
        v.first=std::clamp(first,0,std::max(0,int(lib.takes.size())-v.rows));
        clearHover();
    }
    void scrollTo(float y) {
        float h=12.f+v.rows*63-28;
        float th=std::max(18.f,h*v.rows/lib.takes.size());
        scroll(int(std::round((y-287-th/2)/(h-th)*(int(lib.takes.size())-v.rows))));
    }
    static LRESULT CALLBACK editProc(HWND field,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR owner) {
        if(msg==WM_KEYDOWN && (wp==VK_RETURN || wp==VK_ESCAPE)) {
            PostMessageW(HWND(owner),msgEdit,wp==VK_RETURN,LPARAM(field));return 0;
        }
        if(msg==WM_CHAR && (wp==VK_RETURN || wp==VK_ESCAPE))return 0;
        if(msg==WM_KILLFOCUS)PostMessageW(HWND(owner),msgEdit,2,LPARAM(field));
        return DefSubclassProc(field,msg,wp,lp);
    }
    void beginEdit(int index) {
        if(trimming || edit || index<0 || index>=int(lib.takes.size()) || v.settings || v.stopping)return;
        choose(index);
        editIndex=index;
        auto b=v.nameBox();
        auto name=lib.takes[index].path.stem().wstring();
        edit=CreateWindowExW(0,WC_EDITW,name.c_str(),WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL|WS_BORDER,
            px(b.x),px(b.y+4),px(b.w),px(b.h-2),hwnd,nullptr,instance,nullptr);
        must(edit!=nullptr,L"无法编辑文件名");
        editFont=CreateFontW(-px(14),0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
        SendMessageW(edit,WM_SETFONT,WPARAM(editFont),TRUE);
        SendMessageW(edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELONG(px(4),px(4)));
        SendMessageW(edit,EM_SETLIMITTEXT,251,0);
        SetWindowSubclass(edit,editProc,1,DWORD_PTR(hwnd));
        SetFocus(edit);
        SendMessageW(edit,EM_SETSEL,0,-1);
        clearHover();
    }
    bool endEdit(bool commit,bool blur=false) {
        if(!edit)return true;
        if(commit) {
            wchar_t name[260]{};
            GetWindowTextW(edit,name,260);
            try {lib.rename(editIndex,name);}
            catch(const Failure& e) {
                hint(e.message);
                if(!blur) {SetFocus(edit);return false;}
            }
        }
        HWND old=edit;
        edit=nullptr;editIndex=-1;
        RemoveWindowSubclass(old,editProc,1);
        DestroyWindow(old);
        if(editFont){DeleteObject(editFont);editFont=nullptr;}
        if(!blur)SetFocus(hwnd);
        invalidate();
        return true;
    }
    void act(Button b) {
        auto& s=lib.config;
        if(modal||closing)return;
        if(v.pending.id) {
            if(b.is(A::Confirm))endDelete(true);
            else if(b.is(A::Cancel)||b.is(A::Dismiss))endDelete(false);
            return;
        }
        if(v.menu) {
            if(b.action==A::Monitor)chooseFull(b.i);
            else menuClose();
            return;
        }
        if(v.settings) {
            if(b.is(A::Dismiss)||b.is(A::CloseSettings)) {showSettings(false);return;}
            if(!b.is(A::Learn)&&!b.is(A::Restore)&&!b.is(A::Cursor)&&!b.is(A::Clicks)&&!b.is(A::CloseToTray))return;
        }
        if(v.learning && b.action!=A::Learn) {v.learning=false;v.learnError.clear();}
        if(v.busy && (b.is(A::Area)||b.is(A::Full)||b.is(A::System)||b.is(A::Mic)||
            b.is(A::Directory)||b.is(A::Learn)||b.is(A::Restore)||b.is(A::Cursor)||b.is(A::Clicks)))return;
        switch(b.action) {
        case A::Settings: showSettings(true);return;
        case A::Min:ShowWindow(hwnd,SW_MINIMIZE);return;
        case A::Close:PostMessageW(hwnd,WM_CLOSE,0,0);return;
        case A::Full:menuOpen();return;
        case A::Area:areaMode(s.region);return;
        case A::Remove:askDelete(b.i);return;
        case A::Trim:openEditor(b.i);return;
        case A::System:s.loopback=!s.loopback;break;
        case A::Mic:s.mic=!s.mic;break;
        case A::Record:toggle();return;
        case A::OpenFolder:openFolder();return;
        case A::Directory: {
            modal=true;
            auto dir=pickFolder(hwnd,s.folder);
            modal=false;
            clearHover();
            if(dir.empty())return;
            s.folder=dir;break;
        }
        case A::Row:choose(b.i);return;
        case A::Rename:beginEdit(b.i);return;
        case A::Play:
        case A::Reveal:
            if(b.i>=0 && b.i<int(lib.takes.size())) {
                choose(b.i);
                if(b.action==A::Play)play(hwnd,lib.takes[b.i].path);
                else showFile(hwnd,lib.takes[b.i].path);
            }
            return;
        case A::Learn:v.learning=!v.learning;v.learnError.clear();invalidate();return;
        case A::Restore:s.shortcut={};hotHeld=false;break;
        case A::Cursor:s.cursor=!s.cursor;break;
        case A::Clicks:s.clicks=!s.clicks;break;
        case A::CloseToTray:s.closeToTray=!s.closeToTray;break;
        default:invalidate();return;
        }
        invalidate();
        lib.save();
    }
    void key(UINT vk,bool repeat,unsigned mods=0) {
        if(modal||edit||closing||editor)return;
        if(v.pending.id) {
            if(vk==VK_ESCAPE)endDelete(false);
            else if(vk==VK_TAB||vk==VK_LEFT||vk==VK_RIGHT) {
                const bool cancel=vk==VK_LEFT || (vk==VK_TAB&&!v.focus.is(A::Cancel));
                v.focus.action=cancel?A::Cancel:A::Confirm;
                invalidate();
            } else if((vk==VK_RETURN||vk==VK_SPACE)&&!repeat)endDelete(!v.focus.is(A::Cancel));
            return;
        }
        if(v.menu) {
            if(vk==VK_ESCAPE || vk==VK_TAB)menuClose();
            else if(vk==VK_UP||vk==VK_DOWN)cursorDisplay(v.menuCursor+(vk==VK_UP?-1:1));
            else if(vk==VK_HOME)cursorDisplay(0);
            else if(vk==VK_END)cursorDisplay(int(v.displays.size())-1);
            else if((vk==VK_RETURN||vk==VK_SPACE)&&!repeat)chooseFull(v.menuCursor);
            return;
        }
        if(v.learning) {
            if(repeat || vk==VK_MENU || vk==VK_CONTROL || vk==VK_SHIFT || vk==VK_LWIN || vk==VK_RWIN)return;
            v.learnError.clear();
            Shortcut next{vk,mods};
            if(vk==VK_ESCAPE)v.learning=false;
            else if(vk==VK_F2)v.learnError=L"F2 用于重命名，请换一个快捷键";
            else if(vk=='C'&&mods==ctrl)v.learnError=L"Ctrl + C 用于复制，请换一个快捷键";
            else if(!next.valid())v.learnError=L"请按功能键，或组合键搭配字母、数字或 Insert";
            else {
                lib.config.shortcut=next;
                v.learning=false;hotHeld=true;
                lib.save();
            }
            invalidate();
            return;
        }
        if(vk==VK_ESCAPE) {
            if(v.settings)showSettings(false);
            else clearHover();
        } else if(vk==VK_TAB && !v.buttons.empty()) {
            int n=int(v.buttons.size());
            int i=0;
            while(i<n && !v.buttons[i].is(v.focus.action,v.focus.i))++i;
            int step=(GetKeyState(VK_SHIFT)&0x8000)?-1:1;
            if(i==n)i=step>0?-1:0;
            for(int k=0;k<n;++k) {
                i=(i+step+n)%n;
                auto a=v.buttons[i].action;
                if(a!=A::Scroll&&a!=A::Dismiss&&a!=A::None)break;
            }
            v.focus=v.buttons[i];
            invalidate();
        } else if((vk==VK_RETURN||vk==VK_SPACE)&&v.focus.action!=A::None&&!repeat) {
            act(v.focus);
        } else if(!v.settings) {
            if(vk==VK_UP || vk==VK_DOWN)choose(v.selected+(vk==VK_UP?-1:1));
            else if(vk==VK_HOME)choose(0);
            else if(vk==VK_END)choose(int(lib.takes.size())-1);
            else if(vk==VK_PRIOR||vk==VK_NEXT)choose(v.selected+(vk==VK_PRIOR?-v.rows:v.rows));
            else if(vk==VK_F2&&!repeat)beginEdit(v.selected);
            else if(vk=='C'&&mods==ctrl&&!repeat && v.selected>=0 && v.selected<int(lib.takes.size())) {
                copyRecording(hwnd,lib.takes[v.selected].path);
                hint(L"已复制录像文件");
            }
            else if(vk==VK_DELETE&&!repeat)askDelete(v.selected);
            else if(vk==VK_RETURN&&!repeat)act({{},A::Play,v.selected,{}});
        }
    }
    bool shortcutPressed(UINT key,UINT flags,unsigned mods) {
        const auto& hotkey=lib.config.shortcut;
        if(key!=hotkey.key)return false;
        if(key==VK_INSERT && !(flags&RI_KEY_E0))return false;
        if(flags&RI_KEY_BREAK){hotHeld=false;return false;}
        if(hotHeld)return false;
        hotHeld=true;
        if(editor||modal||closing||(!rec&&(v.learning||edit||v.pending.id||v.menu)))return false;
        return hotkey.mods==mods;
    }
    void shortcut(LPARAM lp) {
        RAWINPUT input{};
        UINT size=sizeof(input);
        if(GetRawInputData(HRAWINPUT(lp),RID_INPUT,&input,&size,sizeof(RAWINPUTHEADER))==UINT(-1))return;
        if(input.header.dwType!=RIM_TYPEKEYBOARD)return;
        const auto& k=input.data.keyboard;
        if(k.VKey==lib.config.shortcut.key&&shortcutPressed(k.VKey,k.Flags,modifiers()))
            PostMessageW(hwnd,msgToggle,0,0);
    }

    bool wantsDrag(WPARAM buttons,POINT p)const {
        if(!(buttons&MK_LBUTTON)||pressed.action!=A::Row||modal||closing||edit||
           editor||v.settings||v.menu||v.pending.id||pressed.i<0||
           pressed.i>=int(lib.takes.size())||lib.takes[pressed.i].id!=pressedTake)return false;
        const UINT dpi=GetDpiForWindow(hwnd);
        return std::abs(p.x-dragOrigin.x)>=GetSystemMetricsForDpi(SM_CXDRAG,dpi) ||
               std::abs(p.y-dragOrigin.y)>=GetSystemMetricsForDpi(SM_CYDRAG,dpi);
    }
    void dragRow() {
        // Shell drag & drop runs a nested message loop. Detach the path from
        // the list and disarm the pending click before giving up capture.
        const auto path=lib.takes[pressed.i].path;
        choose(pressed.i);
        clearHover();
        if(GetCapture()==hwnd)ReleaseCapture();
        UpdateWindow(hwnd);
        modal=true;
        try {dragRecording(hwnd,path);}
        catch(...) {modal=false;throw;}
        modal=false;
        if(rec)tick();
    }
    void pointer(float x,float y) {
        if(scrolling) {scrollTo(y);return;}
        Button hit=v.hit(x,y);
        SetCursor(LoadCursorW(nullptr,hit.action==A::None||hit.action==A::Dismiss?IDC_ARROW:IDC_HAND));
        if(!v.hover.is(hit.action,hit.i) || hit.hint!=v.hover.hint) {
            v.hover=hit;
            if(v.menu&&hit.action==A::Monitor&&v.menuCursor!=hit.i)cursorDisplay(hit.i);
            if(tip) {
                SendMessageW(tip,TTM_POP,0,0);
                tooltip=hit.hint;
                tipInfo.lpszText=tooltip.data();
                SendMessageW(tip,TTM_UPDATETIPTEXTW,0,LPARAM(&tipInfo));
            }
            TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,hwnd,0};TrackMouseEvent(&t);
            invalidate();
        }
    }
    LRESULT message(UINT msg,WPARAM wp,LPARAM lp) {
        if(msg==WM_COPYDATA&&lp) {
            return cli::receive(*reinterpret_cast<const COPYDATASTRUCT*>(lp),
                [this](const auto& request,const auto& reply){command(request,reply);});
        }
        if(msg==msgTrim) {finishTrim();return 0;}
        if(taskbarCreated&&msg==taskbarCreated&&!closing) {
            tray.forget();
            updateTray(true);
            return 0;
        }
        if(msg==trayMessage) {
            trayCommand(tray.event(wp,lp));
            return 0;
        }
        if(msg==WM_CLOSE&&fatal) {exitApp();return 0;}
        const float x=GET_X_LPARAM(lp)/scale,y=GET_Y_LPARAM(lp)/scale;
        if(editor) {
            LRESULT result{};
            if(editor->handle(msg,wp,lp,result)) {
                if(editor->closing)leaveEditor();
                return result;
            }
        }
        switch(msg) {
        case WM_ERASEBKGND:return TRUE;
        case WM_PAINT:paint();return 0;
        case WM_SETCURSOR:
            if(LOWORD(lp)==HTCLIENT) {
                SetCursor(LoadCursorW(nullptr,v.hover.action==A::None||v.hover.action==A::Dismiss?IDC_ARROW:IDC_HAND));return TRUE;
            }
            break;
        case WM_INPUT:shortcut(lp);break;
        case msgShow:restoreMain();return 0;
        case msgEdit:
            if(edit&&HWND(lp)==edit)endEdit(wp!=0,wp==2);
            return 0;
        case msgToggle:toggle();return 0;
        case msgRecording:if(!modal)tick();return 0;
        case frameCommand:onFrame(FrameAction(wp));return 0;
        case WM_TIMER:
            if(wp==timerTray) {retryTray();return 0;}
            if(wp==timerRecording&&!modal)tick();
            if(wp==timerDisplays && !selecting) {
                KillTimer(hwnd,timerDisplays);
                v.menu=false;clearHover();
                try {refreshDisplays();}
                catch(const Failure&) {
                    v.displays.clear();
                    v.fullIndex=v.areaIndex=-1;
                }
                if(!haveTarget()) {
                    stopRecording();
                    if(v.session) {trayIssue=badTarget;updateTray();}
                    else if(trayIssue!=badTarget)problem(badTarget);
                } else {
                    if(trayIssue==badTarget)trayIssue.clear();
                    updateTray();
                }
                syncFrame();
            }
            if(wp==timerNotice){KillTimer(hwnd,timerNotice);v.notice.clear();invalidate();}
            return 0;
        case WM_NCHITTEST: {
            POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd,&p);
            if(!v.settings&&!v.menu&&!v.pending.id&&!edit && p.y<px(57) && v.hit(p.x/scale,p.y/scale).action==A::None)return HTCAPTION;
            return HTCLIENT;
        }
        case WM_NCLBUTTONDBLCLK:if(wp==HTCAPTION)return 0;break;
        case WM_MOUSEMOVE:
            if(wantsDrag(wp,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}))dragRow();
            else pointer(x,y);
            return 0;
        case WM_MOUSELEAVE: v.hover={};invalidate();return 0;
        case WM_LBUTTONDOWN:
            if(modal||!endEdit(true))return 0;
            if(!v.pending.id)v.focus={};
            pressed=v.hit(x,y);
            if(pressed.action==A::Row && pressed.i>=0 && pressed.i<int(lib.takes.size())) {
                dragOrigin={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                pressedTake=lib.takes[pressed.i].id;
                choose(pressed.i);
            }
            SetCapture(hwnd);
            if(pressed.is(A::Scroll)){scrolling=true;scrollTo(y);}
            return 0;
        case WM_LBUTTONUP: {
            auto down=pressed;
            if(GetCapture()==hwnd)ReleaseCapture();
            pressed={};
            auto b=v.hit(x,y);
            if(b.is(down.action,down.i))act(b);
            return 0;
        }
        case WM_CAPTURECHANGED:scrolling=false;pressed={};return 0;
        case WM_LBUTTONDBLCLK: {
            auto b=v.hit(x,y);
            if(b.action==A::Row) {b.action=A::Play;act(b);}
            return 0;
        }
        case WM_RBUTTONUP: {
            auto b=v.hit(x,y);
            if(b.action==A::Row || b.action==A::Play) {b.action=A::Reveal;act(b);}
            return 0;
        }
        case WM_MOUSEWHEEL:
            if(!v.settings && !edit && !modal && !v.pending.id) {
                wheel+=GET_WHEEL_DELTA_WPARAM(wp);
                if(std::abs(wheel)>=WHEEL_DELTA) {
                    if(v.menu)cursorDisplay(v.menuCursor-wheel/WHEEL_DELTA);
                    else scroll(v.first-wheel/WHEEL_DELTA*2);
                    wheel%=WHEEL_DELTA;
                }
            }
            return 0;
        case WM_KEYDOWN:key(UINT(wp),!!(lp&(1LL<<30)),modifiers(true));return 0;
        case WM_SYSKEYDOWN:
            if(v.learning){key(UINT(wp),!!(lp&(1LL<<30)),modifiers(true));return 0;}
            if(wp==VK_MENU || wp==lib.config.shortcut.key)return 0;
            break;
        case WM_SYSKEYUP:if(wp==VK_MENU)return 0;break;
        case WM_ACTIVATE:
            if(LOWORD(wp)==WA_INACTIVE&&v.menu)menuClose();
            break;
        case WM_KILLFOCUS:if(v.learning){v.learning=false;v.learnError.clear();invalidate();}break;
        case WM_DPICHANGED: {
            auto r=reinterpret_cast<RECT*>(lp);
            if(edit)endEdit(false);
            layout({(r->left+r->right)/2,(r->top+r->bottom)/2});return 0;
        }
        case WM_DEVICECHANGE:
            if(wp==DBT_DEVNODES_CHANGED)SetTimer(hwnd,timerDisplays,500,nullptr);
            break;
        case WM_DISPLAYCHANGE:
            SetTimer(hwnd,timerDisplays,300,nullptr);
            [[fallthrough]];
        case WM_EXITSIZEMOVE:
            if(!inTray&&!IsIconic(hwnd))layout(center());return 0;
        case WM_QUERYENDSESSION:if(rec)rec->stop();return TRUE;
        case WM_ENDSESSION:if(wp&&rec){rec->stop();rec->join();tick();}return 0;
        case WM_CLOSE:
            if(modal||closing)return 0;
            if(v.settings) {showSettings(false);return 0;}
            if(v.pending.id){endDelete(false);return 0;}
            if(v.menu){menuClose();return 0;}
            if(edit)endEdit(false);
            if(lib.config.closeToTray)hideToTray();
            else exitApp();
            return 0;
        case WM_DESTROY:
            RemovePropW(hwnd,cli::readyProperty);
            tray.detach();
            frame.hide();
            if(editFont){DeleteObject(editFont);editFont=nullptr;}
            PostQuitMessage(0);return 0;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
    static LRESULT CALLBACK route(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
        auto* self=reinterpret_cast<Window*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(msg==WM_NCCREATE) {
            self=static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->hwnd=w;SetWindowLongPtrW(w,GWLP_USERDATA,LONG_PTR(self));
        }
        if(!self)return DefWindowProcW(w,msg,wp,lp);
        try {return self->message(msg,wp,lp);}
        catch(const Failure& e) {
            if(msg==WM_PAINT && !self->fatal) {
                self->fatal=true;
                MessageBoxW(w,e.message.c_str(),L"FrameCapture",MB_ICONERROR);
                PostMessageW(w,WM_CLOSE,0,0);
                return 0;
            }
            self->modal=false;
            if(self->inTray)self->problem(e.message);
            else self->hint(e.message);
        }catch(...) {
            self->modal=false;
            if(self->inTray)self->problem(L"操作失败，请检查文件和设备");
            else self->hint(L"操作失败，请检查文件和设备");
        }
        return 0;
    }
};
#ifndef FC_CONTROL_CHECK
int run(bool background) {
    auto mutexName=wstring(L"Local\\")+windowClass;
    Handle single(CreateMutexW(nullptr,FALSE,mutexName.c_str()));
    if(single.h&&GetLastError()==ERROR_ALREADY_EXISTS) {
        if(background)return 0;
        if(HWND other=FindWindowW(windowClass,nullptr)) {
            // The existing window can be hidden. Let its own restore handler
            // activate it after making it visible, even across processes.
            DWORD process{};
            GetWindowThreadProcessId(other,&process);
            if(process)AllowSetForegroundWindow(process);
            PostMessageW(other,msgShow,0,0);
        }
        return 0;
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    Window app;app.create(background);
    MSG msg{};
    for(;;) {
        if(app.frame.inDrag()) {
            if(!PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
                app.frame.waitForDrag();
                continue;
            }
            if(msg.message==WM_QUIT)break;
        } else if(GetMessageW(&msg,nullptr,0,0)<=0)break;
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    return int(msg.wParam);
}
#endif
} // namespace
} // namespace fc

#ifdef FC_CONTROL_CHECK
#include "controls_check.h"
#else
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR args,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    const bool background=wcscmp(args,L"--tray")==0;
    if(*args&&!background)return fc::cli::invoke(fc::windowClass);
    HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    int status=1;
    try {
        fc::check(hr,L"无法启动系统组件");
        status=fc::run(background);
    } catch(const fc::Failure& error) {
        if(!background)MessageBoxW(nullptr,error.message.c_str(),L"FrameCapture",MB_ICONERROR);
    } catch(...) {
        if(!background)MessageBoxW(nullptr,L"启动失败，请检查本地用户目录。",L"FrameCapture",MB_ICONERROR);
    }
    if(SUCCEEDED(hr))CoUninitialize();
    return status;
}
#endif
