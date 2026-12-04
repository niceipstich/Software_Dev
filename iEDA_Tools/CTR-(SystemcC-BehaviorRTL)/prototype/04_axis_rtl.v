// ===== EX4: AXI4-Stream FIFO - behavioral Verilog RTL (depth 4) =====
module axis_fifo(
  input aclk, aresetn,                              // clock/reset
  input [31:0] s_tdata, input s_tlast, input s_tvalid, output s_tready, // slave stream
  output [31:0] m_tdata, output m_tlast, output m_tvalid, input m_tready); // master stream
  reg [32:0] mem [0:3];                             // {tlast,tdata} x 4
  reg [1:0] wp, rp;                                 // pointers (wrap naturally at 4)
  reg [2:0] count;                                  // occupancy 0..4
  assign s_tready = (count != 4);                   // room available
  assign m_tvalid = (count != 0);                   // data available
  assign {m_tlast, m_tdata} = mem[rp];              // head of FIFO
  wire push = s_tvalid & s_tready;                  // slave handshake
  wire pop  = m_tvalid & m_tready;                  // master handshake
  always @(posedge aclk or negedge aresetn) begin
    if (!aresetn) begin wp<=0; rp<=0; count<=0; end // reset
    else begin
      if (push) begin mem[wp] <= {s_tlast, s_tdata}; wp <= wp + 1; end // store
      if (pop)  rp <= rp + 1;                       // advance read pointer
      count <= count + push - pop;                  // update occupancy
    end
  end
endmodule

module tb;
  reg aclk=0, aresetn=0, s_tvalid=0, s_tlast=0; reg [31:0] s_tdata=0; reg m_tready=0; // drivers
  wire s_tready, m_tvalid, m_tlast; wire [31:0] m_tdata; // outputs
  integer i, c = 0;                                 // beat counter, cycle counter
  axis_fifo dut(aclk,aresetn,s_tdata,s_tlast,s_tvalid,s_tready,m_tdata,m_tlast,m_tvalid,m_tready); // DUT
  always #5 aclk = ~aclk;                           // clock
  always @(posedge aclk) if (m_tvalid && m_tready) $display("%0t sink got 0x%h last=%b", $time, m_tdata, m_tlast); // monitor
  always @(posedge aclk) begin c <= c + 1; m_tready <= ((c % 3) == 2); end // sink ready every 3rd cycle
  initial begin
    #22 aresetn = 1;                                // release reset
    @(posedge aclk);                                // align to a clock edge
    for (i = 0; i < 6; i = i + 1) begin             // send 6 beats
      #1 s_tvalid=1; s_tdata=32'h100+i; s_tlast=(i==5); // present beat just after an edge
      @(negedge aclk); while (!s_tready) @(negedge aclk); // ready seen before the next edge?
      @(posedge aclk);                              // handshake edge; next beat is driven right after
    end
    #1 s_tvalid = 0; #200 $finish;                  // drain and end
  end
endmodule
