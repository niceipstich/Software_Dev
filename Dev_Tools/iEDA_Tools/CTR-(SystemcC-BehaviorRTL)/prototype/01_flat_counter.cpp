// 01_flat_counter.cpp
// Simplest flat (signal-level) SystemC model: clocked 4-bit counter + testbench.
#include <systemc.h>

SC_MODULE(Counter) {
    sc_in<bool>          clk;
    sc_in<bool>          rst_n;
    sc_in<bool>          enable;
    sc_out<sc_uint<4>>   count;

    void tick() {
        if (!rst_n.read())          count.write(0);
        else if (enable.read())     count.write(count.read() + 1);
    }

    SC_CTOR(Counter) {
        SC_METHOD(tick);
        sensitive << clk.pos();
        dont_initialize();
    }
};

SC_MODULE(Tb) {
    sc_in<bool>          clk;
    sc_out<bool>         rst_n, enable;
    sc_in<sc_uint<4>>    count;

    void stim() {
        rst_n.write(0); enable.write(0);
        wait(3);  rst_n.write(1);
        wait(2);  enable.write(1);
        wait(20); enable.write(0);
        wait(3);
        sc_stop();
    }
    void mon() {
        std::cout << sc_time_stamp() << "  count=" << count.read() << std::endl;
    }
    SC_CTOR(Tb) {
        SC_THREAD(stim);  sensitive << clk.pos();
        SC_METHOD(mon);   sensitive << count; dont_initialize();
    }
};

int sc_main(int, char*[]) {
    sc_clock clk("clk", 10, SC_NS);
    sc_signal<bool> rst_n, enable;
    sc_signal<sc_uint<4>> count;

    Counter dut("dut");  dut.clk(clk); dut.rst_n(rst_n); dut.enable(enable); dut.count(count);
    Tb      tb("tb");    tb.clk(clk);  tb.rst_n(rst_n);  tb.enable(enable);  tb.count(count);

    sc_start();
    return 0;
}
