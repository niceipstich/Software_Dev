// 04_tlm_lt_basic.cpp
// TLM-2.0 Loosely-Timed (LT): initiator -> memory using b_transport, temporal decoupling, DMI.
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <tlm_utils/tlm_quantumkeeper.h>
#include <iostream>
#include <iomanip>
#include <cstring>
using namespace sc_core;

struct Memory : sc_module {
    tlm_utils::simple_target_socket<Memory> socket;
    static const unsigned SIZE = 1024;
    unsigned char mem[SIZE];
    sc_time rd_lat{20, SC_NS}, wr_lat{30, SC_NS};

    SC_CTOR(Memory) : socket("socket") {
        std::memset(mem, 0, SIZE);
        socket.register_b_transport(this, &Memory::b_transport);
        socket.register_get_direct_mem_ptr(this, &Memory::get_dmi);
        socket.register_transport_dbg(this, &Memory::dbg);
    }
    void b_transport(tlm::tlm_generic_payload& tx, sc_time& delay) {
        uint64_t a = tx.get_address(); unsigned len = tx.get_data_length();
        if (a + len > SIZE) { tx.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE); return; }
        if (tx.is_read())       { std::memcpy(tx.get_data_ptr(), mem + a, len); delay += rd_lat; }
        else if (tx.is_write()) { std::memcpy(mem + a, tx.get_data_ptr(), len); delay += wr_lat; }
        tx.set_dmi_allowed(true);
        tx.set_response_status(tlm::TLM_OK_RESPONSE);
    }
    bool get_dmi(tlm::tlm_generic_payload&, tlm::tlm_dmi& dmi) {
        dmi.allow_read_write();
        dmi.set_dmi_ptr(mem); dmi.set_start_address(0); dmi.set_end_address(SIZE - 1);
        dmi.set_read_latency(rd_lat); dmi.set_write_latency(wr_lat);
        return true;
    }
    unsigned dbg(tlm::tlm_generic_payload& tx) {      // debug access: no time
        uint64_t a = tx.get_address(); unsigned len = tx.get_data_length();
        if (a + len > SIZE) return 0;
        if (tx.is_read()) std::memcpy(tx.get_data_ptr(), mem + a, len);
        else              std::memcpy(mem + a, tx.get_data_ptr(), len);
        return len;
    }
};

struct Initiator : sc_module {
    tlm_utils::simple_initiator_socket<Initiator> socket;
    tlm_utils::tlm_quantumkeeper qk;

    SC_CTOR(Initiator) : socket("socket") { SC_THREAD(run); }

    void access(tlm::tlm_command cmd, uint64_t addr, uint32_t& data) {
        tlm::tlm_generic_payload tx;
        sc_time delay = qk.get_local_time();
        tx.set_command(cmd); tx.set_address(addr);
        tx.set_data_ptr(reinterpret_cast<unsigned char*>(&data)); tx.set_data_length(4);
        tx.set_streaming_width(4); tx.set_byte_enable_ptr(nullptr);
        tx.set_dmi_allowed(false); tx.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
        socket->b_transport(tx, delay);
        if (tx.is_response_error()) SC_REPORT_ERROR("init", tx.get_response_string().c_str());
        qk.set(delay);                                   // keep the un-synchronised time
        if (qk.need_sync()) qk.sync();
        std::cout << std::setw(8) << (sc_time_stamp() + qk.get_local_time()) << "  "
                  << (cmd == tlm::TLM_WRITE_COMMAND ? "WR " : "RD ") << "@0x" << std::hex << addr
                  << " data=0x" << data << std::dec << std::endl;
    }
    void run() {
        qk.reset();
        for (uint32_t i = 0; i < 4; ++i) { uint32_t d = 0xA0 + i; access(tlm::TLM_WRITE_COMMAND, i * 4, d); }
        for (uint32_t i = 0; i < 4; ++i) { uint32_t d = 0;        access(tlm::TLM_READ_COMMAND,  i * 4, d); }
        qk.sync();
    }
};

int sc_main(int, char*[]) {
    tlm_utils::tlm_quantumkeeper::set_global_quantum(sc_time(1, SC_US));
    Initiator init("init"); Memory mem("mem");
    init.socket.bind(mem.socket);
    sc_start();
    std::cout << "Finished at " << sc_time_stamp() << std::endl;
    return 0;
}
