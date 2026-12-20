#pragma once
#include <windows.h>
#include <string>
#include <WebView2.h>

// A smoke-test executable can exercise the real Windows message pump with
// an isolated profile. Synthetic device tests use a separate executable.
struct ShellTest {
    virtual std::wstring privateDirectory() = 0;
    virtual void ready(ICoreWebView2* page, HWND main) = 0;

    virtual std::wstring testSwitches() { return {}; }
    virtual ~ShellTest() = default;
};

int runShell(HINSTANCE instance, bool classroom, ShellTest* test = nullptr);




