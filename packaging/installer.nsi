Unicode true
ManifestSupportedOS all
SetCompressor /SOLID lzma
AllowSkipFiles off
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
!include "WinVer.nsh"
!include "payload.nsh"

!if "${ROLE}" == "Server"
  !define SERVER
  !define TITLE "班级电子窗口 · 服务端"
  !define DIR "$PROGRAMFILES64\ClassWindow\Server"
  !define HIVE HKLM
  RequestExecutionLevel admin
!else
  !if "${ROLE}" == "Teacher"
    !define TITLE "班级电子窗口 · 教师端"
  !else if "${ROLE}" == "Classroom"
    !define CLASSROOM
    !define TITLE "班级电子窗口 · 教室端"
  !else
    !error "Unexpected installer role"
  !endif
  !define DIR "$LOCALAPPDATA\Programs\ClassWindow\${ROLE}"
  !define HIVE HKCU
  RequestExecutionLevel user
!endif
!define EXE "ClassWindow-${ROLE}.exe"
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\ClassWindow-${ROLE}"
!define RUNKEY "Software\Microsoft\Windows\CurrentVersion\Run"
!define WEBVIEWKEY "Software\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}"

Name "${TITLE}"
OutFile "${OUTPUT}"
InstallDir "${DIR}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey /LANG=2052 "ProductName" "${TITLE}"
VIAddVersionKey /LANG=2052 "FileDescription" "${TITLE} 安装程序"
VIAddVersionKey /LANG=2052 "LegalCopyright" "班级电子窗口"
VIAddVersionKey /LANG=2052 "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=2052 "ProductVersion" "${VERSION}"
!define MUI_ABORTWARNING
!define MUI_ICON "${ROOT}\desktop\app.ico"
!define MUI_UNICON "${ROOT}\desktop\app.ico"
!ifdef SERVER
  !define MUI_WELCOMEPAGE_TEXT "将安装服务端到 $INSTDIR。$\r$\n$\r$\n首次安装会打开命令行窗口，请准备服务器内网 IPv4 地址、教室门牌号和教师姓名，并设置教师密码。请记下配对码，再按回车关闭窗口。$\r$\n$\r$\n升级时将短暂中断通话，保留原有配置。"
!else
  !define MUI_WELCOMEPAGE_TEXT "将为当前用户安装到 $INSTDIR，并创建桌面和开始菜单快捷方式。$\r$\n$\r$\n升级前请先退出${TITLE}，包括任务栏中的程序。"
!endif
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!ifndef SERVER
  !define MUI_FINISHPAGE_RUN "$INSTDIR\${EXE}"
  !define MUI_FINISHPAGE_RUN_TEXT "启动${TITLE}"
!endif
!insertmacro MUI_PAGE_FINISH
!define MUI_UNCONFIRMPAGE_TEXT_TOP "将移除${TITLE}的程序文件。配置和用户数据会保留。"
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_UNPAGE_FINISH
!insertmacro MUI_LANGUAGE "SimpChinese"

!macro Fail reason
  MessageBox MB_ICONSTOP|MB_OK "${reason}" /SD IDOK
  SetErrorLevel 1
  Abort
!macroend

!ifdef SERVER
  !include "service.nsh"
!else
  ; https://learn.microsoft.com/microsoft-edge/webview2/concepts/distribution
  Function RequireWebView
    SetRegView 32
    ReadRegStr $0 HKLM "${WEBVIEWKEY}" "pv"
    ${If} $0 == ""
    ${OrIf} $0 == "0.0.0.0"
      ReadRegStr $0 HKCU "${WEBVIEWKEY}" "pv"
    ${EndIf}
    SetRegView 64
    ${If} $0 == ""
    ${OrIf} $0 == "0.0.0.0"
      !insertmacro Fail "缺少 Microsoft Edge WebView2 运行时。请先安装微软提供的 Evergreen x64 独立安装包，再重新运行本程序。"
    ${EndIf}
  FunctionEnd
!endif

!macro Initialize
  SetRegView 64
  !ifdef SERVER
    SetShellVarContext all
  !else
    SetShellVarContext current
  !endif
  ; Neither /D= nor a copied uninstaller may redirect file operations.
  StrCpy $INSTDIR "${DIR}"
!macroend

Function .onInit
  !insertmacro Initialize
  ${IfNot} ${IsNativeAMD64}
    !insertmacro Fail "请在 x64 版 Windows 上安装本程序。"
  ${EndIf}
  !ifdef SERVER
    ${IfNot} ${AtLeastWin2012}
      !insertmacro Fail "服务端需要 Windows Server 2012 或更新版本。"
    ${EndIf}
    ${If} ${Silent}
    ${AndIfNot} ${FileExists} "${CONFIG}"
      !insertmacro Fail "首次安装请使用交互式向导完成服务端配置。"
    ${EndIf}
  !else
    ${IfNot} ${AtLeastWin10}
      !insertmacro Fail "客户端需要 Windows 10 或更新版本。"
    ${EndIf}
    Call RequireWebView
  !endif
FunctionEnd

Function un.onInit
  !insertmacro Initialize
  ReadRegStr $0 ${HIVE} "${ARP}" "InstallLocation"
  ${If} $0 != "$INSTDIR"
    !insertmacro Fail "找不到匹配的安装记录，请从原安装账户的 Windows 设置中卸载。"
  ${EndIf}
FunctionEnd

!macro CheckFile filename
  ${If} ${FileExists} "$INSTDIR\${filename}"
    ; SERVICE_STOPPED may be reported slightly before process exit.
    StrCpy $1 "$INSTDIR\${filename}"
    StrCpy $2 20
    ${Do}
      System::Call 'kernel32::CreateFileW(w r1,i 0x40000000,i 0,p 0,i 3,i 0,p 0)p.r0'
      ${If} $0 != -1
        System::Call 'kernel32::CloseHandle(p r0)'
        ${ExitDo}
      ${EndIf}
      IntOp $2 $2 - 1
      ${If} $2 == 0
        !insertmacro Fail "无法写入 ${filename}。请完全退出${TITLE}并检查文件权限后重试。"
      ${EndIf}
      Sleep 100
    ${Loop}
  ${EndIf}
!macroend

Section "安装"
  !ifdef SERVER
    Call StopService
  !else
    !insertmacro CheckFile "WebView2Loader.dll"
  !endif
  !insertmacro CheckFile "${EXE}"
  ClearErrors
  !insertmacro Payload InstallFile
  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr ${HIVE} "${ARP}" "DisplayName" "${TITLE}"
  WriteRegStr ${HIVE} "${ARP}" "DisplayVersion" "${VERSION}"
  WriteRegStr ${HIVE} "${ARP}" "InstallLocation" "$INSTDIR"
  WriteRegStr ${HIVE} "${ARP}" "DisplayIcon" "$INSTDIR\${EXE}"
  WriteRegStr ${HIVE} "${ARP}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD ${HIVE} "${ARP}" "NoModify" 1
  WriteRegDWORD ${HIVE} "${ARP}" "NoRepair" 1
  ${If} ${Errors}
    !insertmacro Fail "未能完整写入程序文件或卸载信息，请检查安装目录权限并重新安装。"
  ${EndIf}
  !ifdef SERVER
    DetailPrint "配置并启动 ClassWindow 服务…"
    StrCpy $0 -1
    ${If} ${Silent}
      nsExec::Exec '"$INSTDIR\${EXE}" install'
      Pop $0
    ${Else}
      ExecWait '"$INSTDIR\${EXE}" setup' $0
    ${EndIf}
    ${If} ${Errors}
    ${OrIf} $0 != 0
      !insertmacro Fail "文件已安装，服务端配置未完成。请重新运行安装包，或在管理员命令行中运行 $\"$INSTDIR\${EXE}$\" setup。"
    ${EndIf}
    ; Both commands verify SERVICE_RUNNING before returning success.
  !else
    CreateShortCut "$SMPROGRAMS\${TITLE}.lnk" "$INSTDIR\${EXE}"
    CreateShortCut "$DESKTOP\${TITLE}.lnk" "$INSTDIR\${EXE}"
  !endif
SectionEnd

Section "Uninstall"
  !ifdef SERVER
    Call un.RemoveService
  !else
    !insertmacro CheckFile "WebView2Loader.dll"
  !endif
  !insertmacro CheckFile "${EXE}"
  !ifdef CLASSROOM
    ReadRegStr $0 HKCU "${RUNKEY}" "ClassWindowClassroom"
    ${If} $0 == '"$INSTDIR\${EXE}"'
      DeleteRegValue HKCU "${RUNKEY}" "ClassWindowClassroom"
    ${EndIf}
  !endif
  !ifndef SERVER
    Delete "$SMPROGRAMS\${TITLE}.lnk"
    Delete "$DESKTOP\${TITLE}.lnk"
  !endif
  ClearErrors
  !insertmacro Payload RemoveFile
  ${If} ${Errors}
    !insertmacro Fail "部分文件仍被占用，请退出相关程序后重试卸载。"
  ${EndIf}
  Delete "$INSTDIR\Uninstall.exe"
  DeleteRegKey ${HIVE} "${ARP}"
  !ifdef CLASSROOM
    RMDir "$INSTDIR\web\room"
  !endif
  RMDir "$INSTDIR\web\assets"
  RMDir "$INSTDIR\web"
  RMDir "$INSTDIR\licenses"
  RMDir "$INSTDIR"
SectionEnd
