// ===== EX7: CHI SN-F memory - behavioral Verilog RTL with CHI-style flit channels and L-credit flow control =====
// Simplified flits: REQ{opc[5:0],txn[7:0],addr[31:0]} RSP{opc[5:0],txn[7:0],dbid[7:0]} DAT{opc[3:0],txn[7:0],dbid[7:0],data[31:0]}
module chi_sn_mem(
  input clk, rstn,                                  // clock, active-low async reset
  input req_flitv, input [45:0] req_flit, output reg req_lcrdv,      // REQ in : valid, flit, credit returned to sender
  output reg rsp_flitv, output reg [21:0] rsp_flit, input rsp_lcrdv, // RSP out: valid, flit, credit from receiver
  input dati_flitv, input [51:0] dati_flit, output reg dati_lcrdv,   // DAT in (write data)
  output reg dato_flitv, output reg [51:0] dato_flit, input dato_lcrdv); // DAT out (read data)
  reg [31:0] mem [0:255];                           // 1 KB memory
  reg [45:0] req_buf; reg [51:0] dat_buf;           // one-entry receive buffers (= one credit each)
  reg req_v, dat_v, init, st;                       // buffer-full flags, "initial credit sent", FSM (0 idle,1 wait data)
  reg [2:0] rsp_cr, dato_cr;                        // credits we hold for our transmit channels
  integer i;                                        // reset loop
  wire [5:0]  opc = req_buf[45:40];                 // buffered REQ opcode
  wire [7:0]  txn = req_buf[39:32];                 // buffered TxnID
  wire [31:0] adr = req_buf[31:0];                  // buffered address
  wire do_rd     = (st==0) && req_v && (opc==6'h04) && (dato_cr!=0); // ReadNoSnp and DAT credit available
  wire do_wr_rsp = (st==0) && req_v && (opc==6'h1D) && (rsp_cr!=0);  // WriteNoSnpFull and RSP credit available
  wire do_wr_dat = (st==1) && dat_v;                // write data has arrived
  always @(posedge clk or negedge rstn) begin
    if (!rstn) begin                                // asynchronous reset
      req_lcrdv<=0; rsp_flitv<=0; rsp_flit<=0; dati_lcrdv<=0; dato_flitv<=0; dato_flit<=0; // outputs
      req_v<=0; dat_v<=0; init<=0; st<=0; rsp_cr<=0; dato_cr<=0; req_buf<=0; dat_buf<=0;  // state
      for (i=0;i<256;i=i+1) mem[i] <= 0;            // clear memory
    end else begin
      req_lcrdv<=0; dati_lcrdv<=0; rsp_flitv<=0; dato_flitv<=0; // credit/flit strobes are 1-cycle pulses
      if (!init) begin init<=1; req_lcrdv<=1; dati_lcrdv<=1; end // hand out the initial credits
      rsp_cr  <= rsp_cr  + rsp_lcrdv  - do_wr_rsp;  // credits gained from receiver minus credits spent
      dato_cr <= dato_cr + dato_lcrdv - do_rd;      // same for DAT channel
      if (req_flitv)  begin req_buf <= req_flit;  req_v <= 1; end // capture REQ flit
      if (dati_flitv) begin dat_buf <= dati_flit; dat_v <= 1; end // capture write-data flit
      if (do_rd) begin                              // ReadNoSnp -> CompData
        dato_flit <= {4'h4, txn, 8'h00, mem[adr[9:2]]}; dato_flitv <= 1; // opcode CompData, data from memory
        req_v <= 0; req_lcrdv <= 1;                 // free REQ buffer, return its credit
      end
      if (do_wr_rsp) begin                          // WriteNoSnpFull -> CompDBIDResp
        rsp_flit <= {6'h05, txn, txn + 8'h10}; rsp_flitv <= 1; st <= 1; // DBID = txn + 0x10
      end
      if (do_wr_dat) begin                          // NonCopyBackWrData arrived
        mem[adr[9:2]] <= dat_buf[31:0];             // commit write
        dat_v <= 0; dati_lcrdv <= 1; req_v <= 0; req_lcrdv <= 1; st <= 0; // free both buffers, return credits
      end
    end
  end
endmodule

module tb;                                          // RN-I behavioral model
  reg clk=0, rstn=0;                                // clock, reset
  reg req_flitv=0, dati_flitv=0; reg [45:0] req_flit=0; reg [51:0] dati_flit=0; // RN transmit side
  reg rsp_lcrdv=0, dato_lcrdv=0;                    // credits RN grants to SN
  wire req_lcrdv, dati_lcrdv, rsp_flitv, dato_flitv; wire [21:0] rsp_flit; wire [51:0] dato_flit; // from SN
  reg [2:0] req_cr=0, dati_cr=0; integer init_cnt=0;// credits RN holds, initial grant counter
  reg rsp_seen=0, dat_seen=0; reg [7:0] rsp_dbid; reg [31:0] dat_data; // captured replies
  chi_sn_mem dut(clk,rstn,req_flitv,req_flit,req_lcrdv,rsp_flitv,rsp_flit,rsp_lcrdv,dati_flitv,dati_flit,dati_lcrdv,dato_flitv,dato_flit,dato_lcrdv);
  always #5 clk = ~clk;                             // 10 ns clock
  always @(posedge clk) begin                       // credit accounting
    req_cr  <= req_cr  + req_lcrdv  - req_flitv;    // +returned, -spent
    dati_cr <= dati_cr + dati_lcrdv - dati_flitv;   // same for DAT
  end
  always @(posedge clk) begin                       // credits RN hands to the SN, plus reply capture
    rsp_lcrdv<=0; dato_lcrdv<=0;                    // pulses
    if (rstn && init_cnt<2) begin rsp_lcrdv<=1; dato_lcrdv<=1; init_cnt<=init_cnt+1; end // 2 initial credits each
    else begin if (rsp_flitv) rsp_lcrdv<=1; if (dato_flitv) dato_lcrdv<=1; end            // return credit per flit received
    if (rsp_flitv) begin rsp_seen<=1; rsp_dbid<=rsp_flit[7:0]; end   // capture CompDBIDResp
    if (dato_flitv) begin dat_seen<=1; dat_data<=dato_flit[31:0]; end// capture CompData
  end
  task send_req(input [5:0] op, input [7:0] t, input [31:0] a); begin // send one REQ flit
    @(posedge clk); #1; while (req_cr==0) begin @(posedge clk); #1; end // wait for a credit
    req_flit={op,t,a}; req_flitv=1; @(posedge clk); #1 req_flitv=0;     // one-cycle flit
  end endtask
  task send_dat(input [7:0] t, input [31:0] d); begin // send one write-data flit
    @(posedge clk); #1; while (dati_cr==0) begin @(posedge clk); #1; end
    dati_flit={4'h3,t,t,d}; dati_flitv=1; @(posedge clk); #1 dati_flitv=0;
  end endtask
  initial begin
    #22 rstn=1;                                     // release reset
    send_req(6'h1D, 8'h01, 32'h20);                 // WriteNoSnpFull txn 1
    while (!rsp_seen) @(posedge clk);               // wait CompDBIDResp
    send_dat(rsp_dbid, 32'hCAFE1234);               // NonCopyBackWrData, TxnID = DBID
    send_req(6'h04, 8'h02, 32'h20);                 // ReadNoSnp txn 2
    while (!dat_seen) @(posedge clk);               // wait CompData
    $display("%0t RN-I: CompData = 0x%h", $time, dat_data); // expect CAFE1234
    $finish;
  end
endmodule
