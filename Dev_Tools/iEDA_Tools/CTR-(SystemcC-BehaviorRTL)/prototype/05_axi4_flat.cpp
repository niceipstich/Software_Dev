// ===== EX5: AXI4 burst memory - flat pin-level SystemC =====
#include <systemc>                                   // kernel
using namespace sc_core; using sc_dt::sc_uint;       // names
typedef sc_uint<32> u32; typedef sc_uint<4> u4; typedef sc_uint<8> u8; typedef sc_uint<2> u2; // shorthands

SC_MODULE(Axi4MemFlat) {                             // DUT
  sc_in<bool> aclk, aresetn;                         // clk/rst
  sc_in<u4> awid; sc_in<u32> awaddr; sc_in<u8> awlen; sc_in<bool> awvalid; sc_out<bool> awready; // AW
  sc_in<u32> wdata; sc_in<bool> wlast, wvalid; sc_out<bool> wready;                              // W
  sc_out<u4> bid; sc_out<u2> bresp; sc_out<bool> bvalid; sc_in<bool> bready;                     // B
  sc_in<u4> arid; sc_in<u32> araddr; sc_in<u8> arlen; sc_in<bool> arvalid; sc_out<bool> arready; // AR
  sc_out<u4> rid; sc_out<u32> rdata; sc_out<u2> rresp; sc_out<bool> rlast, rvalid; sc_in<bool> rready; // R
  u32 mem[256];                                      // storage
  sc_signal<int> wst, rst; sc_signal<u32> wa, ra; sc_signal<u8> rcnt; sc_signal<u4> wid_q, rid_q; // FSM state as signals
  SC_CTOR(Axi4MemFlat) {
    SC_METHOD(wr_fsm); sensitive << aclk.pos() << aresetn.neg(); /* async reset: also wake on reset falling edge */      // write FSM
    SC_METHOD(rd_fsm); sensitive << aclk.pos() << aresetn.neg(); /* async reset: also wake on reset falling edge */      // read FSM
    SC_METHOD(comb);   sensitive << wst << rst << ra << rcnt << wid_q << rid_q << aclk.neg(); // outputs
    for (int i = 0; i < 256; i++) mem[i] = 0;        // init memory
  }
  void comb() {                                      // output decode
    awready = (wst.read() == 0); wready = (wst.read() == 1); bvalid = (wst.read() == 2); // write handshakes
    bid = wid_q.read(); bresp = 0;                   // echo id, OKAY
    arready = (rst.read() == 0); rvalid = (rst.read() == 1); // read handshakes
    rdata = mem[ra.read().range(9, 2)];              // current word
    rlast = (rcnt.read() == 0); rid = rid_q.read(); rresp = 0; // last flag, id, OKAY
  }
  void wr_fsm() {
    if (!aresetn.read()) { wst = 0; wa = 0; wid_q = 0; return; } // reset
    switch (wst.read()) {                            // state machine
      case 0: if (awvalid.read()) { wa = awaddr.read(); wid_q = awid.read(); wst = 1; } break; // latch AW
      case 1: if (wvalid.read()) { mem[wa.read().range(9, 2)] = wdata.read(); wa = wa.read() + 4; if (wlast.read()) wst = 2; } break; // store beat
      case 2: if (bready.read()) wst = 0; break;     // B accepted
    }
  }
  void rd_fsm() {
    if (!aresetn.read()) { rst = 0; ra = 0; rcnt = 0; rid_q = 0; return; } // reset
    switch (rst.read()) {
      case 0: if (arvalid.read()) { ra = araddr.read(); rcnt = arlen.read(); rid_q = arid.read(); rst = 1; } break; // latch AR
      case 1: if (rready.read()) { ra = ra.read() + 4; if (rcnt.read() == 0) rst = 0; else rcnt = rcnt.read() - 1; } break; // next beat
    }
  }
};

SC_MODULE(Top) {                                     // testbench
  sc_clock clk; sc_signal<bool> rstn, awvalid, awready, wlast, wvalid, wready, bvalid, bready, arvalid, arready, rlast, rvalid, rready; // wires
  sc_signal<u4> awid, bid, arid, rid; sc_signal<u32> awaddr, wdata, araddr, rdata; sc_signal<u8> awlen, arlen; sc_signal<u2> bresp, rresp;
  Axi4MemFlat dut;
  SC_CTOR(Top) : clk("clk", 10, SC_NS), dut("dut") {
    dut.aclk(clk); dut.aresetn(rstn);                                                       // clk/rst
    dut.awid(awid); dut.awaddr(awaddr); dut.awlen(awlen); dut.awvalid(awvalid); dut.awready(awready); // AW
    dut.wdata(wdata); dut.wlast(wlast); dut.wvalid(wvalid); dut.wready(wready);             // W
    dut.bid(bid); dut.bresp(bresp); dut.bvalid(bvalid); dut.bready(bready);                 // B
    dut.arid(arid); dut.araddr(araddr); dut.arlen(arlen); dut.arvalid(arvalid); dut.arready(arready); // AR
    dut.rid(rid); dut.rdata(rdata); dut.rresp(rresp); dut.rlast(rlast); dut.rvalid(rvalid); dut.rready(rready); // R
    SC_THREAD(drive); sensitive << clk.posedge_event(); dont_initialize();
  }
  void drive() {
    rstn = 0; awvalid = 0; wvalid = 0; arvalid = 0; bready = 0; rready = 0; wlast = 0; // init
    wait(); wait(); rstn = 1; wait();                // reset
    awvalid = 1; awaddr = 0x40; awlen = 3; awid = 5; // AW: 4-beat burst
    do { wait(); } while (!awready.read());          // handshake edge
    awvalid = 0;                                     // AW done
    for (int i = 0; i < 4; i++) {                    // W beats
      wdata = 0xA0 + i; wlast = (i == 3); wvalid = 1;// present beat
      do { wait(); } while (!wready.read());         // handshake edge
    }
    wvalid = 0; wlast = 0; bready = 1;               // W done, ready for B
    do { wait(); } while (!bvalid.read());          // B handshake edge
    bready = 0;                                      // B done
    arvalid = 1; araddr = 0x40; arlen = 3; arid = 6; // AR: 4-beat burst
    do { wait(); } while (!arready.read());          // handshake edge
    arvalid = 0; rready = 1;                         // AR done, ready for R
    for (int i = 0; i < 4; i++) {                    // R beats
      do { wait(); } while (!rvalid.read());         // handshake edge
      std::cout << sc_time_stamp() << " R beat " << i << ": 0x" << std::hex << rdata.read() << " last=" << rlast.read() << " id=" << std::dec << rid.read() << std::endl; // log
    }
    rready = 0; sc_stop();                           // end
  }
};
int sc_main(int, char**) { Top t("t"); sc_start(); return 0; }
