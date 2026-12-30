cmake_minimum_required(VERSION 3.20)
cmake_policy(SET CMP0091 NEW)
project(obs-face-framing VERSION 1.2.1 LANGUAGES C CXX)
if(WIN32)
  enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
# Static CRT: no redistributable needed, nothing to clash with inside OBS.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

set(OBS_SRC "${CMAKE_SOURCE_DIR}/deps/obs-studio" CACHE PATH "obs-studio source tree (headers)")
set(OBS_BIN "" CACHE PATH "bin/64bit folder of an OBS install; only read, to list obs.dll exports")
set(HWY_SRC "${CMAKE_SOURCE_DIR}/deps/hwy/highway-1.4.0" CACHE PATH "Google Highway source")
file(GLOB _yunet LIST_DIRECTORIES true "${CMAKE_SOURCE_DIR}/deps/lfd/YuNet-*")
set(YUNET_SRC "${_yunet}" CACHE PATH "libfacedetection source")

# --- libobs ---
file(WRITE "${CMAKE_BINARY_DIR}/config/obsconfig.h"
     "#pragma once\n#define OBS_RELEASE_CANDIDATE 0\n#define OBS_BETA 0\n")
add_library(libobs INTERFACE)
target_include_directories(libobs SYSTEM INTERFACE "${OBS_SRC}/libobs" "${CMAKE_BINARY_DIR}/config")
if(WIN32)
  # Import library, generated from obs.dll.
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
  target_link_libraries(libobs INTERFACE "${CMAKE_BINARY_DIR}/obs.lib")
else()
  # The plugin finds libobs in the program that loads it, so none is needed to build it.
  set(OBS_LIB "" CACHE FILEPATH "libobs library; only for test_obs")
  find_path(SIMDE_INCLUDE simde/x86/sse2.h REQUIRED) # used by libobs headers
  target_include_directories(libobs SYSTEM INTERFACE "${SIMDE_INCLUDE}")
endif()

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
target_compile_definitions(yunet PRIVATE HWY_STATIC_DEFINE NOMINMAX)
set(_avx2_defs FDT_HW_ENABLE_HYBRID_CEILING=1 FDT_HW_ENABLE_X86_AVX2=1)
if(MSVC)
  target_compile_definitions(yunet PRIVATE ${_avx2_defs})
  target_compile_options(yunet PRIVATE /arch:AVX2 /O2 /permissive-)
else()
  set_target_properties(yunet PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_compile_options(yunet PRIVATE -O3)
  if(APPLE) # one file for Intel and Apple Silicon; the latter uses NEON
    foreach(_flag -mavx2 -mfma -DFDT_HW_ENABLE_HYBRID_CEILING=1 -DFDT_HW_ENABLE_X86_AVX2=1)
      target_compile_options(yunet PRIVATE "SHELL:-Xarch_x86_64 ${_flag}")
    endforeach()
  elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    target_compile_definitions(yunet PRIVATE ${_avx2_defs})
    target_compile_options(yunet PRIVATE -mavx2 -mfma)
  endif()
endif()

# --- plugin ---
add_library(obs-face-framing MODULE src/plugin.cpp src/platform.cpp src/filter.cpp)
target_compile_definitions(obs-face-framing PRIVATE PLUGIN_VERSION="${PROJECT_VERSION}")
target_link_libraries(obs-face-framing PRIVATE yunet libobs)
if(WIN32)
  configure_file(src/version.rc.in version.rc @ONLY)
  target_sources(obs-face-framing PRIVATE "${CMAKE_BINARY_DIR}/version.rc")
  target_compile_options(obs-face-framing PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /utf-8 /permissive->)
  target_link_options(obs-face-framing PRIVATE /OPT:REF /OPT:ICF)
else()
  set_target_properties(obs-face-framing PROPERTIES PREFIX "")
  target_compile_options(obs-face-framing PRIVATE -Wall -Wextra)
endif()
if(APPLE)
  target_link_options(obs-face-framing PRIVATE -Wl,-undefined,dynamic_lookup)
  set_target_properties(obs-face-framing PROPERTIES
    BUNDLE ON BUNDLE_EXTENSION plugin
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.felipebezgorio.obs-face-framing
    MACOSX_BUNDLE_BUNDLE_NAME obs-face-framing
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
elseif(UNIX)
  # Runs on distributions with an older C++ library than the one it was built with.
  target_link_options(obs-face-framing PRIVATE -static-libgcc -static-libstdc++ -Wl,--exclude-libs,ALL -Wl,--gc-sections)
endif()

# --- tests ---
find_package(Threads REQUIRED)
enable_testing()
add_executable(test_framing tests/test_framing.cpp)
add_test(NAME framing COMMAND test_framing)
add_executable(test_detector tests/test_detector.cpp src/platform.cpp)
target_link_libraries(test_detector PRIVATE yunet Threads::Threads)
if(WIN32)
  target_link_libraries(test_detector PRIVATE windowscodecs ole32)
endif()
if(WIN32 OR OBS_LIB)
  add_executable(test_obs tests/test_obs.cpp)
  target_link_libraries(test_obs PRIVATE libobs Threads::Threads)
  if(WIN32)
    target_link_libraries(test_obs PRIVATE windowscodecs ole32)
    target_compile_options(test_obs PRIVATE /utf-8)
  else()
    target_link_libraries(test_obs PRIVATE "${OBS_LIB}")
    if(APPLE)
      get_filename_component(_frameworks "${OBS_LIB}" REALPATH)
      string(REGEX REPLACE "/libobs.framework/.*" "" _frameworks "${_frameworks}")
      set_target_properties(test_obs PROPERTIES BUILD_RPATH "${_frameworks}" OSX_ARCHITECTURES "${CMAKE_HOST_SYSTEM_PROCESSOR}")
    else()
      target_link_libraries(test_obs PRIVATE X11)
    endif()
  endif()
endif()

# --- layout that each OBS expects ---
if(WIN32) # <OBS>/obs-plugins/64bit + <OBS>/data/obs-plugins, for OBS 31 to 33
  set(_data data/obs-plugins/obs-face-framing)
  install(TARGETS obs-face-framing LIBRARY DESTINATION obs-plugins/64bit)
elseif(APPLE) # a bundle, for ~/Library/Application Support/obs-studio/plugins
  set(_data obs-face-framing.plugin/Contents/Resources)
  install(TARGETS obs-face-framing LIBRARY DESTINATION .)
else() # for ~/.config/obs-studio/plugins
  set(_data obs-face-framing/data)
  install(TARGETS obs-face-framing LIBRARY DESTINATION obs-face-framing/bin/64bit)
endif()
install(DIRECTORY data/ DESTINATION ${_data})
install(FILES LICENSE THIRD_PARTY.txt DESTINATION ${_data})
