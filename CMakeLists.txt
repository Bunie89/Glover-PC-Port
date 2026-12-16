cmake_minimum_required(VERSION 3.28)

# Native x64 PC port build.  This is deliberately separate from the top-level
# Makefile, which remains the byte-exact N64 matching build.
project(glover_port VERSION 0.1.0 LANGUAGES C)

if(MSVC AND NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "glover_port needs Clang or GCC (the decompiled C uses GNU semantics); MSVC's C frontend is not supported")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(GLOVER_PORT_SANITIZERS "Build port code with ASan+UBSan" OFF)
option(GLOVER_PORT_HEADLESS "Build without a window or audio device" ON)
option(GLOVER_PORT_TRACE "Enable deterministic frame tracing" OFF)
option(GLOVER_PORT_AUDIO "Build the audio layer" ON)
set(GLOVER_PORT_RENDERER "opengl" CACHE STRING "Renderer backend (opengl; null selects the no-op stub)")
set_property(CACHE GLOVER_PORT_RENDERER PROPERTY STRINGS opengl null)
option(GLOVER_PORT_SDL3 "Build the SDL3 host keyboard/gamepad input backend when SDL3 is found" ON)
option(GLOVER_PORT_OPENGL "Build the native OpenGL renderer when SDL3 and OpenGL headers are available" ON)

option(GLOVER_WINDOWS_PACKAGE "Use the official SDL SDK and enable the portable Windows ZIP" OFF)
if(GLOVER_WINDOWS_PACKAGE)
    if(NOT MINGW OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT GLOVER_PORT_SDL3)
        message(FATAL_ERROR "Windows packaging requires x64 MinGW with SDL3 enabled")
    endif()
    # The MSYS2 SDL build can depend on libiconv. Use SDL's self-contained
    # Windows DLL and its matching headers/import library for distribution.
    set(sdl_version 3.4.22)
    set(sdl_zip "${CMAKE_BINARY_DIR}/SDL3-devel-${sdl_version}-mingw.zip")
    file(DOWNLOAD
        "https://github.com/libsdl-org/SDL/releases/download/release-${sdl_version}/SDL3-devel-${sdl_version}-mingw.zip"
        "${sdl_zip}" TLS_VERIFY ON
        EXPECTED_HASH SHA256=18ae5d4d6fd5ee3d2f1b1333d317f849a3e0ac4dc1c607e2d8adc20a652ad24f)
    file(ARCHIVE_EXTRACT INPUT "${sdl_zip}" DESTINATION "${CMAKE_BINARY_DIR}/sdk")
    set(sdl_root "${CMAKE_BINARY_DIR}/sdk/SDL3-${sdl_version}/x86_64-w64-mingw32")
    set(SDL3_DIR "${sdl_root}/lib/cmake/SDL3")
    find_package(SDL3 ${sdl_version} EXACT CONFIG REQUIRED NO_DEFAULT_PATH)
    add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.")
elseif(GLOVER_PORT_SDL3)
    find_package(SDL3 3.2 CONFIG QUIET)
endif()
if(SDL3_FOUND)
    message(STATUS "SDL3 ${SDL3_VERSION} found: SDL3 host input backend enabled")
else()
    message(STATUS "SDL3 not found or disabled: SDL3 host input backend disabled")
endif()

find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)

set(GLOVER_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GLOVER_GENERATED_DIR}")

file(GLOB_RECURSE GLOVER_TRACKED_SOURCE_DEPS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/lib/**/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/lib/**/*.h"
)

add_custom_command(
    OUTPUT
        "${GLOVER_GENERATED_DIR}/asset_catalog.inc"
        "${GLOVER_GENERATED_DIR}/asset_addrs.h"
        "${GLOVER_GENERATED_DIR}/bss_unowned.c"
    COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/port/gen_port_assets.py"
        --root "${CMAKE_CURRENT_SOURCE_DIR}"
        --out-dir "${GLOVER_GENERATED_DIR}"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/port/gen_port_assets.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/gloverassets/gloverassets/catalog.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/gloverassets/gloverassets/archive.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/assets.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/bss_unowned.s"
        "${CMAKE_CURRENT_SOURCE_DIR}/port/bss_modeled.txt"
        ${GLOVER_TRACKED_SOURCE_DEPS}
    COMMENT "Generating port asset catalog, ROM address macros and BSS data"
    VERBATIM
)
add_custom_target(glover_port_generated
    DEPENDS
        "${GLOVER_GENERATED_DIR}/asset_catalog.inc"
        "${GLOVER_GENERATED_DIR}/asset_addrs.h"
        "${GLOVER_GENERATED_DIR}/bss_unowned.c"
)

add_library(glover_assets STATIC
    port/runtime/error.c
    port/runtime/sha1.c
    port/runtime/bytes.c
    port/runtime/rom.c
    port/runtime/asset_addrs.c
    port/assets/arena.c
    port/assets/fla2.c
    port/assets/asset_catalog.c
    port/assets/texture_bank.c
    port/assets/obj_bank.c
    port/assets/landscape.c
    port/assets/audio_bank.c
    port/assets/song.c
)
add_dependencies(glover_assets glover_port_generated)
target_include_directories(glover_assets
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/port/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/port/assets"
            "${GLOVER_GENERATED_DIR}"
)

# Shared decompiled game sources compiled natively.  The matching Makefile
# build is untouched; this target sees the port headers first and defines
# GLOVER_PORT for the narrow seams in the shared tree.
add_library(glover_game STATIC
    src/game/acostab.c
    src/game/actor.c
    src/game/anim.c
    src/game/atantab.c
    src/game/audioinit.c
    src/game/ball.c
    src/game/bullet.c
    src/game/cameo.c
    src/game/camera.c
    src/game/cheat.c
    src/game/collect.c
    src/game/collide.c
    src/game/crc.c
    src/game/debug.c
    src/game/draw.c
    src/game/game.c
    src/game/input.c
    src/game/jalloc.c
    src/game/landload.c
    src/game/levelcode.c
    src/game/levplat.c
    src/game/light.c
    src/game/lzss.c
    src/game/main.c
    src/game/maths.c
    src/game/menu.c
    src/game/messages.c
    src/game/namescr.c
    src/game/nme.c
    src/game/nmeai.c
    src/game/nmetype.c
    src/game/objbank.c
    src/game/options.c
    src/game/particle.c
    src/game/platform.c
    src/game/player.c
    src/game/prof.c
    src/game/puzzle.c
    src/game/records.c
    src/game/savegame.c
    src/game/screen.c
    src/game/sfxdata.c
    src/game/shadow.c
    src/game/slotsel.c
    src/game/sound.c
    src/game/spike.c
    src/game/texbank.c
    src/game/text.c
    src/game/title.c
    src/game/water.c
    src/game/wind.c
    src/game/worldobj.c
)
target_include_directories(glover_game
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/port/include"
           "${CMAKE_CURRENT_SOURCE_DIR}/include"
           "${GLOVER_GENERATED_DIR}"
           "${CMAKE_CURRENT_SOURCE_DIR}/lib/audiodrv/include"
           "${CMAKE_CURRENT_SOURCE_DIR}/lib/libultra/src"
           "${CMAKE_CURRENT_SOURCE_DIR}/lib/libsn/include"
)
target_compile_definitions(glover_game PUBLIC GLOVER_PORT=1)
add_dependencies(glover_game glover_port_generated)
target_compile_options(glover_game PRIVATE
    $<$<C_COMPILER_ID:GNU,Clang>:-fgnu89-inline>
    $<$<C_COMPILER_ID:GNU,Clang>:-fno-builtin>
    $<$<C_COMPILER_ID:GNU,Clang>:-fwrapv>
    $<$<C_COMPILER_ID:GNU,Clang>:-fno-strict-aliasing>
    $<$<C_COMPILER_ID:GNU,Clang>:-funsigned-char>
    $<$<C_COMPILER_ID:GNU,Clang>:-ffp-contract=off>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wall>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wextra>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-unused-parameter>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-unused-variable>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-unused-but-set-variable>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-sign-compare>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-pointer-sign>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-missing-field-initializers>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-incompatible-pointer-types>
)
if(WIN32 AND CMAKE_C_COMPILER_ID MATCHES "Clang")
    target_compile_definitions(glover_game PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

if(SDL3_FOUND)
    set(GLOVER_PORT_INPUT_HOST_SOURCES port/runtime/input_sdl.c)
else()
    set(GLOVER_PORT_INPUT_HOST_SOURCES port/runtime/input_host_stub.c)
endif()

# Native OpenGL renderer (port/render/render_gl.c).  The legacy
# GLOVER_PORT_RENDERER cache variable is accepted but no longer selects the
# backend; GLOVER_PORT_OPENGL (default ON) does, subject to SDL3 and OpenGL
# headers being available.  Otherwise the no-op stub keeps headless builds
# working.
set(GLOVER_PORT_RENDER_SOURCES port/render/asset_mesh.c)
set(GLOVER_PORT_HAVE_GL OFF)
if(GLOVER_PORT_OPENGL AND SDL3_FOUND)
    find_package(OpenGL QUIET)
    find_path(GLOVER_PORT_GL_INCLUDE_DIR GL/gl.h)
    if(OPENGL_FOUND OR (WIN32 AND GLOVER_PORT_GL_INCLUDE_DIR))
        set(GLOVER_PORT_HAVE_GL ON)
        list(APPEND GLOVER_PORT_RENDER_SOURCES port/render/render_gl.c port/render/interpolate.c)
        message(STATUS "Native OpenGL renderer enabled")
    else()
        message(STATUS "OpenGL headers not found: no-op renderer stub enabled")
    endif()
endif()
if(NOT GLOVER_PORT_HAVE_GL)
    list(APPEND GLOVER_PORT_RENDER_SOURCES port/render/render_gl_stub.c)
endif()

add_library(glover_port_game STATIC
    port/game/port_bss.c
    port/game/port_data.c
    port/game/port_assets_bridge.c
    port/game/port_camera.c
    port/game/main_port.c
    ${GLOVER_PORT_RENDER_SOURCES}
    port/audio/mixer.c
    port/audio/audio_runtime.c
    lib/audiodrv/src/sequencer.c
    lib/audiodrv/src/synth.c
    lib/libultra/src/libaudio/auxbus.c
    lib/libultra/src/libaudio/copy.c
    lib/libultra/src/libaudio/drvrnew.c
    lib/libultra/src/libaudio/env.c
    lib/libultra/src/libaudio/filter.c
    lib/libultra/src/libaudio/heapalloc.c
    lib/libultra/src/libaudio/heapinit.c
    lib/libultra/src/libaudio/load.c
    lib/libultra/src/libaudio/mainbus.c
    lib/libultra/src/libaudio/resample.c
    lib/libultra/src/libaudio/reverb.c
    lib/libultra/src/libaudio/save.c
    lib/libultra/src/libaudio/sl.c
    lib/libultra/src/libaudio/synaddplayer.c
    lib/libultra/src/libaudio/synallocfx.c
    lib/libultra/src/libaudio/synallocvoice.c
    lib/libultra/src/libaudio/synsetfxmix.c
    lib/libultra/src/libaudio/synsetpan.c
    lib/libultra/src/libaudio/synsetpitch.c
    lib/libultra/src/libaudio/synsetvol.c
    lib/libultra/src/libaudio/synstartvoice.c
    lib/libultra/src/libaudio/synstopvoice.c
    lib/libultra/src/libaudio/synthesizer.c
    port/runtime/input.c
    port/runtime/input_config.c
    port/runtime/settings.c
    ${GLOVER_PORT_INPUT_HOST_SOURCES}
    port/runtime/debug.c
    port/runtime/paths.c
    port/runtime/save.c
    port/runtime/os_shims.c
    port/runtime/sched_stubs.c
    lib/libultra/src/gu/cosf.c
    lib/libultra/src/gu/lookat.c
    lib/libultra/src/gu/lookathil.c
    lib/libultra/src/gu/mtxcatf.c
    lib/libultra/src/gu/mtxcatl.c
    lib/libultra/src/gu/mtxutil.c
    lib/libultra/src/gu/normalize.c
    lib/libultra/src/gu/perspective.c
    lib/libultra/src/gu/rotate.c
    lib/libultra/src/gu/scale.c
    lib/libultra/src/gu/sinf.c
    lib/libultra/src/gu/translate.c
    lib/libultra/src/gu/usprite.c
    lib/libultra/src/sp/clearattribute.c
    lib/libultra/src/sp/color.c
    lib/libultra/src/sp/sprite.c
    lib/libultra/src/sp/spscale.c
)
target_include_directories(glover_port_game
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/port/include"
           "${CMAKE_CURRENT_SOURCE_DIR}/include"
           "${GLOVER_GENERATED_DIR}"
           "${CMAKE_CURRENT_SOURCE_DIR}/lib/audiodrv/include"
           "${CMAKE_CURRENT_SOURCE_DIR}/lib/audiodrv/src"
           "${CMAKE_CURRENT_SOURCE_DIR}/lib/libultra/src"
           "${CMAKE_CURRENT_SOURCE_DIR}/lib/libsn/include"
)
target_compile_definitions(glover_port_game PUBLIC GLOVER_PORT=1)
if(SDL3_FOUND)
    target_link_libraries(glover_port_game PUBLIC SDL3::SDL3)
    target_compile_definitions(glover_port_game PUBLIC GLOVER_PORT_HAVE_SDL3=1)
endif()
if(WIN32)
    # The sysroot ld.bfd shipped with some MinGW installs crashes silently on
    # certain objects; prefer the ld found on PATH via -B.
    find_program(GLOVER_PORT_LD_PATH NAMES ld.bfd ld.exe ld)
    if(GLOVER_PORT_LD_PATH)
        get_filename_component(GLOVER_PORT_LD_DIR "${GLOVER_PORT_LD_PATH}" DIRECTORY)
        target_link_options(glover_port_game PUBLIC "-B${GLOVER_PORT_LD_DIR}/")
    endif()
endif()
if(GLOVER_PORT_HAVE_GL)
    target_compile_definitions(glover_port_game PUBLIC GLOVER_PORT_HAVE_GL=1)
    if(WIN32)
        target_link_libraries(glover_port_game PUBLIC opengl32)
    elseif(TARGET OpenGL::GL)
        target_link_libraries(glover_port_game PUBLIC OpenGL::GL)
    endif()
endif()
target_compile_options(glover_port_game PRIVATE
    $<$<C_COMPILER_ID:GNU,Clang>:-fgnu89-inline>
    $<$<C_COMPILER_ID:GNU,Clang>:-fno-builtin>
    $<$<C_COMPILER_ID:GNU,Clang>:-fwrapv>
    $<$<C_COMPILER_ID:GNU,Clang>:-fno-strict-aliasing>
    $<$<C_COMPILER_ID:GNU,Clang>:-funsigned-char>
    $<$<C_COMPILER_ID:GNU,Clang>:-ffp-contract=off>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wall>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wextra>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-unused-parameter>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-unused-variable>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-unused-but-set-variable>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-sign-compare>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-pointer-sign>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-missing-field-initializers>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wno-incompatible-pointer-types>
)

add_executable(glover_port
    port/app/main.c
    "${GLOVER_GENERATED_DIR}/bss_unowned.c"
)

# W1 link probe: every game and port object, including those the asset CLI
# does not reference.  Removed once the game lifecycle executable lands.
add_executable(glover_link_probe
    port/app/link_probe.c
    "${GLOVER_GENERATED_DIR}/bss_unowned.c"
)
target_link_libraries(glover_link_probe PRIVATE
    "-Wl,--whole-archive"
    glover_game
    glover_port_game
    "-Wl,--no-whole-archive"
    glover_assets
)
add_dependencies(glover_port_game glover_port_generated)
add_dependencies(glover_port glover_port_generated)
target_link_libraries(glover_port PRIVATE
    "-Wl,--start-group"
    glover_assets
    glover_game
    glover_port_game
    "-Wl,--end-group"
)
set_target_properties(glover_port PROPERTIES OUTPUT_NAME "glover")
if(GLOVER_WINDOWS_PACKAGE)
    if(NOT GLOVER_PORT_HAVE_GL OR NOT TARGET SDL3::SDL3-shared)
        message(FATAL_ERROR "Portable builds require OpenGL and shared SDL3")
    endif()
    target_link_options(glover_port PRIVATE -s -static-libgcc)
    add_custom_target(windows_zip
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/port/package_windows.py"
                "$<TARGET_FILE:glover_port>" "${sdl_root}"
        DEPENDS glover_port
        VERBATIM)
endif()
if(WIN32 AND SDL3_FOUND AND TARGET SDL3::SDL3-shared)
    add_custom_command(TARGET glover_port POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:SDL3::SDL3-shared>
                $<TARGET_FILE_DIR:glover_port>
        VERBATIM)
endif()

set(GLOVER_PORT_TARGETS glover_assets glover_port)
set(GLOVER_PORT_WARNINGS
    $<$<C_COMPILER_ID:GNU,Clang>:-Wall>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wextra>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wpedantic>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wshadow>
    $<$<C_COMPILER_ID:GNU,Clang>:-Wstrict-prototypes>
    $<$<C_COMPILER_ID:GNU,Clang>:-fno-strict-aliasing>
    $<$<C_COMPILER_ID:GNU,Clang>:-funsigned-char>
    $<$<C_COMPILER_ID:GNU,Clang>:-ffp-contract=off>
)
foreach(tgt IN LISTS GLOVER_PORT_TARGETS)
    target_compile_options(${tgt} PRIVATE ${GLOVER_PORT_WARNINGS})
    target_compile_definitions(${tgt} PRIVATE GLOVER_PORT=1)
    if(WIN32 AND CMAKE_C_COMPILER_ID MATCHES "Clang")
        # MSVC's UCRT headers deprecate standard C functions under clang.exe.
        target_compile_definitions(${tgt} PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()
endforeach()
target_compile_definitions(glover_assets PUBLIC
    GLOVER_PORT_HEADLESS=$<BOOL:${GLOVER_PORT_HEADLESS}>
    GLOVER_PORT_TRACE=$<BOOL:${GLOVER_PORT_TRACE}>
    GLOVER_PORT_AUDIO=$<BOOL:${GLOVER_PORT_AUDIO}>
)

if(GLOVER_PORT_SANITIZERS)
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND NOT WIN32)
        foreach(tgt IN LISTS GLOVER_PORT_TARGETS)
            target_compile_options(${tgt} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${tgt} PRIVATE -fsanitize=address,undefined)
        endforeach()
    elseif(CMAKE_C_COMPILER_ID MATCHES "Clang" AND WIN32)
        # clang-cl uses /fsanitize=address; MinGW Clang supports ASan only on
        # some releases, so keep UBSan enabled there.
        foreach(tgt IN LISTS GLOVER_PORT_TARGETS)
            target_compile_options(${tgt} PRIVATE -fsanitize=undefined -fno-omit-frame-pointer)
            target_link_options(${tgt} PRIVATE -fsanitize=undefined)
        endforeach()
    else()
        message(WARNING "GLOVER_PORT_SANITIZERS is not supported by this compiler in this build")
    endif()
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(glover_assets_tests
        port/tests/test_assets.c
    )
    target_link_libraries(glover_assets_tests PRIVATE glover_assets)
    target_compile_options(glover_assets_tests PRIVATE ${GLOVER_PORT_WARNINGS})
    target_compile_definitions(glover_assets_tests PRIVATE GLOVER_PORT=1)
    add_test(NAME glover_assets_unit COMMAND glover_assets_tests)

    add_executable(glover_save_tests
        port/tests/test_save.c
        port/runtime/save.c
        port/runtime/paths.c
    )
    target_include_directories(glover_save_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/port/include")
    target_compile_options(glover_save_tests PRIVATE ${GLOVER_PORT_WARNINGS})
    target_compile_definitions(glover_save_tests PRIVATE GLOVER_PORT=1)
    add_test(NAME glover_save_unit COMMAND glover_save_tests)

    add_executable(glover_audio_mixer_tests
        port/tests/test_audio_mixer.c
        port/audio/mixer.c
    )
    target_include_directories(glover_audio_mixer_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/port/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/port/audio"
    )
    target_compile_options(glover_audio_mixer_tests PRIVATE ${GLOVER_PORT_WARNINGS})
    target_compile_definitions(glover_audio_mixer_tests PRIVATE GLOVER_PORT=1)
    add_test(NAME glover_audio_mixer_unit COMMAND glover_audio_mixer_tests)

    add_executable(glover_input_tests
        port/tests/test_input.c
        port/runtime/input.c
    )
    target_include_directories(glover_input_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/port/include")
    target_compile_options(glover_input_tests PRIVATE ${GLOVER_PORT_WARNINGS})
    target_compile_definitions(glover_input_tests PRIVATE GLOVER_PORT=1)
    add_test(NAME glover_input_unit COMMAND glover_input_tests)

    add_executable(glover_camera_tests
        port/tests/test_camera.c
        port/game/port_camera.c
    )
    target_include_directories(glover_camera_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/port/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${GLOVER_GENERATED_DIR}"
    )
    target_compile_options(glover_camera_tests PRIVATE ${GLOVER_PORT_WARNINGS})
    target_compile_definitions(glover_camera_tests PRIVATE GLOVER_PORT=1)
    add_test(NAME glover_camera_unit COMMAND glover_camera_tests)

    add_executable(glover_pose_tests port/tests/test_pose.c port/render/interpolate.c)
    target_compile_options(glover_pose_tests PRIVATE ${GLOVER_PORT_WARNINGS})
    if(NOT WIN32)
        target_link_libraries(glover_pose_tests PRIVATE m)
    endif()
    add_test(NAME glover_pose_unit COMMAND glover_pose_tests)

    if(GLOVER_PORT_HAVE_GL)
        add_executable(glover_interpolation_tests port/tests/test_interpolation.c
            "${GLOVER_GENERATED_DIR}/bss_unowned.c")
        add_dependencies(glover_interpolation_tests glover_port_generated)
        target_link_libraries(glover_interpolation_tests PRIVATE
            "-Wl,--start-group" glover_assets glover_game glover_port_game "-Wl,--end-group")
        add_test(NAME glover_interpolation_gl COMMAND glover_interpolation_tests)
        set_tests_properties(glover_interpolation_gl PROPERTIES SKIP_RETURN_CODE 77)
    endif()

    add_executable(glover_input_config_tests
        port/tests/test_input_config.c
        port/runtime/input_config.c
        port/runtime/save.c
        port/runtime/paths.c
    )
    target_include_directories(glover_input_config_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/port/include")
    target_compile_options(glover_input_config_tests PRIVATE ${GLOVER_PORT_WARNINGS})
    target_compile_definitions(glover_input_config_tests PRIVATE GLOVER_PORT=1)
    add_test(NAME glover_input_config_unit COMMAND glover_input_config_tests)

    add_executable(glover_debug_tests
        port/tests/test_debug.c
        port/runtime/debug.c
        port/runtime/paths.c
    )
    target_include_directories(glover_debug_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/port/include")
    target_compile_options(glover_debug_tests PRIVATE ${GLOVER_PORT_WARNINGS})
    target_compile_definitions(glover_debug_tests PRIVATE GLOVER_PORT=1)
    add_test(NAME glover_debug_unit COMMAND glover_debug_tests)

    set(GLOVER_TEST_ROM "" CACHE FILEPATH "Optional Glover USA rev 0 ROM for the integration test")
    if(NOT GLOVER_TEST_ROM)
        if(DEFINED ENV{GLOVER_ROM} AND EXISTS "$ENV{GLOVER_ROM}")
            set(GLOVER_TEST_ROM "$ENV{GLOVER_ROM}")
        elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/baserom.us.z64")
            set(GLOVER_TEST_ROM "${CMAKE_CURRENT_SOURCE_DIR}/baserom.us.z64")
        elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/baserom.z64")
            set(GLOVER_TEST_ROM "${CMAKE_CURRENT_SOURCE_DIR}/baserom.z64")
        endif()
    endif()
    if(GLOVER_TEST_ROM AND EXISTS "${GLOVER_TEST_ROM}")
        add_test(NAME glover_assets_rom
            COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --check-assets)
        set_tests_properties(glover_assets_rom PROPERTIES TIMEOUT 120)
        add_test(NAME glover_assets_python_parity
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/port/verify_asset_parity.py"
                --rom "${GLOVER_TEST_ROM}"
                --exe "$<TARGET_FILE:glover_port>"
                --root "${CMAKE_CURRENT_SOURCE_DIR}")
        set_tests_properties(glover_assets_python_parity PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_headless_boot
            COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --save-dir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/boot"
                    --game --frames 120)
        set_tests_properties(glover_game_headless_boot PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_level_hub
            COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --save-dir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/hub"
                    --game --level 0 --frames 120)
        set_tests_properties(glover_game_level_hub PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_level_atlantis
            COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --save-dir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/atlantis"
                    --game --level 12 --frames 120)
        set_tests_properties(glover_game_level_atlantis PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_level_demo_record
            COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --save-dir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/demo"
                    --game --level 39 --frames 120)
        set_tests_properties(glover_game_level_demo_record PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_level_space_boss
            COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --save-dir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/spaceboss"
                    --game --level 40 --frames 120)
        set_tests_properties(glover_game_level_space_boss PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_level_cutscene
            COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --save-dir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/cutscene"
                    --game --level 46 --frames 120)
        set_tests_properties(glover_game_level_cutscene PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_level_tips
            COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --save-dir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/tips"
                    --game --level 9 --frames 240)
        set_tests_properties(glover_game_level_tips PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_level_outro
            COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --save-dir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/outro"
                    --game --level 47 --frames 1200)
        set_tests_properties(glover_game_level_outro PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_scripted_input
            COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --save-dir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/input"
                    --input "${CMAKE_CURRENT_SOURCE_DIR}/tools/demotest/inputs/practice.txt"
                    --game --level 9 --frames 240)
        set_tests_properties(glover_game_scripted_input PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_new_game_save
            COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/port/verify_newgame_save.py"
                    --exe "$<TARGET_FILE:glover_port>"
                    --rom "${GLOVER_TEST_ROM}"
                    --root "${CMAKE_CURRENT_SOURCE_DIR}"
                    --workdir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/newgame")
        set_tests_properties(glover_game_new_game_save PROPERTIES TIMEOUT 120)
        add_test(NAME glover_game_save_recovery
            COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/port/verify_save_recovery.py"
                    --exe "$<TARGET_FILE:glover_port>"
                    --rom "${GLOVER_TEST_ROM}"
                    --root "${CMAKE_CURRENT_SOURCE_DIR}"
                    --workdir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/recovery")
        set_tests_properties(glover_game_save_recovery PROPERTIES TIMEOUT 120)
        if(SDL3_FOUND)
            add_test(NAME glover_game_host_input_init
                COMMAND glover_port --rom "${GLOVER_TEST_ROM}" --save-dir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/hostinput"
                        --host-input --config "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/missing-input-config.ini"
                        --game --frames 5)
            set_tests_properties(glover_game_host_input_init PROPERTIES TIMEOUT 120)
            if(GLOVER_PORT_HAVE_GL)
                add_test(NAME glover_game_ui_settings
                    COMMAND "${Python3_EXECUTABLE}"
                            "${CMAKE_CURRENT_SOURCE_DIR}/tools/port/verify_ui_settings.py"
                            --exe "$<TARGET_FILE:glover_port>"
                            --rom "${GLOVER_TEST_ROM}"
                            --root "${CMAKE_CURRENT_SOURCE_DIR}"
                            --workdir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/ui")
                set_tests_properties(glover_game_ui_settings PROPERTIES TIMEOUT 180)
                add_test(NAME glover_game_widescreen_renderer
                    COMMAND "${Python3_EXECUTABLE}"
                            "${CMAKE_CURRENT_SOURCE_DIR}/tools/port/verify_widescreen.py"
                            --exe "$<TARGET_FILE:glover_port>"
                            --rom "${GLOVER_TEST_ROM}"
                            --workdir "${CMAKE_CURRENT_BINARY_DIR}/ctest-save/widescreen")
                set_tests_properties(glover_game_widescreen_renderer PROPERTIES TIMEOUT 180)
            endif()
        endif()
        set(GLOVER_GAME_TEST_NAMES
            glover_game_headless_boot
            glover_game_level_hub
            glover_game_level_atlantis
            glover_game_level_demo_record
            glover_game_level_space_boss
            glover_game_level_cutscene
            glover_game_level_tips
            glover_game_level_outro
            glover_game_scripted_input
            glover_game_new_game_save
            glover_game_save_recovery
        )
        if(SDL3_FOUND)
            list(APPEND GLOVER_GAME_TEST_NAMES glover_game_host_input_init)
            if(GLOVER_PORT_HAVE_GL)
                list(APPEND GLOVER_GAME_TEST_NAMES
                    glover_game_ui_settings glover_game_widescreen_renderer)
            endif()
        endif()
        foreach(_game_test IN LISTS GLOVER_GAME_TEST_NAMES)
            set_tests_properties(${_game_test} PROPERTIES
                ENVIRONMENT "GLOVER_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/ctest-data/${_game_test}")
        endforeach()
    else()
        message(STATUS "No baserom.us.z64/GLOVER_ROM found; ROM integration test not registered")
    endif()
endif()

# POSIX systems need libm for the host-side maths used by the camera rig,
# renderer and tests; Windows links the maths functions from the CRT.
if(NOT WIN32)
    target_link_libraries(glover_port PRIVATE m)
    target_link_libraries(glover_link_probe PRIVATE m)
    if(BUILD_TESTING)
        foreach(_math_test IN ITEMS
                glover_assets_tests
                glover_save_tests
                glover_audio_mixer_tests
                glover_input_tests
                glover_camera_tests
                glover_pose_tests
                glover_interpolation_tests
                glover_input_config_tests
                glover_debug_tests)
            if(TARGET ${_math_test})
                target_link_libraries(${_math_test} PRIVATE m)
            endif()
        endforeach()
    endif()
endif()
