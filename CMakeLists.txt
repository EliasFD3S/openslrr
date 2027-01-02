cmake_minimum_required(VERSION 3.21)
project(slrr_host LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
   (WIN32 AND (NOT MSVC OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID MATCHES "^(x64|ARM64)$")) OR
   (NOT WIN32 AND NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|Darwin)$"))
  message(FATAL_ERROR "OpenSLRR requires 64-bit Linux, macOS or Windows with MSVC (Visual Studio -A x64 or -A ARM64).")
endif()

# Visual Studio compiles the files of one project one after the other unless
# /MP is set, which left most cores idle. It covers bgfx.cmake's targets too.
# SLRR_COMPILE_JOBS caps the cl.exe processes per project; empty uses every core.
set(SLRR_COMPILE_JOBS "" CACHE STRING "cl.exe processes per project (/MP<n>); empty uses all logical processors")
if(MSVC)
  string(APPEND CMAKE_C_FLAGS " /MP${SLRR_COMPILE_JOBS}")
  string(APPEND CMAKE_CXX_FLAGS " /MP${SLRR_COMPILE_JOBS}")
  set(SLRR_UTF8 /utf-8)
  set(SLRR_TEST_FLAGS /W3 /utf-8)
  set(SLRR_PRECISE /fp:precise)
else()
  set(SLRR_PRECISE -ffp-contract=off -fno-fast-math)
endif()
# SDL_mixer caches this during configuration. Set the same default before
# creating any targets so the next configure keeps the original build flags.
if(NOT WIN32)
  option(CMAKE_POSITION_INDEPENDENT_CODE "Build position-independent code" ON)
endif()
find_package(Threads REQUIRED)
include(FetchContent)
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

add_library(slrr_files STATIC src/platform/game_path.cpp)
target_include_directories(slrr_files PUBLIC include)
target_compile_options(slrr_files PRIVATE ${SLRR_UTF8})

add_library(slrr_script_compiler STATIC
  third_party/slrrc/classes.cpp third_party/slrrc/classfile.cpp
  third_party/slrrc/decl.cpp third_party/slrrc/diag.cpp
  third_party/slrrc/emit.cpp third_party/slrrc/floatlit.cpp
  third_party/slrrc/install.cpp third_party/slrrc/packs.cpp
  third_party/slrrc/parser.cpp third_party/slrrc/pool.cpp
  third_party/slrrc/scanner.cpp third_party/slrrc/slrrc.cpp
  third_party/slrrc/write.cpp)
set_target_properties(slrr_script_compiler PROPERTIES CXX_STANDARD 17)
target_include_directories(slrr_script_compiler PUBLIC third_party/slrrc)
target_link_libraries(slrr_script_compiler PUBLIC slrr_files)
target_compile_options(slrr_script_compiler PRIVATE ${SLRR_UTF8} ${SLRR_PRECISE})

add_executable(compile_game_sources tools/compile_game_sources.cpp
  src/jvm/script_compiler.cpp src/jvm/tufa.cpp)
target_link_libraries(compile_game_sources PRIVATE slrr_script_compiler)
target_include_directories(compile_game_sources PRIVATE include)
target_compile_options(compile_game_sources PRIVATE ${SLRR_UTF8})

# Physics Lab (#380) builds the solver separately. Keep its rounding consistent
# with the runtime and the standalone physics tests.
add_executable(physics_lab tools/physics_lab.cpp
  src/physics/vehicle_dynamics.cpp src/physics/tire_model.cpp src/physics/steering_feedback.cpp
  src/physics/brake_system.cpp src/physics/tyre_thermal.cpp
  src/physics/suspension_geometry.cpp src/physics/dyno_model.cpp
  src/physics/ror_soft_body.cpp)
target_include_directories(physics_lab PRIVATE include)
target_compile_options(physics_lab PRIVATE ${SLRR_UTF8} ${SLRR_PRECISE})

# Stock car normals (#593): rewrites the meshes shipped in patch/cars.
add_executable(scx_smooth_normals tools/scx_smooth_normals.cpp
  src/resources/scx_mesh.cpp src/platform/job_system.cpp)
target_include_directories(scx_smooth_normals PRIVATE include)
target_compile_features(scx_smooth_normals PRIVATE cxx_std_20)
target_link_libraries(scx_smooth_normals PRIVATE slrr_files Threads::Threads)
target_compile_options(scx_smooth_normals PRIVATE ${SLRR_UTF8})

# The shipped camera.cfg (#561) is also built in, for a game without the file.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/patch/system/camera.cfg" SLRR_CAMERA_CFG)
configure_file(src/resources/camera_config_default.hpp.in
  "${CMAKE_BINARY_DIR}/generated/camera_config_default.hpp" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/patch/system/camera.cfg")

# Compile the production VM, platform and renderer once. Integration tests
# link the very same objects as the executable, without a second main().
add_executable(slrr_host src/main.cpp)
if(WIN32)
  # The host, compiler and load/save code pass UTF-8 paths through the
  # narrow Windows runtime as well as std::filesystem.
  target_sources(slrr_host PRIVATE src/platform/openslrr.manifest)
  target_sources(compile_game_sources PRIVATE src/platform/openslrr.manifest)
endif()
add_library(slrr_runtime OBJECT
  src/jvm/script_compiler.cpp
  src/platform/game_root.cpp
  src/platform/frame_profiler.cpp
  src/platform/thread_placement.cpp
  src/platform/host_input.cpp
  src/platform/host_input_devices.cpp
  src/platform/host_clipboard.cpp
  src/platform/host_audio.cpp
  src/platform/audio_reverb.cpp
  src/platform/host_sfx.cpp
  src/platform/host_music.cpp
  src/platform/host_game_options.cpp
  src/platform/host_options_json.cpp
  src/platform/host_cursor.cpp
  src/platform/job_system.cpp
  src/platform/step_team.cpp
  src/platform/debug_stats.cpp
  src/platform/crash_dump.cpp
  src/platform/video_cinepak.cpp
  src/platform/video_fmv.cpp
  src/platform/video_fmv_vlc.cpp
  src/natives/native_registry.cpp
  src/natives/natives_boot.cpp
  src/natives/natives_io.cpp
  src/natives/save_json.cpp
  src/natives/natives_lang.cpp
  src/natives/natives_osd.cpp
  src/natives/natives_physicsref.cpp
  src/natives/natives_gameref.cpp
  src/natives/natives_renderref.cpp
  src/natives/natives_resref.cpp
  src/natives/natives_script.cpp
  src/natives/natives_weather.cpp
  src/natives/natives_painter.cpp
  src/natives/natives_lights.cpp
  src/natives/natives_particles.cpp
  src/ui/osd_registry.cpp
  src/ui/osd_script.cpp
  src/ui/ui_time.cpp
  src/render/bgfx_backend.cpp
  src/render/slrr_font.cpp
  src/resources/rpk_index.cpp
  src/resources/script_cfg.cpp
  src/resources/scene_sun.cpp
  src/resources/weather.cpp
  src/resources/part_config.cpp
  src/resources/part_runtime.cpp
  src/resources/skid_marks.cpp
  src/resources/particle_cloud.cpp
  src/resources/surface_effects.cpp
  src/resources/script_particles.cpp
  src/resources/water.cpp
  src/resources/pedestrian_lines.cpp
  src/formats/walk.cpp
  src/formats/rest.cpp
  src/formats/trc.cpp
  src/formats/skeleton_text.cpp
  src/formats/matrixdata.cpp
  src/resources/gameref.cpp
  src/resources/camera_config.cpp
  src/resources/camera_director.cpp
  src/resources/script_lights.cpp
  src/resources/light_resource.cpp
  src/resources/ground_surface.cpp
  src/resources/scene_instances.cpp
  src/resources/scene_ambience.cpp
  src/resources/scene_triggers.cpp
  src/resources/trigger_volume.cpp
  src/resources/road_routes.cpp
  src/resources/race_runtime.cpp
  src/resources/race_brain.cpp
  src/resources/traffic_runtime.cpp
  src/resources/scx_mesh.cpp
  src/resources/skeleton.cpp
  src/resources/character.cpp
  src/resources/dds_image.cpp
  src/resources/ptx_image.cpp
  src/resources/paint_texture.cpp
  src/jvm/tufa.cpp
  src/jvm/tree_eval.cpp
  src/jvm/jvm.cpp
  src/jvm/gc.cpp
  src/jvm/script_threads.cpp
  src/boot/section_machine.cpp
  src/boot/mainloop.cpp
  src/boot/script_events.cpp
  src/boot/boot.cpp
  src/boot/drive_path.cpp
  src/physics/sl2_pacejka.cpp
  src/physics/tire_model.cpp
  src/physics/steering_feedback.cpp
  src/physics/dyno_model.cpp
  src/physics/vehicle_dynamics.cpp
  src/physics/brake_system.cpp
  src/physics/tyre_thermal.cpp
  src/physics/vehicle_contacts.cpp
  src/physics/scene_collision.cpp
  src/physics/deformation_cage.cpp
  src/physics/ror_soft_body.cpp
  src/physics/crash_structure.cpp
  src/physics/mass_properties.cpp
  src/physics/wheel_mount.cpp
  src/physics/suspension_geometry.cpp
  src/physics/flap_hinge.cpp
)

if(WIN32)
  target_sources(slrr_host PRIVATE slrr_host.rc)
endif()

# Refresh Git metadata before any host source compiles on every generator.
# write_version.cmake preserves the header timestamp when its content is unchanged.
set(SLRR_VERSION_H "${CMAKE_BINARY_DIR}/generated/slrr_version.h")
add_custom_target(slrr_version ALL
  BYPRODUCTS "${SLRR_VERSION_H}"
  COMMAND "${CMAKE_COMMAND}"
          "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}"
          "-DOUT=${SLRR_VERSION_H}"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/write_version.cmake"
  VERBATIM)
add_dependencies(slrr_host slrr_version)
# Rebuild the window-title consumer in the same invocation when Git metadata changes.
set_property(SOURCE src/boot/boot.cpp APPEND PROPERTY
  OBJECT_DEPENDS "${SLRR_VERSION_H}")

target_include_directories(slrr_host PRIVATE include)
target_link_libraries(slrr_host PRIVATE slrr_runtime)
add_dependencies(slrr_runtime slrr_version)
target_include_directories(slrr_runtime PUBLIC include PRIVATE "${CMAKE_BINARY_DIR}/generated")
# An implicit fused multiply-add rounds once. On targets with FMA that
# changes the scene transforms and eventually the traffic poses (#55).
# Use the same rounding for inline math in consumers of the runtime.
target_compile_options(slrr_runtime PUBLIC ${SLRR_PRECISE})

# Vehicle solver rate (#380): 1000 Hz on the free-running physics thread.
# --physics-hz changes it at run time; any rate from 60 Hz works (a 60 Hz host
# tick runs floor((n+1) f / 60) - floor(n f / 60) solver steps when frame-locked).
set(SLRR_VEHICLE_PHYSICS_HZ 1000 CACHE STRING "Vehicle solver rate (Hz)")
if(SLRR_VEHICLE_PHYSICS_HZ LESS 60)
  message(FATAL_ERROR "SLRR_VEHICLE_PHYSICS_HZ must be at least 60")
endif()
target_compile_definitions(slrr_runtime PUBLIC SLRR_VEHICLE_PHYSICS_HZ=${SLRR_VEHICLE_PHYSICS_HZ})

# The standard headers most sources include, parsed once instead of per file.
target_precompile_headers(slrr_runtime PRIVATE
  <algorithm> <array> <chrono> <cmath> <cstdint> <cstdio> <cstring> <filesystem>
  <fstream> <functional> <memory> <optional> <string> <unordered_map> <vector>)

if(MSVC)
  target_compile_options(slrr_host PRIVATE /W3 /utf-8)
  target_compile_definitions(slrr_host PRIVATE _CRT_SECURE_NO_WARNINGS)
  target_compile_options(slrr_runtime PRIVATE /W3 /utf-8)
  target_compile_definitions(slrr_runtime PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

if(WIN32)
  # strmiids = DirectShow GUIDs for FMV (GfxEngine.openVideo).
  # vfw32 = AVIFile fallback; stock Cinepak PCM is mixed through SDL3_mixer.
  target_link_libraries(slrr_runtime PUBLIC user32 gdi32 opengl32 winmm ole32
                                          oleaut32 strmiids vfw32)
else()
  target_sources(slrr_runtime PRIVATE src/platform/desktop_window.cpp)
  # The interpreter suspends nested native calls on the host thread.
  # Build for the chosen macOS deployment target instead of requiring a
  # prebuilt Homebrew library that may use newer operating system symbols.
  if(NOT APPLE)
    # Some C++ libraries support only integers or only one direction.
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles([=[
      #include <charconv>
      int main() {
        const char text[] = "1.25";
        float value;
        char out[64];
        if (std::from_chars(text, text + 4, value).ptr != text + 4) return 1;
        return std::to_chars(out, out + sizeof(out), value).ec != std::errc{};
      }
    ]=] SLRR_HAVE_FLOAT_CHARCONV)
  endif()
  set(_slrr_boost_chars OFF)
  set(_slrr_boost_components context)
  set(_slrr_boost_min 1.70)
  if(APPLE OR NOT SLRR_HAVE_FLOAT_CHARCONV)
    list(APPEND _slrr_boost_components charconv)
    set(_slrr_boost_min 1.85)
    set(_slrr_boost_chars ON)
  endif()
  option(SLRR_FETCH_BOOST "Build pinned Boost libraries from source" ${_slrr_boost_chars})
  if(SLRR_FETCH_BOOST)
    set(BOOST_INCLUDE_LIBRARIES "${_slrr_boost_components}")
    set(BOOST_SKIP_INSTALL_RULES ON)
    if(APPLE AND CMAKE_OSX_ARCHITECTURES)
      # Boost otherwise picks the build machine's assembly. Its combined
      # Mach-O entry points select the right implementation per target slice.
      set(BOOST_CONTEXT_ARCHITECTURE combined CACHE STRING "Boost.Context architecture")
      set(BOOST_CONTEXT_ABI sysv CACHE STRING "Boost.Context ABI")
    endif()
    set(_slrr_shared_libs "${BUILD_SHARED_LIBS}")
    set(BUILD_SHARED_LIBS OFF)
    FetchContent_Declare(Boost
      URL https://github.com/boostorg/boost/releases/download/boost-1.89.0/boost-1.89.0-cmake.tar.xz
      URL_HASH SHA256=67acec02d0d118b5de9eb441f5fb707b3a1cdd884be00ca24b9a73c995511f74)
    FetchContent_MakeAvailable(Boost)
    set(BUILD_SHARED_LIBS "${_slrr_shared_libs}")
  else()
    set(Boost_USE_STATIC_LIBS ON)
    find_package(Boost ${_slrr_boost_min} CONFIG REQUIRED COMPONENTS ${_slrr_boost_components})
  endif()
  if(_slrr_boost_chars)
    add_library(slrr_charconv INTERFACE)
    target_link_libraries(slrr_charconv INTERFACE Boost::charconv)
    target_compile_definitions(slrr_charconv INTERFACE SLRR_USE_BOOST_CHARCONV)
    target_link_libraries(slrr_runtime PUBLIC slrr_charconv)
  endif()
  target_link_libraries(slrr_runtime PUBLIC Boost::context)
endif()
target_link_libraries(slrr_runtime PUBLIC Threads::Threads)

# The existing Win32 window stays native. SDL owns the other desktop windows.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_AUDIO ON CACHE BOOL "" FORCE)
# Haptics drive force feedback wheels (DirectInput constant force and damper).
set(SDL_HAPTIC ON CACHE BOOL "" FORCE)
if(WIN32)
  set(SDL_VIDEO OFF CACHE BOOL "" FORCE)
else()
  set(SDL_VIDEO ON CACHE BOOL "" FORCE)
endif()
foreach(_slrr_sdl_subsystem IN ITEMS GPU RENDER CAMERA POWER SENSOR DIALOG)
  set(SDL_${_slrr_sdl_subsystem} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_Declare(SDL3
  URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
  URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f)
# SDL gates this probe on audio/video's SDL_DIRECTX option. Keep the explicit
# check so wheels, pedals and shifters never silently lose DirectInput.
if(WIN32)
  include(CheckIncludeFileCXX)
  check_include_file_cxx(dinput.h HAVE_DINPUT_H)
  if(NOT HAVE_DINPUT_H)
    message(FATAL_ERROR "SDL peripheral input requires dinput.h from the Windows SDK.")
  endif()
endif()
FetchContent_MakeAvailable(SDL3)
target_link_libraries(slrr_runtime PUBLIC SDL3::SDL3-static)

# SDL3_mixer mixes effects, music and stock Cinepak PCM. Only its built-in
# WAV and dr_mp3 decoders are used: the release tarball has no vendored
# libraries, and the game ships WAV effects and MP3/WAV music.
set(SDLMIXER_VENDORED OFF CACHE BOOL "" FORCE)
set(SDLMIXER_INSTALL OFF CACHE BOOL "" FORCE)
set(SDLMIXER_TESTS OFF CACHE BOOL "" FORCE)
set(SDLMIXER_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDLMIXER_DEPS_SHARED OFF CACHE BOOL "" FORCE)
foreach(_slrr_mixer_codec IN ITEMS AIFF VOC AU FLAC GME MOD MIDI OPUS VORBIS_STB
    VORBIS_VORBISFILE VORBIS_TREMOR WAVPACK MP3_MPG123)
  set(SDLMIXER_${_slrr_mixer_codec} OFF CACHE BOOL "" FORCE)
endforeach()
set(SDLMIXER_WAVE ON CACHE BOOL "" FORCE)
set(SDLMIXER_MP3 ON CACHE BOOL "" FORCE)
set(SDLMIXER_MP3_DRMP3 ON CACHE BOOL "" FORCE)
# SDL3_mixer follows BUILD_SHARED_LIBS; build it static without changing the
# value seen by later subprojects.
set(_slrr_shared_libs "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF)
FetchContent_Declare(SDL3_mixer
  URL https://github.com/libsdl-org/SDL_mixer/releases/download/release-3.2.4/SDL3_mixer-3.2.4.tar.gz
  URL_HASH SHA256=182a07c745375e113dc740d43964ff21b0be29f29f59876c4dbc4db3d32f6901)
FetchContent_MakeAvailable(SDL3_mixer)
set(BUILD_SHARED_LIBS "${_slrr_shared_libs}")
target_link_libraries(slrr_runtime PUBLIC SDL3_mixer::SDL3_mixer)

# bgfx is the game's renderer.
set(BGFX_BUILD_TOOLS ON CACHE BOOL "" FORCE)
set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL OFF CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS OFF CACHE BOOL "" FORCE)

# shaderc (with glslang, SPIRV-Tools and Tint) is most of bgfx's build time and
# is identical for every checkout. When SLRR_TOOLS_CACHE_DIR (or the environment
# variable of that name) is set, it is built once into that directory and every
# checkout reuses it. Otherwise shaderc is built in this build tree.
set(SLRR_TOOLS_CACHE_DIR "" CACHE PATH "Directory shared between checkouts for prebuilt tools (shaderc); empty builds them locally")
if(NOT SLRR_TOOLS_CACHE_DIR AND DEFINED ENV{SLRR_TOOLS_CACHE_DIR})
  set(SLRR_TOOLS_CACHE_DIR "$ENV{SLRR_TOOLS_CACHE_DIR}")
endif()
if(SLRR_TOOLS_CACHE_DIR)
  set(BGFX_BUILD_TOOLS_SHADER OFF CACHE BOOL "" FORCE)
else()
  set(BGFX_BUILD_TOOLS_SHADER ON CACHE BOOL "" FORCE)
endif()
# bgfx comes from OpenSLRR's fork (#717): the upstream commit bgfx.cmake pins,
# plus the Vulkan renderer patches listed in docs/rendering/backend.md. The
# first FetchContent_Declare of a name wins, so bgfx.cmake's own bgfx pin is
# not used. bx and bimg stay on bgfx.cmake's pins.
set(SLRR_BGFX_REPOSITORY "https://github.com/EliasFD3S/bgfx.git")
set(SLRR_BGFX_COMMIT "6c1255617f7b53b4a15c7ae8c838b51c6dc73401")
# The upstream commit the fork branches from. The shared shaderc is keyed by
# it and by the fork's changes outside src/renderer_*, which shaderc does not
# compile, so renderer patches reuse the cached shaderc.
set(SLRR_BGFX_UPSTREAM "fe9bbdec66110f8626b9251a4947fc336ac3f62c")
# Ordinary builds use small pinned archives. Shared shaderc builds need
# Git history for their cache key. Local checkouts and source overrides
# still take precedence over downloads in both modes.
if(SLRR_TOOLS_CACHE_DIR)
  FetchContent_Declare(bgfx
    GIT_REPOSITORY "${SLRR_BGFX_REPOSITORY}"
    GIT_TAG "${SLRR_BGFX_COMMIT}")
else()
  FetchContent_Declare(bgfx
    URL "https://codeload.github.com/EliasFD3S/bgfx/tar.gz/${SLRR_BGFX_COMMIT}"
    URL_HASH SHA256=eb2ea003af1b9e32fc1e8bf2bd4b9ea43066d224108dfd4480d309dd9dafc2f1)
  FetchContent_Declare(bimg
    URL https://codeload.github.com/bkaradzic/bimg/tar.gz/9bfbd6493b48a15238f2d1374a718ec026524515
    URL_HASH SHA256=b531e97fa5db1060a11b9831dedc7c9a5190eab4fcf3b3c9553b64d0f66596b0)
  FetchContent_Declare(bx
    URL https://codeload.github.com/bkaradzic/bx/tar.gz/0e5bbca6878000f6371c65c53fe06f6f0ae87ca9
    URL_HASH SHA256=948f777092e1dc60dcc9d77dacc570617542d652426f8fddbcf98d5cf647ce53)
endif()
set(_slrr_bgfx_cmake_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/bgfx.cmake")
if(EXISTS "${_slrr_bgfx_cmake_dir}/CMakeLists.txt")
  add_subdirectory(third_party/bgfx.cmake EXCLUDE_FROM_ALL)
else()
  FetchContent_Declare(bgfx_cmake
    URL https://codeload.github.com/bkaradzic/bgfx.cmake/tar.gz/5ea74ee66662daef4089695846d6322da0dde94e
    URL_HASH SHA256=416502f8ecaa060f775922c28d0c26d16d48412ffabd0e3c4f6dda7a8248cfb7)
  FetchContent_MakeAvailable(bgfx_cmake)
  set(_slrr_bgfx_cmake_dir "${bgfx_cmake_SOURCE_DIR}")
  set_property(DIRECTORY "${_slrr_bgfx_cmake_dir}" PROPERTY EXCLUDE_FROM_ALL TRUE)
endif()
find_package(Git QUIET)
# FETCHCONTENT_SOURCE_DIR_BGFX or an in-tree third_party/bgfx.cmake/bgfx
# bypass the pin: refuse a checkout at another commit, which would silently
# build without the fork's patches. SLRR_BGFX_ANY_COMMIT builds it anyway, for
# A/B runs against upstream bgfx.
option(SLRR_BGFX_ANY_COMMIT "Build a bgfx checkout that is not at the pinned fork commit (A/B runs)" OFF)
get_directory_property(_slrr_bgfx_dir
  DIRECTORY "${_slrr_bgfx_cmake_dir}"
  DEFINITION BGFX_DIR)
if(GIT_FOUND AND EXISTS "${_slrr_bgfx_dir}/.git")
  execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${_slrr_bgfx_dir}" rev-parse HEAD
    OUTPUT_VARIABLE _slrr_bgfx_rev RESULT_VARIABLE _slrr_bgfx_rev_result OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(_slrr_bgfx_rev_result EQUAL 0 AND NOT _slrr_bgfx_rev STREQUAL SLRR_BGFX_COMMIT)
    if(SLRR_BGFX_ANY_COMMIT)
      message(WARNING "Building bgfx ${_slrr_bgfx_rev} from ${_slrr_bgfx_dir}, not the pinned fork commit ${SLRR_BGFX_COMMIT}")
    else()
      message(FATAL_ERROR "bgfx at ${_slrr_bgfx_dir} is at ${_slrr_bgfx_rev}, not the pinned fork commit "
        "${SLRR_BGFX_COMMIT}. Check out ${SLRR_BGFX_REPOSITORY} at that commit there, or point "
        "FETCHCONTENT_SOURCE_DIR_BGFX at such a checkout (or clear it to let CMake fetch it). "
        "-DSLRR_BGFX_ANY_COMMIT=ON builds it anyway.")
    endif()
  endif()
elseif(NOT GIT_FOUND AND EXISTS "${_slrr_bgfx_dir}/.git")
  message(WARNING "git not found: cannot check that bgfx is the pinned fork commit ${SLRR_BGFX_COMMIT}")
endif()
# Only the build machine runs shaderc. In a universal build, keep its
# compiler libraries native and leave the shared bx/bimg libraries universal.
if(APPLE AND TARGET shaderc AND CMAKE_OSX_ARCHITECTURES MATCHES ";" AND
   CMAKE_HOST_SYSTEM_PROCESSOR IN_LIST CMAKE_OSX_ARCHITECTURES)
  foreach(tool_target IN ITEMS shaderc glslang spirv-cross spirv-opt tint)
    if(TARGET ${tool_target})
      set_property(TARGET ${tool_target} PROPERTY OSX_ARCHITECTURES "${CMAKE_HOST_SYSTEM_PROCESSOR}")
    endif()
  endforeach()
endif()
# Compile exactly one real backend and its matching embedded shaders.
if(APPLE)
  target_compile_definitions(bgfx PRIVATE BGFX_CONFIG_RENDERER_METAL=1)
  set(SLRR_SHADER_PROFILE metal)
else()
  target_compile_definitions(bgfx PRIVATE BGFX_CONFIG_RENDERER_VULKAN=1)
  if(NOT WIN32)
    # The pinned fork uses unique_lock and fprintf through MSVC transitive
    # includes. Supply those headers only for the affected translation unit.
    set_source_files_properties("${_slrr_bgfx_dir}/src/renderer_vk.cpp"
      TARGET_DIRECTORY bgfx PROPERTIES COMPILE_OPTIONS "-include;mutex;-include;cstdio")
  endif()
  set(SLRR_SHADER_PROFILE spirv)
endif()

if(SLRR_TOOLS_CACHE_DIR)
  # Key the cached shaderc by every input that changes it: the files of
  # bgfx.cmake, the revisions and uncommitted changes of bgfx, bimg and bx, the
  # compiler and the toolset. bgfx counts as its upstream commit plus every
  # change since it outside src/renderer_* (the fork's renderer patches do not
  # reach shaderc). bgfx, bimg or bx sources that are not git checkouts cannot
  # be keyed, so shaderc is then built once inside this build tree instead of
  # the shared directory.
  set(_slrr_shaderc_key "${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_PROCESSOR} ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} ${CMAKE_GENERATOR_TOOLSET}")
  if(WIN32)
    # The same host can configure both x64 and ARM64 Visual Studio builds.
    string(APPEND _slrr_shaderc_key " ${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
  endif()
  foreach(_slrr_dep IN ITEMS BGFX BIMG BX)
    get_directory_property(${_slrr_dep}_DIR
      DIRECTORY "${_slrr_bgfx_cmake_dir}"
      DEFINITION ${_slrr_dep}_DIR)
  endforeach()
  # bgfx.cmake is keyed by its own files. It is usually a plain copy inside
  # this repository (ignored, not its own git checkout), where git would answer
  # for all of OpenSLRR and any unrelated edit or commit would give a new key.
  # .git and in-tree bgfx, bimg and bx checkouts are left out; those three are
  # keyed below.
  file(GLOB_RECURSE _slrr_bgfx_cmake_files LIST_DIRECTORIES FALSE "${_slrr_bgfx_cmake_dir}/*")
  list(SORT _slrr_bgfx_cmake_files)
  set(_slrr_bgfx_cmake_content "")
  foreach(_slrr_file IN LISTS _slrr_bgfx_cmake_files)
    file(RELATIVE_PATH _slrr_rel "${_slrr_bgfx_cmake_dir}" "${_slrr_file}")
    set(_slrr_skip FALSE)
    if(_slrr_rel MATCHES "(^|/)\\.git(/|$)")
      set(_slrr_skip TRUE)
    endif()
    foreach(_slrr_dep_dir IN ITEMS "${BGFX_DIR}" "${BIMG_DIR}" "${BX_DIR}")
      if(_slrr_dep_dir)
        cmake_path(IS_PREFIX _slrr_dep_dir "${_slrr_file}" NORMALIZE _slrr_in_dep)
        if(_slrr_in_dep)
          set(_slrr_skip TRUE)
        endif()
      endif()
    endforeach()
    if(NOT _slrr_skip)
      file(SHA256 "${_slrr_file}" _slrr_file_hash)
      string(APPEND _slrr_bgfx_cmake_content "${_slrr_rel} ${_slrr_file_hash}\n")
    endif()
  endforeach()
  string(SHA256 _slrr_bgfx_cmake_hash "${_slrr_bgfx_cmake_content}")
  string(APPEND _slrr_shaderc_key " ${_slrr_bgfx_cmake_hash}")
  set(_slrr_shaderc_keyed TRUE)
  foreach(_slrr_path IN ITEMS "${BGFX_DIR}" "${BIMG_DIR}" "${BX_DIR}")
    set(_slrr_rev "")
    set(_slrr_rev_result 1)
    if(GIT_FOUND AND EXISTS "${_slrr_path}/.git")
      execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${_slrr_path}" rev-parse HEAD
        OUTPUT_VARIABLE _slrr_rev RESULT_VARIABLE _slrr_rev_result OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
      set(_slrr_base HEAD)
      set(_slrr_pathspec)
      if(_slrr_path STREQUAL BGFX_DIR)
        execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${_slrr_path}" merge-base --is-ancestor "${SLRR_BGFX_UPSTREAM}" HEAD
          RESULT_VARIABLE _slrr_is_fork ERROR_QUIET)
        if(_slrr_is_fork EQUAL 0)
          set(_slrr_rev "${SLRR_BGFX_UPSTREAM}")
          set(_slrr_base "${SLRR_BGFX_UPSTREAM}")
          set(_slrr_pathspec -- . ":(exclude)src/renderer_*")
        endif()
      endif()
      execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${_slrr_path}" diff ${_slrr_base} ${_slrr_pathspec}
        OUTPUT_VARIABLE _slrr_changes ERROR_QUIET)
      execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${_slrr_path}" ls-files --others --exclude-standard
        OUTPUT_VARIABLE _slrr_untracked ERROR_QUIET)
      string(SHA256 _slrr_changes "${_slrr_changes}${_slrr_untracked}")
    endif()
    if(NOT _slrr_rev_result EQUAL 0 OR _slrr_rev STREQUAL "")
      set(_slrr_shaderc_keyed FALSE)
      break()
    endif()
    string(APPEND _slrr_shaderc_key " ${_slrr_rev} ${_slrr_changes}")
  endforeach()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/shaderc_cache/CMakeLists.txt")
  file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/cmake/shaderc_cache/CMakeLists.txt" _slrr_mini_hash)
  string(SHA256 _slrr_shaderc_key "${_slrr_shaderc_key} ${_slrr_mini_hash}")
  string(SUBSTRING "${_slrr_shaderc_key}" 0 16 _slrr_shaderc_key)
  if(_slrr_shaderc_keyed)
    set(_slrr_shaderc_dir "${SLRR_TOOLS_CACHE_DIR}/shaderc-${_slrr_shaderc_key}")
  else()
    message(WARNING "bgfx sources are not git checkouts: building shaderc once in this build tree instead of ${SLRR_TOOLS_CACHE_DIR}")
    set(_slrr_shaderc_dir "${CMAKE_BINARY_DIR}/shaderc-local")
  endif()
  file(TO_CMAKE_PATH "${_slrr_shaderc_dir}" _slrr_shaderc_dir)

  add_custom_target(slrr_shaderc
    BYPRODUCTS "${_slrr_shaderc_dir}/bin/shaderc${CMAKE_EXECUTABLE_SUFFIX}"
    COMMAND "${CMAKE_COMMAND}"
            "-DSHADERC_DIR=${_slrr_shaderc_dir}"
            "-DEXE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
            "-DBGFX_CMAKE_DIR=${_slrr_bgfx_cmake_dir}"
            "-DBGFX_DIR=${BGFX_DIR}" "-DBIMG_DIR=${BIMG_DIR}" "-DBX_DIR=${BX_DIR}"
            "-DMINI_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/cmake/shaderc_cache"
            "-DGENERATOR=${CMAKE_GENERATOR}" "-DPLATFORM=${CMAKE_GENERATOR_PLATFORM}"
            "-DTOOLSET=${CMAKE_GENERATOR_TOOLSET}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ensure_shared_shaderc.cmake"
    VERBATIM)
  add_dependencies(slrr_runtime slrr_shaderc)
  # bgfxToolUtils.cmake defines its helpers only when this target exists.
  add_executable(bgfx::shaderc IMPORTED)
  set_target_properties(bgfx::shaderc PROPERTIES IMPORTED_LOCATION "${_slrr_shaderc_dir}/bin/shaderc${CMAKE_EXECUTABLE_SUFFIX}")
endif()
include("${_slrr_bgfx_cmake_dir}/cmake/bgfxToolUtils.cmake")

set(SLRR_SHADER_OUT "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders")
file(MAKE_DIRECTORY "${SLRR_SHADER_OUT}")
# bgfx.cmake resolves explicit directories, in-tree checkouts and FetchContent
# in its own scope. Reuse those exact paths rather than guessing _deps names.
foreach(_slrr_dep IN ITEMS BGFX BIMG BX)
  get_directory_property(${_slrr_dep}_DIR
    DIRECTORY "${_slrr_bgfx_cmake_dir}"
    DEFINITION ${_slrr_dep}_DIR)
  if(NOT IS_DIRECTORY "${${_slrr_dep}_DIR}")
    message(FATAL_ERROR "bgfx.cmake did not resolve a valid ${_slrr_dep}_DIR")
  endif()
endforeach()
set(_bgfx_shader_inc "${BGFX_DIR}/src")

# Use Dear ImGui and its renderer from the same bgfx checkout.
set(SLRR_IMGUI_DIR "${BGFX_DIR}/3rdparty/dear-imgui")
target_sources(slrr_runtime PRIVATE
  src/render/debug_overlay.cpp
  src/render/debug_menu_stats.cpp
  "${BGFX_DIR}/examples/common/imgui/imgui.cpp"
  "${SLRR_IMGUI_DIR}/imgui.cpp"
  "${SLRR_IMGUI_DIR}/imgui_draw.cpp"
  "${SLRR_IMGUI_DIR}/imgui_tables.cpp"
  "${SLRR_IMGUI_DIR}/imgui_widgets.cpp"
)
target_include_directories(slrr_runtime PRIVATE
  "${BGFX_DIR}/examples/common"
  "${BGFX_DIR}/3rdparty"
)

bgfx_compile_shaders(
  TYPE VERTEX
  SHADERS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_sky.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_osd_text.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_mesh.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_mesh_inst.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_mesh_arr.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_mesh_arr_base.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_skin.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_vehicle.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_vehicle_inst.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_shadow.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_depth.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_prop_shadow.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_ao.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_particle.sc"
          "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_skin_inst.sc"
  VARYING_DEF "${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc"
  OUTPUT_DIR "${SLRR_SHADER_OUT}"
  INCLUDE_DIRS "${_bgfx_shader_inc}"
  AS_HEADERS
  PROFILES ${SLRR_SHADER_PROFILE}
  OUT_FILES_VAR SLRR_VS_SHADER_HEADERS
)

# SwiftShader rasterizes on a 1/16-pixel grid. Only its mesh variants
# need inverse projection and viewport uniforms. Keep hardware shaders intact.
if(SLRR_SHADER_PROFILE STREQUAL "spirv")
  set(_grid_sources)
  foreach(mesh IN ITEMS vs_mesh vs_mesh_inst vs_mesh_arr vs_mesh_arr_base)
    set(_grid_source "${SLRR_SHADER_OUT}/${mesh}_grid16.sc")
    configure_file("shaders/${mesh}.sc" "${_grid_source}" COPYONLY)
    list(APPEND _grid_sources "${_grid_source}")
  endforeach()
  bgfx_compile_shaders(
    TYPE VERTEX
    SHADERS ${_grid_sources}
    VARYING_DEF "${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc"
    OUTPUT_DIR "${SLRR_SHADER_OUT}"
    INCLUDE_DIRS "${_bgfx_shader_inc}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
    DEFINES SLRR_4BIT_RASTER=1
    AS_HEADERS
    PROFILES ${SLRR_SHADER_PROFILE}
    OUT_FILES_VAR _grid_headers
  )
  foreach(header IN LISTS _grid_headers)
    add_custom_command(OUTPUT "${header}" APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/subpixel_depth.sh")
  endforeach()
  list(APPEND SLRR_VS_SHADER_HEADERS ${_grid_headers})
endif()
foreach(header IN LISTS SLRR_VS_SHADER_HEADERS)
  if(header MATCHES "/vs_mesh_arr(_base)?(_grid16)?[.]sc[.]bin[.]h$")
    add_custom_command(OUTPUT "${header}" APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_mesh_arr_body.sh")
  elseif(header MATCHES "/vs_skin(_inst)?[.]sc[.]bin[.]h$")
    add_custom_command(OUTPUT "${header}" APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vs_skin_body.sh")
  endif()
endforeach()

bgfx_compile_shaders(
  TYPE FRAGMENT
  SHADERS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_osd_text.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_mesh.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_pane.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_mesh_arr.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_mesh_arr_base.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_sky.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_cloud_grid.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_vehicle.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_static_shadow.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_depth.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_prop_shadow.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_ao.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_ao_geometry.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_particle.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_present.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_bloom.sc" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_exposure.sc"
  VARYING_DEF "${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc"
  OUTPUT_DIR "${SLRR_SHADER_OUT}"
  INCLUDE_DIRS "${_bgfx_shader_inc}"
  AS_HEADERS
  PROFILES ${SLRR_SHADER_PROFILE}
  OUT_FILES_VAR SLRR_FS_SHADER_HEADERS
)

# Indirect prop draws (#619) and filtered reflection faces (#746).
bgfx_compile_shaders(
  TYPE COMPUTE
  SHADERS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cs_prop_indirect.sc"
          "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cs_probe_filter.sc"
  VARYING_DEF "${CMAKE_CURRENT_SOURCE_DIR}/shaders/varying.def.sc"
  OUTPUT_DIR "${SLRR_SHADER_OUT}"
  INCLUDE_DIRS "${_bgfx_shader_inc}"
  AS_HEADERS
  PROFILES ${SLRR_SHADER_PROFILE}
  OUT_FILES_VAR SLRR_CS_SHADER_HEADERS
)

# bgfx's helper tracks the input and varying definition, not local includes.
# Append them to each receiver's compile rule.
add_custom_command(
  OUTPUT "${SLRR_SHADER_OUT}/${SLRR_SHADER_PROFILE}/fs_cloud_grid.sc.bin.h"
  APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cloud_hash.sh" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/clouds.sh"
)
foreach(_caster IN ITEMS static_shadow prop_shadow)
  add_custom_command(
    OUTPUT "${SLRR_SHADER_OUT}/${SLRR_SHADER_PROFILE}/fs_${_caster}.sc.bin.h"
    APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_cutout.sh"
  )
endforeach()
add_custom_command(
  OUTPUT "${SLRR_SHADER_OUT}/${SLRR_SHADER_PROFILE}/fs_pane.sc.bin.h"
  APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.sh" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/coat.sh"
)
foreach(_lod_shader IN ITEMS mesh mesh_arr mesh_arr_base pane)
  add_custom_command(
    OUTPUT "${SLRR_SHADER_OUT}/${SLRR_SHADER_PROFILE}/fs_${_lod_shader}.sc.bin.h"
    APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/prop_lod.sh"
  )
endforeach()
foreach(_shadow_receiver IN ITEMS mesh mesh_arr mesh_arr_base vehicle sky)
  add_custom_command(
    OUTPUT "${SLRR_SHADER_OUT}/${SLRR_SHADER_PROFILE}/fs_${_shadow_receiver}.sc.bin.h"
    APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.sh" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/clouds.sh" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cloud_hash.sh" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog_shafts.sh" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_shadow.sh" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/coat.sh" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_shadow_cascade.sh" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ambient_occlusion.sh" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fs_mesh_body.sh"
  )
endforeach()
add_custom_command(
  OUTPUT "${SLRR_SHADER_OUT}/${SLRR_SHADER_PROFILE}/fs_particle.sc.bin.h"
  APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.sh"
)
foreach(_ao_pass IN ITEMS ao ao_geometry)
  add_custom_command(
    OUTPUT "${SLRR_SHADER_OUT}/${SLRR_SHADER_PROFILE}/fs_${_ao_pass}.sc.bin.h"
    APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ao_pass.sh"
  )
endforeach()

target_sources(slrr_runtime PRIVATE
  src/render/bgfx_lib_backend.cpp
  src/render/bgfx_window.cpp
  src/render/bgfx_callback.cpp
  src/render/bgfx_lighting.cpp
  src/render/bgfx_shadows.cpp
  src/render/bgfx_prop_arrays.cpp
  src/render/bgfx_car_batches.cpp
  src/render/bgfx_ao.cpp
  src/render/bgfx_osd.cpp
  ${SLRR_VS_SHADER_HEADERS}
  ${SLRR_FS_SHADER_HEADERS}
  ${SLRR_CS_SHADER_HEADERS}
)
set_source_files_properties(
  ${SLRR_VS_SHADER_HEADERS} ${SLRR_FS_SHADER_HEADERS} ${SLRR_CS_SHADER_HEADERS}
  PROPERTIES GENERATED TRUE HEADER_FILE_ONLY TRUE
)
target_include_directories(slrr_runtime PRIVATE
  "${SLRR_SHADER_OUT}"
  "${SLRR_SHADER_OUT}/${SLRR_SHADER_PROFILE}"
  "${BIMG_DIR}/3rdparty"
)
target_link_libraries(slrr_runtime PUBLIC bgfx bx bimg slrr_script_compiler)
target_compile_features(slrr_runtime PRIVATE cxx_std_20)
message(STATUS "slrr_host: libbgfx + mesh shaders enabled")

# Only an explicit --component engine stages a portable folder. Leave
# normal installs on the existing bin/slrr_host layout below. In particular,
# never put a second executable, README or LICENSE in a shared prefix.
install(TARGETS slrr_host compile_game_sources physics_lab RUNTIME DESTINATION . COMPONENT engine EXCLUDE_FROM_ALL)
install(FILES LICENSE NOTICE.md README.md scripts/prepare_game.py DESTINATION . COMPONENT engine EXCLUDE_FROM_ALL)
install(FILES tests/test_engine.cmake DESTINATION . RENAME check_engine.cmake COMPONENT engine EXCLUDE_FROM_ALL)
install(DIRECTORY LICENSES DESTINATION . COMPONENT engine EXCLUDE_FROM_ALL)
function(slrr_notice name source)
  install(FILES "${source}" DESTINATION LICENSES RENAME "${name}.txt" COMPONENT engine EXCLUDE_FROM_ALL)
endfunction()
slrr_notice(slrrc "${CMAKE_CURRENT_SOURCE_DIR}/third_party/slrrc/LICENSE")
slrr_notice(SDL3 "${sdl3_SOURCE_DIR}/LICENSE.txt")
slrr_notice(SDL3_mixer "${sdl3_mixer_SOURCE_DIR}/LICENSE.txt")
slrr_notice(bgfx "${BGFX_DIR}/LICENSE")
slrr_notice(bimg "${BIMG_DIR}/LICENSE")
slrr_notice(bx "${BX_DIR}/LICENSE")
slrr_notice(imgui "${SLRR_IMGUI_DIR}/LICENSE.txt")

option(BUILD_TESTING "Build regression tests" OFF)
include(CTest)
if(BUILD_TESTING)
  find_package(Python3 QUIET COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME prepare_game COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_prepare_game.py")
  endif()
  function(slrr_test_program suite)
    add_executable(${suite}_test ${ARGN} "tests/test_${suite}.cpp")
    target_include_directories(${suite}_test PRIVATE src/natives)
    target_compile_options(${suite}_test PRIVATE ${SLRR_TEST_FLAGS})
    target_link_libraries(${suite}_test PRIVATE slrr_runtime)
  endfunction()

  # The same programs retain their full stock-data suites when run directly.
  set(_slrr_synthetic_suites class_lifetime ui_lifetime inventory_transition
                             trigger_markers road_routes race_brain cockpit_needles port_flow
                             scenery_lights prop_lod map_alpha)
  foreach(suite IN ITEMS save_io save_persistence options_retry findfile_paths gc_runtime
                         vm_lookup sdl_input job_system
                         rpk_validation resource_cache asset_bounds
                         tree_numbers tufa_validation video_safety osd_text_batch
                         catalog_resources frame_profiler pipeline_cache gameref_alias live_lookup map_views
                         pad_fallback paint_texture part_config physics_position physics_recovery
                         physicsref scx_skin sun_cycle time_format trigger_volume weather_natives
                         car_select_view menu_debounce driver_mask script_lights script_safety
                         static_increment ${_slrr_synthetic_suites})
    slrr_test_program(${suite})
    if(suite IN_LIST _slrr_synthetic_suites)
      add_test(NAME ${suite} COMMAND ${suite}_test --synthetic)
    elseif(suite STREQUAL "video_safety")
      add_test(NAME ${suite} COMMAND ${suite}_test --headless)
    else()
      add_test(NAME ${suite} COMMAND ${suite}_test)
    endif()
  endforeach()
  target_include_directories(pipeline_cache_test PRIVATE "$<TARGET_PROPERTY:slrr_runtime,INCLUDE_DIRECTORIES>")
  set_tests_properties(video_safety PROPERTIES ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")
  # Build additional integration programs on any desktop on request. They
  # access a private installation, so CTest must never launch them implicitly.
  add_custom_target(game_test_programs)
  set(_slrr_game_suites car_lights driver_selector garage_shell map_props
                        night_props nitrous outline_font ped_crossing race_vehicle
                        splash_boot swaybars tooltip_render traffic_runtime vehicle_contacts_runtime)
  foreach(suite IN LISTS _slrr_game_suites)
    slrr_test_program(${suite} EXCLUDE_FROM_ALL)
    add_dependencies(game_test_programs ${suite}_test)
  endforeach()
  target_include_directories(outline_font_test PRIVATE "${BGFX_DIR}/3rdparty")
  if(Python3_Interpreter_FOUND)
    # Use the same executables, including the full mode of the synthetic suites.
    # TARGET_FILE selects the requested configuration and adds build dependencies.
    set(_slrr_game_programs)
    foreach(suite IN LISTS _slrr_game_suites _slrr_synthetic_suites)
      list(APPEND _slrr_game_programs "$<TARGET_FILE:${suite}_test>")
    endforeach()
    add_custom_target(check_game_data
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_game_tests.py"
              ${_slrr_game_programs}
      USES_TERMINAL VERBATIM)
    add_custom_target(check_game_drive
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_game_tests.py"
              --drive "$<TARGET_FILE:slrr_host>"
      USES_TERMINAL VERBATIM)
  endif()
  # These compiler and lighting checks exercise the bundled patch classes.
  # Stage only their inputs so tests also run with a read-only source tree.
  foreach(script IN ITEMS lang/Math render/LightSource render/PointLight render/SpotLight render/RectLight)
    configure_file("patch/system/Scripts/${script}.class" "patch/system/Scripts/${script}.class" COPYONLY)
  endforeach()
  configure_file(patch/sl/Scripts/game/GameLogic.class
    script-fixture/game/sl/Scripts/game/GameLogic.class COPYONLY)
  set_tests_properties(static_increment inventory_transition PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/script-fixture")
  add_test(NAME probe_dyno COMMAND slrr_host --probe-dyno)
  add_test(NAME probe_pacejka COMMAND slrr_host --probe-pacejka)

  if(APPLE)
    # Inspect the layer in a hidden Cocoa window without a Metal device.
    add_executable(metal_view_test tests/test_metal_view.cpp)
    target_include_directories(metal_view_test PRIVATE "${BGFX_DIR}/3rdparty")
    target_link_libraries(metal_view_test PRIVATE slrr_runtime)
    add_test(NAME metal_view COMMAND metal_view_test)
    set_tests_properties(metal_view PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 45
      RESOURCE_LOCK display ENVIRONMENT "SDL_VIDEO_METAL_AUTO_RESIZE_DRAWABLE=1")
  endif()

  # The normal test suite needs no display. This additional test exercises
  # the real native swap chain, window events, shaders and readback.
  add_executable(desktop_smoke tests/test_desktop.cpp)
  target_link_libraries(desktop_smoke PRIVATE slrr_runtime)
  option(SLRR_GPU_TESTS "Run display-dependent rendering tests" OFF)
  add_test(NAME engine_boot COMMAND "${CMAKE_COMMAND}"
    "-DHOST=$<TARGET_FILE:slrr_host>" "-DCOMPILER=$<TARGET_FILE:compile_game_sources>"
    "-DPYTHON=${Python3_EXECUTABLE}" "-DPREPARE=${CMAKE_CURRENT_SOURCE_DIR}/scripts/prepare_game.py"
    "-DWINDOW=${SLRR_GPU_TESTS}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_engine.cmake")
  set_tests_properties(engine_boot PROPERTIES TIMEOUT 120
    ENVIRONMENT "SLRR_PIPELINE_CACHE=0;SDL_AUDIO_DRIVER=dummy;SLRR_NO_DIALOGS=1")
  if(SLRR_GPU_TESTS)
    foreach(suite IN ITEMS render_programs_gpu scene_mesh_cache scene_shadow_gpu osd_text_gpu)
      add_executable(${suite} "tests/test_${suite}.cpp")
      target_include_directories(${suite} PRIVATE src/natives "$<TARGET_PROPERTY:slrr_runtime,INCLUDE_DIRECTORIES>")
      target_compile_options(${suite} PRIVATE ${SLRR_TEST_FLAGS})
      target_link_libraries(${suite} PRIVATE slrr_runtime)
    endforeach()
    add_dependencies(render_programs_gpu slrr_runtime)
    add_dependencies(scene_shadow_gpu slrr_runtime)
    if(Python3_Interpreter_FOUND)
      add_custom_target(check_game_desktop
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_game_tests.py"
                --desktop "$<TARGET_FILE:splash_boot_test>" "$<TARGET_FILE:scene_mesh_cache>"
                "$<TARGET_FILE:slrr_host>"
        USES_TERMINAL VERBATIM)
    endif()
    add_test(NAME desktop_smoke COMMAND desktop_smoke)
    add_test(NAME render_programs_gpu COMMAND render_programs_gpu)
    add_test(NAME scene_mesh_cache COMMAND scene_mesh_cache --synthetic)
    add_test(NAME scene_shadow_gpu COMMAND scene_shadow_gpu --synthetic)
    add_test(NAME osd_text_gpu COMMAND osd_text_gpu --synthetic)
    set_tests_properties(desktop_smoke engine_boot render_programs_gpu scene_mesh_cache scene_shadow_gpu osd_text_gpu PROPERTIES
      LABELS desktop RESOURCE_LOCK display TIMEOUT 180
      ENVIRONMENT "SLRR_PIPELINE_CACHE=0;SDL_AUDIO_DRIVER=dummy;SLRR_NO_DIALOGS=1")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
      # Mesa 23 software rendering can take over two minutes on a cold cache.
      set_tests_properties(scene_shadow_gpu PROPERTIES TIMEOUT 420)
    elseif(WIN32)
      # A hidden DXGI swap chain can stall Debug readbacks past the sun
      # crossfade window. Only this test uses native Vulkan presentation.
      set_tests_properties(scene_shadow_gpu PROPERTIES ENVIRONMENT
        "$<$<CONFIG:Debug>:BGFX_VK_PRESENT=native>")
    endif()
  endif()
  add_executable(game_path_test tests/test_game_path.cpp src/platform/game_root.cpp)
  target_link_libraries(game_path_test PRIVATE slrr_files)
  add_test(NAME game_path COMMAND game_path_test)
  add_executable(vehicle_hud_damage tests/test_vehicle_hud_damage.cpp
    src/resources/scx_mesh.cpp src/platform/job_system.cpp)
  target_include_directories(vehicle_hud_damage PRIVATE include)
  target_link_libraries(vehicle_hud_damage PRIVATE slrr_files Threads::Threads)
  target_compile_features(vehicle_hud_damage PRIVATE cxx_std_20)
  target_compile_options(vehicle_hud_damage PRIVATE ${SLRR_TEST_FLAGS})
  add_test(NAME vehicle_hud_damage COMMAND vehicle_hud_damage)
  add_executable(scx_smooth_normals_test tests/test_scx_smooth_normals.cpp
    src/resources/scx_mesh.cpp src/platform/job_system.cpp)
  target_include_directories(scx_smooth_normals_test PRIVATE include)
  target_link_libraries(scx_smooth_normals_test PRIVATE slrr_files Threads::Threads)
  target_compile_features(scx_smooth_normals_test PRIVATE cxx_std_20)
  target_compile_options(scx_smooth_normals_test PRIVATE ${SLRR_TEST_FLAGS})
  add_test(NAME scx_smooth_normals COMMAND scx_smooth_normals_test)
  add_executable(audio_recovery tests/test_audio_recovery.cpp
    src/platform/host_audio.cpp src/platform/audio_reverb.cpp src/platform/host_sfx.cpp src/platform/host_music.cpp)
  target_include_directories(audio_recovery PRIVATE include)
  target_compile_options(audio_recovery PRIVATE ${SLRR_TEST_FLAGS})
  target_compile_definitions(audio_recovery PRIVATE _CRT_SECURE_NO_WARNINGS)
  target_link_libraries(audio_recovery PRIVATE slrr_files SDL3_mixer::SDL3_mixer SDL3::SDL3-static)
  add_test(NAME audio_recovery COMMAND audio_recovery)
  set_tests_properties(audio_recovery PROPERTIES ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")
  add_executable(camera_config tests/test_camera_config.cpp src/resources/camera_config.cpp)
  target_include_directories(camera_config PRIVATE include "${CMAKE_BINARY_DIR}/generated")
  target_compile_features(camera_config PRIVATE cxx_std_20)
  target_compile_options(camera_config PRIVATE ${SLRR_TEST_FLAGS})
  target_compile_definitions(camera_config PRIVATE
    SLRR_CAMERA_CFG_PATH="${CMAKE_CURRENT_SOURCE_DIR}/patch/system/camera.cfg")
  add_test(NAME camera_config COMMAND camera_config)
  add_executable(save_json tests/test_save_json.cpp src/natives/save_json.cpp)
  target_include_directories(save_json PRIVATE src/natives include)
  if(TARGET slrr_charconv)
    target_link_libraries(save_json PRIVATE slrr_charconv)
  endif()
  target_compile_features(save_json PRIVATE cxx_std_20)
  target_compile_options(save_json PRIVATE ${SLRR_TEST_FLAGS})
  add_test(NAME save_json COMMAND save_json)
  add_executable(float_literal_mode tests/test_float_literal_mode.cpp
    src/jvm/script_compiler.cpp src/jvm/tufa.cpp)
  target_link_libraries(float_literal_mode PRIVATE slrr_script_compiler)
  target_include_directories(float_literal_mode PRIVATE include)
  target_compile_options(float_literal_mode PRIVATE ${SLRR_TEST_FLAGS})
  add_test(NAME float_literal_mode COMMAND float_literal_mode)
  # The structured crash's load path and the dent cage's save round trip
  # (#576, #586), with the physics they step on.
  add_executable(crash_structure tests/test_crash_structure.cpp
    src/physics/crash_structure.cpp src/physics/deformation_cage.cpp src/physics/ror_soft_body.cpp
    src/physics/vehicle_dynamics.cpp src/physics/tire_model.cpp src/physics/steering_feedback.cpp
    src/physics/brake_system.cpp src/physics/tyre_thermal.cpp src/physics/suspension_geometry.cpp
    src/physics/dyno_model.cpp)
  target_include_directories(crash_structure PRIVATE include)
  target_compile_features(crash_structure PRIVATE cxx_std_20)
  target_compile_options(crash_structure PRIVATE ${SLRR_TEST_FLAGS} ${SLRR_PRECISE})
  add_test(NAME crash_structure COMMAND crash_structure)
  add_executable(ground_surface tests/test_ground_surface.cpp src/resources/ground_surface.cpp)
  target_include_directories(ground_surface PRIVATE include)
  target_compile_features(ground_surface PRIVATE cxx_std_20)
  target_compile_options(ground_surface PRIVATE ${SLRR_TEST_FLAGS})
  add_test(NAME ground_surface COMMAND ground_surface)
  add_executable(tyre_effects tests/test_tyre_effects.cpp src/resources/particle_cloud.cpp
    src/resources/skid_marks.cpp src/resources/water.cpp)
  target_include_directories(tyre_effects PRIVATE include)
  target_compile_features(tyre_effects PRIVATE cxx_std_20)
  target_compile_options(tyre_effects PRIVATE ${SLRR_TEST_FLAGS})
  add_test(NAME tyre_effects COMMAND tyre_effects)
  # Standalone physics tests (#790): the solver sources compiled once, then
  # one executable per test. sl2_pacejka is only a boot self-check.
  add_library(slrr_physics_test_lib STATIC
    src/physics/brake_system.cpp src/physics/crash_structure.cpp src/physics/deformation_cage.cpp
    src/physics/dyno_model.cpp src/physics/flap_hinge.cpp src/physics/mass_properties.cpp
    src/physics/ror_soft_body.cpp src/physics/scene_collision.cpp src/physics/steering_feedback.cpp
    src/physics/suspension_geometry.cpp src/physics/tire_model.cpp src/physics/tyre_thermal.cpp
    src/physics/vehicle_contacts.cpp src/physics/vehicle_dynamics.cpp src/physics/wheel_mount.cpp)
  target_include_directories(slrr_physics_test_lib PUBLIC include tests)
  target_compile_features(slrr_physics_test_lib PUBLIC cxx_std_20)
  target_compile_options(slrr_physics_test_lib PUBLIC ${SLRR_UTF8} ${SLRR_PRECISE})
  foreach(physics_test physics_tick_rate vehicle_dynamics vehicle_contacts wheel_mount flap_hinge
          dynamic_response mass_properties missing_support scene_collision water_load)
    add_executable(${physics_test}_test tests/test_${physics_test}.cpp)
    target_link_libraries(${physics_test}_test PRIVATE slrr_physics_test_lib)
    add_test(NAME ${physics_test} COMMAND ${physics_test}_test)
  endforeach()
endif()

install(TARGETS slrr_host RUNTIME DESTINATION bin)
