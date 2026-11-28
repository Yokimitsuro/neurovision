cmake_minimum_required(VERSION 3.21)
project(NeuroVision LANGUAGES CXX)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT WIN32)
    message(FATAL_ERROR "The desktop source currently requires Windows.")
endif()
enable_language(RC)

add_library(neurovision_core STATIC
    src/capture/camera_capture.cpp
    src/capture/scoped_capture.cpp
    src/capture/video_file.cpp
    src/capture/visual_frame.cpp
    src/capture/windows_gpu.cpp
    src/integrations/local_feed.cpp
    src/session/session.cpp
    src/vision/camera_motion.cpp
    src/vision/perception.cpp
    src/vision/reading.cpp
    src/vision/scene.cpp
    src/vision/temporal.cpp
)
target_include_directories(neurovision_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(neurovision_core PUBLIC cxx_std_20)
target_compile_definitions(neurovision_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_link_libraries(neurovision_core PUBLIC d3d11 dxgi d3dcompiler windowsapp advapi32 mf mfplat mfreadwrite mfuuid ole32 dwmapi)

add_executable(neurovision src/cli/main.cpp)
target_link_libraries(neurovision PRIVATE neurovision_core shell32)

add_executable(neurovision_ui WIN32
    src/desktop/alerts.cpp
    src/desktop/capture_ui.cpp
    src/desktop/desktop_ui.cpp
    src/desktop/history.cpp
    src/desktop/language_ui.cpp
    src/desktop/layout.cpp
    src/desktop/locale.cpp
    src/desktop/preferences.cpp
    src/desktop/resources.rc
    src/desktop/source_picker.cpp
    src/desktop/text_format.cpp
    src/integrations/assistant_process.cpp
)
target_link_libraries(neurovision_ui PRIVATE neurovision_core comctl32 comdlg32 shell32 dwmapi)
target_include_directories(neurovision_ui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/assets")
set_source_files_properties(src/desktop/resources.rc PROPERTIES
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
    src/integrations/observer_backends.py
    DESTINATION cli COMPONENT cli
)

enable_testing()
add_test(NAME visual_pipeline COMMAND neurovision_selftest --gpu)
add_test(NAME temporal_memory COMMAND neurovision_selftest --memory)
add_test(NAME camera_motion COMMAND neurovision_selftest --camera)
add_test(NAME scene_timeline COMMAND neurovision_selftest --scenes)
add_test(NAME reader_recovery COMMAND neurovision_selftest --reader)
set_tests_properties(reader_recovery PROPERTIES TIMEOUT 40)
add_executable(language_preferences_test tests/language_preferences.cpp src/desktop/preferences.cpp)
target_link_libraries(language_preferences_test PRIVATE neurovision_core)
add_test(NAME language_preferences COMMAND language_preferences_test)
add_executable(timeline_rows_test tests/timeline_rows.cpp)
target_include_directories(timeline_rows_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(timeline_rows_test PRIVATE cxx_std_20)
add_test(NAME timeline_rows COMMAND timeline_rows_test)
add_executable(read_only_text_test tests/read_only_text.cpp)
target_link_libraries(read_only_text_test PRIVATE neurovision_core comctl32)
add_test(NAME read_only_text COMMAND read_only_text_test)
add_executable(python_search_test tests/python_search.cpp src/integrations/assistant_process.cpp)
target_link_libraries(python_search_test PRIVATE neurovision_core)
add_test(NAME python_search COMMAND python_search_test)
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(NAME local_mcp COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mcp.py"
                                    "$<TARGET_FILE:neurovision_selftest>")
    set_tests_properties(local_mcp PROPERTIES TIMEOUT 18)
    add_test(NAME assistant_gate COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_assistant.py")
endif()
