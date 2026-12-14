// ===== EX4: AXI4-Stream FIFO - TLM-2.0 LT with custom extension (TLAST) and back-pressure (TREADY) =====
#include <systemc>                                   // kernel
#include <tlm>                                       // TLM core
#include <tlm_utils/simple_initiator_socket.h>       // initiator socket
#include <tlm_utils/simple_target_socket.h>          // target socket
#include <deque>                                     // FIFO storage
using namespace sc_core;                             // names

struct AxisExt : tlm::tlm_extension<AxisExt> {       // custom payload extension = AXI-Stream sideband
  bool tlast;                                        // TLAST flag
  AxisExt() : tlast(false) {}                        // default
  tlm::tlm_extension_base* clone() const override { return new AxisExt(*this); } // required: deep copy
  void copy_from(const tlm::tlm_extension_base& e) override { tlast = static_cast<const AxisExt&>(e).tlast; } // required
};

struct AxisFifo : sc_module {                        // FIFO between a stream source and a slow sink
  tlm_utils::simple_target_socket<AxisFifo> tsock;   // slave stream port (S_AXIS)
  struct Beat { uint32_t data; bool last; };         // one stream beat
  std::deque<Beat> q; sc_event push_ev, pop_ev;      // storage + synchronisation events
  static const size_t DEPTH = 4;                     // FIFO depth
  SC_CTOR(AxisFifo) : tsock("tsock") {               // constructor
    tsock.register_b_transport(this, &AxisFifo::b_transport); // hook
    SC_THREAD(sink);                                 // M_AXIS consumer, slower than producer
  }
  void b_transport(tlm::tlm_generic_payload& tr, sc_time& d) { // one beat per call
    while (q.size() == DEPTH) { wait(pop_ev); }      // TREADY low: block producer until space
    AxisExt* e = tr.get_extension<AxisExt>();        // fetch sideband
    Beat b; memcpy(&b.data, tr.get_data_ptr(), 4);   // TDATA
    b.last = e ? e->tlast : false;                   // TLAST
    q.push_back(b); push_ev.notify(SC_ZERO_TIME);    // store beat, wake sink
    d += sc_time(10, SC_NS);                         // 1 cycle per beat
    tr.set_response_status(tlm::TLM_OK_RESPONSE);    // accepted
  }
  void sink() {                                      // downstream consumer
    for (;;) {                                       // forever
      while (q.empty()) wait(push_ev);               // TVALID low: wait for data
      wait(30, SC_NS);                               // slow consumer: 3 cycles per beat
      Beat b = q.front(); q.pop_front(); pop_ev.notify(SC_ZERO_TIME); // pop, wake producer
      std::cout << sc_time_stamp() << " sink got 0x" << std::hex << b.data << (b.last ? " (TLAST)" : "") << std::endl; // log
    }
  }
};

struct Source : sc_module {                          // stream producer
  tlm_utils::simple_initiator_socket<Source> isock;  // M_AXIS port
  SC_CTOR(Source) : isock("isock") { SC_THREAD(run); } // thread
  void run() {
    for (uint32_t i = 0; i < 6; i++) {               // send 6 beats
      tlm::tlm_generic_payload tr; AxisExt ext; sc_time d = SC_ZERO_TIME; // payload, sideband, delay
      uint32_t v = 0x100 + i; ext.tlast = (i == 5);  // data; last beat flagged
      tr.set_command(tlm::TLM_WRITE_COMMAND); tr.set_address(0); // stream has no address
      tr.set_data_ptr(reinterpret_cast<unsigned char*>(&v)); tr.set_data_length(4); // payload
      tr.set_streaming_width(4); tr.set_byte_enable_ptr(nullptr);                  // streaming width
      tr.set_extension(&ext);                        // attach TLAST
      tr.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE); // init
      isock->b_transport(tr, d); wait(d);            // may block when FIFO full
      tr.clear_extension(&ext);                      // detach (stack object)
      std::cout << sc_time_stamp() << " source sent beat " << i << std::endl; // log
    }
  }
};
int sc_main(int, char**) { Source s("s"); AxisFifo f("f"); s.isock.bind(f.tsock); sc_start(1, SC_US); return 0; } // top
