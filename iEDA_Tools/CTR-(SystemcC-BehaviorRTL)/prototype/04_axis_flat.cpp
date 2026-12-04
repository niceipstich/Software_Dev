// ===== EX4: AXI4-Stream FIFO - flat pin-level SystemC =====
#include <systemc>                                   // kernel
using namespace sc_core; using sc_dt::sc_uint;       // names
typedef sc_uint<32> u32;                             // shorthand

SC_MODULE(AxisFifoFlat) {                            // DUT
  sc_in<bool> aclk, aresetn;                         // clock/reset
  sc_in<u32> s_tdata; sc_in<bool> s_tlast, s_tvalid; sc_out<bool> s_tready; // slave stream
  sc_out<u32> m_tdata; sc_out<bool> m_tlast, m_tvalid; sc_in<bool> m_tready; // master stream
  u32 md[4]; bool ml[4];                             // storage (data, last)
  sc_signal<int> wp, rp, count;                      // pointers/occupancy as signals so comb sees them
  SC_CTOR(AxisFifoFlat) {
    SC_METHOD(seq);  sensitive << aclk.pos() << aresetn.neg(); /* async reset: also wake on reset falling edge */        // sequential process
    SC_METHOD(comb); sensitive << wp << rp << count; // combinational outputs
  }
  void comb() {                                      // outputs follow state
    s_tready.write(count.read() != 4);               // room available
    m_tvalid.write(count.read() != 0);               // data available
    m_tdata.write(md[rp.read()]);                    // head data
    m_tlast.write(ml[rp.read()]);                    // head TLAST
  }
  void seq() {
    if (!aresetn.read()) { wp = 0; rp = 0; count = 0; return; } // reset
    bool push = s_tvalid.read() && s_tready.read();  // slave handshake
    bool pop  = m_tvalid.read() && m_tready.read();  // master handshake
    if (push) { md[wp.read()] = s_tdata.read(); ml[wp.read()] = s_tlast.read(); wp = (wp.read() + 1) % 4; } // store
    if (pop)  rp = (rp.read() + 1) % 4;              // advance
    count = count.read() + (push ? 1 : 0) - (pop ? 1 : 0); // occupancy
  }
};

SC_MODULE(Top) {                                     // testbench
  sc_clock clk; sc_signal<bool> rstn, s_tlast, s_tvalid, s_tready, m_tlast, m_tvalid, m_tready; // wires
  sc_signal<u32> s_tdata, m_tdata; AxisFifoFlat dut;
  SC_CTOR(Top) : clk("clk", 10, SC_NS), dut("dut") {
    dut.aclk(clk); dut.aresetn(rstn);                                   // clk/rst
    dut.s_tdata(s_tdata); dut.s_tlast(s_tlast); dut.s_tvalid(s_tvalid); dut.s_tready(s_tready); // S_AXIS
    dut.m_tdata(m_tdata); dut.m_tlast(m_tlast); dut.m_tvalid(m_tvalid); dut.m_tready(m_tready); // M_AXIS
    SC_THREAD(producer); sensitive << clk.posedge_event(); dont_initialize(); // source
    SC_THREAD(consumer); sensitive << clk.posedge_event(); dont_initialize(); // sink
  }
  void producer() {
    rstn = 0; s_tvalid = 0; wait(); wait(); rstn = 1; // reset
    for (int i = 0; i < 6; i++) {                    // 6 beats
      s_tdata = 0x100 + i; s_tlast = (i == 5); s_tvalid = 1; // present beat
      do { wait(); } while (!s_tready.read());       // wait for handshake edge
    }
    s_tvalid = 0;                                    // idle
  }
  void consumer() {
    m_tready = 0; int c = 0;                         // init
    for (;;) {
      wait();                                        // each clock
      if (m_tvalid.read() && m_tready.read())        // handshake this edge
        std::cout << sc_time_stamp() << " sink got 0x" << std::hex << m_tdata.read() << " last=" << m_tlast.read() << std::endl; // log
      m_tready = (++c % 3 == 0);                     // ready every 3rd cycle
      if (sc_time_stamp() > sc_time(400, SC_NS)) sc_stop(); // end
    }
  }
};
int sc_main(int, char**) { Top t("t"); sc_start(); return 0; }
