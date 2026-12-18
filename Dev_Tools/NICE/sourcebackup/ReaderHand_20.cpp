// ReaderHand_20: C++20 version of ReaderHand.cpp (hand-written tokenizer/parser, no Tcl dependency).
// INTENT: a lightweight stand-in for the spec's Module 1 (frontend/read). The spec embeds real Tcl 8.6
//         and a Python child process; this reader instead parses the small Tcl-like subset directly.
// It only tokenizes and dispatches; all IR work is done by the make_*() callbacks.
// Build with: -std=c++20
// CHANGES vs ReaderHand.cpp (search for "C++20:" / "C++17:"):
//   1. string_view::starts_with replaces the rfind(prefix, 0) == 0 trick
//   2. std::from_chars replaces std::stoi/std::stoull (strict, no exceptions, no allocation)
//   3. std::span<const std::string> is what make_group now receives (see IR_20.cpp / IR.h note)
#include "Reader.h"  // declares Reader/ReaderHand and (via IR.h) Modules, Module, Interface, Instance, make_* builders

#include <charconv>    // C++17: std::from_chars for strict numeric parsing
#include <fstream>     // std::ifstream for read_file
#include <functional>  // std::function so for_each_command can take any callback
#include <sstream>     // std::stringstream / istringstream for file slurp and child-list splitting
#include <string_view> // C++17 type; its starts_with member is C++20

namespace {  // everything below is private to this translation unit

struct Word { std::string text; int line; };  // one token plus the source line it started on (for diagnostics)
using Command = std::vector<Word>;            // one command = its words; word[0] is the command name

// Throws an error already prefixed with the line number ("diagnostic carries a source location").
// [[noreturn]] tells the compiler this never returns, so callers need no dummy return afterwards.
[[noreturn]] void fail(int line, const std::string& msg) {
    throw std::runtime_error("line " + std::to_string(line) + ": " + msg);  // "line N: message" format used everywhere
}

// Splits Tcl-style text into commands (newline or ';' terminated) and calls fn for each.
// {braced} words are returned raw (so the caller can re-parse them as a nested script).
// INTENT: one function serves both the top level and every nested { ... } body (recursive descent by re-calling it).
void for_each_command(const std::string& s, int line, const std::function<void(const Command&)>& fn) {
    size_t i = 0, n = s.size();  // i = cursor in the text, n = text length
    Command cmd;                 // the command currently being collected
    // flush: finish the current command, hand it to fn, and attach a line number to plain errors
    auto flush = [&] {
        if (cmd.empty()) return;  // blank line or stray ';' -> nothing to dispatch
        Command c;                // take a private copy so fn may safely re-enter this parser
        c.swap(cmd);              // cmd is now empty and ready for the next command
        try { fn(c); }            // dispatch to the caller's handler
        catch (const std::runtime_error& e) {
            // C++20: string_view::starts_with replaces std::string(e.what()).rfind("line ", 0) == 0
            // (no temporary std::string, and the intent reads directly)
            if (std::string_view(e.what()).starts_with("line ")) throw;  // already has a line prefix: pass it up unchanged
            fail(c[0].line, e.what());  // otherwise (e.g. IR errors) add the command's line, giving every error a location
        }
    };
    while (i < n) {          // scan the text one character at a time
        char c = s[i];       // current character
        if (c == '\n') { flush(); ++line; ++i; continue; }  // newline ends a command and advances the line counter
        if (c == ';')  { flush(); ++i; continue; }          // ';' also ends a command (Tcl rule)
        if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }  // skip whitespace between words
        // '#' starts a comment only where a command may start (cmd empty), as in Tcl; skip to end of line
        if (c == '#' && cmd.empty()) { while (i < n && s[i] != '\n') ++i; continue; }
        // backslash-newline = line continuation: the command carries on to the next physical line
        if (c == '\\' && i + 1 < n && (s[i + 1] == '\n' || s[i + 1] == '\r')) {
            i += (s[i + 1] == '\r' && i + 2 < n && s[i + 2] == '\n') ? 3 : 2;  // swallow "\\\r\n" (3 chars) or "\\\n" (2 chars)
            ++line;  // the continuation still consumed a physical line
            continue;
        }
        Word w{"", line};  // start a new word, remembering where it began
        if (c == '{') {    // braced word: raw text, no substitution, nests
            int depth = 1;           // we have just opened one brace
            size_t st = ++i;         // st = first char inside the braces
            while (i < n && depth) { // scan until the matching close brace
                if (s[i] == '\\' && i + 1 < n) { i += 2; continue; }  // escaped char (e.g. \{) does not count as a brace
                if (s[i] == '{') ++depth;        // nested open
                else if (s[i] == '}') --depth;   // close
                else if (s[i] == '\n') ++line;   // keep line numbers right inside multi-line bodies
                ++i;
            }
            if (depth) fail(w.line, "unmatched '{'");  // ran out of text before the braces closed (spec: E_SYNTAX/E_TCL)
            w.text = s.substr(st, i - 1 - st);          // body without the outer braces (i-1 is the closing brace)
        } else if (c == '"') {  // quoted word: may contain spaces
            ++i;                // skip the opening quote
            while (i < n && s[i] != '"') {         // read until the closing quote
                if (s[i] == '\\' && i + 1 < n) ++i;  // backslash: take the next char literally
                if (s[i] == '\n') ++line;            // count newlines inside the quotes
                w.text += s[i++];                    // append the character
            }
            if (i >= n) fail(w.line, "unmatched '\"'");  // end of text without a closing quote
            ++i;  // skip the closing quote
        } else {  // bare word: runs to the next whitespace or ';'
            while (i < n && !std::isspace((unsigned char)s[i]) && s[i] != ';') w.text += s[i++];
        }
        cmd.push_back(std::move(w));  // add the finished word to the current command
    }
    flush();  // the text may end without a final newline; dispatch whatever is pending
}

// Argument-count check: command must have between lo and hi words (inclusive).
// INTENT: the spec's E_SCHEMA ("missing/unknown option, wrong shape") at the command's line.
void need(const Command& c, size_t lo, size_t hi, const char* usage) {
    if (c.size() < lo || c.size() > hi) fail(c[0].line, std::string("usage: ") + usage);  // show the expected usage to the user
}

// Parses a -width value as a strict positive decimal integer, 1 .. 2^20 (spec 6.3 "PosInt").
// C++17: std::from_chars never throws, never allocates, and ignores locale. It also rejects what the spec
// rejects: no sign, no "0x10", no "4.0" (the ptr != end check catches trailing characters).
// BEHAVIOUR CHANGE vs ReaderHand.cpp: stoi(..., 0) accepted hex/octal; this version follows the spec instead.
int parse_width(const Word& w) {
    const std::string& t = w.text;                 // the text to parse
    int v = 0;                                     // receives the number
    auto [ptr, ec] = std::from_chars(t.data(), t.data() + t.size(), v);  // structured binding (C++17) on the result
    bool ok = ec == std::errc{}                    // parsed something without overflow
           && ptr == t.data() + t.size()           // consumed the whole word (no trailing junk)
           && !(t.size() > 1 && t[0] == '0')       // spec: no leading zero
           && v >= 1 && v <= (1 << 20);            // spec: 1 <= n <= 2^20
    if (!ok) fail(w.line, "bad width '" + t + "'"); // E_PORT_TYPE at the command's line
    return v;
}
// Parses a -default value: "0x" + hex digits, or a decimal of at most 18 digits (spec 6.3 "Default").
// Fitting the port width is checked later, once the width is known.
uint64_t parse_default(const Word& w) {
    const std::string& t = w.text;
    std::string_view digits = t;                   // view over the digits, without copying
    int base = 10;                                 // decimal unless a 0x prefix says otherwise
    if (digits.starts_with("0x") || digits.starts_with("0X")) {  // C++20: starts_with on string_view
        digits.remove_prefix(2);                   // drop the prefix, keep only the hex digits
        base = 16;
    } else if (digits.size() > 18) {               // spec: decimal of at most 18 digits
        fail(w.line, "bad default '" + t + "'");
    }
    uint64_t v = 0;
    auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), v, base);
    if (digits.empty() || ec != std::errc{} || ptr != digits.data() + digits.size())  // empty, overflow, or trailing junk
        fail(w.line, "bad default '" + t + "'");
    return v;
}

// port <name> -direction input|output -width <n> [-default <v>]
// INTENT: spec "port" command (module 1 handler); builds a PortRec via make_port.
void read_port(Interface& ifce, const Command& c) {
    need(c, 2, 100, "port <name> -direction input|output -width <n> [-default <v>]");  // at least "port <name>"
    Direction dir = Direction::Input;  // placeholder value; have_dir records whether the user really gave one
    bool have_dir = false;             // -direction is required by the spec
    int width = UNEVALUATED_WIDTH;     // sentinel: width not given/resolved yet (spec OD-4: default width is still open)
    std::optional<uint64_t> def;       // -default is optional (outputs only per spec; not checked here)
    // options come in "-name value" pairs starting after the port name (index 2)
    for (size_t i = 2; i < c.size(); i += 2) {
        if (i + 1 >= c.size()) fail(c[i].line, "option '" + c[i].text + "' needs a value");  // spec: "option without value"
        const std::string& opt = c[i].text;  // option name, e.g. -width
        const Word& v = c[i + 1];            // its value
        if (opt == "-direction") {
            if (v.text == "input") dir = Direction::Input;
            else if (v.text == "output") dir = Direction::Output;
            else fail(v.line, "direction must be input or output");  // spec: E_PORT_TYPE (inout is open, OD-5)
            have_dir = true;
        } else if (opt == "-width")   width = parse_width(v);
        else if (opt == "-default")   def = parse_default(v);
        else fail(c[i].line, "unknown port option '" + opt + "'");  // spec: E_SCHEMA "unknown option" (-rtl not handled yet, OD-6)
    }
    if (!have_dir) fail(c[0].line, "port '" + c[1].text + "' missing -direction");  // required option check
    make_port(ifce, c[1].text, dir, width, def);  // hand over to IR: name check, duplicate check, append
}

// connect <src> <dst> -net     |     connect <src> -expose_as <alias>
// INTENT: the two interface-level connect forms (spec forms A and B).
void read_connect(Instance& inst, const Command& c) {
    std::vector<std::string> pos;  // positional arguments (interface names)
    bool net = false, expose = false;  // which flag was seen
    std::string alias;                 // value after -expose_as
    for (size_t i = 1; i < c.size(); ++i) {  // start at 1: word 0 is "connect"
        if (c[i].text == "-net") net = true;  // flag with no value
        else if (c[i].text == "-expose_as") {
            if (++i >= c.size()) fail(c[i - 1].line, "-expose_as needs a value");  // advance to the value; error if missing
            expose = true;
            alias = c[i].text;  // the boundary alias name (spec OD-3: optional in the spec, required here)
        } else pos.push_back(c[i].text);  // anything else is a positional argument
    }
    if (net == expose) fail(c[0].line, "connect needs exactly one of -net / -expose_as");  // both or neither is invalid
    if (net) {
        if (pos.size() != 2) fail(c[0].line, "usage: connect <src> <dst> -net");  // interface pair needs exactly two ends
        make_connect(inst, pos[0], pos[1]);  // record an interface-to-interface connection (IfConn)
    } else {
        if (pos.size() != 1) fail(c[0].line, "usage: connect <src> -expose_as <alias>");  // expose needs exactly one end
        make_expose(inst, pos[0], alias);  // record an exposed interface (ExposeConn)
    }
}

// Parses the { ... } body of an instance: "param" and "connectivity" blocks.
void read_instance_body(Instance& inst, const Word& body) {
    // re-parse the braced text as a nested script, keeping its starting line for correct error lines
    for_each_command(body.text, body.line, [&](const Command& c) {
        if (c[0].text == "param") {
            need(c, 2, 2, "param { <name> <value> ... }");  // exactly: param + one braced block
            // each inner line is "<param> <value>": a parameter override on this instance
            for_each_command(c[1].text, c[1].line, [&](const Command& p) {
                need(p, 2, 2, "<param> <value>");
                set_instance_param(inst, p[0].text, p[1].text);  // store the override on the instance
            });
        } else if (c[0].text == "connectivity") {
            need(c, 2, 2, "connectivity { ... }");  // spec: the scope holding the instance's connect commands
            for_each_command(c[1].text, c[1].line, [&](const Command& k) {
                if (k[0].text != "connect") fail(k[0].line, "unknown command '" + k[0].text + "' in connectivity");  // only connect allowed
                read_connect(inst, k);
            });
        } else fail(c[0].line, "unknown command '" + c[0].text + "' in instance");  // spec: E_SCHEMA "command in a scope where not allowed"
    });
}

// Parses the body of a module (or of the special Design module): param, Interface, instance, group.
void read_module_body(Modules& mods, Module& mod, const Word& body) {
    for_each_command(body.text, body.line, [&](const Command& c) {
        const std::string& k = c[0].text;  // command keyword
        if (k == "param") {
            need(c, 2, 2, "param { set <name> [<default>] ... }");  // module parameter declarations
            for_each_command(c[1].text, c[1].line, [&](const Command& p) {
                if (p[0].text != "set") fail(p[0].line, "expected 'set' inside param");  // only "set" is legal inside
                need(p, 2, 3, "set <name> [<default>]");  // name required, default optional
                make_param(mod, p[1].text,
                           p.size() == 3 ? std::optional<std::string>(p[2].text) : std::nullopt);  // no default -> nullopt
            });
        } else if (k == "Interface") {
            need(c, 3, 3, "Interface <name> { port ... }");  // keyword, name, braced body
            Interface& ifce = make_interface(mod, c[1].text);  // create the InterfaceRec in this module
            for_each_command(c[2].text, c[2].line, [&](const Command& p) {
                if (p[0].text != "port") fail(p[0].line, "unknown command '" + p[0].text + "' in Interface");  // only ports belong here
                read_port(ifce, p);  // ports inside an Interface belong to that interface
            });
        } else if (k == "instance") {
            need(c, 3, 4, "instance <module> <name> [{ ... }]");  // body is optional
            Instance& inst = make_instance(mods, mod, c[1].text, c[2].text);  // checks the module exists
            if (c.size() == 4) read_instance_body(inst, c[3]);  // only parse a body if one was given
        } else if (k == "group") {
            need(c, 4, 4, "group <name> -children {<inst> ...}");  // provisional syntax (spec OD-8 still open)
            if (c[2].text != "-children") fail(c[2].line, "expected -children");
            std::istringstream ss(c[3].text);  // split the braced child list on whitespace
            std::vector<std::string> kids;
            for (std::string t; ss >> t;) kids.push_back(t);
            // C++20: make_group takes std::span<const std::string>; the vector converts implicitly, no copy
            make_group(mod, c[1].text, kids);  // spec module 8 input: a group of instances forming a hierarchy level
        } else fail(c[0].line, "unknown command '" + k + "' in module");
    });
}

}  // namespace

// Entry point for text input: only "module <name> { ... }" is allowed at the top level.
void ReaderHand::read_string(const std::string& text) {
    for_each_command(text, 1, [&](const Command& c) {  // line numbering starts at 1
        if (c[0].text != "module") fail(c[0].line, "unknown top-level command '" + c[0].text + "'");
        need(c, 3, 3, "module <name> { ... }");
        // the name "Design" is special: it is the implicit top module (spec: Design as implicit top, [DECISION])
        Module& mod = (c[1].text == "Design") ? make_design(mods_) : make_module(mods_, c[1].text);
        read_module_body(mods_, mod, c[2]);  // fill the module from its braced body
    });
}

// Reads a whole file into memory and parses it.
void ReaderHand::read_file(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path);  // spec: file error (CLI/file error exit code)
    std::stringstream ss;
    ss << in.rdbuf();      // slurp the whole file
    read_string(ss.str()); // parse it as text
}
