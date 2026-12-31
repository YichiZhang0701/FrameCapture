#pragma once
#include "cut.h"
#include "displays.h"
#include <optional>
#include <deque>

namespace fc::cli {
using std::string;
enum class Verb { Start, Record, Stop, Status, Displays, Trim, Help };
struct Request {
    Verb verb{};
    int monitor{},frameLimit=300*fps;
    std::optional<Bounds> region;
    std::optional<bool> audio,mic,cursor,clicks;
    fs::path folder,input;
    wstring name,id;
    ClipRange range{0,-1};
};
struct Response {
    int code{};
    string json;
};
string quote(std::wstring_view text);
string seconds(int64_t frames);
Response error(const string& code,const wstring& message,int exitCode=1,const string& extra={});
Response saved(const wstring& id,const Result& result,const wstring& problem,bool trim=false);
wstring uniqueId();
struct Reply {
    std::shared_ptr<Handle> pipe;
    void send(const Response& response)const;
};
// A command owns its response pipe only for as long as it is waiting for
// first frame, publication or the end of the cut. The app never polls it.
struct Session {
    wstring id;
    Reply ready;
    std::vector<Reply> finishing;
    std::deque<std::pair<wstring,Response>> recent;
    int limit{};
    void finish(const Response& response);
};
struct Trim {
    Reply reply;
    CutStatus status;
    Result result;
    std::jthread worker;
    ~Trim(){status.cancel=true;}
};
constexpr ULONG_PTR protocol=0x31434346; // FCC1
inline constexpr wchar_t readyProperty[]=L"FrameCapture.CLI.v1";
using Handler=std::function<void(const Request&,const Reply&)>;
LRESULT receive(const COPYDATASTRUCT& data,const Handler& dispatch);
int invoke(const wchar_t* windowClass);
}
