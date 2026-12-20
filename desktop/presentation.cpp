#include "presentation.hpp"
#include <windowsx.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>

namespace {
using namespace Gdiplus;
constexpr int stripW = 432, stripH = 54, endX = 351;
constexpr wchar_t stripClass[] = L"ClassWindowIndicator";
const Color ink(27,37,54), blue(7,95,235), white(255,255,255), red(225,48,39);
int px(int dip, UINT dpi) { return MulDiv(dip,static_cast<int>(dpi),96); }

void roundRect(Graphics& g, const Color& c,int x,int y,int w,int h,int radius, bool fill=true) {
    GraphicsPath path;
    int d=radius*2;
    path.AddArc(x,y,d,d,180,90);
    path.AddArc(x+w-d,y,d,d,270,90);
    path.AddArc(x+w-d,y+h-d,d,d,0,90);
    path.AddArc(x,y+h-d,d,d,90,90);
    path.CloseFigure();
    if (fill) {
        SolidBrush brush(c);
        g.FillPath(&brush,&path);
    } else {
        Pen pen(c,2);
        g.DrawPath(&pen,&path);
    }
}

void label(Graphics& g,const std::wstring& text, Color color, int x,int y,int w,int h,
           int size=17,bool bold=false,bool center=false,const wchar_t* family=L"Microsoft YaHei UI") {
    Font font(family,static_cast<REAL>(size),bold?FontStyleBold:FontStyleRegular,UnitPixel);
    StringFormat fmt;
    fmt.SetAlignment(center ? StringAlignmentCenter : StringAlignmentNear);
    fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    fmt.SetTrimming(StringTrimmingEllipsisCharacter);
    SolidBrush brush(color);
    g.DrawString(text.c_str(),-1,&font,RectF((REAL)x,(REAL)y,(REAL)w,(REAL)h),&fmt,&brush);
}

void device(Graphics& g, UINT id,Color color, int x,int y) {
    GraphicsState state = g.Save();
    g.TranslateTransform((REAL)x,(REAL)y);
    Pen pen(color,2);
    pen.SetLineJoin(LineJoinRound);
    pen.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
    if(id==TrayCamera) {
        roundRect(g,color,0,5,21,17,3,false);
        const Point p[]={{21,11},{29,7},{29,21},{21,16}};
        g.DrawLines(&pen,p,4);
    } else if (id==TrayMic) {
        roundRect(g,color,10,1,10,17,5,false);
        g.DrawArc(&pen,5,3,20,20,0,180);
        g.DrawLine(&pen,15,23,15,27);
        g.DrawLine(&pen,10,27,20,27);
    } else {
        const Point p[]={{2,9},{7,9},{15,3},{15,25},{7,19},{2,19}};
        g.DrawPolygon(&pen,p,6);
        g.DrawArc(&pen,9,7,13,14,-46,92);
        g.DrawArc(&pen,5,2,23,24,-46,92);
    }
    g.Restore(state);
}

LRESULT CALLBACK stripProc(HWND hwnd,UINT msg,WPARAM w,LPARAM l) {
    auto p = reinterpret_cast<Presenter*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE) {
        p = static_cast<Presenter*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(p));
    }
    if(!p) return DefWindowProcW(hwnd,msg,w,l);
    switch(msg) {
    case WM_CLOSE:
        PostMessageW(p->owner,kEndSession,0,0);
        return 0;
    case WM_LBUTTONUP:
        if(GET_X_LPARAM(l)>=px(endX-4,p->dpi)) PostMessageW(p->owner,kEndSession,0,0);
        return 0;
    case WM_SETCURSOR: {
        POINT at{};
        GetCursorPos(&at);
        ScreenToClient(hwnd,&at);
        SetCursor(LoadCursorW(nullptr,at.x>=px(endX-4,p->dpi)?IDC_HAND:IDC_ARROW));
        return TRUE;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc=BeginPaint(hwnd,&ps);
        p->paint(dc);
        EndPaint(hwnd,&ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd,msg,w,l);
}
}

bool Presenter::show() {
    if(!indicator) {
        WNDCLASSW cls{};
        cls.hInstance=GetModuleHandleW(nullptr);
        cls.lpfnWndProc=stripProc;
        cls.lpszClassName=stripClass;
        if(!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
        indicator=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,
            stripClass,L"班级电子窗口 · 结束连接",WS_POPUP,0,0,1,1,nullptr,nullptr,cls.hInstance,this);
        if (!indicator) return false;
    }
    ending=false;
    place();
    ShowWindow(indicator,SW_SHOWNOACTIVATE);
    RedrawWindow(indicator,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
    return visible();
}

void Presenter::hide() {
    if(indicator) ShowWindow(indicator,SW_HIDE);
    ending=camera=microphone=test=false;
    name.clear();
}

void Presenter::place() {
    if (!indicator) return;
    dpi=GetDpiForSystem();
    int width=px(stripW,dpi), height=px(stripH,dpi), gap=px(18,dpi);
    int radius=px(22,dpi);
    HRGN mask=CreateRoundRectRgn(0,0,width+1,height+1,radius,radius);
    if(mask && !SetWindowRgn(indicator,mask,FALSE)) DeleteObject(mask);
    SetWindowPos(indicator,HWND_TOPMOST,GetSystemMetrics(SM_CXSCREEN)-width-gap,gap,
                 width,height,SWP_NOACTIVATE);
}

bool Presenter::visible() const {
    RECT rect{};
    return indicator && IsWindowVisible(indicator) && !IsIconic(indicator) &&
           (GetWindowLongPtrW(indicator,GWL_EXSTYLE) & WS_EX_TOPMOST) &&
           GetWindowRect(indicator,&rect) && rect.left>=0 && rect.top>=0 &&
           rect.right<=GetSystemMetrics(SM_CXSCREEN) && rect.bottom<=GetSystemMetrics(SM_CYSCREEN) &&
           rect.right-rect.left>=px(stripW-1,dpi) && rect.bottom-rect.top>=px(stripH-1,dpi);
}

void Presenter::paint(HDC dc) const {
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.ScaleTransform(dpi/96.f,dpi/96.f);
    g.Clear(ink);
    SolidBrush dot(ending?red:Color(117,214,62));
    g.FillEllipse(&dot,18,18,18,18);
    label(g,ending?L"正在结束…":test?L"正在测试设备":name+L"已连接",white,46,0,167,stripH,20,true);
    if(camera) device(g,TrayCamera,white,219,13);
    if(microphone) device(g,TrayMic,white,276,13);
    if(!camera && !microphone) device(g,TraySpeaker,white,276,13);
    Pen pen(white,1.5f);
    g.DrawLine(&pen,333,14,333,41);
    roundRect(g,red, endX,9,69,36,10);
    label(g,L"结束",white,endX,9,69,36,20,true,true);
}

bool Presenter::setTray(bool add) {
    NOTIFYICONDATAW n{};
    n.cbSize=sizeof(n);
    n.hWnd=owner;
    n.uID=1;
    n.uFlags=NIF_MESSAGE|NIF_TIP|NIF_ICON;
    n.uCallbackMessage=kTray;
    n.hIcon=icon;
    auto tip=L"班级电子窗口 · " + (room.empty()?std::wstring(L"待配对"):room + (online?L" 教室 在线":L" 教室 离线"));
    lstrcpynW(n.szTip,tip.c_str(),_countof(n.szTip));
    return Shell_NotifyIconW(add?NIM_ADD:NIM_MODIFY,&n)!=FALSE;
}

void Presenter::removeTray() {
    NOTIFYICONDATAW n{};
    n.cbSize=sizeof(n);
    n.hWnd=owner;
    n.uID=1;
    Shell_NotifyIconW(NIM_DELETE,&n);
}

UINT Presenter::menu() {
    HMENU menu=CreatePopupMenu();
    if(!menu) return 0;
    auto add=[&](UINT item,bool active=true){
        AppendMenuW(menu,MF_OWNERDRAW|(active?MF_ENABLED:MF_GRAYED),item,nullptr);
    };
    add(TrayHeading,false);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    if(visible()) add(TrayHangup);
    add(TrayCamera,!room.empty()&&!visible());
    add(TrayMic,!room.empty()&&!visible());
    add(TraySpeaker,!room.empty()&&!visible());
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    add(TraySettings);
    add(TrayStartup,!room.empty());
    add(TrayReconnect,!room.empty());
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    add(TrayExit);
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(owner);
    UINT result=TrackPopupMenu(menu,TPM_RIGHTBUTTON|TPM_RETURNCMD,pt.x,pt.y,0,owner,nullptr);
    DestroyMenu(menu);
    PostMessageW(owner,WM_NULL,0,0);
    return result;
}

bool Presenter::sizeMenu(MEASUREITEMSTRUCT& item) const {
    if(item.CtlType!=ODT_MENU) return false;
    UINT scale=GetDpiForWindow(owner);
    item.itemWidth=px(247,scale);
    item.itemHeight=px(item.itemID==TrayHeading?46:39,scale);
    return true;
}

bool Presenter::drawMenu(const DRAWITEMSTRUCT& item) const {
    if(item.CtlType!=ODT_MENU) return false;
    Graphics g(item.hDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.TranslateTransform((REAL)item.rcItem.left,(REAL)item.rcItem.top);
    const auto scale=GetDpiForWindow(owner)/96.f;
    g.ScaleTransform(scale,scale);
    const int w=static_cast<int>((item.rcItem.right-item.rcItem.left)/scale);
    const auto id=item.itemID;
    SolidBrush bg(white);
    g.FillRectangle(&bg,0,0,w,id==TrayHeading?46:39);
    if(id==TrayHeading) {
        label(g,room.empty()?L"待配对":room+L" 教室",ink,14,0,w-105,46,19,true);
        Color c=online?Color(7,146,41):Color(112,118,127);
        SolidBrush dot(c);
        g.FillEllipse(&dot,w-83,18,10,10);
        label(g,online?L"在线":L"离线",c,w-68,0,64,46,18,true);
        return true;
    }
    if(item.itemState&ODS_SELECTED) roundRect(g,Color(224,238,255),4,1,w-8,37,6);
    Color color=(item.itemState&ODS_DISABLED)?Color(155,159,166):id==TrayHangup?red:ink;
    const wchar_t *title=L"", *glyph=L"";
    switch(id) {
    case TrayCamera: title=L"测试摄像头"; break;
    case TrayMic: title=L"测试麦克风"; break;
    case TraySpeaker: title=L"测试扬声器"; break;
    case TraySettings: title=L"系统设置"; glyph=L"\uE713"; break;
    case TrayStartup: title=L"开机自启"; glyph=autoStart?L"\uE73E":L""; break;
    case TrayReconnect: title=L"重新连接"; glyph=L"\uE72C"; break;
    case TrayExit: title=L"退出程序"; glyph=L"\uE8AC"; break;
    case TrayHangup: title=L"结束连接"; glyph=L"\uE711"; break;
    }
    if(id>=TrayCamera&&id<=TraySpeaker) {
        GraphicsState state=g.Save();
        g.ScaleTransform(.81f,.81f);
        device(g,id,color,22,10);
        g.Restore(state);
    } else {
        label(g,glyph,id==TrayStartup?blue:color,10,0,40,39,19,false,true,L"Segoe MDL2 Assets");
    }
    label(g,title,color,59,0,w-61,39);
    return true;
}
