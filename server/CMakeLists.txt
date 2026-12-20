cmake_minimum_required(VERSION 3.20)
if(NOT CMAKE_C_COMPILER_LOADED)
  enable_language(C)
endif()

add_library(cw_core STATIC server.cpp vendor/civetweb.c)
target_include_directories(cw_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(cw_core PUBLIC cxx_std_17)
target_compile_definitions(cw_core PRIVATE
  USE_WEBSOCKET NO_FILES NO_SSL_DL OPENSSL_API_3_0 NO_CGI NO_LUA NO_DUKTAPE NO_ZLIB
  CW_MAX_WS_FRAME=131072 _WIN32_WINNT=0x0602)

if(MINGW)
  # Resolve both imports from the chosen compiler prefix, not global PATH.
  get_filename_component(cw_bin "${CMAKE_C_COMPILER}" DIRECTORY)
  get_filename_component(cw_prefix "${cw_bin}" DIRECTORY)
  if(CW_DEPS)
    set(cw_prefix "${CW_DEPS}")
  endif()
  if(EXISTS "${cw_prefix}/lib/libcrypto.a")
    set(OPENSSL_INCLUDE_DIR "${cw_prefix}/include")
    list(PREPEND CMAKE_PREFIX_PATH "${cw_prefix}")
    set(OPENSSL_ROOT_DIR "${cw_prefix}")
    set(OPENSSL_USE_STATIC_LIBS TRUE)
    set(OPENSSL_CRYPTO_LIBRARY "${cw_prefix}/lib/libcrypto.a")
    set(OPENSSL_SSL_LIBRARY "${cw_prefix}/lib/libssl.a")
  endif()
  if(EXISTS "${cw_prefix}/lib/libsqlite3.a")
    set(SQLite3_INCLUDE_DIR "${cw_prefix}/include")
    set(SQLite3_LIBRARY "${cw_prefix}/lib/libsqlite3.a")
  endif()
  set_source_files_properties(vendor/civetweb.c PROPERTIES COMPILE_OPTIONS
    "-Wno-cast-function-type;-Wno-unused-parameter;-Wno-pedantic;-Wno-unused-function")
endif()

find_package(Threads REQUIRED)
find_package(OpenSSL 3.0 REQUIRED)
find_package(SQLite3 REQUIRED)
target_link_libraries(cw_core PUBLIC OpenSSL::SSL OpenSSL::Crypto SQLite::SQLite3 Threads::Threads)
if(WIN32)
  target_link_libraries(cw_core PUBLIC ws2_32 crypt32 bcrypt advapi32 user32)
endif()

