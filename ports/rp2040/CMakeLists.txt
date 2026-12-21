# Firmware for the Raspberry Pi Pico. It needs the Pico SDK, and its place in PICO_SDK_PATH.
#
#   le compile docs/guide/examples/pump.json -b ports/rp2040/rp2040_pico.leconfig -c ports/rp2040/program.h
#   cmake -S ports/rp2040 -B build/pico -G Ninja
#   cmake --build build/pico
#
# Then hold BOOTSEL while you connect the board, and copy build/pico/logic_elements.uf2 to it. After that, the same cable
# is the serial port for uploads and for the terminal.

cmake_minimum_required(VERSION 3.15)

if(NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
endif()
if(NOT EXISTS "${PICO_SDK_PATH}/external/pico_sdk_import.cmake")
    message(FATAL_ERROR "Set PICO_SDK_PATH to the folder of the Pico SDK.")
endif()
include("${PICO_SDK_PATH}/external/pico_sdk_import.cmake")

project(logic_elements_pico C CXX ASM)
pico_sdk_init()
if(NOT TARGET pico_stdio_usb)
    message(FATAL_ERROR "The Pico SDK has no USB driver. Run this in its folder: git submodule update --init lib/tinyusb")
endif()

set(LOGIC_ELEMENTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "Folder of LogicElements")
add_subdirectory(${LOGIC_ELEMENTS_DIR} LogicElements)

add_executable(logic_elements ${LOGIC_ELEMENTS_DIR}/ports/template/main.c le_port_rp2040.c le_board_config.c)
target_include_directories(logic_elements PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}) # le_board_config.h and program.h
target_link_libraries(logic_elements PRIVATE le_runtime pico_stdlib pico_stdio_usb pico_multicore
    hardware_flash hardware_sync hardware_i2c hardware_spi)
# If a program on the computer opens the port and doesn't read, give up on a reply after 2 ms
target_compile_definitions(logic_elements PRIVATE PICO_STDIO_USB_STDOUT_TIMEOUT_US=2000)
# Restoring retained values takes more than the 2 KB of stack that the SDK gives by default
target_compile_definitions(logic_elements PRIVATE PICO_STACK_SIZE=0x1000)
pico_add_extra_outputs(logic_elements)
