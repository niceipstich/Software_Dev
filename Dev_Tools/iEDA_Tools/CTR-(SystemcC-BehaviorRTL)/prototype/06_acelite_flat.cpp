// ===== EX6: ACE-Lite coherent slave - flat pin-level SystemC =====
#include <systemc>                                   // kernel
using namespace sc_core; using sc_dt::sc_uint;       // names
typedef sc_uint<32> u32; typedef sc_uint<2> u2; typedef sc_uint<3> u3; typedef sc_uint<4> u4; // shorthands

SC_MODULE(AceLiteFlat) {                             // DUT
  sc_in<bool> aclk, aresetn;                         // clk/rst
  sc_in<bool> awvalid; sc_out<bool> awready; sc_in<u32> awaddr; sc_in<u2> awdomain; sc_in<u3> awsnoop; // AW + sideband
  sc_in<bool> wvalid; sc_out<bool> wready; sc_in<u32> wdata;                                           // W
  sc_out<bool> bvalid; sc_in<bool> bready;                                                             // B
  sc_in<bool> arvalid; sc_out<bool> arready; sc_in<u32> araddr; sc_in<u2> ardomain; sc_in<u4> arsnoop; // AR + sideband
  sc_out<bool> rvalid; sc_in<bool> rready; sc_out<u32> rdata; sc_out<bool> rsnoop_hit;                 // R + hit flag
  sc_in<bool> fill_valid; sc_in<u32> fill_addr; sc_out<bool> snoop_inval; sc_out<u32> snoop_addr;      // CPU-cache side
  u32 mem[64]; bool line_v[4];                       // memory + snoop filter
  sc_signal<bool> bv_s, rv_s;                        // internal copies of bvalid/rvalid (readable by comb)
  SC_CTOR(AceLiteFlat) {
    SC_METHOD(seq);  sensitive << aclk.pos() << aresetn.neg(); /* async reset: also wake on reset falling edge */        // clocked behaviour
    SC_METHOD(comb); sensitive << awvalid << wvalid << bv_s << arvalid << rv_s; // handshake decode
    for (int i = 0; i < 64; i++) mem[i] = 0;         // init memory
    for (int i = 0; i < 4; i++) line_v[i] = false;   // init snoop filter
  }
  void comb() {                                      // ready/valid outputs
    bool aw = awvalid.read() && wvalid.read() && !bv_s.read(); // accept AW+W together
    awready.write(aw); wready.write(aw);             // same handshake
    arready.write(arvalid.read() && !rv_s.read());   // accept AR when R free
    bvalid.write(bv_s.read()); rvalid.write(rv_s.read()); // drive pins
  }
  void seq() {
    if (!aresetn.read()) {                           // reset
      bv_s = false; rv_s = false; rdata = 0; rsnoop_hit = false; snoop_inval = false; snoop_addr = 0;
      for (int i = 0; i < 4; i++) line_v[i] = false;
      return;
    }
    snoop_inval = false;                             // pulse by default
    if (fill_valid.read()) line_v[fill_addr.read().range(5, 4)] = true; // CPU allocated line
    if (awvalid.read() && wvalid.read() && !bv_s.read()) { // write accepted
      unsigned l = awaddr.read().range(5, 4);        // line index
      mem[awaddr.read().range(7, 2)] = wdata.read(); bv_s = true; // store, raise B
      if (awdomain.read() != 0 && awsnoop.read() < 2 && line_v[l]) { // shareable WriteUnique/LineUnique hit
        snoop_inval = true; snoop_addr = awaddr.read(); line_v[l] = false; // invalidate request
      }
    }
    if (bv_s.read() && bready.read()) bv_s = false;  // B consumed
    if (arvalid.read() && !rv_s.read()) {            // read accepted
      unsigned l = araddr.read().range(5, 4);        // line index
      rdata = mem[araddr.read().range(7, 2)];        // fetch data
      rsnoop_hit = (ardomain.read() != 0) && (arsnoop.read() == 0) && line_v[l]; // ReadOnce hit
      rv_s = true;                                   // raise R
    }
    if (rv_s.read() && rready.read()) rv_s = false;  // R consumed
  }
};

SC_MODULE(Top) {                                     // testbench
  sc_clock clk; sc_signal<bool> rstn, awvalid, awready, wvalid, wready, bvalid, bready, arvalid, arready, rvalid, rready, rsnoop_hit, fill_valid, snoop_inval; // wires
  sc_signal<u32> awaddr, wdata, araddr, rdata, fill_addr, snoop_addr; sc_signal<u2> awdomain, ardomain; sc_signal<u3> awsnoop; sc_signal<u4> arsnoop;
  AceLiteFlat dut;
  SC_CTOR(Top) : clk("clk", 10, SC_NS), dut("dut") {
    dut.aclk(clk); dut.aresetn(rstn);                                                      // clk/rst
    dut.awvalid(awvalid); dut.awready(awready); dut.awaddr(awaddr); dut.awdomain(awdomain); dut.awsnoop(awsnoop); // AW
    dut.wvalid(wvalid); dut.wready(wready); dut.wdata(wdata);                              // W
    dut.bvalid(bvalid); dut.bready(bready);                                                // B
    dut.arvalid(arvalid); dut.arready(arready); dut.araddr(araddr); dut.ardomain(ardomain); dut.arsnoop(arsnoop); // AR
    dut.rvalid(rvalid); dut.rready(rready); dut.rdata(rdata); dut.rsnoop_hit(rsnoop_hit);  // R
    dut.fill_valid(fill_valid); dut.fill_addr(fill_addr); dut.snoop_inval(snoop_inval); dut.snoop_addr(snoop_addr); // CPU side
    SC_THREAD(drive); sensitive << clk.posedge_event(); dont_initialize();
    SC_THREAD(mon);  sensitive << clk.posedge_event(); dont_initialize();                  // snoop monitor
  }
  void mon() { for (;;) { wait(); if (snoop_inval.read()) std::cout << sc_time_stamp() << "  slave: SNOOP INVALIDATE addr 0x" << std::hex << snoop_addr.read() << std::endl; } }
  void fill(u32 a) { fill_valid = 1; fill_addr = a; wait(); fill_valid = 0; } // CPU fill pulse
  void wr(u32 a, u32 d, unsigned dom) {              // write helper
    awvalid = 1; wvalid = 1; awaddr = a; wdata = d; awdomain = dom; awsnoop = 0; // present AW+W
    do { wait(); } while (!awready.read());          // handshake edge
    awvalid = 0; wvalid = 0;                         // done
    do { wait(); } while (!bvalid.read());           // B visible
    bready = 1; wait(); bready = 0;                  // accept B
  }
  void rd(u32 a, unsigned dom) {                     // read helper
    arvalid = 1; araddr = a; ardomain = dom; arsnoop = 0; // present AR
    do { wait(); } while (!arready.read());          // handshake edge
    arvalid = 0;                                     // done
    do { wait(); } while (!rvalid.read());           // R visible
    std::cout << sc_time_stamp() << "  master: ReadOnce 0x" << std::hex << a << " data=0x" << rdata.read() << " snoop_hit=" << rsnoop_hit.read() << std::endl; // log
    rready = 1; wait(); rready = 0;                  // accept R
  }
  void drive() {
    rstn = 0; awvalid = 0; wvalid = 0; arvalid = 0; bready = 0; rready = 0; fill_valid = 0; // init
    wait(); wait(); rstn = 1; wait();                // reset
    fill(0x10); wr(0x10, 0x11, 0); wr(0x10, 0x22, 1); // fill, WriteNoSnoop, WriteUnique
    rd(0x10, 1); fill(0x20); rd(0x20, 1);            // ReadOnce miss, fill, ReadOnce hit
    wait(); wait(); sc_stop();                       // end
  }
};
int sc_main(int, char**) { Top t("t"); sc_start(); return 0; }
