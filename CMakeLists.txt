cmake_minimum_required(VERSION 3.20)

project(D3D11MinimalTexturedQuad LANGUAGES CXX)

add_executable(D3D11MinimalTexturedQuad WIN32
    src/main.cpp
    src/Renderer.cpp
    src/Renderer.h
    src/MediaSource.cpp
    src/MediaSource.h
    shaders/quad.hlsl
)

target_compile_features(D3D11MinimalTexturedQuad PRIVATE cxx_std_17)
target_compile_definitions(D3D11MinimalTexturedQuad PRIVATE UNICODE _UNICODE)
target_link_libraries(D3D11MinimalTexturedQuad PRIVATE
    d3d11
    dxgi
    d3dcompiler
    comctl32
    mfplat
    mfreadwrite
    mfuuid
    mf
    ole32
    comdlg32
)

if(MSVC)
    target_compile_options(D3D11MinimalTexturedQuad PRIVATE /W4 /permissive- /utf-8)
    set_source_files_properties(shaders/quad.hlsl PROPERTIES HEADER_FILE_ONLY TRUE)
endif()

add_custom_command(TARGET D3D11MinimalTexturedQuad POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/quad.hlsl"
            "$<TARGET_FILE_DIR:D3D11MinimalTexturedQuad>/quad.hlsl"
    COMMENT "Copying quad.hlsl next to the executable"
)
