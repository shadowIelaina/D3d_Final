# StylizedIsland（风之屿）· CMake 构建入口
# 仅供已安装 cmake 的环境使用；本机主验证通道为 build.ps1 + StylizedIsland.vcxproj
cmake_minimum_required(VERSION 3.20)
project(StylizedIsland LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT MSVC)
    message(FATAL_ERROR "StylizedIsland 只支持 MSVC（Windows + D3D12）")
endif()

file(GLOB_RECURSE SI_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB_RECURSE SI_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")

add_executable(StylizedIsland WIN32 ${SI_SOURCES} ${SI_HEADERS})

target_include_directories(StylizedIsland PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(StylizedIsland PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(StylizedIsland PRIVATE /utf-8 /W3 /permissive-)
target_link_libraries(StylizedIsland PRIVATE d3d12 dxgi dxguid dxcompiler)

set_target_properties(StylizedIsland PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bin"
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# 运行时着色器：整目录同步到可执行文件旁（DXC 运行时编译读取）
add_custom_command(TARGET StylizedIsland POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "$<TARGET_FILE_DIR:StylizedIsland>/shaders"
    COMMENT "同步 shaders/ 到输出目录")

# 运行时 DXC 依赖：从 Windows SDK 拷贝 dxcompiler.dll / dxil.dll
file(GLOB SI_DXC_DLLS "C:/Program Files (x86)/Windows Kits/10/Bin/*/x64/dxcompiler.dll")
if(SI_DXC_DLLS)
    list(SORT SI_DXC_DLLS)
    list(REVERSE SI_DXC_DLLS)
    list(GET SI_DXC_DLLS 0 SI_DXC_DLL)
    get_filename_component(SI_DXC_DIR "${SI_DXC_DLL}" DIRECTORY)
    add_custom_command(TARGET StylizedIsland POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SI_DXC_DIR}/dxcompiler.dll" "$<TARGET_FILE_DIR:StylizedIsland>/"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SI_DXC_DIR}/dxil.dll" "$<TARGET_FILE_DIR:StylizedIsland>/"
        COMMENT "拷贝 DXC 运行时到输出目录")
else()
    message(WARNING "未找到 Windows SDK 的 dxcompiler.dll，请手动拷贝到输出目录")
endif()
