// 03_flat_valid_ready_pipeline.cpp
// Flat RTL-style model: source -> 1-entry register stage -> sink, valid/ready handshake.
#include <systemc.h>

SC_MODULE(Source) {
    sc_in<bool> clk, rst_n;
    sc_out<bool> valid;  sc_in<bool> ready;  sc_out<sc_uint<8>> data;
    sc_uint<8> next;
    void run() {
        if (!rst_n.read()) { valid = false; data = 0; next = 1; return; }
        if (valid.read() && ready.read()) next = next + 1;   // accepted last cycle
        valid = true; data = (valid.read() && !ready.read()) ? data.read() : next;
    }
    SC_CTOR(Source) { SC_METHOD(run); sensitive << clk.pos(); }
};

SC_MODULE(RegStage) {            // pipeline register with back-pressure
    sc_in<bool> clk, rst_n;
    sc_in<bool> in_valid;  sc_out<bool> in_ready;  sc_in<sc_uint<8>> in_data;
    sc_out<bool> out_valid; sc_in<bool> out_ready; sc_out<sc_uint<8>> out_data;
    bool full; sc_uint<8> buf;
    void comb() { in_ready = !full || out_ready.read(); }
    void seq() {
        if (!rst_n.read()) { full = false; out_valid = false; return; }
        if (full && out_ready.read()) full = false;
        if (in_valid.read() && (!full || out_ready.read())) { full = true; buf = in_data.read(); }
        out_valid = full; out_data = buf;
    }
    SC_CTOR(RegStage) : full(false), buf(0) {
        SC_METHOD(comb); sensitive << out_ready;
        SC_METHOD(seq);  sensitive << clk.pos();
    }
};

SC_MODULE(Sink) {
    sc_in<bool> clk, rst_n;  sc_in<bool> valid;  sc_out<bool> ready;  sc_in<sc_uint<8>> data;
    int cyc;
    void run() {
        if (!rst_n.read()) { ready = false; cyc = 0; return; }
        ++cyc;
        if (valid.read() && ready.read())
            std::cout << sc_time_stamp() << "  sink got " << data.read() << std::endl;
        ready = (cyc % 3) != 0;                 // stall every third cycle
    }
    SC_CTOR(Sink) : cyc(0) { SC_METHOD(run); sensitive << clk.pos(); }
};

int sc_main(int, char*[]) {
    sc_clock clk("clk", 10, SC_NS);
    sc_signal<bool> rst_n, v0, r0, v1, r1;
    sc_signal<sc_uint<8>> d0, d1;
    Source s("s"); RegStage r("r"); Sink k("k");
    s.clk(clk); s.rst_n(rst_n); s.valid(v0); s.ready(r0); s.data(d0);
    r.clk(clk); r.rst_n(rst_n); r.in_valid(v0); r.in_ready(r0); r.in_data(d0);
    r.out_valid(v1); r.out_ready(r1); r.out_data(d1);
    k.clk(clk); k.rst_n(rst_n); k.valid(v1); k.ready(r1); k.data(d1);
    rst_n = 0; sc_start(25, SC_NS); rst_n = 1; sc_start(200, SC_NS);
    return 0;
}
