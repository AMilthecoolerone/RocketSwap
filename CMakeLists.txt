cmake_minimum_required(VERSION 3.21)

project(RocketSwap
    VERSION 2.9.0
    DESCRIPTION "RocketSwap desktop client"
    LANGUAGES C CXX)

if(NOT WIN32)
    message(FATAL_ERROR "RocketSwap targets Windows desktop only.")
endif()

# A compatibility host can keep managing test builds on the current public version.
set(ROCKETSWAP_BUILD_VERSION "${PROJECT_VERSION}" CACHE STRING "Base client version")
if(NOT ROCKETSWAP_BUILD_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "Invalid base client version")
endif()
string(REPLACE "." "," ROCKETSWAP_NUMERIC_VERSION "${ROCKETSWAP_BUILD_VERSION}")

# Set only for private test builds; the restriction is compiled into the executable.
set(ROCKETSWAP_PRIVATE_BUILD_ID "" CACHE STRING "Private build ID; explicitly set empty for a public build")
if(ROCKETSWAP_PRIVATE_BUILD_ID)
    if(NOT ROCKETSWAP_PRIVATE_BUILD_ID MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+-[a-z0-9][a-z0-9.-]*$")
        message(FATAL_ERROR "Invalid private build ID")
    endif()
    string(FIND "${ROCKETSWAP_PRIVATE_BUILD_ID}" "${ROCKETSWAP_BUILD_VERSION}-" PRIVATE_VERSION_PREFIX)
    if(NOT PRIVATE_VERSION_PREFIX EQUAL 0)
        message(FATAL_ERROR "Private build ID must start with the base client version")
    endif()
endif()

set(ROCKETSWAP_DISPLAY_VERSION "${ROCKETSWAP_BUILD_VERSION}")
set(ROCKETSWAP_PRIVATE_BUILD 0)
if(ROCKETSWAP_PRIVATE_BUILD_ID)
    set(ROCKETSWAP_DISPLAY_VERSION "${ROCKETSWAP_PRIVATE_BUILD_ID}")
    set(ROCKETSWAP_PRIVATE_BUILD 1)
endif()

# Public GitHub locations (RocketSwap has no server of its own). The app updates
# from this repository's releases. The in-app changelog stays on the
# RocketSwap_data repository. RELEASE.md explains where each release is published.
set(ROCKETSWAP_RELEASES_REPO "RocketSwapDev/RocketSwap" CACHE STRING "owner/name of the repository whose releases carry rocketswap.zip")
set(ROCKETSWAP_CHANGELOG_URL "https://raw.githubusercontent.com/AC-Storm-YT/RocketSwap_data/main/changelog.txt" CACHE STRING "Raw URL of the plain-text changelog")
set(ROCKETSWAP_ISSUES_URL "https://github.com/RocketSwapDev/RocketSwap/issues/new" CACHE STRING "Page for opening a new issue")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Ship the MSVC runtime inside RocketSwap.exe. This avoids startup failures on
# systems whose Visual C++ Redistributable is missing, damaged, or older than
# the compiler used for this build.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

if(NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

# --------------------------------------------------------------------------
# Dear ImGui
#
# ImGui is used strictly as a rendering / input substrate: it provides the
# draw-list rasteriser, the font atlas and hit-testing primitives. Every
# visible widget in this application is drawn by src/ui, not by ImGui's
# stock widget set, so the result does not resemble a default ImGui window.
# --------------------------------------------------------------------------
set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")

if(NOT EXISTS "${IMGUI_DIR}/imgui.cpp")
    message(FATAL_ERROR
        "Dear ImGui sources are missing. Run:\n"
        "  git clone --branch v1.92.9b --depth 1 https://github.com/ocornut/imgui third_party/imgui")
endif()

add_library(imgui STATIC
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/misc/cpp/imgui_stdlib.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_win32.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_dx11.cpp")

target_include_directories(imgui PUBLIC
    "${IMGUI_DIR}"
    "${IMGUI_DIR}/backends"
    "${IMGUI_DIR}/misc/cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src")

target_compile_definitions(imgui PUBLIC
    IMGUI_DEFINE_MATH_OPERATORS
    IMGUI_DISABLE_OBSOLETE_FUNCTIONS
    IMGUI_USER_CONFIG="ui/core/ImConfig.h")

set_target_properties(imgui PROPERTIES FOLDER "third_party")
# RocketSwap's shell enables keyboard navigation only. Game/controller binds
# use our shared sampler; ImGui must not run a second, unused XInput poller.
target_compile_definitions(imgui PRIVATE IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)

add_library(miniz STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz/miniz.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz/miniz_tdef.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz/miniz_tinfl.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz/miniz_zip.c")
target_include_directories(miniz PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz")
set_target_properties(miniz PROPERTIES FOLDER "third_party")

# --------------------------------------------------------------------------
# Application
# --------------------------------------------------------------------------
file(GLOB_RECURSE ROCKETSWAP_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")

add_executable(RocketSwap WIN32 ${ROCKETSWAP_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/assets/app.rc")
# Embed the build's asset names so an edited file in the install directory
# cannot tell the uninstaller to delete arbitrary paths.
file(GLOB_RECURSE rs_assets CONFIGURE_DEPENDS LIST_DIRECTORIES false
     RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/assets/*")
list(FILTER rs_assets EXCLUDE REGEX "(^|/)(tracker-bridge|win-arm64|win-x86)/|\\.(rc|pdb)$")
list(APPEND rs_assets "assets/tools/swapper/Resources/items.json" "assets/repair/helpers.zip")
# These app-managed runtime files are populated after the first launch.
list(APPEND rs_assets
    "assets/tools/custom-textures/keys.txt" "assets/tools/rank/backend/keys.txt"
    "assets/tools/swapper/keys.txt" "assets/tools/swapper/Resources/keys.txt"
    "assets/tools/rocketswap-textures/assets/upk_keys.txt"
    "assets/tools/rocketswap-textures/win-x64/assets/upk_keys.txt")
list(REMOVE_DUPLICATES rs_assets)
list(JOIN rs_assets "\",\nL\"" rs_asset_lines)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/RocketSwapAssets.inc"
     CONTENT "L\"${rs_asset_lines}\",\n")
add_executable(RocketSwapUninstaller WIN32 tools/uninstaller/main.cpp tools/uninstaller/uninstall.rc tools/uninstaller/Removal.cpp src/app/Uninstall.cpp src/app/InstanceHandoff.cpp)
target_include_directories(RocketSwapUninstaller PRIVATE src tools/uninstaller "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(RocketSwapUninstaller PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(RocketSwapUninstaller PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
target_link_libraries(RocketSwapUninstaller PRIVATE shell32 ole32 uuid comctl32 advapi32 crypt32)
set_target_properties(RocketSwapUninstaller PROPERTIES OUTPUT_NAME "Uninstall")
add_dependencies(RocketSwap RocketSwapUninstaller)

add_executable(RocketSwapUninstallContracts EXCLUDE_FROM_ALL tools/uninstall-test.cpp tools/uninstaller/Removal.cpp tools/uninstaller/uninstall.rc src/app/Uninstall.cpp)
target_include_directories(RocketSwapUninstallContracts PRIVATE src tools/uninstaller "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(RocketSwapUninstallContracts PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(RocketSwapUninstallContracts PRIVATE /utf-8)
target_link_libraries(RocketSwapUninstallContracts PRIVATE shell32 ole32 uuid crypt32)

add_executable(RocketSwapControllerHost tools/controller-host.cpp)
set_target_properties(RocketSwapControllerHost PROPERTIES OUTPUT_NAME "RocketSwap.ControllerHost")
target_include_directories(RocketSwapControllerHost PRIVATE src)
target_compile_definitions(RocketSwapControllerHost PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(RocketSwapControllerHost PRIVATE winmm)
add_dependencies(RocketSwap RocketSwapControllerHost)
add_executable(RocketSwapControllerHostFixture EXCLUDE_FROM_ALL tools/controller-host-fixture.cpp)
add_executable(RocketSwapControllerHostContracts EXCLUDE_FROM_ALL tools/controller-host-tests.cpp src/backend/LegacyControllerClient.cpp)
foreach(target RocketSwapControllerHostFixture RocketSwapControllerHostContracts)
    target_include_directories(${target} PRIVATE src)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endforeach()
add_executable(RocketSwapControllerPollingContracts EXCLUDE_FROM_ALL tools/controller-polling-tests.cpp)
add_executable(RocketSwapQuickChatControllerContracts EXCLUDE_FROM_ALL tools/quick-chat-controller-runtime-tests.cpp)
add_executable(RocketSwapControllerBindingsContracts EXCLUDE_FROM_ALL tools/controller-bind-test.cpp)
add_executable(RocketSwapQuickChatContracts EXCLUDE_FROM_ALL tools/quick-chat-tests.cpp src/backend/ControllerInput.cpp src/backend/LegacyControllerClient.cpp)
foreach(target RocketSwapControllerPollingContracts RocketSwapQuickChatControllerContracts RocketSwapControllerBindingsContracts RocketSwapQuickChatContracts)
    target_include_directories(${target} PRIVATE src third_party/json/single_include)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(${target} PRIVATE user32 winmm xinput9_1_0)
    if(MSVC)
        target_compile_options(${target} PRIVATE /UNDEBUG /utf-8)
    endif()
endforeach()

# Release gate for scoreboard settings and durable ranks/peaks. Never installed.
add_executable(RocketSwapOverlayContracts EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/overlay-rank-tests.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/backend/RankProvider.cpp")
target_include_directories(RocketSwapOverlayContracts PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/json/single_include")
target_compile_definitions(RocketSwapOverlayContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
set_target_properties(RocketSwapOverlayContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_executable(RocketSwapUpdateBootstrap WIN32
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/update-bootstrap/main.cpp")
set_target_properties(RocketSwapUpdateBootstrap PROPERTIES OUTPUT_NAME "RocketSwap.UpdateBootstrap")
target_link_libraries(RocketSwapUpdateBootstrap PRIVATE miniz shell32 user32)
# AlphaConsole catalog rows and download addresses (Custom Textures).
add_executable(RocketSwapAlphaConsoleCatalogContracts EXCLUDE_FROM_ALL tools/alphaconsole-catalog-test.cpp)
target_include_directories(RocketSwapAlphaConsoleCatalogContracts PRIVATE src)
if(MSVC)
    target_compile_options(RocketSwapAlphaConsoleCatalogContracts PRIVATE /W4 /UNDEBUG /utf-8)
endif()
set_target_properties(RocketSwapAlphaConsoleCatalogContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
# The bootstrap's lock checks against a disposable fixture install; run with a
# new empty folder as the argument.
add_executable(RocketSwapUpdateBootstrapContracts EXCLUDE_FROM_ALL tools/update-bootstrap-test.cpp)
target_include_directories(RocketSwapUpdateBootstrapContracts PRIVATE tools/update-bootstrap)
target_compile_definitions(RocketSwapUpdateBootstrapContracts PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(RocketSwapUpdateBootstrapContracts PRIVATE miniz)
# Update package signatures: good, tampered, foreign-key and missing
# signatures, plus a round trip through tools/sign-update.ps1. Run with a new
# empty folder as the argument.
add_executable(RocketSwapUpdateSignatureContracts EXCLUDE_FROM_ALL
    tools/update-signature-test.cpp
    src/update/UpdateSignature.cpp)
target_include_directories(RocketSwapUpdateSignatureContracts PRIVATE src)
target_compile_definitions(RocketSwapUpdateSignatureContracts PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
    ROCKETSWAP_SIGN_SCRIPT="${CMAKE_CURRENT_SOURCE_DIR}/tools/sign-update.ps1")
target_link_libraries(RocketSwapUpdateSignatureContracts PRIVATE bcrypt)

add_executable(RocketSwapGraphicsContracts EXCLUDE_FROM_ALL tools/graphics-settings-test.cpp)
target_include_directories(RocketSwapGraphicsContracts PRIVATE src)
target_compile_definitions(RocketSwapGraphicsContracts PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

# RocketSwap 1.x and its updater look for "Rocket Swap.exe" first. Keep this
# tiny native forwarder in 2.x so an in-place 1.5.5 update and existing desktop
# shortcuts both reach the canonical native executable.
add_executable(RocketSwapLegacyLauncher WIN32
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/legacy-launcher/main.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/app.rc")
set_target_properties(RocketSwapLegacyLauncher PROPERTIES OUTPUT_NAME "Rocket Swap")
target_link_libraries(RocketSwapLegacyLauncher PRIVATE shell32)

set(ROCKETSWAP_UPDATER_BINARY "${CMAKE_CURRENT_SOURCE_DIR}/tools/update-bootstrap/updater.exe")
if(NOT EXISTS "${ROCKETSWAP_UPDATER_BINARY}")
    message(FATAL_ERROR "The bundled Rocket Swap updater is missing: ${ROCKETSWAP_UPDATER_BINARY}")
endif()

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX "src" FILES ${ROCKETSWAP_SOURCES})

target_include_directories(RocketSwap PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
# Embed the shipped save helper's fingerprint so the app can detect a helper
# left behind from another release (RS-S05). Reconfigures when the helper changes.
set(ROCKETSWAP_SAVE_BRIDGE "${CMAKE_CURRENT_SOURCE_DIR}/assets/tools/save-data/RocketSwap.SaveDataBridge.exe")
if(EXISTS "${ROCKETSWAP_SAVE_BRIDGE}")
    file(SHA256 "${ROCKETSWAP_SAVE_BRIDGE}" ROCKETSWAP_SAVE_BRIDGE_SHA256)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ROCKETSWAP_SAVE_BRIDGE}")
    target_compile_definitions(RocketSwap PRIVATE
        ROCKETSWAP_EXPECTED_SAVE_BRIDGE_SHA256="${ROCKETSWAP_SAVE_BRIDGE_SHA256}")
else()
    message(WARNING "Save helper not found; the installed-helper version check is disabled for this build.")
endif()
target_include_directories(RocketSwap PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/json/single_include")

target_link_libraries(RocketSwap PRIVATE
    imgui
    miniz
    d3d11
    dxgi
    d3dcompiler
    dwmapi
    windowscodecs
    shcore
    uxtheme
    shlwapi
    bcrypt
    advapi32
    wbemuuid
    oleaut32
    ncrypt
    crypt32
    wintrust
    winhttp)
target_link_libraries(RocketSwap PRIVATE ws2_32)
target_link_libraries(RocketSwap PRIVATE comdlg32)
target_link_libraries(RocketSwap PRIVATE shell32 ole32)
target_link_libraries(RocketSwap PRIVATE version)
target_link_libraries(RocketSwap PRIVATE gdiplus)
target_link_libraries(RocketSwap PRIVATE dbghelp)
target_link_libraries(RocketSwap PRIVATE xinput9_1_0)
target_link_libraries(RocketSwap PRIVATE winmm)
target_link_libraries(RocketSwap PRIVATE mfplat mfreadwrite mfuuid)

# The live game bridge is the local channel the in-game menus poll for lobby,
# appearance, Instant Suite, invite and name changes.
target_compile_definitions(RocketSwap PRIVATE
    ROCKETSWAP_LIVE_GAME_BRIDGE=1
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
    _CRT_SECURE_NO_WARNINGS
    ROCKETSWAP_VERSION="${ROCKETSWAP_BUILD_VERSION}"
    ROCKETSWAP_FILE_VERSION=${ROCKETSWAP_NUMERIC_VERSION},0
    ROCKETSWAP_DISPLAY_VERSION="${ROCKETSWAP_DISPLAY_VERSION}"
    ROCKETSWAP_PRIVATE_BUILD=${ROCKETSWAP_PRIVATE_BUILD}
    ROCKETSWAP_PRIVATE_BUILD_ID="${ROCKETSWAP_PRIVATE_BUILD_ID}"
    ROCKETSWAP_RELEASES_REPO="${ROCKETSWAP_RELEASES_REPO}"
    ROCKETSWAP_CHANGELOG_URL="${ROCKETSWAP_CHANGELOG_URL}"
    ROCKETSWAP_ISSUES_URL="${ROCKETSWAP_ISSUES_URL}"
    $<$<CONFIG:Debug>:RS_DEBUG=1>)

if(MSVC)
    target_compile_options(RocketSwap PRIVATE /W4 /permissive- /utf-8 /MP /Zc:__cplusplus)
    target_compile_options(imgui PRIVATE /utf-8 /MP)
    target_compile_definitions(RocketSwapUpdateBootstrap PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(RocketSwapUpdateBootstrap PRIVATE /W4 /permissive- /utf-8 /MP /Zc:__cplusplus)
    target_compile_definitions(RocketSwapLegacyLauncher PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(RocketSwapLegacyLauncher PRIVATE /W4 /permissive- /utf-8 /MP /Zc:__cplusplus)
    foreach(target RocketSwap RocketSwapUpdateBootstrap RocketSwapLegacyLauncher imgui miniz)
        target_compile_options(${target} PRIVATE
            $<$<CONFIG:Release>:/O2>
            $<$<CONFIG:Release>:/Oi>
            $<$<CONFIG:Release>:/GL>
            $<$<CONFIG:Release>:/Gy>
            $<$<CONFIG:Release>:/Gw>
            $<$<CONFIG:Release>:/GS>
            $<$<CONFIG:Release>:/sdl>
            $<$<CONFIG:Release>:/Brepro>)
    endforeach()
    target_link_options(RocketSwap PRIVATE
        "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'"
        $<$<CONFIG:Release>:/LTCG>
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
        $<$<CONFIG:Release>:/DYNAMICBASE>
        $<$<CONFIG:Release>:/HIGHENTROPYVA>
        $<$<CONFIG:Release>:/NXCOMPAT>
        $<$<CONFIG:Release>:/CETCOMPAT>
        $<$<CONFIG:Release>:/Brepro>)
    target_link_options(RocketSwapUpdateBootstrap PRIVATE
        $<$<CONFIG:Release>:/LTCG>
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
        $<$<CONFIG:Release>:/DYNAMICBASE>
        $<$<CONFIG:Release>:/HIGHENTROPYVA>
        $<$<CONFIG:Release>:/NXCOMPAT>
        $<$<CONFIG:Release>:/CETCOMPAT>
        $<$<CONFIG:Release>:/Brepro>)
    target_link_options(RocketSwapLegacyLauncher PRIVATE
        "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'"
        $<$<CONFIG:Release>:/LTCG>
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
        $<$<CONFIG:Release>:/DYNAMICBASE>
        $<$<CONFIG:Release>:/HIGHENTROPYVA>
        $<$<CONFIG:Release>:/NXCOMPAT>
        $<$<CONFIG:Release>:/CETCOMPAT>
        $<$<CONFIG:Release>:/Brepro>)
    set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT RocketSwap)
endif()

# --------------------------------------------------------------------------
# Assets are loaded from disk at runtime so fonts and artwork can be swapped
# without a rebuild. Mirror them next to the executable after every build.
# --------------------------------------------------------------------------
option(ROCKETSWAP_STAGE_ASSETS "Copy runtime assets beside the development executable" ON)
if(ROCKETSWAP_STAGE_ASSETS)
add_custom_command(TARGET RocketSwap POST_BUILD
    COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/verify-runtime.ps1"
        -Assets "${CMAKE_CURRENT_SOURCE_DIR}/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:RocketSwap>/assets"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:RocketSwap>/assets/tools/swapper/Resources"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/tools/swapper/items.json"
        "$<TARGET_FILE_DIR:RocketSwap>/assets/tools/swapper/Resources/items.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${ROCKETSWAP_UPDATER_BINARY}"
        "$<TARGET_FILE_DIR:RocketSwap>/updater.exe"
    COMMENT "Staging assets")
endif()

# --------------------------------------------------------------------------
# Distribution. Feature code is being migrated into the native application;
# runtime helper programs are removed as each native replacement is verified.
# --------------------------------------------------------------------------
install(TARGETS RocketSwap RocketSwapUpdateBootstrap RocketSwapLegacyLauncher RocketSwapControllerHost RocketSwapUninstaller
        RUNTIME DESTINATION bin)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets" DESTINATION bin
        PATTERN "tracker-bridge" EXCLUDE
        PATTERN "*.pdb" EXCLUDE
        PATTERN "*.rc" EXCLUDE
        PATTERN "runtimes/win-arm64" EXCLUDE
        PATTERN "runtimes/win-x86" EXCLUDE)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/tools/swapper/items.json"
        DESTINATION "bin/assets/tools/swapper/Resources")
install(FILES "${ROCKETSWAP_UPDATER_BINARY}" DESTINATION bin)

# Production output is a portable executable folder assembled by
# tools/build-production.ps1. CPack/NSIS is intentionally not configured: the
# application must never turn a normal release build into a setup wizard.
add_executable(RocketSwapLaunchContracts EXCLUDE_FROM_ALL tools/launch-preparation-test.cpp)
add_executable(RocketSwapMenuTickerContracts EXCLUDE_FROM_ALL tools/menu-ticker-revision-test.cpp)
add_executable(RocketSwapPublicErrorContracts EXCLUDE_FROM_ALL tools/public-error-test.cpp)
add_executable(RocketSwapNameHelperStartContracts EXCLUDE_FROM_ALL tools/name-helper-start-test.cpp)
target_include_directories(RocketSwapNameHelperStartContracts PRIVATE src third_party/json/single_include)
set_target_properties(RocketSwapNameHelperStartContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
add_executable(RocketSwapGameLogContracts EXCLUDE_FROM_ALL tools/game-log-test.cpp)
add_executable(RocketSwapSessionErrorContracts EXCLUDE_FROM_ALL tools/session-error-test.cpp)
add_executable(RocketSwapSaveHelperVersionContracts EXCLUDE_FROM_ALL tools/save-helper-version-test.cpp
    src/backend/SaveHelperVersion.cpp src/app/PrivateBuildArchive.cpp)
target_include_directories(RocketSwapSaveHelperVersionContracts PRIVATE src third_party/json/single_include)
# SHA-256 of the fixture bytes "release helper bytes" written by the test.
target_compile_definitions(RocketSwapSaveHelperVersionContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN
    ROCKETSWAP_EXPECTED_SAVE_BRIDGE_SHA256="00465d1116a358608b5177b26d3e1d2af2bffaf10496dec13bd583f9595719a1")
target_link_libraries(RocketSwapSaveHelperVersionContracts PRIVATE miniz bcrypt)
# The real Repair against a disposable install; run it from a folder named
# repair-version-fixture. Same fixture fingerprint as above.
add_executable(RocketSwapRepairArchiveVersionContracts EXCLUDE_FROM_ALL tools/repair-archive-version-test.cpp
    src/backend/LaunchSupport.cpp src/backend/RepairArchive.cpp src/backend/SaveHelperVersion.cpp src/backend/SaveProfiles.cpp
    src/app/PrivateBuildArchive.cpp src/update/GameKeys.cpp src/update/UpdateSignature.cpp)
target_include_directories(RocketSwapRepairArchiveVersionContracts PRIVATE src third_party/json/single_include)
target_compile_definitions(RocketSwapRepairArchiveVersionContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE
    ROCKETSWAP_VERSION="2.6.3"
    ROCKETSWAP_EXPECTED_SAVE_BRIDGE_SHA256="00465d1116a358608b5177b26d3e1d2af2bffaf10496dec13bd583f9595719a1")
target_link_libraries(RocketSwapRepairArchiveVersionContracts PRIVATE miniz bcrypt shell32 ole32 advapi32 user32 winhttp)
# The real reporter, run in child processes against a scratch LOCALAPPDATA.
add_executable(RocketSwapDiagnosticReportingContracts EXCLUDE_FROM_ALL tools/diagnostic-reporting-test.cpp
    src/app/DiagnosticReporting.cpp src/backend/InstallCheck.cpp)
target_include_directories(RocketSwapDiagnosticReportingContracts PRIVATE src third_party/json/single_include)
target_compile_definitions(RocketSwapDiagnosticReportingContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_link_libraries(RocketSwapDiagnosticReportingContracts PRIVATE miniz bcrypt dxgi wbemuuid ole32 oleaut32 shell32 advapi32 user32)
add_executable(RocketSwapInventoryArmContracts EXCLUDE_FROM_ALL tools/inventory-arm-failure-test.cpp)
target_include_directories(RocketSwapInventoryArmContracts PRIVATE src third_party/json/single_include)
target_compile_definitions(RocketSwapInventoryArmContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
add_executable(RocketSwapBakkesPresetContracts EXCLUDE_FROM_ALL tools/bakkes-preset-test.cpp)
target_include_directories(RocketSwapBakkesPresetContracts PRIVATE src third_party/json/single_include)
target_compile_definitions(RocketSwapBakkesPresetContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(RocketSwapBakkesPresetContracts PRIVATE miniz)
add_executable(RocketSwapSpecialTitleRosterContracts EXCLUDE_FROM_ALL tools/special-title-roster-test.cpp)
target_include_directories(RocketSwapSpecialTitleRosterContracts PRIVATE src third_party/json/single_include)
target_include_directories(RocketSwapSessionErrorContracts PRIVATE src third_party/json/single_include)
target_compile_definitions(RocketSwapSessionErrorContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_include_directories(RocketSwapGameLogContracts PRIVATE src)
target_compile_definitions(RocketSwapGameLogContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(RocketSwapGameLogContracts PRIVATE shell32 ole32)
add_executable(RocketSwapGameInstallContracts EXCLUDE_FROM_ALL tools/game-install-path-test.cpp)
add_executable(RocketSwapEpicInstallContracts EXCLUDE_FROM_ALL tools/epic-install-test.cpp)
target_include_directories(RocketSwapEpicInstallContracts PRIVATE src third_party/json/single_include)
set_target_properties(RocketSwapEpicInstallContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
add_executable(RocketSwapEpicAccountContracts EXCLUDE_FROM_ALL tools/epic-account-test.cpp)
target_include_directories(RocketSwapEpicAccountContracts PRIVATE src third_party/json/single_include)
set_target_properties(RocketSwapEpicAccountContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
add_executable(RocketSwapInstantSuiteContracts EXCLUDE_FROM_ALL tools/instant-suite-settings-test.cpp src/backend/NativeAvatar.cpp
    src/app/PrivateBuildArchive.cpp)
target_include_directories(RocketSwapInstantSuiteContracts PRIVATE src third_party/json/single_include)
target_compile_definitions(RocketSwapInstantSuiteContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN ROCKETSWAP_LIVE_GAME_BRIDGE=0)
target_link_libraries(RocketSwapInstantSuiteContracts PRIVATE miniz bcrypt)
set_target_properties(RocketSwapInstantSuiteContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
add_executable(RocketSwapUnderglowSettingsContracts EXCLUDE_FROM_ALL tools/underglow-settings-test.cpp src/backend/NativeAvatar.cpp
    src/app/PrivateBuildArchive.cpp)
target_include_directories(RocketSwapUnderglowSettingsContracts PRIVATE src third_party/json/single_include)
target_compile_definitions(RocketSwapUnderglowSettingsContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN ROCKETSWAP_LIVE_GAME_BRIDGE=0)
target_link_libraries(RocketSwapUnderglowSettingsContracts PRIVATE miniz bcrypt)
set_target_properties(RocketSwapUnderglowSettingsContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_include_directories(RocketSwapGameInstallContracts PRIVATE src)
set_target_properties(RocketSwapGameInstallContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_include_directories(RocketSwapPublicErrorContracts PRIVATE src)
set_target_properties(RocketSwapPublicErrorContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_include_directories(RocketSwapMenuTickerContracts PRIVATE src)
target_include_directories(RocketSwapLaunchContracts PRIVATE src third_party/json/single_include)
target_compile_definitions(RocketSwapLaunchContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(RocketSwapLaunchContracts PRIVATE /UNDEBUG)
else()
    target_compile_options(RocketSwapLaunchContracts PRIVATE -UNDEBUG)
endif()
set_target_properties(RocketSwapLaunchContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(ROCKETSWAP_PRIVATE_BUILD_ID)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/tools/private-build.json.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/private-build.json" @ONLY)
    add_custom_command(TARGET RocketSwap POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_BINARY_DIR}/private-build.json" "$<TARGET_FILE_DIR:RocketSwap>/private-build.json")
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/private-build.json" DESTINATION bin)
endif()

# Isolated native safety fixture; never included in the distributable.
add_executable(RocketSwapPrivateArchiveContracts EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/private-build-archive-tests.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/PrivateBuildArchive.cpp")
target_include_directories(RocketSwapPrivateArchiveContracts PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(RocketSwapPrivateArchiveContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(RocketSwapPrivateArchiveContracts PRIVATE miniz bcrypt)

add_executable(RocketSwapPrivateHandoffContracts EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/private-build-handoff-tests.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app/InstanceHandoff.cpp")
target_include_directories(RocketSwapPrivateHandoffContracts PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(RocketSwapPrivateHandoffContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)

add_executable(RocketSwapPaletteStoreContracts EXCLUDE_FROM_ALL tools/car-palette-store-tests.cpp)
add_executable(RocketSwapFontContracts EXCLUDE_FROM_ALL tools/typography-font-tests.cpp)
target_include_directories(RocketSwapFontContracts PRIVATE src)
target_compile_definitions(RocketSwapFontContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(RocketSwapFontContracts PRIVATE imgui shell32 ole32)
target_include_directories(RocketSwapPaletteStoreContracts PRIVATE src third_party/json/single_include)
target_compile_definitions(RocketSwapPaletteStoreContracts PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(RocketSwapPaletteStoreContracts PRIVATE /UNDEBUG /utf-8)
endif()

add_executable(RocketSwapDecalStudioContracts EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/decal-studio-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/backend/GltfMesh.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/backend/DecalStudio.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/backend/ZipArchive.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/update/UpdateSignature.cpp")
target_include_directories(RocketSwapDecalStudioContracts PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/json/single_include")
target_compile_definitions(RocketSwapDecalStudioContracts PRIVATE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
    _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING)
target_link_libraries(RocketSwapDecalStudioContracts PRIVATE miniz bcrypt winhttp windowscodecs ole32)
if(MSVC)
    target_compile_options(RocketSwapDecalStudioContracts PRIVATE /W4 /permissive- /UNDEBUG /utf-8)
endif()

add_executable(RocketSwapRLBotContracts EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/rlbot-test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/backend/RLBotWire.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/backend/RLBotService.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/update/UpdateSignature.cpp")
target_include_directories(RocketSwapRLBotContracts PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/json/single_include")
target_compile_definitions(RocketSwapRLBotContracts PRIVATE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
    _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING)
target_link_libraries(RocketSwapRLBotContracts PRIVATE bcrypt winhttp ws2_32)
if(MSVC)
    target_compile_options(RocketSwapRLBotContracts PRIVATE /W4 /permissive- /UNDEBUG /utf-8)
endif()

add_executable(RocketSwapWorkshopMenuContracts EXCLUDE_FROM_ALL
    tools/workshop-menu-tests.cpp
    src/backend/WorkshopSlots.cpp
    src/update/UpdateSignature.cpp)
target_include_directories(RocketSwapWorkshopMenuContracts PRIVATE src third_party/json/single_include)
target_compile_definitions(RocketSwapWorkshopMenuContracts PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(RocketSwapWorkshopMenuContracts PRIVATE /W4 /UNDEBUG /utf-8)
endif()
target_link_libraries(RocketSwapWorkshopMenuContracts PRIVATE bcrypt)
set_target_properties(RocketSwapWorkshopMenuContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_executable(RocketSwapWorkshopDownloadLinkContracts EXCLUDE_FROM_ALL tools/workshop-download-link-test.cpp)
target_include_directories(RocketSwapWorkshopDownloadLinkContracts PRIVATE src)
if(MSVC)
    target_compile_options(RocketSwapWorkshopDownloadLinkContracts PRIVATE /W4 /UNDEBUG /utf-8)
endif()
set_target_properties(RocketSwapWorkshopDownloadLinkContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_executable(RocketSwapWorkshopFormatContracts EXCLUDE_FROM_ALL tools/workshop-format-test.cpp)
target_include_directories(RocketSwapWorkshopFormatContracts PRIVATE src)
if(MSVC)
    target_compile_options(RocketSwapWorkshopFormatContracts PRIVATE /W4 /UNDEBUG /utf-8)
endif()
set_target_properties(RocketSwapWorkshopFormatContracts PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
