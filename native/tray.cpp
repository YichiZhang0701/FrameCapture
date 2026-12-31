#include "tray.h"
#include "library.h"
#include <commctrl.h>
#include <shellapi.h>

namespace fc {
namespace {
using Status=TrayStatus;
using Action=TrayAction;
constexpr UINT iconId=1;

NOTIFYICONDATAW iconData(HWND window) {
    NOTIFYICONDATAW data{};
    data.cbSize=sizeof(data);
    data.hWnd=window;
    data.uID=iconId;
    return data;
}

// Render the small status glyphs once. Use premultiplied alpha and a keyline
// so they remain legible against both light and dark taskbars.
HICON statusIcon(Status state,int size) {
    BITMAPINFO info{};
    auto& b=info.bmiHeader;
    b.biSize=sizeof(b);b.biWidth=size;b.biHeight=-size;
    b.biPlanes=1;b.biBitCount=32;b.biCompression=BI_RGB;
    void* bits{};
    auto image=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if(!image)return nullptr;
    auto sample=[state](float x,float y)->uint32_t {
        if(state==Status::Warning) {
            if(y>6.8f||y<-7.5f||std::abs(x)>(y+7.5f)*.55f)return 0;
            if(std::abs(x)<.91f&&((y>-2.6f&&y<2.f)||(y>3.3f&&y<5.2f)))return 0xff342600;
            return 0xffffbf24;
        }
        float rr=x*x+y*y;
        if(rr>60.f)return 0;
        if(rr>49.f)return 0xc0191d29;
        if(state==Status::Recording)return rr<32.f?0xffff2828:0xffffffff;
        if(rr<33.f&&rr>12.f&&(x<0||y>0))return 0xffffffff;
        return 0xff0671ec;
    };
    auto out=static_cast<uint32_t*>(bits);
    for(int y=0;y<size;++y)for(int x=0;x<size;++x) {
        unsigned a=0,r=0,g=0,blue=0;
        for(int j=0;j<4;++j)for(int i=0;i<4;++i) {
            auto p=sample((x+(i+.5f)/4)*16/size-8,(y+(j+.5f)/4)*16/size-8);
            unsigned alpha=p>>24;
            a+=alpha;r+=((p>>16)&255)*alpha;g+=((p>>8)&255)*alpha;blue+=(p&255)*alpha;
        }
        *out++=((a+8)/16<<24)|((r+2040)/4080<<16)|((g+2040)/4080<<8)|((blue+2040)/4080);
    }
    HICON icon{};
    // The monochrome mask is word-aligned. Alpha comes from the color DIB.
    std::array<WORD,64*4> opaque{};
    auto mask=CreateBitmap(size,size,1,1,opaque.data());
    if(mask) {
        ICONINFO ii{TRUE,0,0,mask,image};
        icon=CreateIconIndirect(&ii);
        DeleteObject(mask);
    }
    DeleteObject(image);
    return icon;
}

wstring stopText(int elapsed) {
    return L"停止录制\t"+(elapsed<0?wstring(L"准备中"):duration(elapsed,true));
}
struct MenuHandle {
    HMENU handle=CreatePopupMenu();
    ~MenuHandle(){if(handle)DestroyMenu(handle);}
    void add(Action action,const wstring& text,bool enabled=true)const {
        must(AppendMenuW(handle,MF_STRING|(enabled?MF_ENABLED:MF_GRAYED),
                         UINT_PTR(action),text.c_str()),L"创建托盘菜单失败");
    }
    void separator()const {AppendMenuW(handle,MF_SEPARATOR,0,nullptr);}
};
}

void TrayIcon::loadIcons() {
    const int size=std::clamp(GetSystemMetrics(SM_CXSMICON),16,64);
    auto current=icons;
    icons[0]=HICON(LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101),
                              IMAGE_ICON,size,size,0));
    for(unsigned i=1;i<icons.size();++i)icons[i]=statusIcon(Status(i),size);
    for(auto icon:current)if(icon)DestroyIcon(icon);
}
TrayIcon::~TrayIcon() {
    detach();
    for(auto icon:icons)if(icon)DestroyIcon(icon);
}
void TrayIcon::attach(HWND window) {
    owner=window;
    loadIcons();
}
void TrayIcon::detach() {
    if(popup)EndMenu();
    if(owner) {
        auto data=iconData(owner);
        Shell_NotifyIconW(NIM_DELETE,&data);
    }
    registered=version4=false;
    owner=nullptr;
}
void TrayIcon::forget() {
    // Explorer recreated the taskbar. Its copy of the icon no longer exists.
    if(popup)EndMenu();
    registered=version4=false;
    loadIcons();
}
bool TrayIcon::update(TrayStatus state,const wstring& text,int seconds,bool force) {
    if(!owner)return false;
    if(popup) {
        // A menu runs a nested Windows message loop. Do not let an old
        // "Stop" command start a new capture after the previous one ended.
        if(status!=state)EndMenu();
        else if(state==Status::Recording&&seconds!=elapsed) {
            auto label=stopText(seconds);
            MENUITEMINFOW item{sizeof(item)};
            item.fMask=MIIM_STRING;
            item.dwTypeData=label.data();
            SetMenuItemInfoW(popup,UINT(Action::Stop),FALSE,&item);
        }
    }
    elapsed=seconds;
    if(registered&&!force&&status==state&&tooltip==text)return true;
    auto data=iconData(owner);
    data.uFlags=NIF_TIP|NIF_SHOWTIP;
    wcsncpy_s(data.szTip,text.c_str(),_TRUNCATE);
    data.hIcon=icons[unsigned(state)]?icons[unsigned(state)]:icons[0];
    if(!data.hIcon)return false;
    data.uCallbackMessage=trayMessage;
    if(force||status!=state)data.uFlags|=NIF_ICON|NIF_MESSAGE;
    if(!registered||!Shell_NotifyIconW(NIM_MODIFY,&data)) {
        data.uFlags|=NIF_ICON|NIF_MESSAGE;
        // A DPI-related TaskbarCreated can leave the old entry in place.
        registered=Shell_NotifyIconW(NIM_ADD,&data)||Shell_NotifyIconW(NIM_MODIFY,&data);
        if(!registered)return false;
        data.uVersion=NOTIFYICON_VERSION_4;
        version4=!!Shell_NotifyIconW(NIM_SETVERSION,&data);
    }
    status=state;
    tooltip=text;
    return true;
}
bool TrayIcon::warn(const wstring& message)const {
    if(!owner||!registered)return false;
    auto data=iconData(owner);
    data.uFlags=NIF_INFO;
    data.dwInfoFlags=NIIF_WARNING|NIIF_NOSOUND|NIIF_RESPECT_QUIET_TIME;
    wcscpy_s(data.szInfoTitle,L"FrameCapture");
    wcsncpy_s(data.szInfo,message.c_str(),_TRUNCATE);
    return !!Shell_NotifyIconW(NIM_MODIFY,&data);
}
TrayAction TrayIcon::event(WPARAM wp,LPARAM lp)const {
    if(!owner||!registered||popup)return Action::None;
    if((version4?HIWORD(lp):UINT(wp))!=iconId)return Action::None;
    const UINT code=LOWORD(lp);
    // Ignore single clicks, including the shell's synthesized NIN_SELECT.
    if(code==WM_LBUTTONDBLCLK||code==NIN_KEYSELECT||code==NIN_BALLOONUSERCLICK)
        return Action::Open;
    if(code==WM_CONTEXTMENU||(!version4&&code==WM_RBUTTONUP))return Action::Menu;
    return Action::None;
}
TrayAction TrayIcon::menu(const TrayMenu& items) {
    if(!owner||popup)return Action::None;
    MenuHandle list;
    must(list.handle!=nullptr,L"创建托盘菜单失败");
    list.add(Action::Open,L"打开主窗口");
    SetMenuDefaultItem(list.handle,UINT(Action::Open),FALSE);
    list.separator();
    if(status==Status::Saving)list.add(Action::None,L"保存中…",false);
    else if(status==Status::Recording)list.add(Action::Stop,stopText(elapsed));
    else list.add(Action::Start,L"开始录制\t"+items.shortcut,items.canStart);
    list.add(Action::None,items.target,false);
    list.separator();
    list.add(Action::Play,L"播放最近录像",items.canPlay);
    list.add(Action::Folder,L"打开录像文件夹");
    list.separator();
    list.add(Action::Settings,L"设置",items.canConfigure);
    list.add(Action::Exit,L"退出",items.canExit);

    POINT at{};
    GetCursorPos(&at);
    NOTIFYICONIDENTIFIER id{sizeof(id),owner,iconId,{}};
    TPMPARAMS anchor{sizeof(anchor)};
    if(SUCCEEDED(Shell_NotifyIconGetRect(&id,&anchor.rcExclude))) {
        auto& box=anchor.rcExclude;
        if(!PtInRect(&box,at))at={(box.left+box.right)/2,box.top};
    } else SetRectEmpty(&anchor.rcExclude);

    // Bring the owner to the foreground even when hidden. Post WM_NULL so
    // clicking another app dismisses successive menus correctly.
    popup=list.handle;
    SetForegroundWindow(owner);
    UINT flags=TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON|TPM_BOTTOMALIGN|TPM_WORKAREA;
    flags|=GetSystemMetrics(SM_MENUDROPALIGNMENT)?TPM_RIGHTALIGN:TPM_LEFTALIGN;
    auto result=Action(TrackPopupMenuEx(list.handle,flags,at.x,at.y,owner,&anchor));
    popup=nullptr;
    if(!owner)return Action::None;
    PostMessageW(owner,WM_NULL,0,0);
    if(result==Action::None) {
        auto data=iconData(owner);
        Shell_NotifyIconW(NIM_SETFOCUS,&data);
    }
    return result;
}
} // namespace fc
