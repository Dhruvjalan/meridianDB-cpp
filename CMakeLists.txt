cmake_minimum_required(VERSION 3.22)
project(Meridian VERSION 0.1.0 LANGUAGES CXX)

include(CTest)

add_library(meridian_engine
    engine/src/meridian.cpp
)
target_include_directories(meridian_engine PUBLIC engine/include)
target_compile_features(meridian_engine PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(meridian_engine PRIVATE /W4 /permissive-)
else()
    target_compile_options(meridian_engine PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

add_executable(meridian cli/main.cpp)
target_link_libraries(meridian PRIVATE meridian_engine)

add_executable(meridian_server server/main.cpp)
target_link_libraries(meridian_server PRIVATE meridian_engine)
if(WIN32)
    target_link_libraries(meridian_server PRIVATE ws2_32)
endif()

if(MSVC)
    target_compile_options(meridian_server PRIVATE /W4 /permissive-)
else()
    target_compile_options(meridian_server PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

if(BUILD_TESTING)
    add_executable(meridian_tests tests/test_meridian.cpp)
    target_link_libraries(meridian_tests PRIVATE meridian_engine)
    add_test(NAME meridian_tests COMMAND meridian_tests)
endif()
