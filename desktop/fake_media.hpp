#pragma once
#include <wbemidl.h>
#include <shellapi.h>
// Included only by the optional test target. The app never receives these
// switches or privileges. Browser permission changes affect only a new,
// temporary test profile, after checking the browser's actual command line.
#ifdef __MINGW32__
__CRT_UUID_DECL(ICoreWebView2CallDevToolsProtocolMethodCompletedHandler,0x5c4889f0,0x5ef6,0x4c5a,0x95,0x2c,0xd8,0xf1,0xb9,0x2d,0x05,0x74)
#endif
namespace fake {
using Completed=ICoreWebView2CallDevToolsProtocolMethodCompletedHandler;
inline bool skipped=false;
inline void skip(HWND hwnd, const char* reason) {
    std::cerr<<"No capture attempted: "<<reason<<"\n";
    skipped=true;
    PostMessageW(hwnd,WM_CLOSE,0,0);
}

inline constexpr auto testScript=LR"JS((async()=>{
    const post=(type,fields={})=>chrome.webview.postMessage({...fields,type});
    try {
        const devices=await navigator.mediaDevices.enumerateDevices();
        const fakeCam=devices.find(d=>d.kind==='videoinput' && d.label==='fake_device_0');
        const fakeMic=devices.find(d=>d.kind==='audioinput' && d.label==='Fake Audio Input 1');
        if(!fakeCam || !fakeMic || !fakeCam.deviceId || !fakeMic.deviceId ||
            devices.some(d=> d.kind==='videoinput' && !/^fake_device_\d+$/.test(d.label) ||
                             d.kind==='audioinput' && !/^Fake (Default |Communications )?Audio Input( \d+)?$/.test(d.label))) {
            post('test-skip'); return;
        }
        // Only exact, freshly enumerated synthetic IDs are acceptable.
        // No fallback to the default physical camera or microphone.
        let stream;
        chrome.webview.addEventListener('message', async ({data:m})=>{
            if(m.type==='saved' && m.ok) post('show',{id:'simulator',test:true,audio:true,video:true});
            if(m.type==='shown' && m.id==='simulator') {
                try {
                    stream=await navigator.mediaDevices.getUserMedia({
                        video:{deviceId:{exact:fakeCam.deviceId}},
                        audio:{deviceId:{exact:fakeMic.deviceId}}
                    });
                    if(stream.getTracks().length!==2 || stream.getTracks().some(t=>t.readyState!=='live'))
                        throw new Error('track state');
                    post('test-lock');
                } catch(e) {
                    stream?.getTracks().forEach(t=>t.stop());
                    post('test-error',{error:e.name});
                }
            }
            if (m.type==='lock' && stream) {
                stream.getTracks().forEach(t=>t.stop());
                if(stream.getTracks().every(t=>t.readyState==='ended')) {
                    post('hide',{id:'simulator'});
                    post('test-unlock');
                }
            }
            if(m.type==='unlock') post('test-saved');
        });
        post('save',{server:'https://127.0.0.1:9443',room:'测试班',token:'ephemeral-token-only',
             authorized:true,setupComplete:true,autoStart:false});
    } catch(e) { post('test-error',{error:e.name}); }
})())JS";


inline bool fakeProcess(ICoreWebView2* page) {
    UINT32 id=0;
    if(FAILED(page->get_BrowserProcessId(&id)) || !id) return false;
    ComPtr<IWbemLocator> locator;
    ComPtr<IWbemServices> service;
    ComPtr<IEnumWbemClassObject> objects;
    ComPtr<IWbemClassObject> process;
    if(FAILED(CoCreateInstance(CLSID_WbemLocator,nullptr,CLSCTX_INPROC_SERVER,
                               IID_IWbemLocator,reinterpret_cast<void**>(locator.GetAddressOf())))) return false;
    BSTR ns=SysAllocString(L"ROOT\\CIMV2");
    HRESULT hr=locator->ConnectServer(ns,nullptr,nullptr,nullptr,0,nullptr,nullptr,&service);
    SysFreeString(ns);
    if(FAILED(hr)) return false;
    hr=CoSetProxyBlanket(service.Get(),RPC_C_AUTHN_WINNT,RPC_C_AUTHZ_NONE,nullptr,
                         RPC_C_AUTHN_LEVEL_CALL,RPC_C_IMP_LEVEL_IMPERSONATE,nullptr,EOAC_NONE);
    if(FAILED(hr)) return false;
    BSTR kind=SysAllocString(L"WQL");
    auto query=L"SELECT CommandLine FROM Win32_Process WHERE ProcessId="+std::to_wstring(id);
    BSTR statement=SysAllocString(query.c_str());
    hr=service->ExecQuery(kind,statement,WBEM_FLAG_FORWARD_ONLY,nullptr,&objects);
    SysFreeString(kind);
    SysFreeString(statement);
    ULONG count=0;
    if(FAILED(hr) || FAILED(objects->Next(2000,1,&process,&count)) || count!=1) return false;
    VARIANT value;
    VariantInit(&value);
    if(FAILED(process->Get(L"CommandLine",0,&value,nullptr,nullptr)) || value.vt!=VT_BSTR) {
        VariantClear(&value);
        return false;
    }
    int n=0;
    auto args=CommandLineToArgvW(value.bstrVal,&n);
    VariantClear(&value);
    if(!args) return false;
    bool fake=false, silent=false;
    for(int i=1;i<n;++i) {
        wstring arg(args[i]);
        if(arg==L"--use-fake-device-for-media-stream") fake=true;
        else if(arg==L"--mute-audio") silent=true;
        else if(arg.rfind(L"--use-fake-",0)==0 || arg.rfind(L"--use-file-for-fake",0)==0) {
            LocalFree(args);
            return false;
        }
    }
    LocalFree(args);
    return fake && silent;
}

inline void begin(ICoreWebView2* page,HWND main) {
    if(IsWindowVisible(main)) return skip(main,"window visible");
    if(!fakeProcess(page)) return skip(main,"simulation switches unconfirmed");
    auto hr=page->CallDevToolsProtocolMethod(L"Browser.grantPermissions",
        LR"({"origin":"https://room.classwindow.local","permissions":["audioCapture","videoCapture"]})",
        callback<Completed>([page,main](HRESULT result,LPCWSTR)->HRESULT {
            if(FAILED(result)) { skip(main,"synthetic profile unsupported"); return S_OK; }
            return page->ExecuteScript(testScript,nullptr);
        }).Get());
    if(FAILED(hr)) skip(main,"synthetic runtime not available");
}
}


