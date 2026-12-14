// formal_top.sv - miter: tree under test vs golden model, for one configuration.
//   TREE  = 0 : sum_tree_pipe   (radix 2)
//   TREE  = 1 : sum_tree_radix  (uses RADIX)
//   GOLD_S    : latency given to the golden model. Equals PIPE_STAGES for a
//               correct design; set it to PIPE_STAGES+1 to prove the check can fail.
// Inputs are packed into one vector so the top level has no unpacked-array ports.
module formal_top #(
  parameter int    N           = 5,
  parameter int    W           = 4,
  parameter int    PIPE_STAGES = 2,
  parameter bit    PLACE_OUTPUT = 0,         // 0 = "BALANCED", 1 = "OUTPUT" (a bit, so tool -G flags need no string quoting)
  parameter int    TREE        = 0,
  parameter int    RADIX       = 4,
  parameter int    GOLD_S      = PIPE_STAGES,
  localparam string PLACE      = PLACE_OUTPUT ? "OUTPUT" : "BALANCED",
  localparam int   WO = W + ((N > 1) ? $clog2(N) : 0)
)(
  input logic               clk, rst_n, in_valid,
  input logic [N*W-1:0]     in_flat
);
  logic [W-1:0] in [N];
  for (genvar i = 0; i < N; i++) begin : g_in
    assign in[i] = in_flat[i*W +: W];
  end

  logic          dut_valid;
  logic [WO-1:0] dut_out;

  if (TREE == 0) begin : g_pipe
    sum_tree_pipe #(.N(N), .W(W), .PIPE_STAGES(PIPE_STAGES), .PLACE(PLACE)) dut (
      .clk, .rst_n, .in_valid, .in, .out_valid(dut_valid), .out(dut_out));
  end else begin : g_radix
    sum_tree_radix #(.N(N), .W(W), .RADIX(RADIX), .PIPE_STAGES(PIPE_STAGES), .PLACE(PLACE)) dut (
      .clk, .rst_n, .in_valid, .in, .out_valid(dut_valid), .out(dut_out));
  end

  logic          g_valid;
  logic [WO-1:0] g_out;
  sum_golden #(.N(N), .W(W), .S(GOLD_S)) gold (
    .clk, .rst_n, .in_valid, .in, .g_valid, .g_out);

  // The properties (checked every cycle, from a zero-initialised state):
  //   1. valid bits always agree (this pins the latency),
  //   2. whenever the output is valid, the data equals the golden sum.
  always_comb begin
    assert (dut_valid == g_valid);
    if (dut_valid) assert (dut_out == g_out);
  end
endmodule
