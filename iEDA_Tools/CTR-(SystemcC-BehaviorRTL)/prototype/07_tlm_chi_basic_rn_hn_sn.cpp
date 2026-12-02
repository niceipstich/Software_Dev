// 07_tlm_chi_basic_rn_hn_sn.cpp
// Simplified AMBA-CHI on TLM-2.0 (LT, b_transport). CHI is modelled on BOTH sides of the interconnect:
//   RN-F (requester)  --CHI-->  HN-F (home, non-coherent pass-through)  --CHI-->  SN-F (memory subordinate)
// A chi_ext extension carries the CHI flit fields (opcode, TxnID, SrcID, TgtID, resp, size).
// Transaction conversion at HN: ReadOnce -> ReadNoSnp, WriteUniquePtl/Full -> WriteNoSnp.
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <map>
using namespace sc_core;

enum chi_req_op { ReadOnce, ReadNoSnp, WriteUniqueFull, WriteNoSnpFull };
enum chi_rsp_op { CompData, Comp, CompDBIDResp_then_Data };
enum chi_resp   { RESP_OK, RESP_ERR };

static const char* op_name(chi_req_op o) {
    static const char* n[] = {"ReadOnce", "ReadNoSnp", "WriteUniqueFull", "WriteNoSnpFull"}; return n[o];
}

struct chi_ext : tlm::tlm_extension<chi_ext> {
    chi_req_op opcode = ReadNoSnp;
    uint16_t   txn_id = 0, src_id = 0, tgt_id = 0;
    uint8_t    size_log2 = 6;                  // 64-byte cacheline
    chi_resp   resp = RESP_OK;
    tlm::tlm_extension_base* clone() const override { return new chi_ext(*this); }
    void copy_from(const tlm::tlm_extension_base& e) override { *this = static_cast<const chi_ext&>(e); }
};

// ------------------------------------------------------------------ SN-F (memory)
struct SN_F : sc_module {
    tlm_utils::simple_target_socket<SN_F> rxreq;
    std::map<uint64_t, std::array<uint8_t, 64>> mem;
    SC_CTOR(SN_F) : rxreq("rxreq") { rxreq.register_b_transport(this, &SN_F::b_transport); }
    void b_transport(tlm::tlm_generic_payload& tx, sc_time& d) {
        chi_ext* c; tx.get_extension(c);
        uint64_t line = tx.get_address() & ~63ULL;
        std::cout << std::setw(7) << sc_time_stamp() + d << "  SN-F: " << op_name(c->opcode)
                  << " addr=0x" << std::hex << tx.get_address() << std::dec
                  << " TxnID=" << c->txn_id << " Src=" << c->src_id << std::endl;
        if (c->opcode == ReadNoSnp)            { std::memcpy(tx.get_data_ptr(), mem[line].data(), 64); d += sc_time(50, SC_NS); }
        else if (c->opcode == WriteNoSnpFull)  { std::memcpy(mem[line].data(), tx.get_data_ptr(), 64);  d += sc_time(60, SC_NS); }
        else { c->resp = RESP_ERR; tx.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE); return; }
        c->resp = RESP_OK; tx.set_response_status(tlm::TLM_OK_RESPONSE);
    }
};

// ------------------------------------------------------------------ HN-F (home, non-coherent)
struct HN_F : sc_module {
    tlm_utils::simple_target_socket<HN_F>    rxreq;       // from RN
    tlm_utils::simple_initiator_socket<HN_F> txreq;       // to SN
    uint16_t my_id = 10, sn_id = 20, next_txn = 0;
    SC_CTOR(HN_F) : rxreq("rxreq"), txreq("txreq") { rxreq.register_b_transport(this, &HN_F::b_transport); }
    void b_transport(tlm::tlm_generic_payload& tx, sc_time& d) {
        chi_ext* in; tx.get_extension(in);
        std::cout << std::setw(7) << sc_time_stamp() + d << "  HN-F: " << op_name(in->opcode)
                  << " from RN" << in->src_id << " TxnID=" << in->txn_id << std::endl;
        d += sc_time(5, SC_NS);                                    // pipeline latency
        // Build the downstream (SN-side) CHI request; HN allocates its own TxnID
        tlm::tlm_generic_payload down; chi_ext* out = new chi_ext;
        out->opcode = (in->opcode == ReadOnce) ? ReadNoSnp : WriteNoSnpFull;
        out->txn_id = next_txn++; out->src_id = my_id; out->tgt_id = sn_id;
        down.set_extension(out);
        down.set_command(tx.get_command()); down.set_address(tx.get_address());
        down.set_data_ptr(tx.get_data_ptr()); down.set_data_length(64);
        down.set_streaming_width(64); down.set_byte_enable_ptr(nullptr);
        txreq->b_transport(down, d);
        in->resp = out->resp;
        tx.set_response_status(down.get_response_status());
    }
};

// ------------------------------------------------------------------ RN-F (requester)
struct RN_F : sc_module {
    tlm_utils::simple_initiator_socket<RN_F> txreq;
    uint16_t id; uint16_t txn = 0;
    RN_F(sc_module_name n, uint16_t id_) : sc_module(n), txreq("txreq"), id(id_) { SC_HAS_PROCESS(RN_F); SC_THREAD(run); }
    void issue(chi_req_op op, uint64_t addr, uint8_t* buf) {
        tlm::tlm_generic_payload tx; chi_ext* c = new chi_ext;
        c->opcode = op; c->txn_id = txn++; c->src_id = id; c->tgt_id = 10;
        tx.set_extension(c);
        tx.set_command(op == ReadOnce ? tlm::TLM_READ_COMMAND : tlm::TLM_WRITE_COMMAND);
        tx.set_address(addr); tx.set_data_ptr(buf); tx.set_data_length(64);
        tx.set_streaming_width(64); tx.set_byte_enable_ptr(nullptr);
        sc_time d = SC_ZERO_TIME;
        std::cout << std::setw(7) << sc_time_stamp() << "  RN-F" << id << ": " << op_name(op)
                  << " addr=0x" << std::hex << addr << std::dec << " TxnID=" << c->txn_id << std::endl;
        txreq->b_transport(tx, d);
        wait(d);
        std::cout << std::setw(7) << sc_time_stamp() << "  RN-F" << id << ": "
                  << (op == ReadOnce ? "CompData" : "Comp") << " TxnID=" << c->txn_id
                  << (c->resp == RESP_OK ? " OK" : " ERR") << std::endl;
    }
    void run() {
        uint8_t line[64];
        for (int i = 0; i < 64; ++i) line[i] = i;
        issue(WriteUniqueFull, 0x1000, line);
        std::memset(line, 0, 64);
        issue(ReadOnce, 0x1000, line);
        bool ok = true; for (int i = 0; i < 64; ++i) ok &= (line[i] == i);
        std::cout << "Data check: " << (ok ? "PASS" : "FAIL") << std::endl;
        issue(WriteNoSnpFull, 0x2000, line);      // RN forwards a NoSnp write; HN-F treats it like any write
    }
};

int sc_main(int, char*[]) {
    RN_F rn("rn", 1); HN_F hn("hn"); SN_F sn("sn");
    rn.txreq.bind(hn.rxreq);
    hn.txreq.bind(sn.rxreq);
    sc_start();
    return 0;
}
