// tb_wrappers.sv - thin tops around the testbenches.
//   tb_single / tb_single_hs : one configuration, driven by simulator -G overrides (sweep.py)
//   tb_sweep                 : many configurations elaborated side by side in ONE simulation

module tb_single #(
  parameter int    N = 13, W = 8, PIPE_STAGES = 2,
  parameter string PLACE = "BALANCED",
  parameter int    TREE = 0, RADIX = 4
);
  bit done;
  tb_sum_tree #(.N(N), .W(W), .PIPE_STAGES(PIPE_STAGES), .PLACE(PLACE), .TREE(TREE), .RADIX(RADIX)) t (.done);
  initial begin wait (done); $finish; end
endmodule

module tb_single_hs #(
  parameter int    N = 13, W = 8, PIPE_STAGES = 2,
  parameter string PLACE = "BALANCED"
);
  bit done;
  tb_sum_tree_hs #(.N(N), .W(W), .PIPE_STAGES(PIPE_STAGES), .PLACE(PLACE)) t (.done);
  initial begin wait (done); $finish; end
endmodule

module tb_sweep;
  localparam int NCFG = 10;
  // N, W, PIPE_STAGES
  localparam int CFG [NCFG][3] = '{
    '{1, 8, 0},  '{2, 8, 1},  '{3, 8, 2},   '{8, 16, 3},  '{13, 8, 2},
    '{16, 8, 7}, '{17, 32, 5}, '{64, 8, 6}, '{100, 1, 4}, '{5, 33, 0}
  };
  bit [NCFG-1:0] done_pipe, done_rdx, done_hs;

  for (genvar c = 0; c < NCFG; c++) begin : g_cfg
    tb_sum_tree    #(.N(CFG[c][0]), .W(CFG[c][1]), .PIPE_STAGES(CFG[c][2]))                    t_pipe (.done(done_pipe[c]));
    tb_sum_tree    #(.N(CFG[c][0]), .W(CFG[c][1]), .PIPE_STAGES(CFG[c][2]), .TREE(1), .RADIX(4)) t_rdx  (.done(done_rdx[c]));
    tb_sum_tree_hs #(.N(CFG[c][0]), .W(CFG[c][1]), .PIPE_STAGES(CFG[c][2]))                    t_hs   (.done(done_hs[c]));
  end

  initial begin
    wait (&done_pipe && &done_rdx && &done_hs);
    $finish;
  end
endmodule
