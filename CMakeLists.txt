cmake_minimum_required(VERSION 3.25)
project(Mimora VERSION 0.1.0 LANGUAGES C CXX)

option(MIMORA_BUILD_UI "Build the Qt desktop application" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)
find_path(MINIAUDIO_INCLUDE_DIR "miniaudio.h" REQUIRED)
find_package(OpenCV CONFIG REQUIRED COMPONENTS core imgproc videoio)
include(cmake/onnxruntime.cmake)
if(WIN32)
    include(cmake/softcam.cmake)
endif()

# Warning flags for our own code only.
add_library(mimora_warnings INTERFACE)
if(MSVC)
    # C4324 only reports the padding that alignas() deliberately asks for.
    target_compile_options(mimora_warnings INTERFACE /W4 /WX /wd4324 /permissive- /utf-8)
    target_compile_definitions(mimora_warnings INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    target_compile_options(mimora_warnings INTERFACE -Wall -Wextra -Werror)
endif()

add_library(miniaudio_impl STATIC src/third_party/miniaudio_impl.c)
target_include_directories(miniaudio_impl SYSTEM PUBLIC "${MINIAUDIO_INCLUDE_DIR}")
target_link_libraries(miniaudio_impl PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(UNIX)
    target_link_libraries(miniaudio_impl PUBLIC m)
endif()

add_library(rnnoise STATIC
    src/third_party/rnnoise/celt_lpc.c
    src/third_party/rnnoise/denoise.c
    src/third_party/rnnoise/kiss_fft.c
    src/third_party/rnnoise/pitch.c
    src/third_party/rnnoise/rnn.c
    src/third_party/rnnoise/rnn_data.c)
if(MSVC)
    target_compile_options(rnnoise PRIVATE /w)
    target_compile_definitions(rnnoise PRIVATE _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(rnnoise PRIVATE -w)
    target_link_libraries(rnnoise PUBLIC m)
endif()

# core: no hardware access, everything here is testable from files or memory.
add_library(mimora_core STATIC
    src/core/async_block_processor.cpp
    src/core/audio_bridge.cpp
    src/core/device_select.cpp
    src/core/f0_detector.cpp
    src/core/file_processor.cpp
    src/core/noise_reducer.cpp
    src/core/peak_limiter.cpp
    src/core/pitch_shifter.cpp
    src/core/record_play_processor.cpp
    src/core/resampler.cpp
    src/core/video_filter.cpp
    src/core/wav_file.cpp)
target_include_directories(mimora_core PUBLIC src)
target_link_libraries(mimora_core
    PUBLIC opencv_core Threads::Threads
    PRIVATE opencv_imgproc miniaudio_impl rnnoise mimora_warnings)

add_library(mimora_rvc STATIC
    src/rvc/onnx_session.cpp
    src/rvc/pitch_model.cpp
    src/rvc/voice_converter.cpp
    src/rvc/voice_model.cpp)
target_link_libraries(mimora_rvc PUBLIC mimora_core PRIVATE onnxruntime mimora_warnings)

add_library(mimora_face STATIC
    src/face/face_mesh.cpp
    src/face/face_tracker.cpp
    src/face/mask.cpp)
target_include_directories(mimora_face PUBLIC src)
target_link_libraries(mimora_face
    PUBLIC opencv_core
    PRIVATE opencv_imgproc onnxruntime mimora_warnings)

if(WIN32)
    # A character in place of the person. Drawn with Direct3D 11, so only on Windows.
    add_library(cgltf_impl STATIC src/third_party/cgltf_impl.c)
    target_include_directories(cgltf_impl PUBLIC src)
    target_compile_definitions(cgltf_impl PRIVATE _CRT_SECURE_NO_WARNINGS)
    add_library(mimora_avatar STATIC
        src/avatar/avatar_actor.cpp
        src/avatar/avatar_bake.cpp
        src/avatar/avatar_file.cpp
        src/avatar/avatar_prepare.cpp
        src/avatar/avatar_renderer.cpp
        src/avatar/avatar_studio.cpp
        src/avatar/expression_tracker.cpp
        src/avatar/liveliness.cpp)
    target_link_libraries(mimora_avatar
        PUBLIC mimora_face opencv_core
        PRIVATE opencv_imgproc onnxruntime cgltf_impl mimora_warnings
                d3d11 dxgi d3dcompiler windowscodecs ole32)
endif()

add_library(mimora_audio_io STATIC src/audio_io/audio_engine.cpp)
target_link_libraries(mimora_audio_io PUBLIC mimora_core PRIVATE miniaudio_impl mimora_warnings)

add_library(mimora_video_io STATIC src/video_io/test_pattern.cpp src/video_io/standby_sink.cpp
    src/video_io/video_engine.cpp)
target_link_libraries(mimora_video_io
    PUBLIC mimora_core
    PRIVATE opencv_imgproc opencv_videoio mimora_warnings)
if(WIN32)
    target_sources(mimora_video_io PRIVATE
        src/video_io/frame_server.cpp
        src/video_io/video_devices_windows.cpp
        src/video_io/windows_camera.cpp)
    target_link_libraries(mimora_video_io PRIVATE
        softcam strmiids ole32 oleaut32 advapi32 shell32 mfplat mfuuid)

    # Loaded by Windows' camera service, so it depends on nothing but Windows itself.
    add_library(mimora_camera SHARED
        src/windows_camera/dll.cpp
        src/windows_camera/exports.def
        src/windows_camera/frame_client.cpp
        src/windows_camera/media_source.cpp)
    set_target_properties(mimora_camera PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_include_directories(mimora_camera PRIVATE src)
    target_link_libraries(mimora_camera PRIVATE
        mimora_warnings mfplat mf mfuuid mfsensorgroup runtimeobject ole32 advapi32 shell32)
else()
    target_sources(mimora_video_io PRIVATE src/video_io/video_devices_other.cpp)
endif()

add_executable(mimora-cli src/cli/main.cpp)
target_link_libraries(mimora-cli PRIVATE mimora_rvc mimora_warnings)

if(MIMORA_BUILD_UI)
    find_package(Qt6 REQUIRED COMPONENTS Core Widgets)

    # Runs the voice trainer, a Python program that is not part of the application.
    add_library(mimora_training STATIC
        src/training/process_group.cpp
        src/training/trainer_output.cpp
        src/training/training_files.cpp
        src/training/voice_trainer.cpp)
    set_target_properties(mimora_training PROPERTIES AUTOMOC ON)
    target_include_directories(mimora_training PUBLIC src)
    target_link_libraries(mimora_training PUBLIC Qt6::Core PRIVATE mimora_warnings)

    add_executable(mimora WIN32
        src/ui/audio_control.cpp
        src/ui/avatar_library.cpp
        src/ui/global_shortcut.cpp
        src/ui/main.cpp
        src/ui/main_window.cpp
        src/ui/mask_library.cpp
        src/ui/opening.cpp
        src/ui/persona.cpp
        src/ui/persona_picker.cpp
        src/ui/picture_file.cpp
        src/ui/settings_dialog.cpp
        src/ui/sounds.cpp
        src/ui/strings.cpp
        src/ui/style.cpp
        src/ui/training_dialog.cpp
        src/ui/user_files.cpp
        src/ui/video_control.cpp
        src/ui/widgets.cpp)
    set_target_properties(mimora PROPERTIES AUTOMOC ON)
    target_compile_definitions(mimora PRIVATE MIMORA_VERSION="${PROJECT_VERSION}")
    target_link_libraries(mimora PRIVATE
        mimora_audio_io mimora_face mimora_rvc mimora_training mimora_video_io mimora_warnings
        Qt6::Widgets)
    if(WIN32)
        target_sources(mimora PRIVATE src/ui/mimora.rc)
        target_link_libraries(mimora PRIVATE mimora_avatar windowscodecs ole32 winmm)
    endif()
    # The face model, the masks and the legal texts are looked for next to the application.
    add_custom_command(TARGET mimora POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:mimora>/assets"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/library" "$<TARGET_FILE_DIR:mimora>/library"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/legal" "$<TARGET_FILE_DIR:mimora>/legal")
    install(DIRECTORY assets legal library DESTINATION .)
    # So are the scripts of the trainer.
    file(GLOB MIMORA_TRAINING_SCRIPTS CONFIGURE_DEPENDS tools/training/*.py)
    set(MIMORA_EXPORT_SCRIPTS
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/export_encoder.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/export_onnx.py")
    add_custom_target(training_scripts ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:mimora>/tools/training"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${MIMORA_EXPORT_SCRIPTS}
                "$<TARGET_FILE_DIR:mimora>/tools"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${MIMORA_TRAINING_SCRIPTS}
                "$<TARGET_FILE_DIR:mimora>/tools/training")
    install(FILES ${MIMORA_EXPORT_SCRIPTS} DESTINATION tools)
    install(FILES ${MIMORA_TRAINING_SCRIPTS} DESTINATION tools/training)
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(GTest CONFIG REQUIRED)
    include(GoogleTest)
    add_executable(mimora_tests
        tests/allocation_counter.cpp
        tests/async_block_processor_test.cpp
        tests/audio_bridge_test.cpp
        tests/audio_engine_test.cpp
        tests/device_select_test.cpp
        tests/f0_detector_test.cpp
        tests/face_test.cpp
        tests/file_processor_test.cpp
        tests/noise_test.cpp
        tests/pitch_model_test.cpp
        tests/peak_limiter_test.cpp
        tests/pitch_shifter_test.cpp
        tests/record_play_processor_test.cpp
        tests/resampler_test.cpp
        tests/ring_buffer_test.cpp
        tests/video_test.cpp
        tests/voice_conversion_test.cpp
        tests/voice_quality_test.cpp)
    target_compile_definitions(mimora_tests PRIVATE
        MIMORA_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/assets"
        MIMORA_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
    target_link_libraries(mimora_tests PRIVATE
        mimora_audio_io mimora_face mimora_rvc mimora_video_io mimora_warnings
        opencv_imgproc GTest::gtest GTest::gtest_main)
    if(WIN32)
        target_sources(mimora_tests PRIVATE
            tests/avatar_file_test.cpp
            tests/avatar_renderer_test.cpp
            tests/avatar_tracking_test.cpp
            tests/windows_camera_test.cpp)
        target_link_libraries(mimora_tests PRIVATE mimora_avatar mfplat mfreadwrite mfuuid ole32)
        add_dependencies(mimora_tests mimora_camera)
    endif()
    gtest_discover_tests(mimora_tests DISCOVERY_MODE PRE_TEST)

    if(WIN32 AND MIMORA_BUILD_UI)
        add_executable(fake_trainer tests/fake_trainer.cpp)
        target_link_libraries(fake_trainer PRIVATE mimora_warnings)
        add_executable(mimora_training_tests tests/training_test.cpp)
        target_link_libraries(mimora_training_tests PRIVATE
            mimora_training mimora_warnings GTest::gtest)
        add_dependencies(mimora_training_tests fake_trainer)
        gtest_discover_tests(mimora_training_tests DISCOVERY_MODE PRE_TEST)
    endif()
endif()

if(WIN32)
    # All executables share one output folder; the prebuilt DLLs have to be there too. Windows has
    # an older onnxruntime.dll of its own, which would be loaded otherwise.
    add_custom_target(runtime_dlls ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${MIMORA_RUNTIME_DLLS}
                "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
    install(FILES ${MIMORA_RUNTIME_DLLS} DESTINATION .)
    install(TARGETS softcam mimora_camera RUNTIME DESTINATION .)
endif()

install(TARGETS mimora-cli RUNTIME DESTINATION .)
if(MIMORA_BUILD_UI)
    install(TARGETS mimora RUNTIME DESTINATION .)
endif()
if(WIN32)
    # Ship the MSVC runtime next to the executables.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    include(InstallRequiredSystemLibraries)
endif()
