// IR.cpp
// INTENT: the "Design model" builders plus a small validator and a text dumper.
//         In the spec this corresponds to DesignBuilder (add_module / add_interface / add_port /
//         add_instance / add_connect, LLD "Build and lookup interfaces") and to Module 2 (validate).
//         This prototype uses pointers and std::map/containers; the LLD spec prefers integer ids and
//         tables - that is the main gap between this code and the target design.
#include "IR.h"  // Modules, Module, Param, Interface, Port, Instance, Connect, Group, RESERVED_KEYWORDS, Direction...

// Validates an identifier and returns it. Spec: ident := [A-Za-z_][A-Za-z0-9_]*, not a Verilog keyword (E_PORT_TYPE "bad identifier").
// INTENT: stop bad names early so they can never reach the RTL printer.
static const std::string& check_name(const std::string& name) {
    bool ok = !name.empty() && (std::isalpha((unsigned char)name[0]) || name[0] == '_');  // first char: letter or underscore
    for (char c : name) ok = ok && (std::isalnum((unsigned char)c) || c == '_');           // every char: alnum or underscore
    if (!ok) throw std::runtime_error("invalid name '" + name + "'");                     // reject; caller (reader) adds the line number
    if (RESERVED_KEYWORDS.count(name))                                                     // set of reserved words (e.g. Verilog keywords)
        throw std::runtime_error("'" + name + "' is a reserved keyword");
    return name;  // return the name so callers can use check_name(x) inline
    // NOTE: the spec also forbids "__" in names (reserved for wire names <inst>__<port>); not checked here.
}

// Creates a module. Spec: ModuleRec name unique in the design (E_NAME_COLLISION).
Module& make_module(Modules& mods, const std::string& name) {
    check_name(name);  // valid identifier, not reserved
    if (mods.count(name)) throw std::runtime_error("duplicate module '" + name + "'");  // uniqueness by name
    Module m;          // build the record locally
    m.name = name;
    return mods[name] = std::move(m);  // insert and return a reference to the stored module
}

// Creates the special implicit top module "Design" (spec: Design is the implicit top module, [DECISION]).
// It skips check_name because "Design" may itself be on the reserved list.
Module& make_design(Modules& mods) {
    if (mods.count("Design")) throw std::runtime_error("duplicate module 'Design'");  // only one Design block allowed
    Module m;
    m.name = "Design";
    return mods["Design"] = std::move(m);
}

// Adds a module parameter with an optional default (a parameterised module, beyond the six spec commands).
void make_param(Module& mod, const std::string& name,
                const std::optional<std::string>& default_value) {
    check_name(name);
    for (const Param& p : mod.params)  // linear scan: params per module are few
        if (p.name == name) throw std::runtime_error("duplicate param '" + name + "' in " + mod.name);
    mod.params.push_back(Param{name, default_value});  // append in input order (spec: tables keep creation order)
}

// Adds an interface to a module. Spec: InterfaceRec name unique in its module.
Interface& make_interface(Module& mod, const std::string& name) {
    check_name(name);
    if (mod.interfaces.count(name))
        throw std::runtime_error("duplicate interface '" + name + "' in " + mod.name);
    Interface i;
    i.name = name;
    return mod.interfaces[name] = std::move(i);  // NOTE: std::map sorts by name, not input order (spec wants creation order)
}

// Adds a port to an interface. Spec: PortRec name, dir, width, optional default (outputs only).
void make_port(Interface& ifce, const std::string& name, Direction dir, int width,
               const std::optional<uint64_t>& default_value) {
    check_name(name);
    for (const Port& p : ifce.ports)  // port names unique within the interface
        if (p.name == name) throw std::runtime_error("duplicate port '" + name + "' in " + ifce.name);
    ifce.ports.push_back(Port{name, dir, width, default_value});  // append in declaration order
    // NOTE: the spec's tool-name rule <interface>_<name> (ifce1_a) and the rtl name are not applied yet.
}

// Adds an instance to an owner module and links it to the module it instantiates.
// Spec: InstanceRec name unique in its parent; the instantiated module must exist.
Instance& make_instance(Modules& mods, Module& owner,
                        const std::string& module_name, const std::string& inst_name) {
    check_name(inst_name);
    auto it = mods.find(module_name);  // look up the module being instantiated
    if (it == mods.end())
        throw std::runtime_error("instance '" + inst_name + "' of unknown module '" + module_name + "'");  // spec: E_UNKNOWN_REF
    for (const Instance& i : owner.instances)  // instance names unique within the owner
        if (i.name == inst_name) throw std::runtime_error("duplicate instance '" + inst_name + "'");  // spec: E_NAME_COLLISION
    Instance inst;
    inst.name = inst_name;
    inst.parent_module = &it->second;  // pointer to the instantiated module (spec: "InstanceRec.module")
    inst.owner = &owner;               // pointer to the module that contains the instance
    owner.instances.push_back(std::move(inst));
    return owner.instances.back();  // valid until the next make_instance on this owner
    // (a vector reallocation would invalidate it, so the reader must finish with it before the next call)
}

// Records a parameter override on an instance (later value for the same name wins).
void set_instance_param(Instance& inst, const std::string& name, const std::string& value) {
    inst.params[name] = value;
}

// Records an interface-to-interface connection stated inside the instance's connectivity block.
// Spec: ConnectRec kind=interface, later expanded to an IfConn by Module 3.
void make_connect(Instance& inst, const std::string& src, const std::string& dst) {
    inst.connectivity.push_back(Connect{src, dst, ConnectType::Net});
}

// Records an "expose" connection: the interface goes out through the scope boundary under an alias.
// Spec: ConnectRec kind=expose, becomes an ExposeConn.
void make_expose(Instance& inst, const std::string& src, const std::string& alias) {
    inst.connectivity.push_back(Connect{src, alias, ConnectType::Expose});  // dst field holds the alias for Expose
}

// Records a group of instances (Module 8 input). Children are checked later in validate().
void make_group(Module& mod, const std::string& name, const std::vector<std::string>& children) {
    check_name(name);
    mod.groups.push_back(Group{name, children});
}

// Finds an interface by name in ANY module (first match wins).
// NOTE: works only if interface names are globally unique; the spec's scope is per module (and per instance, OD-2).
const Interface* find_interface(const Modules& mods, const std::string& name) {
    for (const auto& [mod_name, mod] : mods) {
        auto it = mod.interfaces.find(name);
        if (it != mod.interfaces.end()) return &it->second;  // found: return a pointer to it
    }
    return nullptr;  // not found anywhere
}

// Validation pass: collects ALL errors instead of throwing (spec: Collecting Parameter / DiagSink, "stage collects all diagnostics").
// Spec Module 2: references must resolve (E_UNKNOWN_REF); Module 8: group children must exist (E_GROUP).
std::vector<std::string> validate(const Modules& mods) {
    std::vector<std::string> errors;
    for (const auto& [mod_name, mod] : mods) {
        for (const Instance& inst : mod.instances) {
            for (const Connect& c : inst.connectivity) {
                if (!find_interface(mods, c.src))  // the source interface must exist
                    errors.push_back(mod.name + "." + inst.name + ": connect references unknown interface '" + c.src + "'");
                if (c.type == ConnectType::Net && !find_interface(mods, c.dst))  // for -net the second end must exist too
                    errors.push_back(mod.name + "." + inst.name + ": connect references unknown interface '" + c.dst + "'");
                // for Expose, dst is only an alias, so it is deliberately not looked up
            }
        }
        for (const Group& g : mod.groups)
            for (const std::string& ch : g.children) {
                bool found = false;
                for (const Instance& i : mod.instances) found = found || i.name == ch;  // is the child a real instance here?
                if (!found) errors.push_back(mod.name + ": group '" + g.name + "' has unknown child '" + ch + "'");
            }
    }
    return errors;  // empty vector means valid
    // NOTE: not yet checked from the spec: duplicate connects (E_DUP_CONN), roles/E_DIRECTION, pairing (E_IFACE_PAIR), widths.
}

// Human-readable text dump of the model (a debug aid, similar in spirit to the spec's write-only JSON dump, Module 13).
void dump(const Modules& mods, std::ostream& os) {
    for (const auto& [mod_name, m] : mods) {
        os << "module " << m.name << "\n";
        for (const auto& p : m.params)
            os << "  param " << p.name << (p.default_value ? " = " + *p.default_value : "") << "\n";  // print "= default" only if present
        for (const auto& [in, i] : m.interfaces) {
            os << "  interface " << i.name << "\n";
            for (const auto& p : i.ports) {
                os << "    port " << p.name << " "
                   << (p.direction == Direction::Input ? "input" : "output")
                   << " width " << p.width;
                if (p.default_value) os << " default 0x" << std::hex << *p.default_value << std::dec;  // hex, then restore decimal output
                os << "\n";
            }
        }
        for (const auto& inst : m.instances) {
            os << "  instance " << inst.parent_module->name << " " << inst.name << "\n";  // "<module> <instance name>"
            for (const auto& [k, v] : inst.params) os << "    param " << k << " = " << v << "\n";
            for (const auto& c : inst.connectivity) {
                if (c.type == ConnectType::Net) os << "    connect " << c.src << " " << c.dst << " -net\n";
                else                            os << "    connect " << c.src << " -expose_as " << c.dst << "\n";
            }
        }
        for (const auto& g : m.groups) {
            os << "  group " << g.name << " children:";
            for (const auto& c : g.children) os << " " << c;
            os << "\n";
        }
    }
}
