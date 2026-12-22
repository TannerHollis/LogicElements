cmake_minimum_required(VERSION 3.15)
project(LogicElements VERSION 13.0.0 LANGUAGES C)

# The compiler, the command-line tools, the simulator, and the tests run on a computer.
# Firmware builds don't need them, and mostly can't build them.
set(LE_ON_COMPUTER ON)
if(CMAKE_CROSSCOMPILING)
    set(LE_ON_COMPUTER OFF)
endif()
option(LE_BUILD_HOST_TOOLS "Build the compiler, the tools, the simulator, and the tests" ${LE_ON_COMPUTER})

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ==============================================================================
# Runtime for firmware
# ==============================================================================
# This target has no library of its own: its files become part of your firmware target,
# and are compiled with that target's processor options and its le_board_config.h.
#
#     add_subdirectory(LogicElements)
#     target_link_libraries(my_firmware PRIVATE le_runtime)
set(LE_RUNTIME_SOURCES
    src/runtime/src/le_rt.c
    src/runtime/src/le_process_image.c
    src/runtime/src/le_opcodes.c
    src/runtime/src/le_vm.c
    src/runtime/src/le_loader.c
    src/runtime/src/le_storage.c
    src/runtime/src/le_nvram.c
    src/runtime/src/le_ser.c
    src/runtime/src/le_event_rec.c
    src/runtime/src/le_cli.c
    src/runtime/src/le_comms.c
    src/runtime/src/le_crypto.c
    src/runtime/src/le_config.c
    src/runtime/src/le_ringbuf.c
)
list(TRANSFORM LE_RUNTIME_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")

add_library(le_runtime INTERFACE)
target_sources(le_runtime INTERFACE ${LE_RUNTIME_SOURCES})
target_include_directories(le_runtime INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include)
if(NOT MSVC)
    target_link_libraries(le_runtime INTERFACE m)
endif()

if(NOT LE_BUILD_HOST_TOOLS)
    return()
endif()

# ==============================================================================
# Runtime with the simulated board, for a computer
# ==============================================================================
enable_language(CXX)

include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/hal
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include
)

set(LOGIC_ELEMENTS_SOURCES ${LE_RUNTIME_SOURCES} src/hal/le_hal_sim.c)

add_library(LogicElements STATIC ${LOGIC_ELEMENTS_SOURCES})
target_include_directories(LogicElements PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include)
# It becomes part of the shared library of the compiler
set_target_properties(LogicElements PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(UNIX AND NOT APPLE)
    target_link_libraries(LogicElements PRIVATE m)
endif()

# The same runtime for the simulator, with the memory and the analog inputs of a large board, so that it runs the
# programs of all boards. PUBLIC, because the size of the memory is part of le_vm_t.
# At 1 ns per step it also takes the programs of fast boards: the compiler has compared them with the speed of theirs.
add_library(LogicElementsSim STATIC ${LOGIC_ELEMENTS_SOURCES})
target_include_directories(LogicElementsSim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include)
target_compile_definitions(LogicElementsSim PUBLIC LE_RAM_WORKSPACE_BYTES=262144 LE_MAX_ANALOG_IN=32 LE_NS_PER_ABSTRACT_CYCLE=1)

# Simulator CLI Tool
add_executable(le_sim tools/sim/main.c)
target_link_libraries(le_sim PRIVATE LogicElementsSim)
if(UNIX AND NOT APPLE)
    target_link_libraries(le_sim PRIVATE m)
endif()

# ==============================================================================
# Canonical Compiler Library (C++17 Core with C ABI)
# ==============================================================================
if(MSVC)
    target_compile_options(LogicElements PRIVATE
        $<$<CONFIG:Release>:/Os /Gy /Gw /GL>
    )
endif()

set(LE_COMPILER_SOURCES
    src/compiler/src/le_element_registry.cpp
    src/compiler/src/le_formula.cpp
    src/compiler/src/le_circuit_check.cpp
    src/compiler/src/le_code_block.cpp
    src/compiler/src/le_optimizer.cpp
    src/compiler/src/le_compiler_core.cpp
    src/compiler/src/le_event_recorder.cpp
    src/compiler/src/le_disasm_core.cpp
    src/compiler/src/le_compiler_c_api.cpp
)

# Shared library for Python ctypes wrapper and external dynamic linking
add_library(le_compiler SHARED ${LE_COMPILER_SOURCES})
target_include_directories(le_compiler PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include
)
target_include_directories(le_compiler PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
)
target_compile_definitions(le_compiler PRIVATE LE_COMPILER_EXPORTS)
target_link_libraries(le_compiler PRIVATE LogicElements)
if(UNIX AND NOT APPLE)
    # Don't export this copy of the runtime: a program can have its own, with other limits (see LogicElementsSim)
    target_link_options(le_compiler PRIVATE -Wl,--exclude-libs,ALL)
endif()

if(MSVC)
    target_compile_options(le_compiler PRIVATE
        $<$<CONFIG:Release>:/Os /Gy /Gw /GL>
    )
    target_link_options(le_compiler PRIVATE
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
    )
else()
    target_compile_options(le_compiler PRIVATE
        $<$<CONFIG:Release>:-Os -ffunction-sections -fdata-sections -flto>
    )
    target_link_options(le_compiler PRIVATE
        $<$<CONFIG:Release>:-Wl,--gc-sections -flto>
    )
endif()

# Static library for direct embedding without runtime DLL dependencies
add_library(le_compiler_static STATIC ${LE_COMPILER_SOURCES})
target_include_directories(le_compiler_static PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include
)
target_include_directories(le_compiler_static PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
)
target_compile_definitions(le_compiler_static PUBLIC LE_COMPILER_STATIC)
target_link_libraries(le_compiler_static PUBLIC LogicElements)

# Standalone Compiler CLI Executable
add_executable(le_compile src/compiler/tools/le_compile_main.cpp)
target_link_libraries(le_compile PRIVATE le_compiler)
target_include_directories(le_compile PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include
)

# ==============================================================================
# Host Communications Library (Zero-Qt Serial & Framed Packet Protocol)
# ==============================================================================
if(WIN32)
    set(LE_SERIAL_SOURCE src/cli/comms/src/le_serial_win.c)
else()
    set(LE_SERIAL_SOURCE src/cli/comms/src/le_serial_posix.c)
endif()

set(LE_HOST_COMMS_SOURCES
    src/cli/comms/src/le_host_comms.c
    ${LE_SERIAL_SOURCE}
)

add_library(le_host_comms STATIC ${LE_HOST_COMMS_SOURCES})
target_include_directories(le_host_comms PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/cli/comms/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
)

# ==============================================================================
# Unified Host CLI Toolsuite (`le`)
# ==============================================================================
set(LE_CLI_SOURCES
    src/cli/main.cpp
    src/cli/commands/cmd_compile.cpp
    src/cli/commands/cmd_disasm.cpp
    src/cli/commands/cmd_board.cpp
    src/cli/commands/cmd_upload.cpp
    src/cli/commands/cmd_control.cpp
    src/cli/commands/cmd_monitor.cpp
    src/cli/commands/cmd_term.cpp
    src/cli/commands/cmd_sim.cpp
)

add_executable(le ${LE_CLI_SOURCES})
target_include_directories(le PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/cli/commands
    ${CMAKE_CURRENT_SOURCE_DIR}/src/cli/comms/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/hal
)
target_link_libraries(le PRIVATE LogicElementsSim le_compiler le_host_comms)
if(UNIX AND NOT APPLE)
    target_link_libraries(le PRIVATE m)
endif()

# ==============================================================================
# Automated Test Suite
# ==============================================================================
enable_testing()

# C Runtime unit tests
add_executable(test_c_runtime tests/test_c_runtime.c)
target_link_libraries(test_c_runtime PRIVATE LogicElements)
if(UNIX AND NOT APPLE)
    target_link_libraries(test_c_runtime PRIVATE m)
endif()
add_test(NAME CRuntimeTests COMMAND test_c_runtime)

# Host Comms unit tests
add_executable(test_host_comms tests/test_host_comms.c)
target_link_libraries(test_host_comms PRIVATE le_host_comms LogicElements)
target_include_directories(test_host_comms PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/cli/comms/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
)
add_test(NAME HostCommsTests COMMAND test_host_comms)

# Event recorder tests, from the circuit file to the downloaded record
add_executable(test_event_recorder tests/test_event_recorder.cpp)
target_link_libraries(test_event_recorder PRIVATE le_host_comms le_compiler LogicElements)
target_include_directories(test_event_recorder PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/cli/comms/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
)
add_test(NAME EventRecorderTests COMMAND test_event_recorder)

# Sequence of events tests, from the circuit file to the changes that a host reads
add_executable(test_ser tests/test_ser.cpp)
target_link_libraries(test_ser PRIVATE le_host_comms le_compiler LogicElements)
target_include_directories(test_ser PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/cli/comms/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
)
add_test(NAME SequenceOfEventsTests COMMAND test_ser)

# Safe values of outputs
add_executable(test_safe_outputs tests/test_safe_outputs.cpp)
target_link_libraries(test_safe_outputs PRIVATE le_host_comms le_compiler LogicElements)
target_include_directories(test_safe_outputs PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/cli/comms/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
)
add_test(NAME SafeOutputsTests COMMAND test_safe_outputs)

# Compiler C++ unit tests
add_executable(test_compiler tests/test_compiler.cpp)
target_link_libraries(test_compiler PRIVATE le_compiler LogicElements)
target_include_directories(test_compiler PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
)
if(UNIX AND NOT APPLE)
    target_link_libraries(test_compiler PRIVATE m)
endif()
add_test(NAME CompilerTests COMMAND test_compiler)

# The simulator, with a program that needs more memory than the default of the runtime. The last scan has to be at
# 49 x 1042 us, the period of the program.
set(LE_SIM_PROGRAM ${CMAKE_CURRENT_BINARY_DIR}/sim_large.lebin)
add_test(NAME SimulatorCompile COMMAND le compile ${CMAKE_CURRENT_SOURCE_DIR}/tests/sim_large.json
         -b ${CMAKE_CURRENT_SOURCE_DIR}/ports/rp2040/rp2040_pico.leconfig -o ${LE_SIM_PROGRAM})
set_tests_properties(SimulatorCompile PROPERTIES FIXTURES_SETUP SimProgram)
foreach(LE_SIM_TOOL le le_sim)
    set(LE_SIM_ARGS ${LE_SIM_PROGRAM} 50)
    if(LE_SIM_TOOL STREQUAL "le")
        list(PREPEND LE_SIM_ARGS sim)
    endif()
    add_test(NAME Simulator_${LE_SIM_TOOL} COMMAND ${LE_SIM_TOOL} ${LE_SIM_ARGS})
    set_tests_properties(Simulator_${LE_SIM_TOOL} PROPERTIES FIXTURES_REQUIRED SimProgram
        PASS_REGULAR_EXPRESSION "Cycle   49 \\|    51\\.1 ms.*completed successfully")
endforeach()

# A fast board with 32 analog inputs. Input 31 is above its limit from the first scan on, and the program is too slow
# for a board with the default speed of the runtime.
set(LE_SIM_ANALOG ${CMAKE_CURRENT_BINARY_DIR}/sim_analog32.lebin)
add_test(NAME SimulatorCompileAnalog32 COMMAND le compile ${CMAKE_CURRENT_SOURCE_DIR}/tests/sim_analog32.json
         -b ${CMAKE_CURRENT_SOURCE_DIR}/tests/sim_analog32.leconfig -o ${LE_SIM_ANALOG})
set_tests_properties(SimulatorCompileAnalog32 PROPERTIES FIXTURES_SETUP SimAnalog32)
add_test(NAME Simulator_Analog32 COMMAND le sim ${LE_SIM_ANALOG} 5)
set_tests_properties(Simulator_Analog32 PROPERTIES FIXTURES_REQUIRED SimAnalog32
    PASS_REGULAR_EXPRESSION "Cycle    4 [^\n]*OUT\\[0\\]=1.*completed successfully")

# Per-element assembly verification: compiles one circuit fixture per element
# type and inspects the emitted disassembly for the expected opcode(s).
add_executable(test_element_assembly tests/test_element_assembly.c)
target_link_libraries(test_element_assembly PRIVATE le_compiler LogicElements)
target_include_directories(test_element_assembly PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/include
)
if(UNIX AND NOT APPLE)
    target_link_libraries(test_element_assembly PRIVATE m)
endif()
add_test(NAME ElementAssemblyTests
         COMMAND test_element_assembly ${CMAKE_CURRENT_SOURCE_DIR}/tests/element_fixtures)

# Committing an upload on boards without RAM for their slots: the runtime is built again in
# each low-memory mode, with one flash sector per slot.
foreach(LE_LOW_RAM_MODE SINGLE_CACHE ZERO_RAM RAM_UPLOAD)
    string(TOLOWER ${LE_LOW_RAM_MODE} LE_LOW_RAM_NAME)
    add_executable(test_storage_commit_${LE_LOW_RAM_NAME} tests/test_storage_commit.c ${LOGIC_ELEMENTS_SOURCES})
    target_compile_definitions(test_storage_commit_${LE_LOW_RAM_NAME} PRIVATE
        LE_STORAGE_PARTITION_MODE=LE_STORAGE_PARTITION_${LE_LOW_RAM_MODE}
        LE_SLOT_SIZE_BYTES=4096
        LE_STORAGE_SECTOR_SIZE=4096)
    if(UNIX AND NOT APPLE)
        target_link_libraries(test_storage_commit_${LE_LOW_RAM_NAME} PRIVATE m)
    endif()
    add_test(NAME StorageCommit_${LE_LOW_RAM_MODE} COMMAND test_storage_commit_${LE_LOW_RAM_NAME})
endforeach()

# A program over 64 KB on a board with one 128 KB slot in flash and the upload in RAM
add_executable(test_big_program tests/test_big_program.cpp ${LOGIC_ELEMENTS_SOURCES})
target_include_directories(test_big_program PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include)
target_link_libraries(test_big_program PRIVATE le_compiler)
target_compile_definitions(test_big_program PRIVATE
    LE_STORAGE_PARTITION_MODE=LE_STORAGE_PARTITION_RAM_UPLOAD
    LE_MAX_CONFIG_SLOTS=1
    LE_SLOT_SIZE_BYTES=131072
    LE_RAM_WORKSPACE_BYTES=393216)
if(UNIX AND NOT APPLE)
    target_link_libraries(test_big_program PRIVATE m)
endif()
add_test(NAME BigProgram COMMAND test_big_program)

# Values kept through a restart, on RAM, byte memory, and flash that loses its power at each write
add_executable(test_nvram tests/test_nvram.cpp ${LOGIC_ELEMENTS_SOURCES})
target_include_directories(test_nvram PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/compiler/include)
target_link_libraries(test_nvram PRIVATE le_compiler)
target_compile_definitions(test_nvram PRIVATE LE_RAM_WORKSPACE_BYTES=131072)
if(UNIX AND NOT APPLE)
    target_link_libraries(test_nvram PRIVATE m)
endif()
add_test(NAME KeptValues COMMAND test_nvram)

# The ports on a computer, with their own settings. The Microsoft compiler has no weak symbols, so there
# a port can't replace the tables of the runtime.
if(NOT MSVC)
    # Compiles a circuit into the C array of <folder>/<header>
    function(le_test_program folder header circuit)
        set(dir ${CMAKE_CURRENT_BINARY_DIR}/${folder})
        file(MAKE_DIRECTORY ${dir})
        add_custom_command(OUTPUT ${dir}/${header}
            COMMAND le compile ${CMAKE_CURRENT_SOURCE_DIR}/${circuit} ${ARGN} -o ${dir}/${header}.lebin -c ${dir}/${header}
            DEPENDS le ${CMAKE_CURRENT_SOURCE_DIR}/${circuit})
    endfunction()

    le_test_program(port_storage program.h docs/guide/examples/pump.json)
    add_executable(test_port_storage tests/test_port_storage.c ${CMAKE_CURRENT_BINARY_DIR}/port_storage/program.h
        ports/template/le_port.c ports/template/le_board_config.c)
    target_include_directories(test_port_storage PRIVATE ports/template ${CMAKE_CURRENT_BINARY_DIR}/port_storage)
    target_link_libraries(test_port_storage PRIVATE le_runtime)
    add_test(NAME PortStorage COMMAND test_port_storage)

    # The port for the Pico, with a fake flash and a fake USB port
    if(NOT APPLE)
        set(PICO_PROFILE -b ${CMAKE_CURRENT_SOURCE_DIR}/ports/rp2040/rp2040_pico.leconfig)
        le_test_program(pico_port built_in.h docs/guide/examples/pump.json ${PICO_PROFILE})
        le_test_program(pico_port first.h docs/guide/examples/feeder.json ${PICO_PROFILE})
        le_test_program(pico_port second.h tests/element_fixtures/ADD.json ${PICO_PROFILE})
        set(PICO_PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/pico_port)
        add_executable(test_pico_port tests/test_pico_port.c
            ${PICO_PROGRAMS}/built_in.h ${PICO_PROGRAMS}/first.h ${PICO_PROGRAMS}/second.h
            ports/rp2040/le_port_rp2040.c ports/rp2040/le_board_config.c)
        target_include_directories(test_pico_port PRIVATE ports/rp2040 ports/template tests/pico_stub ${PICO_PROGRAMS})
        target_link_libraries(test_pico_port PRIVATE le_runtime)
        add_test(NAME PicoPort COMMAND test_pico_port)
    endif()
endif()
