# Copyright (C) 2026-2027 Plan-B.foundation
# Designed and maintained by Denis Roio
# SPDX-License-Identifier: AGPL-3.0-only
#
# This file is free software. You can redistribute it and/or modify it
# under the terms of the GNU Affero General Public License, version 3,
# as published by the Free Software Foundation.
#
# This file is distributed in the hope that it will be useful, but WITHOUT
# ANY WARRANTY, without even the implied warranty of MERCHANTABILITY or
# FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public
# License for more details.
#
# See the LICENSE file for the full license text.

cmake_minimum_required(VERSION 3.20)
set(SSG_VERSION "0.1.0" CACHE STRING "Spectral Speech Gate release version")
project(spectral_speech_gate VERSION ${SSG_VERSION} LANGUAGES C CXX)

include(GNUInstallDirs)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "WASI")
    find_package(Threads REQUIRED)
    set(thread_target Threads::Threads)
endif()
find_package(FFTW3 3 CONFIG QUIET)
if(TARGET FFTW3::fftw3)
    set(fftw_target FFTW3::fftw3)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFTW3 REQUIRED IMPORTED_TARGET fftw3>=3)
    set(fftw_target PkgConfig::FFTW3)
endif()

set(vad_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webrtcvad")
# Build the C sources selected by webrtcvad-wheels 2.0.14's setup.py.
file(GLOB vad_sources
    "${vad_dir}/webrtc/common_audio/vad/*.c"
    "${vad_dir}/webrtc/common_audio/signal_processing/*.c")
add_library(webrtc_vad_objects OBJECT ${vad_sources})
target_compile_features(webrtc_vad_objects PRIVATE c_std_99)
target_include_directories(webrtc_vad_objects PRIVATE "${vad_dir}")
set_target_properties(webrtc_vad_objects PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "WASI")
    target_compile_definitions(webrtc_vad_objects PRIVATE WEBRTC_POSIX)
    target_link_libraries(webrtc_vad_objects PUBLIC Threads::Threads)
endif()

add_library(spectral_speech_gate src/preprocessor.cpp src/spectral_gate.cpp)
add_library(spectral_speech_gate::spectral_speech_gate ALIAS spectral_speech_gate)
set_target_properties(spectral_speech_gate PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
target_compile_features(spectral_speech_gate PUBLIC cxx_std_20)
target_include_directories(spectral_speech_gate PUBLIC include)
target_include_directories(spectral_speech_gate SYSTEM PRIVATE "${vad_dir}")
target_link_libraries(spectral_speech_gate PRIVATE
    webrtc_vad_objects ${thread_target} ${fftw_target})
if(CMAKE_SYSTEM_NAME STREQUAL "WASI")
    target_link_libraries(spectral_speech_gate PRIVATE unwind)
endif()

install(TARGETS spectral_speech_gate)
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(FILES LICENSE README.md DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(FILES "${vad_dir}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME LICENSE.webrtc)
install(FILES third_party/noisereduce/LICENSE
    DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME LICENSE.noisereduce)

include(CTest)
if(BUILD_TESTING)
    add_executable(audio_parity tests/parity.cpp)
    target_link_libraries(audio_parity PRIVATE spectral_speech_gate)
    if(CMAKE_SYSTEM_NAME STREQUAL "WASI")
        find_program(NODE_EXECUTABLE NAMES node REQUIRED)
        set_property(TARGET audio_parity PROPERTY CROSSCOMPILING_EMULATOR
            "${NODE_EXECUTABLE};${CMAKE_CURRENT_SOURCE_DIR}/tests/run-wasi.mjs")
        set_target_properties(audio_parity PROPERTIES SUFFIX ".wasm")
    endif()
    add_test(NAME python_audio_parity
        COMMAND audio_parity "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
endif()
