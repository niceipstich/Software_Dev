// sum_uvm_pkg.sv - the same checks as sb_pkg, written as parameterized UVM classes.
//
// STATUS: written against the UVM-1.2 API but NOT compiled in the environment
// where this project was prepared (no UVM library or UVM-capable simulator was
// available). Treat it as a starting point and expect to fix small API details.
//
// Parameters are class parameters, so they are validated in build_phase
// (classes have no elaboration-time generate) and the sum/width formulas are
// derived from N and W in exactly one place, here, independent of the RTL.
`include "uvm_macros.svh"

package sum_uvm_pkg;
  import uvm_pkg::*;

  // Analysis-imp declarations must live at package scope, before the class.
  `uvm_analysis_imp_decl(_in)
  `uvm_analysis_imp_decl(_out)

  // ---- stimulus item: N inputs of W bits ----
  class sum_txn #(int N = 8, int W = 8) extends uvm_sequence_item;
    localparam int WO = W + ((N > 1) ? $clog2(N) : 0);
    typedef sum_txn #(N, W) this_t;
    `uvm_object_param_utils(sum_txn #(N, W))

    rand bit [W-1:0] vals [N];

    // Mix in the values that stress the widest sum.
    constraint c_corners {
      foreach (vals[i]) vals[i] dist { '0 := 1, '1 := 1, [0 : (1 << (W > 31 ? 31 : W)) - 1] :/ 8 };
    }

    function new(string name = "sum_txn");
      super.new(name);
    endfunction

    function bit [WO-1:0] expected_sum();
      bit [WO-1:0] s = '0;
      foreach (vals[i]) s += WO'(vals[i]);
      return s;
    endfunction
  endclass

  // ---- observed result ----
  class sum_res #(int WO = 8) extends uvm_object;
    `uvm_object_param_utils(sum_res #(WO))
    bit [WO-1:0] value;
    function new(string name = "sum_res");
      super.new(name);
    endfunction
  endclass

  // ---- scoreboard ----
  class sum_scoreboard #(int N = 8, int W = 8, int MAX_OUTSTANDING = 16) extends uvm_scoreboard;
    localparam int WO = W + ((N > 1) ? $clog2(N) : 0);
    typedef sum_txn #(N, W)  txn_t;
    typedef sum_res #(WO)    res_t;
    typedef sum_scoreboard #(N, W, MAX_OUTSTANDING) this_t;
    `uvm_component_param_utils(sum_scoreboard #(N, W, MAX_OUTSTANDING))

    uvm_analysis_imp_in  #(txn_t, this_t) in_imp;
    uvm_analysis_imp_out #(res_t, this_t) out_imp;

    bit [WO-1:0] expq [$];
    int unsigned n_checked;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      // Class-level parameter constraints (the UVM analogue of $fatal in generate scope).
      if (N < 1)               `uvm_fatal("PARAM", $sformatf("N=%0d must be >= 1", N))
      if (W < 1)               `uvm_fatal("PARAM", $sformatf("W=%0d must be >= 1", W))
      if (MAX_OUTSTANDING < 1) `uvm_fatal("PARAM", $sformatf("MAX_OUTSTANDING=%0d must be >= 1", MAX_OUTSTANDING))
      in_imp  = new("in_imp",  this);
      out_imp = new("out_imp", this);
    endfunction

    // monitor on the input side: accepted transactions
    function void write_in(txn_t t);
      if (expq.size() >= MAX_OUTSTANDING)
        `uvm_error("SB", $sformatf("more than %0d items in flight", MAX_OUTSTANDING))
      else
        expq.push_back(t.expected_sum());
    endfunction

    // monitor on the output side: delivered results
    function void write_out(res_t r);
      bit [WO-1:0] exp;
      if (expq.size() == 0) begin
        `uvm_error("SB", $sformatf("unexpected output %0h", r.value))
        return;
      end
      exp = expq.pop_front();
      n_checked++;
      if (r.value !== exp)
        `uvm_error("SB", $sformatf("mismatch: expected %0h got %0h", exp, r.value))
    endfunction

    function void check_phase(uvm_phase phase);
      super.check_phase(phase);
      if (expq.size() != 0)
        `uvm_error("SB", $sformatf("%0d expected items never delivered", expq.size()))
      if (n_checked == 0)
        `uvm_error("SB", "no outputs were checked (vacuous pass)")
    endfunction
  endclass

endpackage

// Using it from an environment (sketch): the SAME parameters configure the DUT
// instance, the monitors and the scoreboard, so a mismatch cannot creep in.
//
//   localparam int N = 13, W = 8, S = 2;
//   sum_scoreboard #(N, W, S + 2) sb;
//   ...
//   sb = sum_scoreboard #(N, W, S + 2)::type_id::create("sb", this);
//   in_mon.ap.connect(sb.in_imp);
//   out_mon.ap.connect(sb.out_imp);
