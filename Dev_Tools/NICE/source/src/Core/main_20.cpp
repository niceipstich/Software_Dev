// main_20.cpp: C++20 build of main.cpp.
// CHANGES vs main.cpp: none to the logic. main.cpp has no pattern that a C++20 feature improves;
// this file exists so the _20 set (main_20 + IR_20 + ReaderHand_20) builds together with -std=c++20.
// The C++20-relevant changes live in IR_20.cpp and ReaderHand_20.cpp.
#include <memory>   // std::unique_ptr / std::make_unique (C++14) for owning the reader
#include "IR.h"     // Modules, validate(), dump()
#include "Reader.h" // Reader base class and ReaderHand (and the Tcl readers when USE_TCL is defined)

// usage: design [--reader hand|tcl|tclpkg] [-L <pkg dir>]... [file.tcl]
//   default           : ReaderHand        (hand-written parser)
//   --reader tcl      : ReaderTcl         (plain Tcl interpreter)
//   --reader tclpkg   : ReaderTclPackage  (Tcl_Init + package require; use -L for package dirs)
// The Tcl readers are only available when compiled with -DUSE_TCL (and linked with -ltcl8.6).
// INTENT: a prototype driver for the spec's pipeline: read (M1) -> validate (M2) -> dump.
//         Choosing a reader at run time is the "Strategy" + "Factory Method" pattern (HL design, make_reader).
int main(int argc, char** argv) {
    std::string path = "proto1.tcl", which = "hand";  // defaults: sample input file and the hand-written reader
    std::vector<std::string> pkg_dirs;                // extra Tcl package directories (-L), used only by tclpkg
    for (int i = 1; i < argc; ++i) {                  // simple hand-rolled CLI loop (spec uses CLI11 in the final tool)
        std::string a = argv[i];
        if (a == "--reader" && i + 1 < argc) which = argv[++i];        // next arg names the reader
        else if (a == "-L" && i + 1 < argc) pkg_dirs.push_back(argv[++i]);  // next arg is a package directory
        else path = a;                                // anything else is the input file
    }
    Modules mods;  // the Design model; the reader fills it (Reader keeps a reference to it)
    try {
        std::unique_ptr<Reader> reader;  // polymorphic owner: callers only see the Reader interface
        if (which == "hand") {
            reader = std::make_unique<ReaderHand>(mods);  // no Tcl library needed
#ifdef USE_TCL
        } else if (which == "tcl") {
            reader = std::make_unique<ReaderTcl>(mods);   // real Tcl interpreter (spec module 1 uses embedded Tcl 8.6)
        } else if (which == "tclpkg") {
            auto r = std::make_unique<ReaderTclPackage>(mods);  // Tcl with "package require" support
            for (const auto& d : pkg_dirs) r->add_package_path(d);  // tell Tcl where packages live
            reader = std::move(r);                        // convert to the base-class pointer
#endif
        } else {
            // unknown name, or a Tcl reader requested in a build without USE_TCL
            throw std::runtime_error("unknown or unavailable reader '" + which + "' (hand, or tcl|tclpkg with -DUSE_TCL)");
        }
        reader->read_file(path);  // tokenise/parse the file; builders fill 'mods' and throw on bad input
    } catch (const std::exception& e) {
        std::cerr << path << ": " << e.what() << "\n";  // "file: line N: message" - code and location, as in the spec's diagnostics
        return 1;  // read/parse failure (spec: 2 = input error, 1 in the Tool Design doc; the two specs disagree)
    }
    auto errors = validate(mods);  // run the structural checks (spec Module 2); collects every error
    for (const auto& e : errors) std::cerr << "error: " << e << "\n";  // report all errors, not just the first
    dump(mods, std::cout);  // always print the model, even with errors, to help debugging
    return errors.empty() ? 0 : 2;  // 0 = success, 2 = validation errors (no output-file writing in this prototype)
}
