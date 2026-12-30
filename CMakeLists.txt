cmake_minimum_required(VERSION 3.20)
cmake_policy(SET CMP0091 NEW)
project(obs-face-framing VERSION 1.2.1 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static CRT: no redistributable needed, nothing to clash with inside OBS.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

set(OBS_SRC "${CMAKE_SOURCE_DIR}/deps/obs-studio" CACHE PATH "obs-studio source tree (headers)")
set(OBS_BIN "" CACHE PATH "bin/64bit folder of an OBS install; only read, to list obs.dll exports")
set(HWY_SRC "${CMAKE_SOURCE_DIR}/deps/hwy/highway-1.4.0" CACHE PATH "Google Highway source")
file(GLOB _yunet LIST_DIRECTORIES true "${CMAKE_SOURCE_DIR}/deps/lfd/YuNet-*")
set(YUNET_SRC "${_yunet}" CACHE PATH "libfacedetection source")

# --- libobs import library, generated from obs.dll ---
execute_process(COMMAND "${CMAKE_LINKER}" /dump /exports "${OBS_BIN}/obs.dll" OUTPUT_VARIABLE _dump RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "Could not read ${OBS_BIN}/obs.dll; pass -DOBS_BIN=<OBS>/bin/64bit")
endif()
string(REGEX MATCHALL "[0-9]+ +[0-9A-F]+ [0-9A-F]+ [A-Za-z_][A-Za-z0-9_]*" _lines "${_dump}")
set(_def "LIBRARY obs\nEXPORTS\n")
foreach(_l IN LISTS _lines)
  string(REGEX REPLACE ".* " "" _name "${_l}")
  string(APPEND _def "  ${_name}\n")
endforeach()
file(WRITE "${CMAKE_BINARY_DIR}/obs.def" "${_def}")
execute_process(COMMAND "${CMAKE_LINKER}" /lib /nologo /machine:x64 "/def:${CMAKE_BINARY_DIR}/obs.def"
                        "/out:${CMAKE_BINARY_DIR}/obs.lib" COMMAND_ERROR_IS_FATAL ANY OUTPUT_QUIET)
file(WRITE "${CMAKE_BINARY_DIR}/config/obsconfig.h"
     "#pragma once\n#define OBS_RELEASE_CANDIDATE 0\n#define OBS_BETA 0\n")

add_library(libobs INTERFACE)
target_include_directories(libobs SYSTEM INTERFACE "${OBS_SRC}/libobs" "${CMAKE_BINARY_DIR}/config")
target_link_libraries(libobs INTERFACE "${CMAKE_BINARY_DIR}/obs.lib")

# --- face detector (YuNet), compiled in ---
add_library(yunet STATIC
  "${YUNET_SRC}/src/facedetectcnn-data.cpp"
  "${YUNET_SRC}/highway/src/hw_blob.cpp"
  "${YUNET_SRC}/highway/src/hw_filter.cpp"
  "${YUNET_SRC}/highway/src/hw_image.cpp"
  "${YUNET_SRC}/highway/src/hw_layers.cpp"
  "${YUNET_SRC}/highway/src/hw_model.cpp"
  "${YUNET_SRC}/highway/src/hw_network.cpp"
  "${YUNET_SRC}/highway/src/hw_kernels_scalar.cpp"
  "${YUNET_SRC}/highway/src/hw_kernels_intrinsics.cpp"
  "${YUNET_SRC}/highway/src/hw_kernels_hw.cpp"
  "${HWY_SRC}/hwy/abort.cc"
  "${HWY_SRC}/hwy/aligned_allocator.cc"
  "${HWY_SRC}/hwy/targets.cc"
  src/detector.cpp)
target_include_directories(yunet SYSTEM PRIVATE "${YUNET_SRC}/highway/include" "${YUNET_SRC}/highway/src"
                                                "${YUNET_SRC}/src" "${HWY_SRC}")
target_compile_definitions(yunet PRIVATE FDT_HW_ENABLE_HYBRID_CEILING=1 FDT_HW_ENABLE_X86_AVX2=1
                                         HWY_STATIC_DEFINE NOMINMAX)
target_compile_options(yunet PRIVATE /arch:AVX2 /O2 /permissive-)

# --- plugin ---
configure_file(src/version.rc.in version.rc @ONLY)
add_library(obs-face-framing MODULE src/plugin.cpp src/cpu.cpp src/filter.cpp "${CMAKE_BINARY_DIR}/version.rc")
target_compile_definitions(obs-face-framing PRIVATE PLUGIN_VERSION="${PROJECT_VERSION}")
target_link_libraries(obs-face-framing PRIVATE yunet libobs)
target_compile_options(obs-face-framing PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /utf-8 /permissive->)
target_link_options(obs-face-framing PRIVATE /OPT:REF /OPT:ICF)

# --- tests ---
enable_testing()
add_executable(test_framing tests/test_framing.cpp)
add_test(NAME framing COMMAND test_framing)
add_executable(test_detector tests/test_detector.cpp src/cpu.cpp)
target_link_libraries(test_detector PRIVATE yunet windowscodecs ole32)
add_executable(test_obs tests/test_obs.cpp)
target_link_libraries(test_obs PRIVATE libobs windowscodecs ole32)
target_compile_options(test_obs PRIVATE /utf-8)

# Layout used by OBS 31 and 32: <root>/obs-plugins/64bit + <root>/data/obs-plugins
install(TARGETS obs-face-framing LIBRARY DESTINATION obs-plugins/64bit)
install(DIRECTORY data/ DESTINATION data/obs-plugins/obs-face-framing)
install(FILES LICENSE THIRD_PARTY.txt DESTINATION data/obs-plugins/obs-face-framing)
