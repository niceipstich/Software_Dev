#include "IR.h"

static const std::string& check_name(const std::string& name) {
    bool ok = !name.empty() && (std::isalpha((unsigned char)name[0]) || name[0] == '_');
    for (char c : name) ok = ok && (std::isalnum((unsigned char)c) || c == '_');
    if (!ok) throw std::runtime_error("invalid name '" + name + "'");
    if (RESERVED_KEYWORDS.count(name))
        throw std::runtime_error("'" + name + "' is a reserved keyword");
    return name;
}

Module& make_module(Modules& mods, const std::string& name) {
    check_name(name);
    if (mods.count(name)) throw std::runtime_error("duplicate module '" + name + "'");
    Module m;
    m.name = name;
    return mods[name] = std::move(m);
}

Module& make_design(Modules& mods) {
    if (mods.count("Design")) throw std::runtime_error("duplicate module 'Design'");
    Module m;
    m.name = "Design";
    return mods["Design"] = std::move(m);
}

void make_param(Module& mod, const std::string& name,
                const std::optional<std::string>& default_value) {
    check_name(name);
    for (const Param& p : mod.params)
        if (p.name == name) throw std::runtime_error("duplicate param '" + name + "' in " + mod.name);
    mod.params.push_back(Param{name, default_value});
}

Interface& make_interface(Module& mod, const std::string& name) {
    check_name(name);
    if (mod.interfaces.count(name))
        throw std::runtime_error("duplicate interface '" + name + "' in " + mod.name);
    Interface i;
    i.name = name;
    return mod.interfaces[name] = std::move(i);
}

void make_port(Interface& ifce, const std::string& name, Direction dir, int width,
               const std::optional<uint64_t>& default_value) {
    check_name(name);
    for (const Port& p : ifce.ports)
        if (p.name == name) throw std::runtime_error("duplicate port '" + name + "' in " + ifce.name);
    ifce.ports.push_back(Port{name, dir, width, default_value});
}

Instance& make_instance(Modules& mods, Module& owner,
                        const std::string& module_name, const std::string& inst_name) {
    check_name(inst_name);
    auto it = mods.find(module_name);
    if (it == mods.end())
        throw std::runtime_error("instance '" + inst_name + "' of unknown module '" + module_name + "'");
    for (const Instance& i : owner.instances)
        if (i.name == inst_name) throw std::runtime_error("duplicate instance '" + inst_name + "'");
    Instance inst;
    inst.name = inst_name;
    inst.parent_module = &it->second;
    inst.owner = &owner;
    owner.instances.push_back(std::move(inst));
    return owner.instances.back();  // valid until the next make_instance on this owner
}

void set_instance_param(Instance& inst, const std::string& name, const std::string& value) {
    inst.params[name] = value;
}

void make_connect(Instance& inst, const std::string& src, const std::string& dst) {
    inst.connectivity.push_back(Connect{src, dst, ConnectType::Net});
}

void make_expose(Instance& inst, const std::string& src, const std::string& alias) {
    inst.connectivity.push_back(Connect{src, alias, ConnectType::Expose});
}

void make_group(Module& mod, const std::string& name, const std::vector<std::string>& children) {
    check_name(name);
    mod.groups.push_back(Group{name, children});
}

const Interface* find_interface(const Modules& mods, const std::string& name) {
    for (const auto& [mod_name, mod] : mods) {
        auto it = mod.interfaces.find(name);
        if (it != mod.interfaces.end()) return &it->second;
    }
    return nullptr;
}

std::vector<std::string> validate(const Modules& mods) {
    std::vector<std::string> errors;
    for (const auto& [mod_name, mod] : mods) {
        for (const Instance& inst : mod.instances) {
            for (const Connect& c : inst.connectivity) {
                if (!find_interface(mods, c.src))
                    errors.push_back(mod.name + "." + inst.name + ": connect references unknown interface '" + c.src + "'");
                if (c.type == ConnectType::Net && !find_interface(mods, c.dst))
                    errors.push_back(mod.name + "." + inst.name + ": connect references unknown interface '" + c.dst + "'");
            }
        }
        for (const Group& g : mod.groups)
            for (const std::string& ch : g.children) {
                bool found = false;
                for (const Instance& i : mod.instances) found = found || i.name == ch;
                if (!found) errors.push_back(mod.name + ": group '" + g.name + "' has unknown child '" + ch + "'");
            }
    }
    return errors;
}

void dump(const Modules& mods, std::ostream& os) {
    for (const auto& [mod_name, m] : mods) {
        os << "module " << m.name << "\n";
        for (const auto& p : m.params)
            os << "  param " << p.name << (p.default_value ? " = " + *p.default_value : "") << "\n";
        for (const auto& [in, i] : m.interfaces) {
            os << "  interface " << i.name << "\n";
            for (const auto& p : i.ports) {
                os << "    port " << p.name << " "
                   << (p.direction == Direction::Input ? "input" : "output")
                   << " width " << p.width;
                if (p.default_value) os << " default 0x" << std::hex << *p.default_value << std::dec;
                os << "\n";
            }
        }
        for (const auto& inst : m.instances) {
            os << "  instance " << inst.parent_module->name << " " << inst.name << "\n";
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
