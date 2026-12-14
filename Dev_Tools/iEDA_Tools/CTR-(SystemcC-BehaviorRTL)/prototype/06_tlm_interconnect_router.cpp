// 06_tlm_interconnect_router.cpp
// TLM-2.0 LT with an N x M address-decoding interconnect, a custom generic-payload extension
// (master ID) and bus-error handling. 2 initiators -> Router -> RAM + register block.
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <tlm_utils/passthrough_target_socket.h>
#include <iostream>
#include <vector>
#include <cstring>
using namespace sc_core;

// ---- custom extension: who issued the transaction ----
struct MasterIdExt : tlm::tlm_extension<MasterIdExt> {
    int id = -1;
    tlm::tlm_extension_base* clone() const override { return new MasterIdExt(*this); }
    void copy_from(const tlm::tlm_extension_base& e) override { id = static_cast<const MasterIdExt&>(e).id; }
};

struct Router : sc_module {
    struct Region { uint64_t base, size; };
    std::vector<Region> map;
    tlm_utils::passthrough_target_socket_tagged<Router> *tsock[2];
    tlm_utils::simple_initiator_socket_tagged<Router>   *isock[2];

    SC_CTOR(Router) {
        map = { {0x0000, 0x1000}, {0x1000, 0x100} };
        for (int i = 0; i < 2; ++i) {
            tsock[i] = new tlm_utils::passthrough_target_socket_tagged<Router>(("t" + std::to_string(i)).c_str());
            tsock[i]->register_b_transport(this, &Router::b_transport, i);
            isock[i] = new tlm_utils::simple_initiator_socket_tagged<Router>(("i" + std::to_string(i)).c_str());
        }
    }
    void b_transport(int port, tlm::tlm_generic_payload& tx, sc_time& d) {
        uint64_t a = tx.get_address();
        for (unsigned t = 0; t < map.size(); ++t) {
            if (a >= map[t].base && a < map[t].base + map[t].size) {
                tx.set_address(a - map[t].base);
                d += sc_time(2, SC_NS);                      // routing delay
                (*isock[t])->b_transport(tx, d);
                tx.set_address(a);                           // restore for the master
                return;
            }
        }
        std::cout << sc_time_stamp() << "  Router: DECODE ERROR @0x" << std::hex << a << std::dec << std::endl;
        tx.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
    }
};

struct Ram : sc_module {
    tlm_utils::simple_target_socket<Ram> socket;
    unsigned char mem[0x1000];
    SC_CTOR(Ram) : socket("socket") { std::memset(mem, 0, sizeof mem);
        socket.register_b_transport(this, &Ram::b_transport); }
    void b_transport(tlm::tlm_generic_payload& tx, sc_time& d) {
        MasterIdExt* m; tx.get_extension(m);
        std::cout << sc_time_stamp() + d << "  RAM : " << (tx.is_write() ? "WR" : "RD")
                  << " off=0x" << std::hex << tx.get_address() << std::dec
                  << " from master " << (m ? m->id : -1) << std::endl;
        if (tx.is_write()) std::memcpy(mem + tx.get_address(), tx.get_data_ptr(), tx.get_data_length());
        else               std::memcpy(tx.get_data_ptr(), mem + tx.get_address(), tx.get_data_length());
        d += sc_time(10, SC_NS);
        tx.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

struct RegBlock : sc_module {                       // register 0: scratch, register 4: read-only ID
    tlm_utils::simple_target_socket<RegBlock> socket;
    uint32_t scratch = 0;
    SC_CTOR(RegBlock) : socket("socket") { socket.register_b_transport(this, &RegBlock::b_transport); }
    void b_transport(tlm::tlm_generic_payload& tx, sc_time& d) {
        uint32_t* p = reinterpret_cast<uint32_t*>(tx.get_data_ptr());
        d += sc_time(5, SC_NS);
        switch (tx.get_address()) {
            case 0: if (tx.is_write()) scratch = *p; else *p = scratch; break;
            case 4: if (tx.is_read()) *p = 0xC0FFEE; else { tx.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE); return; } break;
            default: tx.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE); return;
        }
        tx.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

struct Master : sc_module {
    tlm_utils::simple_initiator_socket<Master> socket;
    int id; uint64_t base;
    Master(sc_module_name n, int id_, uint64_t base_) : sc_module(n), socket("socket"), id(id_), base(base_) { SC_HAS_PROCESS(Master); SC_THREAD(run); }
    void xfer(tlm::tlm_command c, uint64_t a, uint32_t& v) {
        tlm::tlm_generic_payload tx; MasterIdExt* e = new MasterIdExt; e->id = id;
        tx.set_extension(e);                              // freed by tx destructor
        sc_time d = SC_ZERO_TIME;
        tx.set_command(c); tx.set_address(a); tx.set_data_ptr((unsigned char*)&v); tx.set_data_length(4);
        tx.set_streaming_width(4); tx.set_byte_enable_ptr(nullptr);
        socket->b_transport(tx, d);
        wait(d);
        std::cout << sc_time_stamp() << "  M" << id << "  : " << (c == tlm::TLM_WRITE_COMMAND ? "WR" : "RD")
                  << " @0x" << std::hex << a << " v=0x" << v << std::dec << " -> " << tx.get_response_string() << std::endl;
    }
    void run() {
        wait(id * 7, SC_NS);
        uint32_t v = 0x1000 * (id + 1);
        xfer(tlm::TLM_WRITE_COMMAND, base, v);  v = 0; xfer(tlm::TLM_READ_COMMAND, base, v);
        if (id == 0) {
            v = 0; xfer(tlm::TLM_READ_COMMAND, 0x1004, v);        // reg block ID
            v = 1; xfer(tlm::TLM_WRITE_COMMAND, 0x1004, v);       // write to RO -> command error
            v = 1; xfer(tlm::TLM_READ_COMMAND, 0x9000, v);        // unmapped -> decode error
        }
    }
};

int sc_main(int, char*[]) {
    Master m0("m0", 0, 0x0100), m1("m1", 1, 0x0200);
    Router r("r"); Ram ram("ram"); RegBlock regs("regs");
    m0.socket.bind(*r.tsock[0]);  m1.socket.bind(*r.tsock[1]);
    r.isock[0]->bind(ram.socket); r.isock[1]->bind(regs.socket);
    sc_start();
    return 0;
}
