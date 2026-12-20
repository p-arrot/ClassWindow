; A closed manifest for each role. Installation and removal use the same list.
; Never package the data directory, a whole build tree or arbitrary web files.
!macro Payload action
  !ifdef SERVER
    !insertmacro ${action} "${BUILD}\${EXE}" "" "${EXE}"
    !insertmacro ${action} "${ROOT}\server\vendor\LICENSE.MIT" "\licenses" "json-LICENSE.txt"
    !insertmacro ${action} "${ROOT}\server\vendor\LICENSE.md" "\licenses" "CivetWeb-LICENSE.md"
    !insertmacro ${action} "${ROOT}\third_party\OpenSSL-LICENSE" "\licenses" "OpenSSL-LICENSE.txt"
    !insertmacro ${action} "${ROOT}\third_party\SQLite-LICENSE" "\licenses" "SQLite-LICENSE.txt"
    !insertmacro ${action} "${ROOT}\third_party\libjuice-LICENSE" "\licenses" "libjuice-LICENSE.txt"
    !insertmacro ${action} "${ROOT}\third_party\libjuice-1.7.6.tar.gz" "\licenses" "libjuice-1.7.6.tar.gz"
  !else
    !insertmacro ${action} "${BUILD}\desktop\${EXE}" "" "${EXE}"
    !insertmacro ${action} "${BUILD}\desktop\WebView2Loader.dll" "" "WebView2Loader.dll"
    !insertmacro ${action} "${BUILD}\desktop\licenses\WebView2-LICENSE.txt" "\licenses" "WebView2-LICENSE.txt"
    !insertmacro ${action} "${BUILD}\desktop\licenses\WebView2-NOTICE.txt" "\licenses" "WebView2-NOTICE.txt"
    !insertmacro ${action} "${BUILD}\desktop\licenses\json-LICENSE.txt" "\licenses" "json-LICENSE.txt"
  !endif

  !insertmacro ${action} "${ROOT}\web\assets\common.css" "\web\assets" "common.css"
  !insertmacro ${action} "${ROOT}\web\assets\common.js" "\web\assets" "common.js"
  !insertmacro ${action} "${ROOT}\web\assets\icons.js" "\web\assets" "icons.js"
  !ifdef CLASSROOM
    !insertmacro ${action} "${ROOT}\web\classroom.html" "\web" "classroom.html"
    !insertmacro ${action} "${ROOT}\web\room\classroom.js" "\web\room" "classroom.js"
    !insertmacro ${action} "${ROOT}\web\room\settings.css" "\web\room" "settings.css"
  !else
    !insertmacro ${action} "${ROOT}\web\teacher.html" "\web" "teacher.html"
    !insertmacro ${action} "${ROOT}\web\assets\teacher.js" "\web\assets" "teacher.js"
    !insertmacro ${action} "${ROOT}\web\assets\teacher.css" "\web\assets" "teacher.css"
    !insertmacro ${action} "${ROOT}\web\assets\classroom.png" "\web\assets" "classroom.png"
  !endif
!macroend

!macro InstallFile source directory filename
  SetOutPath "$INSTDIR${directory}"
  File "/oname=${filename}" "${source}"
!macroend

!macro RemoveFile source directory filename
  Delete "$INSTDIR${directory}\${filename}"
!macroend
