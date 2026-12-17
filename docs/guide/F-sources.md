# Sources

This appendix lists standards, books, and documents behind the methods in LogicElements. Use it to check this guide against the originals, or to go deeper.

> **Note:** Standards are revised. Before you quote one, look up which edition is current. The formulas in this guide come from the source code, and LogicElements isn't certified to any of these standards.

## Where to start

If you want only a few sources, take these:

1. The HDL block guide and the element reference in this repository, for writing circuits.
2. IEC 61131-3, for what timers, counters, and latches do in other controllers.
3. Phadke and Thorp, for how a relay turns samples into a decision.

## Standards

| Document | Subject | Chapters |
| --- | --- | --- |
| IEC 61131-3:2025, edition 4 | Programming languages for programmable controllers. The names `TON`, `TOF`, `TP`, `CTU`, `SR`, and `RS` follow it. | 4, 11 |
| IEEE C37.112-2018 | Inverse-time characteristics for overcurrent relays. It also describes how to add up time while the current changes. | 12 |
| IEC 60255-151 | The IEC curves for overcurrent relays | 12 |
| IEEE C37.2 | The device numbers, such as 21, 51, and 87 | 12 |

IEC and IEEE sell their standards, and many libraries have access.

## Books

| Book | What it helps with | Chapters |
| --- | --- | --- |
| A. G. Phadke and J. S. Thorp, *Computer Relaying for Power Systems*, 2nd edition, Wiley and Research Studies Press, 2009 | Phasors from samples, and digital relays | 12 |
| J. L. Blackburn and T. J. Domin, *Protective Relaying: Principles and Applications*, 4th edition, CRC Press, 2014 | Relays, and the thinking behind settings | 12, 18 |

## Open documents

| Document | Subject | Chapters |
| --- | --- | --- |
| S. Josefsson and I. Liusvaara, [RFC 8032](https://www.rfc-editor.org/info/rfc8032), 2017 | Ed25519 signatures, with test values | 9 |

## Documents in this repository

The following documents go deeper into single topics. They were written before this guide. Where the two disagree, this guide was checked against a run of the code.

| Document | Subject | Chapters |
| --- | --- | --- |
| [Element reference](../ELEMENTS.md) | Every element with examples | 4, 11, 12 |
| [HDL block guide](../HDL_BLOCK_GUIDE.md) | Grammar and patterns for blocks of code | 5 |
| [Compiler guide](../COMPILER_GUIDE.md) | Passes, circuit file, profiles, and the C interface | 6, 7, 9, 10 |
| [Architecture](../ARCHITECTURE.md) | The parts of the runtime, and their sizes | 2, 8 |
| [Platform guide](../PLATFORM_GUIDE.md) | Flash, retained values, and receiving programs | 13, 14 |
| [Guide to ports](../PORTS.md) | Porting step by step, and interrupts | 13 |
| [Communications and board profiles](../COMMUNICATIONS_BOARD_PROFILES.md) | Packets and profiles | 15 |
| [Guide to custom nodes](../CUSTOM_NODES_GUIDE.md), and its [example](../CUSTOM_NODES_EXAMPLE.md) | Recipes for hardware functions | 16 |
| [Test coverage](../TEST_COVERAGE.md), and [element fixtures](../ELEMENT_FIXTURES.md) | What the tests check | 17 |
