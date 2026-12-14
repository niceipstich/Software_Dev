# ML Compilers: Design, HLD and LLD Study Guide

Study guide · December 2026

This is an implementation spec for an ML compiler that plugs into PyTorch, explains the XLA path to TPUs and the Triton path to GPUs, and serves models with vLLM. You build a small one called **tinyc**, then grow it.

**How far to trust the code:** blocks marked **\[run\]** were executed on CPU with PyTorch 2.15.0, JAX 0.12.1 or g++. Blocks marked **\[sketch\]** were not executed, so check them against current library docs. No GPU, TPU or vLLM server was run.

## 1. Job requirements mapped to this spec

| Job asks for | Where | What to be able to show |
| --- | --- | --- |
| C++ or Python, ML infrastructure | 6, 7 | A compiler with tests |
| ML compilers and optimization passes | 5, 8 | Fusion and rewrite passes on a real IR |
| TPU and GPU architecture | 9 | Why the same graph needs different kernels |
| vLLM, SGLang, Pathways | 10, 11 | Scheduler, KV cache, sharding |
| PyTorch, JAX | 3, 5 | Graph capture and StableHLO |
| Performance debugging, custom kernels | 9, 12 | Roofline estimate, trace reading, one kernel |

## 2. From classic compiler work to ML compilers

| You know | ML compiler equivalent | What is new |
| --- | --- | --- |
| Front end and parser | Graph capture (Dynamo, export) | Source is a running Python program |
| AST to IR lowering | FX to StableHLO or your IR | Tensor types and shape rules |
| Peephole and pattern matching | Graph rewrites | Patterns over tensor ops |
| Loop optimization | Fusion and tiling | Tile size follows the accelerator |
| Register allocation | Buffer assignment | Same interference idea, on HBM |
| Instruction scheduling | Op and collective scheduling | Hide communication behind compute |
| Code generator | Triton, Pallas, LLVM, XLA emitters | Kernels, not single instructions |
| Netlist IR and pretty-printer | Multi-level IR and emitters | Same separation of model and output |

## 3. System architecture

A request passes through four layers: serving (vLLM), framework (PyTorch), compiler and device.

&#91;embedded content: system architecture\]

| Layer | Component | Input → Output |
| --- | --- | --- |
| Serving | vLLM API server, engine core, workers | HTTP request → batched token tensors |
| Capture | TorchDynamo, AOTAutograd | Python bytecode → FX graph of ATen ops |
| GPU compiler | TorchInductor | FX graph → Triton or C++ kernels |
| TPU compiler | TorchTPU, then XLA | FX graph → StableHLO → TPU executable |
| Your compiler | tinyc backend | FX graph → your IR → native code |
| Runtime | CUDA, or PJRT on TPU | Executable + buffers → results |

## 4. Libraries and setup

| Library | Language | Use it for |
| --- | --- | --- |
| torch (fx, export, \_dynamo, library) | Python | Capture, rewrites, custom ops, backends |
| torchao | Python | Quantization |
| triton | Python | GPU kernels |
| jax, Pallas | Python | StableHLO reference output, TPU kernels |
| MLIR and LLVM | C++, TableGen | Your dialect, passes, CPU and GPU codegen |
| StableHLO, Shardy, XLA, PJRT | C++, MLIR | Exchange IR, sharding, compile and run |
| nanobind or pybind11 | C++ | Calling your C++ passes from Python |
| CMake, Ninja, GoogleTest, lit, FileCheck | C++ | Build and test |
| vllm, vllm-torchtpu, torch\_tpu | Python, C++ | Serving; TPU backend |
| torch.profiler, Nsight, XProf | Tools | Performance analysis |

```bash
# Stage 1 (CPU only) [sketch: pin versions you test]
python -m venv .venv && . .venv/bin/activate
pip install torch "jax[cpu]" pytest
sudo apt install g++ cmake ninja-build
# Stage 2 (Linux + NVIDIA GPU)
pip install vllm triton torchao
# Stage 3: build LLVM/MLIR and StableHLO at the commit StableHLO pins
# TPU: pip install vllm-torchtpu   (Python 3.12, Cloud TPU VM)
```

## 5. The IRs, completely

### 5.1 Front end: what PyTorch hands you

`torch.compile` uses TorchDynamo to read Python bytecode and build an FX graph. A backend is a function that receives that graph and returns a callable. This is the hook your compiler uses. `torch.export` produces a whole-program graph for ahead-of-time use.

**\[run\]** FX graph your backend receives for `relu(x @ W + b)`:

```
%l_x_ = placeholder[target=L_x_]
%l_w_ = placeholder[target=L_W_]
%l_b_ = placeholder[target=L_b_]
%matmul = call_function[target=operator.matmul](args = (%l_x_, %l_w_))
%add = call_function[target=operator.add](args = (%matmul, %l_b_))
%relu = call_function[target=torch.relu](args = (%add,))
return (relu,)
```

**\[run\]** `torch.export` of `nn.Linear(3, 2)` gives ATen ops with types:

```
linear: f32[2,2] = torch.ops.aten.linear.default(input, p_weight, p_bias)
```

### 5.2 Graph IR (TIR): grammar

TIR is your own high-level IR: SSA, static shapes, no side effects except explicit KV cache ops.

```
module  := func+
func    := "func" @name "(" (%id ":" type)* ")" "->" type* "{" op* "return" %id* "}"
op      := %id ("," %id)* "=" "tir."opname %id* attrs? ":" "(" type* ")" "->" type*
type    := "tensor<" (dim "x")* dtype ("," layout)? ">"
dim     := integer | "?<=" integer
dtype   := f32 | bf16 | f16 | fp8 | i8 | i32 | i64 | i1
layout  := "{" permutation "}" (",tiled<" integer ("x" integer)* ">")?
attrs   := "{" (key "=" value),* "}"
```

### 5.3 TIR operation set (enough for an LLM decoder)

| Op | Operands, attributes | Result shape and verifier | Lowers to (StableHLO) |
| --- | --- | --- | --- |
| param, constant | name or value | Declared type | arguments, constant |
| add, sub, mul, div, max | a, b | Equal shapes after explicit broadcast | add, subtract, multiply, divide, maximum |
| exp, sqrt, rsqrt, tanh, neg | a | Same as a | exponential, sqrt, rsqrt, tanh, negate |
| relu, silu, gelu | a | Same as a; canonicalized to primitives | maximum, logistic, multiply |
| cmp, select | pred, a, b | a and b match | compare, select |
| cast | a; dtype | Same shape | convert |
| broadcast | a; dims | Mapped dims equal or 1 | broadcast\_in\_dim |
| reshape | a; shape | Element count unchanged | reshape |
| transpose | a; perm | Valid permutation | transpose |
| slice, concat | a; start, limit, axis | Bounds in range; other dims equal | slice, concatenate |
| gather | table, ids; axis | ids.shape + table tail | gather |
| reduce | a; axes, kind | Axes removed | reduce |
| matmul | a, b; transpose flags | (..., M, K) × (..., K, N) → (..., M, N) | dot\_general |
| softmax | a; axis | Same as a | exp, reduce, divide (subtract max first) |
| rms\_norm | x, w; eps | Same as x; w matches last dim | multiply, reduce, rsqrt |
| sdpa | q, k, v, mask?; causal, scale | \[B,H,Q,D\] | composite or custom\_call |
| rope | q or k, cos, sin | Same as input | slice, multiply, add, concatenate |
| kv\_read, kv\_write | cache, block\_table, values | Side effect, keeps order | custom\_call |
| quantize, dequantize | a; scale, zero\_point | dtype changes | divide, round, convert |
| all\_reduce, all\_gather, reduce\_scatter, all\_to\_all | a; groups, axis | Per collective | same-named ops |
| custom\_call | any; target | Shape function supplied | custom\_call |

**Example in TIR**

```
func @main(%x: tensor<2x3xf32>, %W: tensor<3x2xf32>, %b: tensor<2xf32>) -> tensor<2x2xf32> {
  %0 = tir.matmul %x %W : (tensor<2x3xf32>, tensor<3x2xf32>) -> tensor<2x2xf32>
  %1 = tir.broadcast %b {dims=[1]} : (tensor<2xf32>) -> tensor<2x2xf32>
  %2 = tir.add %0 %1 : (tensor<2x2xf32>, tensor<2x2xf32>) -> tensor<2x2xf32>
  %3 = tir.relu %2 : (tensor<2x2xf32>) -> tensor<2x2xf32>
  return %3
}
```

### 5.4 The same model in real StableHLO and HLO

**\[run\]** `jax.jit(f).lower(...).as_text()` (function bodies trimmed):

```
%0 = stablehlo.dot_general %arg0, %arg1, contracting_dims = [1] x [0] ... -> tensor<2x2xf32>
%1 = stablehlo.broadcast_in_dim %arg2, dims = [1] : (tensor<2xf32>) -> tensor<1x2xf32>
%2 = stablehlo.broadcast_in_dim %1, dims = [0, 1] : (tensor<1x2xf32>) -> tensor<2x2xf32>
%3 = stablehlo.add %0, %2 : tensor<2x2xf32>
%4 = call @relu(%3)      // stablehlo.maximum with 0
```

**\[run\]** After XLA's CPU optimizer, add and ReLU are one fusion:

```
%fused_computation (param_0.1: f32[2,2], param_1.3: f32[2]) -> f32[2,2] {
  %add.1 = broadcast(%param_1.3), dimensions={1}
  %add.0 = add(%param_0.1, %add.1)
  ROOT %max.2 = maximum(%add.0, %broadcast.3)
}
```

&#91;embedded content: DFG before and after operator fusion\]

### 5.5 Loop IR (LIR)

LIR is where the control flow graph appears. A function is a list of basic blocks with block arguments instead of phi nodes.

```
func   := "lir.func" @name "(" (%id ":" (memref | scalar))* ")" block+
block  := ^label "(" (%id ":" scalar)* ")" ":" instr* term
instr  := %id "=" "const" value
        | %id "=" ("add"|"mul"|"sub"|"div"|"max"|"rem"|"cmplt") %a "," %b
        | %id "=" "fma" %a "," %b "," %c
        | %id "=" "load" %m "[" %idx* "]" ("vector<" n ">")?
        | "store" %v "," %m "[" %idx* "]"
        | %id "=" "alloc" memref | "dealloc" %m
term   := "br" ^l "(" %id* ")" | "cbr" %c "," ^t "," ^f | "ret"
memref := "memref<" (dim "x")* dtype ">"
```

```
lir.func @add_relu(%m: memref<4xf32>, %b: memref<2xf32>, %y: memref<4xf32>)
^entry:          %n = const 4   %z = const 0.0   %one = const 1   %two = const 2
                 %zi = const 0   br ^head(%zi)
^head(%i):       %c = cmplt %i, %n
                 cbr %c, ^body, ^exit
^body:           %a = load %m[%i]
                 %j = rem %i, %two
                 %bv = load %b[%j]
                 %s = add %a, %bv
                 %r = max %s, %z
                 store %r, %y[%i]
                 %next = add %i, %one
                 br ^head(%next)
^exit:           ret
```

&#91;embedded content: CFG of one loop\]

## 6. HLD and tinyc, the working compiler

&#91;embedded content: tinyc lowering stages\]

### 6.1 Modules and contracts

| Module | Input → Output | Invariant it must keep |
| --- | --- | --- |
| Importer | FX graph → TIR | Every node has dtype and shape, or compilation fails loudly |
| Verifier | TIR → ok or error | Runs after every pass |
| Canonicalizer | TIR → TIR | One form per computation |
| Fusion | TIR → TIR with fused regions | No cycles; same results |
| Layout and tiling | TIR → TIR with layouts | Explicit transposes where layouts differ |
| Lowering | TIR → LIR | No tensor values remain |
| Buffer assignment | LIR → offsets | Live buffers never overlap |
| Code generator | LIR → C++, Triton or LLVM | Deterministic output |
| Runtime | Binary + tensors → results | Input order and lifetimes respected |

```
tinyc/
  python/tinyc/   backend.py importer.py runtime.py
  include/tinyc/  IR/ Passes/ Codegen/
  lib/            C++ implementation
  test/           lit + FileCheck, pytest numerical tests
  bench/          profiler scripts
```

### 6.2 A torch.compile backend end to end

**\[run\]** `tinyc.py`. It imports FX, fuses add+ReLU, emits C++, compiles it with g++ and calls it. It supports float32, 2-D results, 2-D matmul and trailing 1-D broadcast on the second add operand.

```python
import ctypes, subprocess, tempfile, operator, os
from dataclasses import dataclass, field
import torch

@dataclass(eq=False)
class Op:
    kind: str                       # param | matmul | add | relu | fused
    args: list
    shape: tuple
    name: str
    body: list = field(default_factory=list)   # scalar ops inside "fused"

KIND = {torch.matmul: "matmul", operator.matmul: "matmul",
        torch.add: "add", operator.add: "add", torch.relu: "relu"}

def import_fx(gm):                  # 1. frontend: FX graph -> our IR
    env, ops, out = {}, [], None
    for n in gm.graph.nodes:
        if n.op == "output":
            (res,) = n.args[0]
            out = env[res]
            continue
        v = n.meta["example_value"]
        if v.dtype != torch.float32:
            raise NotImplementedError(f"dtype {v.dtype}")
        if n.op == "placeholder":
            op = Op("param", [], tuple(v.shape), n.name)
        elif n.op == "call_function" and n.target in KIND and not n.kwargs:
            op = Op(KIND[n.target], [env[a] for a in n.args], tuple(v.shape), n.name)
        else:
            raise NotImplementedError(f"unsupported: {n.op} {n.target}")
        env[n] = op
        ops.append(op)
    return ops, out

def fuse_elementwise(ops, out):     # 2. pass: add -> relu becomes one loop
    uses = {}
    for o in ops:
        for a in o.args:
            uses[a] = uses.get(a, 0) + 1
    dead = set()
    for o in ops:
        if o.kind == "relu" and o.args[0].kind == "add" and uses[o.args[0]] == 1:
            add = o.args[0]
            o.kind, o.args, o.body = "fused", add.args, ["add", "relu"]
            dead.add(add)
    return [o for o in ops if o not in dead], out

def emit_cpp(ops, out):             # 3. backend: IR -> C++
    params = [o for o in ops if o.kind == "param"]
    sig = ", ".join([f"const float* {p.name}" for p in params] + ["float* out"])
    c = ["#include <vector>", f'extern "C" void kernel({sig}) {{']
    for o in ops:
        if o.kind == "param":
            continue
        if len(o.shape) != 2:
            raise NotImplementedError("only 2-D results")
        R, C = o.shape
        dst = "out" if o is out else o.name
        if o is not out:
            c.append(f"  std::vector<float> {o.name}_buf({R * C});")
            c.append(f"  float* {o.name} = {o.name}_buf.data();")
        def load(a):                # handles trailing-dimension broadcast
            return f"{a.name}[i*{C}+j]" if len(a.shape) == 2 else f"{a.name}[j]"
        if o.kind == "matmul":
            a, b = o.args
            K = a.shape[1]
            c += [f"  for (int i = 0; i < {R}; ++i)",
                  f"    for (int j = 0; j < {C}; ++j) {{",
                  "      float s = 0.0f;",
                  f"      for (int k = 0; k < {K}; ++k) s += {a.name}[i*{K}+k] * {b.name}[k*{C}+j];",
                  f"      {dst}[i*{C}+j] = s;",
                  "    }"]
            continue
        steps = o.body or [o.kind]
        expr = load(o.args[0])
        for s in steps:
            if s == "add":
                expr = f"({expr} + {load(o.args[1])})"
            elif s == "relu":
                expr = f"std_max({expr})"
        c += [f"  for (int i = 0; i < {R}; ++i)",
              f"    for (int j = 0; j < {C}; ++j)",
              f"      {dst}[i*{C}+j] = {expr};"]
    c.append("}")
    c.insert(1, "static inline float std_max(float v) { return v > 0.0f ? v : 0.0f; }")
    return "\n".join(c)

class Executable:                   # 4. runtime: build, load, call
    def __init__(self, ops, out, verbose):
        self.shape = out.shape
        src = emit_cpp(ops, out)
        if verbose:
            print(src)
        d = tempfile.mkdtemp()
        cpp, so = os.path.join(d, "k.cpp"), os.path.join(d, "k.so")
        with open(cpp, "w") as f:
            f.write(src)
        subprocess.run(["g++", "-O3", "-march=native", "-shared", "-fPIC", cpp, "-o", so], check=True)
        self.fn = ctypes.CDLL(so).kernel

    def __call__(self, *inputs):
        keep = [t.detach().contiguous() for t in inputs]
        out = torch.empty(self.shape, dtype=torch.float32)
        self.fn(*[ctypes.c_void_p(t.data_ptr()) for t in keep + [out]])
        return (out,)

def tinyc_backend(gm, example_inputs, verbose=False):
    print(gm.graph) if verbose else None
    ops, out = fuse_elementwise(*import_fx(gm))
    exe = Executable(ops, out, verbose)
    return lambda *xs: exe(*xs)
```

**\[run\]** Using it:

```python
import functools, torch
from tinyc import tinyc_backend

def model(x, W, b):
    return torch.relu(x @ W + b)

x = torch.tensor([[1., 2, 3], [4, 5, 6]])
W = torch.tensor([[1., -1], [0, 1], [1, 0]])
b = torch.tensor([-5., 1])
fast = torch.compile(model, backend=functools.partial(tinyc_backend, verbose=True), fullgraph=True)
print(fast(x, W, b))        # tensor([[0., 2.], [5., 2.]])
assert torch.allclose(fast(x, W, b), model(x, W, b))
```

## 7. LLD: C++ core and design patterns

### 7.1 Which pattern goes where

| Module | Pattern | Why |
| --- | --- | --- |
| IR construction | Builder | Keeps use lists and insertion point correct |
| Types | Flyweight (uniquing) | Type equality becomes a pointer compare |
| Graph ownership | Arena | Cheap allocation, no dangling owners |
| Traversal, printing, codegen | Visitor | Add behaviour without editing node classes |
| Passes and cost models | Strategy | Swap algorithms per target |
| Rewrites | Command (pattern objects) | Each rule is testable alone |
| Pass pipeline | Chain of responsibility | Ordered, configurable stages |
| Pass lookup | Factory + registry | Build a pipeline from a string |
| IR dumps, timing, verification | Observer | Hooks without touching passes |
| Frontends | Adapter | FX, StableHLO, ONNX into one IR |
| Targets | Abstract factory | Matching codegen, runtime and cost model per device |

### 7.2 Pass framework

**\[run\]** `g++ -std=c++17 pm.cpp` prints `greedy-rewrite changed=1 live=5`.

```cpp
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

enum class Kind { Param, MatMul, Add, Relu, FusedAddRelu };
struct Node { Kind kind; std::vector<Node*> in; int users = 0; bool dead = false; };

struct Graph {                                   // owns all nodes (arena)
  std::vector<std::unique_ptr<Node>> nodes;
  Node* output = nullptr;
  Node* add(Kind k, std::vector<Node*> in = {}) {  // Builder: keeps use counts
    for (Node* n : in) ++n->users;
    nodes.push_back(std::make_unique<Node>(Node{k, std::move(in)}));
    return output = nodes.back().get();
  }
};

struct Pass {                                    // Strategy
  virtual ~Pass() = default;
  virtual const char* name() const = 0;
  virtual bool run(Graph&) = 0;                  // true if the graph changed
};

struct Pattern {                                 // Command: one local rewrite
  virtual ~Pattern() = default;
  virtual bool matchAndRewrite(Node&) const = 0;
};

struct FuseAddRelu : Pattern {
  bool matchAndRewrite(Node& n) const override {
    if (n.dead || n.kind != Kind::Relu) return false;
    Node* a = n.in[0];
    if (a->kind != Kind::Add || a->users != 1) return false;
    n.kind = Kind::FusedAddRelu;
    n.in = a->in;                                // operand use counts unchanged
    a->dead = true;
    return true;
  }
};

class GreedyRewriter : public Pass {             // apply patterns to fixpoint
  std::vector<std::unique_ptr<Pattern>> patterns_;
 public:
  GreedyRewriter() { patterns_.push_back(std::make_unique<FuseAddRelu>()); }
  const char* name() const override { return "greedy-rewrite"; }
  bool run(Graph& g) override {
    bool any = false, changed = true;
    while (changed) {
      changed = false;
      for (auto& n : g.nodes)
        for (auto& p : patterns_) changed |= p->matchAndRewrite(*n);
      any |= changed;
    }
    return any;
  }
};

class PassRegistry {                             // Factory + registry
  std::map<std::string, std::function<std::unique_ptr<Pass>()>> makers_;
 public:
  template <class P> void add(const std::string& k) {
    makers_[k] = [] { return std::make_unique<P>(); };
  }
  std::unique_ptr<Pass> create(const std::string& k) const { return makers_.at(k)(); }
};

class PassManager {                              // Pipeline + observer hook
  std::vector<std::unique_ptr<Pass>> passes_;
 public:
  std::function<void(const Pass&, const Graph&, bool)> after;
  void add(std::unique_ptr<Pass> p) { passes_.push_back(std::move(p)); }
  void run(Graph& g) {
    for (auto& p : passes_) {
      bool changed = p->run(g);
      if (after) after(*p, g, changed);
    }
  }
};

int main() {
  Graph g;
  Node* x = g.add(Kind::Param);
  Node* w = g.add(Kind::Param);
  Node* b = g.add(Kind::Param);
  Node* m = g.add(Kind::MatMul, {x, w});
  g.add(Kind::Relu, {g.add(Kind::Add, {m, b})});

  PassRegistry reg;
  reg.add<GreedyRewriter>("greedy-rewrite");
  PassManager pm;
  pm.add(reg.create("greedy-rewrite"));
  pm.after = [](const Pass& p, const Graph& gr, bool changed) {
    int live = 0;
    for (auto& n : gr.nodes) live += !n->dead;
    std::printf("%s changed=%d live=%d\n", p.name(), changed, live);
  };
  pm.run(g);
}
```

### 7.3 The same thing in MLIR

Use MLIR once the toy works. It gives you the IR, verifier, printer, parser, pass manager and pattern driver.

**\[sketch\]** Dialect and op in TableGen:

```
include "mlir/IR/OpBase.td"
include "mlir/IR/CommonTypeConstraints.td"
include "mlir/Interfaces/SideEffectInterfaces.td"

def Tiny_Dialect : Dialect {
  let name = "tiny";
  let cppNamespace = "::tiny";
}
def Tiny_AddReluOp : Op<Tiny_Dialect, "add_relu", [Pure, SameOperandsAndResultType]> {
  let arguments = (ins RankedTensorOf<[F32]>:$lhs, RankedTensorOf<[F32]>:$rhs);
  let results = (outs RankedTensorOf<[F32]>:$out);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` type($out)";
}
```

**\[sketch\]** Rewrite pattern from StableHLO:

```cpp
struct FuseAddRelu : mlir::OpRewritePattern<mlir::stablehlo::MaximumOp> {
  using OpRewritePattern::OpRewritePattern;
  mlir::LogicalResult matchAndRewrite(mlir::stablehlo::MaximumOp max,
                                      mlir::PatternRewriter &rw) const override {
    auto add = max.getLhs().getDefiningOp<mlir::stablehlo::AddOp>();
    if (!add || !add->hasOneUse() || !isZeroSplat(max.getRhs()))  // your helper
      return mlir::failure();
    rw.replaceOpWithNewOp<tiny::AddReluOp>(max, max.getType(), add.getLhs(), add.getRhs());
    return mlir::success();
  }
};
```

### 7.4 Module specs to the leaf level

| Class | Key methods | Algorithm | Test |
| --- | --- | --- | --- |
| Importer | import(fxGraph) | One handler per ATen op in a table | Each op, plus an unsupported op |
| Verifier | verify(Graph) | Topological walk; per-op rules from 5.3 | Malformed shapes rejected |
| ShapeInference | infer(Node) | Per-op shape function; symbolic bounds | Broadcast corner cases |
| Canonicalizer | run(Graph) | Greedy patterns; constant folding; CSE; DCE | FileCheck before and after |
| FusionPlanner | plan(Graph) | Grow groups from roots; reject cycles; score by bytes saved | Multi-user producer |
| LayoutAssigner | assign(Graph) | Cost per layout; insert or remove transposes | Transpose pairs cancel |
| Tiler | tile(Loop, TargetInfo) | Search tile sizes that fit on-chip memory | Sizes not divisible by tile |
| BufferAssigner | assign(Function) | Liveness, then greedy largest-first offsets | No overlapping live ranges |
| CodeGen | emit(Function) | Visitor over LIR | Golden files and numeric diff |
| Runtime | load, run | dlopen on CPU; device API elsewhere | Repeated calls, no leaks |

## 8. Optimization passes

Run them in this order, with the verifier after each.

| # | Pass | What it does | Trap to test |
| --- | --- | --- | --- |
| 1 | Decompose | Break composite ops into primitives | Keep sdpa and norms whole if a kernel exists |
| 2 | Canonicalize, fold, CSE, DCE | Simplify | Never fold random ops |
| 3 | Pattern replacement | Find attention, norm, MoE subgraphs | Masks and scale must match exactly |
| 4 | Sharding | Add layouts and collectives | All ranks need the same collective order |
| 5 | Precision and quantization | bf16 or fp8 where safe | Accumulate in fp32 |
| 6 | Fusion | Elementwise and reduction groups | Recompute versus materialize |
| 7 | Layout | Minimize transposes | Kernel layout demands |
| 8 | Tiling and lowering | Fit tiles to memory | Tail tiles |
| 9 | Scheduling | Order ops; overlap communication | Peak memory grows |
| 10 | Buffer assignment | Reuse memory | In-place aliasing |

**\[run\]** Attention pattern replacement with `torch.fx`:

```python
import math, torch, torch.nn.functional as F
from torch.fx import symbolic_trace, subgraph_rewriter

class Attn(torch.nn.Module):
    def forward(self, q, k, v):
        s = torch.matmul(q, k.transpose(-2, -1)) / math.sqrt(64)
        return torch.matmul(torch.softmax(s, dim=-1), v)

def pattern(q, k, v):
    s = torch.matmul(q, k.transpose(-2, -1)) / math.sqrt(64)
    return torch.matmul(torch.softmax(s, dim=-1), v)

def replacement(q, k, v):
    return F.scaled_dot_product_attention(q, k, v)

gm = symbolic_trace(Attn())
matches = subgraph_rewriter.replace_pattern(gm, pattern, replacement)
print("matches:", len(matches))   # matches: 1
q, k, v = (torch.randn(2, 8, 64) for _ in range(3))
assert torch.allclose(gm(q, k, v), Attn()(q, k, v), atol=1e-5)
```

The pattern is exact: head dimension 64, no mask. A production pass reads the dimension from shapes and checks it against the constant.

**Dynamic shapes.** Three choices: recompile per shape, pad to buckets (for example 1, 2, 4, 8), or bounded dynamism with a declared maximum. Bucketing is the easiest first version.

## 9. GPU and TPU backends

| Topic | GPU | TPU |
| --- | --- | --- |
| Compute | Many streaming multiprocessors with tensor cores | TensorCores with matrix units (systolic arrays), vector and scalar units |
| Other engines | DMA copy engines | SparseCore for gather, scatter, collectives |
| Memory | Registers, shared memory, L2, HBM | On-chip buffers, HBM |
| Programming | CUDA, PTX, Triton | XLA; Pallas for custom kernels |
| Compiler style | Many small kernels launched from the host | Large whole-graph programs, static shapes preferred |
| Interconnect | NVLink and network, NCCL | ICI and data-center network; collectives are HLO ops |

### 9.1 GPU path: Inductor and Triton

Inductor lowers the FX graph to its own loop-level IR, schedules and fuses it, then generates Triton. Set `TORCH_LOGS="output_code"` to read what it generated.

**\[sketch\]** A hand-written Triton kernel for fused add+ReLU:

```python
import torch, triton
import triton.language as tl

@triton.jit
def add_relu(x_ptr, y_ptr, out_ptr, n, BLOCK: tl.constexpr):
    offs = tl.program_id(0) * BLOCK + tl.arange(0, BLOCK)
    mask = offs < n
    x = tl.load(x_ptr + offs, mask=mask)
    y = tl.load(y_ptr + offs, mask=mask)
    tl.store(out_ptr + offs, tl.maximum(x + y, 0.0), mask=mask)

def run(x, y):
    out = torch.empty_like(x)
    n = x.numel()
    add_relu[(triton.cdiv(n, 1024),)](x, y, out, n, BLOCK=1024)
    return out
```

### 9.2 TPU path: StableHLO, XLA, PJRT, Pallas

With TorchTPU, `torch.compile(backend="tpu")` builds one StableHLO program from the FX graph. XLA optimizes it and PJRT compiles and runs it. Executables are cached by graph structure, dimensions and compile options. StableHLO is immutable, so PyTorch views and in-place writes are rewritten into functional ops.

**\[sketch\]** A custom TPU kernel:

```python
import jax, torch_tpu, torch
from jax.experimental import pallas as pl

def add_relu_kernel(x_ref, y_ref, o_ref):
    o_ref[...] = jax.numpy.maximum(x_ref[...] + y_ref[...], 0)

@torch.tpu.pallas.jax_op("pallas::add_relu")
def add_relu(x: jax.Array, y: jax.Array) -> jax.Array:
    out = jax.ShapeDtypeStruct(x.shape, x.dtype)
    return pl.pallas_call(add_relu_kernel, out_shape=out)(x, y)
```

### 9.3 Custom ops inside torch.compile

**\[run\]** A custom op needs a fake (shape and dtype) rule. The compiler then keeps it as one opaque node, which is how hand-written kernels sit inside a compiled graph.

```python
import torch

@torch.library.custom_op("mylib::scaled_relu", mutates_args=())
def scaled_relu(x: torch.Tensor, scale: float) -> torch.Tensor:
    return torch.relu(x) * scale          # real kernel: C++, Triton or Pallas

@scaled_relu.register_fake
def _(x, scale):
    return torch.empty_like(x)

def show(gm, inputs):
    print(gm.graph); return gm.forward

f = torch.compile(lambda x: scaled_relu(x + 1, 2.0), backend=show, fullgraph=True)
print(f(torch.tensor([-3.0, 1.0])))       # tensor([0., 4.])
```

## 10. vLLM internals

vLLM splits work into processes. API servers handle HTTP and tokenizing. An engine core per data-parallel rank runs the scheduler and KV cache manager. One worker per accelerator runs the model. API servers talk to engine cores over ZMQ.

&#91;embedded content: vLLM step loop and paged KV cache\]

| Component | Job | Compiler relevance |
| --- | --- | --- |
| Scheduler | Picks which tokens of which requests run next | Batch shape changes every step |
| KV cache manager | Allocates fixed-size blocks; prefix reuse | Kernels index through block tables |
| Executor and worker | Drive the devices | One compiled program per device |
| Model runner | Builds tensors, calls the model, samples | Where torch.compile and buckets apply |
| Attention backend | Paged attention kernels | The main custom kernel |
| Platform plugin | Adds new hardware out of tree | Entry point `vllm.platform_plugins` |

**Continuous batching:** requests join and leave at every step. **Paged KV cache:** memory is cut into blocks, like virtual memory pages. **Preemption:** when blocks run out, a request is evicted and recomputed later.

The cache size per token is 2 × layers × KV heads × head dimension × bytes. For 32 layers, 8 KV heads, head dimension 128 and fp16 that is 128 KiB per token.

**\[run\]** A toy of the scheduler and block pool. It is a model of the ideas, not vLLM code.

```python
from collections import deque
from dataclasses import dataclass, field

BLOCK = 4

class BlockPool:
    def __init__(self, n):
        self.free = deque(range(n)); self.ref = [0] * n; self.by_hash = {}; self.hash_of = {}
    def take(self, key=None):
        if key in self.by_hash:                 # prefix cache hit
            b = self.by_hash[key]
            if self.ref[b] == 0: self.free.remove(b)
            self.ref[b] += 1; return b, True
        if not self.free: return None, False
        b = self.free.popleft()
        self.by_hash.pop(self.hash_of.pop(b, None), None)   # evict old content
        self.ref[b] = 1; return b, False
    def release(self, blocks):
        for b in blocks:
            self.ref[b] -= 1
            if self.ref[b] == 0: self.free.append(b)
    def publish(self, b, key):
        if key not in self.by_hash: self.by_hash[key] = b; self.hash_of[b] = key

@dataclass(eq=False)
class Req:
    rid: str; prompt: list; max_new: int
    out: list = field(default_factory=list)
    blocks: list = field(default_factory=list)
    done_tokens: int = 0                        # tokens already in KV cache
    def tokens(self): return self.prompt + self.out

class Scheduler:
    def __init__(self, pool, budget=8):
        self.pool, self.budget = pool, budget
        self.waiting, self.running = deque(), []

    def _grow(self, r, upto):                   # allocate blocks covering `upto` tokens
        while len(r.blocks) * BLOCK < upto:
            b, _ = self.pool.take()
            if b is None: return False
            r.blocks.append(b)
        return True

    def _preempt(self, r):                      # recompute later
        self.pool.release(r.blocks); r.blocks, r.done_tokens = [], 0
        self.waiting.appendleft(r)

    def schedule(self):
        batch, left = [], self.budget           # [(req, start, length)]
        for r in list(self.running):            # decodes and unfinished prefills
            if r not in self.running or left == 0: continue
            n = min(len(r.tokens()) - r.done_tokens, left)
            while not self._grow(r, r.done_tokens + n):
                victim = self.running.pop(); self._preempt(victim)
                if victim is r: break
            else:
                batch.append((r, r.done_tokens, n)); left -= n
        while self.waiting and left > 0:        # admit new requests
            r = self.waiting[0]; t = r.tokens()
            for i in range((len(t) - 1) // BLOCK):
                key = tuple(t[:(i + 1) * BLOCK])
                if key not in self.pool.by_hash: break
                r.blocks.append(self.pool.take(key)[0]); r.done_tokens += BLOCK
            n = min(len(t) - r.done_tokens, left)
            if not self._grow(r, r.done_tokens + n):
                self.pool.release(r.blocks); r.blocks, r.done_tokens = [], 0; break
            self.waiting.popleft(); self.running.append(r)
            batch.append((r, r.done_tokens, n)); left -= n
        return batch

    def update(self, batch):                    # after the model step
        for r, start, n in batch:
            r.done_tokens = start + n
            t = r.tokens()
            for i in range(r.done_tokens // BLOCK):
                self.pool.publish(r.blocks[i], tuple(t[:(i + 1) * BLOCK]))
            if r.done_tokens == len(t):         # prompt consumed: sample one token
                r.out.append(100 + len(r.out))  # stands in for the model
                if len(r.out) == r.max_new:
                    self.running.remove(r); self.pool.release(r.blocks); r.blocks = []

def run(sched, reqs):
    sched.waiting.extend(reqs); step = 0
    while sched.waiting or sched.running:
        batch = sched.schedule(); assert batch, "request too large for pool"
        print(step, [(r.rid, s, n) for r, s, n in batch]); sched.update(batch); step += 1

pool = BlockPool(8)
s = Scheduler(pool)
run(s, [Req("A", list(range(10)), 3)])
run(s, [Req("B", list(range(8)) + [50, 51], 2), Req("C", [7] * 12, 3)])
assert len(pool.free) == 8
```

In the second run, request B starts at position 8 because it reuses A's first two blocks.

**vLLM on TPU.** `vllm-torchtpu`, released in October 2026, is a platform plugin. Scheduler, KV cache manager and API server stay unchanged. The model is compiled with `torch.compile(backend="tpu")`, and attention, mixture-of-experts and quantized matmul are Pallas kernels ([vLLM blog](https://vllm.ai/blog/2026-10-20-vllm-torchtpu)).

**SGLang** is the other serving engine in the job text. It is known for a radix-tree prefix cache and structured generation. Pathways is Google's distributed runtime. Read both after vLLM.

## 11. Distributed execution

| Strategy | What is split | Main collective |
| --- | --- | --- |
| Data parallel | Requests or batch | None at inference; all\_reduce of gradients in training |
| Tensor parallel | Weight matrices | all\_reduce or all\_gather each layer |
| Pipeline parallel | Layers | Point-to-point send |
| Expert parallel | MoE experts | all\_to\_all |
| Context parallel | Sequence | all\_to\_all or ring |

**Sharding rule to implement:** give each tensor dimension a mesh axis or mark it replicated. For matmul(A, B): if A's rows are split, the output rows are split. If the contracted dimension is split, add an all\_reduce on the output. In PyTorch use DeviceMesh and DTensor. In XLA, Shardy propagates these annotations.

## 12. Performance debugging

**Method:** measure, find the limit (compute, memory bandwidth, communication or host), change one thing, measure again.

**Worked estimate (assumed hardware).** An 8B-parameter model in fp16 has 16 GB of weights. Decoding one token for one request reads them all. At 2 TB/s of memory bandwidth that takes at least 8 ms, so at most 125 steps per second. Batching reuses the same weight read for many requests, which is why continuous batching raises throughput.

| Symptom | Likely cause | Check or fix |
| --- | --- | --- |
| Slow first requests | Compilation | Warm up buckets; compile cache |
| Periodic latency spikes | Recompiles or preemption | `TORCH_LOGS="recompiles"`; vLLM metrics |
| Device idle gaps | Host overhead, syncs | torch.profiler; remove `.item()` calls |
| Graph breaks | Unsupported Python | `fullgraph=True`, `torch._dynamo.explain` |
| Low matrix-unit use on TPU | Narrow or ragged shapes | Padding and wider shapes |
| Time in collectives | Sharding choice | Overlap with compute; change mesh |
| Out of memory | Peak HBM | Buffer reuse, quantization, rematerialization |

| Tool | Use |
| --- | --- |
| torch.profiler | Op timeline on host and device |
| Nsight Systems and Compute | GPU kernel timeline and counters |
| XProf | TPU traces and HLO views |
| `XLA_FLAGS=--xla_dump_to=/tmp/hlo` | Dump HLO before and after passes |
| VTune, perf, flame graphs | Host CPU hot spots |

## 13. Implementation plan

| Milestone | Build | Done when |
| --- | --- | --- |
| M1 | Run tinyc; add sub, mul, silu, reshape | Random tests match eager PyTorch |
| M2 | Verifier, canonicalizer, general fusion | An MLP block compiles to two kernels |
| M3 | LIR, tiling, OpenMP, buffer assignment | Measured speed-up and lower peak memory |
| M4 | MLIR dialect and StableHLO import | lit tests pass |
| M5 | Triton backend on a GPU | Compare against Inductor on the same block |
| M6 | Run a small model in vLLM; profile it | A written bottleneck report |
| M7 | Upstream one fix or kernel | A reviewed pull request |

## 14. Sources

- [TorchTPU paper](https://arxiv.org/pdf/2610.24161): TPU hardware, lowering to StableHLO, caching, bounded dynamism, Pallas integration.
- [Introducing vLLM TorchTPU](https://vllm.ai/blog/2026-10-20-vllm-torchtpu): the TPU plugin for vLLM.
- [vLLM architecture overview](https://docs.vllm.ai/en/stable/design/arch_overview.html): processes and classes.
