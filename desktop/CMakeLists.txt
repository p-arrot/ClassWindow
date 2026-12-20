# Binary-only resources are staged under the build directory. MinGW ld /
# windres on Windows do not consistently decode UTF-8 OneDrive paths.
enable_language(RC)
set(sdk "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2")
set(stage "${CMAKE_CURRENT_BINARY_DIR}/resources")
file(MAKE_DIRECTORY "${stage}")
foreach(resource IN ITEMS app.ico app.manifest app.rc)
  configure_file("${resource}" "${stage}/${resource}" COPYONLY)
endforeach()
if(MINGW)
  set(loader libWebView2Loader.a)
else()
  set(loader WebView2Loader.dll.lib)
endif()
configure_file("${sdk}/lib/x64/${loader}" "${stage}/${loader}" COPYONLY)

add_custom_target(cw_desktop_files
  COMMAND "${CMAKE_COMMAND}" -E copy_directory "${PROJECT_SOURCE_DIR}/web" "${CMAKE_CURRENT_BINARY_DIR}/web"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${sdk}/lib/x64/WebView2Loader.dll" "${CMAKE_CURRENT_BINARY_DIR}/WebView2Loader.dll"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/licenses"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${sdk}/LICENSE.txt" "${CMAKE_CURRENT_BINARY_DIR}/licenses/WebView2-LICENSE.txt"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${sdk}/NOTICE.txt" "${CMAKE_CURRENT_BINARY_DIR}/licenses/WebView2-NOTICE.txt"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/server/vendor/LICENSE.MIT" "${CMAKE_CURRENT_BINARY_DIR}/licenses/json-LICENSE.txt"
  VERBATIM)
add_library(cw_win32 INTERFACE)
target_compile_definitions(cw_win32 INTERFACE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
target_include_directories(cw_win32 INTERFACE "${stage}")
target_include_directories(cw_win32 SYSTEM INTERFACE "${sdk}/include" "${PROJECT_SOURCE_DIR}/server/vendor")
target_link_libraries(cw_win32 INTERFACE "${stage}/${loader}"
    ole32 uuid user32 gdi32 gdiplus shell32 crypt32 advapi32 wtsapi32 shlwapi)
if(MINGW)
  target_compile_options(cw_win32 INTERFACE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wpedantic>")
  target_link_options(cw_win32 INTERFACE -municode -static -static-libgcc -static-libstdc++)
else()
  target_compile_options(cw_win32 INTERFACE "$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
  target_link_options(cw_win32 INTERFACE /MANIFEST:NO)
endif()

add_library(cw_shell STATIC main.cpp presentation.cpp)
target_link_libraries(cw_shell PUBLIC cw_win32)
foreach(role IN ITEMS Classroom Teacher)
  set(target ClassWindow-${role})
  add_executable(${target} WIN32 entry.cpp "${stage}/app.rc")
  target_compile_definitions(${target} PRIVATE CW_${role})
  target_link_libraries(${target} PRIVATE cw_shell)
  add_dependencies(${target} cw_desktop_files)
endforeach()

if(CLASSWINDOW_BUILD_TESTS)
  add_executable(cw_shell_test WIN32 smoke.cpp "${stage}/app.rc")
  target_link_libraries(cw_shell_test PRIVATE cw_shell ws2_32)
  add_dependencies(cw_shell_test cw_desktop_files)
  foreach(role IN ITEMS Classroom Teacher)
    add_test(NAME Native${role} COMMAND cw_shell_test ${role})
    set_tests_properties(Native${role} PROPERTIES TIMEOUT 40)
  endforeach()
endif()


option(CLASSWINDOW_FAKE_MEDIA_TEST "Exercise simulated WebView2 media in an isolated profile" OFF)
if(CLASSWINDOW_BUILD_TESTS AND CLASSWINDOW_FAKE_MEDIA_TEST)
  add_executable(cw_fake_media_test WIN32 smoke.cpp "${stage}/app.rc")
  target_compile_definitions(cw_fake_media_test PRIVATE CW_FAKE_MEDIA)
  target_link_libraries(cw_fake_media_test PRIVATE cw_shell ws2_32 wbemuuid oleaut32)
  add_dependencies(cw_fake_media_test cw_desktop_files)
  add_test(NAME HiddenSyntheticMedia COMMAND cw_fake_media_test Classroom)
  set_tests_properties(HiddenSyntheticMedia PROPERTIES TIMEOUT 40 SKIP_RETURN_CODE 77)
endif()


