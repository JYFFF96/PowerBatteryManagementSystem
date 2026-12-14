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

# Prefer the vendor x64 ControlCAN SDK when prepared using the helper script.
# The shim ControlCAN.dll needs its matching kerneldlls/ backend at runtime.
if(WIN32)
    set(CONTROLCAN_X64_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libs/ControlCANx64")
    set(CONTROLCAN_X64_DLL "${CONTROLCAN_X64_DIR}/ControlCAN.dll")
    if(EXISTS "${CONTROLCAN_X64_DLL}")
        add_custom_command(TARGET PowerBatteryManagementSystem POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${CONTROLCAN_X64_DLL}" "$<TARGET_FILE_DIR:PowerBatteryManagementSystem>/ControlCAN.dll"
            COMMENT "Copy vendor ControlCAN x64 runtime")
        if(EXISTS "${CONTROLCAN_X64_DIR}/kerneldlls")
            add_custom_command(TARGET PowerBatteryManagementSystem POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_directory
                    "${CONTROLCAN_X64_DIR}/kerneldlls"
                    "$<TARGET_FILE_DIR:PowerBatteryManagementSystem>/kerneldlls")
        endif()
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libs/ControlCAN.dll")
        add_custom_command(TARGET PowerBatteryManagementSystem POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/libs/ControlCAN.dll"
                "$<TARGET_FILE_DIR:PowerBatteryManagementSystem>/ControlCAN.dll")
    endif()
endif()
