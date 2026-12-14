// ReaderTclPackage: like ReaderTcl, plus Tcl_Init() so `package require` works.
// Reader built on a real Tcl interpreter. Each DSL keyword is a Tcl command
// implemented by a small handler that only calls the make_*() callbacks in IR.h.
#include "Reader.h"

#include <tcl.h>

#include <memory>
#include <sstream>

namespace {

// Parse state shared by all command handlers.
struct Ctx {
    Modules& mods;
    Module* mod = nullptr;
    Interface* ifce = nullptr;
    Instance* inst = nullptr;
    bool in_connectivity = false;
    bool have_orig = false;  // original set/unknown saved
    enum class ParamMode { None, Module, Instance } param_mode = ParamMode::None;
    explicit Ctx(Modules& m) : mods(m) {}
};

using Args = std::vector<std::string>;
using Handler = int (*)(Ctx&, Tcl_Interp*, const Args&, Tcl_Obj* const objv[]);

struct Cmd {
    Ctx* ctx;
    Handler fn;
};

[[noreturn]] void usage(const char* u) { throw std::runtime_error(std::string("usage: ") + u); }

void argc_between(const Args& a, size_t lo, size_t hi, const char* u) {
    if (a.size() < lo || a.size() > hi) usage(u);
}

// Evaluate a {body} word in the current interpreter (commands inside call back into us).
int eval_body(Tcl_Interp* interp, Tcl_Obj* body) { return Tcl_EvalObjEx(interp, body, 0); }

// Restores a field when the scope ends (also on error), so state never leaks.
template <class T>
struct Restore {
    T& ref; T old;
    explicit Restore(T& r, T v) : ref(r), old(r) { ref = v; }
    ~Restore() { ref = old; }
};

// Run the saved original Tcl command (ordinary Tcl code, package scripts).
int delegate(Tcl_Interp* in, const char* orig_name, const Args& a, Tcl_Obj* const objv[]) {
    std::vector<Tcl_Obj*> v(objv, objv + a.size());
    Tcl_Obj* name = Tcl_NewStringObj(orig_name, -1);
    v[0] = name;
    Tcl_IncrRefCount(name);
    int rc = Tcl_EvalObjv(in, (int)v.size(), v.data(), 0);
    Tcl_DecrRefCount(name);
    return rc;
}

// ---------------------------------------------------------------- handlers

// module <name> { ... }
int cmd_module(Ctx& c, Tcl_Interp* in, const Args& a, Tcl_Obj* const o[]) {
    argc_between(a, 3, 3, "module <name> { ... }");
    if (c.mod) throw std::runtime_error("'module' cannot be nested");
    Module& m = (a[1] == "Design") ? make_design(c.mods) : make_module(c.mods, a[1]);
    Restore<Module*> r(c.mod, &m);
    return eval_body(in, o[2]);
}

// Interface <name> { port ... }
int cmd_interface(Ctx& c, Tcl_Interp* in, const Args& a, Tcl_Obj* const o[]) {
    argc_between(a, 3, 3, "Interface <name> { ... }");
    if (!c.mod || c.inst || c.ifce) throw std::runtime_error("'Interface' only allowed directly in a module");
    Interface& i = make_interface(*c.mod, a[1]);
    Restore<Interface*> r(c.ifce, &i);
    return eval_body(in, o[2]);
}

// port <name> -direction input|output -width <n> [-default <v>]
int cmd_port(Ctx& c, Tcl_Interp*, const Args& a, Tcl_Obj* const[]) {
    const char* u = "port <name> -direction input|output -width <n> [-default <v>]";
    if (!c.ifce) throw std::runtime_error("'port' only allowed inside an Interface");
    if (a.size() < 2 || a.size() % 2 != 0) usage(u);
    Direction dir = Direction::Input;
    bool have_dir = false;
    int width = UNEVALUATED_WIDTH;
    std::optional<uint64_t> def;
    for (size_t i = 2; i < a.size(); i += 2) {
        const std::string &opt = a[i], &v = a[i + 1];
        if (opt == "-direction") {
            if (v == "input") dir = Direction::Input;
            else if (v == "output") dir = Direction::Output;
            else throw std::runtime_error("direction must be input or output");
            have_dir = true;
        } else if (opt == "-width") {
            try { width = std::stoi(v, nullptr, 0); }
            catch (...) { throw std::runtime_error("bad width '" + v + "'"); }
        } else if (opt == "-default") {
            try { def = std::stoull(v, nullptr, 0); }
            catch (...) { throw std::runtime_error("bad default '" + v + "'"); }
        } else throw std::runtime_error("unknown port option '" + opt + "'");
    }
    if (!have_dir) throw std::runtime_error("port '" + a[1] + "' missing -direction");
    make_port(*c.ifce, a[1], dir, width, def);
    return TCL_OK;
}

// param { ... }   -- in a module: declarations; in an instance: values
int cmd_param(Ctx& c, Tcl_Interp* in, const Args& a, Tcl_Obj* const o[]) {
    argc_between(a, 2, 2, "param { ... }");
    if (!c.mod) throw std::runtime_error("'param' only allowed inside a module or instance");
    Restore<Ctx::ParamMode> r(c.param_mode, c.inst ? Ctx::ParamMode::Instance : Ctx::ParamMode::Module);
    return eval_body(in, o[1]);
}

// set <name> [<default>]  -- only meaningful inside a module-level param block
int cmd_set(Ctx& c, Tcl_Interp* in, const Args& a, Tcl_Obj* const o[]) {
    if (c.param_mode != Ctx::ParamMode::Module && c.have_orig)
        return delegate(in, "::dsl::set_orig", a, o);  // ordinary Tcl 'set'
    argc_between(a, 2, 3, "set <name> [<default>]");
    if (c.param_mode != Ctx::ParamMode::Module)
        throw std::runtime_error("'set' only allowed inside a module-level param block");
    make_param(*c.mod, a[1], a.size() == 3 ? std::optional<std::string>(a[2]) : std::nullopt);
    return TCL_OK;
}

// Called by Tcl for any unknown command. Inside an instance param block,
// "<param> <value>" is a parameter assignment.
int cmd_unknown(Ctx& c, Tcl_Interp* in, const Args& a, Tcl_Obj* const o[]) {
    // a[0] == "unknown", a[1] == the command name, a[2..] == its args
    if (a.size() < 2) usage("unknown <cmd> ...");
    if (c.param_mode == Ctx::ParamMode::Instance && a.size() == 3 && c.inst) {
        set_instance_param(*c.inst, a[1], a[2]);
        return TCL_OK;
    }
    if (c.param_mode == Ctx::ParamMode::Instance)
        throw std::runtime_error("usage: <param> <value>");
    if (c.have_orig) return delegate(in, "::dsl::unknown_orig", a, o);  // Tcl autoload etc.
    throw std::runtime_error("invalid command name \"" + a[1] + "\"");
}

// instance <module> <name> [{ ... }]
int cmd_instance(Ctx& c, Tcl_Interp* in, const Args& a, Tcl_Obj* const o[]) {
    argc_between(a, 3, 4, "instance <module> <name> [{ ... }]");
    if (!c.mod || c.inst || c.ifce) throw std::runtime_error("'instance' only allowed directly in a module");
    Instance& i = make_instance(c.mods, *c.mod, a[1], a[2]);
    if (a.size() == 3) return TCL_OK;
    Restore<Instance*> r(c.inst, &i);
    return eval_body(in, o[3]);
}

// connectivity { connect ... }
int cmd_connectivity(Ctx& c, Tcl_Interp* in, const Args& a, Tcl_Obj* const o[]) {
    argc_between(a, 2, 2, "connectivity { ... }");
    if (!c.inst) throw std::runtime_error("'connectivity' only allowed inside an instance");
    Restore<bool> r(c.in_connectivity, true);
    return eval_body(in, o[1]);
}

// connect <src> <dst> -net   |   connect <src> -expose_as <alias>
int cmd_connect(Ctx& c, Tcl_Interp*, const Args& a, Tcl_Obj* const[]) {
    if (!c.in_connectivity) throw std::runtime_error("'connect' only allowed inside connectivity");
    Args pos;
    bool net = false, expose = false;
    std::string alias;
    for (size_t i = 1; i < a.size(); ++i) {
        if (a[i] == "-net") net = true;
        else if (a[i] == "-expose_as") {
            if (++i >= a.size()) throw std::runtime_error("-expose_as needs a value");
            expose = true;
            alias = a[i];
        } else pos.push_back(a[i]);
    }
    if (net == expose) throw std::runtime_error("connect needs exactly one of -net / -expose_as");
    if (net) {
        if (pos.size() != 2) usage("connect <src> <dst> -net");
        make_connect(*c.inst, pos[0], pos[1]);
    } else {
        if (pos.size() != 1) usage("connect <src> -expose_as <alias>");
        make_expose(*c.inst, pos[0], alias);
    }
    return TCL_OK;
}

// group <name> -children {<inst> ...}
int cmd_group(Ctx& c, Tcl_Interp* in, const Args& a, Tcl_Obj* const o[]) {
    argc_between(a, 4, 4, "group <name> -children {<inst> ...}");
    if (!c.mod || c.inst || c.ifce) throw std::runtime_error("'group' only allowed directly in a module");
    if (a[2] != "-children") throw std::runtime_error("expected -children");
    int n = 0;
    Tcl_Obj** elems = nullptr;
    if (Tcl_ListObjGetElements(in, o[3], &n, &elems) != TCL_OK) return TCL_ERROR;
    Args kids;
    for (int i = 0; i < n; ++i) kids.emplace_back(Tcl_GetString(elems[i]));
    make_group(*c.mod, a[1], kids);
    return TCL_OK;
}

// Tcl -> C++ trampoline: turn C++ exceptions into Tcl errors.
int trampoline(ClientData cd, Tcl_Interp* in, int objc, Tcl_Obj* const objv[]) {
    Cmd* cmd = static_cast<Cmd*>(cd);
    Args args;
    for (int i = 0; i < objc; ++i) args.emplace_back(Tcl_GetString(objv[i]));
    try {
        return cmd->fn(*cmd->ctx, in, args, objv);
    } catch (const std::exception& e) {
        // Tcl 8.6 reports error lines relative to the enclosing {body}, which is
        // misleading, so name the failing command instead.
        std::string where;
        for (const std::string& a : args) {
            where += (where.empty() ? "" : " ");
            where += (a.size() > 40 || a.find('\n') != std::string::npos) ? "{...}" : a;
        }
        Tcl_SetObjResult(in, Tcl_NewStringObj((std::string(e.what()) + "  [in: " + where + "]").c_str(), -1));
        return TCL_ERROR;
    }
}

struct InterpDeleter { void operator()(Tcl_Interp* i) const { Tcl_DeleteInterp(i); } };

std::string error_message(Tcl_Interp* in) { return Tcl_GetStringResult(in); }

// Create an interpreter with the DSL commands registered.
std::unique_ptr<Tcl_Interp, InterpDeleter> make_interp(Ctx& ctx, std::vector<std::unique_ptr<Cmd>>& cmds,
                                                       const std::vector<std::string>& pkg_paths) {
    std::unique_ptr<Tcl_Interp, InterpDeleter> in(Tcl_CreateInterp());
    // Full Tcl init (needed for `package require`). Keep the original set/unknown
    // so ordinary Tcl code and package scripts still work.
    if (Tcl_Init(in.get()) != TCL_OK)
        throw std::runtime_error(std::string("Tcl_Init failed (set TCL_LIBRARY?): ") +
                                 Tcl_GetStringResult(in.get()));
    if (Tcl_Eval(in.get(), "namespace eval ::dsl {}\n"
                           "rename ::set ::dsl::set_orig\n"
                           "rename ::unknown ::dsl::unknown_orig") != TCL_OK)
        throw std::runtime_error(Tcl_GetStringResult(in.get()));
    ctx.have_orig = true;
    for (const std::string& p : pkg_paths)
        Tcl_SetVar2Ex(in.get(), "::auto_path", nullptr, Tcl_NewStringObj(p.c_str(), -1),
                      TCL_GLOBAL_ONLY | TCL_LIST_ELEMENT | TCL_APPEND_VALUE);
    struct { const char* name; Handler fn; } table[] = {
        {"module", cmd_module},   {"Interface", cmd_interface}, {"port", cmd_port},
        {"param", cmd_param},     {"set", cmd_set},             {"instance", cmd_instance},
        {"connectivity", cmd_connectivity}, {"connect", cmd_connect},
        {"group", cmd_group},     {"unknown", cmd_unknown},
    };
    for (auto& e : table) {
        cmds.push_back(std::make_unique<Cmd>(Cmd{&ctx, e.fn}));
        Tcl_CreateObjCommand(in.get(), e.name, trampoline, cmds.back().get(), nullptr);
    }
    return in;
}

}  // namespace

void ReaderTclPackage::read_file(const std::string& path) {
    Ctx ctx(mods_);
    std::vector<std::unique_ptr<Cmd>> cmds;
    auto in = make_interp(ctx, cmds, pkg_paths_);
    if (Tcl_EvalFile(in.get(), path.c_str()) != TCL_OK)
        throw std::runtime_error(error_message(in.get()));
}

void ReaderTclPackage::read_string(const std::string& text) {
    Ctx ctx(mods_);
    std::vector<std::unique_ptr<Cmd>> cmds;
    auto in = make_interp(ctx, cmds, pkg_paths_);
    if (Tcl_Eval(in.get(), text.c_str()) != TCL_OK)
        throw std::runtime_error(error_message(in.get()));
}
