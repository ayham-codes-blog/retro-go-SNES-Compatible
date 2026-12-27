cmake_minimum_required(VERSION 3.5)
set(COMPONENTS "main retro-go nofrendo gnuboy pce-go gw-emulator handy smsplus snes9x")
set(RG_ENABLE_NETWORKING 0)

# -Os for the firmware (sdkconfig.snes); the SNES core sets -O2 itself
if(NOT DEFINED SDKCONFIG_DEFAULTS)
    if(DEFINED ENV{SDKCONFIG_DEFAULTS})
        set(SDKCONFIG_DEFAULTS "$ENV{SDKCONFIG_DEFAULTS}")
    else()
        set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/../components/retro-go/targets/esp32-s3-devkit/sdkconfig")
    endif()
endif()
list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.snes")

include(../base.cmake)

# SNES dual core. "CORE1" means the helper core, as in the upstream project: on this build the
# emulation runs on ESP32 core 1 and the helper (SPC700 + part of each picture) on core 0.
option(APU_ON_CORE1 "Emulate the SPC700 in the helper task" ON)
option(RENDER_ON_CORE1 "Split rendering between both cores" ON)
idf_build_set_property(COMPILE_DEFINITIONS "APU_ON_CORE1=$<BOOL:${APU_ON_CORE1}>" APPEND)
idf_build_set_property(COMPILE_DEFINITIONS "RENDER_ON_CORE1=$<BOOL:${RENDER_ON_CORE1}>" APPEND)

project(retro-core)
