// ===== EX7: CHI SN-F memory - flat SystemC using SC_CTHREAD with async_reset_signal_is =====
#include <systemc>                                   // kernel
using namespace sc_core; using sc_dt::sc_uint;       // names
typedef sc_uint<32> u32; typedef sc_uint<46> u46; typedef sc_uint<22> u22; typedef sc_uint<52> u52; // flit widths

SC_MODULE(ChiSnFlat) {                               // DUT
  sc_in<bool> clk, rstn;                             // clock, active-low reset
  sc_in<bool> req_flitv; sc_in<u46> req_flit; sc_out<bool> req_lcrdv;           // REQ in
  sc_out<bool> rsp_flitv; sc_out<u22> rsp_flit; sc_in<bool> rsp_lcrdv;          // RSP out
  sc_in<bool> dati_flitv; sc_in<u52> dati_flit; sc_out<bool> dati_lcrdv;        // DAT in
  sc_out<bool> dato_flitv; sc_out<u52> dato_flit; sc_in<bool> dato_lcrdv;       // DAT out
  u32 mem[256]; u46 req_buf; u52 dat_buf;            // memory + 1-entry receive buffers
  bool req_v, dat_v, init; int st, rsp_cr, dato_cr;  // flags, FSM, credits held
  SC_CTOR(ChiSnFlat) {
    SC_CTHREAD(run, clk.pos());                      // clocked thread on rising edge
    async_reset_signal_is(rstn, false);              // ASYNCHRONOUS reset, active low (use reset_signal_is for synchronous)
  }
  void run() {
    req_lcrdv = false; rsp_flitv = false; rsp_flit = 0; dati_lcrdv = false; dato_flitv = false; dato_flit = 0; // reset outputs
    req_v = dat_v = init = false; st = 0; rsp_cr = dato_cr = 0; req_buf = 0; dat_buf = 0; // reset state
    for (int i = 0; i < 256; i++) mem[i] = 0;        // clear memory
    wait();                                          // end of reset section
    for (;;) {                                       // one iteration per clock edge
      unsigned opc = req_buf.range(45, 40), txn = req_buf.range(39, 32); u32 adr = req_buf.range(31, 0); // decode buffered REQ
      bool do_rd     = st == 0 && req_v && opc == 0x04 && dato_cr != 0; // ReadNoSnp and credit
      bool do_wr_rsp = st == 0 && req_v && opc == 0x1D && rsp_cr != 0;  // WriteNoSnpFull and credit
      bool do_wr_dat = st == 1 && dat_v;             // write data present
      req_lcrdv = false; dati_lcrdv = false; rsp_flitv = false; dato_flitv = false; // pulses by default
      if (!init) { init = true; req_lcrdv = true; dati_lcrdv = true; } // initial credits
      rsp_cr  += (rsp_lcrdv.read()  ? 1 : 0) - (do_wr_rsp ? 1 : 0);    // credit accounting
      dato_cr += (dato_lcrdv.read() ? 1 : 0) - (do_rd ? 1 : 0);        // credit accounting
      if (req_flitv.read())  { req_buf = req_flit.read();  req_v = true; } // capture REQ
      if (dati_flitv.read()) { dat_buf = dati_flit.read(); dat_v = true; } // capture write data
      if (do_rd) {                                   // ReadNoSnp -> CompData
        u52 f = 0; f.range(51, 48) = 4; f.range(47, 40) = txn; f.range(31, 0) = mem[(adr >> 2) & 255]; // build DAT flit
        dato_flit = f; dato_flitv = true; req_v = false; req_lcrdv = true;                           // send, free buffer
      }
      if (do_wr_rsp) {                               // WriteNoSnpFull -> CompDBIDResp
        u22 f = 0; f.range(21, 16) = 0x05; f.range(15, 8) = txn; f.range(7, 0) = (txn + 0x10) & 0xFF; // RSP flit
        rsp_flit = f; rsp_flitv = true; st = 1;      // send, wait for data
      }
      if (do_wr_dat) {                               // data arrived
        mem[(adr >> 2) & 255] = dat_buf.range(31, 0);// commit
        dat_v = false; dati_lcrdv = true; req_v = false; req_lcrdv = true; st = 0; // free buffers
      }
      wait();                                        // next clock
    }
  }
};

SC_MODULE(Top) {                                     // RN-I testbench
  sc_clock clk; sc_signal<bool> rstn, req_flitv, req_lcrdv, rsp_flitv, rsp_lcrdv, dati_flitv, dati_lcrdv, dato_flitv, dato_lcrdv; // wires
  sc_signal<u46> req_flit; sc_signal<u22> rsp_flit; sc_signal<u52> dati_flit, dato_flit;
  ChiSnFlat dut;
  int req_cr, dati_cr, init_cnt; bool rsp_seen, dat_seen; unsigned rsp_dbid; u32 dat_data; // tb state
  SC_CTOR(Top) : clk("clk", 10, SC_NS), dut("dut"), req_cr(0), dati_cr(0), init_cnt(0), rsp_seen(false), dat_seen(false), rsp_dbid(0) {
    dut.clk(clk); dut.rstn(rstn);                                                      // clk/rst
    dut.req_flitv(req_flitv); dut.req_flit(req_flit); dut.req_lcrdv(req_lcrdv);        // REQ
    dut.rsp_flitv(rsp_flitv); dut.rsp_flit(rsp_flit); dut.rsp_lcrdv(rsp_lcrdv);        // RSP
    dut.dati_flitv(dati_flitv); dut.dati_flit(dati_flit); dut.dati_lcrdv(dati_lcrdv);  // DAT in
    dut.dato_flitv(dato_flitv); dut.dato_flit(dato_flit); dut.dato_lcrdv(dato_lcrdv);  // DAT out
    SC_THREAD(rn); sensitive << clk.posedge_event(); dont_initialize();                // RN-I model
  }
  void cycle() {                                     // one clock + all per-edge RN bookkeeping
    wait();                                          // next rising edge
    req_cr  += (req_lcrdv.read()  ? 1 : 0) - (req_flitv.read()  ? 1 : 0); // credits returned / spent
    dati_cr += (dati_lcrdv.read() ? 1 : 0) - (dati_flitv.read() ? 1 : 0); // same for DAT
    rsp_lcrdv = false; dato_lcrdv = false;           // credit pulses
    if (rstn.read() && init_cnt < 2) { rsp_lcrdv = true; dato_lcrdv = true; init_cnt++; } // 2 initial credits each
    else { if (rsp_flitv.read()) rsp_lcrdv = true; if (dato_flitv.read()) dato_lcrdv = true; } // return credit per flit
    if (rsp_flitv.read())  { rsp_seen = true; rsp_dbid = rsp_flit.read().range(7, 0); } // capture CompDBIDResp
    if (dato_flitv.read()) { dat_seen = true; dat_data = dato_flit.read().range(31, 0); } // capture CompData
  }
  void send_req(unsigned op, unsigned t, u32 a) {    // send one REQ flit
    while (req_cr == 0) cycle();                     // wait for credit
    u46 f = 0; f.range(45, 40) = op; f.range(39, 32) = t; f.range(31, 0) = a; // build flit
    req_flit = f; req_flitv = true; cycle(); req_flitv = false; // one-cycle pulse
  }
  void send_dat(unsigned t, u32 d) {                 // send one write-data flit
    while (dati_cr == 0) cycle();                    // wait for credit
    u52 f = 0; f.range(51, 48) = 3; f.range(47, 40) = t; f.range(39, 32) = t; f.range(31, 0) = d; // NonCopyBackWrData
    dati_flit = f; dati_flitv = true; cycle(); dati_flitv = false; // pulse
  }
  void rn() {
    rstn = 0; req_flitv = false; dati_flitv = false; rsp_lcrdv = false; dato_lcrdv = false; // init
    cycle(); cycle(); cycle(); rstn = 1; cycle();    // 3 reset cycles
    send_req(0x1D, 1, 0x20);                         // WriteNoSnpFull
    while (!rsp_seen) cycle();                       // wait CompDBIDResp
    send_dat(rsp_dbid, 0xCAFE1234);                  // write data, TxnID = DBID
    send_req(0x04, 2, 0x20);                         // ReadNoSnp
    while (!dat_seen) cycle();                       // wait CompData
    std::cout << sc_time_stamp() << " RN-I: CompData = 0x" << std::hex << dat_data << std::endl; // expect CAFE1234
    sc_stop();
  }
};
int sc_main(int, char**) { Top t("t"); sc_start(); return 0; }
