cmake_minimum_required(VERSION 3.24)
project(RocketSwapInstaller VERSION 2.3.3 LANGUAGES C CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_library(miniz STATIC third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c third_party/miniz/miniz_tinfl.c third_party/miniz/miniz_zip.c)
target_include_directories(miniz PUBLIC third_party/miniz)
add_executable(RocketSwapInstaller WIN32 src/main.cpp src/Installer.cpp "${CMAKE_SOURCE_DIR}/../src/update/UpdateSignature.cpp" src/App.rc)
target_include_directories(RocketSwapInstaller PRIVATE "${CMAKE_SOURCE_DIR}/../src")
set(IMGUI_DIR "${CMAKE_SOURCE_DIR}/third_party/imgui")
add_library(rsui STATIC ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp ${IMGUI_DIR}/imgui_widgets.cpp ${IMGUI_DIR}/backends/imgui_impl_win32.cpp ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
 src/ui/core/Anim.cpp src/ui/core/Draw.cpp src/ui/core/Widget.cpp src/ui/theme/Theme.cpp src/ui/theme/Typography.cpp src/ui/theme/Icons.cpp src/ui/components/Button.cpp src/ui/components/Toggle.cpp)
target_include_directories(rsui PUBLIC src ${IMGUI_DIR} ${IMGUI_DIR}/backends)
target_compile_definitions(rsui PUBLIC IMGUI_DEFINE_MATH_OPERATORS IMGUI_DISABLE_OBSOLETE_FUNCTIONS IMGUI_USER_CONFIG="ui/core/ImConfig.h")
target_compile_options(rsui PRIVATE /utf-8)
target_link_libraries(RocketSwapInstaller PRIVATE rsui d3d11 dxgi d3dcompiler gdiplus)
add_custom_command(TARGET RocketSwapInstaller POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/assets/fonts" "$<TARGET_FILE_DIR:RocketSwapInstaller>/assets/fonts")
target_compile_definitions(RocketSwapInstaller PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(RocketSwapInstaller PRIVATE /W4 /utf-8 /EHsc)
target_link_options(RocketSwapInstaller PRIVATE /MANIFEST:NO)
target_link_libraries(RocketSwapInstaller PRIVATE miniz winhttp bcrypt rstrtmgr shell32 ole32 uuid comctl32 dwmapi uxtheme version)
set(RS_INSTALLER_OUTPUT "${CMAKE_SOURCE_DIR}/dist" CACHE PATH "Installer output folder")
set_target_properties(RocketSwapInstaller PROPERTIES OUTPUT_NAME "RocketSwap Setup" RUNTIME_OUTPUT_DIRECTORY "${RS_INSTALLER_OUTPUT}")

# Apply release hardening to all native code, including bundled libraries.
if(MSVC)
 foreach(target RocketSwapInstaller rsui miniz)
  target_compile_options(${target} PRIVATE $<$<CONFIG:Release>:/O2> $<$<CONFIG:Release>:/GL>
   $<$<CONFIG:Release>:/GS> $<$<CONFIG:Release>:/Brepro> $<$<CONFIG:Release>:/guard:cf> $<$<CONFIG:Release>:/guard:ehcont>)
 endforeach()
 target_link_options(RocketSwapInstaller PRIVATE $<$<CONFIG:Release>:/LTCG>
  $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF> $<$<CONFIG:Release>:/DEBUG:NONE>
  $<$<CONFIG:Release>:/DYNAMICBASE> $<$<CONFIG:Release>:/HIGHENTROPYVA>
  $<$<CONFIG:Release>:/Brepro> $<$<CONFIG:Release>:/NXCOMPAT> $<$<CONFIG:Release>:/CETCOMPAT> $<$<CONFIG:Release>:/guard:cf>)
endif()
