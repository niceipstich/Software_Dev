// Readers that parse the protocol file and call the make_*() callbacks in IR.h.
//   ReaderHand        : hand-written parser, no Tcl dependency (default)
//   ReaderTcl         : plain Tcl interpreter, no packages (no Tcl_Init)
//   ReaderTclPackage  : same DSL + Tcl_Init + `package require` (e.g. tcllib)
// Both are independent implementations (ReaderTcl.cpp / ReaderTclPackage.cpp).
#pragma once
#include <string>
#include <vector>
#include "IR.h"

class Reader {
public:
    explicit Reader(Modules& mods) : mods_(mods) {}
    virtual ~Reader() = default;
    virtual void read_file(const std::string& path) = 0;    // throws std::runtime_error
    virtual void read_string(const std::string& text) = 0;  // throws std::runtime_error
protected:
    Modules& mods_;
};

class ReaderHand : public Reader {
public:
    using Reader::Reader;
    void read_file(const std::string& path) override;
    void read_string(const std::string& text) override;
};

class ReaderTcl : public Reader {
public:
    using Reader::Reader;
    void read_file(const std::string& path) override;
    void read_string(const std::string& text) override;
};

class ReaderTclPackage : public Reader {
public:
    using Reader::Reader;
    // `dir` contains package subdirectories with pkgIndex.tcl
    // (e.g. <prefix>/lib, which holds tcllib1.xx). Added to Tcl's auto_path.
    void add_package_path(const std::string& dir) { pkg_paths_.push_back(dir); }
    void read_file(const std::string& path) override;
    void read_string(const std::string& text) override;
private:
    std::vector<std::string> pkg_paths_;
};
