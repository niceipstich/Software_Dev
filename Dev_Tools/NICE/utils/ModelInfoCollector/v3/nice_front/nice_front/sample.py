"""sample.py - the built-in sample RTL, used when you run the tool with no files."""  # what this file holds
import tempfile  # a scratch folder for the sample files
from pathlib import Path  # path handling

SAMPLE = {"mod2.sv": """module mod2 #(parameter W = 8) (
  input  logic clk, input  logic [W-1:0] s_data, input  logic s_valid, output logic s_ready,
  output logic [W-1:0] m_data, output logic m_valid, input  logic m_ready);
  logic [W-1:0] hold;
  assign s_ready = m_ready;
  assign m_data  = hold;
  always_ff @(posedge clk) begin hold <= s_data; m_valid <= s_valid; end
endmodule
""", "top.sv": """module mod1 (input logic [7:0] a, output logic [7:0] b);
  assign b = a;
endmodule
module top (input logic clk, input logic [7:0] in_d, input logic in_v, output logic in_r,
            output logic [7:0] out_d, output logic out_v, input logic out_r);
  logic [7:0] mid;
  mod1 A (.a(in_d), .b(mid));
  mod2 #(.W(8)) B (.clk(clk), .s_data(mid), .s_valid(in_v), .s_ready(in_r),
                  .m_data(out_d), .m_valid(out_v), .m_ready(out_r));
endmodule
"""}  # built-in sample RTL


def write_sample():  # write the sample files to a scratch folder
    tmp = Path(tempfile.mkdtemp(prefix="nice_front_sample_"))  # scratch folder
    for name, text in SAMPLE.items():  # write each sample file
        (tmp / name).write_text(text)  # file on disk
    return tmp, [tmp / "top.sv", tmp / "mod2.sv"], "top"  # folder, RTL files, top module name
