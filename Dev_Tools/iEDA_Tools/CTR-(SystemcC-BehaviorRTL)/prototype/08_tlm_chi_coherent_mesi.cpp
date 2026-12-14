// 08_tlm_chi_coherent_mesi.cpp
// Coherent CHI-style system on TLM-2.0 (LT, b_transport), CHI on both sides of the home node:
//
//   RN-F0 --REQ-->                        --ReadNoSnp/WriteNoSnp--> SN-F (memory)
//   RN-F1 --REQ--> HN-F (directory / snoop filter, serialises per line)
//   RN-F0 <--SNP--                       (HN-F snoops RN-Fs via their SNP channel)
//   RN-F1 <--SNP--
//
// Cache line states (CHI): I, SC (shared clean), UC (unique clean), UD (unique dirty).
// Requests : ReadShared, ReadUnique, WriteBackFull, Evict
// Snoops   : SnpShared (downgrade to SC), SnpUnique (invalidate); snoopee returns data if it has it.
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <map>
#include <set>
#include <array>
#include <vector>
using namespace sc_core;

enum chi_op    { ReadShared, ReadUnique, WriteBackFull, Evict, SnpShared, SnpUnique, ReadNoSnp, WriteNoSnpFull };
enum chi_state { I, SC, UC, UD };
static const char* OP[]  = {"ReadShared","ReadUnique","WriteBackFull","Evict","SnpShared","SnpUnique","ReadNoSnp","WriteNoSnpFull"};
static const char* ST[]  = {"I","SC","UC","UD"};

struct chi_ext : tlm::tlm_extension<chi_ext> {
    chi_op op = ReadShared; uint16_t txn_id = 0, src_id = 0;
    chi_state final_state = I;               // requester's resulting state (in CompData)
    bool snp_has_data = false, snp_dirty = false;   // snoop response info (SnpRespData)
    tlm::tlm_extension_base* clone() const override { return new chi_ext(*this); }
    void copy_from(const tlm::tlm_extension_base& e) override { *this = static_cast<const chi_ext&>(e); }
};
typedef std::array<uint8_t, 64> Line64;
static uint64_t LINE(uint64_t a) { return a & ~63ULL; }

static tlm::tlm_generic_payload* mk(chi_op op, uint16_t src, uint16_t txn, uint64_t addr, uint8_t* buf, bool wr) {
    auto* tx = new tlm::tlm_generic_payload; auto* c = new chi_ext;
    c->op = op; c->src_id = src; c->txn_id = txn; tx->set_extension(c);
    tx->set_command(wr ? tlm::TLM_WRITE_COMMAND : tlm::TLM_READ_COMMAND);
    tx->set_address(addr); tx->set_data_ptr(buf); tx->set_data_length(64); tx->set_streaming_width(64);
    tx->set_byte_enable_ptr(nullptr); tx->set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
    return tx;
}

// ========================================================= SN-F
struct SN_F : sc_module {
    tlm_utils::simple_target_socket<SN_F> rx;
    std::map<uint64_t, Line64> mem;
    SC_CTOR(SN_F) : rx("rx") { rx.register_b_transport(this, &SN_F::bt); }
    void bt(tlm::tlm_generic_payload& tx, sc_time& d) {
        chi_ext* c; tx.get_extension(c); uint64_t l = LINE(tx.get_address());
        if (c->op == ReadNoSnp)  { std::memcpy(tx.get_data_ptr(), mem[l].data(), 64); d += sc_time(50, SC_NS); }
        else                     { std::memcpy(mem[l].data(), tx.get_data_ptr(), 64);  d += sc_time(60, SC_NS); }
        std::cout << "      SN-F : " << OP[c->op] << " 0x" << std::hex << l << std::dec << std::endl;
        tx.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

// ========================================================= HN-F
struct HN_F : sc_module {
    tlm_utils::simple_target_socket_tagged<HN_F>              *req[2];   // from RN-Fs
    tlm_utils::simple_initiator_socket_tagged<HN_F>           *snp[2];   // to RN-Fs
    tlm_utils::simple_initiator_socket<HN_F>                   sn;       // to SN-F
    struct Dir { std::set<int> sharers; int owner = -1; };
    std::map<uint64_t, Dir> dir;                                         // snoop filter / directory
    uint16_t txn = 0;

    SC_CTOR(HN_F) : sn("sn") {
        for (int i = 0; i < 2; ++i) {
            req[i] = new tlm_utils::simple_target_socket_tagged<HN_F>(("req" + std::to_string(i)).c_str());
            req[i]->register_b_transport(this, &HN_F::bt, i);
            snp[i] = new tlm_utils::simple_initiator_socket_tagged<HN_F>(("snp" + std::to_string(i)).c_str());
        }
    }
    void mem(bool wr, uint64_t l, uint8_t* buf, sc_time& d) {
        auto* t = mk(wr ? WriteNoSnpFull : ReadNoSnp, 99, txn++, l, buf, wr);
        sn->b_transport(*t, d); delete t;
    }
    // returns true if snoopee supplied data; dirty -> memory is updated (HN-F keeps memory up to date)
    bool snoop(int target, chi_op op, uint64_t l, uint8_t* buf, sc_time& d) {
        auto* t = mk(op, 99, txn++, l, buf, false);
        d += sc_time(5, SC_NS);
        std::cout << "    HN-F : " << OP[op] << " -> RN" << target << " 0x" << std::hex << l << std::dec << std::endl;
        (*snp[target])->b_transport(*t, d);
        chi_ext* c; t->get_extension(c);
        bool got = c->snp_has_data, dirty = c->snp_dirty; delete t;
        if (got && dirty) mem(true, l, buf, d);
        return got;
    }
    void bt(int rn, tlm::tlm_generic_payload& tx, sc_time& d) {
        chi_ext* c; tx.get_extension(c); uint64_t l = LINE(tx.get_address());
        Dir& e = dir[l]; d += sc_time(5, SC_NS);
        std::cout << "  HN-F : " << OP[c->op] << " from RN" << rn << " 0x" << std::hex << l << std::dec << std::endl;
        uint8_t* buf = tx.get_data_ptr();
        switch (c->op) {
        case ReadShared: {
            bool got = false;
            if (e.owner >= 0 && e.owner != rn) {
                int o = e.owner; got = snoop(o, SnpShared, l, buf, d);
                e.sharers.insert(o); e.owner = -1;
            }
            if (!got) mem(false, l, buf, d);
            if (e.owner < 0 && e.sharers.empty()) { e.owner = rn; c->final_state = UC; }
            else                                  { e.sharers.insert(rn); c->final_state = SC; }
            break; }
        case ReadUnique: {
            bool got = false;
            if (e.owner >= 0 && e.owner != rn) got = snoop(e.owner, SnpUnique, l, buf, d);
            for (int s : e.sharers) if (s != rn) snoop(s, SnpUnique, l, buf, d);
            if (!got) mem(false, l, buf, d);
            e.sharers.clear(); e.owner = rn; c->final_state = UC;
            break; }
        case WriteBackFull: mem(true, l, buf, d); if (e.owner == rn) e.owner = -1; e.sharers.erase(rn); break;
        case Evict:         if (e.owner == rn) e.owner = -1; e.sharers.erase(rn); break;
        default: tx.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE); return;
        }
        tx.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

// ========================================================= RN-F with a tiny fully-associative cache
struct RN_F : sc_module {
    tlm_utils::simple_initiator_socket<RN_F> req;   // REQ channel (TX)
    tlm_utils::simple_target_socket<RN_F>    snp;   // SNP channel (RX)
    int id; uint16_t txn = 0;
    struct CL { chi_state st = I; Line64 d{}; };
    std::map<uint64_t, CL> cache;

    RN_F(sc_module_name n, int id_) : sc_module(n), req("req"), snp("snp"), id(id_) {
        snp.register_b_transport(this, &RN_F::snoop_bt);
    }
    void snoop_bt(tlm::tlm_generic_payload& tx, sc_time& d) {
        chi_ext* c; tx.get_extension(c); uint64_t l = LINE(tx.get_address());
        auto it = cache.find(l);
        if (it == cache.end() || it->second.st == I) { c->snp_has_data = false; }
        else {
            CL& cl = it->second;
            c->snp_has_data = true; c->snp_dirty = (cl.st == UD);
            std::memcpy(tx.get_data_ptr(), cl.d.data(), 64);
            cl.st = (c->op == SnpShared) ? SC : I;
            std::cout << "      RN" << id << "  : " << OP[c->op] << " -> now " << ST[cl.st]
                      << (c->snp_dirty ? " (was dirty, data returned)" : "") << std::endl;
        }
        d += sc_time(10, SC_NS);
        tx.set_response_status(tlm::TLM_OK_RESPONSE);
    }
    chi_state send(chi_op op, uint64_t l, uint8_t* buf) {
        auto* t = mk(op, id, txn++, l, buf, op == WriteBackFull);
        sc_time d = SC_ZERO_TIME;
        req->b_transport(*t, d); wait(d);
        chi_ext* c; t->get_extension(c); chi_state s = c->final_state; delete t; return s;
    }
    uint32_t load(uint64_t a) {
        uint64_t l = LINE(a); CL& cl = cache[l];
        if (cl.st == I) { cl.st = send(ReadShared, l, cl.d.data()); }
        std::cout << std::setw(6) << sc_time_stamp() << "  RN" << id << " LOAD  0x" << std::hex << a
                  << " = 0x" << *(uint32_t*)cl.d.data() << std::dec << "  [" << ST[cl.st] << "]" << std::endl;
        return *(uint32_t*)cl.d.data();
    }
    void store(uint64_t a, uint32_t v) {
        uint64_t l = LINE(a); CL& cl = cache[l];
        if (cl.st == I || cl.st == SC) cl.st = send(ReadUnique, l, cl.d.data());   // gain unique ownership
        *(uint32_t*)cl.d.data() = v; cl.st = UD;
        std::cout << std::setw(6) << sc_time_stamp() << "  RN" << id << " STORE 0x" << std::hex << a
                  << " = 0x" << v << std::dec << "  [" << ST[cl.st] << "]" << std::endl;
    }
    void evict(uint64_t a) {
        uint64_t l = LINE(a); CL& cl = cache[l];
        if (cl.st == UD) send(WriteBackFull, l, cl.d.data());
        else if (cl.st != I) { uint8_t dummy[64]; send(Evict, l, dummy); }
        std::cout << std::setw(6) << sc_time_stamp() << "  RN" << id << " EVICT 0x" << std::hex << a << std::dec
                  << "  [" << ST[cl.st] << " -> I]" << std::endl;
        cl.st = I;
    }
};

// ========================================================= Test driver
struct Tb : sc_module {
    RN_F *rn0, *rn1;
    SC_CTOR(Tb) { SC_THREAD(run); }
    void run() {
        const uint64_t A = 0x4000;
        rn0->store(A, 0x11);          // I -> UC -> UD at RN0
        wait(10, SC_NS);
        uint32_t v = rn1->load(A);    // snoop RN0 (SnpShared): RN0 UD->SC, RN1 SC, memory updated
        sc_assert(v == 0x11);
        wait(10, SC_NS);
        rn1->store(A, 0x22);          // RN1 SC -> ReadUnique: RN0 invalidated, RN1 UD
        wait(10, SC_NS);
        v = rn0->load(A);             // RN0 miss: snoop RN1 (UD->SC), RN0 SC
        sc_assert(v == 0x22);
        wait(10, SC_NS);
        rn0->evict(A); rn1->evict(A);
        std::cout << "Coherence test PASS" << std::endl;
        sc_stop();
    }
};

int sc_main(int, char*[]) {
    RN_F rn0("rn0", 0), rn1("rn1", 1); HN_F hn("hn"); SN_F sn("sn"); Tb tb("tb");
    tb.rn0 = &rn0; tb.rn1 = &rn1;
    rn0.req.bind(*hn.req[0]);  rn1.req.bind(*hn.req[1]);
    hn.snp[0]->bind(rn0.snp);  hn.snp[1]->bind(rn1.snp);
    hn.sn.bind(sn.rx);
    sc_start();
    return 0;
}
