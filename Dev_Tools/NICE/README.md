# Design Description Language (Tcl subset)

> **Status: work in progress (WIP).** The syntax, checks and error messages described
> here may still change. Follow the examples in this document; if something is not shown
> here, assume it is not supported.

This tool reads a design description written in a **small, Tcl-looking language**
and builds the IR (modules, interfaces, ports, instances, connectivity).

> **Important:** this is **not full Tcl**, and it is not meant to become it. Only the
> commands and syntax listed in this document are supported. Anything else is
> unsupported: it may be rejected with an error, or (for example `$x`) silently kept as
> literal text. Please follow the examples exactly. Do not use Tcl features such as variables, `$x`, `[cmd]`, `if`,
> `foreach`, `proc`, `expr`, `source`, `package require`, etc., even if your editor
> highlights them as valid Tcl.

---

## 1. Quick start

```
design [--reader hand|tcl|tclpkg] [-L <pkg dir>]... [file.tcl]
```

| Item | Meaning |
|---|---|
| `file.tcl` | Input file (default: `proto1.tcl`) |
| `--reader hand` | Hand-written parser (default, no Tcl library needed) |
| `--reader tcl`, `tclpkg` | Tcl-interpreter readers (only if built with `-DUSE_TCL`) |

Exit codes: `0` = OK, `1` = syntax/semantic error while reading, `2` = file read but
validation failed (e.g. a connect refers to an interface that does not exist).

The language is defined by this document, not by Tcl. Other readers may accept more,
but only what is documented here is supported.

---

## 2. A complete example

```tcl
module mod1 {
    param {
        set param1
        set param2
    }
    Interface ifce1 {
        port a -direction input  -width 4
        port b -direction output -width 4
    }
}

module mod2 {
    Interface ifce2 {
        port b -direction output -width 4
        port a -direction input  -width 4
    }
    Interface ifce3 {
        port c -direction output -width 4 -default 0x0
    }
}

module Design {
    # Explicit interface in the design itself
    Interface ifce3 {
        port c -direction input -width 4 -default 0x0
    }

    instance mod1 A {
        param {
            param1 2
        }
        connectivity {
            connect ifce1 ifce2 -net
        }
    }

    instance mod2 B {
        param {
            param2 5
        }
        connectivity {
            connect ifce1 ifce2 -net
            connect ifce3 -expose_as "ifce3"
        }
    }

    group grp -children {A B}
}
```

---

## 3. Lexical rules (read this first)

1. **One command per line.** A command ends at a newline or a `;`.
   ```tcl
   port a -direction input -width 4; port b -direction output -width 4
   ```
   Two commands on one line **without** `;` are read as one command with many words
   and will fail.
2. **Blocks use `{ ... }` and the opening brace must be on the same line as the command.**
   ```tcl
   module top {          # OK
   ```
   ```tcl
   module top            # ERROR: brace on its own line
   {
   ```
3. **Comments:** a line whose first non-blank character is `#` is a comment.
   **Trailing comments are not supported.**
   ```tcl
   # OK: full-line comment
   port a -direction input -width 4   # ERROR: "unknown port option '#'"
   ```
4. **Words** are separated by spaces/tabs. Use `"double quotes"` for a value that
   contains spaces. Inside quotes only `\"` and `\\` escapes are understood.
5. **No substitution of any kind:** `$var`, `[command]` and `\n` escapes are *not*
   evaluated. `$w` is just the text `$w` (and will be rejected as a number).
6. A trailing `\` at the end of a line continues the command on the next line.
7. **Order matters:** a module must be defined **before** it is instantiated.
8. Names (modules, interfaces, ports, instances, groups, params) must start with a
   letter or `_` and contain only letters, digits and `_`.
   They must not be a reserved keyword:

   `module  Design  instance  connectivity  connect  Interface  port  InterfaceNet  PortNet  param  group  set`

   (`Design` is only allowed as the name of the top-level module, see 4.1.)
9. Numbers may be decimal or hex (`0x1F`). **A leading zero means octal** (`010` is 8),
   so avoid leading zeros.

---

## 4. Commands

Only `module` is allowed at the top level of the file.

### 4.1 `module`

```tcl
module <name> {
    ...
}
```

* Allowed inside a module: `param`, `Interface`, `instance`, `group`.
* Modules cannot be nested. Duplicate module names are an error.
* The module named **`Design`** is the top-level design. It is written exactly like any
  other module (it typically contains `instance` and `group` commands).

### 4.2 `param` (inside a module): declare parameters

```tcl
param {
    set <name>
    set <name> <default>
}
```

* Only `set` is allowed inside this block. The default value is optional.
* Duplicate parameter names in one module are an error.

### 4.3 `Interface`

```tcl
Interface <name> {
    port <name> -direction input|output [-width <n>] [-default <value>]
    ...
}
```

* Only `port` is allowed inside an `Interface`.
* `-direction` is **required** (`input` or `output`).
* `-width` is optional. If omitted, the width is stored as *unevaluated* (`-1`).
* `-default` is optional (decimal or hex, e.g. `0x0`).
* Options can be in any order. Every option takes exactly one value.
* Duplicate port names in one interface, and duplicate interface names in one module,
  are errors.

### 4.4 `instance`

```tcl
instance <module_name> <instance_name>
instance <module_name> <instance_name> {
    param { ... }
    connectivity { ... }
}
```

* `<module_name>` must already be defined (earlier in the file).
* Instance names must be unique within the module that contains them.
* The body is optional. Inside it only `param` and `connectivity` are allowed.

#### `param` (inside an instance): assign values

```tcl
param {
    <param_name> <value>
}
```

Each line is `name value`. Use quotes if the value has spaces: `msg "hello world"`.
Note: `set` is **not** used here (it is only for declarations in a module).

#### `connectivity`

```tcl
connectivity {
    connect <src_interface> <dst_interface> -net
    connect <src_interface> -expose_as "<alias>"
}
```

* Exactly one of `-net` or `-expose_as` per `connect`.
* `-net` needs exactly two interface names.
* `-expose_as` needs exactly one interface name and the alias.
* Only `connect` is allowed inside `connectivity`.

### 4.5 `group`

```tcl
group <name> -children {<instance> <instance> ...}
```

Children are whitespace-separated instance names from the same module.

---

## 5. What is checked

**While reading** (exit code 1, message includes the line number): bad syntax, unknown
commands, wrong argument counts, reserved/invalid names, duplicates, missing
`-direction`, bad numbers, instance of an unknown module.

**After reading** (exit code 2): every interface used in a `connect` exists in some
module; every `group` child is an instance in that module.

**Not checked** (be careful): an instance `param` name is *not* compared with the
parameters declared by the module. `src`/`dst` interfaces are only checked to exist
somewhere, not that they belong to a specific instance's module.

---

## 6. Common mistakes

| You wrote | Problem | Fix |
|---|---|---|
| `module top` + `{` on next line | Brace must be on the same line | `module top {` |
| `port a -width 4 # note` | Trailing comment | Put the comment on its own line |
| `port a -width 4` | Missing `-direction` | Add `-direction input` |
| `port a -direction input -width $w` | No variables | Write the number |
| `set x 5` / `foreach ...` / `if ...` | Not supported | Write the lines out explicitly |
| `instance mod1 A` before `module mod1 {...}` | Module not defined yet | Define the module first |
| `param { set p 3 }` inside an instance | `set` is for module declarations | `param { p 3 }` |
| `connect ifce1 -net` | `-net` needs two interfaces | `connect ifce1 ifce2 -net` |
| `connect ifce3 -expose_as` | Alias missing | `connect ifce3 -expose_as "ifce3"` |
| Two commands on one line | Needs `;` or a newline | Put each command on its own line |

Typical error messages:

```
design.tcl: line 3: unknown port option '#'
design.tcl: line 3: port 'a' missing -direction
design.tcl: line 1: instance 'A' of unknown module 'm'
design.tcl: line 1: usage: module <name> { ... }
design.tcl: line 1: 'port' is a reserved keyword
error: Design.A: connect references unknown interface 'j'
error: Design: group 'g' has unknown child 'Z'
```

---

## 7. Output for the example in section 2

```
module Design
  interface ifce3
    port c input width 4 default 0x0
  instance mod1 A
    param param1 = 2
    connect ifce1 ifce2 -net
  instance mod2 B
    param param2 = 5
    connect ifce1 ifce2 -net
    connect ifce3 -expose_as ifce3
  group grp children: A B
module mod1
  param param1
  param param2
  interface ifce1
    port a input width 4
    port b output width 4
module mod2
  interface ifce2
    port b output width 4
    port a input width 4
  interface ifce3
    port c output width 4 default 0x0
```

Note that the example sets `param2` on `B`, but `mod2` does not declare `param2`.
This is accepted today (see "Not checked" above).

---

## 8. Building

Hand-written reader only (no Tcl needed):

```
g++ -std=c++17 -Wall -Wextra -I<header dir> -o design main.cpp IR.cpp ReaderHand.cpp
```

With the Tcl-based readers as well:

```
g++ -std=c++17 -Wall -Wextra -DUSE_TCL -I/usr/include/tcl8.6 -I<header dir> \
    -o design main.cpp IR.cpp ReaderHand.cpp ReaderTcl.cpp ReaderTclPackage.cpp -ltcl8.6
```

---

## 9. Known limitations (WIP)

* The language is deliberately small; only the commands in section 4 exist.
* Instance `param` names are not checked against the module's declared parameters.
* `connect` only checks that the interface names exist somewhere, not that they belong to
  the instance's module, and not that directions or widths are compatible.
* `-expose_as` aliases are not checked for uniqueness.
* Line numbers in error messages are exact only with the default (`hand`) reader. The
  Tcl-based readers (`tcl`, `tclpkg`) name the failing command instead.
* Anything outside this document is unsupported, even if one of the readers happens to
  accept it.
