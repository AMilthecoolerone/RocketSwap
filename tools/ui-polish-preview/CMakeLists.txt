cmake_minimum_required(VERSION 3.22)
project(RocketSwapVisualPreview LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
add_executable(preview preview.cpp ${ROOT}/third_party/imgui/misc/cpp/imgui_stdlib.cpp
 ${ROOT}/third_party/imgui/imgui.cpp ${ROOT}/third_party/imgui/imgui_draw.cpp ${ROOT}/third_party/imgui/imgui_widgets.cpp ${ROOT}/third_party/imgui/imgui_tables.cpp
 ${ROOT}/src/ui/theme/Theme.cpp ${ROOT}/src/ui/theme/Typography.cpp ${ROOT}/src/ui/theme/Icons.cpp
 ${ROOT}/src/ui/core/Draw.cpp ${ROOT}/src/ui/core/Widget.cpp ${ROOT}/src/ui/core/Anim.cpp ${ROOT}/src/ui/core/ScrollArea.cpp
 ${ROOT}/src/ui/components/ColorWheel.cpp ${ROOT}/src/ui/components/Button.cpp ${ROOT}/src/ui/components/IconButton.cpp ${ROOT}/src/ui/components/Tooltip.cpp
 ${ROOT}/src/ui/components/PageHeader.cpp ${ROOT}/src/ui/components/Panel.cpp ${ROOT}/src/ui/components/ItemCard.cpp
 ${ROOT}/src/ui/components/Dropdown.cpp ${ROOT}/src/ui/components/SearchField.cpp ${ROOT}/src/ui/components/Toggle.cpp ${ROOT}/src/ui/components/Modal.cpp ${ROOT}/src/app/Localization.cpp ${ROOT}/src/ui/components/Tabs.cpp ${ROOT}/src/ui/components/SegmentedControl.cpp
 ${ROOT}/src/ui/navigation/Sidebar.cpp ${ROOT}/src/ui/navigation/Navigation.cpp ${ROOT}/src/ui/components/AccountRoleBadge.cpp ${ROOT}/src/app/AppState.cpp ${ROOT}/src/ui/pages/DashboardPage.cpp ${ROOT}/src/backend/Types.cpp ${ROOT}/src/ui/pages/LaunchPage.cpp ${ROOT}/src/ui/components/Checkbox.cpp ${ROOT}/src/ui/pages/TitlesPage.cpp ${ROOT}/src/ui/components/EmptyState.cpp ${ROOT}/src/ui/components/StatusBadge.cpp)
target_include_directories(preview PRIVATE ${ROOT}/src ${ROOT}/third_party/imgui ${ROOT}/third_party/imgui/misc/cpp ${ROOT}/third_party/json/single_include)
target_compile_definitions(preview PRIVATE IMGUI_DEFINE_MATH_OPERATORS NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(preview PRIVATE /utf-8)
target_link_libraries(preview PRIVATE user32 shell32 crypt32)
target_sources(preview PRIVATE ${ROOT}/src/ui/pages/CarColorsPage.cpp)
