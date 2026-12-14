// ===== EX8: mini-SoC - 3 AXI4 initiators (CPU, DMA, GPU) -> arbitrating interconnect -> 1 memory (TLM-2.0 LT) =====
#include <systemc>                                   // kernel
#include <tlm>                                       // TLM core
#include <tlm_utils/simple_initiator_socket.h>       // initiator socket
#include <tlm_utils/simple_target_socket.h>          // target sockets (also provides the *_tagged variant)
#include <vector>                                    // std::vector for buffers
#include <cstring>                                   // memcpy/memset
using namespace sc_core;                             // names

struct Memory : sc_module {                          // the single responder
  tlm_utils::simple_target_socket<Memory> tsock;     // slave port
  unsigned char mem[1024];                           // 1 KB storage
  SC_CTOR(Memory) : tsock("tsock") {                 // constructor
    tsock.register_b_transport(this, &Memory::b_transport); // hook
    memset(mem, 0, sizeof mem);                      // clear
  }
  void b_transport(tlm::tlm_generic_payload& tr, sc_time& d) { // one burst
    uint64_t a = tr.get_address(); unsigned n = tr.get_data_length(); // start, bytes
    if (a + n > sizeof mem) { tr.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE); return; } // DECERR
    if (tr.is_write()) memcpy(mem + a, tr.get_data_ptr(), n); else memcpy(tr.get_data_ptr(), mem + a, n); // data movement
    d += sc_time(10, SC_NS) * (1 + n / 4);           // 1 address cycle + 1 cycle per beat
    tr.set_response_status(tlm::TLM_OK_RESPONSE);    // OKAY
  }
};

struct Interconnect : sc_module {                    // 3-to-1 bus
  tlm_utils::simple_target_socket_tagged<Interconnect> tsock[3]; // one slave port per master (tag = index)
  tlm_utils::simple_initiator_socket<Interconnect> isock;        // master port towards the memory
  sc_mutex bus;                                      // only one burst owns the memory port at a time
  SC_CTOR(Interconnect) : isock("isock") {           // constructor
    for (int i = 0; i < 3; i++)                      // loop over master ports
      tsock[i].register_b_transport(this, &Interconnect::b_transport, i); // callback gets the tag i
  }
  void b_transport(int id, tlm::tlm_generic_payload& tr, sc_time& d) { // id = which master
    wait(d); d = SC_ZERO_TIME;                       // synchronise: arbitrate at global time, not local time
    sc_time t0 = sc_time_stamp();                    // time the master asked
    bus.lock();                                      // arbitration: wait here while another master owns the bus
    if (sc_time_stamp() > t0) std::cout << sc_time_stamp() << "  bus: master " << id << " waited " << (sc_time_stamp() - t0) << std::endl; // log contention
    d += sc_time(10, SC_NS);                         // arbitration + routing cost
    isock->b_transport(tr, d);                       // forward to the memory
    wait(d); d = SC_ZERO_TIME;                       // hold the bus for the whole burst
    bus.unlock();                                    // release for the next master
  }
};

struct Master : sc_module {                          // generic burst master (CPU / DMA / GPU)
  SC_HAS_PROCESS(Master);                            // needed because the ctor has extra arguments
  tlm_utils::simple_initiator_socket<Master> isock;  // master port
  uint64_t base; unsigned beats; uint32_t seed;      // region, burst length, data pattern
  Master(sc_module_name n, uint64_t b, unsigned bt, uint32_t s) : sc_module(n), isock("isock"), base(b), beats(bt), seed(s) { SC_THREAD(run); } // ctor
  void burst(bool wr, uint32_t* buf) {               // one INCR burst
    tlm::tlm_generic_payload tr; sc_time d = SC_ZERO_TIME; // payload, delay
    tr.set_command(wr ? tlm::TLM_WRITE_COMMAND : tlm::TLM_READ_COMMAND); // direction
    tr.set_address(base); tr.set_data_ptr(reinterpret_cast<unsigned char*>(buf)); // address, buffer
    tr.set_data_length(beats * 4); tr.set_streaming_width(beats * 4); tr.set_byte_enable_ptr(nullptr); // burst size
    tr.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE); // init
    isock->b_transport(tr, d); wait(d);              // blocking call, then consume time
  }
  void run() {
    std::vector<uint32_t> w(beats), r(beats, 0);     // write / read buffers
    for (unsigned i = 0; i < beats; i++) w[i] = seed + i; // pattern
    burst(true, w.data());                           // write burst
    burst(false, r.data());                          // read burst
    bool ok = (r == w);                              // compare
    std::cout << sc_time_stamp() << "  " << name() << " (" << beats << " beats @0x" << std::hex << base << std::dec << "): " << (ok ? "PASS" : "FAIL") << std::endl; // report
  }
};

int sc_main(int, char**) {
  Master cpu("cpu", 0x000, 4, 0x1000), dma("dma", 0x100, 8, 0x2000), gpu("gpu", 0x200, 2, 0x3000); // 3 initiators
  Interconnect bus("bus"); Memory mem("mem");        // interconnect + responder
  cpu.isock.bind(bus.tsock[0]); dma.isock.bind(bus.tsock[1]); gpu.isock.bind(bus.tsock[2]); // masters -> bus
  bus.isock.bind(mem.tsock);                         // bus -> memory
  sc_start(); return 0;                              // run
}
