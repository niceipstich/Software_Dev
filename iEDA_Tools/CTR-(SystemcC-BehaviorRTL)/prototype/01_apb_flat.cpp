// ===== EX1: APB register slave - flat (pin-level, RTL-style) SystemC =====
#include <systemc>                                   // SystemC kernel
using namespace sc_core; using sc_dt::sc_uint;       // names used below

SC_MODULE(ApbSlaveFlat) {                            // RTL module
  sc_in<bool> pclk, presetn, psel, penable, pwrite;  // control pins
  sc_in<sc_uint<32> > paddr, pwdata;                 // address / write data pins
  sc_out<sc_uint<32> > prdata;                       // read data pin
  sc_out<bool> pready, pslverr;                      // handshake / error pins
  sc_uint<32> regs[4];                               // register file (internal state)
  SC_CTOR(ApbSlaveFlat) {                            // constructor
    SC_METHOD(seq); sensitive << pclk.pos() << presetn.neg(); /* async reset: also wake on reset falling edge */         // clocked process on rising edge
  }
  void seq() {                                       // behaviour per clock
    pready.write(true); pslverr.write(false);        // constant outputs
    if (!presetn.read()) {                           // reset branch (process also wakes on reset negedge = async reset)
      for (int i = 0; i < 4; i++) regs[i] = 0;       // clear registers
      prdata.write(0);                               // clear prdata
      return;                                        // nothing else in reset
    }
    unsigned idx = paddr.read().range(3, 2);         // PADDR[3:2]
    if (psel.read() && !penable.read()) prdata.write(regs[idx]); // setup: latch read data
    if (psel.read() && penable.read() && pwrite.read()) regs[idx] = pwdata.read(); // access: write
  }
};

SC_MODULE(Top) {                                     // testbench + DUT wrapper
  sc_clock clk;                                      // 10 ns clock
  sc_signal<bool> rstn, psel, penable, pwrite, pready, pslverr; // wires
  sc_signal<sc_uint<32> > paddr, pwdata, prdata;     // bus wires
  ApbSlaveFlat dut;                                  // device under test
  SC_CTOR(Top) : clk("clk", 10, SC_NS), dut("dut") { // construct
    dut.pclk(clk); dut.presetn(rstn); dut.psel(psel); dut.penable(penable); // bind control
    dut.pwrite(pwrite); dut.paddr(paddr); dut.pwdata(pwdata);               // bind bus in
    dut.prdata(prdata); dut.pready(pready); dut.pslverr(pslverr);           // bind outputs
    SC_THREAD(drive); sensitive << clk.posedge_event(); dont_initialize();  // stimulus thread
  }
  void drive() {                                     // stimulus
    rstn = 0; psel = 0; penable = 0; pwrite = 0;     // initial values, reset asserted
    wait(); wait(); rstn = 1;                        // hold reset 2 cycles
    wait(); psel = 1; pwrite = 1; paddr = 4; pwdata = 0xCAFEF00D; // write setup
    wait(); penable = 1;                             // write access
    wait(); penable = 0; pwrite = 0;                 // read setup
    wait(); penable = 1;                             // read access
    wait(); std::cout << sc_time_stamp() << " APB read = 0x" << std::hex << prdata.read() << std::endl; // check
    psel = 0; penable = 0; sc_stop();                // finish
  }
};

int sc_main(int, char**) { Top t("t"); sc_start(); return 0; } // build and run
