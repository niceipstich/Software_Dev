// sb_pkg.sv - a parameterized, in-order scoreboard (plain SystemVerilog, no UVM).
//   T               : item type (any packed type or int); compared with !==
//   MAX_OUTSTANDING : most items that may be in flight; exceeding it is an error
//                     (set it to the design's capacity and the scoreboard also
//                     checks "no more items in the pipe than stages")
// A class has no elaboration-time generate, so its parameter constraints are
// checked in the constructor and fail the simulation immediately.
package sb_pkg;

  class inorder_scoreboard #(type T = logic [7:0], int MAX_OUTSTANDING = 1024);
    T            expq [$];
    int unsigned n_expected = 0;
    int unsigned n_checked  = 0;
    int unsigned n_errors   = 0;
    string       name;

    function new(string name = "sb");
      this.name = name;
      if ($bits(T) < 1)
        $fatal(1, "%s: T has no bits", name);
      if (MAX_OUTSTANDING < 1)
        $fatal(1, "%s: MAX_OUTSTANDING=%0d must be >= 1", name, MAX_OUTSTANDING);
    endfunction

    // The reference model's expectation for an accepted input.
    function void expect_item(T t);
      if (expq.size() >= MAX_OUTSTANDING) begin
        n_errors++;
        $error("%s: more than %0d items in flight", name, MAX_OUTSTANDING);
      end else begin
        expq.push_back(t);
        n_expected++;
      end
    endfunction

    // Called for every delivered output, in delivery order.
    function void check_item(T got);
      T exp;
      if (expq.size() == 0) begin
        n_errors++;
        $error("%s: output %0h delivered with nothing expected", name, got);
        return;
      end
      exp = expq.pop_front();
      n_checked++;
      if (got !== exp) begin
        n_errors++;
        $error("%s: mismatch, expected %0h got %0h", name, exp, got);
      end
    endfunction

    function bit drained();
      return expq.size() == 0;
    endfunction

    function bit passed();
      return n_errors == 0 && drained() && n_checked > 0;
    endfunction
  endclass

endpackage
