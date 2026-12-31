#include "cli.h"
#include <shellapi.h>
#include <set>
#include <string_view>
#include <utility>

namespace fc::cli {
using std::to_string;

// ASCII with JSON Unicode escapes also works in legacy Windows shells that
// decode stdout with an OEM code page. Surrogate pairs stay paired.
string quote(std::wstring_view text) {
    constexpr char digit[]="0123456789abcdef";
    string out="\"";
    for(wchar_t c:text) {
        if(c==L'"'||c==L'\\')out+='\\';
        if(c>=32&&c<127)out+=char(c);
        else {
            out+="\\u";
            for(int shift:{12,8,4,0})out+=digit[(c>>shift)&15];
        }
    }
    return out+'"';
}
string seconds(int64_t frames) {
    auto ms=(frames*1000+fps/2)/fps;
    return to_string(ms/1000)+"."+to_string(1000+ms%1000).substr(1);
}
Response error(const string& code,const wstring& message,int exitCode,const string& extra) {
    return {exitCode,"{\"success\":false,\"error\":\""+code+"\",\"message\":"+quote(message)+extra+"}"};
}
Response saved(const wstring& id,const Result& r,const wstring& problem,bool trim) {
    string fields=trim?"":",\"id\":"+quote(id)+",\"source\":\"cli\"";
    if(!r.file.empty()) {
        fields+=",\"file\":"+quote(r.file.native())+",\"width\":"+to_string(r.width)+
            ",\"height\":"+to_string(r.height)+",\"fps\":"+to_string(fps)+
            ",\"frames\":"+to_string(r.frames)+",\"duration\":"+seconds(r.frames);
        if(!trim)fields+=",\"repeated_frames\":"+to_string(r.repeats)+
            ",\"limit_reached\":"+(r.limitReached?"true":"false");
    }
    if(!problem.empty()||r.file.empty())
        return error(trim?"TRIM_FAILED":"RECORDING_FAILED",problem.empty()?L"录制已取消":problem,1,fields);
    return {0,"{\"success\":true,\"state\":\"saved\""+fields+"}"};
}
wstring uniqueId() {
    GUID guid{};
    check(CoCreateGuid(&guid),L"无法分配命令标识");
    wchar_t text[40]{};
    StringFromGUID2(guid,text,40);
    return wstring(text+1,36);
}
void Session::finish(const Response& response) {
    if(ready.pipe)ready.send(response.code?response:error("INTERRUPTED",L"录制已结束",3,",\"id\":"+quote(id)));
    for(const auto& reply:finishing)reply.send(response);
    recent.emplace_front(id,response);
    if(recent.size()>64)recent.pop_back();
    ready={};finishing.clear();id.clear();limit=0;
}

namespace {
constexpr auto usage=R"json({"success":true,"commands":["displays","status","start [options]","record --duration SECONDS [options]","stop --id ID","trim FILE (--from SEC --to SEC | --from-frame N --to-frame N)"],"options":["--monitor ID","--region X Y W H","--output DIR","--name STEM","--audio on|off","--mic on|off","--cursor on|off","--clicks on|off","--max-duration SECONDS"],"default_max_seconds":300,"fps":60,"end_exclusive":true})json";
[[noreturn]] void invalid(const wstring& why) {throw error("INVALID_ARGUMENT",why,2);}
int integer(const wstring& text) {
    if(text.empty())invalid(L"缺少非负整数");
    int n=0;
    for(auto c:text) {
        if(c<L'0'||c>L'9'||n>(INT_MAX-(c-L'0'))/10)invalid(L"无效的非负整数 "+text);
        n=n*10+c-L'0';
    }
    return n;
}
int frames(const wstring& text) {
    const auto point=text.find(L'.');
    const int whole=integer(text.substr(0,point));
    int64_t num=0,den=1;
    if(point!=wstring::npos) {
        const auto fraction=text.substr(point+1);
        if(fraction.size()>9)invalid(L"秒数最多保留九位小数");
        num=integer(fraction);
        for(size_t i=0;i<fraction.size();++i)den*=10;
    }
    const int64_t count=int64_t(whole)*fps+(num*fps+den/2)/den;
    if(count>=INT_MAX)invalid(L"时长过大");
    return int(count);
}
fs::path pathAt(const wstring& text,const fs::path& cwd) {
    fs::path p=text;
    if(text.empty()||text.find_first_of(L"\r\n\t")!=wstring::npos||
       (!p.is_absolute()&&(p.has_root_directory()||p.has_root_name())))
        invalid(L"请使用绝对路径或相对于当前目录的路径");
    return (cwd/p).lexically_normal();
}
Request parse(const wchar_t* command,const fs::path& cwd) {
    int argc{};
    auto argv=CommandLineToArgvW(command,&argc);
    if(!argv)invalid(L"无法解析命令行");
    struct Free {LPWSTR* p;~Free(){LocalFree(p);}} freeArgs{argv};
    if(argc<2)invalid(L"缺少命令，请使用 --help");
    const wstring verb=argv[1];
    Request r;
    if(verb==L"start")r.verb=Verb::Start;
    else if(verb==L"record")r.verb=Verb::Record;
    else if(verb==L"stop")r.verb=Verb::Stop;
    else if(verb==L"status")r.verb=Verb::Status;
    else if(verb==L"displays")r.verb=Verb::Displays;
    else if(verb==L"trim")r.verb=Verb::Trim;
    else if(verb==L"--help"||verb==L"help"||verb==L"-h")r.verb=Verb::Help;
    else invalid(L"未知命令 "+verb+L"，请使用 --help");
    int i=2;
    auto value=[&]() -> wstring {
        if(i>=argc||!argv[i][0]||std::wstring_view(argv[i]).starts_with(L"--"))invalid(L"缺少参数值");
        return argv[i++];
    };
    auto flag=[&]() {
        auto s=value();
        if(s==L"on"||s==L"true"||s==L"1")return true;
        if(s==L"off"||s==L"false"||s==L"0")return false;
        invalid(L"开关值请用 on 或 off");
    };
    if(r.verb==Verb::Trim) {
        r.input=pathAt(value(),cwd);
        if(_wcsicmp(r.input.extension().c_str(),L".mp4"))invalid(L"请选择 FrameCapture 的 MP4 录像");
    }
    std::set<wstring> seen;
    bool timeRange=false,frameRange=false;
    int duration=0;
    while(i<argc) {
        const wstring key=argv[i++];
        if(!seen.insert(key).second)invalid(L"重复参数 "+key);
        if(key==L"--json")continue;
        if(r.verb==Verb::Stop&&key==L"--id")r.id=value();
        else if(r.verb==Verb::Trim) {
            if(key==L"--from"||key==L"--to") {
                timeRange=true;
                (key==L"--from"?r.range.first:r.range.end)=frames(value());
            } else if(key==L"--from-frame"||key==L"--to-frame") {
                frameRange=true;
                (key==L"--from-frame"?r.range.first:r.range.end)=integer(value());
            } else invalid(L"裁切参数无效 "+key);
        } else if(r.verb==Verb::Start||r.verb==Verb::Record) {
            if(key==L"--monitor") {
                r.monitor=integer(value());
                if(!r.monitor)invalid(L"显示器编号从 1 开始");
            } else if(key==L"--region") {
                Bounds b{integer(value()),integer(value()),integer(value()),integer(value())};
                if(!b.usable(INT_MAX,INT_MAX)||b.w>maxEdge||b.h>maxEdge)invalid(L"选区至少 146 × 50，宽高均为偶数且不超过 4096");
                r.region=b;
            } else if(key==L"--output")r.folder=pathAt(value(),cwd);
            else if(key==L"--name") {
                r.name=value();
                if(!_wcsicmp(fs::path(r.name).extension().c_str(),L".mp4"))r.name.resize(r.name.size()-4);
                try {validateName(r.name);}catch(const Failure& e){invalid(e.message);}
            } else if(key==L"--audio")r.audio=flag();
            else if(key==L"--mic")r.mic=flag();
            else if(key==L"--cursor")r.cursor=flag();
            else if(key==L"--clicks")r.clicks=flag();
            else if(key==L"--max-duration") {
                r.frameLimit=frames(value());
                if(!r.frameLimit)invalid(L"最长时间至少为一帧");
            } else if(key==L"--duration"&&r.verb==Verb::Record)duration=frames(value());
            else invalid(L"录制参数无效 "+key);
        } else invalid(L"参数无效 "+key);
    }
    if(r.verb==Verb::Stop&&r.id.empty())invalid(L"停止录制需要 start 返回的 --id");
    if(r.verb==Verb::Record) {
        if(!duration)invalid(L"record 需要 --duration 秒数，至少为一帧");
        if(duration>r.frameLimit)invalid(L"录制时长超过安全上限，请显式提高 --max-duration");
        r.frameLimit=duration;
    }
    if(r.verb==Verb::Trim&&(timeRange==frameRange||(r.range.end>=0&&r.range.end<=r.range.first)))
        invalid(L"请指定递增的秒数或帧区间，两种单位不能混用");
    return r;
}
Response displays() {
    string s="[";
    for(auto& d:connectedDisplays()) {
        if(s.size()>1)s+=",";
        const auto b=d.bounds;
        s+="{\"id\":"+to_string(d.number)+",\"name\":"+quote(d.name.empty()?d.label():d.name)+
           ",\"primary\":"+(d.primary?"true":"false")+",\"x\":"+to_string(b.x)+",\"y\":"+to_string(b.y)+
           ",\"width\":"+to_string(b.w)+",\"height\":"+to_string(b.h)+"}";
    }
    return {0,s+"]"};
}

// WM_COPYDATA supplies one bounded, synchronous request on the existing UI
// thread. Only the requesting process creates a pipe, for one deferred reply.
// No idle server thread, console host, network listener or polling timer.
constexpr DWORD capacity=64*1024;
wstring pipeName(const wstring& nonce) {return L"\\\\.\\pipe\\FrameCapture-v1-"+nonce;}
bool sameLogin(DWORD pid) {
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
    auto auth=[](HANDLE p,TOKEN_STATISTICS& stats) {
        HANDLE raw{};
        if(!OpenProcessToken(p,TOKEN_QUERY,&raw))return false;
        Handle token(raw);
        DWORD bytes{};
        return !!GetTokenInformation(token,TokenStatistics,&stats,sizeof(stats),&bytes);
    };
    TOKEN_STATISTICS a{},b{};
    DWORD mine{},peer{};
    return process.h&&ProcessIdToSessionId(pid,&peer)&&ProcessIdToSessionId(GetCurrentProcessId(),&mine)&&
        mine==peer&&auth(GetCurrentProcess(),a)&&auth(process,b)&&
        a.AuthenticationId.LowPart==b.AuthenticationId.LowPart&&a.AuthenticationId.HighPart==b.AuthenticationId.HighPart;
}
void waitIo(HANDLE pipe,OVERLAPPED& io,DWORD timeout,DWORD& bytes) {
    if(WaitForSingleObject(io.hEvent,timeout)!=WAIT_OBJECT_0) {
        CancelIoEx(pipe,&io);
        GetOverlappedResult(pipe,&io,&bytes,TRUE);
        throw error("TIMEOUT",L"等待录屏程序超时，请用 status 检查当前任务",4);
    }
    if(!GetOverlappedResult(pipe,&io,&bytes,FALSE))
        throw error("DISCONNECTED",L"录屏进程已断开，请检查任务状态",4);
}
HWND launch(const wchar_t* windowClass) {
    wchar_t file[32768]{};
    must(GetModuleFileNameW(nullptr,file,_countof(file))!=0,L"无法定位程序");
    wstring command=L"\""+wstring(file)+L"\" --tray";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION pi{};
    // The tray process may outlive the caller's temporary working directory.
    const auto directory=fs::path(file).parent_path();
    must(CreateProcessW(file,command.data(),nullptr,nullptr,FALSE,0,nullptr,directory.c_str(),&startup,&pi),L"无法启动托盘程序");
    Handle thread(pi.hThread),process(pi.hProcess);
    const auto deadline=now()+10*second;
    do {
        if(auto target=FindWindowW(windowClass,nullptr);target&&GetPropW(target,readyProperty))return target;
        if(WaitForSingleObject(process,20)==WAIT_OBJECT_0) {
            DWORD code{};
            if(GetExitCodeProcess(process,&code)&&code)break;
            // A simultaneous invocation won the single-instance race.
            Sleep(20);
        }
    } while(now()<deadline);
    throw error("STARTUP_FAILED",L"未能启动后台录屏程序",4);
}
Response forward(const wchar_t* windowClass,const Request& request,const wstring& cwd) {
    HWND target=FindWindowW(windowClass,nullptr);
    if(!target) {
        if(request.verb==Verb::Status)return {0,R"({"success":true,"state":"idle","running":false})"};
        if(request.verb==Verb::Stop)return error("UNKNOWN_ID",L"当前没有录制任务",3);
        target=launch(windowClass);
    }
    DWORD owner{};
    if(!GetWindowThreadProcessId(target,&owner)||!sameLogin(owner))
        return error("UNAVAILABLE",L"当前登录会话无法控制该实例",4);
    if(!GetPropW(target,readyProperty)) {
        // A second CLI may see the host between CreateWindow and tray setup.
        for(int i=0;i<25&&IsWindow(target)&&!GetPropW(target,readyProperty);++i)Sleep(20);
        if(!GetPropW(target,readyProperty))
            return error("INSTANCE_NOT_READY",L"当前实例尚未就绪或版本过旧，请稍后重试。旧版请先从托盘退出",4);
    }
    wstring payload=uniqueId();
    Handle pipe(CreateNamedPipeW(pipeName(payload).c_str(),PIPE_ACCESS_INBOUND|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_REJECT_REMOTE_CLIENTS,1,0,capacity,0,nullptr));
    must(pipe.h!=INVALID_HANDLE_VALUE,L"无法创建命令回传通道");
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    must(event.h!=nullptr,L"无法创建命令事件");
    payload+=L'\0';payload+=cwd;payload+=L'\0';payload+=GetCommandLineW();
    COPYDATASTRUCT data{protocol,DWORD((payload.size()+1)*sizeof(wchar_t)),payload.data()};
    OVERLAPPED io{};io.hEvent=event;
    if(ConnectNamedPipe(pipe,&io)||GetLastError()!=ERROR_IO_PENDING)
        return error("UNAVAILABLE",L"无法等待回传通道",4);
    DWORD_PTR ack{};
    DWORD bytes{};
    if(!SendMessageTimeoutW(target,WM_COPYDATA,0,LPARAM(&data),SMTO_ABORTIFHUNG|SMTO_BLOCK,10000,&ack)||ack!=protocol) {
        CancelIoEx(pipe,&io);
        GetOverlappedResult(pipe,&io,&bytes,TRUE);
        return error("UNAVAILABLE",L"录屏程序未响应，请用 status 检查当前任务",4);
    }
    waitIo(pipe,io,5000,bytes);
    ResetEvent(event);
    io={};io.hEvent=event;
    std::vector<char> output(capacity);
    if(!ReadFile(pipe,output.data(),capacity,&bytes,&io)) {
        if(GetLastError()!=ERROR_IO_PENDING)return error("DISCONNECTED",L"录屏进程未返回结果",4);
        // Timed recording and exporting can intentionally outlive a short CLI
        // timeout. A process exit closes the writer and wakes the caller.
        const bool longJob=request.verb==Verb::Record||request.verb==Verb::Trim;
        waitIo(pipe,io,longJob?INFINITE:60000,bytes);
    }
    if(bytes<3)return error("DISCONNECTED",L"命令结果不完整",4);
    return {int(output[0]),string(output.data()+1,bytes-1)};
}
Response execute(const wchar_t* windowClass) {
    const auto cwd=fs::current_path();
    auto request=parse(GetCommandLineW(),cwd);
    if(request.verb==Verb::Help)return {0,usage};
    if(request.verb==Verb::Displays)return displays();
    return forward(windowClass,request,cwd.native());
}
} // namespace

void Reply::send(const Response& response)const {
    if(!pipe||!pipe->h)return;
    string message(1,char(response.code));
    message+=response.json;
    if(message.size()>capacity)message="\x01{\"success\":false,\"error\":\"RESPONSE_TOO_LARGE\"}";
    DWORD written{};
    // One message, smaller than the reserved buffer, written in NOWAIT mode.
    WriteFile(pipe->h,message.data(),DWORD(message.size()),&written,nullptr);
    CloseHandle(std::exchange(pipe->h,nullptr));
}
LRESULT receive(const COPYDATASTRUCT& data,const Handler& dispatch) {
    if(data.dwData!=protocol||!data.lpData||data.cbData%2||data.cbData<80||data.cbData>140000)return 0;
    const std::wstring_view fields(static_cast<const wchar_t*>(data.lpData),data.cbData/sizeof(wchar_t));
    const auto end=fields.find(L'\0',37);
    if(fields[36]||fields.back()||end==fields.npos||end+2>=fields.size()||
       fields.find(L'\0',end+1)!=fields.size()-1||
       fields.substr(0,36).find_first_not_of(L"0123456789ABCDEFabcdef-")!=fields.npos)return 0;
    const auto name=pipeName(wstring(fields.substr(0,36)));
    auto h=CreateFileW(name.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
    if(h==INVALID_HANDLE_VALUE)return 0;
    Reply reply{std::make_shared<Handle>(h)};
    DWORD pid{},mode=PIPE_NOWAIT;
    if(!GetNamedPipeServerProcessId(h,&pid)||!sameLogin(pid)||!SetNamedPipeHandleState(h,&mode,nullptr,nullptr))return 0;
    try {
        const fs::path cwd=fields.data()+37;
        if(!cwd.is_absolute())invalid(L"无效的工作目录");
        dispatch(parse(fields.data()+end+1,cwd),reply);
    } catch(const Response& response) {reply.send(response);}
    catch(const Failure& e){reply.send(error("FAILED",e.message));}
    catch(...){reply.send(error("FAILED",L"命令执行失败"));}
    return protocol;
}

int invoke(const wchar_t* windowClass) {
    Response result;
    try {result=execute(windowClass);}
    catch(const Response& e){result=e;}
    catch(const Failure& e){result=error("FAILED",e.message);}
    catch(...){result=error("FAILED",L"无法执行命令");}
    auto output=GetStdHandle(STD_OUTPUT_HANDLE);
    if(!output||output==INVALID_HANDLE_VALUE||GetFileType(output)==FILE_TYPE_UNKNOWN) {
        if(AttachConsole(ATTACH_PARENT_PROCESS))output=GetStdHandle(STD_OUTPUT_HANDLE);
    }
    result.json+='\n';
    DWORD written{};
    WriteFile(output,result.json.data(),DWORD(result.json.size()),&written,nullptr);
    return result.code;
}
}
