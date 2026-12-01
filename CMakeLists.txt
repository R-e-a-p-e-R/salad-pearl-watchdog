cmake_minimum_required(VERSION 3.20)
project(salad_pearl_watchdog VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/utf-8 /W3 /permissive-)
    add_definitions(-D_CRT_SECURE_NO_WARNINGS -DNOMINMAX -DWIN32_LEAN_AND_MEAN)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

option(BUILD_UI "Build salad-monitor-ui desktop application" ON)
if(UNIX AND NOT APPLE)
    option(BUILD_AGENT "Build salad-agent Linux container entrypoint" ON)
else()
    option(BUILD_AGENT "Build salad-agent Linux container entrypoint" OFF)
endif()
option(BUILD_TESTS "Build Catch2 unit tests" ON)

include(FetchContent)

# 1. nlohmann/json
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

# 2. cpp-httplib (header-only HTTP server)
FetchContent_Declare(
    cpp_httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    GIT_TAG v0.18.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(cpp_httplib)

# 3. libcurl (HTTPS client)
set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(HTTP_ONLY ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAPS ON CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
if(WIN32)
    set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
else()
    set(CURL_USE_OPENSSL ON CACHE BOOL "" FORCE)
endif()

FetchContent_Declare(
    curl
    GIT_REPOSITORY https://github.com/curl/curl.git
    GIT_TAG curl-8_11_1
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(curl)

# Shared core library
add_library(salad_core STATIC
    src/core/forge_parser.cpp
    src/core/gpu_utils.cpp
    src/core/profitability.cpp
    src/core/http_client.cpp
    src/core/salad_api.cpp
)

target_include_directories(salad_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(salad_core PUBLIC
    nlohmann_json::nlohmann_json
    CURL::libcurl
)

# Linux Agent Binary
if(BUILD_AGENT)
    add_executable(salad-agent
        src/agent/main.cpp
    )
    target_link_libraries(salad-agent PRIVATE
        salad_core
    )
    if(UNIX)
        find_package(Threads REQUIRED)
        target_link_libraries(salad-agent PRIVATE Threads::Threads)
    endif()
endif()

# Desktop Dashboard & Watchdog UI
if(BUILD_UI)
    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG docking
        GIT_SHALLOW TRUE
    )
    FetchContent_GetProperties(imgui)
    if(NOT imgui_POPULATED)
        FetchContent_Populate(imgui)
    endif()

    if(WIN32)
        add_library(imgui_lib STATIC
            ${imgui_SOURCE_DIR}/imgui.cpp
            ${imgui_SOURCE_DIR}/imgui_demo.cpp
            ${imgui_SOURCE_DIR}/imgui_draw.cpp
            ${imgui_SOURCE_DIR}/imgui_tables.cpp
            ${imgui_SOURCE_DIR}/imgui_widgets.cpp
            ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
            ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
        )
        target_include_directories(imgui_lib PUBLIC
            ${imgui_SOURCE_DIR}
            ${imgui_SOURCE_DIR}/backends
        )
        target_link_libraries(imgui_lib PUBLIC
            d3d11
            dxgi
            d3dcompiler
            dwmapi
        )
    else()
        set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
        set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)

        FetchContent_Declare(
            glfw
            GIT_REPOSITORY https://github.com/glfw/glfw.git
            GIT_TAG 3.4
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(glfw)
        find_package(OpenGL REQUIRED)

        add_library(imgui_lib STATIC
            ${imgui_SOURCE_DIR}/imgui.cpp
            ${imgui_SOURCE_DIR}/imgui_demo.cpp
            ${imgui_SOURCE_DIR}/imgui_draw.cpp
            ${imgui_SOURCE_DIR}/imgui_tables.cpp
            ${imgui_SOURCE_DIR}/imgui_widgets.cpp
            ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
            ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
        )
        target_include_directories(imgui_lib PUBLIC
            ${imgui_SOURCE_DIR}
            ${imgui_SOURCE_DIR}/backends
        )
        target_link_libraries(imgui_lib PUBLIC
            glfw
            OpenGL::GL
        )
    endif()

    if(WIN32)
        add_executable(salad-monitor-ui WIN32
            src/ui/main.cpp
            src/ui/dashboard_app.cpp
        )
    else()
        add_executable(salad-monitor-ui
            src/ui/main.cpp
            src/ui/dashboard_app.cpp
        )
    endif()
    target_link_libraries(salad-monitor-ui PRIVATE
        salad_core
        imgui_lib
        httplib::httplib
    )
    if(WIN32)
        target_link_libraries(salad-monitor-ui PRIVATE ws2_32 crypt32)
    else()
        find_package(Threads REQUIRED)
        target_link_libraries(salad-monitor-ui PRIVATE Threads::Threads)
    endif()
endif()

# Unit Tests (Catch2)
if(BUILD_TESTS)
    enable_testing()
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.7.1
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(Catch2)

    add_executable(salad_tests
        tests/test_main.cpp
    )
    target_link_libraries(salad_tests PRIVATE
        salad_core
        Catch2::Catch2WithMain
    )
    include(CTest)
    list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
    include(Catch)
    catch_discover_tests(salad_tests)
endif()
