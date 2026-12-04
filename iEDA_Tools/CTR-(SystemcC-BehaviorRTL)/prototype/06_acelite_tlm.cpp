// ===== EX6 (hardest): ACE-Lite coherent slave - TLM-2.0 AT (nb_transport, 4-phase, PEQ, extensions, snoop) =====
#include <systemc>                                   // kernel
#include <tlm>                                       // TLM core
#include <tlm_utils/simple_initiator_socket.h>       // initiator socket (supports nb_transport_bw callback)
#include <tlm_utils/simple_target_socket.h>          // target socket (supports nb_transport_fw callback)
#include <tlm_utils/peq_with_cb_and_phase.h>         // payload event queue that carries phases
#include <cstring>                                   // memcpy
using namespace sc_core;                             // names

struct AceExt : tlm::tlm_extension<AceExt> {         // ACE-Lite sideband carried with the payload
  unsigned domain;                                   // AxDOMAIN: 0 non-shareable, 1 inner, 2 outer, 3 system
  unsigned snoop;                                    // AxSNOOP: 0 = ReadOnce/WriteUnique (when shareable)
  bool snoop_hit;                                    // response info: a master cache held the line
  AceExt() : domain(0), snoop(0), snoop_hit(false) {}// defaults
  tlm::tlm_extension_base* clone() const override { return new AceExt(*this); } // deep copy
  void copy_from(const tlm::tlm_extension_base& e) override { *this = static_cast<const AceExt&>(e); } // copy
};

struct AceSlave : sc_module {                        // memory + snoop filter (tracks lines a CPU cache holds)
  tlm_utils::simple_target_socket<AceSlave> tsock;   // target socket
  tlm_utils::peq_with_cb_and_phase<AceSlave> peq;    // orders incoming phases by their annotated time
  uint32_t mem[64]; bool line_v[4];                  // memory (256 B) and 4 snoop-filter line-valid bits (16 B lines)
  SC_CTOR(AceSlave) : tsock("tsock"), peq(this, &AceSlave::peq_cb) { // construct
    tsock.register_nb_transport_fw(this, &AceSlave::nb_fw); // AT forward path
    memset(mem, 0, sizeof mem); memset(line_v, 0, sizeof line_v); // clear state
  }
  void cpu_fill(uint32_t a) { line_v[(a >> 4) & 3] = true; } // model: a CPU cache allocates this line
  tlm::tlm_sync_enum nb_fw(tlm::tlm_generic_payload& tr, tlm::tlm_phase& ph, sc_time& d) { // forward-path entry
    if (ph == tlm::BEGIN_REQ) { peq.notify(tr, ph, d); return tlm::TLM_ACCEPTED; } // queue it, accept
    if (ph == tlm::END_RESP) return tlm::TLM_COMPLETED; // master finished the response phase
    SC_REPORT_FATAL("ace", "unexpected phase"); return tlm::TLM_COMPLETED; // protocol violation
  }
  void peq_cb(tlm::tlm_generic_payload& tr, const tlm::tlm_phase& ph) { // runs when the PEQ event is due
    if (ph != tlm::BEGIN_REQ) return;                // only BEGIN_REQ is queued here
    AceExt* e = tr.get_extension<AceExt>();          // fetch ACE-Lite sideband
    uint32_t a = (uint32_t)tr.get_address(), line = (a >> 4) & 3; // address, snoop-filter line index
    bool shareable = e && e->domain != 0;            // coherent access?
    unsigned lat = 20;                               // base memory latency (ns)
    if (tr.is_write()) {                             // AW + W channels
      memcpy(&mem[(a >> 2) & 63], tr.get_data_ptr(), 4); // store data
      if (shareable && e->snoop <= 1 && line_v[line]) { // WriteUnique / WriteLineUnique hits a cached line
        line_v[line] = false; lat += 30;             // snoop-invalidate the cache copy, costs 30 ns
        std::cout << sc_time_stamp() << "  slave: SNOOP INVALIDATE line " << line << std::endl; // log
      }
    } else {                                         // AR channel
      memcpy(tr.get_data_ptr(), &mem[(a >> 2) & 63], 4); // fetch data
      if (e) e->snoop_hit = shareable && line_v[line]; // ReadOnce: report whether a cache has the line
      if (e && e->snoop_hit) lat += 30;              // would need to snoop the cache: extra latency
    }
    tr.set_response_status(tlm::TLM_OK_RESPONSE);    // OKAY
    tlm::tlm_phase p = tlm::END_REQ; sc_time d(10, SC_NS);        // phase 2: request accepted after 10 ns
    tsock->nb_transport_bw(tr, p, d);                // backward path to master
    p = tlm::BEGIN_RESP; d = sc_time(10 + lat, SC_NS); // phase 3: response begins after processing
    tsock->nb_transport_bw(tr, p, d);                // backward path to master
  }
};

struct AceMaster : sc_module {                       // I/O-coherent master
  tlm_utils::simple_initiator_socket<AceMaster> isock; // initiator socket
  tlm_utils::peq_with_cb_and_phase<AceMaster> peq;   // orders backward-path phases
  AceSlave* slave;                                   // back-door handle to poke the CPU-cache model
  sc_event end_req_ev, resp_ev;                      // synchronisation with the thread
  SC_CTOR(AceMaster) : isock("isock"), peq(this, &AceMaster::peq_cb), slave(nullptr) { // construct
    isock.register_nb_transport_bw(this, &AceMaster::nb_bw); // AT backward path
    SC_THREAD(run);                                  // stimulus thread
  }
  tlm::tlm_sync_enum nb_bw(tlm::tlm_generic_payload& tr, tlm::tlm_phase& ph, sc_time& d) { // backward entry
    peq.notify(tr, ph, d); return tlm::TLM_ACCEPTED; // queue phase for its due time
  }
  void peq_cb(tlm::tlm_generic_payload& tr, const tlm::tlm_phase& ph) { // phase due
    if (ph == tlm::END_REQ) end_req_ev.notify();     // slave accepted the request
    else if (ph == tlm::BEGIN_RESP) {                // response arrives
      AceExt* e = tr.get_extension<AceExt>();        // sideband
      std::cout << sc_time_stamp() << "  master: resp addr=0x" << std::hex << tr.get_address()
                << " data=0x" << *reinterpret_cast<uint32_t*>(tr.get_data_ptr()) << std::dec
                << " snoop_hit=" << (e ? e->snoop_hit : false) << std::endl; // log
      tlm::tlm_phase p = tlm::END_RESP; sc_time d = SC_ZERO_TIME; // phase 4: master accepts response
      isock->nb_transport_fw(tr, p, d);              // forward path
      resp_ev.notify();                              // wake the thread
    }
  }
  void txn(bool wr, uint32_t a, uint32_t v, unsigned dom, const char* name) { // one AT transaction
    tlm::tlm_generic_payload tr; AceExt ext; ext.domain = dom; // payload + sideband
    std::cout << sc_time_stamp() << "  master: " << name << " addr=0x" << std::hex << a << std::dec << std::endl; // log
    tr.set_command(wr ? tlm::TLM_WRITE_COMMAND : tlm::TLM_READ_COMMAND); // direction
    tr.set_address(a); tr.set_data_ptr(reinterpret_cast<unsigned char*>(&v)); // address, data buffer
    tr.set_data_length(4); tr.set_streaming_width(4); tr.set_byte_enable_ptr(nullptr); // 32-bit
    tr.set_extension(&ext);                          // attach ACE-Lite sideband
    tr.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE); // init
    tlm::tlm_phase ph = tlm::BEGIN_REQ; sc_time d = SC_ZERO_TIME; // phase 1: request
    isock->nb_transport_fw(tr, ph, d);               // slave returns TLM_ACCEPTED
    wait(end_req_ev);                                // wait for END_REQ (AWREADY/ARREADY)
    wait(resp_ev);                                   // wait for BEGIN_RESP..END_RESP (B / R channel)
    tr.clear_extension(&ext);                        // detach stack extension
  }
  void run() {
    slave->cpu_fill(0x10);                           // CPU caches line 1
    txn(true, 0x10, 0x11, 0, "WriteNoSnoop  (non-shareable)"); // no snoop expected
    txn(true, 0x10, 0x22, 1, "WriteUnique   (inner-shareable)"); // snoop invalidate expected
    txn(false, 0x10, 0, 1, "ReadOnce      (inner-shareable)");   // line now invalid -> no hit
    slave->cpu_fill(0x20);                           // CPU caches line 2
    txn(false, 0x20, 0, 1, "ReadOnce      (inner-shareable)");   // hit -> snoop_hit=1, slower
  }
};

int sc_main(int, char**) {
  AceMaster m("m"); AceSlave s("s"); m.slave = &s;   // build, give master the back-door handle
  m.isock.bind(s.tsock); sc_start(); return 0;       // connect + run
}
