#pragma once
#ifdef FC_TEST
#include "base.h"
namespace fc {
inline fs::path executable(DWORD pid=0) {
    wchar_t filename[4096]{};
    if(!pid)GetModuleFileNameW(nullptr,filename,_countof(filename));
    else {
        Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
        DWORD n=_countof(filename);
        if(!p || !QueryFullProcessImageNameW(p,0,filename,&n))return {};
    }
    return filename;
}
inline HWND testSource() {
    HWND w=FindWindowW(L"FrameCapture.TestPattern",L"FrameCapture 60 fps test");
    DWORD pid{};
    if(!w || !GetWindowThreadProcessId(w,&pid) ||
       _wcsicmp(executable(pid).c_str(),(executable().parent_path()/L"check.exe").c_str())!=0)
        fail(L"需要先启动专用测试图，已取消录制");
    return w;
}
}
#endif
