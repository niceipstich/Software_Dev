// ===== EX2: AHB-Lite memory slave - TLM-2.0 LT with wait states and DMI =====
#include <systemc>                                   // kernel
#include <tlm>                                       // TLM core
#include <tlm_utils/simple_initiator_socket.h>       // initiator socket
#include <tlm_utils/simple_target_socket.h>          // target socket
#include <cstring>                                   // memcpy
using namespace sc_core;                             // sc_time etc.

struct AhbMem : sc_module {                          // AHB-Lite SRAM slave
  tlm_utils::simple_target_socket<AhbMem> tsock;     // slave-side socket
  uint32_t mem[64];                                  // 256 bytes of memory
  SC_CTOR(AhbMem) : tsock("tsock") {                 // constructor
    tsock.register_b_transport(this, &AhbMem::b_transport);          // normal access path
    tsock.register_get_direct_mem_ptr(this, &AhbMem::get_dmi);       // DMI fast path
    memset(mem, 0, sizeof mem);                      // zero memory
  }
  void b_transport(tlm::tlm_generic_payload& tr, sc_time& d) { // address phase + data phase
    uint64_t a = tr.get_address();                   // HADDR
    if (a + tr.get_data_length() > sizeof mem) {     // out of range?
      tr.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE); // HRESP = ERROR
      return;                                        // abort
    }
    unsigned char* base = reinterpret_cast<unsigned char*>(mem) + a; // byte pointer into memory
    if (tr.is_write()) memcpy(base, tr.get_data_ptr(), tr.get_data_length()); // HWRITE=1
    else               memcpy(tr.get_data_ptr(), base, tr.get_data_length()); // HWRITE=0
    d += sc_time(20, SC_NS);                         // 1 address cycle + 1 data cycle (10 ns each)
    tr.set_dmi_allowed(true);                        // tell master it may request DMI
    tr.set_response_status(tlm::TLM_OK_RESPONSE);    // HRESP = OKAY
  }
  bool get_dmi(tlm::tlm_generic_payload&, tlm::tlm_dmi& dmi) { // DMI request handler
    dmi.set_dmi_ptr(reinterpret_cast<unsigned char*>(mem)); // direct pointer to storage
    dmi.set_start_address(0); dmi.set_end_address(sizeof mem - 1); // whole memory
    dmi.set_granted_access(tlm::tlm_dmi::DMI_ACCESS_READ_WRITE);   // R/W allowed
    dmi.set_read_latency(sc_time(10, SC_NS));        // cost per direct read
    dmi.set_write_latency(sc_time(10, SC_NS));       // cost per direct write
    return true;                                     // DMI granted
  }
};

struct AhbMaster : sc_module {                       // bus master
  tlm_utils::simple_initiator_socket<AhbMaster> isock; // socket
  SC_CTOR(AhbMaster) : isock("isock") { SC_THREAD(run); } // thread
  bool xfer(bool wr, uint64_t a, uint32_t& v, tlm::tlm_generic_payload& tr) { // helper
    sc_time d = SC_ZERO_TIME;                        // delay accumulator
    tr.set_command(wr ? tlm::TLM_WRITE_COMMAND : tlm::TLM_READ_COMMAND); // HWRITE
    tr.set_address(a);                               // HADDR
    tr.set_data_ptr(reinterpret_cast<unsigned char*>(&v)); // data buffer
    tr.set_data_length(4); tr.set_streaming_width(4);// 32-bit (HSIZE=2)
    tr.set_byte_enable_ptr(nullptr); tr.set_dmi_allowed(false); // no byte enables, clear hint
    tr.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE); // start state
    isock->b_transport(tr, d); wait(d);              // call and consume time
    return tr.get_response_status() == tlm::TLM_OK_RESPONSE; // OKAY?
  }
  void run() {                                       // stimulus
    tlm::tlm_generic_payload tr; uint32_t v = 0xBEEF0001, r = 0; // payload and data
    xfer(true, 0x10, v, tr);                         // write through normal path
    xfer(false, 0x10, r, tr);                        // read through normal path
    std::cout << sc_time_stamp() << " normal read 0x" << std::hex << r << std::endl; // print
    if (tr.is_dmi_allowed()) {                       // slave offered DMI
      tlm::tlm_dmi dmi; tr.set_address(0x10);        // ask for range around 0x10
      if (isock->get_direct_mem_ptr(tr, dmi)) {      // request DMI
        uint32_t* p = reinterpret_cast<uint32_t*>(dmi.get_dmi_ptr() + 0x10); // direct pointer
        wait(dmi.get_read_latency());                // pay DMI latency only
        std::cout << sc_time_stamp() << " DMI read 0x" << std::hex << *p << std::endl; // print
      }
    }
    xfer(false, 0x400, r, tr);                       // out-of-range access
    std::cout << "out-of-range -> " << tr.get_response_string() << std::endl; // expect ADDRESS_ERROR
  }
};

int sc_main(int, char**) { AhbMaster m("m"); AhbMem s("s"); m.isock.bind(s.tsock); sc_start(); return 0; } // top
