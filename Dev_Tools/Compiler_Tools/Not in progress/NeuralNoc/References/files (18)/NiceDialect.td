//===- NiceDialect.td - NICE dialect definition ------------*- tablegen -*-===//
//
// Design sketch: check against the MLIR/CIRCT version you build with.
//
//===----------------------------------------------------------------------===//

#ifndef NICE_DIALECT
#define NICE_DIALECT

include "mlir/IR/DialectBase.td"

def Nice_Dialect : Dialect {
  let name = "nice";
  let summary = "Interface-level SoC connectivity IR for NICE";
  let description = [{
    The nice dialect describes IP black boxes, bus interfaces, instances and
    interface-level connections. It is lowered progressively:

      nice (interface level)
        -> nice (port level, after interface expansion)
        -> CIRCT hw dialect (netlist) -> Verilog

    IP bodies are never needed: IPs are declared only by their ports.
  }];
  let cppNamespace = "::nice";

  // Types are declared in NiceTypes.td; this generates parse/print hooks.
  let useDefaultTypePrinterParser = 1;
}

#endif // NICE_DIALECT
