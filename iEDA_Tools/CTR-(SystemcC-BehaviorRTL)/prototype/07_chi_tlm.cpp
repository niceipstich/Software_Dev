// ===== EX7: CHI (RN-I requester <-> SN-F memory completer) - TLM-2.0 LT, one socket per CHI channel =====
// CHI is channel/flit based: REQ + DAT(write data) go RN->SN, RSP + DAT(read data) go SN->RN. Link credits are abstracted away here.
#include <systemc>                                   // kernel
#include <tlm>                                       // TLM core
#include <tlm_utils/simple_initiator_socket.h>       // initiator sockets
#include <tlm_utils/simple_target_socket.h>          // target sockets
#include <map>                                       // DBID -> address bookkeeping in the SN
using namespace sc_core;                             // names

enum { REQ_READNOSNP = 0x04, REQ_WRITENOSNPFULL = 0x1D, // CHI REQ opcodes used here
       RSP_COMPDBIDRESP = 0x05,                         // CHI RSP opcode: completion + data-buffer-ID in one flit
       DAT_COMPDATA = 0x04, DAT_NCBWRDATA = 0x03 };     // CHI DAT opcodes: read data / non-copy-back write data

struct ChiFlit : tlm::tlm_extension<ChiFlit> {       // the flit header travels as a TLM extension
  enum Chan { REQ, RSP, DAT } chan;                  // which CHI channel this flit belongs to
  unsigned opcode, txnid, dbid; uint64_t addr;       // opcode, transaction ID, data-buffer ID, address
  ChiFlit() : chan(REQ), opcode(0), txnid(0), dbid(0), addr(0) {} // defaults
  tlm::tlm_extension_base* clone() const override { return new ChiFlit(*this); } // deep copy
  void copy_from(const tlm::tlm_extension_base& e) override { *this = static_cast<const ChiFlit&>(e); } // copy
};

template <class SOCK>                                // works for any initiator socket type
void send_flit(SOCK& s, ChiFlit::Chan ch, unsigned op, unsigned txn, unsigned dbid, uint64_t addr, uint32_t* data, sc_time& d) {
  tlm::tlm_generic_payload tr; ChiFlit f; uint32_t dummy = 0; // payload, flit header, placeholder data
  f.chan = ch; f.opcode = op; f.txnid = txn; f.dbid = dbid; f.addr = addr; // fill header
  tr.set_command(data ? tlm::TLM_WRITE_COMMAND : tlm::TLM_IGNORE_COMMAND); // DAT flits carry data
  tr.set_address(addr);                              // address field (REQ flits)
  tr.set_data_ptr(reinterpret_cast<unsigned char*>(data ? data : &dummy)); // data field (DAT flits)
  tr.set_data_length(4); tr.set_streaming_width(4); tr.set_byte_enable_ptr(nullptr); // one 32-bit beat
  tr.set_extension(&f);                              // attach flit header
  tr.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE); // init
  d += sc_time(10, SC_NS);                           // one link hop = 10 ns
  s->b_transport(tr, d);                             // deliver flit
  tr.clear_extension(&f);                            // detach stack extension
}

struct SnF : sc_module {                             // Subordinate node with memory
  tlm_utils::simple_target_socket<SnF> req_in, dat_in;       // REQ and DAT(write data) arrive here
  tlm_utils::simple_initiator_socket<SnF> rsp_out, dat_out;  // RSP and DAT(read data) leave from here
  uint32_t mem[256]; std::map<unsigned, uint64_t> pend;      // memory + (DBID -> address) for pending writes
  SC_CTOR(SnF) : req_in("req_in"), dat_in("dat_in"), rsp_out("rsp_out"), dat_out("dat_out") { // construct
    req_in.register_b_transport(this, &SnF::on_req);         // REQ handler
    dat_in.register_b_transport(this, &SnF::on_dat);        // write-data handler
    for (int i = 0; i < 256; i++) mem[i] = 0;                // clear memory
  }
  void on_req(tlm::tlm_generic_payload& tr, sc_time& d) {    // a REQ flit arrived
    ChiFlit* f = tr.get_extension<ChiFlit>();                // read the flit header
    if (f->opcode == REQ_READNOSNP) {                        // read request
      uint32_t v = mem[(f->addr >> 2) & 255];                // fetch data
      send_flit(dat_out, ChiFlit::DAT, DAT_COMPDATA, f->txnid, 0, f->addr, &v, d); // reply with CompData on DAT
    } else if (f->opcode == REQ_WRITENOSNPFULL) {            // write request
      unsigned dbid = f->txnid + 0x10;                       // allocate a data buffer ID
      pend[dbid] = f->addr;                                  // remember where the data must go
      send_flit(rsp_out, ChiFlit::RSP, RSP_COMPDBIDRESP, f->txnid, dbid, 0, nullptr, d); // CompDBIDResp on RSP
    }
    tr.set_response_status(tlm::TLM_OK_RESPONSE);            // flit accepted
  }
  void on_dat(tlm::tlm_generic_payload& tr, sc_time&) {      // write data flit arrived
    ChiFlit* f = tr.get_extension<ChiFlit>();                // header (txnid == the DBID we handed out)
    uint32_t v; memcpy(&v, tr.get_data_ptr(), 4);            // data beat
    mem[(pend[f->txnid] >> 2) & 255] = v; pend.erase(f->txnid); // commit write, free buffer
    std::cout << "  SN-F: wrote 0x" << std::hex << v << std::dec << std::endl; // log
    tr.set_response_status(tlm::TLM_OK_RESPONSE);            // accepted
  }
};

struct RnI : sc_module {                             // I/O requester node
  tlm_utils::simple_initiator_socket<RnI> req_out, dat_out;  // REQ and DAT(write data) leave here
  tlm_utils::simple_target_socket<RnI> rsp_in, dat_in;       // RSP and DAT(read data) arrive here
  bool got_rsp, got_dat; unsigned dbid; uint32_t rdata;      // results of replies
  SC_CTOR(RnI) : req_out("req_out"), dat_out("dat_out"), rsp_in("rsp_in"), dat_in("dat_in"),
                 got_rsp(false), got_dat(false), dbid(0), rdata(0) { // construct
    rsp_in.register_b_transport(this, &RnI::on_rsp);         // RSP handler
    dat_in.register_b_transport(this, &RnI::on_dat);         // CompData handler
    SC_THREAD(run);                                          // stimulus
  }
  void on_rsp(tlm::tlm_generic_payload& tr, sc_time&) {      // CompDBIDResp arrived
    ChiFlit* f = tr.get_extension<ChiFlit>(); dbid = f->dbid; got_rsp = true; // store DBID
    tr.set_response_status(tlm::TLM_OK_RESPONSE);
  }
  void on_dat(tlm::tlm_generic_payload& tr, sc_time&) {      // CompData arrived
    memcpy(&rdata, tr.get_data_ptr(), 4); got_dat = true;    // store read data
    tr.set_response_status(tlm::TLM_OK_RESPONSE);
  }
  void run() {
    sc_time d = SC_ZERO_TIME; uint32_t w = 0xCAFE1234;       // accumulated time, write data
    send_flit(req_out, ChiFlit::REQ, REQ_WRITENOSNPFULL, 1, 0, 0x20, nullptr, d); // step 1: WriteNoSnpFull
    if (got_rsp) send_flit(dat_out, ChiFlit::DAT, DAT_NCBWRDATA, dbid, dbid, 0x20, &w, d); // step 2: data, TxnID = DBID
    send_flit(req_out, ChiFlit::REQ, REQ_READNOSNP, 2, 0, 0x20, nullptr, d); // step 3: ReadNoSnp
    wait(d);                                                 // consume accumulated link latency
    std::cout << sc_time_stamp() << " RN-I: CompData = 0x" << std::hex << rdata << std::endl; // expect CAFE1234
  }
};

int sc_main(int, char**) {
  RnI rn("rn"); SnF sn("sn");                        // two nodes
  rn.req_out.bind(sn.req_in); rn.dat_out.bind(sn.dat_in); // RN -> SN channels
  sn.rsp_out.bind(rn.rsp_in); sn.dat_out.bind(rn.dat_in); // SN -> RN channels
  sc_start(); return 0;                              // run
}
