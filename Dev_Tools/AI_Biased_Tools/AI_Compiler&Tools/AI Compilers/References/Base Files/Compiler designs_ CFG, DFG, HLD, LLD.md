# Compiler designs for the AI stack

Five compilers from your document. Each tab: architecture, control flow (CFG), data flow (DFG), high-level design, low-level design.

## 1 AI compiler

XLA, TVM, TT-Forge, torch.compile style. Model graph in; host code, device kernels and NoC config out.

### Architecture

Model (PyTorch, ONNX, JAX)

Frontend importer

Graph IR passes

Parallelism planner

Tensor and loop IR

Hardware-aware IR

Codegen

Host code + kernels + NoC config

## CFG: control flow

Driver

compile(model)

Capture graph

Capture ok?

Split at graph break, host fallback

Build pass pipeline

Graph pass manager (fixpoint loop)

Run next pass

IR changed?

Re-run pipeline (loop back)

Verify IR

Frozen graph

Tile search

Enumerate tile sizes

Fits SRAM?

Score with cost model

Budget left?

Best schedule

Shapes

Dynamic shapes?

Bucket, symbolic dims or recompile guard

Specialized graph

## DFG: data flow

Main data path

Model + weights

Graph IR (shapes, dtype, layout)

Fused graph

Sharded graph per core group

Loop IR (tiles, buffers)

HW IR (matmul, vector, DMA ops)

Artifacts

Side inputs

Hardware model (SRAM, engines, NoC)

Cost model + auto-tuner

Feeds fusion, sharding, tiling

Weights

Constants

Fold + re-layout + quantize

Binary blob

## HLD

- Layered IRs: graph, tensor/loop, hardware. Each lowers to the next.
- Pass manager with a verifier after each pass, so failures point at one pass.
- Planner and tiler are driven by one cost model plus a hardware description, so retargeting means a new description.
- Outputs three separate artifacts: host glue, device kernels, NoC/DMA config.
- Typically built on MLIR; LLVM is reached only after lowering to loops.

## LLD

- `Node{op, inputs, shape, dtype, layout, attrs}`; `Graph` in topological order with use-lists.
- Pass interface: `bool run(Graph&)` returning changed. Rewrites are pattern based (match, check single-use, replace).
- Shape inference: one function per op. Broadcast and matmul rules assert on mismatch.
- Fusion: matmul + bias + relu when each intermediate has one user (as in your mini compiler).
- Schedule struct: loop order, tile sizes, double-buffer flag, SRAM address. Cost is roughly max(compute time, transfer time).
- Buffer planning: liveness intervals then interval coloring to reuse SRAM.

Legend: data / input pass or stage decision output. CFG here means the compiler's own execution flow (loops, branches, retries). DFG means how its IR and artifacts flow between stages. Details of proprietary tools are generic.