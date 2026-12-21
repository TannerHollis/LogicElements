# Firmware for your own board. Copy this folder, and change what is marked with TODO.
#
#   le compile my_circuit.json -c ports/template/program.h
#   cmake -S ports/template -B build/my_board -G Ninja
#   cmake --build build/my_board

cmake_minimum_required(VERSION 3.15)

# TODO: the compiler of your chip. A toolchain file that you pass takes its place.
if(NOT CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_SYSTEM_NAME Generic)
    set(CMAKE_SYSTEM_PROCESSOR arm)
    set(CMAKE_C_COMPILER arm-none-eabi-gcc)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
endif()

project(my_board C)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE MinSizeRel)
endif()

# TODO: where LogicElements is, once this folder is somewhere else
set(LOGIC_ELEMENTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "Folder of LogicElements")
add_subdirectory(${LOGIC_ELEMENTS_DIR} LogicElements)

add_executable(my_board main.c le_port.c le_board_config.c)
target_link_libraries(my_board PRIVATE le_runtime)

# The runtime finds le_board_config.h here
target_include_directories(my_board PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# TODO: your processor, and in place of --specs=nosys.specs the startup code and the linker script of your chip.
# Without those two, the program links, but doesn't run.
set(PROCESSOR_OPTIONS -mcpu=cortex-m4 -mthumb)
target_compile_options(my_board PRIVATE ${PROCESSOR_OPTIONS} -Wall -ffunction-sections -fdata-sections)
target_link_options(my_board PRIVATE ${PROCESSOR_OPTIONS} --specs=nano.specs --specs=nosys.specs -Wl,--gc-sections -Wl,--print-memory-usage)
