// ===== EX3: AXI4-Lite register slave - flat pin-level SystemC =====
#include <systemc>                                   // kernel
using namespace sc_core; using sc_dt::sc_uint;       // names
typedef sc_uint<32> u32;                             // shorthand

SC_MODULE(AxilFlat) {                                // DUT
  sc_in<bool> aclk, aresetn;                         // clock / reset
  sc_in<bool> awvalid; sc_out<bool> awready; sc_in<u32> awaddr; // AW channel
  sc_in<bool> wvalid;  sc_out<bool> wready;  sc_in<u32> wdata; sc_in<sc_uint<4> > wstrb; // W channel
  sc_out<bool> bvalid; sc_in<bool> bready;   sc_out<sc_uint<2> > bresp; // B channel
  sc_in<bool> arvalid; sc_out<bool> arready; sc_in<u32> araddr; // AR channel
  sc_out<bool> rvalid; sc_in<bool> rready;   sc_out<u32> rdata; sc_out<sc_uint<2> > rresp; // R channel
  u32 regs[4];                                       // register file
  SC_CTOR(AxilFlat) { SC_METHOD(seq); sensitive << aclk.pos() << aresetn.neg(); /* async reset: also wake on reset falling edge */ } // clocked process
  void seq() {
    if (!aresetn.read()) {                           // reset branch (process also wakes on reset negedge = async reset)
      awready = 0; wready = 0; bvalid = 0; bresp = 0; arready = 0; rvalid = 0; rdata = 0; rresp = 0; // clear
      for (int i = 0; i < 4; i++) regs[i] = 0;       // clear regs
      return;
    }
    bool awr = awready.read(), arr = arready.read(); // current ready values
    awready = 0; wready = 0; arready = 0;            // default: pulses (last write below wins)
    if (awvalid.read() && wvalid.read() && !bvalid.read() && !awr) { // AW and W both valid
      awready = 1; wready = 1; bvalid = 1;           // accept + raise response
      if ((awaddr.read() >> 4) == 0) {               // in range
        unsigned idx = awaddr.read().range(3, 2);    // register index
        u32 t = regs[idx];                           // current word
        for (int b = 0; b < 4; b++)                  // loop over byte lanes
          if (wstrb.read()[b]) t.range(8*b+7, 8*b) = wdata.read().range(8*b+7, 8*b); // merge enabled lane
        regs[idx] = t; bresp = 0;                    // commit, OKAY
      } else bresp = 2;                              // SLVERR
    }
    if (bvalid.read() && bready.read()) bvalid = 0;  // response consumed
    if (arvalid.read() && !rvalid.read() && !arr) {  // read request
      arready = 1; rvalid = 1;                       // accept + respond
      if ((araddr.read() >> 4) == 0) { rdata = regs[araddr.read().range(3, 2)]; rresp = 0; } // OKAY
      else { rdata = 0; rresp = 2; }                 // SLVERR
    }
    if (rvalid.read() && rready.read()) rvalid = 0;  // read data consumed
  }
};

SC_MODULE(Top) {                                     // testbench
  sc_clock clk; sc_signal<bool> rstn, awvalid, awready, wvalid, wready, bvalid, bready, arvalid, arready, rvalid, rready; // wires
  sc_signal<u32> awaddr, wdata, araddr, rdata; sc_signal<sc_uint<4> > wstrb; sc_signal<sc_uint<2> > bresp, rresp;
  AxilFlat dut;
  SC_CTOR(Top) : clk("clk", 10, SC_NS), dut("dut") {
    dut.aclk(clk); dut.aresetn(rstn);                                   // clk/rst
    dut.awvalid(awvalid); dut.awready(awready); dut.awaddr(awaddr);     // AW
    dut.wvalid(wvalid); dut.wready(wready); dut.wdata(wdata); dut.wstrb(wstrb); // W
    dut.bvalid(bvalid); dut.bready(bready); dut.bresp(bresp);           // B
    dut.arvalid(arvalid); dut.arready(arready); dut.araddr(araddr);     // AR
    dut.rvalid(rvalid); dut.rready(rready); dut.rdata(rdata); dut.rresp(rresp); // R
    SC_THREAD(drive); sensitive << clk.posedge_event(); dont_initialize();
  }
  void write(u32 a, u32 d, unsigned s) {             // write helper
    awvalid = 1; wvalid = 1; awaddr = a; wdata = d; wstrb = s; // present AW + W
    do { wait(); } while (!awready.read());          // wait for AW handshake edge
    awvalid = 0; wvalid = 0;                         // drop valids
    while (!bvalid.read()) wait();                   // wait for B
    wait();                                          // let B handshake (bready=1)
  }
  void read(u32 a) {                                 // read helper
    arvalid = 1; araddr = a;                         // present AR
    do { wait(); } while (!arready.read());          // handshake
    arvalid = 0;                                     // drop valid
    while (!rvalid.read()) wait();                   // wait for R
    std::cout << sc_time_stamp() << " RD 0x" << std::hex << a << " = 0x" << rdata.read() << " resp=" << std::dec << rresp.read() << std::endl; // log
    wait();                                          // consume R
  }
  void drive() {
    rstn = 0; awvalid = 0; wvalid = 0; arvalid = 0; // init valids (no chained '=': sc_signal copies the OLD value)
    bready = 1; rready = 1;                          // always ready to accept responses
    wait(); wait(); rstn = 1; wait();                // reset
    write(0, 0x11223344, 0xF);                       // full write
    write(0, 0xAABBCCDD, 0x3);                       // partial write
    read(0);                                         // expect 1122CCDD
    read(0x40);                                      // expect resp=2
    sc_stop();
  }
};
int sc_main(int, char**) { Top t("t"); sc_start(); return 0; }
