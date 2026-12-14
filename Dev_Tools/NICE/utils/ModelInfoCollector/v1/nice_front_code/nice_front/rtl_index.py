"""Read RTL with pyslang and answer exact questions (spec section 7). No model here."""  # purpose
from pyslang.syntax import SyntaxTree  # parses one source file into a syntax tree
from pyslang.ast import Compilation, SymbolKind, ExpressionKind  # elaboration and symbol kinds

_DIR = {"In": "input", "Out": "output", "InOut": "inout", "Ref": "ref"}  # pyslang direction name -> Verilog word


def _net_name(expr):  # name of the net on one side of a port connection
    if expr is None:  # port left unconnected
        return None  # no net
    if expr.kind == ExpressionKind.Assignment:  # pyslang wraps output connections as assignments
        expr = expr.left  # the real net is on the left side
    sym = getattr(expr, "symbol", None)  # a plain net reference has a symbol
    return sym.name if sym is not None else None  # slices and expressions give None (flagged by the caller)


class Index:  # everything the tools need to know about the design
    def __init__(self, files, top=None):  # files = list of RTL paths, top = optional top module name
        comp = Compilation()  # one compilation holds the whole design
        for f in files:  # every input file
            comp.addSyntaxTree(SyntaxTree.fromFile(str(f)))  # parse it and add it
        errors = [str(d.code) for d in comp.getAllDiagnostics() if d.isError()]  # only real errors
        if errors:  # a broken design cannot be read reliably
            raise RuntimeError(f"RTL has errors: {errors[:5]}")  # stop with a short message
        tops = [t for t in comp.getRoot().topInstances if top is None or t.name == top]  # pick the top
        if not tops:  # the requested top was not found
            raise RuntimeError(f"top module {top!r} not found")  # stop with a clear message
        self._bodies = {}  # module name -> elaborated body
        self._children = {}  # module name -> list of child instance symbols
        self.top = tops[0].definition.name  # name of the top module
        self._walk(tops[0])  # visit the whole hierarchy

    def _walk(self, inst):  # record one instance and everything below it
        mod = inst.definition.name  # module name of this instance
        if mod in self._bodies:  # same module seen before
            return  # reuse the first answer (limit: different parameters share one entry)
        self._bodies[mod] = inst.body  # remember the elaborated body
        self._children[mod] = []  # start the child list
        for sym in inst.body:  # every symbol inside the module
            if sym.kind == SymbolKind.Instance:  # keep only sub-instances
                self._children[mod].append(sym)  # remember the child
                self._walk(sym)  # go one level down

    def modules(self):  # list every module with simple counts
        return [{"module": m, "ports": len(self.ports(m)), "instances": len(self._children[m])}
                for m in self._bodies]  # one row per module

    def children(self, module):  # names of the modules this module instantiates
        return sorted({c.definition.name for c in self._children[module]})  # unique, sorted

    def ports(self, module):  # exact ports of one module
        rows = []  # result list
        for p in self._bodies[module].portList:  # every port in declaration order
            if p.kind != SymbolKind.Port:  # skip interface ports (not handled in this version)
                continue  # next port
            t = p.type  # the port's data type
            if t.isScalar:  # a one-bit port has no range
                msb = lsb = 0  # NICE convention: width 1 is [0:0]
            else:  # a vector port
                msb, lsb = t.fixedRange.left, t.fixedRange.right  # numbers after elaboration
            rows.append({"id": f"{module}.{p.name}", "name": p.name,  # stable id and short name
                         "dir": _DIR[p.direction.name], "msb": msb, "lsb": lsb})  # direction and bit range
        return rows  # all ports

    def params(self, module):  # resolved parameter values of one module
        return {p.name: str(p.value) for p in self._bodies[module].parameters}  # name -> value text

    def instances(self, module):  # instances inside one module
        return [{"name": c.name, "module": c.definition.name} for c in self._children[module]]  # one row each

    def portmap(self, module, inst_name):  # how one instance is wired in its parent
        for c in self._children[module]:  # look through the children
            if c.name == inst_name:  # found the instance
                return [{"port": f"{c.definition.name}.{pc.port.name}",  # id of the child's port
                         "net": _net_name(pc.expression),  # net name, or None for slices and expressions
                         "expr_kind": pc.expression.kind.name if pc.expression else "none"}  # kind, for flags
                        for pc in c.portConnections]  # one row per connection
        return []  # no such instance
