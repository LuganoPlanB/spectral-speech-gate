cmake_minimum_required(VERSION 3.20)
project(local_ai_audio VERSION 0.1.0 LANGUAGES C CXX)

set(vad_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webrtcvad")
# Build the C sources selected by webrtcvad-wheels 2.0.14's setup.py.
file(GLOB vad_sources
    "${vad_dir}/webrtc/common_audio/vad/*.c"
    "${vad_dir}/webrtc/common_audio/signal_processing/*.c")
add_library(webrtc_vad_objects OBJECT ${vad_sources})
target_compile_features(webrtc_vad_objects PRIVATE c_std_99)
target_include_directories(webrtc_vad_objects PRIVATE "${vad_dir}")
if(NOT WIN32)
    target_compile_definitions(webrtc_vad_objects PRIVATE WEBRTC_POSIX)
    find_package(Threads REQUIRED)
    target_link_libraries(webrtc_vad_objects PUBLIC Threads::Threads)
endif()

add_library(local_ai_audio STATIC src/preprocessor.cpp src/spectral_gate.cpp)
add_library(local_ai_audio::local_ai_audio ALIAS local_ai_audio)
target_compile_features(local_ai_audio PUBLIC cxx_std_20)
target_include_directories(local_ai_audio PUBLIC include)
target_include_directories(local_ai_audio SYSTEM PRIVATE
    "${vad_dir}" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pocketfft")
target_link_libraries(local_ai_audio PRIVATE webrtc_vad_objects)

include(CTest)
if(BUILD_TESTING)
    add_executable(audio_parity tests/parity.cpp)
    target_link_libraries(audio_parity PRIVATE local_ai_audio)
    add_test(NAME python_audio_parity
        COMMAND audio_parity "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
endif()
