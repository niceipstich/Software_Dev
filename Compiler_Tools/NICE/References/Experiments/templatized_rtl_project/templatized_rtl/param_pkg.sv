// param_pkg.sv - constant helper functions shared by all templatized modules.
// Every function here is safe to call from a parameter expression
// (pure, no side effects, always terminates, even for illegal inputs).
package param_pkg;

  function automatic bit is_pow2(int unsigned n);
    return (n != 0) && ((n & (n - 1)) == 0);
  endfunction

  // $clog2 that never returns 0 (useful for index widths of 1-entry structures).
  function automatic int clog2_safe(int unsigned n);
    return (n <= 1) ? 1 : $clog2(n);
  endfunction

  function automatic int unsigned round_up_pow2(int unsigned n);
    return (n <= 1) ? 1 : (1 << $clog2(n));
  endfunction

  function automatic int unsigned ceil_div(int unsigned a, int unsigned b);
    return (b == 0) ? 0 : (a + b - 1) / b;
  endfunction

  // base**exp for small non-negative exponents.
  function automatic int ipow(int base, int exp);
    int r = 1;
    for (int i = 0; i < exp; i++) r *= base;
    return r;
  endfunction

  // ceil(log_radix(n)): number of tree levels needed to reduce n leaves.
  // Guards radix < 2 (would loop forever) so that a bad parameter reaches
  // the $fatal check instead of hanging the elaborator.
  function automatic int clog_r(int n, int radix);
    int levels = 0;
    int cap    = 1;
    if (radix < 2 || n < 1) return 0;
    while (cap < n) begin
      cap *= radix;
      levels++;
    end
    return levels;
  endfunction

  // Spread 'stages' registers as evenly as possible over 'levels' tree levels.
  // True if a register belongs after level 'lvl' (1..levels). Needs 0 < stages <= levels.
  function automatic bit balanced_reg_at(int lvl, int levels, int stages);
    if (levels <= 0 || stages <= 0) return 1'b0;
    return (lvl * stages) / levels > ((lvl - 1) * stages) / levels;
  endfunction

endpackage
