cmake_minimum_required(VERSION 3.25)
project(HEFW LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent)
find_path(COMPAT_ROOT include/qt6/QtCore5Compat/QTextCodec
    HINTS "${PROJECT_SOURCE_DIR}/build/packages/ucrt64" "$ENV{UCRT64_ROOT}" REQUIRED)
qt_standard_project_setup()
add_subdirectory(third_party)
add_library(hefw_xml STATIC src/xml/XmlDocument.cpp src/xml/XmlFormat.cpp)
target_include_directories(hefw_xml PUBLIC src)
target_link_libraries(hefw_xml PUBLIC Qt6::Core PRIVATE tree_xml)

add_library(hefw_project STATIC src/project/Project.cpp src/project/Project.h)
add_custom_target(hefw_definitions COMMAND "${CMAKE_COMMAND}" -E copy_directory
    "${PROJECT_SOURCE_DIR}/definitions" "${CMAKE_CURRENT_BINARY_DIR}/definitions")
add_library(hefw_game STATIC src/publishing/Publisher.cpp src/game/Definitions.cpp src/game/VanillaAdapter.cpp src/game/Pathfinder.cpp src/game/Content.cpp src/preview/Simulation.cpp src/preview/VirtualSystem.cpp src/preview/NetLayout.cpp src/preview/Diagnostics.cpp src/gametest/Route.cpp)
add_library(hefw_layout STATIC src/layout/FlowLayout.cpp)
target_link_libraries(hefw_layout PUBLIC hefw_game)
if(WIN32)
    set(PTY src/terminal/PtyWindows.cpp)
else()
    set(PTY src/terminal/PtyUnix.cpp)
endif()
add_library(hefw_terminal STATIC src/terminal/Screen.cpp src/terminal/Screen.h src/terminal/Pty.h ${PTY})
target_include_directories(hefw_terminal PUBLIC src)
target_link_libraries(hefw_terminal PUBLIC Qt6::Core)
add_library(hefw_theme STATIC src/ui/Theme.cpp src/ui/Theme.h src/ui/Language.cpp src/ui/Language.h)
target_include_directories(hefw_theme PUBLIC src)
target_link_libraries(hefw_theme PUBLIC Qt6::Widgets)
qt_add_resources(hefw_theme theme PREFIX /hefw BASE resources
    FILES resources/chevron-down.png resources/chevron-down@2x.png resources/en.json)
add_library(hefw_canvas STATIC src/canvas/MapView.cpp src/canvas/MapView.h
    src/canvas/GroupStage.cpp src/canvas/GroupStage.h src/canvas/CanvasEdit.h)
target_link_libraries(hefw_canvas PUBLIC hefw_layout hefw_theme Qt6::Widgets)
target_include_directories(hefw_game PUBLIC src)
target_link_libraries(hefw_game PUBLIC Qt6::Core PRIVATE tree_xml)
add_library(hefw_editor STATIC src/project/Identity.cpp src/editor/EditService.cpp)
target_link_libraries(hefw_editor PUBLIC hefw_game)
target_include_directories(hefw_project PUBLIC src)
target_link_libraries(hefw_project PUBLIC Qt6::Core)

find_path(MEDIA_ROOT include/qt6/QtMultimedia/QMediaPlayer
    HINTS "${PROJECT_SOURCE_DIR}/build/packages/ucrt64" "$ENV{UCRT64_ROOT}" REQUIRED)
add_library(hefw_ui STATIC src/preview/PreviewPanel.h src/preview/PreviewPanel.cpp
    src/preview/SimulationHost.h src/preview/SimulationHost.cpp src/preview/GameLook.h src/preview/GameLook.cpp
    src/preview/NetMapView.h src/preview/NetMapView.cpp src/preview/GamePage.h src/preview/GamePage.cpp src/preview/SystemPanel.cpp src/preview/SystemPanel.h
    src/ui/MainWindow.cpp src/ui/MainWindow.h
    src/ui/CallsPanel.cpp src/ui/CallsPanel.h
    src/ui/GamePanel.cpp src/ui/GamePanel.h
    src/ui/SearchPanel.cpp src/ui/SearchPanel.h
    src/ui/RenameDialog.cpp src/ui/RenameDialog.h
    src/ui/DeleteDialog.cpp src/ui/DeleteDialog.h
    src/ui/TerminalPanel.cpp src/ui/TerminalPanel.h
    src/gametest/GameTest.cpp src/gametest/GameTest.h
    src/ui/GameTestDialog.cpp src/ui/GameTestDialog.h
    src/ui/GameTestPanel.cpp src/ui/GameTestPanel.h
    src/ui/EntryDialog.cpp src/ui/EntryDialog.h
    src/ui/ProjectDialog.cpp src/ui/ProjectDialog.h
    src/ui/FlowEditor.cpp src/ui/FlowEditor.h
    src/ui/FieldEdit.cpp src/ui/FieldEdit.h
    src/ui/ManagerPage.cpp src/ui/ManagerPage.h
    src/ui/XmlAssist.cpp src/ui/ScintillaEditor.cpp src/ui/ScintillaEditor.h
    src/ui/ProjectGuard.cpp src/ui/FileTabs.cpp src/ui/Workspace.cpp src/ui/FileTabs.h src/ui/FilePreview.cpp)
qt_add_resources(hefw_ui gametest PREFIX /hefw BASE src/gametest FILES src/gametest/GameTestPlugin.cs)
target_include_directories(hefw_ui PRIVATE "${MEDIA_ROOT}/include/qt6")
target_link_libraries(hefw_ui PRIVATE "${MEDIA_ROOT}/lib/libQt6MultimediaWidgets.dll.a"
    "${MEDIA_ROOT}/lib/libQt6Multimedia.dll.a")
target_include_directories(hefw_ui PUBLIC src)
target_link_libraries(hefw_ui PUBLIC Qt6::Widgets hefw_project hefw_xml hefw_canvas hefw_editor hefw_terminal scintilla PRIVATE Qt6::Concurrent)

qt_add_executable(HEFW WIN32 src/app/main.cpp)
target_link_libraries(HEFW PRIVATE hefw_ui)
add_dependencies(HEFW hefw_definitions)

if(WIN32)
    find_program(PF_CSC csc.exe PATHS "$ENV{SystemRoot}/Microsoft.NET/Framework64/v4.0.30319" NO_DEFAULT_PATH REQUIRED)
    set(CECIL "${CMAKE_SOURCE_DIR}/third_party/cecil/Mono.Cecil.dll")
    file(TO_NATIVE_PATH "${CMAKE_SOURCE_DIR}/src/game/PfReader.cs" PF_SOURCE)
    add_custom_command(OUTPUT PfReader.exe Mono.Cecil.dll
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CECIL}" Mono.Cecil.dll
        COMMAND "${PF_CSC}" /nologo /optimize+ /out:PfReader.exe /reference:System.Web.Extensions.dll
                /reference:Mono.Cecil.dll "${PF_SOURCE}"
        DEPENDS src/game/PfReader.cs "${CECIL}" VERBATIM)
    add_custom_target(pf_reader DEPENDS PfReader.exe Mono.Cecil.dll)
    add_dependencies(HEFW pf_reader)
endif()

if(MINGW)
    add_custom_command(TARGET HEFW POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DAPP=$<TARGET_FILE:HEFW>"
            "-DBIN=$<TARGET_FILE_DIR:Qt6::Core>"
            "-DMEDIA=${MEDIA_ROOT}"
            "-DCOMPAT=${COMPAT_ROOT}"
            "-DPLATFORM=$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>"
            "-DOBJDUMP=${CMAKE_OBJDUMP}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/DeployUcrt.cmake"
        VERBATIM)
    set_property(TARGET HEFW APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/DeployUcrt.cmake")
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(WindowTest tests/WindowTest.cpp)
    add_dependencies(WindowTest HEFW)
    if(WIN32)
        file(TO_NATIVE_PATH "${CMAKE_SOURCE_DIR}/tests/PfFixture.cs" FIXTURE_SOURCE)
        add_custom_command(OUTPUT PfFixture.dll
            COMMAND "${PF_CSC}" /nologo /target:library /out:PfFixture.dll "${FIXTURE_SOURCE}"
            DEPENDS tests/PfFixture.cs VERBATIM)
        add_custom_target(pf_fixture DEPENDS PfFixture.dll)
        add_dependencies(WindowTest pf_fixture)
    endif()
    target_link_libraries(WindowTest PRIVATE hefw_ui Qt6::Test)
    target_compile_definitions(WindowTest PRIVATE HEFW_SOURCE="${CMAKE_SOURCE_DIR}")
    add_test(NAME WindowTest COMMAND WindowTest -platform offscreen -v1 -o WindowTest.log,txt -o -,txt)
    if(MINGW)
        set_tests_properties(WindowTest PROPERTIES TIMEOUT 55
            ENVIRONMENT "QT_QPA_PLATFORM_PLUGIN_PATH=$<TARGET_FILE_DIR:Qt6::QOffscreenIntegrationPlugin>")
        add_test(NAME StandaloneStartup COMMAND HEFW --smoke-test)
        set_tests_properties(StandaloneStartup PROPERTIES TIMEOUT 15
            ENVIRONMENT "PATH=$ENV{SystemRoot}/System32;QT_PLUGIN_PATH=;QT_QPA_PLATFORM_PLUGIN_PATH=;QT_QPA_PLATFORM=windows")
    endif()
endif()
