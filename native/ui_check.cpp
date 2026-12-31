#include "overlay.h"
#include "editor.h"
#include <dwmapi.h>
#include <fstream>
#include <cassert>

using namespace fc;
namespace fc {
struct MotionCheck {
    static void run(FloatingFrame& frame,int count=240) {
        assert(frame.visible&&frame.withBar&&!frame.state.busy);
        const auto desk=frame.desktop;
        const auto initial=frame.area;
        const auto bar=frame.barRect;
        const auto shape=frame.outline;
        assert(bar.y+bar.h==shape.y);
        const int dx=std::min(250,desk.x+desk.w-initial.x-initial.w);
        const int dy=std::min(180,desk.y+desk.h-initial.y-initial.h);
        if(dx<2||dy<2)return;
        frame.start=initial;
        frame.origin={initial.x+initial.w/2,initial.y-bar.h/2};
        frame.edges=0;
        unsigned shapes=frame.shapes,bars=frame.renderedBars;
        HRGN region=CreateRectRgn(0,0,0,0);
        assert(region);
        std::vector<Ticks> samples(count);
        Ticks total=0;
        for(int i=0;i<int(samples.size());++i) {
            int x=(i*17+11)%dx,y=(i*13+73)%dy;
            POINT next{frame.origin.x+x,frame.origin.y+y};
            auto before=now();
            frame.drag(next);
            samples[i]=now()-before;
            total+=samples[i];
            RECT rect{};
            assert(GetWindowRect(frame.window,&rect));
            assert(rect.left+shape.x==initial.x+x&&rect.top+shape.y==initial.y+y);
            assert(rect.right==initial.x+x+initial.w&&rect.bottom==initial.y+y+initial.h);
            assert(GetWindowRgn(frame.window,region)!=ERROR);
            assert(PtInRegion(region,shape.w/2,shape.y-1));
            assert(PtInRegion(region,shape.w/2,shape.y));
            assert(PtInRegion(region,shape.x+shape.w-1,shape.y+shape.h-1));
            assert(!PtInRegion(region,shape.x+shape.w/2,shape.y+shape.h/2));
            UpdateWindow(frame.window);
        }
        DeleteObject(region);
        assert(frame.shapes==shapes&&frame.renderedBars==bars);
        std::sort(samples.begin(),samples.end());
        printf("Translation %dx%d %zu: mean=%.1f us p95=%.1f us; shape changes=%u toolbar redraws=%u\n",
               initial.w,initial.h,samples.size(),double(total)/samples.size()/10,double(samples[samples.size()*95/100])/10,
               frame.shapes-shapes,frame.renderedBars-bars);
    }
};
}
int wmain(int argc,wchar_t** argv) {
    // Opt-in only: recycling leaves a visible test item in the user's Recycle Bin.
    bool recycleFixture=argc==2&&!wcscmp(argv[1],L"--recycle");
    bool offscreen=argc==2&&!wcscmp(argv[1],L"--offscreen");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    try {
        if(argc==2&&!wcscmp(argv[1],L"--motion")) {
            FloatingFrame frame;
            auto monitor=primaryMonitor();
            auto bounds=screen(monitor);
            for(auto area:{Bounds{30,110,968,556},Bounds{30,110,1920,1080},Bounds{30,110,2440,1260}}) {
                if(!area.usable(bounds.w,bounds.h))continue;
                frame.show(nullptr,monitor,area,true,false);
                DwmFlush();
                MotionCheck::run(frame,120);
                frame.hide();
            }
            return 0;
        }
        auto root=fs::current_path()/(L"fixtures-"+std::to_wstring(now()));
        Library lib;
        lib.load(root);
        assert(lib.config.shortcut.key==VK_F12 && lib.config.shortcut.mods==rightAlt);
        assert(lib.config.shortcut.valid() && lib.config.shortcut.label()==L"右 Alt + F12");
        fs::create_directories(lib.config.folder);
        Canvas canvas;
        View v;
        v.displays=connectedDisplays();
        v.fullIndex=findDisplay(v.displays,{});
        assert(v.fullIndex>=0);
        auto shot=[&](const wchar_t* name,float factor=1) {
            canvas.begin(int(v.width*factor),int(v.height*factor),factor);
            v.draw(canvas,lib);
            canvas.end();
            canvas.snapshot(fs::current_path()/name);
        };
        shot(L"empty.png");
        assert(v.hit(369,188).is(Action::Record));
        assert(v.hit(95,187).is(Action::System));
        assert(v.hit(261,187).is(Action::Mic));
        assert(v.hit(394,110).is(Action::Area));
        assert(v.hit(461,33).is(Action::Settings));
        Result r;
        GetLocalTime(&r.local);
        r.width=2560;r.height=1440;r.frames=777;
        r.thumb.resize(156*88);
        for(int y=0;y<88;++y)for(int x=0;x<156;++x) {
            uint32_t p=0xff12365d;
            if(y>16&&y<26&&x>8&&x<145)p=(x%12>6?0xfffafafa:0xff060606);
            if(y>36&&y<80&&x%18<11)p=0xff0080dfu+(x<<16);
            r.thumb[y*156+x]=p;
        }
        for(int i=0;i<6;++i) {
            auto f=lib.config.folder/L"fixture.tmp";
            {std::ofstream file(f);file<<i;}
            r.file=publish(f,timestamp(r.local));
            if(i==1)assert(r.file.stem().wstring().ends_with(L"_02"));
            lib.add(r,canvas.wic.Get());
        }
        auto first=lib.takes.front().path;
        auto before=lib.takes.front().id;
        for(auto& test:{L"CON",L"带:错误",L"a.",L"COM1",L" ",L"file?"}) {
            try {lib.rename(0,test);assert(false);}catch(Failure&){}
        }
        try {lib.rename(0,timestamp(r.local));assert(false);}catch(Failure&){}
        lib.rename(0,L"Test 中文 02");
        assert(!fs::exists(first));
        assert(fs::exists(lib.takes.front().path));
        lib.config.folder=root/L"Another folder";
        lib.config.clicks=true;
        lib.config.crop={160,110,1600,900};
        lib.save();
        Library copy;copy.load(root);
        assert(copy.takes.size()==6&&copy.config.clicks&&copy.config.crop.w==1600);
        assert(copy.takes.front().id==before && copy.takes[0].path.stem()==L"Test 中文 02");
        assert(copy.config.folder==lib.config.folder);
        assert(copy.config.shortcut==Shortcut{});
        lib.config.crop={};
        lib.config.clicks=false;
        v.selected=0;shot(L"takes.png");
        assert(v.hit(126,301).is(Action::Row,0));

        assert(v.hit(379,306).is(Action::Play,0));
        assert(v.hit(459,306).is(Action::Trim,0));
        assert(v.hit(517,309).is(Action::Remove,0));
        assert(v.hit(224,97).is(Action::Full));
        v.menu=true;v.menuCursor=int(v.displays.size())-1;
        shot(L"displays.png");
        assert(v.hit(130,193).is(Action::Monitor,0));
        assert(v.hit(458,210).is(Action::Dismiss));
        v.menu=false;
        v.pending=lib.prepareDelete(0);
        v.focus={{},Action::Confirm};
        shot(L"delete.png");
        assert(v.hit(413,389).is(Action::Confirm));
        assert(v.hit(312,390).is(Action::Cancel));
        assert(v.hit(360,194).is(Action::Dismiss));
        assert(fs::exists(v.pending.path));
        v.pending={};
        v.focus={};
        lib.config.fullId=v.displays.at(v.fullIndex).key;
        lib.config.areaId=v.displays.back().key;
        lib.save();
        Library ids;ids.load(root);
        assert(ids.config.fullId==lib.config.fullId && ids.config.areaId==lib.config.areaId);
        // Simulate the single-line config written by v0.1, preserving all clips.
        {
            std::ifstream file(root/L"library.txt",std::ios::binary|std::ios::ate);
            wstring data(size_t(file.tellg())/2,L'\0');
            file.seekg(0);file.read(reinterpret_cast<char*>(data.data()),std::streamsize(data.size()*2));
            file.close();
            auto end=data.find(L'\n',data.find(L'\n')+1);
            auto keys=data.find(L" 123 8 ");
            auto cut=data.find(L" \"",keys);
            assert(cut!=wstring::npos&&cut<end);
            data.replace(keys,end-keys,L" 45 8");
            std::ofstream old(root/L"library.txt",std::ios::binary|std::ios::trunc);
            old.write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size()*2));
        }
        Library legacy;legacy.load(root);
        assert(legacy.takes.size()==6 && legacy.config.fullId.empty() && legacy.config.areaId.empty());
        assert(legacy.takes.front().id==before);
        assert((legacy.config.shortcut==Shortcut{VK_INSERT,rightAlt}));
        lib.save();
        // A locked file cannot disappear from the index. Replacing the path
        // between question and confirmation must leave the new file alone.
        auto target=lib.prepareDelete(2);
        {
            Handle lock(CreateFileW((root/L"library.txt").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
                                    OPEN_EXISTING,0,nullptr));
            assert(lock.h!=INVALID_HANDLE_VALUE);
            try{lib.erase(target);assert(false);}catch(const Failure&){}
            assert(fs::exists(target.path)&&lib.takes.size()==6);
        }
        {
            Handle lock(CreateFileW(target.path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
            assert(lock.h!=INVALID_HANDLE_VALUE);
            try{lib.erase(target);assert(false);}catch(const Failure&){}
            assert(fs::exists(target.path)&&lib.takes.size()==6);
        }
        auto temp=root/L"replacement.tmp";
        fs::rename(target.path,temp);
        {std::ofstream replacement(target.path);replacement<<"new data";}
        try{lib.erase(target);assert(false);}catch(const Failure&){}
        assert(fs::exists(target.path)&&lib.takes.size()==6);
        fs::remove(target.path);fs::rename(temp,target.path);
        if(!recycleFixture)fs::remove(target.path);
        target=lib.prepareDelete(2);
        assert(target.missing==!recycleFixture);
        std::swap(lib.takes[2],lib.takes[4]);
        assert(lib.erase(target)==4);
        assert(!fs::exists(target.path)&&!fs::exists(lib.thumbnail(target.id)));
        assert(lib.takes.size()==5);
        Library after;after.load(root);
        assert(after.takes.size()==5 && after.takes[2].id==lib.takes[2].id);
        auto missing=lib.takes.back().path;
        fs::remove(missing);
        auto orphan=lib.prepareDelete(4);
        assert(orphan.missing);
        {std::ofstream restored(missing);restored<<"restored";}
        try{lib.erase(orphan);assert(false);}catch(const Failure&){}
        assert(fs::exists(missing)&&lib.takes.size()==5);
        fs::remove(missing);lib.erase(orphan);
        assert(lib.takes.size()==4);
        assert(findDisplay(v.displays,L"no-such-monitor")==-1);
        for(int i=0;i<int(v.displays.size());++i) {
            auto& d=v.displays[i];
            assert(findDisplay(v.displays,d.key)==i);
            assert(findDisplay(v.displays,{},d.device)==i);
            printf("Monitor #%d: %dx%d at %d,%d, model=%ls\n",d.number,d.bounds.w,d.bounds.h,d.bounds.x,d.bounds.y,d.name.c_str());
        }
        for(float scale:{1.f,1.25f,1.5f,2.f}) {
            Bounds desk{-2560,-8,2560,1440};
            for(Bounds a:{desk,Bounds{-2560,-8,146,50},Bounds{-146,1382,146,50},Bounds{-1986,336,968,556}}) {
                auto l=frameLayout(desk,a,scale);
                assert(l.bar.x>=desk.x&&l.bar.y>=desk.y&&l.bar.x+l.bar.w<=0&&l.bar.y+l.bar.h<=1432);
                assert(l.lines[1].y+l.lines[1].h==a.y+a.h&&l.lines[3].x+l.lines[3].w==a.x+a.w);
                assert(l.lines[0].x==a.x&&l.lines[0].y==a.y);
                if(a.h==50&&a.y==desk.y)assert(l.bar.y==a.y+a.h);
                auto m=moveFrame(a,{0,0},{-4000,2000},desk,0);
                assert(m.x==desk.x&&m.y+m.h==1432);
                for(int e:{1,2,4,8,5,6,9,10}) {
                    auto r2=moveFrame(a,{0,0},{5551,-5553},desk,e);
                    assert((Bounds{r2.x-desk.x,r2.y-desk.y,r2.w,r2.h}.usable(desk.w,desk.h)));
                }
            }
        }
        FrameBar bar;
        {
            using P=EditPart;
            Timeline t(599);
            assert(t.hit(27,535)==P::In&&t.hit(723,535)==P::Out);
            t.begin(P::In,t.x(0)-8);t.move(t.x(89)-8);
            assert(t.range.first==89&&t.shownFrame()==89);
            t.begin(P::Out,t.x(599)+8);t.move(t.x(425)+8);
            assert(t.range.end==425&&t.shownFrame()==424);
            t.step(-1);assert(t.range.end==424&&t.shownFrame()==423);
            t.move(-20);assert(t.range.size()==1&&t.shownFrame()==89);
            assert(t.hit(t.x(89)-8,542)==P::In&&t.hit(t.x(90)+8,542)==P::Out);
            t.begin(P::In,t.x(89)-8);t.move(900);
            assert(t.range.size()==1&&t.range.first==89);
            t.move(-100);assert(t.range.first==0);
            t.begin(P::Out,t.x(90)+8);t.move(900);assert(t.range.end==599);
            t.begin(P::Seek,t.x(124));assert(t.shownFrame()==124);
            Timeline single(1);
            single.set(P::In,20);single.set(P::Out,-10);
            assert(single.shownFrame()==0&&single.range.size()==1);
            assert(t.hit(611,602)==P::Save&&t.hit(376,486)==P::Play);
        }
        bar.area={0,0,968,556};
        for(int n=0;n<3;++n) {
            bar.width=n==2?246.f:745.f;bar.busy=n!=0;bar.elapsed=178;
            canvas.begin(int(bar.width),int(bar.height),1);
            bar.draw(canvas);canvas.end();
            canvas.snapshot(fs::current_path()/(n==0?L"toolbar.png":n==1?L"toolbar-rec.png":L"toolbar-small.png"));
            assert(bar.hit(bar.width-16,16)==FrameAction::Close);
            assert(bar.hit(bar.width-55,16)==FrameAction::Toggle);
            assert(bar.hit(18,16)==(bar.busy?FrameAction::None:FrameAction::Full));
        }
        if(!offscreen) {
            FloatingFrame f;
            for(const auto& d:v.displays) {
                f.show(nullptr,d.handle,{100,110,744,410},true,false);
                DwmFlush();
                printf("Display #%d excluded=%d\n",d.number,int(f.excluded()));
                MotionCheck::run(f);
                f.show(nullptr,d.handle,{100,110,744,410},true,true,false,42);
                DwmFlush();
                assert(f.excluded());
                f.hide();
            }
        }

        v.busy=true;v.elapsed=63;shot(L"active.png",1.5f);
        assert(v.hit(197,100).is(Action::None));
        assert(v.hit(494,205).is(Action::Record));
        v.busy=false;v.settings=true;
        shot(L"settings.png");
        for(int rows=2;rows<=5;++rows) {
            v.rows=rows;v.height=339+63*rows;
            v.selected=2;v.first=1;
            canvas.begin(v.width,v.height,1);
            v.draw(canvas,lib);canvas.end();
            auto panel=v.settingsBox();
            assert(v.width==574&&v.height==339+63*rows);
            assert(v.first==1&&v.selected==2);
            assert(v.hit(panel.x+375,panel.y+185).is(Action::Cursor));
            assert(v.hit(panel.x+375,panel.y+238).is(Action::Clicks));
            assert(v.hit(panel.x+360,panel.y+92).is(Action::Learn));
            assert(v.hit(panel.x+399,panel.y+34).is(Action::CloseSettings));
            assert(v.hit(panel.x+125,panel.y+40).is(Action::None));
            assert(v.hit(33,44).is(Action::Dismiss));
            assert(v.hit(520,305).is(Action::Dismiss));
            for(auto& b:v.buttons)assert(!b.is(Action::Record)&&b.action!=Action::Remove&&b.action!=Action::Row);
        }
        auto panel=v.settingsBox();
        lib.config.shortcut={VK_F9,leftAlt};
        shot(L"settings-custom.png",1.5f);
        assert(v.hit(panel.x+350,panel.y+123).is(Action::Restore));
        v.busy=true;
        shot(L"settings-busy.png");
        assert(v.hit(panel.x+375,panel.y+185).is(Action::None));
        assert(v.hit(panel.x+360,panel.y+92).is(Action::None));
        assert(v.hit(panel.x+399,panel.y+34).is(Action::CloseSettings));
        for(auto& t:lib.takes) {
            fs::remove(t.path);
            fs::remove(lib.thumbnail(t.id));
        }
        fs::remove(root/L"library.txt");
        fs::remove(root/L"Thumbnails");
        fs::remove(root/L"Videos");
        fs::remove(root);
        puts("Library migration, deletion guards, rename, display selection, toolbar bounds, exclusion, timeline and hit tests passed.");
        if(recycleFixture)puts("System Recycle Bin integration passed.");
    }catch(const Failure& e) {fwprintf(stderr,L"%s\n",e.message.c_str());return 1;}
    catch(const std::exception& e) {fprintf(stderr,"%s\n",e.what());return 2;}
    CoUninitialize();
}
