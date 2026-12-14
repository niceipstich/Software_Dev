// IR data model + the callback API that the reader calls.
// Build: g++ -std=c++17 -Wall -Wextra -o design main.cpp IR.cpp Reader.cpp
#pragma once
#include <cstdint>
#include <cctype>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

constexpr int UNEVALUATED_WIDTH = -1;  // port width not evaluated yet

// ---- Reserved keywords (add the rest here) ----
static const std::set<std::string> RESERVED_KEYWORDS = {
    "module", "Design", "instance", "connectivity", "connect", "Interface",
    "port", "InterfaceNet", "PortNet", "param", "group", "set",
};

enum class Direction { Input, Output };
enum class ConnectType { Net, Expose };

struct Port {
    std::string name;
    Direction direction = Direction::Input;
    int width = UNEVALUATED_WIDTH;
    std::optional<uint64_t> default_value;
};

struct PortNet      { std::string name; std::vector<Port> ports; };
struct InterfaceNet { std::string name; std::vector<Port> ports; };

struct Interface {
    std::string name;
    std::vector<Port> ports;
};

struct Param {
    std::string name;
    std::optional<std::string> default_value;  // "set param1" has none
};

struct Connect {
    std::string src;   // interface name
    std::string dst;   // interface name (Net) or exposed alias (Expose)
    ConnectType type = ConnectType::Net;
};

struct Module;  // forward

struct Instance {
    std::string name;
    Module* parent_module = nullptr;  // the module this is an instance of
    Module* owner = nullptr;          // the module that contains this instance
    std::map<std::string, std::string> params;  // param name -> value
    std::vector<Connect> connectivity;
};

struct Group {
    std::string name;
    std::vector<std::string> children;  // instance names
};

// 'Design' is just a Module named "Design".
struct Module {
    std::string name;
    std::string proto_name;
    std::vector<Param> params;
    std::map<std::string, Interface> interfaces;
    std::vector<Instance> instances;
    std::vector<Group> groups;
};

using Modules = std::map<std::string, Module>;  // references stay valid

struct Spec {
    std::string name;
    Modules basic_design_spec;
    Modules full_design_spec;
};

// ===================== Callbacks =====================
// The reader never touches the IR directly; it only calls these.
// They throw std::runtime_error on bad input.

Module&    make_module(Modules& mods, const std::string& name);
Module&    make_design(Modules& mods);                       // module named "Design"
void       make_param(Module& mod, const std::string& name,
                      const std::optional<std::string>& default_value);
Interface& make_interface(Module& mod, const std::string& name);
void       make_port(Interface& ifce, const std::string& name, Direction dir,
                     int width, const std::optional<uint64_t>& default_value);
Instance&  make_instance(Modules& mods, Module& owner,
                         const std::string& module_name, const std::string& inst_name);
void       set_instance_param(Instance& inst, const std::string& name, const std::string& value);
void       make_connect(Instance& inst, const std::string& src, const std::string& dst);
void       make_expose(Instance& inst, const std::string& src, const std::string& alias);
void       make_group(Module& mod, const std::string& name,
                      const std::vector<std::string>& children);

// ===================== Helpers =====================
const Interface* find_interface(const Modules& mods, const std::string& name);
std::vector<std::string> validate(const Modules& mods);  // empty == valid
void dump(const Modules& mods, std::ostream& os);
