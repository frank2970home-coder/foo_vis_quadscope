cmake
cmake_minimum_required(VERSION 3.20)
project(foo_vis_quadscope LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

add_subdirectory(sdk/pfc)
add_subdirectory(sdk/foobar2000/foobar2000_component_client)
add_subdirectory(sdk/foobar2000/SDK)

add_library(foo_vis_quadscope SHARED
    main.cpp
    quadscope_ui.cpp
)

target_include_directories(foo_vis_quadscope PRIVATE
    sdk
    sdk/foobar2000
)

target_link_libraries(foo_vis_quadscope PRIVATE
    foobar2000_component_client
    foobar2000_SDK
    pfc
    sdk/foobar2000/shared/shared-Win32.lib
    d2d1
    dwrite
    user32
    gdi32
)

set_target_properties(foo_vis_quadscope PROPERTIES PREFIX "")
