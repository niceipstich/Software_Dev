// 05_tlm_at_nb_transport.cpp
// TLM-2.0 Approximately-Timed (AT): base-protocol 4-phase handshake with nb_transport_fw/bw.
//   BEGIN_REQ -> END_REQ -> BEGIN_RESP -> END_RESP, multiple outstanding transactions.
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <tlm_utils/simple_target_socket.h>
#include <tlm_utils/peq_with_cb_and_phase.h>
#include <tlm_utils/instance_specific_extensions.h>
#include <iostream>
#include <queue>
#include <map>
using namespace sc_core;
using namespace tlm;

// ---- Target: accepts one request at a time, responds after latency, pipelined response ----
struct AtTarget : sc_module {
    tlm_utils::simple_target_socket<AtTarget> socket;
    tlm_utils::peq_with_cb_and_phase<AtTarget> peq;
    std::map<uint64_t, uint32_t> mem;
    const sc_time req_accept{10, SC_NS}, rd_lat{40, SC_NS};
    struct Pending { tlm_generic_payload* tx; sc_time ready; };
    std::queue<Pending> resp_q; bool resp_busy = false;

    SC_CTOR(AtTarget) : socket("socket"), peq(this, &AtTarget::peq_cb) {
        socket.register_nb_transport_fw(this, &AtTarget::nb_fw);
    }
    tlm_sync_enum nb_fw(tlm_generic_payload& tx, tlm_phase& ph, sc_time& d) {
        if (ph == BEGIN_REQ || ph == END_RESP) { peq.notify(tx, ph, d); return TLM_ACCEPTED; }
        SC_REPORT_FATAL("tgt", "illegal phase");
        return TLM_ACCEPTED;
    }
    void peq_cb(tlm_generic_payload& tx, const tlm_phase& ph) {
        if (ph == BEGIN_REQ) {
            tlm_phase p = END_REQ; sc_time d = req_accept;
            socket->nb_transport_bw(tx, p, d);                 // end of request phase after 10ns
            // execute functionally now, schedule response
            uint32_t* dp = reinterpret_cast<uint32_t*>(tx.get_data_ptr());
            if (tx.is_write()) mem[tx.get_address()] = *dp; else *dp = mem[tx.get_address()];
            tx.set_response_status(TLM_OK_RESPONSE);
            resp_q.push({&tx, sc_time_stamp() + d + rd_lat}); if (!resp_busy) start_resp();
        } else if (ph == END_RESP) {
            resp_busy = false;
            if (!resp_q.empty()) start_resp();
        }
    }
    void start_resp() {
        resp_busy = true;
        Pending pd = resp_q.front(); resp_q.pop();
        sc_time now = sc_time_stamp();
        sc_time d = (pd.ready > now) ? pd.ready - now : SC_ZERO_TIME;   // honour per-request latency
        tlm_phase p = BEGIN_RESP;
        tlm_sync_enum r = socket->nb_transport_bw(*pd.tx, p, d);
        if (r == TLM_COMPLETED) { resp_busy = false; if (!resp_q.empty()) start_resp(); }
    }
};

// ---- Initiator: issues several back-to-back transactions ----
struct AtInitiator : sc_module {
    tlm_utils::simple_initiator_socket<AtInitiator> socket;
    tlm_utils::peq_with_cb_and_phase<AtInitiator> peq;
    sc_event end_req_ev; bool req_busy = false;
    int done = 0;
    struct Slot { tlm_generic_payload tx; uint32_t data; };
    Slot slots[6];

    SC_CTOR(AtInitiator) : socket("socket"), peq(this, &AtInitiator::peq_cb) {
        socket.register_nb_transport_bw(this, &AtInitiator::nb_bw);
        SC_THREAD(run);
    }
    void run() {
        for (int i = 0; i < 6; ++i) {
            Slot& s = slots[i];
            s.data = 0x100 + i;
            s.tx.set_command(i < 3 ? TLM_WRITE_COMMAND : TLM_READ_COMMAND);
            s.tx.set_address((i % 3) * 4);
            s.tx.set_data_ptr(reinterpret_cast<unsigned char*>(&s.data)); s.tx.set_data_length(4);
            s.tx.set_streaming_width(4); s.tx.set_byte_enable_ptr(nullptr);
            s.tx.set_response_status(TLM_INCOMPLETE_RESPONSE);
            if (req_busy) wait(end_req_ev);                     // one request in flight on the request channel
            tlm_phase ph = BEGIN_REQ; sc_time d = SC_ZERO_TIME;
            std::cout << sc_time_stamp() << "  I: BEGIN_REQ  #" << i << std::endl;
            req_busy = true;
            tlm_sync_enum r = socket->nb_transport_fw(s.tx, ph, d);
            if (r == TLM_UPDATED && ph == END_REQ) { wait(d); req_busy = false; }
            else if (r == TLM_COMPLETED) { req_busy = false; ++done; }
        }
    }
    tlm_sync_enum nb_bw(tlm_generic_payload& tx, tlm_phase& ph, sc_time& d) {
        peq.notify(tx, ph, d); return TLM_ACCEPTED;
    }
    void peq_cb(tlm_generic_payload& tx, const tlm_phase& ph) {
        if (ph == END_REQ) { req_busy = false; end_req_ev.notify(); }
        else if (ph == BEGIN_RESP) {
            uint32_t v = *reinterpret_cast<uint32_t*>(tx.get_data_ptr());
            std::cout << sc_time_stamp() << "  I: BEGIN_RESP addr=" << tx.get_address()
                      << (tx.is_read() ? " RD data=" : " WR data=") << v << std::endl;
            tlm_phase p = END_RESP; sc_time d = SC_ZERO_TIME;
            socket->nb_transport_fw(tx, p, d);
            if (++done == 6) sc_stop();
        }
    }
};

int sc_main(int, char*[]) {
    AtInitiator i("i"); AtTarget t("t");
    i.socket.bind(t.socket);
    sc_start();
    return 0;
}
