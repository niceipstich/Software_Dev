// sum_tree_hs.sv - radix-2 adder tree with valid/ready back-pressure.
// Same structure and parameters as sum_tree_pipe, but every register is an
// elastic stage (hs_stage) holding a whole tree level, so the tree stalls and
// resumes without losing or duplicating items. Latency with no stalls is PIPE_STAGES.
module sum_tree_hs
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
  output logic          in_ready,
  input  logic [W-1:0]  in [N],
  output logic          out_valid,
  input  logic          out_ready,
  output logic [WO-1:0] out
);
  if (N < 1)           $fatal(1, "sum_tree_hs: N=%0d must be >= 1", N);
  if (W < 1)           $fatal(1, "sum_tree_hs: W=%0d must be >= 1", W);
  if (PIPE_STAGES < 0) $fatal(1, "sum_tree_hs: PIPE_STAGES=%0d must be >= 0", PIPE_STAGES);
  if (PLACE != "BALANCED" && PLACE != "OUTPUT")
    $fatal(1, "sum_tree_hs: PLACE '%s' must be BALANCED or OUTPUT", PLACE);
  // Note: PIPE_STAGES=0 is legal and purely combinational (in_ready == out_ready).
  // (No $info here: some synthesis front ends do not implement $info when it fires.)

  localparam int N2    = 1 << L;
  localparam int S_INT = (PLACE == "OUTPUT") ? 0 : (PIPE_STAGES < L ? PIPE_STAGES : L);
  localparam int EXTRA = PIPE_STAGES - S_INT;

  wire [WO-1:0] node [L+1][N2];
  wire          hv   [L+1];     // handshake valid after level k
  wire          hr   [L+1];     // handshake ready seen at level k

  for (genvar i = 0; i < N2; i++) begin : g_leaf
    if (i < N) begin : g_real assign node[0][i] = WO'(in[i]); end
    else       begin : g_pad  assign node[0][i] = '0;         end
  end
  assign hv[0]    = in_valid;
  assign in_ready = hr[0];

  for (genvar k = 1; k <= L; k++) begin : g_level
    localparam int NODES    = N2 >> k;
    localparam int BITS     = NODES * WO;
    localparam bit REG_HERE = (S_INT > 0) && balanced_reg_at(k, L, S_INT);

    wire [WO-1:0] sum [NODES];
    for (genvar j = 0; j < NODES; j++) begin : g_sum
      assign sum[j] = node[k-1][2*j] + node[k-1][2*j+1];
    end

    if (REG_HERE) begin : g_hs
      wire [BITS-1:0] pk_in, pk_out;
      for (genvar j = 0; j < NODES; j++) begin : g_pk
        assign pk_in[j*WO +: WO] = sum[j];
        assign node[k][j]        = pk_out[j*WO +: WO];
      end
      hs_stage #(.BITS(BITS)) u_stage (
        .clk, .rst_n,
        .in_valid (hv[k-1]), .in_ready (hr[k-1]), .in_data (pk_in),
        .out_valid(hv[k]),   .out_ready(hr[k]),   .out_data(pk_out)
      );
    end else begin : g_pass
      for (genvar j = 0; j < NODES; j++) begin : g_c
        assign node[k][j] = sum[j];
      end
      assign hv[k]   = hv[k-1];
      assign hr[k-1] = hr[k];
    end
  end

  // ---------- extra output stages ----------
  wire [WO-1:0] ed [EXTRA+1];
  wire          ev [EXTRA+1];
  wire          er [EXTRA+1];
  assign ed[0]     = node[L][0];
  assign ev[0]     = hv[L];
  assign hr[L]     = er[0];
  assign er[EXTRA] = out_ready;

  for (genvar e = 1; e <= EXTRA; e++) begin : g_extra
    hs_stage #(.BITS(WO)) u_stage (
      .clk, .rst_n,
      .in_valid (ev[e-1]), .in_ready (er[e-1]), .in_data (ed[e-1]),
      .out_valid(ev[e]),   .out_ready(er[e]),   .out_data(ed[e])
    );
  end

  assign out       = ed[EXTRA];
  assign out_valid = ev[EXTRA];
endmodule
