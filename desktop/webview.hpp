#pragma once
#include "sdk_ids.hpp"
#include <wrl/client.h>
#include <atomic>
#include <string>
#include <utility>

using Microsoft::WRL::ComPtr;

// WRL's Callback/RuntimeClass helpers are not shipped with all MinGW kits.
template<class Derived, class Interface>
class ComObject : public Interface {
    std::atomic<ULONG> references{1};
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != __uuidof(Interface)) return E_NOINTERFACE;
        *out = static_cast<Interface*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG n = --references;
        if (!n) delete static_cast<Derived*>(this);
        return n;
    }
};

template<class Interface, class Handler, class Signature = decltype(&Interface::Invoke)>
struct Callback;

template<class I, class H, typename... Args>
struct Callback<I,H,HRESULT (STDMETHODCALLTYPE I::*)(Args...)> final
    : ComObject<Callback<I,H>,I> {
    H handler;
    explicit Callback(H h): handler(std::move(h)) {}
    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override {
        try { return handler(args...); } catch (...) { return E_FAIL; }
    }
};

template<class Interface,class H>
ComPtr<Interface> callback(H handler) {
    ComPtr<Interface> out;
    out.Attach(new Callback<Interface,H>(std::move(handler)));
    return out;
}

// Keep background heartbeats active even when the classroom is in the
// notification area. This profile hosts one trusted local document only.
struct EnvironmentOptions final
    : ComObject<EnvironmentOptions,ICoreWebView2EnvironmentOptions> {
    std::wstring switches = L"--disable-background-timer-throttling --disable-renderer-backgrounding";
    std::wstring language = L"zh-CN", version = L"159.0.4402.50";
    BOOL sso = FALSE;

    explicit EnvironmentOptions(bool classroom) {
        if (classroom) switches += L" --autoplay-policy=no-user-gesture-required";
    }

    static HRESULT duplicate(const std::wstring& text, LPWSTR* value) {
        if (!value) return E_POINTER;
        *value = nullptr;
        if (text.empty()) return S_OK;
        const auto n = (text.size()+1)*sizeof(wchar_t);
        *value = static_cast<LPWSTR>(CoTaskMemAlloc(n));
        if (!*value) return E_OUTOFMEMORY;
        memcpy(*value, text.c_str(),n);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* p) override { return duplicate(switches,p); }
    HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR p) override { switches=p?p:L""; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* p) override { return duplicate(language,p); }
    HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR p) override { language=p?p:L""; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* p) override { return duplicate(version,p); }
    HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR p) override { version=p?p:L""; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* p) override {
        if (!p) return E_POINTER;
        *p=sso;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL v) override { sso=v; return S_OK; }
};

struct TaskString {
    LPWSTR value = nullptr;
    ~TaskString() { CoTaskMemFree(value); }
    operator const wchar_t*() const { return value ? value : L""; }
};


