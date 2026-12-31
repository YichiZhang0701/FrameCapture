#pragma once
#include "library.h"
#include "displays.h"
#include <d2d1.h>
#include <dwrite.h>
#include <map>
#include <tuple>

namespace fc {
struct Box {
    float x,y,w,h;
    D2D1_RECT_F rect() const {return {x,y,x+w,y+h};}
    bool hit(float px,float py) const {return x<=px&&y<=py&&px<x+w&&py<y+h;}
    Box inset(float by)const{return {x+by,y+by,w-2*by,h-2*by};}
};
constexpr unsigned blue=0x0878fa,ink=0x202128,gray=0x626570,white=0xffffff;
enum Glyph {
    Gear,Minimize,XMark,Check,Volume,Muted,Microphone,MicOff,Folder,Pencil,Keyboard,Mouse,
    Ripple,Right,Back,Play,Full,Area,Cut,LibraryIcon,Reveal
};
class Canvas {
    ComPtr<ID2D1Factory> factory;
    ComPtr<IDWriteFactory> fonts;
    ComPtr<ID2D1DCRenderTarget> rt;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<ID2D1Bitmap> art;
    std::map<std::tuple<int,int,bool>,ComPtr<IDWriteTextFormat>> formats;
    struct Thumb {ComPtr<ID2D1Bitmap> bitmap;uint64_t lastUse{};};
    std::map<uint64_t,Thumb> thumbs;
    uint64_t use{};
    HDC mem{};
    HBITMAP dib{};
    HGDIOBJ old{};
    void* pixels{};
    bool partial{};
    int width{},height{};
    ComPtr<ID2D1Bitmap> decode(IWICBitmapDecoder* decoder);
    ID2D1SolidColorBrush* tint(unsigned color,float opacity=1);
    void freeSurface();
public:
    ComPtr<IWICImagingFactory> wic;
    Canvas();
    ~Canvas();
    void begin(int w,int h,float scale,const RECT* dirty=nullptr);
    void end();
    void blit(HDC dc,int x=0,int y=0);
    void layer(HWND window);
    void snapshot(const fs::path& path);
    ComPtr<ID2D1Bitmap> pixelsBitmap(int w,int h,const std::vector<uint32_t>& data);
    void bitmap(ID2D1Bitmap* image,Box box,float radius=0);
    void fill(Box b,unsigned col,float alpha=1,float r=0);
    void stroke(Box b,unsigned col,float alpha=1,float r=0,float width=1);
    void line(float x1,float y1,float x2,float y2,unsigned col,float alpha=1,float width=1);
    void dot(float x,float y,float radius,unsigned col,float alpha=1);
    void ring(float x,float y,float radius,unsigned col,float thick=1,float alpha=1);
    void gradient(Box b,float r,std::initializer_list<std::pair<float,unsigned>> stops,bool side=false,float opacity=1);
    float text(const wstring& s,Box b,float size=14,unsigned col=ink,int weight=400,
               int align=0,bool english=false,float alpha=1);
    void sprite(Box target,Box source,float opacity=1);
    void icon(Glyph glyph,float x,float y,float size=18,int variant=0,float alpha=1);
    void toggle(float x,float y,bool on);
    ID2D1Bitmap* cachedThumbnail(uint64_t id)const;
    bool thumb(const Library& lib,const Take& take,Box b);
};
enum class Action {
    None,Settings,Min,Close,Full,Area,System,Mic,Record,Directory,OpenFolder,Row,Play,Rename,
    CloseSettings,Learn,Restore,Cursor,Clicks,CloseToTray,Scroll,Reveal,Monitor,Dismiss,Remove,Confirm,Cancel,Trim
};
struct Button {
    Box r;
    Action action{};
    int i=-1;
    wstring hint;
    bool is(Action a,int index=-1)const {return action==a&&i==index;}
};
struct View {
    // Only the main page and recording controls reflect command-line overrides.
    std::unique_ptr<Settings> session;
    const Settings& current(const Library& lib)const {return session?*session:lib.config;}
    bool settings{},learning{},busy{},stopping{},editing{};
    int elapsed=-1,selected=-1,first=0,rows=5;
    int width=574,height=654;
    Displays displays;
    int fullIndex=-1,areaIndex=-1,menuCursor=-1,menuFirst=0;
    bool menu{};
    DeleteTarget pending{};
    int visibleDisplays() const {return std::min(int(displays.size()),std::max(1,(height-204)/53));}
    wstring notice,learnError;
    Button hover{},focus{};
    std::vector<Button> buttons;
    void add(Box b,Action a,wstring tip={},int i=-1) {buttons.push_back({b,a,i,std::move(tip)});}
    Button hit(float x,float y)const {
        for(auto it=buttons.rbegin();it!=buttons.rend();++it)if(it->r.hit(x,y))return *it;
        return {};
    }
    void draw(Canvas& c,const Library& lib);
    Box settingsBox()const {return {std::floor((width-434)*.5f),std::floor((height-349)*.5f),434,349};}
    Box nameBox()const {return {123,282+63.f*(selected-first),208,27};}
private:
    void displayMenu(Canvas&,const Library&);
    void deleteDialog(Canvas&);
    void mainPage(Canvas&,const Library&);
    void settingsDialog(Canvas&,const Library&);
};
bool selectArea(HWND parent,HMONITOR monitor,Bounds& crop);
}
