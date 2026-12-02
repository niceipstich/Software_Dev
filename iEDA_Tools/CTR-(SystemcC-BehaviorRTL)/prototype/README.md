# SystemC / TLM-2.0 examples

Build any file (SystemC 2.3.x, C++17):

    g++ -std=c++17 -o ex 04_tlm_lt_basic.cpp -lsystemc      # add -I/-L paths if SystemC is not in system dirs
    ./ex

| File | Style | What it shows |
|---|---|---|
| 01_flat_counter.cpp | flat, signals | clocked counter + testbench, SC_METHOD/SC_THREAD |
| 02_flat_fifo_producer_consumer.cpp | flat, channels | sc_fifo back-pressure |
| 03_flat_valid_ready_pipeline.cpp | flat, RTL-ish | valid/ready handshake register stage |
| 04_tlm_lt_basic.cpp | TLM LT | b_transport, quantum keeper, DMI, debug transport |
| 05_tlm_at_nb_transport.cpp | TLM AT | 4-phase nb_transport, PEQ, pipelined responses |
| 06_tlm_interconnect_router.cpp | TLM LT | address-decode router, tagged sockets, custom extension, error responses |
| 07_tlm_chi_basic_rn_hn_sn.cpp | CHI over TLM LT | RN-F -> HN-F -> SN-F, CHI fields as extension, request conversion |
| 08_tlm_chi_coherent_mesi.cpp | CHI over TLM LT | 2 RN-F caches (I/SC/UC/UD), HN-F directory, snoops, SN-F |
| 09_tlm_chi_at_channels_outstanding.cpp | CHI over TLM AT | REQ/RSP/DAT channels as extended phases, outstanding txns, out-of-order, ref-counted payloads |
