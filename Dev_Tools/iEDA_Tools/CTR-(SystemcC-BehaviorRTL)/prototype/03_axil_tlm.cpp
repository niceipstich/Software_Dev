// ===== EX3: AXI4-Lite register slave - TLM-2.0 LT, byte enables (WSTRB) + error response (SLVERR) =====
#include <systemc>                                   // kernel
#include <tlm>                                       // TLM core
#include <tlm_utils/simple_initiator_socket.h>       // initiator socket
#include <tlm_utils/simple_target_socket.h>          // target socket
using namespace sc_core;                             // names

struct AxiLiteSlave : sc_module {                    // register bank
  tlm_utils::simple_target_socket<AxiLiteSlave> tsock; // target socket (stands for AW/W/B/AR/R channels)
  unsigned char regs[16];                            // 4 registers x 4 bytes, byte addressable for WSTRB
  SC_CTOR(AxiLiteSlave) : tsock("tsock") {           // constructor
    tsock.register_b_transport(this, &AxiLiteSlave::b_transport); // hook blocking call
    for (int i = 0; i < 16; i++) regs[i] = 0;        // reset values
  }
  void b_transport(tlm::tlm_generic_payload& tr, sc_time& d) { // one write or read transaction
    uint64_t a = tr.get_address();                   // AWADDR / ARADDR
    if (a >= 16 || a + 4 > 16) {                     // decode error
      tr.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE); // BRESP/RRESP = SLVERR
      d += sc_time(10, SC_NS); return;               // error still costs a cycle
    }
    unsigned char* data = tr.get_data_ptr();         // WDATA / RDATA buffer
    unsigned char* be   = tr.get_byte_enable_ptr();  // WSTRB (nullptr = all enabled)
    for (unsigned i = 0; i < 4; i++) {               // loop over 4 byte lanes
      bool en = (be == nullptr) || (be[i] == TLM_BYTE_ENABLED); // is this lane enabled?
      if (tr.is_write()) { if (en) regs[a + i] = data[i]; } // write only enabled lanes
      else data[i] = regs[a + i];                    // read returns all lanes
    }
    d += sc_time(30, SC_NS);                         // handshake latency AW/W -> B
    tr.set_response_status(tlm::TLM_OK_RESPONSE);    // OKAY
  }
};

struct Master : sc_module {                          // AXI-Lite master
  tlm_utils::simple_initiator_socket<Master> isock;  // socket
  SC_CTOR(Master) : isock("isock") { SC_THREAD(run); } // thread
  void xfer(bool wr, uint64_t a, uint32_t& v, unsigned char* be = nullptr) { // helper
    tlm::tlm_generic_payload tr; sc_time d = SC_ZERO_TIME; // payload and delay
    tr.set_command(wr ? tlm::TLM_WRITE_COMMAND : tlm::TLM_READ_COMMAND); // direction
    tr.set_address(a);                               // address
    tr.set_data_ptr(reinterpret_cast<unsigned char*>(&v)); // data
    tr.set_data_length(4); tr.set_streaming_width(4);// 4 bytes
    tr.set_byte_enable_ptr(be);                      // WSTRB mask or null
    tr.set_byte_enable_length(be ? 4 : 0);           // mask length
    tr.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE); // initial state
    isock->b_transport(tr, d); wait(d);              // call + time
    std::cout << sc_time_stamp() << (wr ? " WR " : " RD ") << "0x" << std::hex << a
              << " data=0x" << v << " -> " << tr.get_response_string() << std::endl; // log
  }
  void run() {
    uint32_t v = 0x11223344, r = 0;                  // data
    xfer(true, 0x0, v);                              // full-word write
    unsigned char strb[4] = {TLM_BYTE_ENABLED, TLM_BYTE_ENABLED, TLM_BYTE_DISABLED, TLM_BYTE_DISABLED}; // WSTRB=0011
    v = 0xAABBCCDD; xfer(true, 0x0, v, strb);       // partial write: only low 2 bytes change
    xfer(false, 0x0, r);                             // expect 0x1122CCDD
    r = 0; xfer(false, 0x40, r);                     // out of range -> SLVERR
  }
};
int sc_main(int, char**) { Master m("m"); AxiLiteSlave s("s"); m.isock.bind(s.tsock); sc_start(); return 0; } // top
