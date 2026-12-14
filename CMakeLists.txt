cmake_minimum_required(VERSION 3.16)

# Builds EXPVITA.vpk with VitaSDK (https://vitasdk.org).
#   cmake -B build-vita && cmake --build build-vita
# The PC build is Makefile.host.

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
  endif()
endif()

project(EXPVITA CXX C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION" EXPVITA_VERSION LIMIT_COUNT 1)
set(VITA_APP_NAME "EXP VITA")
set(VITA_TITLEID  "EXPV00001")
# The system wants NN.NN: 0.2.0 is 00.20.
string(REPLACE "." ";" EXPVITA_PARTS "${EXPVITA_VERSION}")
list(GET EXPVITA_PARTS 0 EXPVITA_MAJOR)
list(GET EXPVITA_PARTS 1 EXPVITA_MINOR)
list(GET EXPVITA_PARTS 2 EXPVITA_PATCH)
math(EXPR EXPVITA_MINOR_PATCH "${EXPVITA_MINOR} * 10 + ${EXPVITA_PATCH}")
if(EXPVITA_MAJOR LESS 10)
  set(EXPVITA_MAJOR "0${EXPVITA_MAJOR}")
endif()
if(EXPVITA_MINOR_PATCH LESS 10)
  set(EXPVITA_MINOR_PATCH "0${EXPVITA_MINOR_PATCH}")
endif()
set(VITA_VERSION "${EXPVITA_MAJOR}.${EXPVITA_MINOR_PATCH}")
# Extended memory budget: uploads, TLS downloads and text textures.
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")

set(CMAKE_C_FLAGS   "${CMAKE_C_FLAGS} -Wl,-q -Wall -O2")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wl,-q -Wall -Wextra -O2 -std=gnu++17")

file(GLOB CORE_SOURCES source/core/*.cpp)
file(GLOB NET_SOURCES  source/net/*.cpp)
file(GLOB APP_SOURCES  source/app/*.cpp)
file(GLOB UI_SOURCES   source/ui/*.cpp)

# vita-elf-create writes a few KB of module tables right after the code,
# and the linker starts the data on the next 64 KB boundary: when the code
# ends just short of one, packaging fails ("Cannot allocate N bytes for SCE
# data at end of segment 0"). VitaSDK's link script reserves room when
# __sce_headroom is set.
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--defsym,__sce_headroom=0x8000")

add_executable(${PROJECT_NAME}
  source/vita/main.cpp
  source/platform/platform_vita.cpp
  ${UI_SOURCES}
  ${APP_SOURCES}
  ${CORE_SOURCES}
  ${NET_SOURCES}
  source/third_party/qrcodegen/qrcodegen.c
)

target_compile_definitions(${PROJECT_NAME} PRIVATE EXPVITA_VERSION="${EXPVITA_VERSION}")

target_include_directories(${PROJECT_NAME} PRIVATE
  source/app source/core source/net source/ui source/platform
  source/third_party/qrcodegen source/third_party/stb
)

target_link_libraries(${PROJECT_NAME}
  # Interface: SDL2 and fonts
  SDL2_ttf harfbuzz freetype png bz2 SDL2
  # VitaSDK's SDL2 is built with vitaGL
  vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub
  # Network and archives
  curl ssl crypto archive zstd z
  # System
  SceDisplay_stub SceCtrl_stub SceTouch_stub SceHid_stub SceMotion_stub
  SceAudio_stub SceAudioIn_stub SceGxm_stub SceSysmodule_stub SceCommonDialog_stub
  SceAppMgr_stub SceAppUtil_stub SceIme_stub SceKernelDmacMgr_stub
  SceNet_stub SceNetCtl_stub SceIofilemgr_stub ScePower_stub SceRtc_stub
  ScePromoterUtil_stub SceLibKernel_stub SceKernelThreadMgr_stub
  pthread m stdc++
)

vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME} UNSAFE)

# Everything in assets/ goes in the VPK under the same path, plus the
# LiveArea in sce_sys/.
file(GLOB_RECURSE ASSET_FILES RELATIVE ${CMAKE_SOURCE_DIR}
  assets/icons/*.png assets/fonts/* assets/brand/* assets/icons/LICENSE
  assets/plugin/*.suprx assets/updater/*.vpk) # built from plugin/ and updater/ first (see .github/workflows/build.yml)
set(VPK_FILES)
foreach(asset ${ASSET_FILES})
  list(APPEND VPK_FILES FILE ${asset} ${asset})
endforeach()

vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} ${PROJECT_NAME}.self
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE assets/sce_sys/icon0.png sce_sys/icon0.png
  FILE assets/sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE assets/sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE assets/sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  FILE assets/cacert.pem cacert.pem
  ${VPK_FILES}
)
