AXI4 has five channels: AW (write address), W (write data), B (write response), AR (read address) and R (read data). Each channel has its own valid and ready, so each channel is its own interface, not one big interface.

AXI port names usually start with the channel letters, such as awvalid, awready, awaddr, wdata, wvalid, bresp, arvalid, rdata. When the names have no underscore, the prefix rule finds nothing; use the channel letters instead.

AXI-Lite has the same five channels with fewer ports: no burst ports such as len, size, burst or id.