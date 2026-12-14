// formal_hs.sv - back-pressure properties for sum_tree_hs.
//
// A fixed-latency golden model does not work under stalls, so this tracks ONE
// tagged item: the TAG-th accepted input. Its expected sum is captured at accept
// time and must come out as the TAG-th delivered output (so: no loss, no
// duplication, no reordering, correct data). Sweep TAG over several values.
//
// Also checks the output stability rule: a stalled output (valid && !ready)
// must hold the same value in the next cycle.
//
// rst_n is expected to stay high for the whole run (drive it with the tool's
// "set" option); counters are not reset, so a mid-run reset would legitimately
// drop items.
module formal_hs #(
  parameter int N            = 5,
  parameter int W            = 4,
  parameter int PIPE_STAGES  = 2,
  parameter bit PLACE_OUTPUT = 0,
  parameter int TAG          = 0,
  localparam string PLACE = PLACE_OUTPUT ? "OUTPUT" : "BALANCED",
  localparam int WO = W + ((N > 1) ? $clog2(N) : 0)
)(
  input  logic           clk, rst_n,
  input  logic           src_valid,       // free inputs: what the source WANTS to do
  input  logic [N*W-1:0] src_flat,
  input  logic           out_ready
);
  logic          in_ready, out_valid;
  logic [WO-1:0] out;

  // Source-side valid/ready rule, built into the environment instead of assumed:
  // once the source has raised valid it keeps valid and the same data until the
  // item is accepted. (Needed so a purely combinational tree, PIPE_STAGES=0, is
  // not blamed for an input that changed under it. Constructing the rule avoids
  // depending on how a tool treats 'assume'.)
  logic               prev_in_stall = 1'b0;
  logic [N*W-1:0]     prev_in       = '0;
  wire                in_valid = prev_in_stall ? 1'b1    : src_valid;
  wire  [N*W-1:0]     in_flat  = prev_in_stall ? prev_in : src_flat;
  always_ff @(posedge clk) begin
    prev_in_stall <= in_valid && !in_ready;
    prev_in       <= in_flat;
  end

  logic [W-1:0] in [N];
  for (genvar i = 0; i < N; i++) begin : g_in
    assign in[i] = in_flat[i*W +: W];
  end

  sum_tree_hs #(.N(N), .W(W), .PIPE_STAGES(PIPE_STAGES), .PLACE(PLACE)) dut (
    .clk, .rst_n, .in_valid, .in_ready, .in, .out_valid, .out_ready, .out);

  logic [WO-1:0] ref_sum;
  always_comb begin
    ref_sum = '0;
    for (int i = 0; i < N; i++) ref_sum += WO'(in[i]);
  end

  logic [3:0]    in_cnt = '0, out_cnt = '0;
  logic          captured = 1'b0;
  logic [WO-1:0] exp_sum = '0;
  logic          prev_stall = 1'b0;
  logic [WO-1:0] prev_out = '0;

  wire          acc     = in_valid && in_ready;
  wire          dlv     = out_valid && out_ready;
  wire          hit_in  = acc && (in_cnt == TAG[3:0]);
  wire          cur_cap = captured || hit_in;
  wire [WO-1:0] cur_exp = hit_in ? ref_sum : exp_sum;

  always_ff @(posedge clk) begin
    if (acc) in_cnt  <= in_cnt + 4'd1;
    if (dlv) out_cnt <= out_cnt + 4'd1;
    if (hit_in) begin captured <= 1'b1; exp_sum <= ref_sum; end
    prev_stall <= out_valid && !out_ready;
    prev_out   <= out;
  end

  always_comb begin
    if (dlv && out_cnt == TAG[3:0]) begin
      assert (cur_cap);              // never delivered before it was accepted
      assert (out == cur_exp);       // right value, right position
    end
    if (prev_stall) begin
      assert (out_valid);            // stalled output may not disappear
      assert (out == prev_out);      // ... or change
    end
  end
endmodule
