cmake_minimum_required(VERSION 3.25)

project(Fragman VERSION 0.2.4 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(UNIX AND NOT APPLE)
    option(FRAGMAN_EMBED_LIBOBS_DIR
        "Compile the absolute FRAGMAN_LIBOBS_DIR path into the binary (developer builds only)" OFF)

    add_compile_options(
        "$<$<NOT:$<CONFIG:Debug>>:-ffunction-sections;-fdata-sections>"
        "$<$<NOT:$<CONFIG:Debug>>:-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}/=>"
        "$<$<NOT:$<CONFIG:Debug>>:-ffile-prefix-map=${CMAKE_CURRENT_BINARY_DIR}/=>"
    )
    add_link_options("$<$<NOT:$<CONFIG:Debug>>:-Wl,--gc-sections;-Wl,--as-needed>")
endif()

if(WIN32 AND NOT DEFINED CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO)
    set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release RelWithDebInfo MinSizeRel)
endif()
if(WIN32 AND NOT DEFINED CMAKE_MAP_IMPORTED_CONFIG_MINSIZEREL)
    set(CMAKE_MAP_IMPORTED_CONFIG_MINSIZEREL Release MinSizeRel RelWithDebInfo)
endif()

# The public half of the Ed25519 key that signs the update manifests, in base64.
# Without a key the app only tells about new versions.
set(FRAGMAN_UPDATE_PUBLIC_KEY "/m2HRn1ymSYB1vKKU/DlYV0cCw5/hqQImCCVcMjzSRs=" CACHE STRING
    "Key that updates have to be signed with")

find_package(Qt6 6.5 REQUIRED COMPONENTS
    Core
    Gui
    Widgets
    Qml
    Quick
    QuickControls2
    QuickLayouts
    Network
)
find_package(Qt6 COMPONENTS LinguistTools Test QUIET)
if(NOT TARGET Qt6::GuiPrivate)
    find_package(Qt6 COMPONENTS GuiPrivate QUIET)
endif()

qt_standard_project_setup(REQUIRES 6.5)

find_package(spdlog CONFIG REQUIRED)

find_package(unofficial-sqlite3 CONFIG QUIET)
if(TARGET unofficial::sqlite3::sqlite3)
    set(FRAGMAN_SQLITE_TARGET unofficial::sqlite3::sqlite3)
else()
    find_package(SQLite3 REQUIRED)
    if(TARGET SQLite3::SQLite3)
        set(FRAGMAN_SQLITE_TARGET SQLite3::SQLite3)
    else()
        set(FRAGMAN_SQLITE_TARGET SQLite::SQLite3)
    endif()
endif()

set_source_files_properties(src/ui/Theme.qml
    PROPERTIES
        QT_QML_SINGLETON_TYPE TRUE
        QT_RESOURCE_ALIAS Theme.qml
)
set_source_files_properties(src/ui/Main.qml
    PROPERTIES
        QT_RESOURCE_ALIAS Main.qml
)
set_source_files_properties(src/ui/components/ToggleSwitch.qml
    PROPERTIES
        QT_RESOURCE_ALIAS ToggleSwitch.qml
)
set_source_files_properties(src/ui/components/SegmentedControl.qml
    PROPERTIES
        QT_RESOURCE_ALIAS SegmentedControl.qml
)
set_source_files_properties(src/ui/components/StageButton.qml
    PROPERTIES
        QT_RESOURCE_ALIAS StageButton.qml
)
set_source_files_properties(src/ui/components/DeleteButton.qml
    PROPERTIES
        QT_RESOURCE_ALIAS DeleteButton.qml
)
set_source_files_properties(src/ui/views/HomeView.qml
    PROPERTIES
        QT_RESOURCE_ALIAS HomeView.qml
)
set_source_files_properties(src/ui/components/MediaCard.qml
    PROPERTIES
        QT_RESOURCE_ALIAS MediaCard.qml
)
set_source_files_properties(src/ui/components/StageMenu.qml
    PROPERTIES
        QT_RESOURCE_ALIAS StageMenu.qml
)
set_source_files_properties(src/ui/components/TrimBar.qml
    PROPERTIES
        QT_RESOURCE_ALIAS TrimBar.qml
)
set_source_files_properties(src/ui/components/MarkupLayer.qml
    PROPERTIES
        QT_RESOURCE_ALIAS MarkupLayer.qml
)
set_source_files_properties(src/ui/components/GlyphIcon.qml
    PROPERTIES
        QT_RESOURCE_ALIAS GlyphIcon.qml
)
set_source_files_properties(src/ui/components/CommandPalette.qml
    PROPERTIES
        QT_RESOURCE_ALIAS CommandPalette.qml
)
set_source_files_properties(src/ui/components/CropOverlay.qml
    PROPERTIES
        QT_RESOURCE_ALIAS CropOverlay.qml
)
set_source_files_properties(src/ui/components/ZoomArea.qml
    PROPERTIES
        QT_RESOURCE_ALIAS ZoomArea.qml
)
set_source_files_properties(src/ui/components/PopoutPlayer.qml
    PROPERTIES
        QT_RESOURCE_ALIAS PopoutPlayer.qml
)
set_source_files_properties(src/ui/components/OsdToast.qml
    PROPERTIES
        QT_RESOURCE_ALIAS OsdToast.qml
)
set_source_files_properties(src/ui/components/DarkScrollBar.qml
    PROPERTIES
        QT_RESOURCE_ALIAS DarkScrollBar.qml
)
set_source_files_properties(src/ui/components/DarkToolTip.qml
    PROPERTIES
        QT_RESOURCE_ALIAS DarkToolTip.qml
)
set_source_files_properties(src/ui/components/DarkComboBox.qml
    PROPERTIES
        QT_RESOURCE_ALIAS DarkComboBox.qml
)
set_source_files_properties(src/ui/components/DarkSlider.qml
    PROPERTIES
        QT_RESOURCE_ALIAS DarkSlider.qml
)
set_source_files_properties(src/ui/components/SmoothWheelHandler.qml
    PROPERTIES
        QT_RESOURCE_ALIAS SmoothWheelHandler.qml
)
set_source_files_properties(src/ui/views/FocusView.qml
    PROPERTIES
        QT_RESOURCE_ALIAS FocusView.qml
)
set_source_files_properties(src/ui/views/LibraryView.qml
    PROPERTIES
        QT_RESOURCE_ALIAS LibraryView.qml
)
set_source_files_properties(src/ui/views/SettingsView.qml
    PROPERTIES
        QT_RESOURCE_ALIAS SettingsView.qml
)
set_source_files_properties(src/ui/views/EditorView.qml
    PROPERTIES
        QT_RESOURCE_ALIAS EditorView.qml
)

qt_add_qml_module(fragman_ui
    URI Fragman.UI
    VERSION 1.0
    STATIC
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/qml/Fragman/UI"
    SOURCES
        src/editor/MpvItem.h
        src/editor/MpvItem.cpp
    src/editor/FrameTexture.h
    src/editor/FrameTexture.cpp
        src/editor/ScrubFrames.cpp
        src/ui/WaveformItem.h
        src/ui/WaveformItem.cpp
    QML_FILES
        src/ui/Theme.qml
        src/ui/Main.qml
        src/ui/components/ToggleSwitch.qml
        src/ui/components/SegmentedControl.qml
        src/ui/components/StageButton.qml
        src/ui/components/SoundButton.qml
        src/ui/components/DeleteButton.qml
        src/ui/components/MediaCard.qml
        src/ui/components/StageMenu.qml
        src/ui/components/TrimBar.qml
        src/ui/components/GlyphIcon.qml
        src/ui/components/MarkupLayer.qml
        src/ui/components/CommandPalette.qml
        src/ui/components/ConfirmPanel.qml
        src/ui/components/CropOverlay.qml
        src/ui/components/ZoomArea.qml
        src/ui/components/ClickCounter.qml
        src/ui/components/PlayPulse.qml
        src/ui/components/FileDrag.qml
        src/ui/components/MergePanel.qml
        src/ui/components/GamePanel.qml
        src/ui/components/KeyBox.qml
        src/ui/components/WindowKeyBox.qml
        src/ui/components/StagePanel.qml
        src/ui/components/IntroPanel.qml
        src/ui/components/NewsPanel.qml
        src/ui/components/ReportPanel.qml
        src/ui/components/PopoutPlayer.qml
        src/ui/components/OsdToast.qml
        src/ui/components/DarkScrollBar.qml
        src/ui/components/DarkToolTip.qml
        src/ui/components/DarkComboBox.qml
        src/ui/components/DarkSlider.qml
        src/ui/components/ShotEditor.qml
        src/ui/components/SmoothWheelHandler.qml
        src/ui/views/FocusView.qml
        src/ui/views/HomeView.qml
        src/ui/views/LibraryView.qml
        src/ui/views/SettingsView.qml
        src/ui/views/EditorView.qml
)

if(TARGET Qt6::GuiPrivate AND Qt6_VERSION VERSION_GREATER_EQUAL 6.6)
    target_link_libraries(fragman_ui PRIVATE Qt6::GuiPrivate)
    target_compile_definitions(fragman_ui PRIVATE FRAGMAN_HAS_RHI=1)
endif()

target_include_directories(fragman_ui
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/editor"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/ui"
)

target_link_libraries(fragman_ui
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
)

if(MSVC)
    target_compile_options(fragman_ui PRIVATE /W4 /utf-8 /permissive- $<$<NOT:$<CONFIG:Debug>>:/Gw>)
else()
    target_compile_options(fragman_ui PRIVATE -Wall -Wextra -Wpedantic)
endif()

qt_add_library(fragman_core STATIC
    src/capture/ICaptureBackend.h
    src/capture/AudioLevels.h
    src/capture/AudioLevels.cpp
    src/capture/AudioHistory.h
    src/capture/AudioHistory.cpp
    src/capture/AudioRouting.h
    src/capture/AudioRouting.cpp
    src/capture/ProcessAudio.h
    src/capture/ProcessAudio.cpp
    src/capture/ProcessAudioLinux.cpp
    src/capture/ProgramMixes.h
    src/capture/ProgramMixes.cpp
    src/capture/ObsCommon.h
    src/capture/CleanupQueue.h
    src/capture/ObsCommon.cpp
    src/capture/WindowsObsBackend.h
    src/capture/WindowsObsBackend.cpp
    src/capture/Markup.h
    src/capture/ScreenshotService.h
    src/capture/Markup.cpp
    src/capture/ScreenshotService.cpp
    src/library/ClipMedia.h
    src/library/ClipMedia.cpp
    src/library/GameNames.h
    src/library/GameNames.cpp
    src/library/MediaText.h
    src/library/MediaText.cpp
    src/library/Database.h
    src/library/Database.cpp
    src/library/HdrColors.h
    src/library/HdrColors.cpp
    src/library/Thumbnailer.h
    src/library/Thumbnailer.cpp
    src/library/LibraryModel.h
    src/library/FileTrash.cpp
    src/library/LibraryModel.cpp
    src/editor/MediaEditorController.h
    src/editor/MediaEditorController.cpp
    src/editor/ExportQueue.h
    src/editor/ExportQueue.cpp
    src/core/ConfigManager.h
    src/core/ConfigManager.cpp
    src/core/HotkeyManager.h
    src/core/FilePicker.cpp
    src/core/FormerName.cpp
    src/core/FormerName.h
    src/core/ProblemReport.cpp
    src/core/ProblemReport.h
    src/core/WindowKeys.cpp
    src/core/WindowKeys.h
    src/core/HotkeyManager.cpp
    src/core/UpdatePackage.h
    src/core/UpdatePackage.cpp
    src/core/Updater.h
    src/core/Updater.cpp
    src/core/Watchdog.h
    src/core/Watchdog.cpp
    src/core/AppCore.h
    src/core/AppCore.cpp
    src/core/AppCoreCapture.cpp
    src/core/ShortcutInhibitor.cpp
    src/core/ShortcutInhibitor.h
    src/core/AppCoreHardware.cpp
    src/core/AppCoreLibrary.cpp
    src/core/AppCoreOsd.cpp
    src/core/AppCoreSettings.cpp
    src/core/AppCoreWindow.cpp
    src/core/Win32WindowChrome.h
    src/core/Win32WindowChrome.cpp
    src/core/NativeOsdOverlay.h
    src/core/NativeOsdOverlay.cpp
)

add_library(monocypher STATIC
    third_party/monocypher/monocypher.c
    third_party/monocypher/monocypher-ed25519.c
)
target_include_directories(monocypher SYSTEM PUBLIC third_party/monocypher)

target_include_directories(fragman_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(fragman_core
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Qml
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::QuickLayouts
        Qt6::Network
        spdlog::spdlog
        ${FRAGMAN_SQLITE_TARGET}
        fragman_ui
        fragman_uiplugin
    PRIVATE
        monocypher
)

target_compile_definitions(fragman_core PUBLIC FRAGMAN_VERSION="${PROJECT_VERSION}")
set_source_files_properties(src/core/Updater.cpp PROPERTIES
    COMPILE_DEFINITIONS "FRAGMAN_UPDATE_PUBLIC_KEY=\"${FRAGMAN_UPDATE_PUBLIC_KEY}\"")

if(WIN32)
    target_compile_definitions(fragman_core PUBLIC NOMINMAX)
    target_link_libraries(fragman_core
        PUBLIC
            user32
            gdi32
            ole32
            wintrust
            psapi
            winmm
            version
            dwmapi
            dxgi
    )
    set(FRAGMAN_LIBOBS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libobs")
    if(EXISTS "${FRAGMAN_LIBOBS_DIR}/include/obs.h" AND EXISTS "${FRAGMAN_LIBOBS_DIR}/lib/obs.lib")
        target_include_directories(fragman_core SYSTEM PRIVATE "${FRAGMAN_LIBOBS_DIR}/include")
        target_link_libraries(fragman_core PRIVATE "${FRAGMAN_LIBOBS_DIR}/lib/obs.lib")
        target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_LIBOBS=1)
    endif()

    set(FRAGMAN_LIBMPV_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libmpv")
    if(EXISTS "${FRAGMAN_LIBMPV_DIR}/include/mpv/client.h" AND EXISTS "${FRAGMAN_LIBMPV_DIR}/lib/mpv.lib")
        target_include_directories(fragman_ui SYSTEM PRIVATE "${FRAGMAN_LIBMPV_DIR}/include")
        target_link_libraries(fragman_ui PUBLIC "${FRAGMAN_LIBMPV_DIR}/lib/mpv.lib")
        target_compile_definitions(fragman_ui PUBLIC FRAGMAN_HAS_LIBMPV=1)
    endif()
else()
    find_path(LIBMPV_INCLUDE_DIR mpv/client.h)
    find_library(LIBMPV_LIBRARY mpv)
    if(LIBMPV_INCLUDE_DIR AND LIBMPV_LIBRARY)
        target_include_directories(fragman_ui PRIVATE "${LIBMPV_INCLUDE_DIR}")
        target_link_libraries(fragman_ui PUBLIC "${LIBMPV_LIBRARY}")
        target_compile_definitions(fragman_ui PUBLIC FRAGMAN_HAS_LIBMPV=1)
        set(_fragman_has_libmpv "ON")
    else()
        set(_fragman_has_libmpv "OFF")
    endif()

    if(UNIX AND NOT APPLE)
        find_package(PkgConfig QUIET)

        find_package(Qt6 6.5 REQUIRED COMPONENTS DBus)
        target_link_libraries(fragman_core PUBLIC Qt6::DBus)
        target_compile_definitions(fragman_core PUBLIC FRAGMAN_HAS_QT_DBUS=1)
        set(_fragman_has_qt_dbus "ON")

        find_package(Qt6 6.5 QUIET COMPONENTS WaylandClient Multimedia)
        if(Qt6WaylandClient_FOUND)
            target_link_libraries(fragman_core PRIVATE Qt6::WaylandClient)
            target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_QT_WAYLAND=1)
            set(_fragman_has_qt_wayland "ON")
        else()
            set(_fragman_has_qt_wayland "OFF")
        endif()

        if(Qt6Multimedia_FOUND)
            target_link_libraries(fragman_core PRIVATE Qt6::Multimedia)
            target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_QT_MULTIMEDIA=1)
            set(_fragman_has_qt_multimedia "ON")
        else()
            set(_fragman_has_qt_multimedia "OFF")
        endif()

        set(_fragman_has_libobs "OFF")
        set(FRAGMAN_LIBOBS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libobs"
            CACHE PATH "Path to bundled stripped headless libobs directory")
        set(_fragman_libobs_bundle_dir "")
        foreach(_fragman_libobs_candidate
            "${FRAGMAN_LIBOBS_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libobs")
            if(EXISTS "${_fragman_libobs_candidate}/include/obs.h"
               AND EXISTS "${_fragman_libobs_candidate}/lib/libobs.so")
                get_filename_component(_fragman_libobs_bundle_dir "${_fragman_libobs_candidate}" ABSOLUTE)
                break()
            endif()
        endforeach()

        find_path(FRAGMAN_SIMDE_INCLUDE_DIR simde/simde-common.h)
        if(_fragman_libobs_bundle_dir)
            set(FRAGMAN_LIBOBS_PROBE_INC "${_fragman_libobs_bundle_dir}/include")
        else()
            find_path(FRAGMAN_LIBOBS_PROBE_INC obs.h PATH_SUFFIXES obs)
        endif()
        set(_fragman_libobs_needs_simde FALSE)
        if(FRAGMAN_LIBOBS_PROBE_INC AND EXISTS "${FRAGMAN_LIBOBS_PROBE_INC}/util/sse-intrin.h")
            file(READ "${FRAGMAN_LIBOBS_PROBE_INC}/util/sse-intrin.h" _fragman_sse_hdr)
            string(FIND "${_fragman_sse_hdr}" "simde/" _fragman_simde_pos)
            if(NOT _fragman_simde_pos EQUAL -1)
                set(_fragman_libobs_needs_simde TRUE)
            endif()
        endif()

        if(_fragman_libobs_needs_simde AND NOT FRAGMAN_SIMDE_INCLUDE_DIR)
            set(_fragman_has_libobs "OFF (missing simde - run: sudo pacman -S --needed simde)")
            message(WARNING "libobs headers require SIMDe (<simde/x86/sse2.h>), which is not installed. Run: sudo pacman -S --needed simde")
        elseif(_fragman_libobs_bundle_dir)
            target_include_directories(fragman_core SYSTEM PRIVATE "${_fragman_libobs_bundle_dir}/include")
            target_link_libraries(fragman_core PRIVATE "${_fragman_libobs_bundle_dir}/lib/libobs.so")
            target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_LIBOBS=1)
            if(FRAGMAN_EMBED_LIBOBS_DIR)
                target_compile_definitions(fragman_core PRIVATE
                    FRAGMAN_LIBOBS_DIR="${_fragman_libobs_bundle_dir}")
            endif()
            set(_fragman_has_libobs "ON (bundled: ${_fragman_libobs_bundle_dir})")
        else()
            find_package(libobs CONFIG QUIET)
            if(TARGET OBS::libobs)
                set_property(TARGET OBS::libobs PROPERTY MAP_IMPORTED_CONFIG_DEBUG RelWithDebInfo Release MinSizeRel "")
                target_link_libraries(fragman_core PRIVATE OBS::libobs)
                target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_LIBOBS=1)
                set(_fragman_has_libobs "ON (OBS::libobs)")
            else()
                find_path(LIBOBS_INCLUDE_DIR obs.h PATH_SUFFIXES obs)
                find_library(LIBOBS_LIBRARY obs)
                if(LIBOBS_INCLUDE_DIR AND LIBOBS_LIBRARY)
                    target_include_directories(fragman_core SYSTEM PRIVATE "${LIBOBS_INCLUDE_DIR}")
                    target_link_libraries(fragman_core PRIVATE "${LIBOBS_LIBRARY}")
                    target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_LIBOBS=1)
                    set(_fragman_has_libobs "ON (manual)")
                endif()
            endif()
        endif()

        find_package(LayerShellQt CONFIG QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
        endif()
        if(TARGET PkgConfig::WAYLAND_CLIENT)
            target_link_libraries(fragman_core PRIVATE PkgConfig::WAYLAND_CLIENT)
            target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_WAYLAND_CLIENT=1)
        endif()
        if(TARGET LayerShellQt::Interface AND TARGET PkgConfig::WAYLAND_CLIENT)
            target_link_libraries(fragman_core PRIVATE LayerShellQt::Interface PkgConfig::WAYLAND_CLIENT)
            target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_LAYERSHELLQT=1)
            set(_fragman_has_layershellqt "ON")
        else()
            set(_fragman_has_layershellqt "OFF")
        endif()

        if(TARGET Qt6::GuiPrivate AND TARGET PkgConfig::WAYLAND_CLIENT)
            target_link_libraries(fragman_core PRIVATE Qt6::GuiPrivate PkgConfig::WAYLAND_CLIENT)
            target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_SHORTCUT_INHIBITOR=1)
        endif()

        find_package(KF6WindowSystem CONFIG QUIET)
        if(TARGET KF6::WindowSystem)
            target_link_libraries(fragman_core PRIVATE KF6::WindowSystem)
            target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_KWINDOWSYSTEM=1)
            set(_fragman_has_kwindowsystem "ON")
        else()
            set(_fragman_has_kwindowsystem "OFF")
        endif()

        set(_fragman_has_libpulse "OFF")
        set(_fragman_has_xcb "OFF")
        if(PkgConfig_FOUND)
            pkg_check_modules(LIBPULSE QUIET IMPORTED_TARGET libpulse)
            if(TARGET PkgConfig::LIBPULSE)
                target_link_libraries(fragman_core PRIVATE PkgConfig::LIBPULSE)
                target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_LIBPULSE=1)
                set(_fragman_has_libpulse "ON")
            endif()

            pkg_check_modules(XCB QUIET IMPORTED_TARGET xcb xcb-keysyms)
            if(TARGET PkgConfig::XCB)
                target_link_libraries(fragman_core PRIVATE PkgConfig::XCB)
                target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_XCB=1)
                set(_fragman_has_xcb "ON")
            endif()
        endif()

        target_sources(fragman_core PRIVATE
            src/capture/LinuxObsBackend.h
            src/capture/LinuxObsBackend.cpp
            src/capture/WaylandOutputs.h
            src/capture/WaylandOutputs.cpp
            src/core/KWinWindowTracker.h
            src/core/KWinWindowTracker.cpp
            src/core/LayerShell.h
            src/core/LayerShell.cpp
            src/core/LinuxDesktopIntegration.h
            src/core/LinuxDesktopIntegration.cpp
            src/core/LinuxHotkeyBackend.h
            src/core/LinuxHotkeyBackend.cpp
            src/core/LinuxOsdOverlay.h
            src/core/LinuxOsdOverlay.cpp
        )

        message(STATUS "Fragman Linux capabilities:")
        message(STATUS "  libobs          : ${_fragman_has_libobs}")
        message(STATUS "  libmpv          : ${_fragman_has_libmpv}")
        message(STATUS "  Qt6DBus         : ${_fragman_has_qt_dbus}")
        message(STATUS "  Qt6WaylandClient: ${_fragman_has_qt_wayland}")
        message(STATUS "  Qt6Multimedia   : ${_fragman_has_qt_multimedia}")
        message(STATUS "  LayerShellQt    : ${_fragman_has_layershellqt}")
        message(STATUS "  KF6WindowSystem : ${_fragman_has_kwindowsystem}")
        message(STATUS "  libpulse        : ${_fragman_has_libpulse}")
        message(STATUS "  xcb             : ${_fragman_has_xcb}")
    endif()
endif()

if(MSVC)
    target_compile_options(fragman_core PRIVATE /W4 /utf-8 /permissive- $<$<NOT:$<CONFIG:Debug>>:/Gw>)
else()
    target_compile_options(fragman_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(Qt6LinguistTools_FOUND)
    set_source_files_properties(
        translations/tr_TR.ts
        translations/en_US.ts
        PROPERTIES OUTPUT_LOCATION "${CMAKE_CURRENT_BINARY_DIR}/i18n"
    )
    qt_add_lrelease(
        LRELEASE_TARGET fragman_lrelease
        TS_FILES
            translations/tr_TR.ts
            translations/en_US.ts
        QM_FILES_OUTPUT_VARIABLE FRAGMAN_QM_FILES
    )
    add_dependencies(fragman_core fragman_lrelease)
    qt_add_resources(fragman_core "fragman_i18n"
        PREFIX "/i18n"
        BASE "${CMAKE_CURRENT_BINARY_DIR}/i18n"
        FILES ${FRAGMAN_QM_FILES}
    )
    target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_I18N_RESOURCES=1)
endif()

qt_add_resources(fragman_core "fragman_fonts"
    PREFIX "/fonts"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
    FILES
        assets/fonts/Barlow-Regular.ttf
        assets/fonts/Barlow-Medium.ttf
        assets/fonts/Barlow-SemiBold.ttf
        assets/fonts/Barlow-Bold.ttf
        assets/fonts/BarlowCondensed-Medium.ttf
        assets/fonts/BarlowCondensed-SemiBold.ttf
        assets/fonts/OFL.txt
)

qt_add_resources(fragman_core "fragman_sounds"
    PREFIX "/sounds"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/sounds"
    FILES
        assets/sounds/chime.wav
        assets/sounds/drop.wav
        assets/sounds/tap.wav
)

qt_add_resources(fragman_core "fragman_icons"
    PREFIX "/icons"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons"
    FILES
        assets/icons/fragman_16.png
        assets/icons/fragman_24.png
        assets/icons/fragman_32.png
        assets/icons/fragman_48.png
        assets/icons/fragman_64.png
        assets/icons/fragman_128.png
        assets/icons/fragman_256.png
)
target_compile_definitions(fragman_core PRIVATE FRAGMAN_HAS_ICON_RESOURCES=1)

qt_add_executable(Fragman
    src/main.cpp
)

target_link_libraries(Fragman PRIVATE fragman_core)

if(MSVC)
    target_compile_options(Fragman PRIVATE /W4 /utf-8 /permissive- $<$<NOT:$<CONFIG:Debug>>:/Gw>)
    target_link_options(Fragman PRIVATE $<$<NOT:$<CONFIG:Debug>>:/OPT:REF;/OPT:ICF>)
    if(EXISTS "${FRAGMAN_LIBMPV_DIR}/lib/mpv.lib")
        target_link_libraries(Fragman PRIVATE delayimp)
        target_link_options(Fragman PRIVATE /DELAYLOAD:libmpv-2.dll)
    endif()
else()
    target_compile_options(Fragman PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(make_update tools/make_update.cpp src/core/UpdatePackage.cpp src/core/UpdatePackage.h)
target_include_directories(make_update PRIVATE src)
target_link_libraries(make_update PRIVATE Qt6::Core monocypher)
if(MSVC)
    target_compile_options(make_update PRIVATE /W4 /utf-8 /permissive-)
else()
    target_compile_options(make_update PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(WIN32)
    configure_file(assets/fragman.rc.in "${CMAKE_CURRENT_BINARY_DIR}/fragman.rc" @ONLY)
    target_sources(Fragman PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/fragman.rc" assets/fragman.manifest)

    add_executable(former_launcher WIN32 src/former/Launcher.cpp
        "${CMAKE_CURRENT_BINARY_DIR}/fragman.rc" assets/fragman.manifest)
    set_target_properties(former_launcher PROPERTIES OUTPUT_NAME ClipStudio AUTOMOC OFF)
    target_compile_definitions(former_launcher PRIVATE UNICODE _UNICODE)
    add_dependencies(Fragman former_launcher)

    set_target_properties(Fragman PROPERTIES
        WIN32_EXECUTABLE TRUE
    )

    get_target_property(_fragman_qmake Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_fragman_qt_bin "${_fragman_qmake}" DIRECTORY)
    get_filename_component(_fragman_qt_root "${_fragman_qt_bin}" DIRECTORY)
    find_program(FRAGMAN_WINDEPLOYQT
        NAMES windeployqt windeployqt6
        HINTS "${_fragman_qt_bin}"
        NO_DEFAULT_PATH
    )

    if(FRAGMAN_WINDEPLOYQT)
        add_custom_command(TARGET Fragman POST_BUILD
            COMMAND "${FRAGMAN_WINDEPLOYQT}"
                --qmldir "${CMAKE_CURRENT_SOURCE_DIR}/src/ui"
                --no-compiler-runtime
                --no-opengl-sw
                --translations tr,en
                --force
                "$<$<CONFIG:Debug>:--debug>$<$<NOT:$<CONFIG:Debug>>:--release>"
                "$<TARGET_FILE:Fragman>"
            COMMENT "Deploying Qt6 QML and runtime dependencies with windeployqt"
        )
    endif()

    set(_fragman_offscreen_dll "${_fragman_qt_root}/plugins/platforms/$<$<CONFIG:Debug>:qoffscreend.dll>$<$<NOT:$<CONFIG:Debug>>:qoffscreen.dll>")
    set(_fragman_webp_dll "${_fragman_qt_root}/plugins/imageformats/$<$<CONFIG:Debug>:qwebpd.dll>$<$<NOT:$<CONFIG:Debug>>:qwebp.dll>")
    if(EXISTS "${_fragman_qt_root}/plugins/platforms/qoffscreen.dll")
        add_custom_command(TARGET Fragman POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Fragman>/platforms"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_fragman_offscreen_dll}" "$<TARGET_FILE_DIR:Fragman>/platforms/"
        )
    endif()
    if(EXISTS "${_fragman_qt_root}/plugins/imageformats/qwebp.dll")
        add_custom_command(TARGET Fragman POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Fragman>/imageformats"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_fragman_webp_dll}" "$<TARGET_FILE_DIR:Fragman>/imageformats/"
        )
    endif()

    add_custom_command(TARGET Fragman POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:Fragman>
            "$<TARGET_FILE_DIR:Fragman>"
        COMMAND_EXPAND_LISTS
        COMMENT "Copying runtime DLLs (spdlog, fmt, sqlite3, Qt)"
    )

    if(EXISTS "${FRAGMAN_LIBOBS_DIR}/bin/obs.dll")
        add_custom_command(TARGET Fragman POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${FRAGMAN_LIBOBS_DIR}/bin"
                "$<TARGET_FILE_DIR:Fragman>"
            COMMAND ${CMAKE_COMMAND} -E make_directory
                "$<TARGET_FILE_DIR:Fragman>/obs-plugins/64bit"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${FRAGMAN_LIBOBS_DIR}/obs-plugins/64bit"
                "$<TARGET_FILE_DIR:Fragman>/obs-plugins/64bit"
            COMMAND ${CMAKE_COMMAND} -E make_directory
                "$<TARGET_FILE_DIR:Fragman>/data"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${FRAGMAN_LIBOBS_DIR}/data"
                "$<TARGET_FILE_DIR:Fragman>/data"
            COMMENT "Deploying stripped headless libobs runtime and allowlisted plugins"
        )
    endif()

    if(EXISTS "${FRAGMAN_LIBMPV_DIR}/bin/libmpv-2.dll")
        add_custom_command(TARGET Fragman POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${FRAGMAN_LIBMPV_DIR}/bin/libmpv-2.dll"
                "$<TARGET_FILE_DIR:Fragman>/libmpv-2.dll"
            COMMENT "Deploying libmpv-2.dll"
        )
    endif()

    set(_fragman_ffmpeg_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg/bin")
    if(EXISTS "${_fragman_ffmpeg_dir}/ffmpeg.exe")
        add_custom_command(TARGET Fragman POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory
                "$<TARGET_FILE_DIR:Fragman>/ffmpeg/bin"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${_fragman_ffmpeg_dir}/ffmpeg.exe"
                "$<TARGET_FILE_DIR:Fragman>/ffmpeg/bin/ffmpeg.exe"
            COMMENT "Deploying ffmpeg.exe"
        )
    endif()
    if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_custom_command(TARGET Fragman POST_BUILD
            COMMAND ${CMAKE_COMMAND}
                "-DBUNDLE_DIR=$<TARGET_FILE_DIR:Fragman>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/prune_release_bundle.cmake"
            COMMENT "Pruning unused Qt/D3D12 plugins, ffprobe, duplicate hook, and extra locales for Release bundle"
        )
    endif()
endif()

if(UNIX AND NOT APPLE AND _fragman_libobs_bundle_dir)
    set_target_properties(Fragman PROPERTIES
        BUILD_RPATH "$ORIGIN/lib"
        INSTALL_RPATH "$ORIGIN/lib"
    )
    add_custom_command(TARGET Fragman POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Fragman>/lib"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${_fragman_libobs_bundle_dir}/lib"
            "$<TARGET_FILE_DIR:Fragman>/lib"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Fragman>/obs-plugins"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${_fragman_libobs_bundle_dir}/obs-plugins"
            "$<TARGET_FILE_DIR:Fragman>/obs-plugins"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Fragman>/data"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${_fragman_libobs_bundle_dir}/data"
            "$<TARGET_FILE_DIR:Fragman>/data"
        COMMENT "Deploying stripped headless libobs runtime and allowlisted plugins"
    )
    foreach(_helper obs-ffmpeg-mux obs-nvenc-test)
        if(EXISTS "${_fragman_libobs_bundle_dir}/bin/${_helper}")
            add_custom_command(TARGET Fragman POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${_fragman_libobs_bundle_dir}/bin/${_helper}"
                    "$<TARGET_FILE_DIR:Fragman>/${_helper}"
                COMMENT "Deploying ${_helper} helper next to Fragman"
            )
        endif()
    endforeach()
endif()

if(UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    install(TARGETS Fragman RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    if(_fragman_libobs_bundle_dir)
        install(DIRECTORY "${_fragman_libobs_bundle_dir}/lib" "${_fragman_libobs_bundle_dir}/obs-plugins"
            DESTINATION ${CMAKE_INSTALL_BINDIR}
            USE_SOURCE_PERMISSIONS
            FILES_MATCHING PATTERN "*.so" PATTERN "*.so.*")
        install(DIRECTORY "${_fragman_libobs_bundle_dir}/data"
            DESTINATION ${CMAKE_INSTALL_BINDIR}
            REGEX "/locale/" EXCLUDE)
        install(DIRECTORY "${_fragman_libobs_bundle_dir}/data/obs-plugins"
            DESTINATION ${CMAKE_INSTALL_BINDIR}/data
            FILES_MATCHING REGEX "/locale/(en-US|tr-TR)\\.ini$")
        foreach(_helper obs-ffmpeg-mux obs-nvenc-test)
            if(EXISTS "${_fragman_libobs_bundle_dir}/bin/${_helper}")
                install(PROGRAMS "${_fragman_libobs_bundle_dir}/bin/${_helper}"
                    DESTINATION ${CMAKE_INSTALL_BINDIR})
            endif()
        endforeach()
    endif()
    install(FILES packaging/fragman.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES packaging/fragman.metainfo.xml
        DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
    install(FILES LICENSE THIRD_PARTY_NOTICES.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/fragman)
    foreach(_size 16 24 32 48 64 128 256)
        install(FILES assets/icons/fragman_${_size}.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${_size}x${_size}/apps
            RENAME fragman.png)
    endforeach()
    install(FILES assets/icon.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
        RENAME fragman.svg)
endif()

include(CTest)
if(BUILD_TESTING AND Qt6Test_FOUND)
    if(WIN32)
        set(_fragman_test_env "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_FORCE_STDERR_LOGGING=1")
    else()
        set(_fragman_test_env "QT_QPA_PLATFORM=offscreen")
    endif()

    function(fragman_add_test target test_name)
        qt_add_executable(${target} tests/${target}.cpp)
        target_link_libraries(${target} PRIVATE fragman_core Qt6::Test)
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /utf-8 /permissive-)
            if(EXISTS "${FRAGMAN_LIBMPV_DIR}/lib/mpv.lib")
                target_link_libraries(${target} PRIVATE delayimp)
                target_link_options(${target} PRIVATE /DELAYLOAD:libmpv-2.dll)
            endif()
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        endif()
        if(WIN32)
            add_dependencies(${target} Fragman)
        endif()
        add_test(NAME ${test_name} COMMAND ${target})
        set_tests_properties(${test_name} PROPERTIES ENVIRONMENT "${_fragman_test_env}")
    endfunction()

    fragman_add_test(test_core core)
    fragman_add_test(test_capture capture)
    fragman_add_test(test_library library)
    fragman_add_test(test_editor editor)
    fragman_add_test(test_export export)
    fragman_add_test(test_update update)
    target_link_libraries(test_update PRIVATE monocypher)
    target_compile_definitions(test_update PRIVATE FRAGMAN_TEST_BUILD_KEY="${FRAGMAN_UPDATE_PUBLIC_KEY}")

    if(WIN32)
        add_custom_command(TARGET test_core POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:Qt6::Test>"
                "$<TARGET_FILE_DIR:test_core>/"
            COMMENT "Deploying Qt6Test runtime DLL for test targets"
        )
    endif()
endif()
