cmake_minimum_required(VERSION 3.16)
project(jianssh_ohos)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(JIANSSH_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../.." ABSOLUTE)
if(NOT DEFINED JIANSSH_MOBILE_DEPS_DIR)
  if(DEFINED ENV{JIANSSH_MOBILE_DEPS_DIR})
    set(JIANSSH_MOBILE_DEPS_DIR "$ENV{JIANSSH_MOBILE_DEPS_DIR}")
  else()
    set(JIANSSH_MOBILE_DEPS_DIR "$ENV{HOME}/.cache/jianssh-mobile-deps")
  endif()
endif()
set(DEPS "${JIANSSH_MOBILE_DEPS_DIR}/harmonyos-arm64")

if(NOT EXISTS "${DEPS}/lib/soui/libsoui4.a")
  message(FATAL_ERROR "Missing HarmonyOS mobile deps in ${DEPS}; run tools/build_mobile_deps.sh --harmonyos")
endif()

set(JIANSSH_SHARED_SRCS
  "${JIANSSH_ROOT}/src/ui/workspace.cpp"
  "${JIANSSH_ROOT}/src/ui/workspace_state.cpp"
  "${JIANSSH_ROOT}/src/ui/workspace_widgets.cpp"
  "${JIANSSH_ROOT}/src/ui/workspace_sidebar.cpp"
  "${JIANSSH_ROOT}/src/ui/workspace_home.cpp"
  "${JIANSSH_ROOT}/src/ui/workspace_session.cpp"
  "${JIANSSH_ROOT}/src/ui/workspace_terminal.cpp"
  "${JIANSSH_ROOT}/src/ui/workspace_files.cpp"
  "${JIANSSH_ROOT}/src/ui/workspace_dialogs.cpp"
  "${JIANSSH_ROOT}/src/ui/surface.cpp"
  "${JIANSSH_ROOT}/src/ui/soui_canvas.cpp"
  "${JIANSSH_ROOT}/src/ui/key_file_picker.cpp"
  "${JIANSSH_ROOT}/src/app/workspace_controller.cpp"
  "${JIANSSH_ROOT}/src/app/terminal.cpp"
  "${JIANSSH_ROOT}/src/app/host_service.cpp"
  "${JIANSSH_ROOT}/src/app/local_files.cpp"
  "${JIANSSH_ROOT}/src/app/credential_service.cpp"
  "${JIANSSH_ROOT}/src/app/private_key_file.cpp"
  "${JIANSSH_ROOT}/src/metrics/collector.cpp"
  "${JIANSSH_ROOT}/src/store/database.cpp"
  "${JIANSSH_ROOT}/src/net/ssh_session.cpp"
  "${JIANSSH_ROOT}/src/net/serial_session.cpp"
  "${JIANSSH_ROOT}/mobile/common/jianssh_mobile_host.cpp"
  "${JIANSSH_ROOT}/mobile/common/crypto_bridge_mobile.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/ohos_napi_host.cpp"
)

add_library(jianssh_ohos SHARED ${JIANSSH_SHARED_SRCS})

target_compile_definitions(jianssh_ohos PRIVATE
  JIANSSH_MOBILE=1
  WCHAR_SIZE=4
  __OHOS__=1
)

target_include_directories(jianssh_ohos PRIVATE
  "${JIANSSH_ROOT}/include"
  "${JIANSSH_ROOT}/src/ui"
  "${JIANSSH_ROOT}/build/generated"
  "${JIANSSH_ROOT}/mobile/common"
  "${DEPS}/include"
  "${DEPS}/include/libvterm"
  "${DEPS}/include/sqlite"
)
target_include_directories(jianssh_ohos SYSTEM PRIVATE
  "${JIANSSH_ROOT}/include/vendor/soui/core"
  "${JIANSSH_ROOT}/include/vendor/soui/utilities"
  "${JIANSSH_ROOT}/include/vendor/soui/swinx"
  "${DEPS}/include/soui"
)

target_compile_options(jianssh_ohos PRIVATE
  -O2 -fPIC -Wall -Wextra -Wno-unused-parameter -Wno-error=unused-command-line-argument
)

target_link_libraries(jianssh_ohos PRIVATE
  "${DEPS}/lib/soui/librender-gdi.a"
  "${DEPS}/lib/soui/libsoui4.a"
  "${DEPS}/lib/soui/libutilities4.a"
  "${DEPS}/lib/soui/libswinx.a"
  "${DEPS}/lib/soui/libcairo.a"
  "${DEPS}/lib/soui/libfontconfig.a"
  "${DEPS}/lib/soui/libfreetype.a"
  "${DEPS}/lib/soui/libpng_static.a"
  "${DEPS}/lib/soui/libpixman-1.a"
  "${DEPS}/lib/soui/libbrotlidec.a"
  "${DEPS}/lib/soui/libbrotlicommon.a"
  "${DEPS}/lib/soui/libexpat.a"
  "${DEPS}/lib/libvterm.a"
  "${DEPS}/lib/libsqlite3.a"
  "${DEPS}/lib/libssh2.a"
  "${DEPS}/lib/libmbedtls.a"
  "${DEPS}/lib/libmbedx509.a"
  "${DEPS}/lib/libmbedcrypto.a"
  "${DEPS}/lib/libeverest.a"
  "${DEPS}/lib/libp256m.a"
  "${DEPS}/lib/libz.a"
  libace_napi.z.so
  libhilog_ndk.z.so
  dl
  m
)
