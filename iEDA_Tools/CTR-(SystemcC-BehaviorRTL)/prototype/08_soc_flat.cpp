// ===== EX8: mini-SoC - flat SystemC, 3 masters -> round-robin interconnect -> memory; SC_CTHREAD + reset_signal_is (SYNCHRONOUS reset) =====
#include <systemc>                                   // kernel
using namespace sc_core; using sc_dt::sc_uint;       // names
typedef sc_uint<32> u32; typedef sc_uint<8> u8;      // shorthands

SC_MODULE(Axi4MemFlat) {                             // responder
  sc_in<bool> clk, rstn;                             // clock, active-low reset
  sc_in<u32> awaddr; sc_in<u8> awlen; sc_in<bool> awvalid; sc_out<bool> awready; // AW
  sc_in<u32> wdata; sc_in<bool> wlast, wvalid; sc_out<bool> wready;              // W
  sc_out<bool> bvalid; sc_in<bool> bready;                                       // B
  sc_in<u32> araddr; sc_in<u8> arlen; sc_in<bool> arvalid; sc_out<bool> arready; // AR
  sc_out<u32> rdata; sc_out<bool> rlast, rvalid; sc_in<bool> rready;             // R
  u32 mem[256]; sc_signal<int> wst, rst; sc_signal<u32> wa, ra; sc_signal<u8> rcnt; // storage + FSM state as signals
  SC_CTOR(Axi4MemFlat) {
    SC_CTHREAD(wr_fsm, clk.pos()); reset_signal_is(rstn, false); // synchronous reset (checked at the clock edge)
    SC_CTHREAD(rd_fsm, clk.pos()); reset_signal_is(rstn, false); // synchronous reset
    SC_METHOD(comb); sensitive << wst << rst << ra << rcnt << clk.neg(); // output decode (re-eval at negedge after memory write)
    for (int i = 0; i < 256; i++) mem[i] = 0;        // init memory
  }
  void comb() {                                      // handshakes decoded from state
    awready = (wst.read() == 0); wready = (wst.read() == 1); bvalid = (wst.read() == 2); // write side
    arready = (rst.read() == 0); rvalid = (rst.read() == 1);                              // read side
    rdata = mem[ra.read().range(9, 2)]; rlast = (rcnt.read() == 0);                      // read data
  }
  void wr_fsm() {
    wst = 0; wa = 0; wait();                         // reset section
    for (;;) {                                       // one pass per clock
      switch (wst.read()) {
        case 0: if (awvalid.read()) { wa = awaddr.read(); wst = 1; } break;  // latch AW
        case 1: if (wvalid.read()) { mem[wa.read().range(9, 2)] = wdata.read(); wa = wa.read() + 4; if (wlast.read()) wst = 2; } break; // store
        case 2: if (bready.read()) wst = 0; break;   // B accepted
      }
      wait();                                        // next clock
    }
  }
  void rd_fsm() {
    rst = 0; ra = 0; rcnt = 0; wait();               // reset section
    for (;;) {
      switch (rst.read()) {
        case 0: if (arvalid.read()) { ra = araddr.read(); rcnt = arlen.read(); rst = 1; } break; // latch AR
        case 1: if (rready.read()) { ra = ra.read() + 4; if (rcnt.read() == 0) rst = 0; else rcnt = rcnt.read() - 1; } break; // next beat
      }
      wait();
    }
  }
};

SC_MODULE(Xbar3Flat) {                               // 3-to-1 round-robin interconnect
  sc_in<bool> clk, rstn;                             // clock, reset
  sc_in<bool> m_awvalid[3]; sc_out<bool> m_awready[3]; sc_in<u32> m_awaddr[3]; sc_in<u8> m_awlen[3]; // master AW
  sc_in<bool> m_wvalid[3];  sc_out<bool> m_wready[3];  sc_in<u32> m_wdata[3];  sc_in<bool> m_wlast[3]; // master W
  sc_out<bool> m_bvalid[3]; sc_in<bool> m_bready[3];                                                  // master B
  sc_in<bool> m_arvalid[3]; sc_out<bool> m_arready[3]; sc_in<u32> m_araddr[3]; sc_in<u8> m_arlen[3]; // master AR
  sc_out<bool> m_rvalid[3]; sc_in<bool> m_rready[3]; sc_out<u32> m_rdata; sc_out<bool> m_rlast;      // master R
  sc_out<bool> s_awvalid; sc_in<bool> s_awready; sc_out<u32> s_awaddr; sc_out<u8> s_awlen;            // slave AW
  sc_out<bool> s_wvalid; sc_in<bool> s_wready; sc_out<u32> s_wdata; sc_out<bool> s_wlast;             // slave W
  sc_in<bool> s_bvalid; sc_out<bool> s_bready;                                                        // slave B
  sc_out<bool> s_arvalid; sc_in<bool> s_arready; sc_out<u32> s_araddr; sc_out<u8> s_arlen;            // slave AR
  sc_in<bool> s_rvalid; sc_out<bool> s_rready; sc_in<u32> s_rdata; sc_in<bool> s_rlast;               // slave R
  sc_signal<int> wst, rst, wm, rm, wlast_g, rlast_g; // path FSMs, owners, last granted
  static int pick(const bool v[3], int last, bool& any) { // round-robin: first requester after 'last'
    any = false;                                     // assume none
    for (int k = 1; k <= 3; k++) { int i = (last + k) % 3; if (v[i]) { any = true; return i; } } // scan 3 candidates
    return 0;                                        // nobody
  }
  SC_CTOR(Xbar3Flat) {
    SC_METHOD(comb);                                 // combinational datapath
    for (int i = 0; i < 3; i++) {                    // sensitivity to every input of every master
      sensitive << m_awvalid[i] << m_awaddr[i] << m_awlen[i] << m_wvalid[i] << m_wdata[i] << m_wlast[i]
                << m_bready[i] << m_arvalid[i] << m_araddr[i] << m_arlen[i] << m_rready[i];
    }
    sensitive << s_awready << s_wready << s_bvalid << s_arready << s_rvalid << s_rdata << s_rlast
              << wst << rst << wm << rm << wlast_g << rlast_g; // slave inputs + state
    SC_CTHREAD(seq, clk.pos()); reset_signal_is(rstn, false);    // sequential FSMs, synchronous reset
  }
  void comb() {
    bool awv[3], arv[3], wany, rany;                 // request vectors
    for (int i = 0; i < 3; i++) { awv[i] = m_awvalid[i].read(); arv[i] = m_arvalid[i].read(); } // gather
    int wsel = pick(awv, wlast_g.read(), wany), rsel = pick(arv, rlast_g.read(), rany); // arbitration
    int ws = wst.read(), wmm = wm.read(), rs = rst.read(), rmm = rm.read(); // state snapshot
    bool saw = (ws == 0) && wany, sar = (rs == 0) && rany; // forward AW / AR
    s_awvalid = saw; s_awaddr = m_awaddr[wsel].read(); s_awlen = m_awlen[wsel].read(); // AW mux
    s_wvalid = (ws == 1) && m_wvalid[wmm].read(); s_wdata = m_wdata[wmm].read(); s_wlast = m_wlast[wmm].read(); // W mux
    s_bready = (ws == 2) && m_bready[wmm].read();    // B ready from owner
    s_arvalid = sar; s_araddr = m_araddr[rsel].read(); s_arlen = m_arlen[rsel].read(); // AR mux
    s_rready = (rs == 1) && m_rready[rmm].read();    // R ready from owner
    m_rdata = s_rdata.read(); m_rlast = s_rlast.read(); // shared read bus
    for (int i = 0; i < 3; i++) {                    // per-master ready/valid decode
      m_awready[i] = saw && s_awready.read() && wsel == i;                   // AW ready to winner
      m_wready[i]  = (ws == 1) && s_wready.read() && wmm == i;               // W ready to owner
      m_bvalid[i]  = (ws == 2) && s_bvalid.read() && wmm == i;               // B to owner
      m_arready[i] = sar && s_arready.read() && rsel == i;                   // AR ready to winner
      m_rvalid[i]  = (rs == 1) && s_rvalid.read() && rmm == i;               // R to owner
    }
  }
  void seq() {
    wst = 0; rst = 0; wm = 0; rm = 0; wlast_g = 2; rlast_g = 2; wait(); // reset section
    for (;;) {
      bool awv[3], arv[3], wany, rany;               // same arbitration as comb()
      for (int i = 0; i < 3; i++) { awv[i] = m_awvalid[i].read(); arv[i] = m_arvalid[i].read(); }
      int wsel = pick(awv, wlast_g.read(), wany), rsel = pick(arv, rlast_g.read(), rany);
      switch (wst.read()) {                          // write path
        case 0: if (wany && s_awready.read()) { wm = wsel; wlast_g = wsel; wst = 1; } break;  // grant
        case 1: if (m_wvalid[wm.read()].read() && s_wready.read() && m_wlast[wm.read()].read()) wst = 2; break; // last beat
        case 2: if (s_bvalid.read() && m_bready[wm.read()].read()) wst = 0; break;           // B delivered
      }
      switch (rst.read()) {                          // read path
        case 0: if (rany && s_arready.read()) { rm = rsel; rlast_g = rsel; rst = 1; } break;  // grant
        case 1: if (s_rvalid.read() && m_rready[rm.read()].read() && s_rlast.read()) rst = 0; break; // last beat
      }
      wait();                                        // next clock
    }
  }
};

struct MSig {                                        // wires of one master port
  sc_signal<bool> awvalid, awready, wvalid, wready, wlast, bvalid, bready, arvalid, arready, rvalid, rready; // handshakes
  sc_signal<u32> awaddr, wdata, araddr; sc_signal<u8> awlen, arlen;               // payload
};

SC_MODULE(Top) {                                     // testbench with 3 master threads
  sc_clock clk; sc_signal<bool> rstn; MSig ms[3];    // clock, reset, master wires
  sc_signal<u32> rdata; sc_signal<bool> rlast;       // shared read bus
  sc_signal<bool> s_awv, s_awr, s_wv, s_wr, s_wl, s_bv, s_br, s_arv, s_arr, s_rv, s_rr, s_rl; // slave-side wires
  sc_signal<u32> s_awa, s_wd, s_ara, s_rd; sc_signal<u8> s_awl, s_arl;
  Xbar3Flat xbar; Axi4MemFlat mem; int finished;     // DUTs + completion counter
  SC_CTOR(Top) : clk("clk", 10, SC_NS), xbar("xbar"), mem("mem"), finished(0) {
    xbar.clk(clk); xbar.rstn(rstn); mem.clk(clk); mem.rstn(rstn); // clocks/resets
    for (int i = 0; i < 3; i++) {                    // bind each master port
      xbar.m_awvalid[i](ms[i].awvalid); xbar.m_awready[i](ms[i].awready); xbar.m_awaddr[i](ms[i].awaddr); xbar.m_awlen[i](ms[i].awlen);
      xbar.m_wvalid[i](ms[i].wvalid); xbar.m_wready[i](ms[i].wready); xbar.m_wdata[i](ms[i].wdata); xbar.m_wlast[i](ms[i].wlast);
      xbar.m_bvalid[i](ms[i].bvalid); xbar.m_bready[i](ms[i].bready);
      xbar.m_arvalid[i](ms[i].arvalid); xbar.m_arready[i](ms[i].arready); xbar.m_araddr[i](ms[i].araddr); xbar.m_arlen[i](ms[i].arlen);
      xbar.m_rvalid[i](ms[i].rvalid); xbar.m_rready[i](ms[i].rready);
    }
    xbar.m_rdata(rdata); xbar.m_rlast(rlast);                                                    // shared read bus
    xbar.s_awvalid(s_awv); xbar.s_awready(s_awr); xbar.s_awaddr(s_awa); xbar.s_awlen(s_awl);    // xbar -> mem AW
    xbar.s_wvalid(s_wv); xbar.s_wready(s_wr); xbar.s_wdata(s_wd); xbar.s_wlast(s_wl);           // W
    xbar.s_bvalid(s_bv); xbar.s_bready(s_br);                                                    // B
    xbar.s_arvalid(s_arv); xbar.s_arready(s_arr); xbar.s_araddr(s_ara); xbar.s_arlen(s_arl);    // AR
    xbar.s_rvalid(s_rv); xbar.s_rready(s_rr); xbar.s_rdata(s_rd); xbar.s_rlast(s_rl);           // R
    mem.awaddr(s_awa); mem.awlen(s_awl); mem.awvalid(s_awv); mem.awready(s_awr);                 // memory side
    mem.wdata(s_wd); mem.wlast(s_wl); mem.wvalid(s_wv); mem.wready(s_wr);
    mem.bvalid(s_bv); mem.bready(s_br);
    mem.araddr(s_ara); mem.arlen(s_arl); mem.arvalid(s_arv); mem.arready(s_arr);
    mem.rdata(s_rd); mem.rlast(s_rl); mem.rvalid(s_rv); mem.rready(s_rr);
    SC_THREAD(rst_gen); sensitive << clk.posedge_event(); dont_initialize(); // reset generator
    SC_THREAD(cpu);     sensitive << clk.posedge_event(); dont_initialize(); // master 0
    SC_THREAD(dma);     sensitive << clk.posedge_event(); dont_initialize(); // master 1
    SC_THREAD(gpu);     sensitive << clk.posedge_event(); dont_initialize(); // master 2
  }
  void rst_gen() { rstn = 0; wait(); wait(); wait(); rstn = 1; } // 3 cycles of reset
  void cpu() { master(0, 0x000, 4, 0x1000, "cpu"); }  // 4-beat burst
  void dma() { master(1, 0x100, 8, 0x2000, "dma"); }  // 8-beat burst
  void gpu() { master(2, 0x200, 2, 0x3000, "gpu"); }  // 2-beat burst
  void master(int m, unsigned base, int beats, unsigned seed, const char* nm) { // write burst, read back, compare
    MSig& s = ms[m];                                 // this master's wires
    s.awvalid = 0; s.wvalid = 0; s.wlast = 0; s.bready = 0; s.arvalid = 0; s.rready = 0; // idle
    wait(); while (!rstn.read()) wait(); wait(); wait(); // wait for reset release
    s.awvalid = 1; s.awaddr = base; s.awlen = beats - 1; // issue AW
    do { wait(); } while (!s.awready.read());        // wait until granted
    s.awvalid = 0;                                   // AW done
    for (int i = 0; i < beats; i++) {                // W beats
      s.wdata = seed + i; s.wlast = (i == beats - 1); s.wvalid = 1; // present beat
      do { wait(); } while (!s.wready.read());       // handshake edge
    }
    s.wvalid = 0; s.wlast = 0; s.bready = 1;         // W done, ready for B
    do { wait(); } while (!s.bvalid.read());         // B handshake edge
    s.bready = 0;                                    // B done
    s.arvalid = 1; s.araddr = base; s.arlen = beats - 1; // issue AR
    do { wait(); } while (!s.arready.read());        // wait until granted
    s.arvalid = 0; s.rready = 1;                     // ready for data
    int err = 0;                                     // mismatch counter
    for (int i = 0; i < beats; i++) {                // R beats
      do { wait(); } while (!s.rvalid.read());      // handshake edge
      if (rdata.read() != (u32)(seed + i)) err++;    // compare
    }
    s.rready = 0;                                    // done
    std::cout << sc_time_stamp() << "  " << nm << " (" << beats << " beats @0x" << std::hex << base << std::dec << "): " << (err ? "FAIL" : "PASS") << std::endl; // report
    if (++finished == 3) sc_stop();                  // stop when all three finished
  }
};
int sc_main(int, char**) { Top t("t"); sc_start(); return 0; }
