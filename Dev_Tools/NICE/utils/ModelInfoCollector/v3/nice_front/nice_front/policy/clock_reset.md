Clock ports (clk, clock, names ending in _clk) and reset ports (rst, reset, rst_n, resetn, names ending in _rst_n) belong to no interface. Leave them ungrouped.

A module with several clocks has one clock per clock domain. Ports that are synchronous to a clock still do not become part of a clock interface.