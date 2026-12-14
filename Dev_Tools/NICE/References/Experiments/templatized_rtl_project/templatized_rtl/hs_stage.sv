// hs_stage.sv - one elastic (valid/ready) pipeline register.
// Full throughput: a new item can enter every cycle while the output is draining.
// The ready path is combinational through the stage (in_ready depends on out_ready),
// so a long chain of stages makes a long ready path. Use a skid buffer or a
// ready-registering stage if that becomes critical.
module hs_stage #(
  parameter int BITS = 8
)(
  input  logic            clk, rst_n,
  input  logic            in_valid,
  output logic            in_ready,
  input  logic [BITS-1:0] in_data,
  output logic            out_valid,
  input  logic            out_ready,
  output logic [BITS-1:0] out_data
);
  if (BITS < 1) $fatal(1, "hs_stage: BITS=%0d must be >= 1", BITS);

  logic            v_q;
  logic [BITS-1:0] d_q;

  assign in_ready  = !v_q || out_ready;
  assign out_valid = v_q;
  assign out_data  = d_q;

  always_ff @(posedge clk or negedge rst_n)
    if (!rst_n)        v_q <= 1'b0;
    else if (in_ready) v_q <= in_valid;

  always_ff @(posedge clk)
    if (in_ready && in_valid) d_q <= in_data;
endmodule
