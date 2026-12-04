cmake_minimum_required(VERSION 3.10)
project(SoapySDRPlusPlus CXX)

# Module version
project(SoapySDRPlusPlus VERSION 0.1.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(SoapySDR "0.8.0" REQUIRED)
include_directories(${SoapySDR_INCLUDE_DIRS} include)

SOAPY_SDR_MODULE_UTIL(
    TARGET sdrppSupport
    SOURCES
        src/SDRPPClient.cpp
        src/SoapySDRPlusPlus.cpp
    LIBRARIES
        ${SoapySDR_LIBRARIES}
        pthread
)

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

