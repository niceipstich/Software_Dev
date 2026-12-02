// sum_golden.sv - behavioral reference for all the adder trees.
// A plain sum of the inputs followed by an S-cycle delay line, with the same
// reset behaviour (valid bits reset, data bits not). Independent of the tree
// structure, so it is a specification, not a copy of the design.
module sum_golden #(
  parameter int N = 5,
  parameter int W = 4,
  parameter int S = 2,
  localparam int WO = W + ((N > 1) ? $clog2(N) : 0)
)(
  input  logic          clk, rst_n,
  input  logic          in_valid,
  input  logic [W-1:0]  in [N],
  output logic          g_valid,
  output logic [WO-1:0] g_out
);
  if (S < 0) $fatal(1, "sum_golden: S=%0d must be >= 0", S);

  logic [WO-1:0] s0;
  always_comb begin
    s0 = '0;
    for (int i = 0; i < N; i++) s0 += WO'(in[i]);
  end

  wire [WO-1:0] d [S+1];
  wire          v [S+1];
  assign d[0] = s0;
  assign v[0] = in_valid;

  for (genvar s = 1; s <= S; s++) begin : g_dly
    logic [WO-1:0] dq;
    logic          vq;
    always_ff @(posedge clk) dq <= d[s-1];
    always_ff @(posedge clk or negedge rst_n)
      if (!rst_n) vq <= 1'b0; else vq <= v[s-1];
    assign d[s] = dq;
    assign v[s] = vq;
  end

  assign g_out   = d[S];
  assign g_valid = v[S];
endmodule
