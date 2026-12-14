// needed for IP-XACT
module mod2 -vlnv acme:ip:mod2:1.0 {
  Interface s -bus amba.com:AMBA4:AXI4Stream:r0p0_1 -mode slave {
    port tdata  -direction input  -width 8 -rtl s_data
    port tvalid -direction input  -width 1 -rtl s_valid
    port tready -direction output -width 1 -rtl s_ready
  }
}


// nice-design/1 | rtl_sha256 9f2c... | verified: leaf-pin equivalence
//# needed only for IP-XACT
Design {
  instance dma_engine u_dma
  instance sram_ctrl  u_mem
  instance axi_xbar   u_xbar
  group sub_a { u_dma u_mem }
  connectivity {
    connect u_dma.m_axi u_xbar.s0_axi -net
    connect u_xbar.m0_axi u_mem.s_axi -net
    connect u_dma.irq u_top_irq.in0 -net      ;# ad hoc, port level
    connect u_dma.clk clk -net                ;# top clock
  }
}