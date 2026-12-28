cmake_minimum_required(VERSION 3.20)
project(foo_vis_quadscope LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)

file(GLOB PFC_SOURCES "sdk/pfc/*.cpp")
file(GLOB SDK_SOURCES "sdk/foobar2000/SDK/*.cpp")
file(GLOB CLIENT_SOURCES "sdk/foobar2000/foobar2000_component_client/*.cpp")

add_library(foo_vis_quadscope SHARED
    main.cpp
    quadscope_ui.cpp
    ${PFC_SOURCES}
    ${SDK_SOURCES}
    ${CLIENT_SOURCES}
)

target_include_directories(foo_vis_quadscope PRIVATE
    sdk
    sdk/foobar2000
    sdk/foobar2000/SDK
    sdk/pfc
)

target_link_libraries(foo_vis_quadscope PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/sdk/foobar2000/shared/shared-x64.lib"
    d2d1
    dwrite
    user32
    gdi32
    ole32
    shell32
    shlwapi
    comctl32
    uxtheme
)

set_target_properties(foo_vis_quadscope PROPERTIES PREFIX "")
