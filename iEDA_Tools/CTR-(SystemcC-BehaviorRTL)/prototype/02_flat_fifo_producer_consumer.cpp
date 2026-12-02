// 02_flat_fifo_producer_consumer.cpp
// Flat SystemC with SC_THREADs communicating through an sc_fifo (channel-level, untimed/loosely timed).
#include <systemc.h>

SC_MODULE(Producer) {
    sc_fifo_out<int> out;
    void run() {
        for (int i = 0; i < 8; ++i) {
            wait(10, SC_NS);
            std::cout << sc_time_stamp() << "  [P] push " << i << std::endl;
            out.write(i);                       // blocks when FIFO is full
        }
    }
    SC_CTOR(Producer) { SC_THREAD(run); }
};

SC_MODULE(Consumer) {
    sc_fifo_in<int> in;
    void run() {
        while (true) {
            int v = in.read();                  // blocks when FIFO is empty
            std::cout << sc_time_stamp() << "  [C] pop  " << v << std::endl;
            wait(25, SC_NS);                    // slower than producer -> back-pressure
        }
    }
    SC_CTOR(Consumer) { SC_THREAD(run); }
};

int sc_main(int, char*[]) {
    sc_fifo<int> fifo(2);
    Producer p("p");  Consumer c("c");
    p.out(fifo);      c.in(fifo);
    sc_start(300, SC_NS);
    return 0;
}
