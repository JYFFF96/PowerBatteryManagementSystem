cmake_minimum_required(VERSION 3.21)
project(PowerBatteryManagementSystem VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets PrintSupport)

qt_add_executable(PowerBatteryManagementSystem
    src/main.cpp
    src/dashboardwindow.h
    src/bmslogo.h
    src/dashboardwindow.cpp
    src/telemetry.h
    src/csvwriter.h
    src/bmsprotocol.h
    src/bmsprotocol.cpp
    src/canadapter.h
    src/canadapter.cpp
    thirdparty/qcustomplot/qcustomplot.h
    thirdparty/qcustomplot/qcustomplot.cpp
)

if(WIN32)
    enable_language(RC)
    target_sources(PowerBatteryManagementSystem PRIVATE resources/app.rc)
endif()

target_link_libraries(PowerBatteryManagementSystem PRIVATE Qt6::Widgets Qt6::PrintSupport)
target_include_directories(PowerBatteryManagementSystem PRIVATE thirdparty/qcustomplot)

# Put Debug and Release executables in an "output" folder under the
# corresponding build configuration directory.
set_target_properties(PowerBatteryManagementSystem PROPERTIES
    WIN32_EXECUTABLE TRUE
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/output"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/output"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/output"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/output"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}/output"
)

# Copy the project's existing USBCAN-II DLL beside the executable.
if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libs/ControlCAN.dll")
    add_custom_command(TARGET PowerBatteryManagementSystem POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/libs/ControlCAN.dll"
            "$<TARGET_FILE_DIR:PowerBatteryManagementSystem>/ControlCAN.dll")
endif()

# Keep an existing runtime configuration across rebuilds.
if(NOT EXISTS "${CMAKE_BINARY_DIR}/output/config/config.ini")
    configure_file(config/config.ini "${CMAKE_BINARY_DIR}/output/config/config.ini" COPYONLY)
endif()
