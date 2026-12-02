// ReaderHand: hand-written tokenizer/parser (no Tcl dependency).
// It only tokenizes and dispatches; all IR work is done by the make_*() callbacks.
#include "Reader.h"

#include <fstream>
#include <functional>
#include <sstream>

namespace {

struct Word { std::string text; int line; };
using Command = std::vector<Word>;

[[noreturn]] void fail(int line, const std::string& msg) {
    throw std::runtime_error("line " + std::to_string(line) + ": " + msg);
}

// Splits Tcl-style text into commands (newline or ';' terminated) and calls fn for each.
// {braced} words are returned raw (so the caller can re-parse them as a nested script).
void for_each_command(const std::string& s, int line, const std::function<void(const Command&)>& fn) {
    size_t i = 0, n = s.size();
    Command cmd;
    auto flush = [&] {
        if (cmd.empty()) return;
        Command c;
        c.swap(cmd);
        try { fn(c); }
        catch (const std::runtime_error& e) {
            if (std::string(e.what()).rfind("line ", 0) == 0) throw;
            fail(c[0].line, e.what());
        }
    };
    while (i < n) {
        char c = s[i];
        if (c == '\n') { flush(); ++line; ++i; continue; }
        if (c == ';')  { flush(); ++i; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }
        if (c == '#' && cmd.empty()) { while (i < n && s[i] != '\n') ++i; continue; }
        if (c == '\\' && i + 1 < n && (s[i + 1] == '\n' || s[i + 1] == '\r')) {
            i += (s[i + 1] == '\r' && i + 2 < n && s[i + 2] == '\n') ? 3 : 2;
            ++line;
            continue;
        }
        Word w{"", line};
        if (c == '{') {
            int depth = 1;
            size_t st = ++i;
            while (i < n && depth) {
                if (s[i] == '\\' && i + 1 < n) { i += 2; continue; }
                if (s[i] == '{') ++depth;
                else if (s[i] == '}') --depth;
                else if (s[i] == '\n') ++line;
                ++i;
            }
            if (depth) fail(w.line, "unmatched '{'");
            w.text = s.substr(st, i - 1 - st);
        } else if (c == '"') {
            ++i;
            while (i < n && s[i] != '"') {
                if (s[i] == '\\' && i + 1 < n) ++i;
                if (s[i] == '\n') ++line;
                w.text += s[i++];
            }
            if (i >= n) fail(w.line, "unmatched '\"'");
            ++i;
        } else {
            while (i < n && !std::isspace((unsigned char)s[i]) && s[i] != ';') w.text += s[i++];
        }
        cmd.push_back(std::move(w));
    }
    flush();
}

void need(const Command& c, size_t lo, size_t hi, const char* usage) {
    if (c.size() < lo || c.size() > hi) fail(c[0].line, std::string("usage: ") + usage);
}

int parse_width(const Word& w) {
    try { return std::stoi(w.text, nullptr, 0); }
    catch (...) { fail(w.line, "bad width '" + w.text + "'"); }
}
uint64_t parse_default(const Word& w) {
    try { return std::stoull(w.text, nullptr, 0); }
    catch (...) { fail(w.line, "bad default '" + w.text + "'"); }
}

// port <name> -direction input|output -width <n> [-default <v>]
void read_port(Interface& ifce, const Command& c) {
    need(c, 2, 100, "port <name> -direction input|output -width <n> [-default <v>]");
    Direction dir = Direction::Input;
    bool have_dir = false;
    int width = UNEVALUATED_WIDTH;
    std::optional<uint64_t> def;
    for (size_t i = 2; i < c.size(); i += 2) {
        if (i + 1 >= c.size()) fail(c[i].line, "option '" + c[i].text + "' needs a value");
        const std::string& opt = c[i].text;
        const Word& v = c[i + 1];
        if (opt == "-direction") {
            if (v.text == "input") dir = Direction::Input;
            else if (v.text == "output") dir = Direction::Output;
            else fail(v.line, "direction must be input or output");
            have_dir = true;
        } else if (opt == "-width")   width = parse_width(v);
        else if (opt == "-default")   def = parse_default(v);
        else fail(c[i].line, "unknown port option '" + opt + "'");
    }
    if (!have_dir) fail(c[0].line, "port '" + c[1].text + "' missing -direction");
    make_port(ifce, c[1].text, dir, width, def);
}

// connect <src> <dst> -net     |     connect <src> -expose_as <alias>
void read_connect(Instance& inst, const Command& c) {
    std::vector<std::string> pos;
    bool net = false, expose = false;
    std::string alias;
    for (size_t i = 1; i < c.size(); ++i) {
        if (c[i].text == "-net") net = true;
        else if (c[i].text == "-expose_as") {
            if (++i >= c.size()) fail(c[i - 1].line, "-expose_as needs a value");
            expose = true;
            alias = c[i].text;
        } else pos.push_back(c[i].text);
    }
    if (net == expose) fail(c[0].line, "connect needs exactly one of -net / -expose_as");
    if (net) {
        if (pos.size() != 2) fail(c[0].line, "usage: connect <src> <dst> -net");
        make_connect(inst, pos[0], pos[1]);
    } else {
        if (pos.size() != 1) fail(c[0].line, "usage: connect <src> -expose_as <alias>");
        make_expose(inst, pos[0], alias);
    }
}

void read_instance_body(Instance& inst, const Word& body) {
    for_each_command(body.text, body.line, [&](const Command& c) {
        if (c[0].text == "param") {
            need(c, 2, 2, "param { <name> <value> ... }");
            for_each_command(c[1].text, c[1].line, [&](const Command& p) {
                need(p, 2, 2, "<param> <value>");
                set_instance_param(inst, p[0].text, p[1].text);
            });
        } else if (c[0].text == "connectivity") {
            need(c, 2, 2, "connectivity { ... }");
            for_each_command(c[1].text, c[1].line, [&](const Command& k) {
                if (k[0].text != "connect") fail(k[0].line, "unknown command '" + k[0].text + "' in connectivity");
                read_connect(inst, k);
            });
        } else fail(c[0].line, "unknown command '" + c[0].text + "' in instance");
    });
}

void read_module_body(Modules& mods, Module& mod, const Word& body) {
    for_each_command(body.text, body.line, [&](const Command& c) {
        const std::string& k = c[0].text;
        if (k == "param") {
            need(c, 2, 2, "param { set <name> [<default>] ... }");
            for_each_command(c[1].text, c[1].line, [&](const Command& p) {
                if (p[0].text != "set") fail(p[0].line, "expected 'set' inside param");
                need(p, 2, 3, "set <name> [<default>]");
                make_param(mod, p[1].text,
                           p.size() == 3 ? std::optional<std::string>(p[2].text) : std::nullopt);
            });
        } else if (k == "Interface") {
            need(c, 3, 3, "Interface <name> { port ... }");
            Interface& ifce = make_interface(mod, c[1].text);
            for_each_command(c[2].text, c[2].line, [&](const Command& p) {
                if (p[0].text != "port") fail(p[0].line, "unknown command '" + p[0].text + "' in Interface");
                read_port(ifce, p);
            });
        } else if (k == "instance") {
            need(c, 3, 4, "instance <module> <name> [{ ... }]");
            Instance& inst = make_instance(mods, mod, c[1].text, c[2].text);
            if (c.size() == 4) read_instance_body(inst, c[3]);
        } else if (k == "group") {
            need(c, 4, 4, "group <name> -children {<inst> ...}");
            if (c[2].text != "-children") fail(c[2].line, "expected -children");
            std::istringstream ss(c[3].text);
            std::vector<std::string> kids;
            for (std::string t; ss >> t;) kids.push_back(t);
            make_group(mod, c[1].text, kids);
        } else fail(c[0].line, "unknown command '" + k + "' in module");
    });
}

}  // namespace

void ReaderHand::read_string(const std::string& text) {
    for_each_command(text, 1, [&](const Command& c) {
        if (c[0].text != "module") fail(c[0].line, "unknown top-level command '" + c[0].text + "'");
        need(c, 3, 3, "module <name> { ... }");
        Module& mod = (c[1].text == "Design") ? make_design(mods_) : make_module(mods_, c[1].text);
        read_module_body(mods_, mod, c[2]);
    });
}

void ReaderHand::read_file(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path);
    std::stringstream ss;
    ss << in.rdbuf();
    read_string(ss.str());
}
