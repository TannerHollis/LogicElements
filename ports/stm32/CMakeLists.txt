# Checks that the port compiles for the STM32F401RE. This isn't firmware: STM32CubeMX makes the
# startup code, the clocks, and the handles huart2, hi2c1, and hspi1. For your firmware, add these to
# the project from CubeMX: the files of this folder, the runtime, and the loop of ports/template/main.c.
#
#   cmake -S ports/stm32 -B build/stm32 -G Ninja -DSTM32_HAL=... -DCMSIS_DEVICE=... -DCMSIS_CORE=...

cmake_minimum_required(VERSION 3.15)

if(NOT CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_SYSTEM_NAME Generic)
    set(CMAKE_SYSTEM_PROCESSOR arm)
    set(CMAKE_C_COMPILER arm-none-eabi-gcc)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
endif()

project(logic_elements_stm32 C)

set(STM32_HAL "" CACHE PATH "Folder of the HAL driver, stm32f4xx_hal_driver")
set(CMSIS_DEVICE "" CACHE PATH "Folder of cmsis_device_f4")
set(CMSIS_CORE "" CACHE PATH "Folder of the CMSIS core headers")
set(STM32_CHIP STM32F401xE CACHE STRING "Name of the chip for the HAL")

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. LogicElements)

# The HAL has a file of settings that every project copies
file(GLOB HAL_SETTINGS "${STM32_HAL}/Inc/stm32*_hal_conf_template.h")
if(NOT HAL_SETTINGS)
    message(FATAL_ERROR "Set STM32_HAL, CMSIS_DEVICE, and CMSIS_CORE to the folders of ST's files.")
endif()
get_filename_component(HAL_SETTINGS_NAME "${HAL_SETTINGS}" NAME)
string(REPLACE "_template" "" HAL_SETTINGS_NAME "${HAL_SETTINGS_NAME}")
configure_file("${HAL_SETTINGS}" "${CMAKE_CURRENT_BINARY_DIR}/hal/${HAL_SETTINGS_NAME}" COPYONLY)

# CubeMX also makes main.h. The port only needs it for the chips that it doesn't know by name.
string(REPLACE "_conf" "" HAL_HEADER "${HAL_SETTINGS_NAME}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/hal/main.h" "#include \"${HAL_HEADER}\"\n")

add_library(port STATIC le_port_stm32.c le_board_config.c)
target_link_libraries(port PRIVATE le_runtime)
target_compile_definitions(port PRIVATE ${STM32_CHIP} USE_HAL_DRIVER)
target_include_directories(port PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} "${CMAKE_CURRENT_BINARY_DIR}/hal")
target_include_directories(port SYSTEM PRIVATE "${STM32_HAL}/Inc" "${CMSIS_DEVICE}/Include" "${CMSIS_CORE}/Include")
target_compile_options(port PRIVATE -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard -Wall)
