cmake_minimum_required(VERSION 3.24)
project(MyEdNative VERSION 0.8.6 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_library(myed_vterm STATIC third_party/libvterm/src/encoding.c third_party/libvterm/src/keyboard.c third_party/libvterm/src/mouse.c third_party/libvterm/src/parser.c third_party/libvterm/src/pen.c third_party/libvterm/src/screen.c third_party/libvterm/src/state.c third_party/libvterm/src/unicode.c third_party/libvterm/src/vterm.c)
target_include_directories(myed_vterm PUBLIC third_party/libvterm/include PRIVATE third_party/libvterm/src)
if(MSVC)
  target_compile_definitions(myed_vterm PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets PrintSupport Network)
qt_standard_project_setup()
execute_process(COMMAND git rev-parse --short=12 HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" OUTPUT_VARIABLE MYED_BUILD_ID OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT MYED_BUILD_ID)
  set(MYED_BUILD_ID "unknown")
endif()
configure_file(src/version.hpp.in generated/version.hpp @ONLY)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/MyEdVersion.iss" "#define MyEdVersion \"${PROJECT_VERSION}\"\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/MyEdVersion.iss" DESTINATION .)
qt_add_executable(MyEd WIN32 MACOSX_BUNDLE
  src/main.cpp
  src/stability.cpp
  src/settings_restore.cpp
  src/window_maintenance.cpp
  src/followup_tests.cpp
  src/crash_monitor.cpp
  src/window_stability.cpp
  src/stability_tests.cpp
  src/window_command_center.cpp
  src/window_connections.cpp
  src/ux_tests.cpp
  src/panel_popup_tests.cpp
  src/window_next_batch.cpp
  src/window_settings_center.cpp
  src/next_batch_tests.cpp
  src/window_recovery.cpp
  src/window_git.cpp
  src/window_debug.cpp
  src/window_tests.cpp
  src/window_task_flow.cpp
  src/window_project_environment.cpp
  src/batch151_tests.cpp
  src/debug_task_tests.cpp
  src/window_insight.cpp
  src/window_advanced_search.cpp
  src/insight_tests.cpp
  src/lsp_tests.cpp
  src/lsp_health_tests.cpp
  src/window_completion_settings.cpp
  src/smoke_tests.cpp
  src/window_extensions.cpp
  src/extension_tests.cpp
  src/window_task_tools.cpp
  src/window_document_tools.cpp
  src/window_layout_tools.cpp
  src/window_project_tools.cpp
  src/window_file_management.cpp
  src/window_content_tools.cpp
  src/window_data_tools.cpp
  src/window_file_tools.cpp
  src/window_snippets.cpp
  src/window_text_operations.cpp
  src/window_editing_tools.cpp
  src/window_ui.cpp
  src/window_appearance.cpp
  src/window_documents.cpp
  src/window_language.cpp
  src/window_search.cpp
  src/window_hierarchy.cpp
  src/window_explorer.cpp
  src/window_workspace.cpp
)
target_include_directories(MyEd PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(MyEd PRIVATE Qt6::Widgets Qt6::PrintSupport Qt6::Network myed_vterm)
if(MSVC)
  target_compile_options(MyEd PRIVATE /utf-8 $<$<CONFIG:Release>:/Zi>)
  target_link_options(MyEd PRIVATE $<$<CONFIG:Release>:/DEBUG:FULL> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
endif()
qt_add_resources(MyEd branding PREFIX "/" FILES packaging/myed.ico)
if(WIN32)
  target_link_libraries(MyEd PRIVATE dbghelp psapi)
  enable_language(RC)
  target_sources(MyEd PRIVATE packaging/myed.rc)
  target_include_directories(MyEd PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/packaging")
  target_compile_definitions(MyEd PRIVATE _WIN32_WINNT=0x0A00 NOMINMAX)
endif()
foreach(font_file FiraCode-Medium.ttf FiraCode-LICENSE.txt)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/${font_file}")
    install(FILES "src/${font_file}" DESTINATION bin/fonts)
  endif()
endforeach()
install(FILES third_party/libvterm/LICENSE DESTINATION share/MyEd/licenses/libvterm)
install(FILES docs/EXTENSIONS.md docs/BATCH_76_100_AR.md docs/BATCH_101_150_AR.md docs/BATCH_151_250_AR.md docs/BATCH_251_275_AR.md docs/FIX_0_6_2_AR.md docs/UX_0_7_0_AR.md docs/STABILITY_0_8_0_AR.md docs/STABILITY_0_8_1_AR.md docs/LANGUAGE_SERVICES_0_8_2_AR.md docs/RESILIENCE_0_8_3_AR.md docs/INDEX_INTEGRITY_0_8_4_AR.md DESTINATION share/MyEd/docs)
install(TARGETS MyEd RUNTIME DESTINATION bin BUNDLE DESTINATION .)
qt_generate_deploy_app_script(TARGET MyEd OUTPUT_SCRIPT deployment NO_UNSUPPORTED_PLATFORM_ERROR)
install(SCRIPT ${deployment})
configure_file(cmake/integrity.cmake generated/integrity.cmake @ONLY)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/generated/integrity.cmake")
enable_testing()
add_test(NAME native_smoke COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:MyEd>" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_smoke.cmake")
set_tests_properties(native_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

add_test(NAME panel_popup_smoke COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:MyEd>" "-DMODE=--panel-smoke" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_smoke.cmake")
if(WIN32)
  set_tests_properties(panel_popup_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows" TIMEOUT 45)
else()
  set_tests_properties(panel_popup_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
endif()

add_test(NAME stability_smoke COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:MyEd>" "-DMODE=--stability-smoke" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_smoke.cmake")
set_tests_properties(stability_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

add_test(NAME performance_smoke COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:MyEd>" "-DMODE=--performance-smoke" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_smoke.cmake")
set_tests_properties(performance_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

add_test(NAME stability_followup_smoke COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:MyEd>" "-DMODE=--followup-smoke" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_smoke.cmake")
set_tests_properties(stability_followup_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

add_test(NAME lsp_health_smoke COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:MyEd>" "-DMODE=--lsp-health-smoke" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_smoke.cmake")
set_tests_properties(lsp_health_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

if(WIN32)
  qt_add_executable(MyEdCrashProbe src/crash_probe.cpp src/crash_monitor.cpp)
  target_include_directories(MyEdCrashProbe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
  target_link_libraries(MyEdCrashProbe PRIVATE Qt6::Widgets dbghelp)
  add_test(NAME crash_context_smoke COMMAND MyEdCrashProbe)
  set_tests_properties(crash_context_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
endif()

qt_add_executable(MyEdLspProbe src/lsp_probe.cpp src/lsp_health_tests.cpp src/lsp_tests.cpp)
target_include_directories(MyEdLspProbe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(MyEdLspProbe PRIVATE Qt6::Widgets)
add_test(NAME lsp_resilience_probe COMMAND MyEdLspProbe)
set_tests_properties(lsp_resilience_probe PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

qt_add_executable(MyEdIndexProbe src/index_probe.cpp)
target_link_libraries(MyEdIndexProbe PRIVATE Qt6::Core)
add_test(NAME index_consistency_probe COMMAND MyEdIndexProbe)
set_tests_properties(index_consistency_probe PROPERTIES TIMEOUT 60)

add_test(NAME hierarchy_smoke COMMAND ${CMAKE_COMMAND} "-DPROGRAM=$<TARGET_FILE:MyEd>" "-DMODE=--hierarchy-smoke" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_smoke.cmake")
set_tests_properties(hierarchy_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
