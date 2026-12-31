#include "editor.h"
#include <cassert>

namespace fc {
struct EditorCheck {
    static void run(ClipEditor& e,Canvas& c) {
        e.silenceTestPlayback();
        e.layout(1);
        auto render=[&]{
            c.begin(Timeline::width,Timeline::height,1);
            e.draw(c);
            c.end();
        };
        auto until=[&](const char* what,const std::function<bool()>& ok) {
            Ticks start=now();
            while(!ok()) {
                if(now()-start>8*second) {
                    printf("timeout in %s position=%d preview=%d fallback=%d error=%d\n",what,e.t.pos,e.stillIndex,
                        int(e.previewFallback),!e.notice.empty());
                    if(!e.notice.empty())fail(e.notice);
                    fail(L"裁切页测试超时");
                }
                MSG msg{};
                while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
                    LRESULT res{};
                    if(msg.hwnd!=e.hwnd||!e.handle(msg.message,msg.wParam,msg.lParam,res))
                        DispatchMessageW(&msg);
                }
                render();
                MsgWaitForMultipleObjectsEx(0,nullptr,5,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            }
            printf("%s %lldms\n",what,(now()-start)/10000);
        };
        until("first frame",[&]{return e.stillIndex==0;});
        assert(e.t.frames>90);
        for(int i=0;i<200;++i) {
            e.t.set(EditPart::Seek,(i*53)%e.t.frames);e.seek();
        }
        int in=std::min(44,e.t.frames/5),out=e.t.frames-19;
        e.t.set(EditPart::In,in);e.seek();
        until("drag to in",[&]{return e.stillIndex==in;});
        e.t.set(EditPart::Out,out);e.seek();
        until("end-1 preview",[&]{return e.stillIndex==out-1;});
        e.t.set(EditPart::Seek,(in+out)/2);e.seek();
        until("thumbnail strip",[&]{return e.stillIndex==e.t.pos&&e.tiles.back();});
        render();
        c.snapshot(fs::current_path()/L"editor.png");
        auto start=e.t.pos;
        e.play();
        until("playback",[&]{return e.t.pos>=start+6;});
        e.pause();assert(e.t.pos<out);
        e.t.set(EditPart::Seek,out-10);e.play();
        until("end clamp",[&]{return !e.playing&&e.t.pos==out;});
        e.save();e.cancelOrBack();
        until("cancel save",[&]{return !e.saving;});
        assert(!e.closing&&e.result.file.empty());
        e.status.cancelAfter=12;
        e.save();
        until("cancel while writing",[&]{return !e.saving;});
        assert(!e.closing&&e.result.file.empty()&&e.status.completed==12);
        e.status.cancelAfter=0;
        e.save();
        until("save clip",[&]{return !e.saving;});
        if(!e.closing)fail(e.notice);
        assert(e.result.frames==out-in&&fs::is_regular_file(e.result.file));
        auto file=e.result.file.filename().u8string();
        printf("saved frames=%d (copied=%d, encoded=%d) file=%s\n",e.result.frames,e.status.copied,
            e.status.encoded,reinterpret_cast<const char*>(file.c_str()));
    }
};
int checkEditor(const Take& t) {
    check(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),L"无法初始化裁切测试");
    struct End {~End(){CoUninitialize();}} end;
    HWND host=CreateWindowExW(0,L"STATIC",L"FrameCapture hidden render test",WS_POPUP|WS_CLIPCHILDREN,
        0,0,752,640,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    must(host!=nullptr,L"无法启动离屏测试");
    {
        Canvas canvas;
        ClipEditor editor(host,t);
        EditorCheck::run(editor,canvas);
    }
    DestroyWindow(host);
    return 0;
}
}
