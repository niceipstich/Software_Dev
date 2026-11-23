# Interface policy (read by the agent through lookup_policy)

- A handshake interface has a data port, a valid port and a ready port that share one prefix.
- The valid and data ports go the same direction; the ready port goes the opposite way.
- Ports with the same prefix before the first underscore (s_data, s_valid, s_ready) are one candidate interface.
- clk and reset ports belong to no interface; leave them ungrouped.
- Example: s_data, s_valid, s_ready form interface "s" with roles data, valid, ready.
