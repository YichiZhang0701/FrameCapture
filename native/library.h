#pragma once
#include "capture.h"
#include <wincodec.h>

namespace fc {
enum Modifier : unsigned { ctrl=1, shift=2, leftAlt=4, rightAlt=8, win=16 };
struct Shortcut {
    unsigned key=VK_F12,mods=rightAlt;
    bool operator==(const Shortcut&)const=default;
    wstring label() const;
    bool valid() const;
};
unsigned modifiers(bool queued=false);
struct Settings {
    fs::path folder;
    Bounds crop{};
    wstring monitor,fullId,areaId;
    Shortcut shortcut{};
    bool loopback=true,mic=false,cursor=true,clicks=false,region=false;
    bool closeToTray=true;
};
struct Take {
    uint64_t id{};
    fs::path path;
    int width{},height{},frames{};
    bool region{};
    SYSTEMTIME time{};
};
struct DeleteTarget {
    uint64_t id{};
    fs::path path;
    bool missing{};
    BY_HANDLE_FILE_INFORMATION file{};
};
struct Library {
    fs::path root;
    std::vector<Take> takes;
    Settings config;
    void load(fs::path testRoot={});
    void save(uint64_t omitId=0) const;
    void add(const Result&,IWICImagingFactory*);
    void rename(size_t index,const wstring& name);
    DeleteTarget prepareDelete(size_t index) const;
    size_t erase(const DeleteTarget& target);
    fs::path thumbnail(uint64_t id) const;
    void diagnostics(const Result&) const;
};
wstring duration(int secs,bool hours=false);
void validateName(const wstring& name);
wstring dimensions(int w,int h);
wstring when(SYSTEMTIME date);
fs::path pickFolder(HWND window,const fs::path& current);
void showFile(HWND window,const fs::path& path);
void play(HWND window,const fs::path& path);
void savePixels(IWICImagingFactory*,const fs::path&,int w,int h,const void* bytes,bool jpeg);
}
