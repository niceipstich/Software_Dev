// tb_sum_tree_hs.sv - testbench for the valid/ready tree under random back-pressure.
// With stalls there is no fixed latency, so the check is an in-order scoreboard:
// every accepted input queues an expected sum, every delivered output pops one.
// Extra protocol checks: a stalled output holds value and valid; the source holds
// valid and data until accepted; in-flight count never exceeds the pipeline capacity.
module tb_sum_tree_hs
  import sb_pkg::*;
#(
  parameter int    N           = 13,
  parameter int    W           = 8,
  parameter int    PIPE_STAGES = 2,
  parameter string PLACE       = "BALANCED",
  parameter int    NUM_TXNS    = 2000,
  parameter int    P_IN_VALID  = 75,      // percent of cycles the source offers data
  parameter int    P_OUT_READY = 60       // percent of cycles the sink is ready
)(output bit done);
  localparam int WO = W + ((N > 1) ? $clog2(N) : 0);

  if (P_IN_VALID < 1 || P_IN_VALID > 100 || P_OUT_READY < 1 || P_OUT_READY > 100)
    $fatal(1, "tb_sum_tree_hs: probabilities must be in 1..100");

  logic clk = 0, rst_n = 0;
  always #5 clk = ~clk;

  logic          in_valid = 0, in_ready;
  logic [W-1:0]  in [N];
  logic          out_valid, out_ready = 0;
  logic [WO-1:0] out;

  sum_tree_hs #(.N(N), .W(W), .PIPE_STAGES(PIPE_STAGES), .PLACE(PLACE)) dut (.*);

  inorder_scoreboard #(logic [WO-1:0], PIPE_STAGES + 2) sb = new("sum_hs");
  int proto_errors = 0;
  bit drain = 0;

  function automatic logic [WO-1:0] ref_sum();
    logic [WO-1:0] s = '0;
    foreach (in[i]) s += WO'(in[i]);
    return s;
  endfunction

  function automatic logic [W-1:0] pick_value();
    logic [W-1:0] r;
    case ($urandom_range(0, 9))
      0:       return '0;
      1:       return '1;
      default: begin foreach (r[i]) r[i] = $urandom_range(0, 1); return r; end
    endcase
  endfunction

  // Sink: random ready, forced high while draining.
  always @(posedge clk) begin
    #1 out_ready = drain ? 1'b1 : ($urandom_range(1, 100) <= P_OUT_READY);
  end

  // Monitor (samples just before the clock edge, driven values change 1 time unit after it).
  logic          prev_out_stall = 0, prev_in_stall = 0;
  logic [WO-1:0] prev_out = '0;
  logic [W-1:0]  prev_in [N];
  always @(posedge clk) if (rst_n) begin
    if (in_valid && in_ready)   sb.expect_item(ref_sum());
    if (out_valid && out_ready) sb.check_item(out);

    if (prev_out_stall && !(out_valid && out === prev_out)) begin
      proto_errors++; $error("stalled output changed or dropped");
    end
    if (prev_in_stall && !in_valid) begin
      proto_errors++; $error("TB bug: source dropped valid before accept");
    end
    prev_out_stall <= out_valid && !out_ready;
    prev_out       <= out;
    prev_in_stall  <= in_valid && !in_ready;
  end

  // Source: holds valid and data until accepted, then picks a new item (or idles).
  initial begin
    int  accepted;
    bit  acc;
    accepted = 0;
    foreach (in[i]) in[i] = '0;
    repeat (3) @(posedge clk);
    #1 rst_n = 1;
    while (accepted < NUM_TXNS) begin
      @(posedge clk);
      acc = in_valid && in_ready;
      if (acc) accepted++;
      #1;
      if (acc || !in_valid) begin
        in_valid = ($urandom_range(1, 100) <= P_IN_VALID);
        foreach (in[i]) in[i] = pick_value();
      end
    end
    in_valid = 0;
    drain = 1;
    repeat (4 * (PIPE_STAGES + 4)) @(posedge clk);
    if (sb.passed() && proto_errors == 0)
      $display("PASS HS N=%0d W=%0d S=%0d PLACE=%s (%0d checked)", N, W, PIPE_STAGES, PLACE, sb.n_checked);
    else
      $display("FAIL HS N=%0d W=%0d S=%0d PLACE=%s (%0d sb errors, %0d protocol errors, %0d left)",
               N, W, PIPE_STAGES, PLACE, sb.n_errors, proto_errors, sb.expq.size());
    done = 1;
  end
endmodule
