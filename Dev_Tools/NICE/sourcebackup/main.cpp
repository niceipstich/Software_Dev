#include <memory>
#include "IR.h"
#include "Reader.h"

// usage: design [--reader hand|tcl|tclpkg] [-L <pkg dir>]... [file.tcl]
//   default           : ReaderHand        (hand-written parser)
//   --reader tcl      : ReaderTcl         (plain Tcl interpreter)
//   --reader tclpkg   : ReaderTclPackage  (Tcl_Init + package require; use -L for package dirs)
// The Tcl readers are only available when compiled with -DUSE_TCL (and linked with -ltcl8.6).
int main(int argc, char** argv) {
    std::string path = "proto1.tcl", which = "hand";
    std::vector<std::string> pkg_dirs;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--reader" && i + 1 < argc) which = argv[++i];
        else if (a == "-L" && i + 1 < argc) pkg_dirs.push_back(argv[++i]);
        else path = a;
    }
    Modules mods;
    try {
        std::unique_ptr<Reader> reader;
        if (which == "hand") {
            reader = std::make_unique<ReaderHand>(mods);
#ifdef USE_TCL
        } else if (which == "tcl") {
            reader = std::make_unique<ReaderTcl>(mods);
        } else if (which == "tclpkg") {
            auto r = std::make_unique<ReaderTclPackage>(mods);
            for (const auto& d : pkg_dirs) r->add_package_path(d);
            reader = std::move(r);
#endif
        } else {
            throw std::runtime_error("unknown or unavailable reader '" + which + "' (hand, or tcl|tclpkg with -DUSE_TCL)");
        }
        reader->read_file(path);
    } catch (const std::exception& e) {
        std::cerr << path << ": " << e.what() << "\n";
        return 1;
    }
    auto errors = validate(mods);
    for (const auto& e : errors) std::cerr << "error: " << e << "\n";
    dump(mods, std::cout);
    return errors.empty() ? 0 : 2;
}
