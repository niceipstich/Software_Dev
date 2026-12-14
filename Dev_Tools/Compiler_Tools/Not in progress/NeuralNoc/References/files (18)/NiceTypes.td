//===- NiceTypes.td - NICE enums and types ------------------*- tablegen -*-===//

#ifndef NICE_TYPES
#define NICE_TYPES

include "mlir/IR/AttrTypeBase.td"
include "mlir/IR/EnumAttr.td"
include "Nice/NiceDialect.td"

//===----------------------------------------------------------------------===//
// Enums
//===----------------------------------------------------------------------===//

// Direction of an interface signal, defined relative to the MASTER side.
// A slave sees the opposite direction.
def Nice_SignalDir : I32EnumAttr<"SignalDir",
    "signal direction relative to the master side",
    [
      I32EnumAttrCase<"MasterOut", 0, "master_out">,
      I32EnumAttrCase<"MasterIn",  1, "master_in">,
    ]> {
  let cppNamespace = "::nice";
}

// Role an IP plays on an interface port.
def Nice_Role : I32EnumAttr<"Role", "role on an interface",
    [
      I32EnumAttrCase<"Master", 0, "master">,
      I32EnumAttrCase<"Slave",  1, "slave">,
    ]> {
  let cppNamespace = "::nice";
}

// Direction of a plain (non-interface) port.
def Nice_PortDir : I32EnumAttr<"PortDir", "plain port direction",
    [
      I32EnumAttrCase<"In",    0, "in">,
      I32EnumAttrCase<"Out",   1, "out">,
      I32EnumAttrCase<"InOut", 2, "inout">,
    ]> {
  let cppNamespace = "::nice";
}

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

class Nice_Type<string name, string typeMnemonic, list<Trait> traits = []>
    : TypeDef<Nice_Dialect, name, traits> {
  let mnemonic = typeMnemonic;
}

// Handle to an instance of a given IP: !nice.instance<@cpu>
def Nice_InstanceType : Nice_Type<"Instance", "instance"> {
  let summary = "Handle to an instance of a nice.ip";
  let parameters = (ins "::mlir::FlatSymbolRefAttr":$ip);
  let assemblyFormat = "`<` $ip `>`";
}

#endif // NICE_TYPES
