#include "editor.h"
#include <windowsx.h>
#include <mfmediaengine.h>
#include <shlwapi.h>
#include <wrl/implements.h>

namespace fc {
namespace {
using Part=EditPart;
wstring clockText(int frame) {
    auto ms=(int64_t(frame)*1000+fps/2)/fps;
    wchar_t tail[8]{};swprintf_s(tail,L".%03d",int(ms%1000));
    return duration(int(ms/1000))+tail;
}
class Notify final:public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                                      IMFMediaEngineNotify> {
public:
    std::atomic<HWND> target{};
    LPARAM token{};
    STDMETHOD(EventNotify)(DWORD event,DWORD_PTR first,DWORD) override {
        if(event==MF_MEDIA_ENGINE_EVENT_NOTIFYSTABLESTATE) {
            if(first)SetEvent(HANDLE(first));
            return S_OK;
        }
        if(auto window=target.load())PostMessageW(window,mediaEvent,event,token);
        return S_OK;
    }
};
struct PlayerWindow {
    HWND child{};
    ~PlayerWindow(){if(child)DestroyWindow(child);}
};
}

class Playback {
    Media media;
    PlayerWindow surface;
    ComPtr<Notify> callback;
    ComPtr<IMFMediaEngineEx> engine;
    SIZE box{};
    int pending=-1,requested=-1,stopFrame=-1;
    bool seeking{},ready{},playOnReady{},showing{};
    void dispatchSeek() {
        if(!ready||seeking||pending<0)return;
        requested=pending;pending=-1;
        // Aim inside this frame, avoiding a timestamp rounded to its predecessor.
        auto time=requested?double(requested+.25)/fps:0.;
        check(engine->SetCurrentTimeEx(time,MF_MEDIA_ENGINE_SEEK_MODE_NORMAL),L"无法预览这一帧");
        seeking=!!engine->IsSeeking();
    }
    void fit() {
        DWORD width{},height{};
        if(!ready||!box.cx||!box.cy||FAILED(engine->GetNativeVideoSize(&width,&height))||!width||!height)return;
        double factor=std::min(double(box.cx)/width,double(box.cy)/height);
        int w=int(std::lround(width*factor)),h=int(std::lround(height*factor));
        int x=(box.cx-w)/2,y=(box.cy-h)/2;
        RECT dst{x,y,x+w,y+h};
        MFARGB shade{29,23,22,255};
        check(engine->UpdateVideoStream(nullptr,&dst,&shade),L"无法显示视频预览");
    }
public:
    Playback(HWND hwnd,const fs::path& path) {
        static unsigned sequence{};
        surface.child=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_DISABLED|SS_BLACKRECT|WS_CLIPSIBLINGS,
                                      0,0,1,1,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
        must(surface.child!=nullptr,L"无法创建预览画面");
        callback=Microsoft::WRL::Make<Notify>();
        if(!callback)fail(L"无法初始化播放器");
        callback->target=hwnd;callback->token=++sequence;
        ComPtr<IMFAttributes> attrs;
        check(MFCreateAttributes(&attrs,4),L"无法初始化播放选项");
        attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK,callback.Get());
        attrs->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND,UINT64(surface.child));
        ComPtr<IMFMediaEngineClassFactory> factory;
        check(CoCreateInstance(CLSID_MFMediaEngineClassFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)),
            L"无法启动 Windows 播放引擎");
        ComPtr<IMFMediaEngine> base;
        check(factory->CreateInstance(0,attrs.Get(),&base),L"无法创建视频预览");
        check(base.As(&engine),L"不支持视频预览");
        wchar_t url[8192]{};DWORD size=_countof(url);
        check(UrlCreateFromPathW(path.c_str(),url,&size,0),L"无法读取录像路径");
        BSTR b=SysAllocString(url);
        if(!b)fail(L"无法打开视频");
        engine->SetPreload(MF_MEDIA_ENGINE_PRELOAD_AUTOMATIC);
        auto hr=engine->SetSource(b);
        SysFreeString(b);
        check(hr,L"无法载入视频");
        check(engine->Load(),L"无法开始载入视频");
    }
    ~Playback() {
        callback->target=nullptr;
        engine->Shutdown();
    }
    void layout(float scale) {
        auto px=[scale](float n){return int(std::lround(n*scale));};
        auto a=Timeline::video;
        box={px(a.w),px(a.h)};
        SetWindowPos(surface.child,nullptr,px(a.x),px(a.y),box.cx,box.cy,SWP_NOACTIVATE|SWP_NOZORDER);
        int diameter=px(24);
        auto region=CreateRoundRectRgn(0,0,box.cx+1,box.cy+1,diameter,diameter);
        if(!SetWindowRgn(surface.child,region,TRUE))DeleteObject(region);
        fit();
    }
    void display(bool show) {
        if(showing==show)return;
        showing=show;
        ShowWindow(surface.child,show?SW_SHOWNOACTIVATE:SW_HIDE);
    }
    bool visible()const {return showing;}
    void reveal() {
        // Leave the cover/still visible while the player first opens or seeks.
        if(ready&&!seeking&&pending<0)display(true);
    }
#ifdef FC_TEST
    void mute() {engine->SetMuted(TRUE);}
#endif
    void seek(int frame) {
        pending=frame;
        dispatchSeek();
    }
    void play(int end=-1) {
        if(end>=0)stopFrame=end;
        playOnReady=true;
        if(ready&&!seeking) {
            // Prefer a presentation-clock notification over a UI timer tick.
            // The normal time check remains active for engines without markers.
            if(stopFrame>0)engine->SetTimelineMarkerTimer(double(stopFrame)/fps);
            check(engine->Play(),L"无法播放视频");
        }
    }
    void pause() {
        playOnReady=false;
        if(ready) {
            engine->CancelTimelineMarkerTimer();
            engine->Pause();
        }
    }
    int position()const {
        if(!ready||seeking||pending>=0)return -1;
        double time=engine->GetCurrentTime();
        return std::isfinite(time)?int(std::floor(time*fps+1e-4)):-1;
    }
    bool handle(WPARAM event,LPARAM token) {
        if(callback->token!=token)return false;
        switch(event) {
        case MF_MEDIA_ENGINE_EVENT_CANPLAY:
        case MF_MEDIA_ENGINE_EVENT_LOADEDDATA:
            if(!ready) {
                ready=true;fit();dispatchSeek();
                if(playOnReady&&!seeking)play();
            }
            break;
        case MF_MEDIA_ENGINE_EVENT_FORMATCHANGE:fit();break;
        case MF_MEDIA_ENGINE_EVENT_SEEKED:
            seeking=false;
            if(pending==requested)pending=-1;
            dispatchSeek();
            if(playOnReady&&!seeking&&engine->IsPaused())play();
            break;
        case MF_MEDIA_ENGINE_EVENT_TIMELINE_MARKER:
            return playOnReady&&!seeking&&stopFrame>0&&position()>=stopFrame-1;
        case MF_MEDIA_ENGINE_EVENT_ENDED:return playOnReady&&!seeking;
        case MF_MEDIA_ENGINE_EVENT_ERROR: fail(L"无法加载预览，请检查视频文件");
        }
        return false;
    }
};

ClipEditor::ClipEditor(HWND parent,const Take& source):hwnd(parent),take(source),t(source.frames) {
    if(!fs::is_regular_file(take.path)||t.frames<1)fail(L"找不到这条录像");
    // Only start one background reader. The existing thumbnail belongs to
    // the list's Canvas and can be drawn immediately, even before frame zero.
    stills=std::make_unique<StillReader>(take,t.tiles,[window=hwnd](StillReader::Update update) {
        PostMessageW(window,stripEvent,static_cast<WPARAM>(update),0);
    });
    stills->request(0);
}
ClipEditor::~ClipEditor() {
    KillTimer(hwnd,editTimer);
    status.cancel=true;
    stills.reset();
    player.reset();
    if(saveWorker.joinable())saveWorker.join();
}
#ifdef FC_TEST
void ClipEditor::silenceTestPlayback(){
    silentPlayback=true;
    if(player)player->mute();
}
#endif
Playback& ClipEditor::ensurePlayer() {
    if(!player) {
        auto next=std::make_unique<Playback>(hwnd,take.path);
#ifdef FC_TEST
        if(silentPlayback)next->mute();
#endif
        next->layout(scale);
        player=std::move(next);
    }
    return *player;
}
void ClipEditor::layout(float factor) {
    scale=factor;
    if(player)player->layout(scale);
}
void ClipEditor::invalidate(){InvalidateRect(hwnd,nullptr,FALSE);}
void ClipEditor::invalidateVideo() {
    auto b=t.video;
    RECT r{LONG(std::floor(b.x*scale)),LONG(std::floor(b.y*scale)),
           LONG(std::ceil((b.x+b.w)*scale)),LONG(std::ceil((b.y+b.h)*scale))};
    InvalidateRect(hwnd,&r,FALSE);
}
void ClipEditor::invalidateControls() {
    RECT r{};
    GetClientRect(hwnd,&r);
    r.top=LONG(std::floor((t.video.y+t.video.h)*scale));
    InvalidateRect(hwnd,&r,FALSE);
}
void ClipEditor::pause(bool refresh) {
    if(!playing)return;
    playing=false;
    player->pause();
    if(!previewFallback)player->display(false);
    if(!saving)KillTimer(hwnd,editTimer);
    if(refresh&&!saving&&!previewFallback)stills->request(t.shownFrame());
    invalidate();
}
void ClipEditor::seek() {
    if(previewFallback) {
        auto& p=ensurePlayer();
        p.seek(t.shownFrame());
        p.reveal();
    } else if(stills->request(t.shownFrame(),t.drag!=Part::None)) {
        invalidateVideo();
    }
    invalidateControls();
}
void ClipEditor::play() {
    if(playing){pause();return;}
    auto& p=ensurePlayer();
    if(t.pos>=t.range.end-1)t.pos=t.range.first;
    t.selected=Part::Seek;
    p.seek(t.shownFrame());
    p.play(t.range.end);
    playing=true;
    stills->suspend();
    p.reveal();
    SetTimer(hwnd,editTimer,16,nullptr);
    invalidate();
}
void ClipEditor::tick() {
    if(saving){invalidateControls();return;}
    if(!playing)return;
    player->reveal();
    int at=player->position();
    if(at<0)return;
    if(at>=t.range.end) {
        t.pos=t.range.end;
        pause(false);seek();
    } else if(at!=t.pos) {t.pos=std::max(t.range.first,at);invalidateControls();}
}
void ClipEditor::save() {
    if(saving)return;
    pause(false);
    status.cancel=false;status.completed=0;status.copied=status.encoded=0;
    failure.clear();notice.clear();cancelled=false;
    auto selected=t.range;
    saveWorker=std::thread([this,selected] {
        try {result=saveClip(take,selected,status);}
        catch(const Failure& e) {failure=e.message;}
        catch(...) {failure=L"无法保存片段，请检查目录和磁盘空间";}
        PostMessageW(hwnd,clipDone,0,0);
    });
    saving=true;
    stills->suspend();
    SetTimer(hwnd,editTimer,80,nullptr);
    invalidate();
}
void ClipEditor::cancelOrBack() {
    if(saving) {status.cancel=true;cancelled=true;invalidate();}
    else closing=true;
}
void ClipEditor::act(Part p) {
    if(p==Part::Back||p==Part::Close){cancelOrBack();return;}
    if(p==Part::Minimize){ShowWindow(hwnd,SW_MINIMIZE);return;}
    if(saving)return;
    switch(p) {
    case Part::Video:case Part::Play:play();break;
    case Part::Save:save();break;
    case Part::Previous:case Part::Next:
        pause(false);t.selected=Part::Seek;t.step(p==Part::Next?1:-1);seek();break;
    default:break;
    }
}
void ClipEditor::key(UINT vk,bool repeat) {
    if(vk==VK_ESCAPE&&!repeat){cancelOrBack();return;}
    if(saving)return;
    if(t.drag!=Part::None)return;
    if(vk==VK_SPACE&&!repeat)play();
    if(vk==VK_LEFT||vk==VK_RIGHT) {
        pause(false);t.step((vk==VK_LEFT?-1:1)*((GetKeyState(VK_SHIFT)&0x8000)?10:1));seek();
    }
    if(vk==VK_HOME||vk==VK_END) {
        pause(false);t.selected=Part::Seek;t.pos=vk==VK_HOME?t.range.first:t.range.end;seek();
    }
    if(vk==VK_TAB&&!repeat) {
        pause(false);
        t.selected=t.selected==Part::In?Part::Out:Part::In;
        t.pos=t.selected==Part::In?t.range.first:t.range.end;seek();
    }
}

bool ClipEditor::handle(UINT msg,WPARAM wp,LPARAM lp,LRESULT& value) {
    value=0;
    auto x=GET_X_LPARAM(lp)/scale,y=GET_Y_LPARAM(lp)/scale;
    auto cursor=[&] {
        auto p=t.drag!=Part::None?t.drag:t.hover;
        SetCursor(LoadCursorW(nullptr,p==Part::In||p==Part::Out?IDC_SIZEWE:
            p==Part::None?IDC_ARROW:IDC_HAND));
    };
    switch(msg) {
    case mediaEvent:
        if(!player)return true;
        try {
            if(player->handle(wp,lp)&&playing) {
                t.pos=t.range.end;pause(false);seek();
            } else if(playing||previewFallback)player->reveal();
        } catch(const Failure& e){pause();notice=e.message;invalidate();}
        return true;
    case stripEvent:
        switch(static_cast<StillReader::Update>(wp)) {
        case StillReader::Update::Failed:
            // An old reader can leave a notification in the window's queue.
            if(stills->failed()&&!previewFallback) {
                previewFallback=true;
                if(!playing&&!saving) {
                    try {seek();}
                    catch(const Failure& e) {notice=e.message;}
                }
                invalidate();
            }
            break;
        case StillReader::Update::Preview:
            if(!playing&&!previewFallback)invalidateVideo();
            break;
        case StillReader::Update::Tile:invalidateControls();break;
        }
        return true;
    case clipDone:
        if(saving&&saveWorker.joinable()) {
            saveWorker.join();
            KillTimer(hwnd,editTimer);
            saving=false;
            if(!result.file.empty())closing=true;
            else {notice=cancelled?L"已取消保存":failure;seek();invalidate();}
        }
        return true;
    case WM_TIMER:
        if(wp!=editTimer)return false;
        tick();return true;
    case WM_KEYDOWN:key(UINT(wp),!!(lp&(1LL<<30)));return true;
    case WM_NCHITTEST: {
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd,&p);
        value=p.y<52*scale&&t.hit(p.x/scale,p.y/scale)==Part::None?HTCAPTION:HTCLIENT;
        return true;
    }
    case WM_SETCURSOR:
        if(LOWORD(lp)!=HTCLIENT)return false;
        cursor();value=TRUE;return true;
    case WM_MOUSEMOVE:
        if(t.drag!=Part::None) {
            if(!saving) {
                const int pos=t.pos;
                t.move(x);
                if(t.pos!=pos)seek();
            }
        } else {
            auto hit=t.hit(x,y);
            if(t.hover!=hit) {
                t.hover=hit;
                TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,hwnd,0};TrackMouseEvent(&event);
                invalidate();
            }
        }
        cursor();return true;
    case WM_MOUSELEAVE:t.hover=Part::None;invalidate();return true;
    case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:
        pressed=t.hit(x,y);
        if(!saving&&(pressed==Part::In||pressed==Part::Out||pressed==Part::Seek)) {
            pause(false);t.begin(pressed,x);seek();
        }
        SetCapture(hwnd);return true;
    case WM_LBUTTONUP: {
        auto down=pressed;
        bool dragged=t.drag!=Part::None;
        if(dragged)t.move(x);
        pressed=t.drag=Part::None;
        if(dragged)seek(); // Commit the exact frame, including the exclusive end-1.
        if(GetCapture()==hwnd)ReleaseCapture();
        if(!dragged&&t.hit(x,y)==down)act(down);
        invalidate();return true;
    }
    case WM_CAPTURECHANGED:
        pressed=Part::None;
        if(t.drag!=Part::None) {t.drag=Part::None;seek();}
        invalidate();return true;
    case WM_RBUTTONUP:case WM_MOUSEWHEEL:return true;
    case WM_CLOSE:cancelOrBack();return true;
    }
    return false;
}

void ClipEditor::paintTrack(Canvas& c) {
    auto box=t.strip;
    constexpr unsigned yellow=0xffc72b;
    const float start=t.x(t.range.first),end=t.x(t.range.end);
    c.fill(box,0x1a2133);
    for(int i=0;i<t.tiles;++i)if(!tiles[i]) {
        auto tile=stills->takeTile(i);
        if(!tile.empty())tiles[i]=c.pixelsBitmap(160,112,tile);
    }
    float w=box.w/t.tiles;
    for(int i=0;i<t.tiles;++i) {
        Box b{box.x+i*w,box.y,w+.15f,box.h};
        if(tiles[i])c.bitmap(tiles[i].Get(),b);
        else c.fill(b,0x6b819f,i%2?.6f:.75f);
    }
    c.fill({box.x,box.y,start-box.x,box.h},0x090e20,.65f);
    c.fill({end,box.y,box.x+box.w-end,box.h},0x090e20,.65f);
    c.fill({start,box.y,end-start,3},yellow);
    c.fill({start,box.y+box.h-3,end-start,3},yellow);
    for(Part part:{Part::In,Part::Out}) {
        bool left=part==Part::In;
        Box handle{left?start-16:end,box.y,16,box.h};
        unsigned color=t.hover==part||t.drag==part?0xffda52:yellow;
        c.fill(handle,color,1,6);
        c.fill({handle.x+(left?8:0),box.y,8,box.h},color);
        c.fill({handle.x+6.75f,box.y+17,2.5f,18},0x644400,1,1.25f);
        if(t.selected==part&&!playing)c.stroke(handle.inset(1),white,.85f,5,1.5f);
    }
    float x=t.x(t.pos);
    c.line(x,box.y-3,x,box.y+box.h+5,ink,.32f,4);
    c.line(x,box.y-2,x,box.y+box.h+5,white,1,2);
    c.dot(x,box.y-2,3.6f,white);
}
void ClipEditor::draw(Canvas& c) {
    Box panel{0,0,float(t.width),float(t.height)};
    c.gradient(panel,28,{{0.f,0xeaf4ff},{.24f,0xfff5f4},{.64f,0xffefed},{1.f,0xcddefb}});
    c.gradient(panel,28,{{0.f,white},{.55f,0xf1efff},{1.f,0xffdfcf}},true,.19f);
    c.stroke(panel.inset(1),white,.85f,27,1.4f);
    Box back{16,13,74,32};
    c.fill(back,white,t.hover==Part::Back?.95f:.65f,16);
    c.stroke(back.inset(.5f),white,.8f,15.5f);
    c.icon(Back,34,29,14,0);
    c.text(saving?L"取消":L"返回",{47,12,41,34},13,ink,550);
    c.text(take.path.filename().wstring(),{97,11,558,36},14,ink,600,1,true);
    if(t.hover==Part::Minimize)c.dot(687,29,14,ink,.05f);
    if(t.hover==Part::Close)c.dot(722,29,14,0xff4540);
    c.icon(Minimize,687,29,16);
    c.icon(XMark,722,29,15,t.hover==Part::Close?2:0);
    c.fill(t.video,0x16171d,1,12);
    if(!player||!player->visible()) {
        const auto frame=stills->current();
        if(frame.pixels&&frame.index!=stillIndex&&(frame.index==t.shownFrame()||t.drag!=Part::None)) {
            // Reuse the bitmap for all frames of this editor. A cache hit
            // does not need to copy its pixels into another CPU-side vector.
            constexpr auto w=StillReader::width,h=StillReader::height;
            if(!still||FAILED(still->CopyFromMemory(nullptr,frame.pixels->data(),w*sizeof(uint32_t))))
                still=c.pixelsBitmap(w,h,*frame.pixels);
            stillIndex=frame.index;
        }
        auto image=still?still.Get():c.cachedThumbnail(take.id);
        if(image)c.bitmap(image,t.video,12);
        else c.text(L"正在载入…",t.video,14,white,500,1);
    }
    c.text(clockText(t.pos),{23,465,180,46},13,ink,500,0,true);
    c.text(clockText(t.frames),{555,465,174,46},13,gray,400,2,true);
    c.dot(376,488,17,t.hover==Part::Play?blue:ink,saving?.5f:1.f);
    if(playing) {
        c.fill({371,482,3.5f,12},white,1,1);
        c.fill({377.5f,482,3.5f,12},white,1,1);
    } else c.icon(Play,377,488,17,2);
    for(int side:{-1,1}) {
        float x=376.f+42*side;
        bool hot=t.hover==(side<0?Part::Previous:Part::Next);
        if(hot)c.dot(x,488,14,white,.7f);
        c.line(x+side*5,482,x+side*5,494,ink,1,1.4f);
        c.line(x-side*4,483,x+side*2,488,ink,1,1.4f);
        c.line(x-side*4,493,x+side*2,488,ink,1,1.4f);
        c.line(x-side*4,483,x-side*4,493,ink,1,1.4f);
    }
    paintTrack(c);
    c.text(L"保留",{23,582,39,45},13,gray);
    c.text(clockText(t.range.size()),{59,582,125,45},13.5f,ink,600,0,true);
    Box action{609,586,126,38};
    c.fill({609,588,126,38},0x234976,.12f,19);
    c.gradient(action,19,{{0.f,0x1687ff},{1.f,0x046ce9}});
    if(!saving&&t.hover==Part::Save)c.fill(action,white,.13f,19);
    if(saving) {
        auto pct=std::min(99,int(100LL*status.completed.load()/t.range.size()));
        c.text(cancelled?L"正在取消…":L"正在保存  "+std::to_wstring(pct)+L"%",action,13,white,600,1);
    } else {
        c.icon(Cut,635,605,17,2);
        c.text(L"保存片段",{653,585,78,40},14,white,650);
    }
    Box center{155,583,442,44};
    if(!notice.empty())c.text(notice,center,12.5f,0xae352c,500,1);
    else if(t.selected!=Part::Seek&&!playing&&!saving)c.text(L"←  →  微调"+wstring(t.selected==Part::In?L"起点":L"终点"),center,12,gray,400,1);
}
} // namespace fc
