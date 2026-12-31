#include "displays.h"

namespace fc {
namespace {
struct Collection {
    Displays items;
    bool failed{};
};
BOOL CALLBACK collect(HMONITOR handle,HDC,LPRECT,LPARAM param) {
    auto& result=*reinterpret_cast<Collection*>(param);
    try {
        auto info=monitorInfo(handle);
        auto& b=info.rcMonitor;
        Display d;
        d.handle=handle;
        d.bounds={b.left,b.top,b.right-b.left,b.bottom-b.top};
        d.device=d.key=info.szDevice;
        d.primary=!!(info.dwFlags&MONITORINFOF_PRIMARY);
        auto start=d.device.find_last_not_of(L"0123456789");
        if(start!=wstring::npos)d.number=_wtoi(d.device.c_str()+start+1);
        if(!d.number)d.number=int(result.items.size())+1;
        result.items.push_back(std::move(d));
        return TRUE;
    } catch(...) { result.failed=true; return FALSE; }
}
void identify(Displays& displays) {
    // Match GDI sources to physical targets, including negative desktop origins.
    // The target path identifies identical models even across display renumbering.
    const UINT flags=QDC_ONLY_ACTIVE_PATHS;
    for(int attempt=0;attempt<3;++attempt) {
        UINT32 np=0,nm=0;
        if(GetDisplayConfigBufferSizes(flags,&np,&nm)!=ERROR_SUCCESS)return;
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
        auto status=QueryDisplayConfig(flags,&np,paths.data(),&nm,modes.data(),nullptr);
        if(status==ERROR_INSUFFICIENT_BUFFER)continue;
        if(status!=ERROR_SUCCESS)return;
        for(UINT32 i=0;i<np;++i) {
            const auto& p=paths[i];
            DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
            src.header={DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,sizeof(src),p.sourceInfo.adapterId,p.sourceInfo.id};
            DISPLAYCONFIG_TARGET_DEVICE_NAME dst{};
            dst.header={DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME,sizeof(dst),p.targetInfo.adapterId,p.targetInfo.id};
            if(DisplayConfigGetDeviceInfo(&src.header)!=ERROR_SUCCESS ||
               DisplayConfigGetDeviceInfo(&dst.header)!=ERROR_SUCCESS)continue;
            for(auto& d:displays)if(d.device==src.viewGdiDeviceName && d.key==d.device) {
                if(*dst.monitorDevicePath)d.key=dst.monitorDevicePath;
                d.name=dst.monitorFriendlyDeviceName;
            }
        }
        return;
    }
}
}

Displays connectedDisplays() {
    Collection result;
    if(!EnumDisplayMonitors(nullptr,nullptr,collect,LPARAM(&result))||result.failed||result.items.empty())
        fail(L"无法读取显示器，请检查连接");
    identify(result.items);
    std::sort(result.items.begin(),result.items.end(),[](auto& a,auto& b){return a.number<b.number;});
    return std::move(result.items);
}
int findDisplay(const Displays& list,const wstring& key,const wstring& legacy) {
    for(int i=0;i<int(list.size());++i) {
        auto& d=list[i];
        if(!key.empty() ? !_wcsicmp(key.c_str(),d.key.c_str()) :
            !legacy.empty() ? legacy==d.device : d.primary)return i;
    }
    return -1;
}
}
