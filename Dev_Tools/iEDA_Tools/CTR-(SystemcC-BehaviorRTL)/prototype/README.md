# AMBA examples: SystemC TLM-2.0 vs behavioral RTL vs flat SystemC

Each example = 3 files: `NN_proto_tlm.cpp` (TLM-2.0), `NN_proto_rtl.v` (behavioral Verilog + tb), `NN_proto_flat.cpp` (pin-level SystemC + tb).

| # | Protocol | Difficulty | TLM-2.0 features | Flat-SystemC reset style |
|---|----------|-----------|------------------|--------------------------|
| 1 | AMBA APB | simplest | simple sockets, blocking `b_transport` | SC_METHOD, async (wakes on reset negedge) |
| 2 | AHB-Lite | easy | address/data phase, error response, DMI | SC_METHOD, async |
| 3 | AXI4-Lite | medium | byte enables (WSTRB), SLVERR | SC_METHOD, async |
| 4 | AXI4-Stream | medium+ | extension (TLAST), back-pressure | SC_METHOD, async |
| 5 | AXI4 (full) | hard | bursts, ID extension, quantum keeper | SC_METHOD, async |
| 6 | ACE-Lite | hard | AT `nb_transport`, 4 phases, PEQ, snoop filter | SC_METHOD, async |
| 7 | CHI (RN-I <-> SN-F) | hardest protocol | one socket per channel (REQ/RSP/DAT), flit extension | `SC_CTHREAD` + `async_reset_signal_is` |
| 8 | Mini-SoC: 3 AXI4 masters -> interconnect -> memory | biggest model | tagged sockets, sc_mutex arbitration | `SC_CTHREAD` + `reset_signal_is` (synchronous) |

Notes
- SystemC supports both reset styles: `reset_signal_is(sig, level)` = synchronous, `async_reset_signal_is(sig, level)` = asynchronous (SC_THREAD/SC_CTHREAD only). For SC_METHOD, async reset is modelled by adding the reset edge to the sensitivity list.
- CHI flits are simplified (32-bit data, reduced field set); L-credit flow control is modelled in RTL/flat, abstracted in TLM.
- EX8: RTL/flat arbitrate round-robin; the TLM bus uses sc_mutex (FIFO-ish), so grant order and times differ slightly. Functionally all PASS.

Build (Ubuntu SystemC 2.3.4 needs C++17):
    g++ -std=c++17 07_chi_tlm.cpp -lsystemc -o a && ./a
    g++ -std=c++17 07_chi_flat.cpp -lsystemc -o b && ./b
    iverilog -g2005 -o c 07_chi_rtl.v && vvp c
All 24 code files were compiled and run.
