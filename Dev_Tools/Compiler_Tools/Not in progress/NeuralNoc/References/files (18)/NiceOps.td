//===- NiceOps.td - NICE dialect operations -----------------*- tablegen -*-===//
//
// Design sketch, NOT compiled against a specific MLIR version. Run
// mlir-tblgen early and fix syntax drift against your LLVM/CIRCT checkout.
//
//===----------------------------------------------------------------------===//

#ifndef NICE_OPS
#define NICE_OPS

include "mlir/IR/OpBase.td"
include "mlir/IR/SymbolInterfaces.td"
include "Nice/NiceDialect.td"
include "Nice/NiceTypes.td"

class Nice_Op<string mnemonic, list<Trait> traits = []>
    : Op<Nice_Dialect, mnemonic, traits>;

//===----------------------------------------------------------------------===//
// Interface definitions
//===----------------------------------------------------------------------===//

def Nice_InterfaceOp : Nice_Op<"interface",
    [Symbol, SymbolTable, SingleBlock, NoTerminator]> {
  let summary = "Bus/interface definition: a named list of signals";
  let description = [{
    ```mlir
    nice.interface @axi_lite {
      nice.signal "awvalid" : i1 dir master_out
      nice.signal "awready" : i1 dir master_in
    }
    ```
    Verifier (C++): signal names unique within the interface.
  }];
  let arguments = (ins SymbolNameAttr:$sym_name);
  let regions = (region SizedRegion<1>:$body);
  let assemblyFormat = "$sym_name attr-dict-with-keyword $body";
  let hasVerifier = 1;
}

def Nice_SignalOp : Nice_Op<"signal", [HasParent<"InterfaceOp">]> {
  let summary = "One signal of an interface";
  let arguments = (ins StrAttr:$name,
                       TypeAttrOf<AnyType>:$type,
                       Nice_SignalDir:$dir);
  let assemblyFormat = "$name `:` $type `dir` $dir attr-dict";
  // Verifier (C++): width must be known (reject unsized/dynamic types).
  let hasVerifier = 1;
}

//===----------------------------------------------------------------------===//
// IP black boxes
//===----------------------------------------------------------------------===//

def Nice_IPOp : Nice_Op<"ip",
    [Symbol, SymbolTable, SingleBlock, NoTerminator]> {
  let summary = "IP black box described only by its ports";
  let arguments = (ins SymbolNameAttr:$sym_name);
  let regions = (region SizedRegion<1>:$body);
  let assemblyFormat = "$sym_name attr-dict-with-keyword $body";
  // Verifier (C++): port names unique across iface_port and port ops.
  let hasVerifier = 1;
}

def Nice_IfacePortOp : Nice_Op<"iface_port",
    [HasParent<"IPOp">, DeclareOpInterfaceMethods<SymbolUserOpInterface>]> {
  let summary = "Interface-level port of an IP";
  let arguments = (ins StrAttr:$name,
                       FlatSymbolRefAttr:$iface,
                       Nice_Role:$role);
  let assemblyFormat = "$name `:` $iface `role` $role attr-dict";
  // verifySymbolUses (C++): $iface resolves to a nice.interface.
}

def Nice_PortOp : Nice_Op<"port", [HasParent<"IPOp">]> {
  let summary = "Plain port of an IP (clock, reset, irq, ...)";
  let arguments = (ins StrAttr:$name,
                       TypeAttrOf<AnyType>:$type,
                       Nice_PortDir:$dir);
  let assemblyFormat = "$name `:` $type `dir` $dir attr-dict";
}

//===----------------------------------------------------------------------===//
// SoC, hierarchy, instances, connections
//===----------------------------------------------------------------------===//

def Nice_SoCOp : Nice_Op<"soc",
    [Symbol, SingleBlock, NoTerminator]> {
  let summary = "Top-level SoC: instances, groups and connections";
  let arguments = (ins SymbolNameAttr:$sym_name);
  let regions = (region SizedRegion<1>:$body);
  let assemblyFormat = "$sym_name attr-dict-with-keyword $body";
  // Verifier (C++): instance names unique within this scope.
  let hasVerifier = 1;
}

def Nice_GroupOp : Nice_Op<"group",
    [ParentOneOf<["SoCOp", "GroupOp"]>, SingleBlock, NoTerminator]> {
  let summary = "User-defined hierarchy level";
  let description = [{
    Scoped region. Because the region is not isolated, values defined inside
    are not visible outside (SSA dominance). Open design decision: either
    keep connections inside the group, or add nice.yield to export instance
    handles, or switch to hierarchical path references.
  }];
  let arguments = (ins StrAttr:$name);
  let regions = (region SizedRegion<1>:$body);
  let assemblyFormat = "$name attr-dict-with-keyword $body";
  let hasVerifier = 1;
}

def Nice_InstanceOp : Nice_Op<"instance",
    [ParentOneOf<["SoCOp", "GroupOp"]>,
     DeclareOpInterfaceMethods<SymbolUserOpInterface>]> {
  let summary = "Instance of an IP";
  let arguments = (ins FlatSymbolRefAttr:$ip, StrAttr:$inst_name);
  let results = (outs Nice_InstanceType:$result);
  let assemblyFormat =
      "$ip `name` $inst_name attr-dict `:` type($result)";
  let hasVerifier = 1; // result type's ip must equal $ip
  // verifySymbolUses (C++): $ip resolves to a nice.ip.
}

def Nice_ConnectOp : Nice_Op<"connect",
    [ParentOneOf<["SoCOp", "GroupOp"]>,
     DeclareOpInterfaceMethods<SymbolUserOpInterface>]> {
  let summary = "Interface-level connection between two instance ports";
  let description = [{
    ```mlir
    nice.connect %c["m0"], %u["s0"]
        : !nice.instance<@cpu>, !nice.instance<@uart>
    ```
    verifySymbolUses (C++), the core check of the dialect:
      1. Each port name resolves to an iface_port of the instance's IP.
      2. Both ports reference the same nice.interface.
      3. Roles are complementary (master <-> slave).
  }];
  let arguments = (ins Nice_InstanceType:$lhs, StrAttr:$lhs_port,
                       Nice_InstanceType:$rhs, StrAttr:$rhs_port);
  let assemblyFormat =
      "$lhs `[` $lhs_port `]` `,` $rhs `[` $rhs_port `]` attr-dict "
      "`:` type($lhs) `,` type($rhs)";
}

#endif // NICE_OPS
