"""rtl_index.py - exact facts about the design, read with pyslang (modules, ports, instances, wiring).

Nothing here uses the model. Everything the model says is checked against these facts."""  # what this file holds
from pyslang.syntax import SyntaxTree  # parses one RTL file
from pyslang.ast import Compilation, SymbolKind, ExpressionKind, DefinitionKind  # elaboration and symbol kinds

_DIR = {"In": "input", "Out": "output", "InOut": "inout", "Ref": "ref"}  # pyslang direction -> Verilog word
_SKIP_KINDS = tuple(getattr(SymbolKind, n) for n in ("InstanceArray", "GenerateBlock", "GenerateBlockArray") if hasattr(SymbolKind, n))  # containers we do not walk into


def _net_name(expr):  # name of the net on one side of a port connection
    if expr is None:  # unconnected port
        return None  # no net
    if expr.kind == ExpressionKind.Assignment:  # output connections arrive wrapped as assignments
        expr = expr.left  # the net is on the left side
    sym = getattr(expr, "symbol", None)  # a plain net reference has a symbol
    return sym.name if sym is not None else None  # slices and expressions give None


class Index:  # exact facts about the design, from pyslang
    def __init__(self, files, top=None):  # files = RTL paths, top = optional top module name
        comp = Compilation()  # one compilation holds the whole design
        for f in files:  # every input file
            comp.addSyntaxTree(SyntaxTree.fromFile(str(f)))  # parse and add it
        errors = [str(d.code) for d in comp.getAllDiagnostics() if d.isError()]  # real errors only
        if errors:  # a broken design cannot be read reliably
            raise RuntimeError(f"RTL has errors: {errors[:5]}")  # stop with a short message
        tops = [t for t in comp.getRoot().topInstances if top is None or top in (t.name, t.definition.name)]  # pick the top
        if not tops:  # requested top not found
            raise RuntimeError(f"top module {top!r} not found")  # stop with a clear message
        if top is None and len(tops) > 1:  # guessing the top would be silent and wrong
            names = sorted(t.definition.name for t in tops)  # candidates
            raise RuntimeError(f"several top modules {names}; choose one with --top")  # stop with a clear message
        self._bodies, self._children, self._params = {}, {}, {}  # module -> body, child instances, parameter values
        self.warnings = []  # things the walk could not follow; they go to the review list
        self.top = tops[0].definition.name  # name of the top module
        self._walk(tops[0])  # visit the hierarchy

    def _walk(self, inst):  # record one instance and everything below it
        mod = inst.definition.name  # module name
        params = {p.name: str(p.value) for p in inst.body.parameters}  # parameter values of THIS instance
        if mod in self._bodies:  # seen before: reuse the first entry
            if params != self._params[mod]:  # but a different parameter set means different port widths
                self.warnings.append({"module": mod, "reason": "instantiated with different parameter values; only the first variant is written"})  # never silent
            return  # nothing more to do
        self._bodies[mod] = inst.body  # remember the elaborated body
        self._params[mod] = params  # remember its parameters
        self._children[mod] = []  # start the child list
        for sym in inst.body:  # every symbol inside the module
            if sym.kind == SymbolKind.Instance:  # a child instance
                if sym.definition.definitionKind == DefinitionKind.Module:  # real modules are followed
                    self._children[mod].append(sym)  # remember the child
                    self._walk(sym)  # go one level down
                else:  # interface or program instance
                    self.warnings.append({"module": mod, "reason": f"instance {sym.name} of a {sym.definition.definitionKind.name} is not traversed"})  # never silent
            elif sym.kind in _SKIP_KINDS:  # generate blocks and instance arrays hide instances
                self.warnings.append({"module": mod, "reason": f"{sym.kind.name} not traversed; instances inside it are missed"})  # never silent

    def modules(self):  # every module with counts
        return [{"module": m, "ports": len(self.ports(m)), "instances": len(self._children[m])} for m in self._bodies]  # rows

    def children(self, module):  # modules instantiated by this module
        return sorted({c.definition.name for c in self._children[module]})  # unique, sorted

    def ports(self, module):  # exact ports of one module
        rows = []  # result list
        for p in self._bodies[module].portList:  # every port in declaration order
            if p.kind != SymbolKind.Port:  # interface ports are listed by skipped_ports()
                continue  # next port
            t = p.type  # the port's data type
            try:  # some types (unresolved, interface, odd unpacked) have no usable width
                w = int(t.bitWidth) or None  # 0 means unknown
            except Exception:  # never crash on an exotic type
                w = None  # unknown width
            try:  # keep msb/lsb for design.json when the range is simple
                msb, lsb = (0, 0) if t.isScalar else (t.fixedRange.left, t.fixedRange.right)  # one-bit ports are [0:0]
            except Exception:  # not a simple range
                msb = lsb = None  # unknown
            rows.append({"id": f"{module}.{p.name}", "name": p.name, "dir": _DIR[p.direction.name], "msb": msb, "lsb": lsb, "width": w})  # one row
        return rows  # all ports

    def skipped_ports(self, module):  # ports that ports() leaves out
        return [{"id": f"{module}.{p.name}", "name": p.name, "kind": p.kind.name}  # id, name, symbol kind
                for p in self._bodies[module].portList if p.kind != SymbolKind.Port]  # interface ports

    def params(self, module):  # resolved parameter values
        return self._params[module]  # name -> value text

    def instances(self, module):  # instances inside one module
        return [{"name": c.name, "module": c.definition.name} for c in self._children[module]]  # one row each

    def portmap(self, module, inst_name):  # how one instance is wired in its parent
        for c in self._children[module]:  # look through the children
            if c.name == inst_name:  # found it
                return [{"port": f"{c.definition.name}.{pc.port.name}", "net": _net_name(pc.expression)}  # child port id, net name
                        for pc in c.portConnections]  # one row per connection
        return []  # no such instance
