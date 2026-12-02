// sum_tree_pipe.sv - radix-2 pipelined adder tree.
//   PIPE_STAGES : total latency in cycles (>= 0)
//   PLACE       : "BALANCED" spreads registers over the adder levels,
//                 "OUTPUT"   puts them all after the tree (leave to retiming)
module sum_tree_pipe
  import param_pkg::*;
#(
  parameter int    N           = 13,
  parameter int    W           = 8,
  parameter int    PIPE_STAGES = 2,
  parameter string PLACE       = "BALANCED",
  localparam int   L  = (N > 1) ? $clog2(N) : 0,
  localparam int   WO = W + L
)(
  input  logic          clk, rst_n,
  input  logic          in_valid,
  input  logic [W-1:0]  in [N],
  output logic          out_valid,
  output logic [WO-1:0] out
);
  // ---------- constraints ----------
  if (N < 1)           $fatal(1, "sum_tree_pipe: N=%0d must be >= 1", N);
  if (W < 1)           $fatal(1, "sum_tree_pipe: W=%0d must be >= 1", W);
  if (PIPE_STAGES < 0) $fatal(1, "sum_tree_pipe: PIPE_STAGES=%0d must be >= 0", PIPE_STAGES);
  if (PLACE != "BALANCED" && PLACE != "OUTPUT")
    $fatal(1, "sum_tree_pipe: PLACE '%s' must be BALANCED or OUTPUT", PLACE);
  if (PIPE_STAGES > 64) $warning("sum_tree_pipe: PIPE_STAGES=%0d is very deep", PIPE_STAGES);

  // ---------- derived configuration ----------
  localparam int N2    = 1 << L;                                        // padded leaf count
  localparam int S_INT = (PLACE == "OUTPUT") ? 0
                       : (PIPE_STAGES < L ? PIPE_STAGES : L);           // regs inside the tree
  localparam int EXTRA = PIPE_STAGES - S_INT;                           // regs after the tree

  wire [WO-1:0] node [L+1][N2];
  wire          vld  [L+1];

  // ---------- level 0: zero-extend inputs, pad unused leaves with 0 ----------
  for (genvar i = 0; i < N2; i++) begin : g_leaf
    if (i < N) begin : g_real assign node[0][i] = WO'(in[i]); end
    else       begin : g_pad  assign node[0][i] = '0;         end
  end
  assign vld[0] = in_valid;

  // ---------- adder levels ----------
  for (genvar k = 1; k <= L; k++) begin : g_level
    localparam bit REG_HERE = (S_INT > 0) && balanced_reg_at(k, L, S_INT);

    for (genvar j = 0; j < (N2 >> k); j++) begin : g_node
      wire [WO-1:0] sum = node[k-1][2*j] + node[k-1][2*j+1];
      if (REG_HERE) begin : g_r
        logic [WO-1:0] q;
        always_ff @(posedge clk) q <= sum;        // data regs: no reset, retiming-friendly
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

  // ---------- extra output registers (latency padding / retiming budget) ----------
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
