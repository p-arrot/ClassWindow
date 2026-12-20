#include "runtime.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <sddl.h>
#include <shlobj.h>
#include <openssl/crypto.h>
#include <atomic>
#include <fstream>
#include <iostream>
#include <map>
#include <algorithm>
#include <stdexcept>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;
using cw::json;
namespace {
constexpr wchar_t serviceName[]=L"ClassWindow";
fs::path binary, configFile;
std::atomic_bool shutdownRequested{false};
SERVICE_STATUS_HANDLE serviceHandle{};
std::map<std::string,std::string> args;

std::string utf8(const std::wstring& s) { return fs::path(s).u8string(); }
std::string option(const std::string& key, std::string def="") {
    return args.count(key) ? args.at(key) : def;
}
void ensure(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }
void checkBind(const std::string& address) {
    IN_ADDR a{};
    ensure(InetPtonA(AF_INET,address.c_str(),&a)==1, "请输入有效的内网 IPv4 地址");
    auto b=a.S_un.S_un_b;
    ensure(b.s_b1==10 || (b.s_b1==192 && b.s_b2==168) ||
           (b.s_b1==172 && b.s_b2>=16 && b.s_b2<=31) || address=="127.0.0.1",
           "只允许私有 IPv4 地址或 127.0.0.1");
}
int number(const std::string& str) {
    ensure(!str.empty() && str.size()<=5 && str.find_first_not_of("0123456789")==std::string::npos,
           "端口必须是数字");
    int p=std::stoi(str);
    ensure(p>0 && p<65536,"端口应为 1 到 65535");
    return p;
}
std::string input(const std::string& prompt,bool secret=false) {
    auto handle=GetStdHandle(STD_INPUT_HANDLE);
    DWORD saved{};
    const bool console=GetConsoleMode(handle,&saved);
    if (console) {
        std::cout << prompt << std::flush;
        if (secret) ensure(SetConsoleMode(handle,saved & ~ENABLE_ECHO_INPUT),"无法关闭回显");
        wchar_t buf[512]{}; DWORD nch=0;
        auto ok=ReadConsoleW(handle,buf,510,&nch,nullptr);
        if (secret) { SetConsoleMode(handle,saved); std::cout<<'\n'; }
        ensure(ok && nch, "取消输入");
        std::wstring line(buf,nch);
        SecureZeroMemory(buf,sizeof buf);
        while (!line.empty() && (line.back()==L'\n'||line.back()==L'\r')) line.pop_back();
        auto ret=utf8(line);
        SecureZeroMemory(line.data(),line.size()*sizeof(wchar_t));
        return ret;
    }
    std::string value;
    ensure(bool(std::getline(std::cin,value)),"需要从标准输入提供密码");
    if (!value.empty() && value.back()=='\r') value.pop_back();
    return value;
}
std::string password() {
    auto pass=input("请设置教师密码（至少 12 个字符）> ",true);
    ensure(pass.size()<=256 && fs::u8path(pass).native().size()>=12,"密码长度不符合要求");
    DWORD mode{};
    if (GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE),&mode)) {
        auto again=input("请再输入一次密码 > ",true);
        ensure(again==pass,"两次密码不一致");
        OPENSSL_cleanse(again.data(),again.size());
    }
    return pass;
}
void initDataDirectory(const fs::path& dir, bool managed) {
    if (!managed) { fs::create_directories(dir); return; }
    // The managed installation stores credentials off the web root and outside OneDrive.
    PSECURITY_DESCRIPTOR descriptor=nullptr;
    ensure(ConvertStringSecurityDescriptorToSecurityDescriptorW(
           L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;LS)",
           SDDL_REVISION_1,&descriptor,nullptr),"无法配置数据权限");
    SECURITY_ATTRIBUTES sa{sizeof(sa),descriptor,FALSE};
    BOOL ok=CreateDirectoryW(dir.c_str(),&sa);
    if (!ok && GetLastError()==ERROR_ALREADY_EXISTS) {
        auto attrs=GetFileAttributesW(dir.c_str());
        ok=!(attrs&FILE_ATTRIBUTE_REPARSE_POINT) && SetFileSecurityW(dir.c_str(),
           DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,descriptor);
    }
    LocalFree(descriptor);
    ensure(ok,"需要管理员权限建立受保护的数据目录");
}

json loadConfig() {
    std::ifstream f(configFile,std::ios::binary);
    ensure(f.good(),"配置不存在，请先执行 init 或 setup");
    json cfg=json::parse(f);
    checkBind(cfg.at("bind"));
    number(std::to_string(cfg.at("https_port").get<int>()));
    const auto dir=configFile.parent_path();
    for (auto key: {"data_dir","certificate","private_key","web_root"}) {
        auto path=fs::u8path(cfg.at(key).get<std::string>());
        cfg[key]=(path.is_absolute()?path:dir/path).lexically_normal().u8string();
    }
    return cfg;
}
void checkWeb(const json& cfg) {
    auto dir=fs::u8path(cfg.at("web_root").get<std::string>());
    ensure(fs::is_regular_file(dir/"teacher.html"),"缺少 web/teacher.html");
}
void init(bool interactive,bool managed) {
    auto dir=configFile.parent_path();
    ensure(!fs::exists(configFile),"配置已存在。重置密码用 password，重新配对用 pair");
    initDataDirectory(dir,managed);
    std::string ip=option("--ip"), port=option("--port","443"), room=option("--room","301"),
                name=option("--name","教师");
    if(interactive) {
        ip=input("本机固定内网 IPv4 地址 > ");
        auto opt=input("HTTPS 端口（回车使用 443）> "); if(!opt.empty()) port=opt;
        room=input("教室门牌号 > ");
        name=input("白板上显示的教师姓名 > ");
    }
    checkBind(ip);
    ensure(!room.empty() && room.size()<=48 && !name.empty() && name.size()<=72 &&
           room.front()!=' ' && room.back()!=' ' && name.front()!=' ' && name.back()!=' ',
           "门牌号或教师姓名不符合要求");
    json cfg={{"bind",ip},{"https_port",number(port)},{"room",room},
        {"teacher_username","teacher"},{"teacher_display_name",name},
        {"turn_enabled", !args.count("--no-turn")},{"turn_port",number(option("--turn-port","3478"))},
        {"turn_relay_port_min",50000},{"turn_relay_port_max",50049},
        {"certificate","server.pem"},{"private_key","server.pem"},{"data_dir","data"},
        {"web_root",fs::absolute(fs::u8path(option("--web-root",(binary.parent_path()/"web").u8string()))).u8string()}};
    checkWeb(cfg);
    const int relayPort=cfg.at("turn_port").get<int>();
    ensure(!cfg.at("turn_enabled").get<bool>() || relayPort<50000 || relayPort>50049,
           "TURN 端口与中转端口范围冲突");
    auto pass=password();
    auto fingerprint=cw::issue_certificate(dir,ip);
    {
        std::ofstream f(configFile,std::ios::binary);
        f.exceptions(std::ios::failbit|std::ios::badbit);
        f<<cfg.dump(2)<<"\n";
        f.close();
    }
    auto resolved=loadConfig();
    cw::set_password(resolved,pass);
    OPENSSL_cleanse(pass.data(),pass.size());
    auto code=cw::new_pair_code(resolved);
    std::cout<<"地址 https://"<<ip<<(port=="443"?"":":"+port)
             <<"\n账号 teacher\n只分发公钥证书 "<<(dir/"ClassWindow-CA.cer").u8string()
             <<"\nCA_SHA256="<<fingerprint<<"\n配对码 30 分钟内有效，仅可使用一次\nPAIR_CODE="<<code<<std::endl;
}
void status(DWORD state,DWORD error=0) {
    SERVICE_STATUS s{};
    s.dwServiceType=SERVICE_WIN32_OWN_PROCESS;
    s.dwCurrentState=state;
    if(state==SERVICE_RUNNING) s.dwControlsAccepted=SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_SHUTDOWN;
    if(state==SERVICE_START_PENDING || state==SERVICE_STOP_PENDING) { s.dwWaitHint=20000; s.dwCheckPoint=1; }
    s.dwWin32ExitCode=error;
    SetServiceStatus(serviceHandle,&s);
}
void WINAPI serviceCtrl(DWORD event) {
    if (event==SERVICE_CONTROL_STOP || event==SERVICE_CONTROL_SHUTDOWN) {
        status(SERVICE_STOP_PENDING);
        shutdownRequested=true;
    }
}
BOOL WINAPI ctrl(DWORD event) {
    if(event==CTRL_C_EVENT || event==CTRL_BREAK_EVENT) { shutdownRequested=true; return TRUE; }
    return FALSE;
}
void run(bool service) {
    auto cfg=loadConfig();
    checkWeb(cfg);
    auto relay=cw::start_relay(cfg);
    auto h=GetStdHandle(STD_INPUT_HANDLE);
    bool started=false;
    if (!service) SetConsoleCtrlHandler(ctrl,TRUE);
    cw::serve(cfg,relay.open,[&] {
        if (!started) {
            if(service) status(SERVICE_RUNNING);
            else std::cout << "READY https://" << cfg["bind"].get<std::string>() << ":" << cfg["https_port"] << std::endl;
            started=true;
        }
        if(!service && GetFileType(h)==FILE_TYPE_PIPE) {
            DWORD available=0;
            if(!PeekNamedPipe(h,nullptr,0,nullptr,&available,nullptr)) return true;
            if(available) {
                std::string line;
                if(!std::getline(std::cin,line) || line=="stop") return true;
            }
        }
        return shutdownRequested.load();
    },relay.close);
}
void WINAPI serviceMain(DWORD,wchar_t**) {
    serviceHandle=RegisterServiceCtrlHandlerW(serviceName,serviceCtrl);
    if(!serviceHandle) return;
    status(SERVICE_START_PENDING);
    try { run(true); status(SERVICE_STOPPED); }
    catch(const std::exception& e) {
        std::ofstream log(configFile.parent_path()/"startup-errors.log",std::ios::app);
        log<<e.what()<<'\n';
        status(SERVICE_STOPPED,ERROR_SERVICE_NOT_ACTIVE);
    }
}
struct ScHandle {
    SC_HANDLE h;
    ~ScHandle(){if(h) CloseServiceHandle(h);}
};
void installService() {
    checkWeb(loadConfig());
    ScHandle manager{OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT|SC_MANAGER_CREATE_SERVICE)};
    ensure(manager.h,"请以管理员身份运行");
    std::wstring cmd=L"\""+binary.wstring()+L"\" service --config \""+configFile.wstring()+L"\"";
    ScHandle svc{CreateServiceW(manager.h,serviceName,L"班级电子窗口服务",SERVICE_START|SERVICE_CHANGE_CONFIG|SERVICE_QUERY_STATUS,
        SERVICE_WIN32_OWN_PROCESS,SERVICE_AUTO_START,SERVICE_ERROR_NORMAL,cmd.c_str(),nullptr,nullptr,
        L"Tcpip\0",L"NT AUTHORITY\\LocalService",nullptr)};
    if(!svc.h && GetLastError()==ERROR_SERVICE_EXISTS) {
        svc.h=OpenServiceW(manager.h,serviceName,SERVICE_START|SERVICE_CHANGE_CONFIG|
                          SERVICE_QUERY_CONFIG|SERVICE_QUERY_STATUS);
        ensure(svc.h,"无法检查同名服务");
        DWORD needed=0;
        QueryServiceConfigW(svc.h,nullptr,0,&needed);
        ensure(needed>0,"无法读取同名服务的程序路径");
        std::vector<BYTE> buf(needed);
        auto existing=reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
        ensure(QueryServiceConfigW(svc.h,existing,static_cast<DWORD>(buf.size()),&needed) &&
               existing->lpBinaryPathName && _wcsicmp(existing->lpBinaryPathName,cmd.c_str())==0,
               "已有同名服务，程序或配置路径不一致，未修改原有服务");
        ensure(svc.h && ChangeServiceConfigW(svc.h,SERVICE_NO_CHANGE,SERVICE_AUTO_START,SERVICE_NO_CHANGE,
                cmd.c_str(),nullptr,nullptr,nullptr,L"NT AUTHORITY\\LocalService",nullptr,nullptr),
                "服务更新失败");
    }
    ensure(svc.h,"无法创建服务");
    SERVICE_DELAYED_AUTO_START_INFO delayed{TRUE};
    ensure(ChangeServiceConfig2W(svc.h,SERVICE_CONFIG_DELAYED_AUTO_START_INFO,&delayed),"无法设置延迟自启");
    SC_ACTION recover[]={{SC_ACTION_RESTART,30000},{SC_ACTION_RESTART,60000},{SC_ACTION_NONE,0}};
    SERVICE_FAILURE_ACTIONSW actions{86400,nullptr,nullptr,3,recover};
    ensure(ChangeServiceConfig2W(svc.h,SERVICE_CONFIG_FAILURE_ACTIONS,&actions),"无法设置服务失败后的重启策略");
    ensure(StartServiceW(svc.h,0,nullptr) || GetLastError()==ERROR_SERVICE_ALREADY_RUNNING,
           "服务未能启动，请检查端口、IP 和配置");
    SERVICE_STATUS state{};
    for (int i=0;i<100;++i) {
        ensure(QueryServiceStatus(svc.h,&state),"读取服务状态失败");
        if (state.dwCurrentState!=SERVICE_START_PENDING) break;
        Sleep(200);
    }
    ensure(state.dwCurrentState==SERVICE_RUNNING,"服务未就绪，请检查配置目录中的 startup-errors.log");
    std::cout<<"服务 ClassWindow 已运行。请访问 /healthz 核对状态。\n";
}
}

int wmain(int argc,wchar_t** argv) {
    DWORD mode=0;
    if(GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE),&mode)) SetConsoleOutputCP(CP_UTF8);
    auto action=argc>1?utf8(argv[1]):"help";
    int result=0;
    try {
        for(int i=2;i<argc;++i){
            auto key=utf8(argv[i]);
            if(key=="--turn" || key=="--no-turn") args[key]="1";
            else { ensure(i+1<argc,"缺少命令参数"); args[key]=utf8(argv[++i]); }
        }
        wchar_t exe[32768]{},programData[MAX_PATH]{};
        ensure(GetModuleFileNameW(nullptr,exe,32768) && SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_COMMON_APPDATA,
                     nullptr,SHGFP_TYPE_CURRENT,programData)), "Windows paths unavailable");
        binary=exe;
        auto standard=fs::path(programData)/"ClassWindow-Server"/"server.json";
        configFile=fs::absolute(fs::u8path(option("--config",standard.u8string()))).lexically_normal();
        if(action=="init" || action=="setup") {
            if(action=="init" || !fs::exists(configFile)) init(action=="setup",configFile==standard);
            if(action=="setup") installService();
        } else if(action=="service") {
            SERVICE_TABLE_ENTRYW table[]={{const_cast<wchar_t*>(serviceName),serviceMain},{nullptr,nullptr}};
            ensure(StartServiceCtrlDispatcherW(table),"Service dispatcher failed");
        } else if(action=="install") installService();
        else if(action=="run") run(false);
        else if(action=="password") {
            auto pass=password(); cw::set_password(loadConfig(),pass); OPENSSL_cleanse(pass.data(),pass.size());
            std::cout<<"密码已更改，旧教师登录已失效。\n";
        } else if(action=="pair") {
            auto code=cw::new_pair_code(loadConfig());
            std::cout<<"PAIR_CODE="<<code<<std::endl;
        } else if(action=="renew") {
            auto cfg=loadConfig();
            auto cert=fs::u8path(cfg.at("certificate").get<std::string>());
            ensure(cert==configFile.parent_path()/"server.pem" && cfg.at("certificate")==cfg.at("private_key"),
                   "使用外部证书时，请由管理员手动更新证书");
            auto fingerprint=cw::issue_certificate(configFile.parent_path(),cfg.at("bind"));
            std::cout<<"重启服务并重新部署 ClassWindow-CA.cer\nCA_SHA256="<<fingerprint<<std::endl;
        } else {
            std::cout<<"ClassWindow-Server setup | init --ip IP [--port 443 --room 301 --name NAME --no-turn]\n"
                        "                   run | install | pair | password | renew [--config PATH]\n";
            if(action!="help" && action!="--help") result=2;
        }
    } catch(const std::exception& e) {
        std::cerr<<"ClassWindow: "<<e.what()<<'\n'; result=1;
    }
    if(action=="setup" && GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE),&mode)){
        try { input("按回车关闭窗口 > "); } catch(...) {}
    }
    return result;
}
