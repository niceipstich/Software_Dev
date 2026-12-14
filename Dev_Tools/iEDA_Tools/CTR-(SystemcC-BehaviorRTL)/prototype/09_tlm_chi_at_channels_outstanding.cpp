// 09_tlm_chi_at_channels_outstanding.cpp
// Most detailed example: Approximately-Timed CHI-style flow over TLM-2.0 nb_transport with
// EXTENDED PHASES for the CHI channels, multiple outstanding transactions, credits, and out-of-order
// completion.  CHI on both sides of a transparent interconnect (ICN):
//
//   RN-F  <==CHI==>  ICN  <==CHI==>  SN-F
//
//   Read  : REQ(ReadNoSnp) ->        <- DAT(CompData)  -> RSP(CompAck)
//   Write : REQ(WriteNoSnpFull) ->   <- RSP(CompDBIDResp) -> DAT(NCBWrData)
//
// Phases (one tlm_generic_payload == one CHI transaction, identified by TxnID in chi_ext):
//   CHI_REQ_TX / CHI_DAT_TX / CHI_RSP_TX  : RN -> SN  (nb_transport_fw)
//   CHI_RSP_RX / CHI_DAT_RX               : SN -> RN  (nb_transport_bw)
// Payloads are ref-counted through a memory manager because RN and SN both outlive the call chain.
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <tlm_utils/peq_with_cb_and_phase.h>
#include <iostream>
#include <sstream>
#include <iomanip>
#include <cstring>
#include <map>
#include <array>
using namespace sc_core;
using namespace tlm;

DECLARE_EXTENDED_PHASE(CHI_REQ_TX);
DECLARE_EXTENDED_PHASE(CHI_DAT_TX);
DECLARE_EXTENDED_PHASE(CHI_RSP_TX);
DECLARE_EXTENDED_PHASE(CHI_RSP_RX);
DECLARE_EXTENDED_PHASE(CHI_DAT_RX);
DECLARE_EXTENDED_PHASE(SN_RD_READY);     // SN-F internal: bank access finished

enum chi_op { ReadNoSnp, WriteNoSnpFull };
struct chi_ext : tlm_extension<chi_ext> {
    chi_op op = ReadNoSnp; uint16_t txn_id = 0, src_id = 0, tgt_id = 0;
    std::array<uint8_t, 64> buf{};
    tlm_extension_base* clone() const override { return new chi_ext(*this); }
    void copy_from(const tlm_extension_base& e) override { *this = static_cast<const chi_ext&>(e); }
};

struct Mgr : tlm_mm_interface {                         // payload memory manager (heap, free on last release)
    void free(tlm_generic_payload* t) override { delete t; }
};
static Mgr g_mgr;

static std::string T() { std::ostringstream o; o << std::setw(7) << sc_time_stamp(); return o.str(); }

// =============================================================== SN-F (memory controller, CHI target)
struct SN_F : sc_module {
    tlm_utils::simple_target_socket<SN_F> socket;
    tlm_utils::peq_with_cb_and_phase<SN_F> peq;
    std::map<uint64_t, std::array<uint8_t, 64>> mem;

    SC_CTOR(SN_F) : socket("socket"), peq(this, &SN_F::cb) {
        socket.register_nb_transport_fw(this, &SN_F::nb_fw);
    }
    tlm_sync_enum nb_fw(tlm_generic_payload& tx, tlm_phase& ph, sc_time& d) { peq.notify(tx, ph, d); return TLM_ACCEPTED; }

    static sc_time read_latency(uint64_t a) { return sc_time(20 + 30 * (3 - ((a >> 6) & 3)), SC_NS); } // bank dependent -> OoO
    void cb(tlm_generic_payload& tx, const tlm_phase& ph) {
        chi_ext* c; tx.get_extension(c); uint64_t l = tx.get_address() & ~63ULL;
        if (ph == CHI_REQ_TX) {
            tx.acquire();                                   // SN holds the transaction until it is finished
            if (c->op == ReadNoSnp) {
                std::cout << T() << "  SN-F: REQ ReadNoSnp      TxnID=" << c->txn_id << " 0x" << std::hex << l << std::dec << std::endl;
                peq.notify(tx, SN_RD_READY, read_latency(l));   // model the bank access time internally
            } else {
                std::cout << T() << "  SN-F: REQ WriteNoSnpFull TxnID=" << c->txn_id << " 0x" << std::hex << l << std::dec << std::endl;
                tlm_phase p = CHI_RSP_RX; sc_time d(10, SC_NS);
                socket->nb_transport_bw(tx, p, d);          // CompDBIDResp (data buffer ready)
            }
        } else if (ph == SN_RD_READY) {                     // read memory *now*, then return CompData
            std::memcpy(c->buf.data(), mem[l].data(), 64);
            tlm_phase p = CHI_DAT_RX; sc_time d = SC_ZERO_TIME;
            socket->nb_transport_bw(tx, p, d);
        } else if (ph == CHI_DAT_TX) {                      // NCBWrData
            std::memcpy(mem[l].data(), c->buf.data(), 64);
            std::cout << T() << "  SN-F: DAT NCBWrData      TxnID=" << c->txn_id << " (stored)" << std::endl;
            tx.release();
        } else if (ph == CHI_RSP_TX) {                      // CompAck
            std::cout << T() << "  SN-F: RSP CompAck        TxnID=" << c->txn_id << std::endl;
            tx.release();
        }
    }
};

// =============================================================== ICN (transparent CHI crossbar, fixed latency)
struct ICN : sc_module {
    tlm_utils::simple_target_socket<ICN>    rn_side;
    tlm_utils::simple_initiator_socket<ICN> sn_side;
    sc_time lat{3, SC_NS};
    SC_CTOR(ICN) : rn_side("rn_side"), sn_side("sn_side") {
        rn_side.register_nb_transport_fw(this, &ICN::fw);
        sn_side.register_nb_transport_bw(this, &ICN::bw);
    }
    tlm_sync_enum fw(tlm_generic_payload& tx, tlm_phase& ph, sc_time& d) { sc_time t = d + lat; return sn_side->nb_transport_fw(tx, ph, t); }
    tlm_sync_enum bw(tlm_generic_payload& tx, tlm_phase& ph, sc_time& d) { sc_time t = d + lat; return rn_side->nb_transport_bw(tx, ph, t); }
};

// =============================================================== RN-F (requester, N outstanding)
struct RN_F : sc_module {
    tlm_utils::simple_initiator_socket<RN_F> socket;
    tlm_utils::peq_with_cb_and_phase<RN_F>   peq;
    static const int MAX_OUTSTANDING = 4, N_TXN = 8;
    int outstanding = 0, completed = 0; sc_event credit_ev;
    int next_txn = 0;

    SC_CTOR(RN_F) : socket("socket"), peq(this, &RN_F::cb) {
        socket.register_nb_transport_bw(this, &RN_F::nb_bw);
        SC_THREAD(run);
    }
    tlm_sync_enum nb_bw(tlm_generic_payload& tx, tlm_phase& ph, sc_time& d) { peq.notify(tx, ph, d); return TLM_ACCEPTED; }

    void run() {
        // 4 writes (one per bank), then 4 reads of the same lines -> reads complete out of order
        for (int i = 0; i < N_TXN; ++i) {
            while (outstanding >= MAX_OUTSTANDING) wait(credit_ev);          // CHI credit / TxnID availability
            bool wr = i < 4; uint64_t addr = (i % 4) * 0x40;
            auto* tx = new tlm_generic_payload; tx->set_mm(&g_mgr); tx->acquire();
            auto* c = new chi_ext; c->op = wr ? WriteNoSnpFull : ReadNoSnp;
            c->txn_id = next_txn++; c->src_id = 1; c->tgt_id = 20; tx->set_extension(c);
            if (wr) for (int b = 0; b < 64; ++b) c->buf[b] = (addr >> 2) + b;   // pattern depends on address
            tx->set_command(wr ? TLM_WRITE_COMMAND : TLM_READ_COMMAND); tx->set_address(addr);
            tx->set_data_ptr(c->buf.data()); tx->set_data_length(64); tx->set_streaming_width(64);
            tx->set_byte_enable_ptr(nullptr); tx->set_response_status(TLM_OK_RESPONSE);
            ++outstanding;
            std::cout << T() << "  RN-F: REQ " << (wr ? "WriteNoSnpFull" : "ReadNoSnp     ")
                      << " TxnID=" << c->txn_id << " 0x" << std::hex << addr << std::dec
                      << "   (outstanding=" << outstanding << ")" << std::endl;
            tlm_phase ph = CHI_REQ_TX; sc_time d = SC_ZERO_TIME;
            socket->nb_transport_fw(*tx, ph, d);
            wait(2, SC_NS);                                                  // request issue rate
        }
        while (completed < N_TXN) wait(credit_ev);
        wait(20, SC_NS);
        std::cout << "All " << N_TXN << " transactions completed (reads returned out of order) PASS" << std::endl;
        sc_stop();
    }
    void finish(tlm_generic_payload& tx) { --outstanding; ++completed; credit_ev.notify(SC_ZERO_TIME); tx.release(); }

    void cb(tlm_generic_payload& tx, const tlm_phase& ph) {
        chi_ext* c; tx.get_extension(c);
        if (ph == CHI_DAT_RX) {                                              // CompData
            bool ok = true; uint64_t addr = tx.get_address();
            for (int b = 0; b < 64; ++b) ok &= (c->buf[b] == (uint8_t)((addr >> 2) + b));
            std::cout << T() << "  RN-F: DAT CompData       TxnID=" << c->txn_id << " 0x" << std::hex << addr << std::dec
                      << (ok ? "  data OK" : "  DATA MISMATCH") << std::endl;
            tlm_phase p = CHI_RSP_TX; sc_time d = SC_ZERO_TIME;
            socket->nb_transport_fw(tx, p, d);                               // CompAck
            finish(tx);
        } else if (ph == CHI_RSP_RX) {                                       // CompDBIDResp
            std::cout << T() << "  RN-F: RSP CompDBIDResp   TxnID=" << c->txn_id << " -> send write data" << std::endl;
            tlm_phase p = CHI_DAT_TX; sc_time d(1, SC_NS);
            socket->nb_transport_fw(tx, p, d);                               // NCBWrData
            finish(tx);
        }
    }
};

int sc_main(int, char*[]) {
    RN_F rn("rn"); ICN icn("icn"); SN_F sn("sn");
    rn.socket.bind(icn.rn_side);
    icn.sn_side.bind(sn.socket);
    sc_start();
    return 0;
}
