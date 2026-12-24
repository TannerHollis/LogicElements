# Test Bench Coverage Matrix

This document is the coverage contract for the LogicElements test bench. It maps
every runtime subsystem and compiler feature to the test(s) that exercise it, so
a new feature or regression has a known home. Any opcode marked **RUN** is
executed on the VM (behavior asserted); **ASM** means the assembly-fixture suite
verifies correct opcode emission; **EMIT** means a compiler test proves the
circuit compiles into expected bytecode/state.

## Suites

| Suite | Binary | Assertions (current) | Focus |
| :--- | :--- | :--- | :--- |
| Runtime | `test_c_runtime.c` |  | opcode behavior, loader/CRC, comms/CLI pump, storage, multi-rate, swap, crypto |
| Compiler | `test_compiler.cpp` | 80 tests | JSON -> bytecode pipeline, optimizer, aliases, code blocks, FMA/FMS fusion, container |
| Assembly | `test_element_assembly.c` | 83 oracle rows | element -> opcode emission parity |
| Event recorder | `test_event_recorder.cpp` | 2424 | compile -> load -> scan -> download; kept signals at every `-O` level, triggers, memory limits, damaged packets |
| Sequence of events | `test_ser.cpp` | 383 | compile -> load -> scan -> read; every change at every `-O` level, a full list, clearing, reset, load, and swap, memory limits, reading while scans run on another thread |
| Safe outputs | `test_safe_outputs.cpp` | 251 | safe values after a stop, a failed scan, a reset, a load, and a swap; pulses that hold an output over the program, without a trace afterward; damaged chunks; a load clears the old registers |
| Host Comms | `test_host_comms.c` | Full pass | host framing, CCITT CRC16, packet serialization |
| Big program | `test_big_program.cpp` | 17 | a program over 64 KB, uploaded to one 128 KB slot with the upload in RAM (`RAM_UPLOAD`); a restart; a broken upload leaves the running program |
| Storage commit | `test_storage_commit.c` | 15 per mode | built in `SINGLE_CACHE`, `ZERO_RAM` and `RAM_UPLOAD`: a halfway transfer, a wrong byte, a damaged container header, garbage, and a short upload are refused before the target slot is erased |

## Opcode coverage

| Opcode family | ASM | Compiler EMIT/RUN | Runtime RUN | Notes |
| :--- | :--- | :--- | :--- | :--- |
| MOVE / NOT / AND / OR | Y | Y | Y | truth tables + invert modifiers |
| XOR / NAND / NOR | Y | Y | Y | full truth tables |
| Multi-input gates (AND/OR/XOR/NAND/NOR) | Y | Y | Y | N=2..5 exhaustive truth + 0/1-input identity; left-fold -> N-1 instr |
| MUX | Y | Y | Y | scalar out=in_a; N-arity via test_mux_block |
| RTRIG / FTRIG | Y | Y | Y | rising/falling edge incl. re-arm |
| SR / RS | Y | Y | Y | set/reset dominance |
| TON / TOF / TP | Y | Y | Y | bake-in + heap binding |
| CTU / CTD / CTUD | Y | Y | Y | count up/down/dual, preset |
| MOVE_F..MAX_F | Y | Y | Y | div-by-0 guard, NaN, -0 sign |
| SCALE_F | Y | Y | Y | linear remap + clamp |
| CLAMP_F | Y | Y | - | block builtin |
| CADD/CSUB/CMUL/CDIV/MOVE_C | Y | Y | Y | LE_ENABLE_COMPLEX-gated |
| CMP_GT/LT/GE/LE/EQ/NE | Y | Y | Y | 1e-6 EQ, INVERT_OUT |
| PID | Y | Y | - | state bake-in |
| OVERCURRENT | Y | Y | Y | ANSI-51 curve + clear, times of the U.S. and IEC curves, pickup output, definite time, swap |
| DIRECTIONAL_67 | Y | Y | Y | impedance + angle, voltage memory at 0, 50, 60, and 61.7 Hz |
| RECLOSE_79 | Y | Y | Y | whole cycles with a breaker model, every input and setting, swap |
| BREAKER_FAILURE_50BF | Y | Y | Y | every input and setting, clock overflow, swap |
| FAULT_TYPE | Y | Y | Y | every type on each phase, at three places, with and without load and fault resistance, small unbalance, off |
| DISTANCE_21 | Y | Y | Y | faults from sequence networks: each loop picks only its own, reach of both shapes, fault resistance, memory with fixed and turning phasors, reverse zones, inputs |
| Rect/Polar conversions (6) | Y | Y | Y | |
| PHASOR_1P | Y | Y | Y | DFT golden, harmonics 1 to 5 in one signal, swap |
| PHASOR_3P | Y | Y | Y | 3x DFT golden (shared sync/freq), harmonics |
| FREQ_EST | Y | Y | Y | 81U/81O tracking + fallback + cadence |
| SYM_COMP | Y | Y | Y | seq 0/1/2 |
| DIST_21 | Y | Y | Y | Mho zone trip + baked reach |
| DIFF_87 | Y | Y | Y | N-input dual-slope, both forms compared, harmonics, unrestrained trip, restraint modes |
| PHASE_COMP | Y | Y | Y | 33-transform |
| I2C / SPI | Y | Y | Y | startup code + mock bus |
| EXT_CALL | Y | Y | Y | sim fns 0x81..0x84 |
| BLOCK | Y | Y | Y | variable-arity dispatch |
| All 14 DSP ops | Y | Y | Y | compile + run per filter |

## Deep runtime coverage (expansion)

| Area | Test |
| :--- | :--- |
| CRC32 IEEE 802.3 | test_crc32_known_answers - known-answer 0xCBF43926, NULL/empty, bit-flip |
| Loader negatives | test_loader_negative_paths - magic/version/truncation/OOB (block/state/alias)/CRC/capacity |
| State-desc edges | test_loader_state_desc_edges - NONE/count-0 skip; timer bake-in; OOB index NULL |
| Kind-count hardening | le_rt_state declared-count bounds - OOB index -> NULL |
| Pulse semantics | test_pulse_duration_expiry + test_comms_pulse_command - arm/anchor/expiry, refresh, exhaustion, wire 0x41, const NACK |
| Comms negatives | test_comms_negative_paths - unknown cmd, oversize, OOB chunk, empty PROG_END |
| Edge/latch/compare | test_edge_latch_compare_opcodes + test_gates_mux_compare_opcodes |
| Float edge cases | test_float_edge_cases + test_scale_opcode_with_state |
| Arena access | test_arena_boundary_access + test_arena_unaligned_reject |
| Storage integrity | test_storage_corrupt_slot - corruption detected, siblings isolated |
| Kept values | test_nvram.cpp - RAM, FRAM and flash regions; a power cut at each write and erase; 3000 saves with the wear spread evenly; the list of changes and records through thousands of saves; 600 values over several sectors; a power-fail warning; a small region keeps retained values first; the compiler reports what a board keeps for 62 sizes of region, as the board does; `retain reg` in an HDL block keeps a lockout through a power cycle |
| CLI surface | test_cli_new_surface - set mnemonics, pulse durations, junk input |
| Multi-rate prescaling | test_multi_rate_prescalers - harmonic multi-rate execution, clock dividers, phase offsets |
| Online program swap | test_online_program_swap - bump-free online program swap preserving live register state |
| Word & integer ops | test_word_and_int_opcodes - bit-parallel word logic, 32-bit math, shifts, bit-reversal |
| Chunked v13 container | test_chunked_container - chunked binary format, section streaming, backward compatibility |
| Cryptography | test_crypto_authentication - Ed25519 public key signature verification, HMAC tamper rejection |

## Compiler coverage (expansion)

| Area | Test |
| :--- | :--- |
| Hard error paths | test_json_error_paths (malformed JSON, non-object root) |
| Lenient-contract locks | test_net_error_paths (dangling/self-loop tolerated + defaults; unknown types emit 0 instr) |
| Alias validation | test_alias_error_paths (name length, unresolvable target, 33-alias table resolves) |
| Determinism | test_binary_determinism (byte-identical repeat compiles) |
| Header format | test_binary_header_fields (40-byte header, all count fields, rsvd==0) |
| Disassembly | test_disasm_content (%DIN/%DOUT/%F mnemonics + alias table) |
| Optimizer guards | test_dce_preserves_stateful + test_inversion_combinations |
| Full pipeline | test_integrated_pipeline_step (multi-scan DIN->TON->AND->DOUT + float->CMP->DOUT) |
| Capacity contract | test_register_limits_load_reject (compile ok, loader LE_ERR_CAPACITY) |
| Wire end-to-end | test_comms_upload_endtoend (compile -> PROG upload -> run -> GET_IMAGE) |

## How to run

    cmake -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release
    ctest --test-dir build -C Release --output-on-failure

## Keeping this matrix honest

- Every element fixture in tests/element_fixtures/ must have a row in the
  g_oracle[] table in tests/test_element_assembly.c (and vice versa).
- New opcodes must land in **two** of the three columns (ASM or compiler RUN,
  plus a runtime behavior check) before this matrix is considered updated.
- The runtime "Results" line and compiler "Summary" line are the source of
  truth for the assertion counts above.