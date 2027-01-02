cmake_minimum_required(VERSION 3.20)
project(vpod_windows LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_executable(vpod-win WIN32
    src/vpod_win.c
    src/vpod_play.c
    ../../firmware/poc/vpod-calendar.c
    src/vpod_wasapi.c
    src/vpod_sync.c
    src/vpod_extensions.c
    src/vpod_battery.c
    src/vpod_input.c
    src/vpod_win32_shim.c
    src/vpod_gaming.c
    src/vpod_media.c
    src/vpod_smtc.c
    src/vpod_forks.c
    src/vpod_install.c
)

option(VPOD_STORE_BUILD "Build Store edition (Rockbox UI Simulator, no bundled Apple firmware)" OFF)

target_include_directories(vpod-win PRIVATE src ../../firmware/poc)
target_compile_definitions(vpod-win PRIVATE
    WIN32_LEAN_AND_MEAN
    _WIN32_WINNT=0x0A00
    _CRT_SECURE_NO_WARNINGS
    VPOD_STORE_BUILD=$<BOOL:${VPOD_STORE_BUILD}>
)

target_link_libraries(vpod-win PRIVATE
    comdlg32
    dwmapi
    advapi32
    ole32
    uuid
    avrt
    gdi32
    user32
    shell32
    runtimeobject
    windowsapp
)

# Engine for the WinUI 3 shell (platform/windows/winui): the same runner,
# audio, input and host services behind the C ABI in src/vpod_engine.h.
add_library(vpod-engine SHARED
    src/vpod_engine.c
    src/vpod_input.c
    src/vpod_gaming.c
    src/vpod_media.c
    src/vpod_play.c
    src/vpod_smtc.c
    src/vpod_forks.c
    src/vpod_install.c
    src/vpod_battery.c
    src/vpod_extensions.c
    src/vpod_sync.c
    src/vpod_wasapi.c
    src/vpod_win32_shim.c
)
target_include_directories(vpod-engine PRIVATE src ../../firmware/runner ../../firmware/poc)
target_compile_definitions(vpod-engine PRIVATE
    WIN32_LEAN_AND_MEAN
    _WIN32_WINNT=0x0A00
    _CRT_SECURE_NO_WARNINGS
)
target_link_libraries(vpod-engine PRIVATE
    ole32
    uuid
    advapi32
    user32
    runtimeobject
    windowsapp
)
if(MINGW)
    target_link_libraries(vpod-engine PRIVATE m)
endif()

# Portable host tests (POSIX build machines: macOS/Linux). The same sources
# cross-compile with MinGW for syntax and warning coverage.
if(NOT WIN32)
enable_testing()
foreach(t input play battery gaming media forks install)
    add_executable(test-${t} test-${t}.c)
    if(t STREQUAL "input")
        target_sources(test-${t} PRIVATE src/vpod_input.c)
        target_link_libraries(test-${t} PRIVATE m)
    elseif(t STREQUAL "play")
        target_sources(test-${t} PRIVATE src/vpod_play.c)
        target_link_libraries(test-${t} PRIVATE m)
    elseif(t STREQUAL "battery")
        target_sources(test-${t} PRIVATE src/vpod_battery.c)
        target_link_libraries(test-${t} PRIVATE m)
    elseif(t STREQUAL "gaming")
        target_sources(test-${t} PRIVATE src/vpod_gaming.c src/vpod_input.c)
        target_link_libraries(test-${t} PRIVATE m)
    elseif(t STREQUAL "media")
        target_sources(test-${t} PRIVATE src/vpod_media.c)
        target_link_libraries(test-${t} PRIVATE m)
    elseif(t STREQUAL "forks")
        target_sources(test-${t} PRIVATE src/vpod_forks.c)
    elseif(t STREQUAL "install")
        target_sources(test-${t} PRIVATE src/vpod_install.c)
    endif()
    target_include_directories(test-${t} PRIVATE src)
    add_test(NAME ${t} COMMAND test-${t})
endforeach()
else()
enable_testing()
add_executable(test-store test-store.c)
add_test(NAME store COMMAND test-store)
endif()

# Optional: build the shared Classic runner target using the Win32 POSIX shim.
option(VPOD_BUILD_RUNNER "Build firmware/runner with Win32 compatibility shim" OFF)
if(VPOD_BUILD_RUNNER)
    set(RUNNER_DIR "${CMAKE_SOURCE_DIR}/../../firmware/runner")
    add_executable(vpod-runner
        ${RUNNER_DIR}/acc.c
        ${RUNNER_DIR}/armemu.c
        ${RUNNER_DIR}/cable.c
        ${RUNNER_DIR}/cpu.c
        ${RUNNER_DIR}/dev_arc.c
        ${RUNNER_DIR}/dev_backlight.c
        ${RUNNER_DIR}/dev_bcm.c
        ${RUNNER_DIR}/dev_dma.c
        ${RUNNER_DIR}/dev_dwc2.c
        ${RUNNER_DIR}/dev_gpio.c
        ${RUNNER_DIR}/dev_i2c.c
        ${RUNNER_DIR}/dev_i2s.c
        ${RUNNER_DIR}/dev_ide.c
        ${RUNNER_DIR}/dev_soc.c
        ${RUNNER_DIR}/dev_usb.c
        ${RUNNER_DIR}/disk_extent.c
        ${RUNNER_DIR}/dock.c
        ${RUNNER_DIR}/dram_backing.c
        ${RUNNER_DIR}/frameout.c
        ${RUNNER_DIR}/hle.c
        ${RUNNER_DIR}/hostprof.c
        ${RUNNER_DIR}/image_patch.c
        ${RUNNER_DIR}/interp.c
        ${RUNNER_DIR}/jit.c
        ${RUNNER_DIR}/jobs.c
        ${RUNNER_DIR}/machine.c
        ${RUNNER_DIR}/main.c
        ${RUNNER_DIR}/media.c
        ${RUNNER_DIR}/privtrap.c
        ${RUNNER_DIR}/pv.c
        ${RUNNER_DIR}/rb_root.c
        ${RUNNER_DIR}/s5l8702.c
        ${RUNNER_DIR}/alac.c
        ${RUNNER_DIR}/uartc.c
        ${RUNNER_DIR}/usb_bridge.c
        ${RUNNER_DIR}/usb_bridge_dwc2.c
        ${RUNNER_DIR}/usb_classic.c
        ${RUNNER_DIR}/usb_role.c
        ${RUNNER_DIR}/vcpu.c
        ${RUNNER_DIR}/vdisk.c
        ${RUNNER_DIR}/video.c
        ${RUNNER_DIR}/vpu.c
        src/vpod_win32_shim.c
    )
    target_include_directories(vpod-runner PRIVATE ${RUNNER_DIR} src)
    target_compile_definitions(vpod-runner PRIVATE _FILE_OFFSET_BITS=64)
endif()
