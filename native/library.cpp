#include "library.h"
#include <wrl/implements.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <sstream>
#include <iomanip>
#include <fstream>

namespace fc {
wstring duration(int secs,bool hours) {
    wchar_t text[32]{};
    if(hours||secs>=3600)swprintf_s(text,L"%02d:%02d:%02d",secs/3600,secs/60%60,secs%60);
    else swprintf_s(text,L"%02d:%02d",secs/60,secs%60);
    return text;
}
wstring dimensions(int w,int h) {return std::to_wstring(w)+L" × "+std::to_wstring(h);}
static uint64_t dateCode(SYSTEMTIME time) {
    FILETIME ft{};
    SystemTimeToFileTime(&time,&ft);
    return (uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
}
wstring when(SYSTEMTIME date) {
    SYSTEMTIME local{};GetLocalTime(&local);
    auto day=[](SYSTEMTIME t){return dateCode(t)/(86400LL*second);};
    wchar_t buf[64]{};
    if(day(date)==day(local))swprintf_s(buf,L"今天  %02d:%02d",date.wHour,date.wMinute);
    else if(day(local)==day(date)+1)swprintf_s(buf,L"昨天  %02d:%02d",date.wHour,date.wMinute);
    else swprintf_s(buf,L"%02d/%02d  %02d:%02d",date.wMonth,date.wDay,date.wHour,date.wMinute);
    return buf;
}
unsigned modifiers(bool queued) {
    auto down=[queued](int k){return ((queued?GetKeyState(k):GetAsyncKeyState(k))&0x8000)!=0;};
    unsigned m=0;
    if(down(VK_RMENU)) m|=rightAlt;
    if(down(VK_LMENU)) m|=leftAlt;
    if(down(VK_SHIFT)) m|=shift;
    if(down(VK_CONTROL)) m|=ctrl;
    if(down(VK_LWIN) || down(VK_RWIN)) m|=win;
    return m;
}
wstring Shortcut::label() const {
    wstring v;
    if(mods&ctrl)v+=L"Ctrl + ";
    if(mods&rightAlt)v+=L"右 Alt + ";
    if(mods&leftAlt)v+=L"左 Alt + ";
    if(mods&shift)v+=L"Shift + ";
    if(key>=VK_F1 && key<=VK_F24)return v+L"F"+std::to_wstring(key-VK_F1+1);
    if(key==VK_INSERT)return v+L"Insert";
    if(key==VK_SPACE)return v+L"Space";
    return v+wchar_t(key);
}
bool Shortcut::valid()const {
    if(mods>=win || ((mods&rightAlt)&&(mods&leftAlt)))return false;
    if(key==VK_F2 || (key=='C' && mods==ctrl) || (key==VK_F4&&(mods&(leftAlt|rightAlt))))return false;
    if(key>=VK_F1 && key<=VK_F24)return true;
    if(!mods || (mods==shift && key!=VK_INSERT))return false;
    return (key>='A'&&key<='Z')||(key>='0'&&key<='9')||key==VK_INSERT||key==VK_SPACE;
}

static fs::path known(REFKNOWNFOLDERID folder) {
    PWSTR p{};
    check(SHGetKnownFolderPath(folder,KF_FLAG_DONT_VERIFY,nullptr,&p),L"无法定位用户目录");
    fs::path path(p);CoTaskMemFree(p);
    return path;
}
fs::path pickFolder(HWND window,const fs::path& current) {
    ComPtr<IFileOpenDialog> dlg;
    check(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dlg)),L"无法打开文件夹选择器");
    FILEOPENDIALOGOPTIONS flags{};
    dlg->GetOptions(&flags);
    dlg->SetOptions(flags|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_DONTADDTORECENT);
    dlg->SetTitle(L"选择录像保存目录");
    dlg->SetOkButtonLabel(L"选择文件夹");
    ComPtr<IShellItem> item;
    if(SUCCEEDED(SHCreateItemFromParsingName(current.c_str(),nullptr,IID_PPV_ARGS(&item))))dlg->SetFolder(item.Get());
    HRESULT hr=dlg->Show(window);
    if(hr==HRESULT_FROM_WIN32(ERROR_CANCELLED))return {};
    check(hr,L"选择文件夹失败");
    check(dlg->GetResult(item.ReleaseAndGetAddressOf()),L"无法打开文件夹");
    PWSTR p{};
    check(item->GetDisplayName(SIGDN_FILESYSPATH,&p),L"无法获取文件夹路径");
    fs::path path(p);CoTaskMemFree(p);
    prepareDirectory(path);
    auto temp=path/(L".fc-write-"+std::to_wstring(now())+L".tmp");
    Handle test(CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr));
    if(test.h==INVALID_HANDLE_VALUE)fail(L"请选择有写入权限的目录");
    return path;
}
void showFile(HWND window,const fs::path& path) {
    if(fs::is_directory(path)) {
        if(INT_PTR(ShellExecuteW(window,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            fail(L"无法打开此目录");
        return;
    }
    if(!fs::is_regular_file(path))fail(L"原文件已移动或删除");
    PIDLIST_ABSOLUTE item=ILCreateFromPathW(path.c_str());
    if(!item)fail(L"无法定位此录像");
    HRESULT result=SHOpenFolderAndSelectItems(item,0,nullptr,0);
    ILFree(item);check(result,L"无法打开所在目录");
}
void play(HWND window,const fs::path& path) {
    if(!fs::is_regular_file(path) || path.extension()!=L".mp4")fail(L"原文件已移动或删除");
    if(INT_PTR(ShellExecuteW(window,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
        fail(L"无法打开视频，请检查默认播放器");
}

static void saveText(const fs::path& path,const wstring& data) {
    auto temp=path;temp+=L".new";
    {
        std::ofstream f(temp,std::ios::binary|std::ios::trunc);
        f.write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size()*sizeof(wchar_t)));
        f.close();
        if(!f)fail(L"写入本地设置失败");
    }
    must(MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH),L"保存本地设置失败");
}
void Library::load(fs::path testRoot) {
    root=testRoot.empty()?known(FOLDERID_LocalAppData)/L"FrameCapture":testRoot;
    config.folder=testRoot.empty()?known(FOLDERID_Videos)/L"FrameCapture":testRoot/L"Videos";
    fs::create_directories(root/L"Thumbnails");
    std::ifstream f(root/L"library.txt",std::ios::binary|std::ios::ate);
    if(!f)return;
    auto bytes=std::streamoff(f.tellg());
    if(bytes<=0 || bytes>(64<<20) || bytes%2)return;
    wstring text(size_t(bytes)/2,L'\0');
    f.seekg(0); f.read(reinterpret_cast<char*>(text.data()),bytes);
    if(!f)return;
    std::wistringstream input(text);
    wstring header;
    if(!std::getline(input,header))return;
    if(header.ends_with(L'\r'))header.pop_back();
    if(header!=L"\ufeffFrameCapture 1")return;
    auto& c=config;
    wstring folder;
    if(!(input>>std::quoted(folder)>>c.loopback>>c.mic>>c.cursor>>c.clicks>>c.region
        >>c.crop.x>>c.crop.y>>c.crop.w>>c.crop.h>>std::quoted(c.monitor)>>c.shortcut.key>>c.shortcut.mods))return;
    if(fs::path(folder).is_absolute())c.folder=folder;
    if(!c.shortcut.valid())c.shortcut={};
    wstring line;
    // v0.1 ended its settings line after the shortcut. Never read the next take
    // as a monitor identifier when opening an existing library.
    if(std::getline(input,line)) {
        std::wistringstream extra(line);
        extra>>std::quoted(c.fullId)>>std::quoted(c.areaId);
        // Older settings have no tray preference. Never consume a take's ID.
        bool closeToTray{};
        if(extra>>closeToTray)c.closeToTray=closeToTray;
    }
    while(std::getline(input,line)) {
        if(line.empty())continue;
        std::wistringstream entry(line);
        Take t;
        uint64_t date{};
        wstring path;
        if(!(entry>>t.id>>date>>t.width>>t.height>>t.frames>>t.region>>std::quoted(path)))continue;
        FILETIME ft{DWORD(date),DWORD(date>>32)};
        if(!FileTimeToSystemTime(&ft,&t.time) || !t.id || t.frames<=0 || t.width<=0 || t.height<=0)continue;
        t.path=path;
        if(!t.path.is_absolute()||t.path.extension()!=L".mp4")continue;
        takes.push_back(std::move(t));
    }
}
void Library::save(uint64_t omitId) const {
    auto& c=config;
    std::wostringstream out;
    out<<L"\ufeffFrameCapture 1\n"<<std::quoted(c.folder.wstring())<<' '<<c.loopback<<' '<<c.mic<<' '
        <<c.cursor<<' '<<c.clicks<<' '<<c.region<<' '<<c.crop.x<<' '<<c.crop.y<<' '<<c.crop.w<<' '
        <<c.crop.h<<' '<<std::quoted(c.monitor)<<' '<<c.shortcut.key<<' '<<c.shortcut.mods
        <<' '<<std::quoted(c.fullId)<<' '<<std::quoted(c.areaId)<<' '<<c.closeToTray<<'\n';
    for(auto& t:takes)if(t.id!=omitId)
        out<<t.id<<' '<<dateCode(t.time)<<' '<<t.width<<' '<<t.height<<' '<<t.frames<<' '<<t.region
            <<' '<<std::quoted(t.path.wstring())<<'\n';
    saveText(root/L"library.txt",out.str());
}
fs::path Library::thumbnail(uint64_t id)const {return root/L"Thumbnails"/(std::to_wstring(id)+L".jpg");}

static BY_HANDLE_FILE_INFORMATION recordingInfo(HANDLE h) {
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(h,&info) || GetFileType(h)!=FILE_TYPE_DISK ||
       (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))
        fail(L"无法确认录像文件，已取消删除");
    return info;
}
DeleteTarget Library::prepareDelete(size_t index) const {
    if(index>=takes.size())fail(L"请先选择一条录像");
    const auto& t=takes[index];
    if(!t.id || !t.path.is_absolute() || t.path.extension()!=L".mp4")
        fail(L"录像路径无效，已取消删除");
    DeleteTarget target{t.id,t.path};
    Handle file(CreateFileW(t.path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(file.h==INVALID_HANDLE_VALUE) {
        auto err=GetLastError();
        if(err!=ERROR_FILE_NOT_FOUND && err!=ERROR_PATH_NOT_FOUND)fail(L"无法访问文件，请检查权限或关闭播放器");
        target.missing=true;
    } else target.file=recordingInfo(file);
    return target;
}

static bool matchesRecording(const BY_HANDLE_FILE_INFORMATION& a,const BY_HANDLE_FILE_INFORMATION& b) {
    return a.dwVolumeSerialNumber==b.dwVolumeSerialNumber&&a.nFileIndexHigh==b.nFileIndexHigh&&
           a.nFileIndexLow==b.nFileIndexLow&&!CompareFileTime(&a.ftCreationTime,&b.ftCreationTime)&&
           !CompareFileTime(&a.ftLastWriteTime,&b.ftLastWriteTime)&&
           a.nFileSizeHigh==b.nFileSizeHigh&&a.nFileSizeLow==b.nFileSizeLow;
}
// Explorer may fall back to a permanent deletion on volumes with no bin or
// insufficient space. Refuse such a request, including a second fallback try.
class RecycleOnly final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,IFileOperationProgressSink> {
public:
    DeleteTarget target;
    HRESULT result=E_ABORT;
    STDMETHOD(PreDeleteItem)(DWORD flags,IShellItem* item) override {
        if(!(flags&TSF_DELETE_RECYCLE_IF_POSSIBLE)||!item)return E_ABORT;
        PWSTR name=nullptr;
        if(FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&name)))return E_ABORT;
        bool same=!_wcsicmp(name,target.path.c_str());
        CoTaskMemFree(name);
        if(!same)return E_ABORT;
        Handle file(CreateFileW(target.path.c_str(),FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        if(file.h==INVALID_HANDLE_VALUE)return E_ABORT;
        try {return matchesRecording(target.file,recordingInfo(file))?S_OK:E_ABORT;}
        catch(...){return E_ABORT;}
    }
    STDMETHOD(PostDeleteItem)(DWORD,IShellItem*,HRESULT hr,IShellItem*) override {result=hr;return S_OK;}
    STDMETHOD(StartOperations)() override{return S_OK;}
    STDMETHOD(FinishOperations)(HRESULT) override{return S_OK;}
    STDMETHOD(PreRenameItem)(DWORD,IShellItem*,LPCWSTR) override{return S_OK;}
    STDMETHOD(PostRenameItem)(DWORD,IShellItem*,LPCWSTR,HRESULT,IShellItem*) override{return S_OK;}
    STDMETHOD(PreMoveItem)(DWORD,IShellItem*,IShellItem*,LPCWSTR) override{return S_OK;}
    STDMETHOD(PostMoveItem)(DWORD,IShellItem*,IShellItem*,LPCWSTR,HRESULT,IShellItem*) override{return S_OK;}
    STDMETHOD(PreCopyItem)(DWORD,IShellItem*,IShellItem*,LPCWSTR) override{return S_OK;}
    STDMETHOD(PostCopyItem)(DWORD,IShellItem*,IShellItem*,LPCWSTR,HRESULT,IShellItem*) override{return S_OK;}
    STDMETHOD(PreNewItem)(DWORD,IShellItem*,LPCWSTR) override{return S_OK;}
    STDMETHOD(PostNewItem)(DWORD,IShellItem*,LPCWSTR,LPCWSTR,DWORD,HRESULT,IShellItem*) override{return S_OK;}
    STDMETHOD(UpdateProgress)(UINT,UINT) override{return S_OK;}
    STDMETHOD(ResetTimer)() override{return S_OK;}
    STDMETHOD(PauseTimer)() override{return S_OK;}
    STDMETHOD(ResumeTimer)() override{return S_OK;}
};
static void recycle(const DeleteTarget& target) {
    ComPtr<IFileOperation> op;
    check(CoCreateInstance(CLSID_FileOperation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&op)),L"无法打开系统回收站");
    // The app already confirmed a move to the bin. Never let that confirmation
    // stand in for a permanent-delete warning if a volume cannot recycle.
    auto flags=FOFX_RECYCLEONDELETE|FOFX_ADDUNDORECORD|FOF_ALLOWUNDO|FOF_NO_CONNECTED_ELEMENTS|
        FOF_SILENT|FOF_NOERRORUI|FOFX_EARLYFAILURE|FOF_NOCONFIRMATION|FOF_WANTNUKEWARNING;
    check(op->SetOperationFlags(flags),L"无法启用回收站");
    ComPtr<IShellItem> item;
    check(SHCreateItemFromParsingName(target.path.c_str(),nullptr,IID_PPV_ARGS(&item)),L"找不到原录像");
    auto guard=Microsoft::WRL::Make<RecycleOnly>();
    if(!guard)fail(L"无法准备回收操作");
    guard->target=target;
    check(op->DeleteItem(item.Get(),guard.Get()),L"无法将文件放入回收站");
    HRESULT hr=op->PerformOperations();
    BOOL cancelled=TRUE;
    if(FAILED(hr)||FAILED(op->GetAnyOperationsAborted(&cancelled))||cancelled||FAILED(guard->result)||
       GetFileAttributesW(target.path.c_str())!=INVALID_FILE_ATTRIBUTES)
        fail(L"未能移入回收站，请检查文件占用和可用空间");
}

size_t Library::erase(const DeleteTarget& target) {
    // A new recording may have been inserted while the prompt was open.
    auto it=std::find_if(takes.begin(),takes.end(),[&](const Take& t){
        return t.id==target.id && t.path==target.path;
    });
    if(it==takes.end())fail(L"列表已更新，请重新选择录像");
    auto index=size_t(it-takes.begin());
    if(target.missing) {
        if(!prepareDelete(index).missing)fail(L"原文件已恢复，请重新确认");
        save(target.id);
    } else {
        {
            Handle file(CreateFileW(target.path.c_str(),FILE_READ_ATTRIBUTES|DELETE,FILE_SHARE_READ,
                nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
            if(file.h==INVALID_HANDLE_VALUE)fail(L"请先关闭播放器或检查文件权限");
            if(!matchesRecording(target.file,recordingInfo(file)))fail(L"文件已改变，请重新确认");
        }
        save(target.id);
        try {recycle(target);}
        catch(...) {save();throw;}
    }
    takes.erase(it);
    DeleteFileW(thumbnail(target.id).c_str());
    return index;
}

void savePixels(IWICImagingFactory* wic,const fs::path& path,int w,int h,const void* pixels,bool jpeg) {
    ComPtr<IWICStream> out;
    check(wic->CreateStream(&out),L"创建图像流失败");
    check(out->InitializeFromFilename(path.c_str(),GENERIC_WRITE),L"保存图像失败");
    ComPtr<IWICBitmapEncoder> encoder;
    check(wic->CreateEncoder(jpeg?GUID_ContainerFormatJpeg:GUID_ContainerFormatPng,nullptr,&encoder),L"创建图像编码器失败");
    check(encoder->Initialize(out.Get(),WICBitmapEncoderNoCache),L"初始化图像编码失败");
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame,nullptr),L"创建图像帧失败");
    check(frame->Initialize(nullptr),L"初始化图像失败");
    check(frame->SetSize(w,h),L"设置图像尺寸失败");
    auto format=jpeg?GUID_WICPixelFormat24bppBGR:GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&format),L"设置图像格式失败");
    ComPtr<IWICBitmap> raw;
    ComPtr<IWICFormatConverter> convert;
    check(wic->CreateBitmapFromMemory(w,h,GUID_WICPixelFormat32bppPBGRA,w*4,w*h*4,
          (BYTE*)pixels,&raw),L"创建图像缓存失败");
    check(wic->CreateFormatConverter(&convert),L"创建图像转换失败");
    check(convert->Initialize(raw.Get(),format,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom),L"转换图像失败");
    check(frame->WriteSource(convert.Get(),nullptr),L"输出图像失败");
    check(frame->Commit(),L"写入图像失败");
    check(encoder->Commit(),L"保存缩略图失败");
}
void Library::add(const Result& r,IWICImagingFactory* wic) {
    FILETIME ft{};GetSystemTimePreciseAsFileTime(&ft);
    Take t;
    t.id=(uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
    t.path=r.file; t.width=r.width; t.height=r.height; t.time=r.local;
    t.frames=r.frames;t.region=r.region;
    takes.insert(takes.begin(),t);
    save();
    if(r.thumb.size()==156*88) {
        try { savePixels(wic,thumbnail(t.id),156,88,r.thumb.data(),true); }catch(const Failure&) {}
    }
}
void validateName(const wstring& name) {
    if(name.empty() || name.size()>251 || name.find_first_of(L"\\/:*?\"<>|")!=wstring::npos ||
        name.back()==L'.' || name.back()==L' ' || name.front()==L' ' ||
        std::any_of(name.begin(),name.end(),[](wchar_t ch){return ch<32;})) fail(L"请输入有效的文件名");
    wstring prefix=name.substr(0,name.find(L'.'));
    while(!prefix.empty() && prefix.back()==L' ')prefix.pop_back();
    CharUpperBuffW(prefix.data(),DWORD(prefix.size()));
    if(prefix==L"CON"||prefix==L"NUL"||prefix==L"PRN"||prefix==L"AUX"||
       (prefix.size()==4 && (prefix.starts_with(L"COM")||prefix.starts_with(L"LPT")) && iswdigit(prefix[3])))
        fail(L"系统保留了这个文件名，请换一个");
}
void Library::rename(size_t index,const wstring& name) {
    if(index>=takes.size())return;
    auto& t=takes[index];
    if(name==t.path.stem().wstring())return;
    validateName(name);
    auto to=t.path.parent_path()/(name+L".mp4");
    if(!MoveFileExW(t.path.c_str(),to.c_str(),MOVEFILE_WRITE_THROUGH)) {
        auto e=GetLastError();
        if(e==ERROR_ALREADY_EXISTS||e==ERROR_FILE_EXISTS)fail(L"已有同名文件，请换一个");
        if(e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND)fail(L"原文件已移动或删除");
        fail(L"无法重命名，请检查文件是否正在使用");
    }
    t.path=std::move(to);
    save();
}
void Library::diagnostics(const Result& r)const {
    std::ofstream f(root/L"recordings.tsv",std::ios::app|std::ios::ate);
    f.seekp(0,std::ios::end);
    if(f.tellp()==0)f<<"started\twidth\theight\tframes\tno_new_capture\tlate_intervals\tmax_lag_ms\tstartup_ms\tfinalize_ms\taudio_packets\taudio_discontinuities\tsaved\n";
    auto name=timestamp(r.local);
    for(auto ch:name)f.put(char(ch));
    f<<'\t'<<r.width<<'\t'<<r.height<<'\t'<<r.frames<<'\t'<<r.repeats
        <<'\t'<<r.late<<'\t'<<r.maxLagMs<<'\t'<<r.firstFrameMs<<'\t'<<r.finalizeMs<<'\t'<<r.audioPackets<<'\t'
        <<r.audioGaps<<'\t'<<!r.file.empty()<<'\n';
}
}
