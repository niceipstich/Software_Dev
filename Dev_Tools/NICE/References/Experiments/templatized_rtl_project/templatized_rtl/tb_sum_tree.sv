// tb_sum_tree.sv - self-checking testbench for sum_tree_pipe and sum_tree_radix.
// Every parameter is overridable, and the one testbench is valid for every legal
// configuration because the expected latency is simply PIPE_STAGES.
//   TREE = 0 : sum_tree_pipe      TREE = 1 : sum_tree_radix (uses RADIX)
module tb_sum_tree #(
  parameter int    N           = 13,
  parameter int    W           = 8,
  parameter int    PIPE_STAGES = 2,
  parameter string PLACE       = "BALANCED",
  parameter int    TREE        = 0,
  parameter int    RADIX       = 4,
  parameter int    NUM_TXNS    = 2000
)(output bit done);
  localparam int WO = W + ((N > 1) ? $clog2(N) : 0);

  logic clk = 0, rst_n = 0;
  always #5 clk = ~clk;

  logic          in_valid;
  logic [W-1:0]  in [N];
  logic          out_valid;
  logic [WO-1:0] out;

  if (TREE == 0) begin : g_dut
    sum_tree_pipe #(.N(N), .W(W), .PIPE_STAGES(PIPE_STAGES), .PLACE(PLACE)) dut (.*);
  end else begin : g_dut
    sum_tree_radix #(.N(N), .W(W), .RADIX(RADIX), .PIPE_STAGES(PIPE_STAGES), .PLACE(PLACE)) dut (.*);
  end

  // Reference: a plain behavioural sum, expected PIPE_STAGES cycles later.
  typedef struct { bit v; logic [WO-1:0] d; } tok_t;
  tok_t hist [$];
  int   errors  = 0;
  int   checked = 0;

  function automatic logic [WO-1:0] ref_sum();
    logic [WO-1:0] s = '0;
    foreach (in[i]) s += WO'(in[i]);
    return s;
  endfunction

  // Bias towards values that stress the widest sum (all ones, zero).
  function automatic logic [W-1:0] pick_value();
    logic [W-1:0] r;
    case ($urandom_range(0, 9))
      0:       return '0;
      1:       return '1;
      default: begin
        foreach (r[i]) r[i] = $urandom_range(0, 1);     // random for any W, also W > 32
        return r;
      end
    endcase
  endfunction

  // Check on the falling edge: the input from PIPE_STAGES cycles ago must appear now.
  always @(negedge clk) begin
    tok_t e;
    hist.push_front('{in_valid, ref_sum()});
    if (hist.size() > PIPE_STAGES) begin
      e = hist[PIPE_STAGES];
      checked++;
      if (out_valid !== e.v || (e.v && out !== e.d)) begin
        errors++;
        $error("N=%0d W=%0d S=%0d: valid exp %0b got %0b, data exp %0h got %0h",
               N, W, PIPE_STAGES, e.v, out_valid, e.d, out);
      end
      if (hist.size() > PIPE_STAGES + 1) void'(hist.pop_back());
    end
  end

  initial begin
    in_valid = 0;
    foreach (in[i]) in[i] = '0;
    repeat (3) @(posedge clk);
    #1 rst_n = 1;
    repeat (NUM_TXNS) begin
      @(posedge clk); #1;
      in_valid = ($urandom_range(0, 3) != 0);          // about 75% duty with gaps
      foreach (in[i]) in[i] = pick_value();
    end
    repeat (PIPE_STAGES + 2) begin @(posedge clk); #1 in_valid = 0; end   // drain
    if (errors == 0 && checked > 0)
      $display("PASS N=%0d W=%0d S=%0d PLACE=%s TREE=%0d (%0d checked)", N, W, PIPE_STAGES, PLACE, TREE, checked);
    else
      $display("FAIL N=%0d W=%0d S=%0d PLACE=%s TREE=%0d (%0d errors)", N, W, PIPE_STAGES, PLACE, TREE, errors);
    done = 1;
  end
endmodule
