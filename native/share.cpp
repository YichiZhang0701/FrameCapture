#include "share.h"
#include <shlobj.h>
#include <shlguid.h>

namespace fc {
namespace {
void checkRecording(const fs::path& path) {
    if(!path.is_absolute()||_wcsicmp(path.extension().c_str(),L".mp4"))
        fail(L"录像路径无效");
    DWORD attrs=GetFileAttributesW(path.c_str());
    if(attrs==INVALID_FILE_ATTRIBUTES || (attrs&FILE_ATTRIBUTE_DIRECTORY))
        fail(L"无法访问录像，请检查文件是否已移动或删除");
}

// Allocate both clipboard formats before opening the shared clipboard. Once
// SetClipboardData succeeds the handle belongs to Windows, even after exit.
struct ClipboardBlock {
    HGLOBAL data{};
    explicit ClipboardBlock(size_t bytes):data(GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,bytes)) {
        if(!data)fail(L"无法准备录像文件");
    }
    ClipboardBlock(const ClipboardBlock&)=delete;
    ClipboardBlock& operator=(const ClipboardBlock&)=delete;
    ~ClipboardBlock() {if(data)GlobalFree(data);}
    void* lock() {
        auto ptr=GlobalLock(data);
        if(!ptr)fail(L"无法访问剪贴板内存");
        return ptr;
    }
    bool offer(UINT type) {
        if(!SetClipboardData(type,data))return false;
        data=nullptr;
        return true;
    }
};
}

void copyRecording(HWND owner,const fs::path& path) {
    checkRecording(path);
    const auto bytes=(path.native().size()+1)*sizeof(wchar_t);
    ClipboardBlock files(sizeof(DROPFILES)+bytes+sizeof(wchar_t));
    auto drop=static_cast<DROPFILES*>(files.lock());
    drop->pFiles=sizeof(DROPFILES);
    drop->fWide=TRUE;
    memcpy(drop+1,path.c_str(),bytes); // GMEM_ZEROINIT supplies the list terminator.
    GlobalUnlock(files.data);

    ClipboardBlock effect(sizeof(DWORD));
    *static_cast<DWORD*>(effect.lock())=DROPEFFECT_COPY;
    GlobalUnlock(effect.data);
#ifdef FC_CONTROL_CHECK
    extern void inspectFileCopy(HWND,HGLOBAL,HGLOBAL);
    inspectFileCopy(owner,files.data,effect.data);
#else
    const UINT preferred=RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    if(!owner||!OpenClipboard(owner))fail(L"剪贴板正在使用，请稍后重试");
    struct Close {~Close(){CloseClipboard();}} close;
    if(!EmptyClipboard()||!files.offer(CF_HDROP))fail(L"复制录像失败，请重试");
    // Copy is also the default for a file list without a preferred effect.
    if(preferred)effect.offer(preferred);
#endif
}

ComPtr<IDataObject> recordingDataObject(const fs::path& path) {
    checkRecording(path);
    ComPtr<IShellItem> item;
    check(SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(&item)),L"无法访问录像");
    ComPtr<IDataObject> data;
    check(item->BindToHandler(nullptr,BHID_DataObject,IID_PPV_ARGS(&data)),L"无法准备拖动的录像");
    return data;
}

void dragRecording(HWND owner,const fs::path& path) {
    check(OleInitialize(nullptr),L"无法启动文件拖动");
    struct Done {~Done(){OleUninitialize();}} done;
    auto data=recordingDataObject(path);
    DWORD effect{};
    check(SHDoDragDrop(owner,data.Get(),nullptr,DROPEFFECT_COPY,&effect),L"拖动录像失败");
}
}
