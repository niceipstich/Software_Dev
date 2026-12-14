module mod1 (input logic [7:0] a, output logic [7:0] b);
  assign b = a;
endmodule
module top (input logic clk, input logic [7:0] in_d, input logic in_v, output logic in_r,
            output logic [7:0] out_d, output logic out_v, input logic out_r);
  logic [7:0] mid;
  mod1 A (.a(in_d), .b(mid));
  mod2 #(.W(8)) B (.clk(clk), .s_data(mid), .s_valid(in_v), .s_ready(in_r),
                  .m_data(out_d), .m_valid(out_v), .m_ready(out_r));
endmodule
