; setup/install own service creation and delayed autostart. Work with an
; open SCM handle, and require the exact binary AND standard config path
; before stopping, deleting, or updating a pre-existing service.
!define CONFIG "$APPDATA\ClassWindow-Server\server.json"
!define EXPECTED_CMD '"$INSTDIR\${EXE}" service --config "${CONFIG}"'

!macro ManageService prefix mode access
Function ${prefix}${mode}Service
  System::Call 'advapi32::OpenSCManagerW(p 0,p 0,i 1)p.r0'
  StrCmp $0 0 serviceError
  System::Call 'advapi32::OpenServiceW(p r0,w "ClassWindow",i ${access})p.r1 ?e'
  Pop $2
  System::Call 'advapi32::CloseServiceHandle(p r0)'
  ${If} $1 == 0
    StrCmp $2 1060 done ; ERROR_SERVICE_DOES_NOT_EXIST
    Goto serviceError
  ${EndIf}
  ReadRegStr $2 HKLM "SYSTEM\CurrentControlSet\Services\ClassWindow" "ImagePath"
  ${If} $2 != '${EXPECTED_CMD}'
    System::Call 'advapi32::CloseServiceHandle(p r1)'
    !insertmacro Fail "已有同名服务 ClassWindow，其程序或配置路径与本安装包不符。为保护原有服务，操作已取消。"
  ${EndIf}

  ; SERVICE_STATUS is seven DWORDs. Wait for SCM state changes instead
  ; of parsing localized sc.exe output or guessing a fixed shutdown time.
  System::Alloc 28
  Pop $2
  StrCmp $2 0 queryError
  StrCpy $3 120
  StrCpy $6 0
  poll:
    System::Call 'advapi32::QueryServiceStatus(p r1,p r2)i.r4'
    StrCmp $4 0 statusError
    System::Call '*$2(i,i.r4)'
    StrCmp $4 1 stopped ; SERVICE_STOPPED
    StrCmp $4 2 wait ; SERVICE_START_PENDING
    StrCmp $4 3 wait ; SERVICE_STOP_PENDING
    StrCmp $6 1 wait
    System::Call 'advapi32::ControlService(p r1,i 1,p r2)i.r4 ?e'
    Pop $5
    ${If} $4 == 0
    ${AndIf} $5 != 1062 ; ERROR_SERVICE_NOT_ACTIVE
      Goto statusError
    ${EndIf}
    StrCpy $6 1
  wait:
    IntOp $3 $3 - 1
    StrCmp $3 0 statusError
    Sleep 250
    Goto poll
  stopped:
    !if "${mode}" == "Remove"
      System::Call 'advapi32::DeleteService(p r1)i.r4'
      StrCmp $4 0 statusError
    !endif
    System::Free $2
    System::Call 'advapi32::CloseServiceHandle(p r1)'
    Goto done
  statusError:
    System::Free $2
  queryError:
    System::Call 'advapi32::CloseServiceHandle(p r1)'
  serviceError:
    !insertmacro Fail "无法管理 ClassWindow 服务。请检查服务状态和管理员权限后重试。"
  done:
FunctionEnd
!macroend

!insertmacro ManageService "" Stop 0x24 ; SERVICE_QUERY_STATUS | SERVICE_STOP
!insertmacro ManageService "un." Remove 0x10024 ; also DELETE
