// sum_tree_radix.sv - pipelined adder tree with a configurable radix.
//   RADIX = 2 reproduces sum_tree_pipe. RADIX = 4 uses 4-input adders per node,
//   so the tree has ceil(log4 N) levels instead of ceil(log2 N), trading
//   wider adders (longer combinational path per level) for fewer levels.
//   Latency is PIPE_STAGES cycles for every N, W, RADIX.
module sum_tree_radix
  import param_pkg::*;
#(
  parameter int    N           = 17,
  parameter int    W           = 8,
  parameter int    RADIX       = 4,          // 2..16
  parameter int    PIPE_STAGES = 2,
  parameter string PLACE       = "BALANCED",
  localparam int   L  = clog_r(N, RADIX),                       // levels
  localparam int   NP = ipow(RADIX, L),                         // padded leaf count
  localparam int   WO = W + ((N > 1) ? $clog2(N) : 0)           // exact worst-case sum width
)(
  input  logic          clk, rst_n,
  input  logic          in_valid,
  input  logic [W-1:0]  in [N],
  output logic          out_valid,
  output logic [WO-1:0] out
);
  // ---------- constraints ----------
  if (N < 1)                  $fatal(1, "sum_tree_radix: N=%0d must be >= 1", N);
  if (W < 1)                  $fatal(1, "sum_tree_radix: W=%0d must be >= 1", W);
  if (RADIX < 2 || RADIX > 16)
    $fatal(1, "sum_tree_radix: RADIX=%0d must be in 2..16", RADIX);
  if (PIPE_STAGES < 0)        $fatal(1, "sum_tree_radix: PIPE_STAGES=%0d must be >= 0", PIPE_STAGES);
  if (PLACE != "BALANCED" && PLACE != "OUTPUT")
    $fatal(1, "sum_tree_radix: PLACE '%s' must be BALANCED or OUTPUT", PLACE);
  // Soft guidance: heavy padding means a different radix (or mixed radix) fits better.
  if (N > 1 && NP > 4 * N)
    $warning("sum_tree_radix: padding to %0d leaves for N=%0d wastes logic; try another RADIX", NP, N);

  localparam int S_INT = (PLACE == "OUTPUT") ? 0
                       : (PIPE_STAGES < L ? PIPE_STAGES : L);
  localparam int EXTRA = PIPE_STAGES - S_INT;

  wire [WO-1:0] node [L+1][NP];
  wire          vld  [L+1];

  for (genvar i = 0; i < NP; i++) begin : g_leaf
    if (i < N) begin : g_real assign node[0][i] = WO'(in[i]); end
    else       begin : g_pad  assign node[0][i] = '0;         end
  end
  assign vld[0] = in_valid;

  for (genvar k = 1; k <= L; k++) begin : g_level
    localparam int  NODES    = ipow(RADIX, L - k);
    localparam bit  REG_HERE = (S_INT > 0) && balanced_reg_at(k, L, S_INT);

    for (genvar j = 0; j < NODES; j++) begin : g_node
      logic [WO-1:0] sum;
      always_comb begin
        sum = '0;
        for (int c = 0; c < RADIX; c++) sum += node[k-1][j*RADIX + c];
      end
      if (REG_HERE) begin : g_r
        logic [WO-1:0] q;
        always_ff @(posedge clk) q <= sum;
        assign node[k][j] = q;
      end else begin : g_c
        assign node[k][j] = sum;
      end
    end

    if (REG_HERE) begin : g_vr
      logic v_q;
      always_ff @(posedge clk or negedge rst_n)
        if (!rst_n) v_q <= 1'b0; else v_q <= vld[k-1];
      assign vld[k] = v_q;
    end else begin : g_vc
      assign vld[k] = vld[k-1];
    end
  end

  wire [WO-1:0] ex_d [EXTRA+1];
  wire          ex_v [EXTRA+1];
  assign ex_d[0] = node[L][0];
  assign ex_v[0] = vld[L];

  for (genvar e = 1; e <= EXTRA; e++) begin : g_extra
    logic [WO-1:0] d_q;
    logic          v_q;
    always_ff @(posedge clk) d_q <= ex_d[e-1];
    always_ff @(posedge clk or negedge rst_n)
      if (!rst_n) v_q <= 1'b0; else v_q <= ex_v[e-1];
    assign ex_d[e] = d_q;
    assign ex_v[e] = v_q;
  end

  assign out       = ex_d[EXTRA];
  assign out_valid = ex_v[EXTRA];
endmodule
