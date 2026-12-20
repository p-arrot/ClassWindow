#include <winsock2.h>
#include "webview.hpp"
#include "shell.hpp"
#include "presentation.hpp"
#include "settings.hpp"
#include <wtsapi32.h>
#include <iostream>
#ifdef CW_FAKE_MEDIA
#include "fake_media.hpp"
#endif

// Exercise an actual hidden WebView2 with an ephemeral profile. No server
// credentials or registry writes. Normal smoke tests do not request devices.
// The separate CW_FAKE_MEDIA target requires verified synthetic inputs.
namespace {
struct Smoke final : ShellTest {
    fs::path dir;
    bool classroom=false, saved=false, loopback=false, complete=false;
    int pulses=0;
    SOCKET listener=INVALID_SOCKET;
    HWND hwnd{};
    HANDLE browser=nullptr;
    ULONGLONG start=0;
    static inline Smoke* current=nullptr;

    explicit Smoke(bool room) : classroom(room) {
        current=this;
        dir=fs::temp_directory_path()/(L"ClassWindow-smoke-"+std::to_wstring(GetCurrentProcessId())+
            L"-"+std::to_wstring(GetTickCount64()));
        if (!fs::create_directory(dir)) throw std::runtime_error("test profile");
    }

    ~Smoke() override {
        current=nullptr;
        if(listener!=INVALID_SOCKET) closesocket(listener);
        if(browser) {
            WaitForSingleObject(browser,6500);
            CloseHandle(browser);
        }
        std::error_code error;
        for(int i=0;i<50;++i) {
            fs::remove_all(dir,error);
            if(!error) return;
            Sleep(100);
        }
        std::cerr<<"Could not remove the disposable WebView2 test directory\n";
    }

#ifdef CW_FAKE_MEDIA
    std::wstring testSwitches() override {
        return L" --use-fake-device-for-media-stream --mute-audio";
    }
#endif
    std::wstring privateDirectory() override { return dir.wstring(); }

    void poll() {
        if(listener!=INVALID_SOCKET) {
            SOCKET connection=accept(listener,nullptr,nullptr);
            if(connection!=INVALID_SOCKET) {
                // The test requests one fixed loopback path. No filesystem
                // routes or forwarding are exposed by this fixture.
                const char reply[]="HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
                    "Content-Length: 2\r\nAccess-Control-Allow-Origin: *\r\n"
                    "Access-Control-Allow-Private-Network: true\r\nConnection: close\r\n\r\nok";
                char input[4096]{};
                u_long blocking=0;
                ioctlsocket(connection,FIONBIO,&blocking);
                DWORD timeout=250;
                setsockopt(connection,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
                if(recv(connection,input,sizeof(input)-1,0)>0 &&
                   (strncmp(input,"GET /probe ",11)==0 || strncmp(input,"OPTIONS /probe ",15)==0))
                    send(connection,reply,sizeof(reply)-1,0);
                shutdown(connection,SD_SEND);
                closesocket(connection);
            }
        }
        if((loopback && saved && pulses>=3) || GetTickCount64()-start>13000) {
            complete=loopback && saved && pulses>=3 && !IsWindowVisible(hwnd);
            KillTimer(hwnd,5);
            PostMessageW(hwnd,WM_CLOSE,0,0);
        }
    }

    void ready(ICoreWebView2* page, HWND main) override {
        hwnd=main;
        UINT32 pid{};
        if(SUCCEEDED(page->get_BrowserProcessId(&pid))) browser=OpenProcess(SYNCHRONIZE,FALSE,pid);
        start=GetTickCount64();
        listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        sockaddr_in local{};
        local.sin_family=AF_INET;
        local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        int length=sizeof(local);
        u_long nonblocking=1;
        if(listener==INVALID_SOCKET || bind(listener,reinterpret_cast<sockaddr*>(&local),length) ||
           getsockname(listener,reinterpret_cast<sockaddr*>(&local),&length) ||
           listen(listener,4) || ioctlsocket(listener,FIONBIO,&nonblocking))
           throw std::runtime_error("loopback");
        SetTimer(hwnd,5,75,[](HWND,UINT,UINT_PTR,DWORD) { if(current) current->poll(); });
        EventRegistrationToken event{};
        page->add_WebMessageReceived(callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [this](auto*,auto* args)->HRESULT {
                TaskString message;
                if(FAILED(args->get_WebMessageAsJson(&message.value))) return E_FAIL;
                auto msg=json::parse(utf8(message.value));
                auto type=msg.value("type","");
                if(type=="alive") ++pulses;
                if(type=="test-loopback") loopback=true;
#ifdef CW_FAKE_MEDIA
                if(type=="test-skip") fake::skip(hwnd,"expected synthetic devices absent");
#endif
                if(type=="test-saved") saved=true;
                if(type=="test-lock") PostMessageW(hwnd,WM_WTSSESSION_CHANGE,WTS_SESSION_LOCK,0);
                if(type=="test-unlock") PostMessageW(hwnd,WM_WTSSESSION_CHANGE,WTS_SESSION_UNLOCK,0);
                if(type=="test-error") std::cerr<<"JS fixture: "<<msg.value("error","")<<"\n";
                return S_OK;
            }).Get(),&event);
#ifdef CW_FAKE_MEDIA
        loopback=true; // NativeClassroom already covers the cross-origin request.
        fake::begin(page,main);
#else
        auto script=LR"JS((()=>{
            const post = (type, fields={})=>chrome.webview.postMessage({...fields,type});
            const room = location.hostname === 'room.classwindow.local';
            const form=document.getElementById(room?'pairForm':'loginPage');
            if(!form || form.hidden || !document.body.classList.contains('desktop')) {
              post('test-error',{error:'startup form'});
              return;
            }
            chrome.webview.addEventListener('message', ({data:m})=>{
                if (m.type==='saved' && m.ok) {
                    if(room) post('show',{id:'smoke',audio:true,video:true,test:true,displayName:'测试'});
                    else post('test-lock');
                }
                if (m.type==='shown' && m.id==='smoke') post('test-lock');
                if (m.type==='lock') {
                    if(room) post('hide',{id:'smoke'});
                    post('test-unlock');
                }
                if (m.type==='unlock') post('test-saved');
            });
            post('save',{server:'https://127.0.0.1:9443',room:'测试班',
                token:'ephemeral-token-only',remember:true,password:'UNSAVED',pairCode:'UNSAVED',
                authorized:room,setupComplete:room,autoStart:false});
            fetch('http://127.0.0.1:)JS"+std::to_wstring(ntohs(local.sin_port))+LR"JS(/probe')
              .then(r=>r.text())
              .then(t=>{if(t==='ok')post('test-loopback')})
              .catch(e=>post('test-error',{error:e.message}));
        })())JS";
        if(FAILED(page->ExecuteScript(script.c_str(),nullptr))) throw std::runtime_error("execute");
#endif
    }

    bool verified() {
        if(!complete) {
            std::cerr<<"pulses="<<pulses<<" loopback="<<loopback<<" saved="<<saved<<"\n";
            return false;
        }
        auto cfg=readSettings(dir,classroom);
        if(cfg.value("token","")!="ephemeral-token-only" || cfg.value("room","")!="测试班" ||
           cfg.contains("password") || cfg.contains("pairCode") ||
           !readSettings(dir,!classroom).value("token","").empty()) return false;
        std::ifstream file(dir/L"settings.bin",std::ios::binary);
        string data(std::istreambuf_iterator<char>(file),{});
        if(data.empty() || data.find("ephemeral-token-only")!=string::npos) return false;
        try {
            mergeSettings(cfg,{{"server","https://127.0.0.2"}},classroom);
            return false;
        } catch(const std::runtime_error&) {}
        return true;
    }
};
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR args,int) {
    WSADATA wsa{};
    if(WSAStartup(MAKEWORD(2,2),&wsa)) return 1;
    int code=1;
    try {
#ifdef CW_FAKE_MEDIA
        if(wstring(args)!=L"Classroom") return 77;
#endif
        Smoke test(wstring(args)==L"Classroom");
        code=runShell(instance,test.classroom,&test);
#ifdef CW_FAKE_MEDIA
        if(fake::skipped) code=77;
        else
#endif
        if(!test.verified() && !code) code=3;
    } catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; }
    WSACleanup();
    return code;
}






