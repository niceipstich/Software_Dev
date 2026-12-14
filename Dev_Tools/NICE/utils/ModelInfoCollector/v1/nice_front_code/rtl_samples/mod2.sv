module mod2 #(parameter W = 8) (
  input  logic          clk,
  input  logic [W-1:0]  s_data,
  input  logic          s_valid,
  output logic          s_ready,
  output logic [W-1:0]  m_data,
  output logic          m_valid,
  input  logic          m_ready
);
  logic [W-1:0] hold;
  assign s_ready = m_ready;
  assign m_data  = hold;
  always_ff @(posedge clk) begin
    hold    <= s_data;
    m_valid <= s_valid;
  end
endmodule
