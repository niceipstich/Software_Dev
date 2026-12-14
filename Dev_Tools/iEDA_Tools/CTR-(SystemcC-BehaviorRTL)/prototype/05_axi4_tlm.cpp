// ===== EX5: AXI4 burst memory - TLM-2.0 LT with ID extension and temporal decoupling (quantum keeper) =====
#include <systemc>                                   // kernel
#include <tlm>                                       // TLM core
#include <tlm_utils/simple_initiator_socket.h>       // initiator socket
#include <tlm_utils/simple_target_socket.h>          // target socket
#include <tlm_utils/tlm_quantumkeeper.h>             // temporal decoupling helper
#include <cstring>                                   // memcpy/memset
using namespace sc_core;                             // names

struct AxiIdExt : tlm::tlm_extension<AxiIdExt> {     // carries AWID/ARID (AXI4 ordering tag)
  unsigned id; AxiIdExt() : id(0) {}                 // id value
  tlm::tlm_extension_base* clone() const override { return new AxiIdExt(*this); } // deep copy
  void copy_from(const tlm::tlm_extension_base& e) override { id = static_cast<const AxiIdExt&>(e).id; } // copy
};

struct Axi4Mem : sc_module {                         // AXI4 slave memory (INCR bursts)
  tlm_utils::simple_target_socket<Axi4Mem> tsock;    // AW/W/B/AR/R collapsed into one socket
  unsigned char mem[1024];                           // 1 KB storage
  SC_CTOR(Axi4Mem) : tsock("tsock") {                // constructor
    tsock.register_b_transport(this, &Axi4Mem::b_transport); // hook
    memset(mem, 0, sizeof mem);                      // clear
  }
  void b_transport(tlm::tlm_generic_payload& tr, sc_time& d) { // whole burst in ONE call
    uint64_t a = tr.get_address(); unsigned n = tr.get_data_length(); // start address, burst bytes
    if (a + n > sizeof mem) { tr.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE); return; } // DECERR
    if (tr.is_write()) memcpy(mem + a, tr.get_data_ptr(), n); // W channel beats
    else               memcpy(tr.get_data_ptr(), mem + a, n); // R channel beats
    d += sc_time(10, SC_NS) * (1 + n / 4);           // 1 cycle address + 1 cycle per 32-bit beat
    AxiIdExt* e = tr.get_extension<AxiIdExt>();      // read ID if present
    if (e) std::cout << "  slave: id=" << e->id << (tr.is_write() ? " write " : " read ") << n / 4 << " beats\n"; // log
    tr.set_response_status(tlm::TLM_OK_RESPONSE);    // OKAY
  }
};

struct Axi4Master : sc_module {                      // AXI4 master with a local-time quantum
  tlm_utils::simple_initiator_socket<Axi4Master> isock; // socket
  tlm_utils::tlm_quantumkeeper qk;                   // accumulates local time, syncs when quantum exceeded
  SC_CTOR(Axi4Master) : isock("isock") { SC_THREAD(run); } // thread
  void burst(bool wr, uint64_t a, uint32_t* buf, unsigned beats, unsigned id) { // helper
    tlm::tlm_generic_payload tr; AxiIdExt ext; ext.id = id; // payload + ID
    sc_time d = qk.get_local_time();                 // start from local time offset
    tr.set_command(wr ? tlm::TLM_WRITE_COMMAND : tlm::TLM_READ_COMMAND); // direction
    tr.set_address(a);                               // AxADDR
    tr.set_data_ptr(reinterpret_cast<unsigned char*>(buf)); // data buffer
    tr.set_data_length(beats * 4);                   // (AxLEN+1) * 4 bytes
    tr.set_streaming_width(beats * 4);               // whole burst contiguous
    tr.set_byte_enable_ptr(nullptr);                 // WSTRB all ones
    tr.set_extension(&ext);                          // attach ID
    tr.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE); // init
    isock->b_transport(tr, d);                       // blocking call; d grows
    tr.clear_extension(&ext);                        // detach stack extension
    qk.set(d);                                       // store new local time
    std::cout << sc_time_stamp() << " (+local " << qk.get_local_time() << ") " << tr.get_response_string() << std::endl; // log
    if (qk.need_sync()) { qk.sync(); std::cout << "  -> quantum exceeded, synchronised at " << sc_time_stamp() << std::endl; } // sync
  }
  void run() {
    qk.reset();                                      // start with zero local time
    uint32_t w[4] = {1, 2, 3, 4}, r[4] = {0, 0, 0, 0}; // write / read buffers
    burst(true, 0x40, w, 4, 5);                      // 4-beat INCR write, ID 5
    burst(false, 0x40, r, 4, 6);                     // 4-beat INCR read, ID 6
    burst(false, 0x40, r, 4, 7);                     // another read
    std::cout << "read back: " << r[0] << r[1] << r[2] << r[3] << std::endl; // expect 1234
  }
};

int sc_main(int, char**) {
  tlm_utils::tlm_quantumkeeper::set_global_quantum(sc_time(100, SC_NS)); // global quantum = 100 ns
  Axi4Master m("m"); Axi4Mem s("s"); m.isock.bind(s.tsock); // build + connect
  sc_start(); return 0;                              // run
}
