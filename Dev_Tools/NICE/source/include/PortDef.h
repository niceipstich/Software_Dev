
#include <string>
#include "IR.h"

class Width {
	int lsb = UNEVALUATED_WIDTH;
	int msb = UNEVALUATED_WIDTH;
};

class SliceRange {
	Width width;
};



class Slice {
	SliceRange slice_range;
	Width width;
}

class PortDef {
    std::string port_name;
	std::string proto_name; // protocol name of the port
    Direction direction;  // "input" or "output"
	vector<Slice slice;
	Width width;  // width of the port, UNEVALUATED_WIDTH if not evaluated yet

};




