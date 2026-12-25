cmake_minimum_required(VERSION 3.20)
project(rbxexec LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    luau
    GIT_REPOSITORY https://github.com/luau-lang/luau.git
    GIT_TAG 0.751
    GIT_SHALLOW TRUE
)
set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_WEB OFF CACHE BOOL "" FORCE)
set(LUAU_WERROR OFF CACHE BOOL "" FORCE)
set(LUAU_STATIC_CRT ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(luau)

add_executable(rbxexec WIN32
    src/main.cpp
    src/ui/app.cpp
    src/exec/process.cpp
    src/sandbox/vm.cpp
    src/sandbox/helpers.cpp
    src/sandbox/env.cpp
    src/sandbox/closures.cpp
    src/sandbox/debug.cpp
    src/sandbox/encoding.cpp
    src/sandbox/filesystem.cpp
    src/sandbox/http.cpp
    src/sandbox/drawing.cpp
    src/sandbox/metatable.cpp
    src/sandbox/misc.cpp
    src/sandbox/scripts.cpp
    src/sandbox/instances.cpp
    src/sandbox/signals.cpp
    src/sandbox/reflection.cpp
)

target_include_directories(rbxexec PRIVATE include src)
target_include_directories(rbxexec PRIVATE ${luau_SOURCE_DIR}/VM/src)

target_link_libraries(rbxexec PRIVATE
    Luau.VM
    Luau.Compiler
    Luau.Ast
    Luau.VM.Internals
    d2d1
    dwrite
    comdlg32
    winhttp
    bcrypt
    comctl32
    shell32
    ole32
    windowscodecs
)

target_compile_definitions(rbxexec PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
set_target_properties(rbxexec PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
