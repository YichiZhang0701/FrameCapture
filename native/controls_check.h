#pragma once
// Included by app.cpp only in the isolated console test. No system input is
// sent or registered, and neither the host window nor its overlay is shown.
#include <shlobj.h>
#include <shellapi.h>
#include <fstream>
#include <shlguid.h>
namespace fc {
static bool singleRecording(HDROP drop,const fs::path& expected) {
    if(!drop||DragQueryFileW(drop,0xffffffff,nullptr,0)!=1)return false;
    const auto size=DragQueryFileW(drop,0,nullptr,0);
    std::vector<wchar_t> path(size+1);
    return size&&DragQueryFileW(drop,0,path.data(),size+1)==size&&expected==path.data();
}

// The test build inspects the actual HGLOBAL payloads in-process. Do not
// open the shared clipboard, send input or drop anything into another app.
static int copies{};
static fs::path expectedCopy;
void inspectFileCopy(HWND owner,HGLOBAL files,HGLOBAL mode) {
    auto effect=static_cast<DWORD*>(GlobalLock(mode));
    bool ok=effect&&*effect==DROPEFFECT_COPY;
    if(effect)GlobalUnlock(mode);
    if(!owner||!ok||!singleRecording(HDROP(files),expectedCopy))
        fail(L"复制的录像文件或操作类型不正确");
    ++copies;
}

static void checkLocalDrop(const fs::path& path,const fs::path& folder) {
    // Exercise the Explorer folder handler with a disposable destination.
    // No mouse events are generated and no external programs receive files.
    fs::create_directory(folder);
    const char sample[]="FrameCapture local drag test";
    {
        std::ofstream file(path,std::ios::binary);
        file.write(sample,sizeof(sample));
        if(!file)fail(L"无法写入拖动测试文件");
    }
    auto data=recordingDataObject(path);
    ComPtr<IShellItem> destination;
    check(SHCreateItemFromParsingName(folder.c_str(),nullptr,IID_PPV_ARGS(&destination)),L"目标目录不可用");
    ComPtr<IDropTarget> receiver;
    check(destination->BindToHandler(nullptr,BHID_SFViewObject,IID_PPV_ARGS(&receiver)),L"目标目录无法接收文件");
    DWORD effect=DROPEFFECT_COPY;
    check(receiver->DragEnter(data.Get(),MK_LBUTTON,{},&effect),L"目标目录拒绝了拖动");
    if(effect!=DROPEFFECT_COPY){receiver->DragLeave();fail(L"接收方式不是复制");}
    check(receiver->Drop(data.Get(),0,{},&effect),L"拖动文件失败");
    if(effect!=DROPEFFECT_COPY||!fs::exists(path))fail(L"未保留原始文件");
    auto output=folder/path.filename();
    {
        std::ifstream copy(output,std::ios::binary);
        char content[sizeof(sample)]{};
        if(!copy.read(content,sizeof(content))||memcmp(content,sample,sizeof(sample))||
           fs::file_size(output)!=sizeof(sample))fail(L"复制内容不一致");
    }
    fs::remove(output);
    fs::remove(folder);
    puts("PASS: Explorer folder drop delivered an identical copy and preserved the original.");
}

int checkControls(bool localDrop,bool trigger) {
    check(OleInitialize(nullptr),L"无法初始化界面测试");
    struct Cleanup {~Cleanup(){OleUninitialize();}} cleanup;
    auto require=[](bool success,const wchar_t* reason){if(!success)fail(reason);};
    auto root=fs::current_path()/(L"controls-"+std::to_wstring(now()));
    require(fs::create_directory(root),L"无法建立独立测试目录");
    Window w;
    w.lib.load(root);
    // A manual task remains owned by the GUI even before its first frame.
    w.rec=std::make_unique<Capture>();
    for(auto verb:{cli::Verb::Start,cli::Verb::Record,cli::Verb::Stop,cli::Verb::Trim}) {
        cli::Request request;
        request.verb=verb;
        request.id=L"unrelated";
        bool rejected=false;
        try {w.command(request,{});}
        catch(const cli::Response& reply) {
            rejected=reply.code==3&&reply.json.find("\"source\":\"manual\"")!=std::string::npos;
        }
        require(rejected&&!w.rec->stopping(),L"命令干扰了手动录像");
    }
    w.rec.reset();
    puts("PASS: CLI cannot interrupt or replace a manual recording.");
    w.frame.offscreen=true;
    w.refreshDisplays();
    auto& cfg=w.lib.config;
    auto& v=w.v;
    auto primary=monitorInfo(primaryMonitor()).rcWork;
    POINT center{(primary.left+primary.right)/2,(primary.top+primary.bottom)/2};
    w.hwnd=CreateWindowExW(0,L"STATIC",L"FrameCapture controls test",WS_POPUP,center.x,center.y,
                            574,654,nullptr,nullptr,w.instance,nullptr);
    must(w.hwnd!=nullptr,L"无法创建离屏测试窗口");
    struct Host { HWND handle; ~Host(){DestroyWindow(handle);} } host{w.hwnd};
    w.layout(center);
    RECT before{};GetWindowRect(w.hwnd,&before);
    for(int i=0;i<9;++i) {
        Take t{};t.id=100+i;t.frames=60;t.width=968;t.height=556;
        t.path=cfg.folder/(std::to_wstring(i)+L".mp4");
        GetLocalTime(&t.time);
        w.lib.takes.push_back(t);
    }
    v.first=3;v.selected=4;
    auto paint=[&] {
        w.canvas.begin(v.width,v.height,1);
        v.draw(w.canvas,w.lib);
        w.canvas.end();
    };
    auto click=[&](float x,float y,A expected) {
        paint();
        auto button=v.hit(x,y);
        require(button.action==expected,L"点击区域错误");
        w.act(button);
    };
    auto hotkey=[&](UINT vk,UINT flags,unsigned mods,bool result) {
        require(w.shortcutPressed(vk,flags,mods)==result,L"录制快捷键冲突或重复触发");
    };
    require(cfg.shortcut==Shortcut{VK_F12,rightAlt},L"快捷键默认值错误");
    hotkey(VK_INSERT,RI_KEY_E0,rightAlt,false);
    for(unsigned mods:{0u,unsigned(leftAlt),unsigned(rightAlt|shift),unsigned(rightAlt)}) {
        hotkey(VK_F12,0,mods,mods==rightAlt);
        hotkey(VK_F12,0,mods,false);
        hotkey(VK_F12,RI_KEY_BREAK,0,false);
    }
    hotkey(VK_F12,0,rightAlt,true);
    hotkey(VK_F12,RI_KEY_BREAK,0,false);
    cfg.shortcut={VK_F9,leftAlt};
    click(461,33,A::Settings);
    require(v.settings,L"未打开设置");
    auto checkHost=[&] {
        RECT current{};GetWindowRect(w.hwnd,&current);
        require(IsWindow(w.hwnd)&&EqualRect(&before,&current)&&v.first==3&&v.selected==4,
                L"主窗口位置、尺寸或选中录像已改变");
    };
    checkHost();
    auto panel=v.settingsBox();
    auto option=[&](int x,int y,A a){click(panel.x+x,panel.y+y,a);};
    option(350,122,A::Restore);
    require(cfg.shortcut==Shortcut{VK_F12,rightAlt},L"恢复默认未还原快捷键");
    option(360,91,A::Learn);
    hotkey(VK_F12,0,rightAlt,false);
    hotkey(VK_F12,RI_KEY_BREAK,0,false);
    w.key(VK_ESCAPE,false);
    require(!v.learning&&v.settings,L"取消快捷键学习时提前关闭设置");
    w.key(VK_DELETE,false);w.key(VK_F2,false);w.key(VK_DOWN,false);
    require(!w.edit&&!v.pending.id&&v.settings,L"按键穿透到录像列表");
    option(379,186,A::Cursor);option(379,239,A::Clicks);
    require(!cfg.cursor&&cfg.clicks,L"鼠标开关无效");
    option(399,34,A::CloseSettings);
    require(!v.settings,L"关闭设置失败");checkHost();
    click(461,33,A::Settings);click(518,309,A::Dismiss);
    require(!v.settings&&!v.pending.id,L"点击遮罩时误触删除");checkHost();
    click(461,33,A::Settings);w.key(VK_ESCAPE,false);
    require(!v.settings,L"Esc 未关闭设置");checkHost();
    click(461,33,A::Settings);w.message(WM_CLOSE,0,0);
    require(!v.settings,L"关闭操作未退出设置");checkHost();
    puts("PASS: right Alt + F12, key-up/repeat handling, restore, settings, input isolation and host geometry.");
    for(int i=0;i<int(v.displays.size());++i) {
        auto d=v.displays[i];
        Bounds b{65,91,844,518};
        if(!b.usable(d.bounds.w,d.bounds.h))continue;
        w.chooseArea(i,b);
        auto crop=w.captureOptions();
        require(crop.region&&crop.monitor==d.handle&&w.frame.shownForTest(),L"选区未正确建立");
        w.onFrame(FrameAction::Full);
        auto full=w.captureOptions();
        require(!v.menu&&!full.region&&v.fullIndex==i&&full.monitor==d.handle&&!full.crop.w&&
                !w.frame.shownForTest()&&w.haveTarget(),L"悬浮栏全屏没有切换为显示器录制");
        Library copy;copy.load(root);
        require(!copy.config.region&&copy.config.fullId==d.key&&copy.config.shortcut==Shortcut{}&&
                !copy.config.cursor&&copy.config.clicks,L"重新读取后设置丢失");
        w.menuOpen();
        require(w.frame.shownForTest()&&v.menu,L"菜单展开时未显示外框");
        w.menuClose();
        require(!w.frame.shownForTest(),L"菜单关闭后边框仍存在");
        w.areaMode(false);
        auto back=w.captureOptions();
        require(back.region&&back.monitor==d.handle&&back.crop.x==b.x&&back.crop.y==b.y&&
                back.crop.w==b.w&&back.crop.h==b.h&&w.frame.shownForTest(),L"原有选区未能还原");
        w.onFrame(FrameAction::Close);
        require(!w.frame.shownForTest()&&!cfg.region,L"关闭区域工具栏后仍保留蓝框");
        printf("PASS: display #%d, area -> full %dx%d -> original area; no residual frame.\n",
               d.number,d.bounds.w,d.bounds.h);
    }
    require(!Shortcut{'C',ctrl}.valid(),L"复制键与录制快捷键冲突");
    w.choose(4);
    int row=v.selected-v.first;
    int y=310+63*row;
    paint();
    w.pressed=v.hit(56,float(y));w.pressedTake=w.lib.takes[4].id;
    w.dragOrigin={56,y};
    require(w.pressed.action==A::Row&&w.pressed.i==4&&!w.wantsDrag(MK_LBUTTON,w.dragOrigin)&&
        !w.wantsDrag(0,{180,y})&&w.wantsDrag(MK_LBUTTON,{180,y}),L"未正确区分点击和拖动");
    ++w.pressedTake;
    require(!w.wantsDrag(MK_LBUTTON,{180,y}),L"列表更新后拖出了错误的录像");
    --w.pressedTake;
    for(int x:{373,450,518}) {
        w.pressed=v.hit(float(x),float(y));
        require(!w.wantsDrag(MK_LBUTTON,{56,y+100}),L"列表按钮触发了录像拖动");
    }
    w.clearHover();
    fs::create_directories(cfg.folder);
    auto& path=w.lib.takes[4].path;
    path=cfg.folder/L"录像 #1 100%.mp4";
    {
        Handle file(CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
             nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY,nullptr));
        require(file.h!=INVALID_HANDLE_VALUE,L"无法创建临时测试录像");
        auto data=recordingDataObject(path);
        FORMATETC format{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
        STGMEDIUM medium{};
        check(data->GetData(&format,&medium),L"拖动未提供标准录像文件");
        bool valid=medium.tymed==TYMED_HGLOBAL&&singleRecording(HDROP(medium.hGlobal),path);
        ReleaseStgMedium(&medium);
        require(valid,L"拖动文件内容错误");
        expectedCopy=path;
        v.settings=true;w.key('C',false,ctrl);v.settings=false;
        v.menu=true;w.key('C',false,ctrl);v.menu=false;
        w.edit=w.hwnd;w.key('C',false,ctrl);w.edit=nullptr;
        w.key('C',true,ctrl);w.key('C',false,ctrl|shift);w.key('C',false,0);
        require(!copies,L"复制按键穿透到其他界面");
        w.key('C',false,ctrl);
        require(copies==1,L"未复制选中的文件");
        click(518,float(y),A::Remove);
        w.key('C',false,ctrl);
        require(copies==1,L"复制按键穿透了删除确认窗口");
        require(v.pending.id==104&&!v.pending.missing&&v.focus.is(A::Confirm),L"回收站默认操作错误");
        w.key(VK_RETURN,true);
        require(v.pending.id==104,L"长按回车误确认");
        w.key(VK_ESCAPE,false);
        require(!v.pending.id&&w.lib.takes.size()==9,L"Esc 未取消删除");
        w.key(VK_DELETE,false);w.key(VK_TAB,false);w.key(VK_RETURN,false);
        require(!v.pending.id&&w.lib.takes.size()==9,L"Tab 选择取消后仍删除");
        w.key(VK_DELETE,false);w.key(VK_LEFT,false);w.key(VK_LEFT,false);
        require(v.focus.is(A::Cancel),L"左键应选择取消");
        w.key(VK_RIGHT,false);
        require(v.focus.is(A::Confirm),L"右键应选择确认");
        w.key(VK_ESCAPE,false);w.key(VK_DELETE,false);
        // A held test file must hit the real confirmation branch, but cannot
        // reach the recycle bin while the handle denies delete sharing.
        bool tried=false;
        try {w.key(VK_RETURN,false);}catch(const Failure&){tried=true;}
        require(tried&&!v.pending.id&&w.lib.takes.size()==9&&fs::exists(path),L"回车未确认或丢失占用中的文件");
    }
    if(localDrop)checkLocalDrop(path,root/L"Drop");
    fs::remove(path);
    fs::remove(cfg.folder);
    bool blocked=false;
    try {w.key('C',false,ctrl);}catch(const Failure&){blocked=true;}
    require(blocked&&copies==1,L"复制了不存在的文件");
    w.key(VK_DELETE,false);
    require(v.pending.missing,L"失效录像状态错误");
    w.key(VK_RETURN,false);
    require(!v.pending.id&&w.lib.takes.size()==8&&w.lib.takes[4].id==105,L"回车未移除失效记录");
    puts("PASS: drag threshold, row identity, action isolation and Unicode Shell file.");
    puts("PASS: Ctrl+C, in-memory Unicode CF_HDROP and copy effect, key guards and missing file.");
    puts("PASS: Enter confirms bin operation, Esc and Tab cancel, arrows, repeat guard and missing file.");
    if(trigger) {
        // Use the application's real start and save paths, with the QA-only
        // capture target. This never injects keyboard or mouse events.
        cfg.clicks=false;
        w.chooseFull(findDisplay(v.displays,{}));
        auto awaitChange=[&] {
            const auto deadline=now()+8*second;
            MSG message{};
            while(!PeekMessageW(&message,w.hwnd,msgRecording,msgRecording,PM_REMOVE)) {
                if(now()>=deadline)fail(L"未收到录制状态通知");
                MsgWaitForMultipleObjects(0,nullptr,FALSE,100,QS_POSTMESSAGE);
            }
        };
        for(int n=0;n<4;++n) {
            if(n)Sleep(250);
            const auto start=now();
            w.act({{},A::Record});
            const auto dispatched=now();
            require(w.rec&&v.busy,L"录制按钮未启动");
            awaitChange();
            const auto first=now();
            require(w.rec->startTime()!=0,L"未收到视频首帧");
            w.message(msgRecording,0,0);
            require(v.elapsed==0,L"首帧到达后界面未更新");
            Sleep(180);
            w.act({{},A::Record});
            awaitChange();
            auto& result=w.rec->join();
            if(!result.error.empty())fail(result.error);
            auto out=result.file;
            require(result.frames>=9&&out.parent_path()==cfg.folder,L"录制失败或目录有误");
            printf("trigger %d: UI %.2f ms, recorder %lld ms, observed %.2f ms, %d frames\n",n+1,
                double(dispatched-start)/10000,result.firstFrameMs,double(first-start)/10000,result.frames);
            w.message(msgRecording,0,0);
            require(!w.rec&&!v.busy&&v.selected==0&&w.lib.takes.front().path==out&&fs::exists(out),
                    L"停止后录像和窗口状态有误");
            fs::remove(w.lib.thumbnail(w.lib.takes.front().id));
            fs::remove(out);
        }
        fs::remove(cfg.folder);
        fs::remove(root/L"recordings.tsv");
    }
    fs::remove(root/L"library.txt");
    fs::remove(root/L"Thumbnails");
    fs::remove(root);
    return 0;
}
}
