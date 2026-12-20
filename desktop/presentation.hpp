#pragma once
#include <windows.h>
#include <string>

constexpr UINT kEndSession = WM_APP + 41;
constexpr UINT kTray = WM_APP + 42;
enum TrayAction : UINT {
    TrayHeading = 500, TrayCamera, TrayMic, TraySpeaker, TraySettings,
    TrayStartup, TrayReconnect, TrayExit, TrayHangup
};

struct Presenter {
    HWND owner = nullptr;
    HWND indicator = nullptr;
    bool online = false;
    bool autoStart = false;
    bool camera = false;
    bool microphone = false;
    bool test = false;
    bool ending = false;
    std::wstring room;
    std::wstring name;
    HICON icon = nullptr;

    bool show();
    void hide();
    void place();
    bool visible() const;
    bool setTray(bool add);
    void removeTray();
    UINT menu();
    bool drawMenu(const DRAWITEMSTRUCT&) const;
    bool sizeMenu(MEASUREITEMSTRUCT&) const;
    void paint(HDC surface) const;
    UINT dpi = 96;
};

