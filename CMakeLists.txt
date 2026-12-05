cmake_minimum_required(VERSION 3.10)

project(SoapySDRPlusPlus VERSION 0.3.0 LANGUAGES CXX C)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-O3)

find_package(SoapySDR "0.8.0" REQUIRED)
find_path(ZSTD_INCLUDE_DIR zstd.h REQUIRED)
find_library(ZSTD_LIBRARY zstd REQUIRED)

include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${SoapySDR_INCLUDE_DIRS}
    ${ZSTD_INCLUDE_DIR}
)

SOAPY_SDR_MODULE_UTIL(
    TARGET sdrppSupport
    SOURCES
        src/SDRPPClient.cpp
        src/SoapySDRPlusPlus.cpp
    LIBRARIES
        ${SoapySDR_LIBRARIES}
        ${ZSTD_LIBRARY}
        pthread
)

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/freq_ranges.json" DESTINATION share/SoapySDRPlusPlus)

if(NOT TARGET uninstall)
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake_uninstall.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake"
        IMMEDIATE @ONLY
    )

    add_custom_target(uninstall
        COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake
    )
endif()


