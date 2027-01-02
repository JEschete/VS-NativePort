cmake_minimum_required(VERSION 3.25)
project(VSNativePort LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
    message(FATAL_ERROR "This build targets Linux x86-64. Use VagrantStory.Native.sln on Windows.")
endif()
if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "Use Clang with a C++23 standard library (configure with CXX=clang++).")
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(SDL3 3.4 CONFIG REQUIRED)
find_package(SDL3_shadercross CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
find_package(Threads REQUIRED)
find_path(DR_INCLUDE_DIR dr_flac.h REQUIRED)
find_path(SFIZZ_INCLUDE_DIR sfizz.h REQUIRED)
find_path(WEBM_INCLUDE_DIR mkvparser/mkvreader.h PATH_SUFFIXES webm REQUIRED)
foreach(lib chdr dav1d lodepng sfizz webm)
    find_library(${lib}_LIBRARY ${lib} REQUIRED)
endforeach()

file(GLOB_RECURSE runtime CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    Engine/src/*.cpp Engine/Legacy/*.cpp Content/src/*.cpp Content/Legacy/*.cpp Game/src/*.cpp)
# The raw-card exchange UI is exclusive to the Windows launcher.
list(REMOVE_ITEM runtime Engine/src/Save/MemoryCard/CardImage.cpp Game/src/Save/CardTransfer.cpp)
add_library(vs-runtime STATIC ${runtime})
target_include_directories(vs-runtime PUBLIC Engine/include Content/include Game/include
    PRIVATE Engine Content Engine/src Content/src Game/src
    ${DR_INCLUDE_DIR} ${SFIZZ_INCLUDE_DIR} ${WEBM_INCLUDE_DIR})
target_link_libraries(vs-runtime PUBLIC SDL3::SDL3 nlohmann_json::nlohmann_json
    PRIVATE SDL3_shadercross::SDL3_shadercross SQLite::SQLite3 OpenSSL::Crypto Threads::Threads
    ${chdr_LIBRARY} ${dav1d_LIBRARY} ${lodepng_LIBRARY} ${sfizz_LIBRARY} ${webm_LIBRARY})

add_executable(VS.Desktop Desktop/src/main.cpp)
target_link_libraries(VS.Desktop PRIVATE vs-runtime)
target_compile_definitions(VS.Desktop PRIVATE $<$<CONFIG:Release>:VS_RELEASE_BUILD>)

file(GLOB_RECURSE extract CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" Tools/Extract/src/*.cpp)
list(REMOVE_ITEM extract Tools/Extract/src/main.cpp)
add_library(vs-conversion STATIC ${extract} Tools/Launcher/src/DiscValidation.cpp Tools/Launcher/src/Setup.cpp)
target_include_directories(vs-conversion PUBLIC Tools/Extract/include Tools/Launcher/include PRIVATE Tools/Extract/src)
target_link_libraries(vs-conversion PUBLIC vs-runtime PRIVATE OpenSSL::Crypto SQLite::SQLite3 ${lodepng_LIBRARY})
add_executable(VS.Extract Tools/Extract/src/main.cpp)
target_link_libraries(VS.Extract PRIVATE vs-conversion)
install(TARGETS VS.Desktop VS.Extract RUNTIME DESTINATION bin)

option(VS_BUILD_LAUNCHER "Build the GTK game launcher" ON)
if(VS_BUILD_LAUNCHER)
    add_subdirectory(Tools/Launcher/linux)
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Catch2 3 CONFIG REQUIRED)
    add_executable(VS.PlatformTests Tests/src/GameFiberTests.cpp Tests/src/SaveStoreTests.cpp
        Tests/src/SourceVerificationTests.cpp)
    target_include_directories(VS.PlatformTests PRIVATE Tests/include)
    target_link_libraries(VS.PlatformTests PRIVATE vs-conversion Catch2::Catch2WithMain)
    add_test(NAME platform COMMAND VS.PlatformTests)
endif()
