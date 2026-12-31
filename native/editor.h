#pragma once
#include "paint.h"
#include "cut.h"

namespace fc {
enum class EditPart { None,Back,Minimize,Close,Video,Previous,Play,Next,In,Out,Seek,Save };
struct Timeline {
    static constexpr int width=752,height=640,tiles=10;
    static constexpr Box video{16,56,720,405},strip{36,518,680,52};
    int frames{},pos{};
    ClipRange range{};
    EditPart selected=EditPart::Seek,hover{},drag{};
    float offset{};
    explicit Timeline(int count):frames(count),range{0,count}{}
    float x(int frame)const{return strip.x+float(double(frame)*strip.w/frames);}
    EditPart hit(float px,float py)const;
    void set(EditPart part,int index);
    void begin(EditPart part,float px);
    void move(float px);
    void step(int count);
    int shownFrame()const{return std::clamp(pos,range.first,range.end-1);}
};
constexpr UINT mediaEvent=WM_APP+22,stripEvent=WM_APP+23,clipDone=WM_APP+24;
constexpr UINT_PTR editTimer=8;
class Playback;
class ClipEditor {
    friend struct EditorCheck;
    HWND hwnd{};
    const Take take;
    Timeline t;
    float scale=1;
    EditPart pressed{};
    bool playing{},saving{},cancelled{};
    std::unique_ptr<Playback> player;
    ComPtr<ID2D1Bitmap> still;
    int stillIndex=-1;
    bool previewFallback{};
#ifdef FC_TEST
    bool silentPlayback{};
#endif
    std::array<ComPtr<ID2D1Bitmap>,Timeline::tiles> tiles;
    std::unique_ptr<StillReader> stills;
    std::thread saveWorker;
    CutStatus status;
    wstring failure,notice;
    Result result;
    void invalidate();
    void invalidateControls();
    void invalidateVideo();
    Playback& ensurePlayer();
    void pause(bool refresh=true);
    void seek();
    void play();
    void save();
    void tick();
    void act(EditPart);
    void key(UINT,bool);
    void cancelOrBack();
    void paintTrack(Canvas&);
public:
    bool closing{};
    bool isSaving()const{return saving;}
    ClipEditor(HWND parent,const Take&);
#ifdef FC_TEST
    void silenceTestPlayback();
#endif
    ~ClipEditor();
    void layout(float scale);
    void draw(Canvas&);
    bool handle(UINT,WPARAM,LPARAM,LRESULT&);
    Result releaseResult() {return std::move(result);}
};
}
