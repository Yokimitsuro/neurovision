cmake_minimum_required(VERSION 3.21)
project(NeuroVision LANGUAGES CXX)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT WIN32)
    message(FATAL_ERROR "The desktop source currently requires Windows.")
endif()
enable_language(RC)

add_library(neurovision_core STATIC
    src/audio/speech.cpp
    src/audio/system_audio.cpp
    src/capture/camera_capture.cpp
    src/capture/scoped_capture.cpp
    src/capture/video_file.cpp
    src/capture/visual_frame.cpp
    src/capture/windows_gpu.cpp
    src/integrations/assistant_process.cpp
    src/integrations/jpeg_image.cpp
    src/integrations/local_feed.cpp
    src/integrations/ui_structure.cpp
    src/session/session.cpp
    src/vision/camera_motion.cpp
    src/vision/keyframes.cpp
    src/vision/perception.cpp
    src/vision/reading.cpp
    src/vision/scene.cpp
    src/vision/temporal.cpp
)
target_include_directories(neurovision_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(neurovision_core PUBLIC cxx_std_20)
target_compile_definitions(neurovision_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_link_libraries(neurovision_core PUBLIC d3d11 dxgi d3dcompiler windowsapp advapi32 mf mfplat mfreadwrite mfuuid ole32
                      oleaut32 dwmapi windowscodecs)

add_executable(neurovision src/cli/main.cpp)
target_link_libraries(neurovision PRIVATE neurovision_core shell32)

# The desktop window. Folders under src/desktop: app (window and entry point), views (one class per
# part of the window), services (capture, AI observer, sharing, notifications), model (session data),
# ui (Win32 building blocks), text (translations and preferences), dialogs and resources.
add_executable(neurovision_ui WIN32
    src/desktop/app/main.cpp
    src/desktop/app/main_window.cpp
    src/desktop/dialogs/source_picker.cpp
    src/desktop/model/session_record.cpp
    src/desktop/resources/resources.rc
    src/desktop/services/assistant_controller.cpp
    src/desktop/services/capture_session.cpp
    src/desktop/services/listening.cpp
    src/desktop/services/notifications.cpp
    src/desktop/services/sharing.cpp
    src/desktop/services/update_queue.cpp
    src/desktop/text/locale.cpp
    src/desktop/text/preferences.cpp
    src/desktop/text/text_format.cpp
    src/desktop/ui/controls.cpp
    src/desktop/ui/painting.cpp
    src/desktop/ui/theme.cpp
    src/desktop/views/alerts_view.cpp
    src/desktop/views/connections_view.cpp
    src/desktop/views/event_text.cpp
    src/desktop/views/header_bar.cpp
    src/desktop/views/memory_view.cpp
    src/desktop/views/source_panel.cpp
    src/desktop/views/timeline_view.cpp
    src/desktop/views/view_tabs.cpp
)
target_link_libraries(neurovision_ui PRIVATE neurovision_core comctl32 comdlg32 shell32 dwmapi)
target_include_directories(neurovision_ui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/assets")
set_source_files_properties(src/desktop/resources/resources.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/neurovision.ico")
set_target_properties(neurovision_ui PROPERTIES OUTPUT_NAME NeuroVisionApp)

add_executable(neurovision_selftest tests/self_tests.cpp)
target_link_libraries(neurovision_selftest PRIVATE neurovision_core)

foreach(target neurovision_core neurovision neurovision_ui neurovision_selftest)
    if(MSVC)
        target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive-;/utf-8>")
    endif()
endforeach()

install(PROGRAMS $<TARGET_FILE:neurovision_ui> DESTINATION . RENAME NeuroVision.exe COMPONENT gui)
install(TARGETS neurovision RUNTIME DESTINATION cli COMPONENT cli)
install(FILES
    src/integrations/neurovision_mcp.py
    src/integrations/neurovision_ai.py
    src/integrations/neurovision_ear.py
    src/integrations/observer_backends.py
    DESTINATION cli COMPONENT cli
)

enable_testing()
add_test(NAME visual_pipeline COMMAND neurovision_selftest --gpu)
add_test(NAME temporal_memory COMMAND neurovision_selftest --memory)
add_test(NAME camera_motion COMMAND neurovision_selftest --camera)
add_test(NAME scene_timeline COMMAND neurovision_selftest --scenes)
add_test(NAME reader_recovery COMMAND neurovision_selftest --reader)
add_test(NAME visual_memory COMMAND neurovision_selftest --keyframes)
add_test(NAME window_structure COMMAND neurovision_selftest --structure)
set_tests_properties(reader_recovery PROPERTIES TIMEOUT 40)
add_executable(language_preferences_test tests/language_preferences.cpp src/desktop/text/preferences.cpp)
target_link_libraries(language_preferences_test PRIVATE neurovision_core)
add_test(NAME language_preferences COMMAND language_preferences_test)
add_executable(timeline_rows_test tests/timeline_rows.cpp)
target_include_directories(timeline_rows_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(timeline_rows_test PRIVATE cxx_std_20)
add_test(NAME timeline_rows COMMAND timeline_rows_test)
add_executable(session_record_test tests/session_record.cpp src/desktop/model/session_record.cpp)
target_link_libraries(session_record_test PRIVATE neurovision_core)
add_test(NAME session_record COMMAND session_record_test)
add_executable(read_only_text_test tests/read_only_text.cpp)
target_link_libraries(read_only_text_test PRIVATE neurovision_core comctl32)
add_test(NAME read_only_text COMMAND read_only_text_test)
add_executable(python_search_test tests/python_search.cpp)
target_link_libraries(python_search_test PRIVATE neurovision_core)
add_test(NAME python_search COMMAND python_search_test)
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(NAME local_mcp COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mcp.py"
                                    "$<TARGET_FILE:neurovision_selftest>")
    set_tests_properties(local_mcp PROPERTIES TIMEOUT 60)
    add_test(NAME assistant_gate COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_assistant.py")
    add_test(NAME hearing COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ear.py")
endif()
