// C++17 port of the Python connectivity data model.
// Build: g++ -std=c++17 -Wall -Wextra -o design design.cpp

#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

typedef int UNEVALUATED_WIDTH = -1;  // used to indicate that a port width has not been evaluated yet

// ---- Reserved keywords (add the rest here) ----
static const std::set<std::string> RESERVED_KEYWORDS = {
    "module",
    "Design",
    "instance",
    "connectivity",
    "connect",
    "Interface",
    "port",
    "InterfaceNet",
    "PortNet",
};

enum class Direction {
	Input,
	Output
};

/*enum class ConnectType {
    Net,
    Expose  
};*/

class PortNet {
    std::string name;
    std::vector<Port> ports;
};

class Interface {
    std::string name;
    std::vector<Port> ports;
};

class InterfaceNet {
    std::string name;
    std::vector<Port> ports;
};

/*class Connect {
    std::string src;  // interface name
    std::string dst;  // interface name
    ConnectType type;
};*/

// 'Design' is just a Module named "Design" (as in the Python, where
// module() builds a plain Module for it), so no separate subclass is needed.
class Module {
    std::string name;
    std::string proto_name;
    std::map<std::string, Interface> interfaces;
    std::vector<Connect> connectivity;  // used by Design
};

class Design : public Module {	
	std::unordered_map<std::string, Instance> design_connection; // maps port name to instance name
};

Module* find_parent(std::string parent_name) {
	// This function should return a pointer to the parent module based on the parent_name.
	// For now, we will return nullptr as a placeholder.
	return nullptr;
}

class Instance {
	std::string name;
	Module* parent_module;
	std::unordered_map<std::string, std::string> inst_connections;  // maps port name to net name
	Instance(std::string parent_name) : parent_module(find_parent(parent_name)) {}
	Module* owner;  // pointer to the module that owns this instance
};
using Modules = std::map<std::string, Module>;

class Spec {
	std::string name;
	Modules basic_design_spec;
    Modules full_design_spec;
};



