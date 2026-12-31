#pragma once
#include "paint.h"

namespace fc {
constexpr UINT frameCommand=WM_APP+7;
enum class FrameAction { None,Full,Select,Toggle,Close,Changed,Error };
struct FrameBar {
    float width{};
    bool busy{},stopping{};
    int elapsed=-1;
    Bounds area{};
    FrameAction hover{};
    static constexpr float height=40;
    static constexpr float minWidth=246;
    bool labels() const {return width>=434;}
    Box button(FrameAction action) const;
    FrameAction hit(float x,float y) const;
    void draw(Canvas& c) const;
};
struct FrameLayout {
    std::array<Bounds,4> lines;
    Bounds bar;
    int lineWidth{};
};
FrameLayout frameLayout(Bounds desktop,Bounds area,float scale);
Bounds moveFrame(Bounds start,POINT origin,POINT cursor,Bounds desk,int edges);

// A single shaped window keeps the caption and outline in the same compositor
// transaction. Its center is a real hole, including to other applications.
class FloatingFrame {
    HWND owner{},window{};
    Bounds outer{},barRect{},outline{};
    int lineWidth{};
    bool visible{},dirtyBar=true;
    std::unique_ptr<Canvas> canvas;
    FrameBar state;
    HMONITOR monitor{};
    Bounds desktop{},area{},start{};
    bool withBar{},red{},interactive{},dragging{},moved{};
    Handle dragTimer;
    POINT origin{};
    float scale=1;
    int edges{};
    FrameAction down{};
    void create();
    void arrange();
    void paint(HWND w);
    void invalidateBar();
    bool overBar(POINT p)const;
    void drag(POINT p);
    void finishDrag();
    int edgeAt(POINT p) const;
    void post(FrameAction a)const;
    LRESULT message(HWND,UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK route(HWND,UINT,WPARAM,LPARAM);
public:
    ~FloatingFrame();
    void hide();
    void show(HWND parent,HMONITOR target,Bounds crop,bool toolbar,bool recording,
              bool stopping=false,int seconds=-1);
    void update(bool stopping,int seconds);
    bool inDrag()const{return dragging;}
    void waitForDrag();
    HMONITOR display()const{return monitor;}
    Bounds crop()const{return {area.x-desktop.x,area.y-desktop.y,area.w,area.h};}
    bool excluded()const;
#ifdef FC_TEST
    friend struct MotionCheck;
    unsigned shapes{},renderedBars{};
    bool inspectBar{};
    bool offscreen{};
    bool shownForTest()const{return visible;}
    void setTestExclusion(bool enabled);
#endif
};
}
