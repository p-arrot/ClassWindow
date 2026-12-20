#include "webview.hpp"
#include "shell.hpp"
#include "settings.hpp"
#include "presentation.hpp"
#include <windowsx.h>
#include <wtsapi32.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>

namespace {
constexpr UINT kFail=WM_APP+51, kBringToFront=WM_APP+52, kQuit=WM_APP+53;
constexpr UINT kNotify=WM_APP+54, kTestReady=WM_APP+55;
constexpr UINT_PTR timerId=1;
const UINT taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");

bool paired(const json& cfg) {
    return cfg.value("authorized",false) && cfg.value("setupComplete",false)
        && !cfg.value("token","").empty() && !cfg.value("room","").empty()
        && !cfg.value("server","").empty();
}

bool desktopUnlocked() {
    HDESK input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    if (!input) return false;
    wchar_t name[256]{};
    BOOL ok=GetUserObjectInformationW(input,UOI_NAME,name,sizeof(name),nullptr);
    CloseDesktop(input);
    return ok && lstrcmpiW(name,L"Default")==0;
}

struct App {
    HINSTANCE instance;
    bool classroom;
    ShellTest* test;
    HWND main{};
    Presenter ui;
    fs::path folder;
    json config;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> page;
    wstring host, document, title;
    string active;
    bool ready=false, navigated=false, locked=false, suspended=false, closed=false;
    bool tray=false, fullscreen=false, sessionLocked=false;
    WINDOWPLACEMENT previous{};
    ULONGLONG lastAlive=0, deadline=0;
    int result=0;

    App(HINSTANCE module,bool room,ShellTest* smoke)
        : instance(module),classroom(room),test(smoke),
          folder(test?fs::path(test->privateDirectory()):profilePath(room)),
          host(room?L"room.classwindow.local":L"teacher.classwindow.local"),
          document(L"https://"+host+(room?L"/classroom.html":L"/teacher.html")),
          title(room?L"班级电子窗口 · 教室端":L"班级电子窗口 · 教师端") {
        fs::create_directories(folder);
        config=readSettings(folder,classroom);
        if(classroom && paired(config)) config["autoStart"]=!test && startupEnabled();
        locked=!test&&!desktopUnlocked();
    }

    void fail() {
        if(!closed) PostMessageW(main,kFail,0,0);
    }

    void post(const json& msg) {
        if(page && !closed && FAILED(page->PostWebMessageAsJson(wide(msg.dump()).c_str()))) fail();
    }

    void send(const char* type) {
        if(ready) post({{"type",type}});
    }

    void trayUpdate() {
        if(!classroom || test || closed) return;
        ui.autoStart=paired(config)&&config.value("autoStart",false);
        ui.room=paired(config)?wide(config.value("room","")):L"";
        if(!ui.setTray(!tray)) {
            tray=false;
            if(!IsWindowVisible(main)) ShowWindow(main,SW_SHOWNOACTIVATE);
        } else tray=true;
    }

    void save(const json& msg) {
        try {
            auto next=mergeSettings(config,msg,classroom);
            if(classroom && (locked || !paired(next))) throw std::runtime_error("pairing");
            if (!writeSettings(folder,next)) throw std::runtime_error("settings");
            bool runFailed=classroom && !test && !startup(next.at("autoStart").get<bool>());
            if(runFailed) next["autoStart"]=startupEnabled();
            config=next;
            trayUpdate();
            post({{"type","saved"},{"ok",true}});
            // Preserve the paired token even if local policy denies the Run key.
            if(runFailed) PostMessageW(main,kNotify,0,0);
        } catch(...) {
            post({{"type","saved"},{"ok",false},{"error","无法保存，请检查授权、地址和本机用户目录权限"}});
        }
    }

    void end(bool lock=false) {
        if(!active.empty()) {
            ui.ending=true;
            if(!deadline) deadline=GetTickCount64()+2000;
            InvalidateRect(ui.indicator,nullptr,FALSE);
        }
        send(lock?"lock":"hangup");
    }

    void session(bool off) {
        if (locked==off) return;
        locked=off;
        if(locked) {
            ui.online=false;
            end(true);
            trayUpdate();
        } else {
            lastAlive=GetTickCount64();
            send("unlock");
        }
    }

    void show(const json& msg) {
        const auto id=msg.value("id","");
        if(!active.empty() || !paired(config) || locked || id.empty() || id.size()>128 ||
            (!test && !desktopUnlocked())) { end(); return; }
        ui.test=msg.value("test",false);
        ui.camera=msg.value("video",false);
        ui.microphone=msg.value("audio",false);
        if(!ui.camera && !ui.microphone) { end(); return; }
        ui.name=wide(msg.value("displayName","教师"));
        if(ui.name.empty()) ui.name=L"教师";
        if(!ui.show()) { ui.hide(); end(); return; }
        active=id;
        post({{"type","shown"},{"id",id}});
    }

    void reveal() {
        if(test || closed) return;
        ShowWindow(main,IsIconic(main)?SW_RESTORE:SW_SHOW);
        SetForegroundWindow(main);
        if(controller) controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }

    void full(bool enable) {
        if(fullscreen==enable || classroom || test) return;
        fullscreen=enable;
        if(enable) {
            previous.length=sizeof(previous);
            GetWindowPlacement(main,&previous);
            MONITORINFO monitor{};
            monitor.cbSize=sizeof(monitor);
            GetMonitorInfoW(MonitorFromWindow(main,MONITOR_DEFAULTTONEAREST),&monitor);
            RECT r=monitor.rcMonitor;
            ShowWindow(main,SW_RESTORE);
            SetWindowPos(main,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_SHOWWINDOW);
        } else SetWindowPlacement(main,&previous);
    }

    void window(const string& action) {
        if(action=="close") {
            if(!classroom || !paired(config) || !tray) PostMessageW(main,kQuit,0,0);
            else ShowWindow(main,SW_HIDE);
        } else if(action=="settings") {
            reveal();
        } else if(!test && action=="minimize") {
            ShowWindow(main,SW_MINIMIZE);
        } else if(!test && action=="drag" && !fullscreen) {
            ReleaseCapture();
            PostMessageW(main,WM_NCLBUTTONDOWN,HTCAPTION,GetMessagePos());
        } else if(!test && !classroom && action=="maximize" && !fullscreen) {
            ShowWindow(main,IsZoomed(main)?SW_RESTORE:SW_MAXIMIZE);
        } else if(action=="fullscreen" || action=="restore") full(action=="fullscreen");
    }

    void onMessage(const json& msg) {
        const auto type=msg.value("type","");
        if(type=="ready" && !ready && msg.value("role","")==(classroom?"classroom":"teacher")) {
            ready=true;
            lastAlive=GetTickCount64();
            auto init=config;
            init["type"]="config";
            post(init);
            if(locked) send("lock");
            if(test) PostMessageW(main,kTestReady,0,0);
            else if(!classroom || !paired(config)) reveal();
        } else if(!ready) return;
        else if(type=="alive") lastAlive=GetTickCount64();
        else if(type=="save") save(msg);
        else if(type=="window") window(msg.value("action",""));
        else if(type=="status" && classroom) {
            ui.online=msg.value("online",false);
            trayUpdate();
        } else if(type=="show" && classroom) show(msg);
        else if(type=="hide" && classroom && !active.empty() && msg.value("id","")==active) {
            ui.hide();
            deadline=0;
            active.clear();
        }
    }

    HRESULT permission(ICoreWebView2PermissionRequestedEventArgs* arg) {
        COREWEBVIEW2_PERMISSION_KIND kind{};
        TaskString uri;
        ComPtr<ICoreWebView2PermissionRequestedEventArgs3> options;
        auto decision=COREWEBVIEW2_PERMISSION_STATE_DENY;
        if(SUCCEEDED(arg->QueryInterface(IID_PPV_ARGS(&options))) &&
           SUCCEEDED(options->put_SavesInProfile(FALSE)) &&
           !locked && !closed && ready &&
           SUCCEEDED(arg->get_Uri(&uri.value)) && (document==uri.value ||
               L"https://"+host==uri.value || L"https://"+host+L"/"==uri.value) &&
           SUCCEEDED(arg->get_PermissionKind(&kind)) && (test ? kind==COREWEBVIEW2_PERMISSION_KIND_LOOPBACK_NETWORK : desktopUnlocked())) {
            const bool mic=kind==COREWEBVIEW2_PERMISSION_KIND_MICROPHONE;
            const bool camera=kind==COREWEBVIEW2_PERMISSION_KIND_CAMERA;
            if(kind==COREWEBVIEW2_PERMISSION_KIND_LOCAL_NETWORK ||
               kind==COREWEBVIEW2_PERMISSION_KIND_LOOPBACK_NETWORK ||
               (classroom && kind==COREWEBVIEW2_PERMISSION_KIND_AUTOPLAY)) {
                decision=COREWEBVIEW2_PERMISSION_STATE_ALLOW;
            } else if(classroom && !active.empty() && !ui.ending && paired(config) && ui.visible()
                    && ((mic && ui.microphone) || (camera && ui.camera))) {
                decision=COREWEBVIEW2_PERMISSION_STATE_ALLOW;
            } else if(!classroom && mic && IsWindowVisible(main) && !IsIconic(main)) {
                decision=COREWEBVIEW2_PERMISSION_STATE_DEFAULT;
            }
        }
        return arg->put_State(decision);
    }

    void resize() {
        if(controller) {
            RECT bounds{};
            GetClientRect(main,&bounds);
            controller->put_Bounds(bounds);
        }
    }

    bool attach(ICoreWebView2Controller* value) {
        controller=value;
        if(FAILED(controller->get_CoreWebView2(&page))) return false;
        ComPtr<ICoreWebView2_3> mapping;
        ComPtr<ICoreWebView2Settings> settings;
        ComPtr<ICoreWebView2Settings4> privacy;
        if(FAILED(page.As(&mapping)) || FAILED(page->get_Settings(&settings)) ||
           FAILED(settings.As(&privacy))) return false;
        settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreHostObjectsAllowed(FALSE);
        settings->put_AreDefaultScriptDialogsEnabled(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_IsZoomControlEnabled(FALSE);
        privacy->put_AreBrowserAcceleratorKeysEnabled(FALSE);
        privacy->put_IsPasswordAutosaveEnabled(FALSE);
        privacy->put_IsGeneralAutofillEnabled(FALSE);
        const auto web=executable().parent_path()/L"web";
        if(FAILED(mapping->SetVirtualHostNameToFolderMapping(host.c_str(),web.c_str(),
                COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY))) return false;
        EventRegistrationToken event{};
        if(FAILED(page->add_NavigationStarting(callback<ICoreWebView2NavigationStartingEventHandler>(
            [this](auto*,auto* args) -> HRESULT {
                TaskString uri;
                if(navigated || FAILED(args->get_Uri(&uri.value)) || document!=uri.value)
                    return args->put_Cancel(TRUE);
                navigated=true;
                return S_OK;
            }).Get(),&event))) return false;
        if(FAILED(page->add_NavigationCompleted(callback<ICoreWebView2NavigationCompletedEventHandler>(
            [this](auto*,auto* args) -> HRESULT {
                BOOL ok=FALSE;
                args->get_IsSuccess(&ok);
                if(!ok && !ready) fail();
                return S_OK;
            }).Get(),&event))) return false;
        if(FAILED(page->add_NewWindowRequested(callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [](auto*,auto* args) { return args->put_Handled(TRUE); }).Get(),&event))) return false;
        if(FAILED(page->add_WebMessageReceived(callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [this](auto*,auto* args) -> HRESULT {
                TaskString source,message;
                if(closed || FAILED(args->get_Source(&source.value)) || document!=source.value ||
                   FAILED(args->get_WebMessageAsJson(&message.value)) || wcslen(message)>32768) return S_OK;
                try { onMessage(json::parse(utf8(message.value))); }
                catch(...) { fail(); }
                return S_OK;
            }).Get(),&event))) return false;
        if(FAILED(page->add_PermissionRequested(callback<ICoreWebView2PermissionRequestedEventHandler>(
            [this](auto*,auto* args) { return permission(args); }).Get(),&event))) return false;
        if(FAILED(page->add_ProcessFailed(callback<ICoreWebView2ProcessFailedEventHandler>(
            [this](auto*,auto*) -> HRESULT { fail(); return S_OK; }).Get(),&event))) return false;
        resize();
        return SUCCEEDED(page->Navigate(document.c_str()));
    }

    void launch() {
        ComPtr<ICoreWebView2EnvironmentOptions> options;
        auto environment=new EnvironmentOptions(classroom);
        options.Attach(environment);
        if(test) environment->switches+=test->testSwitches();
        auto resultHr=CreateCoreWebView2EnvironmentWithOptions(nullptr,(folder/L"WebView2").c_str(),
               options.Get(),callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [this](HRESULT status, ICoreWebView2Environment* env) -> HRESULT {
                if(closed) return S_OK;
                if(FAILED(status) || !env || FAILED(env->CreateCoreWebView2Controller(main,
                    callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [this](HRESULT hr,ICoreWebView2Controller* value) -> HRESULT {
                        if(!closed && (FAILED(hr) || !value || !attach(value))) fail();
                        return S_OK;
                    }).Get()))) fail();
                return S_OK;
            }).Get());
        if(FAILED(resultHr)) fail();
    }

    void menu(UINT item) {
        switch(item) {
        case TraySettings:
            reveal();
            send("settings");
            break;
        case TrayCamera: case TrayMic: case TraySpeaker:
            reveal();
            send("settings");
            post({{"type","test"},{"device",item==TrayCamera?"camera":item==TrayMic?"mic":"speaker"}});
            break;
        case TrayStartup:
            if(!test && paired(config)) {
                const auto change=!ui.autoStart;
                if(startup(change)) {
                    config["autoStart"]=change;
                    ui.autoStart=change;
                    post({{"type","startup"},{"enabled",change}});
                } else PostMessageW(main,kNotify,0,0);
            }
            break;
        case TrayReconnect: send("reconnect"); break;
        case TrayHangup: end(); break;
        case TrayExit: PostMessageW(main,kQuit,0,0); break;
        }
    }

    void tick() {
        ULONGLONG now=GetTickCount64();
        if(!test && !suspended && !sessionLocked) session(!desktopUnlocked());
        if(deadline && now>=deadline) { fail(); return; }
        if(!active.empty()) {
            if(!ui.visible()) { fail(); return; }
            SetWindowPos(ui.indicator,HWND_TOPMOST,0,0,0,0,SWP_NOACTIVATE|SWP_NOSIZE|SWP_NOMOVE);
        }
        if(!locked && (now-lastAlive>(ready?9000U:25000U))) fail();
        if(classroom && !test && !tray) trayUpdate();
    }

    void shutdown() {
        closed=true;
        KillTimer(main,timerId);
        if(!test) WTSUnRegisterSessionNotification(main);
        if(controller) controller->Close();
        page.Reset();
        controller.Reset();
        if(ui.indicator) DestroyWindow(ui.indicator);
        if(tray) ui.removeTray();
    }

    LRESULT handle(UINT m,WPARAM w,LPARAM l) {
        if(taskbarCreated && m==taskbarCreated) { tray=false; trayUpdate(); return 0; }
        switch(m) {
        case WM_SIZE:
            resize();
            if(w==SIZE_MINIMIZED) send("blur");
            return 0;
        case WM_MOVE:
            if(controller) controller->NotifyParentWindowPositionChanged();
            return 0;
        case WM_SETFOCUS:
            if(controller) controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            return 0;
        case WM_ACTIVATE:
            if(LOWORD(w)==WA_INACTIVE) send("blur");
            return 0;
        case WM_DISPLAYCHANGE:
            if(!active.empty()) ui.place();
            return 0;
        case WM_DPICHANGED: {
            auto rect=reinterpret_cast<const RECT*>(l);
            SetWindowPos(main,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,
                         SWP_NOZORDER|SWP_NOACTIVATE);
            if(!active.empty()) ui.place();
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto limits=reinterpret_cast<MINMAXINFO*>(l);
            MONITORINFO mon{};
            mon.cbSize=sizeof(mon);
            GetMonitorInfoW(MonitorFromWindow(main,MONITOR_DEFAULTTONEAREST),&mon);
            limits->ptMaxPosition={mon.rcWork.left-mon.rcMonitor.left,mon.rcWork.top-mon.rcMonitor.top};
            limits->ptMaxSize={mon.rcWork.right-mon.rcWork.left,mon.rcWork.bottom-mon.rcWork.top};
            limits->ptMinTrackSize={490,410};
            return 0;
        }
        case WM_WTSSESSION_CHANGE:
            if(w==WTS_SESSION_LOCK || w==WTS_CONSOLE_DISCONNECT || w==WTS_REMOTE_DISCONNECT) {
                sessionLocked=true;
                session(true);
            }
            if(w==WTS_SESSION_UNLOCK || w==WTS_CONSOLE_CONNECT || w==WTS_REMOTE_CONNECT) {
                sessionLocked=false;
                if(!suspended) session(!test&&!desktopUnlocked());
            }
            return 0;
        case WM_POWERBROADCAST:
            if(w==PBT_APMSUSPEND) { suspended=true; session(true); }
            if(w==PBT_APMRESUMEAUTOMATIC || w==PBT_APMRESUMESUSPEND) {
                suspended=false;
                session(sessionLocked || (!test && !desktopUnlocked()));
            }
            return TRUE;
        case WM_TIMER: if(w==timerId) tick(); return 0;
        case WM_MEASUREITEM: return ui.sizeMenu(*reinterpret_cast<MEASUREITEMSTRUCT*>(l));
        case WM_DRAWITEM: return ui.drawMenu(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
        case kBringToFront: menu(TraySettings); return 0;
        case kEndSession: end(); return 0;
        case kTray:
            if(l==WM_RBUTTONUP || l==WM_CONTEXTMENU) menu(ui.menu());
            if(l==WM_LBUTTONDBLCLK) menu(TraySettings);
            return 0;
        case kTestReady:
            if(test) test->ready(page.Get(),main);
            return 0;
        case kNotify:
            if(!test) {
                post({{"type","startup"},{"enabled",ui.autoStart}});
                MessageBoxW(main,L"设置已保存，但系统没有允许修改登录自启动项，请检查本机策略。",title.c_str(),MB_ICONWARNING);
            }
            return 0;
        case WM_CLOSE:
            if(classroom && paired(config) && tray) {
                send("cancel");
                ShowWindow(main,SW_HIDE);
                return 0;
            }
            [[fallthrough]];
        case kQuit:
            DestroyWindow(main);
            return 0;
        case kFail:
            result=2;
            DestroyWindow(main);
            return 0;
        case WM_ENDSESSION:
            if(w) DestroyWindow(main);
            return 0;
        case WM_DESTROY:
            shutdown();
            PostQuitMessage(result);
            return 0;
        }
        return DefWindowProcW(main,m,w,l);
    }

    static LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l) {
        auto self=reinterpret_cast<App*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE) {
            self=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
            self->main=hwnd;
        }
        if(self) {
            try { return self->handle(msg,w,l); }
            catch(...) { self->fail(); return 0; }
        }
        return DefWindowProcW(hwnd,msg,w,l);
    }

    int run() {
        WNDCLASSW cls{};
        cls.hInstance=instance;
        cls.lpfnWndProc=proc;
        cls.lpszClassName=classroom?L"ClassWindowRoom":L"ClassWindowTeacher";
        if(!test) {
            if(HWND current=FindWindowW(cls.lpszClassName,title.c_str())) {
                PostMessageW(current,kBringToFront,0,0);
                return 0;
            }
        }
        cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        cls.hIcon=ui.icon=LoadIconW(instance,MAKEINTRESOURCEW(1));
        cls.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
        if(!RegisterClassW(&cls)) return 1;
        RECT r{};
        SystemParametersInfoW(SPI_GETWORKAREA,0,&r,0);
        int dpi=GetDpiForSystem();
        int width=std::min<int>(r.right-r.left,MulDiv(classroom?662:1080,dpi,96));
        int height=std::min<int>(r.bottom-r.top,MulDiv(classroom?650:700,dpi,96));
        if(!CreateWindowExW(WS_EX_APPWINDOW,cls.lpszClassName,title.c_str(),
               WS_POPUP|WS_BORDER|WS_SYSMENU|WS_MINIMIZEBOX|(classroom?0:WS_MAXIMIZEBOX),
               (r.right+r.left-width)/2,(r.bottom+r.top-height)/2,width,height,
               nullptr,nullptr,instance,this)) return 1;
        ui.owner=main;
        lastAlive=GetTickCount64();
        trayUpdate();
        if(!SetTimer(main,timerId,500,nullptr) ||
           (!test && !WTSRegisterSessionNotification(main,NOTIFY_FOR_THIS_SESSION))) fail();
        else launch();
        MSG m{};
        while(GetMessageW(&m,nullptr,0,0)>0) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if(!closed) DestroyWindow(main);
        return result;
    }
};
}

int runShell(HINSTANCE instance,bool classroom,ShellTest* test) {
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    Gdiplus::GdiplusStartupInput gdi;
    ULONG_PTR token{};
    int status=1;
    if(Gdiplus::GdiplusStartup(&token,&gdi,nullptr)==Gdiplus::Ok) {
        try {
            App app(instance,classroom,test);
            status=app.run();
        } catch(...) { status=1; }
        Gdiplus::GdiplusShutdown(token);
    }
    if(status && !test) MessageBoxW(nullptr,
        L"应用未能正常运行，已停止连接。请检查 Microsoft Edge WebView2 运行时、安装目录和本机用户权限后重新启动。",
        L"班级电子窗口",MB_ICONERROR);
    CoUninitialize();
    return status;
}






