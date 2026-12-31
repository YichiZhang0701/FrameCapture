#pragma once
#include "base.h"

namespace fc {
constexpr UINT trayMessage=WM_APP+5;
enum class TrayStatus : unsigned { Idle, Recording, Saving, Warning };
enum class TrayAction : UINT { None, Open, Menu, Start, Stop, Play, Folder, Settings, Exit };

struct TrayMenu {
    wstring target,shortcut;
    bool canStart{},canPlay{},canConfigure{},canExit{};
};

// One notification icon, owned by the main window for its entire lifetime.
// No polling, hidden helper process, or second input registration.
class TrayIcon {
    HWND owner{};
    HMENU popup{};
    std::array<HICON,4> icons{};
    TrayStatus status=TrayStatus::Idle;
    wstring tooltip;
    bool registered{},version4{};
    int elapsed=-1;
    void loadIcons();
public:
    TrayIcon()=default;
    TrayIcon(const TrayIcon&)=delete;
    TrayIcon& operator=(const TrayIcon&)=delete;
    ~TrayIcon();
    void attach(HWND window);
    bool attached()const{return owner!=nullptr;}
    void detach();
    bool update(TrayStatus state,const wstring& text,int seconds,bool force=false);
    bool warn(const wstring& message)const;
    void forget();
    TrayAction event(WPARAM wp,LPARAM lp)const;
    TrayAction menu(const TrayMenu& items);
};
}
