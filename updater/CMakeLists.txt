cmake_minimum_required(VERSION 3.16)
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
endif()
project(EXPVITAUPD C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

# Same version as EXP VITA (from ../VERSION), as NN.NN.
file(STRINGS "${CMAKE_SOURCE_DIR}/../VERSION" V LIMIT_COUNT 1)
string(REPLACE "." ";" P "${V}")
list(GET P 0 MA)
list(GET P 1 MI)
list(GET P 2 PA)
math(EXPR MP "${MI} * 10 + ${PA}")
if(MA LESS 10)
  set(MA "0${MA}")
endif()
if(MP LESS 10)
  set(MP "0${MP}")
endif()

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -O2")
add_executable(expvita_updater main.c)
target_link_libraries(expvita_updater vita2d SceDisplay_stub SceGxm_stub SceCtrl_stub
  SceSysmodule_stub SceCommonDialog_stub SceAppMgr_stub SceAppUtil_stub ScePgf_stub
  ScePromoterUtil_stub SceIofilemgr_stub png jpeg z m c)
vita_create_self(eboot.bin expvita_updater UNSAFE)
vita_create_vpk(EXPVITAUPD.vpk EXPV00002 eboot.bin
  VERSION "${MA}.${MP}"
  NAME "EXP VITA Updater"
  FILE ../assets/sce_sys/icon0.png sce_sys/icon0.png)
