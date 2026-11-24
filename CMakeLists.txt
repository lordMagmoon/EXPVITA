cmake_minimum_required(VERSION 3.16)

# Builds VitaDL.vpk with VitaSDK (https://vitasdk.org).
#   cmake -B build-vita && cmake --build build-vita
# The PC test build is Makefile.host.

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
  endif()
endif()

project(VitaDL CXX C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION" VITADL_VERSION LIMIT_COUNT 1)
set(VITA_APP_NAME "VitaDL")
set(VITA_TITLEID  "VTDL00001")
# The system wants NN.NN; 0.1.0 is 00.10.
string(REPLACE "." ";" VITADL_PARTS "${VITADL_VERSION}")
list(GET VITADL_PARTS 0 VITADL_MAJOR)
list(GET VITADL_PARTS 1 VITADL_MINOR)
list(GET VITADL_PARTS 2 VITADL_PATCH)
math(EXPR VITADL_MINOR_PATCH "${VITADL_MINOR} * 10 + ${VITADL_PATCH}")
if(VITADL_MAJOR LESS 10)
  set(VITADL_MAJOR "0${VITADL_MAJOR}")
endif()
if(VITADL_MINOR_PATCH LESS 10)
  set(VITADL_MINOR_PATCH "0${VITADL_MINOR_PATCH}")
endif()
set(VITA_VERSION "${VITADL_MAJOR}.${VITADL_MINOR_PATCH}")
# Writes sce_sys/param.sfo; ATTRIBUTE2 asks the system for the extended memory
# budget, which uploads and TLS downloads are glad of.
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")

set(CMAKE_C_FLAGS   "${CMAKE_C_FLAGS} -Wl,-q -Wall -O2")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wl,-q -Wall -Wextra -O2 -std=gnu++17")

file(GLOB CORE_SOURCES   source/core/*.cpp)
file(GLOB NET_SOURCES    source/net/*.cpp)
file(GLOB APP_SOURCES    source/app/*.cpp)

add_executable(${PROJECT_NAME}
  source/vita/main.cpp
  ${APP_SOURCES}
  ${CORE_SOURCES}
  ${NET_SOURCES}
  source/third_party/qrcodegen/qrcodegen.c
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
  VITADL_VERSION="${VITADL_VERSION}"
)

target_include_directories(${PROJECT_NAME} PRIVATE
  source/app
  source/core
  source/net
  source/third_party/qrcodegen
  source/third_party/stb
)

target_link_libraries(${PROJECT_NAME}
  # Network and archives
  curl ssl crypto
  archive bz2 zstd
  # Drawing: vita2d and what it needs
  vita2d freetype png jpeg z
  # System
  SceDisplay_stub SceGxm_stub SceSysmodule_stub SceCtrl_stub
  ScePgf_stub ScePvf_stub SceCommonDialog_stub SceAppMgr_stub SceAppUtil_stub
  SceNet_stub SceNetCtl_stub SceIofilemgr_stub ScePower_stub
  SceLibKernel_stub SceKernelThreadMgr_stub
  pthread m
)

vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME})
vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} ${PROJECT_NAME}.self
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE assets/sce_sys/icon0.png sce_sys/icon0.png
  FILE assets/sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE assets/sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE assets/sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  FILE assets/cacert.pem cacert.pem
)
