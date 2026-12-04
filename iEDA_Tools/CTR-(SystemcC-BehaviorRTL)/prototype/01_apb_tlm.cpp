// ===== EX1: APB register slave - SystemC TLM-2.0 (Loosely Timed, blocking b_transport) =====
#include <systemc>                                   // core SystemC kernel
#include <tlm>                                       // TLM-2.0 core (generic payload, interfaces)
#include <tlm_utils/simple_initiator_socket.h>       // convenience initiator socket
#include <tlm_utils/simple_target_socket.h>          // convenience target socket
#include <cstring>                                   // memcpy
using namespace sc_core;                             // sc_module, sc_time, SC_NS ...

struct ApbSlave : sc_module {                        // the APB peripheral (target)
  tlm_utils::simple_target_socket<ApbSlave> tsock;   // target socket = the "APB bus pins" in TLM
  uint32_t regs[4];                                  // four 32-bit registers (word addressed)
  SC_CTOR(ApbSlave) : tsock("tsock") {               // constructor, name the socket
    tsock.register_b_transport(this, &ApbSlave::b_transport); // route blocking calls to our method
    for (int i = 0; i < 4; i++) regs[i] = 0;         // reset value of every register
  }
  void b_transport(tlm::tlm_generic_payload& tr, sc_time& delay) { // one call = one APB transfer
    unsigned idx = (tr.get_address() >> 2) & 3;      // PADDR[3:2] selects the register
    uint32_t v;                                      // local data word
    if (tr.is_write()) {                             // PWRITE = 1
      memcpy(&v, tr.get_data_ptr(), 4);              // take PWDATA from the payload
      regs[idx] = v;                                 // update register
    } else {                                         // PWRITE = 0
      memcpy(tr.get_data_ptr(), &regs[idx], 4);      // return PRDATA through the payload
    }
    delay += sc_time(20, SC_NS);                     // APB = setup + access = 2 cycles @ 10 ns
    tr.set_response_status(tlm::TLM_OK_RESPONSE);    // PSLVERR = 0
  }
};

struct ApbMaster : sc_module {                       // the bus master (initiator)
  tlm_utils::simple_initiator_socket<ApbMaster> isock; // initiator socket
  SC_CTOR(ApbMaster) : isock("isock") { SC_THREAD(run); } // register the stimulus thread
  void xfer(bool wr, uint32_t addr, uint32_t& data) { // helper: do one APB transfer
    tlm::tlm_generic_payload tr;                     // payload lives on the stack
    sc_time d = SC_ZERO_TIME;                        // annotated delay starts at 0
    tr.set_command(wr ? tlm::TLM_WRITE_COMMAND : tlm::TLM_READ_COMMAND); // direction
    tr.set_address(addr);                            // PADDR
    tr.set_data_ptr(reinterpret_cast<unsigned char*>(&data)); // PWDATA / PRDATA buffer
    tr.set_data_length(4);                           // 4 bytes
    tr.set_streaming_width(4);                       // no streaming
    tr.set_byte_enable_ptr(nullptr);                 // all bytes enabled
    tr.set_dmi_allowed(false);                       // reset DMI hint
    tr.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE); // must start as incomplete
    isock->b_transport(tr, d);                       // blocking call into slave
    wait(d);                                         // consume the annotated time
  }
  void run() {                                       // stimulus
    uint32_t w = 0xCAFEF00D, r = 0;                  // data to write / read back
    xfer(true, 0x4, w);                              // write reg1
    xfer(false, 0x4, r);                             // read reg1
    std::cout << sc_time_stamp() << " APB read = 0x" << std::hex << r << std::endl; // report
  }
};

int sc_main(int, char**) {                           // elaboration entry
  ApbMaster m("m"); ApbSlave s("s");                 // instantiate both
  m.isock.bind(s.tsock);                             // connect initiator -> target
  sc_start();                                        // run until no events remain
  return 0;                                          // done
}
