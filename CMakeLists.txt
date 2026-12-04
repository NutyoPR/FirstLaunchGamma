cmake_minimum_required(VERSION 3.24)
# the version lives in ONE place: vcpkg.json "version-string"
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg.json" VCPKG_MANIFEST)
string(JSON MOD_VERSION GET "${VCPKG_MANIFEST}" "version-string")
project(FirstLaunchGamma VERSION ${MOD_VERSION} LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/CommonLibSSE-NG)
include(extern/CommonLibSSE-NG/cmake/CommonLibSSE.cmake)

add_commonlibsse_plugin(${PROJECT_NAME}
    AUTHOR "Nutman"
    NAME "FirstLaunchGamma"
    VERSION ${PROJECT_VERSION}
    USE_ADDRESS_LIBRARY
    SOURCES
        src/main.cpp
        src/Config.cpp
        src/Gamma.cpp
        src/Input.cpp
        src/Assets.cpp
        src/Screen.cpp)

find_path(STB_INCLUDE_DIRS "stb_image.h" REQUIRED)
target_include_directories(${PROJECT_NAME} PRIVATE src ${STB_INCLUDE_DIRS})
target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE "/FI${CMAKE_CURRENT_SOURCE_DIR}/src/PCH.h")
endif()
