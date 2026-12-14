// ===== EX2: AHB-Lite memory slave - flat pin-level SystemC =====
#include <systemc>                                   // kernel
using namespace sc_core; using sc_dt::sc_uint;       // names

SC_MODULE(AhbMemFlat) {                              // RTL-style module
  sc_in<bool> hclk, hresetn, hsel, hwrite, hready_in;// control inputs
  sc_in<sc_uint<32> > haddr, hwdata;                 // address / write data
  sc_in<sc_uint<2> > htrans;                         // transfer type
  sc_in<sc_uint<3> > hsize;                          // size (unused, word assumed)
  sc_out<sc_uint<32> > hrdata;                       // read data
  sc_out<bool> hready_out, hresp;                    // slave status
  sc_uint<32> mem[64];                               // storage
  sc_signal<sc_uint<32> > a_q;                       // latched address (signal so comb sees it)
  bool w_q, v_q;                                     // latched write / valid flags
  SC_CTOR(AhbMemFlat) : w_q(false), v_q(false) {     // constructor
    SC_METHOD(seq);  sensitive << hclk.pos() << hresetn.neg(); /* async reset: also wake on reset falling edge */        // pipeline register process
    SC_METHOD(comb); sensitive << a_q << hclk.neg(); // read mux; re-eval at negedge after memory write
    for (int i = 0; i < 64; i++) mem[i] = 0;         // init memory
  }
  void seq() {                                       // rising-edge behaviour
    hready_out.write(true); hresp.write(false);      // constant outputs
    if (!hresetn.read()) { a_q.write(0); w_q = v_q = false; return; } // reset
    if (hready_in.read()) {                          // bus ready
      if (v_q && w_q) mem[a_q.read().range(7, 2)] = hwdata.read(); // data phase of prev write
      v_q = hsel.read() && htrans.read()[1];         // address phase valid?
      w_q = hwrite.read();                           // direction
      a_q.write(haddr.read());                       // latch address
    }
  }
  void comb() { hrdata.write(mem[a_q.read().range(7, 2)]); } // hrdata = mem[a_q]
};

SC_MODULE(Top) {                                     // testbench
  sc_clock clk; sc_signal<bool> rstn, hsel, hwrite, hready_in, hready_out, hresp; // wires
  sc_signal<sc_uint<32> > haddr, hwdata, hrdata; sc_signal<sc_uint<2> > htrans; sc_signal<sc_uint<3> > hsize;
  AhbMemFlat dut;                                    // DUT
  SC_CTOR(Top) : clk("clk", 10, SC_NS), dut("dut") { // construct
    dut.hclk(clk); dut.hresetn(rstn); dut.hsel(hsel); dut.hwrite(hwrite); dut.hready_in(hready_in); // bind
    dut.haddr(haddr); dut.hwdata(hwdata); dut.htrans(htrans); dut.hsize(hsize);                     // bind
    dut.hrdata(hrdata); dut.hready_out(hready_out); dut.hresp(hresp);                               // bind
    SC_THREAD(drive); sensitive << clk.posedge_event(); dont_initialize(); // stimulus
  }
  void drive() {
    rstn = 0; hsel = 0; hwrite = 0; hready_in = 1; htrans = 0; hsize = 2; // init
    wait(); wait(); rstn = 1;                        // reset 2 cycles
    wait(); hsel = 1; htrans = 2; hwrite = 1; haddr = 0x10;  // A-phase write
    wait(); hwdata = 0xBEEF0001; hwrite = 0;         // D-phase write + A-phase read
    wait(); htrans = 0; hsel = 0;                    // idle
    wait(); std::cout << sc_time_stamp() << " AHB read = 0x" << std::hex << hrdata.read() << std::endl; // check
    sc_stop();
  }
};
int sc_main(int, char**) { Top t("t"); sc_start(); return 0; }
