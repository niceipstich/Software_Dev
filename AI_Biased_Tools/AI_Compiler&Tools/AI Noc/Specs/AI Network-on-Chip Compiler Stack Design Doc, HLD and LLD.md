# AI Network-on-Chip Compiler Stack: Design Doc, HLD and LLD

Dec 10, 2026 · @Ashfaq Ahmad

## Summary and scope

This document specifies a compiler and runtime stack for a pure AI network-on-chip (NoC) accelerator, modelled on Tenstorrent's open-source [tt-metal](https://github.com/tenstorrent/tt-metal) and [tt-mlir](https://docs.tenstorrent.com/tt-mlir/overview.html), and adds the five decisions that a spatial mesh chip forces on the compiler: partitioning, placement, mapping, routing and scheduling.

A "pure AI NoC" chip has no caches and no coherence. Every core owns a software-managed SRAM, and any core can read or write any other core's SRAM or any DRAM bank over a 2D mesh. The compiler therefore owns data movement, not only instruction selection.

| Decision | Question it answers | Compiler output | Where it lives |
| --- | --- | --- | --- |
| Partitioning | How is each tensor cut into shards and mapped onto a core grid? | Grid shape, shard shape, tile layout, block factors | TTIR to D2M lowering |
| Placement | Which physical core runs which shard, and which cores act as senders, receivers or reducers? | Logical-to-physical core map, DRAM bank assignment | New D2M placement pass |
| Mapping | Which NoC and which shape (unicast, multicast rectangle, direct gather, chain) carries each transfer? | NoC id and shape per transfer, multicast groups | New D2M mapping pass |
| Routing | Which path does each transfer take on its NoC, and how is congestion avoided? | Path and ordering class per transfer, directed-link load map | New D2M routing pass |
| Scheduling | When does each core fetch, compute, send and wait, so that compute and communication overlap? | Loop order, circular-buffer depths, semaphore protocol, kernel start order | New D2M scheduling pass, then TTKernel |

### What exists today and what this design adds

From the tt-mlir and tt-metal documentation I opened, the base stack already provides the pieces below. I did not find a dedicated pass that performs explicit placement, per-flow route selection or a communication scheduler, so those are the additions this design proposes. Treat that as a reading of the public docs, not an audit of every commit.

| Area | Already in the base stack | Added by this design |
| --- | --- | --- |
| Layout and sharding | [TTNN Optimizer](https://docs.tenstorrent.com/tt-mlir/specs/ttnn-optimizer.html) picks memory layouts and op configs, with optimization levels 0 to 2; D2M `to_layout` carries a metal layout whose leading dims are the grid shape | Mesh-aware cost model that scores shard choices by NoC traffic |
| Grid choice | D2M GridSelection infers layouts for intermediates ([ttnn-jit](https://docs.tenstorrent.com/tt-mlir/ttnn-jit.html)) | Joint partition and placement search |
| Compute and data-movement regions | `d2m.generic` with grid, block factors, indexing maps, iterator types and threads | Explicit transfer ops with route and NoC attributes |
| Fusion | Fusion of viable `d2m.generic` pairs | Fusion that is aware of CB capacity and link load |
| Kernels | TTKernel dialect maps 1-to-1 to tt-metalium kernels; reader, compute and writer kernels talk through circular buffers | Generated multicast, semaphore and chain-reduce kernels |
| Host program | `ttmetal.enqueue_program`; `ttnn.generic` carries a program descriptor with CB and semaphore config | Route tables and fabric config in the binary |
| Multi-chip | [tt-fabric](https://speakerdeck.com/tenstorrent_japan/ttdebaisujian-tong-xin-wozhi-erutt-fablicjie-shuo-part1): 1D line and ring, 2D mesh and torus, parallel routing planes | Chip-level partitioning over the fabric, as a later phase |

### Reading guide

- Hardware model: the next section; the Reference Machine parameters follow in the goals section.
- Design of the five decisions: section "Design".
- High-level design (HLD): flow diagram, per-stage change table, IR stack, runtime.
- Low-level design (LLD): algorithms, then the leaf-module table with language per component, then one complete worked example.

## Hardware model: a mesh NoC accelerator

The target is a 2D mesh of identical cores, with DRAM banks on the edge, joined by two meshes that any core can use to reach any SRAM or DRAM address.

&#91;embedded content: Reference Machine · 4x4 cores, 8 DRAM banks, 2 NoCs\]

The picture is the Reference Machine used in every example. Each core contains its own SRAM and several small RISC-V processors; a core never reads another core's circular buffer directly, it sends tiles over the NoC ([Lab 3](https://docs.tenstorrent.com/tt-metal/latest/tt-metalium/tt_metal/labs/matmul/lab3/lab3.html)).

### Execution model the compiler must target

- Data is tiled: the hardware works on 32x32 tiles, and the tile size is fixed by the matrix engine ([QuietBox 2 guide](https://docs.tenstorrent.com/tt-quietbox2-guide/builder-hacker/01-tt-metal-architecture/)).
- Each core runs three cooperating kernels: a reader that brings tiles in, a compute kernel, and a writer that sends tiles out ([Metalium guide](https://github.com/tenstorrent/tt-metal/blob/main/METALIUM_GUIDE.md)).
- Circular buffers in SRAM are the producer-consumer queues between those kernels, and they also carry the synchronization.
- Only shared SRAM is addressable over the NoC; a core's private stack is not ([memory guide](https://docs.tenstorrent.com/tt-metal/latest/tt-metalium/tt_metal/advanced_topics/memory_for_kernel_developers.html)).
- The NoC offers unicast and rectangular multicast, with semaphores for ordering.
- Several chips join through Ethernet links and tt-fabric; this document treats that as a later phase.

## Goals, non-goals and assumptions

The goal is a compiler that turns a framework graph into per-core programs whose DRAM traffic, link load and idle time are decided at compile time, with the chip described by data (a mesh descriptor) instead of constants in code.

### Goals

1. Cut DRAM traffic by reuse: every tile that several cores need is read once and multicast or forwarded over the NoC.
2. Make communication deterministic and deadlock-free: every flow has a compile-time route, NoC id and credit protocol.
3. Overlap compute and communication in every steady-state loop, using double-buffered circular buffers.
4. Stay chip-agnostic: grid size, L1 size, DRAM bank positions, NoC count and harvested rows come from a mesh descriptor, extending the `tt.system_desc` that tt-mlir modules already carry ([tt-mlir docs](https://docs.tenstorrent.com/tt-mlir/print.html)).
5. Keep both backends: the TTNN path stays for library ops, and the D2M path becomes NoC-aware.
6. Reuse the existing runtime, flatbuffer binary and program cache; add fields, do not replace them.

### Non-goals

- A new ISA or new RISC-V firmware beyond the small hooks listed in the LLD.
- Dynamic shapes in the first release; shapes are static and the program cache keys on them.
- Cycle-accurate simulation; a fast analytical model is enough for search.
- Multi-chip partitioning in the first phase; it is a later phase built on tt-fabric.

### Reference Machine used in all examples

The examples use one small abstract chip so the arithmetic can be checked by hand. Real chips are larger: for instance the Blackhole NoC grid is 17 columns by 12 rows, with Tensix tiles in columns 1 to 7 and 9 to 15 ([QuietBox 2 guide](https://docs.tenstorrent.com/tt-quietbox2-guide/builder-hacker/01-tt-metal-architecture/)).

| Parameter | Reference Machine value | Source of the real value |
| --- | --- | --- |
| Compute mesh | 4 rows x 4 columns of cores, named (r,c) | Mesh descriptor |
| Tile | 32x32 elements; a bf16 tile is 2,048 bytes | Fixed by the matrix engine |
| Per-core SRAM | Software-managed, no cache; a symbolic budget `L1` | Mesh descriptor |
| DRAM | Banks on the west and north edges, each reachable over the NoC | Mesh descriptor |
| NoCs | Two meshes with opposite dimension-order routing; by convention one carries reads, the other writes | Mesh descriptor |
| Multicast | One command writes a rectangular core range | tt-metal multicast ([Lab 3](https://docs.tenstorrent.com/tt-metal/latest/tt-metalium/tt_metal/labs/matmul/lab3/lab3.html)) |
| Coherence | None; software owns ordering through semaphores and circular buffers | tt-metal memory model |
| Link bandwidth, hop latency | Symbolic (`B_link`, `t_hop`); examples count tiles per link | Measured per chip |

## Design: partitioning, placement, mapping, routing, scheduling

The five decisions are coupled: a partition fixes which tiles must travel, placement fixes how far, mapping fixes which NoC and shape each transfer uses, routing fixes which links they load, and scheduling fixes whether the wait is hidden. The compiler decides them in that order and feeds the cost back to the first stage.

### Running example

All five decisions are explained on one problem, on the 4x4 Reference Machine: C = A x B, with A of 128x256, B of 256x128 and C of 128x128, all bf16. In 32x32 tiles that is A = 4x8, B = 8x4 and C = 4x4 tiles, and a tile is 2,048 bytes. One core-level multiply of two tiles is called a tile-matmul; the whole product is 4 x 4 x 8 = 128 tile-matmuls, so a perfectly balanced split gives each of the 16 cores 8.

The plan for this example is drawn on the mesh in the LLD section "end-to-end worked example".

### 1. Partitioning: how to split tensors across cores

Partitioning picks, per tensor, a grid shape, a shard shape and a tile layout. In tt-mlir this is the layout whose leading dimensions are the grid and whose trailing dimensions are the shard, carried by `d2m.to_layout` and `d2m.generic` (`grid`, `block_factors`, `indexing_maps`) ([D2M ops](https://docs.tenstorrent.com/tt-mlir/autogen/md/Dialect/D2MOp.html)).

The compiler enumerates legal cuts of each loop dimension (M, N, K) onto mesh axes and scores each with the cost model. Three candidates for the running example:

| Candidate | Cut | DRAM tile reads | Reduction traffic (tile-hops) | Worst directed link (tiles) | Verdict |
| --- | --- | --- | --- | --- | --- |
| (a) 2D output-stationary, no reuse | Core (r,c) owns C tile (r,c); reads A row panel r and B column panel c from DRAM | 256 (16 cores x 16 tiles) | 0 | Bank links serve every tile 4 times | Rejected: 4x the DRAM traffic |
| (b) 2D output-stationary, row and column multicast | Same cut; one core per row reads A panel r and multicasts it east; one core per column reads B panel c and multicasts it south | 64 (32 A + 32 B) | 0 | 8 | Chosen |
| (c1) K split across columns, direct gather | Core (r,c) takes K slice c (2 K-tiles), keeps 4 partial C tiles; partials sent straight to (r,0) | 64 | 96 | 12 | Rejected: hot link into (r,0) |
| (c2) K split across columns, chain reduce | Same cut; each core adds the incoming partial and forwards west | 64 | 48 | 8 | Valid; better only when K is large and M, N are small |

The counts: candidate (b) reads each A row panel (8 tiles) once and each B column panel (8 tiles) once, so 4 x 8 + 4 x 8 = 64 reads against 256 without reuse. In (c1) the three senders in a row each send 4 partial tiles over 1, 2 and 3 hops, so 4 x (1 + 2 + 3) = 24 tile-hops per row and 96 for four rows; the last link before (r,0) carries 3 x 4 = 12 tiles. The model counts tiles per directed link on one NoC.

The lesson is that partitioning cannot be chosen from FLOPs alone: (b) and (c2) read the same 64 tiles, and only the network cost separates them.

### 2. Placement: which core runs which operation

Placement maps the logical grid chosen above onto physical cores and assigns the roles inside it (compute, sender, receiver, reducer, DRAM reader). It is a mapping problem with this objective:

```latex
\min_{\pi}\; \sum_{f \in F} \mathrm{bytes}_f \cdot \mathrm{hops}\big(\pi(s_f), \pi(d_f)\big) \;+\; \lambda \cdot \max_{\ell \in L} \mathrm{load}_\ell(\pi)
```

Here F is the set of flows, s\_f and d\_f their source and destination shards, L the directed links, and lambda a tunable weight. The hard constraints come before the objective:

1. Every multicast group must be a physical rectangle, because hardware multicast writes a core range. A logical row is therefore placed on one physical row segment; a checkerboard placement turns one multicast into four unicasts.
2. Harvested or reserved rows and columns are skipped through the mesh descriptor. The map is compacted so that groups stay rectangular, and a group that cannot be made rectangular is split.
3. Senders sit on the mesh edge next to the DRAM bank they read, so the first hop is short.
4. Producer and consumer of a fused chain share a core when the shard sizes match, so the tensor stays in L1 and needs no transfer.
5. Each role respects the per-core SRAM budget: the sum of circular-buffer sizes plus kernel binaries must fit.

In the running example the compiler places A senders on column 0 (next to the west DRAM banks) and B senders on row 0 (next to the north banks). Core (0,0) is both an A sender and a B sender, which is allowed because the two roles run on different data-movement processors.

### 3. Mapping and routing: which NoC, shape and path the data takes

For every flow the compiler fixes three things: the NoC it uses, its shape (unicast, multicast rectangle, or chain hop), and its ordering class. The mesh uses dimension-order routing, so a path is determined by its endpoints and the NoC id; the compiler's lever is which flows share a NoC and which shape they take.

In the pipeline this is two passes. The Mapping pass chooses the NoC and shape of each transfer; the Routing pass derives the path from the NoC's dimension order, builds the link-load map and enforces the budget. Because a path follows from its endpoints and NoC id, Routing is thin and Mapping holds the decisions. Mapping can be merged into placement or scheduling later if it proves unnecessary.

- Reads go on one NoC and writes on the other, so output stores never queue behind input reads.
- A row multicast uses only horizontal links and a column multicast only vertical links, so the A and B streams of candidate (b) never share a link.
- A reduction uses a chain or tree, not a gather: in (c1) the link next to the reducer carries 12 tiles, in (c2) every link carries 4.
- Deadlock freedom comes from a credit protocol: a sender writes only after the receiver has signalled free circular-buffer space, so no flow waits on a buffer that cannot drain.

&#91;embedded content: Reduction routing · direct gather vs chain, 4-tile payload\]

In the direct gather, the link next to the reducer carries the partials of all three senders; in the chain, each core adds and forwards, so each link carries one partial stream.

The router solves a min-max problem: assign each flow a NoC and a shape so that the busiest directed link is as light as possible, then report the load map to the scheduler.

### 4. Scheduling: when to compute and when to communicate

Scheduling fixes the loop order, the circular-buffer depth and the semaphore protocol, so that moving tile k+1 overlaps computing tile k. Each core runs three cooperating kernels: a reader, a compute kernel and a writer, tied together by circular buffers ([Metalium guide](https://github.com/tenstorrent/tt-metal/blob/main/METALIUM_GUIDE.md)).

For candidate (b) each core runs 8 K-steps. Let t\_c be the time of one tile-matmul and t\_x the time to bring one A and one B tile to the core. With illustrative units t\_c = 3 and t\_x = 2:

| Schedule | Step time | Total for 8 steps | Reason |
| --- | --- | --- | --- |
| No overlap (single buffer) | t\_c + t\_x = 5 | 8 x 5 = 40 | Compute waits for every transfer |
| Double buffer, compute-bound | max(t\_c, t\_x) = 3 | 2 + 8 x 3 = 26 | Only the first transfer is exposed |
| Double buffer, transfer-bound (t\_x = 4) | max(3, 4) = 4 | 4 x 8 + 3 = 35, against 8 x 7 = 56 with no overlap | Compute waits for the network, so the fix is placement or routing, not the loop |

&#91;embedded content: K-loop schedule · 8 steps, no overlap vs double buffering\]

Without overlap the reader and compute kernels take turns; with depth-2 buffers the reader runs ahead until both buffers are full, so only the first transfer is exposed.

The third row matters: when a schedule is transfer-bound, the scheduler sends the problem back to the router or the partitioner instead of tuning the loop.

The scheduler also fixes the start-up order (receivers arm their buffers before any sender writes), the depth of each circular buffer within the SRAM budget, and the overlap across operators: the next operator's first reads start while the current operator drains.

### Search order and feedback

1. Partition: enumerate cuts, drop those that violate SRAM or tile alignment, keep the best few by estimated traffic.
2. Place: map each surviving cut, enforcing rectangle and harvest constraints.
3. Map and route: assign NoC and shape per flow (Mapping), then compute paths and the link-load map (Routing).
4. Schedule: choose loop order and buffer depths, estimate the makespan with the analytical model.
5. Feed back: if a stage is transfer-bound or a buffer does not fit, return to the cheapest earlier stage that can fix it, and stop after a bounded number of rounds.

## HLD: end-to-end compile flow

The flow keeps the existing tt-mlir stages and inserts a planning block on the D2M path, fed by one mesh descriptor and one cost model.

&#91;embedded content: End-to-end compile flow · 17 boxes, 5 new passes, 1 feedback loop\]

Read it top to bottom. A module enters through the frontend and TTIR, where sharding hints and the flow graph are attached. The backend choice sends library ops down the TTNN path and generated kernels down the D2M path. Inside the D2M block the passes run left to right, and the dashed arrow returns control to an earlier pass when scheduling finds a transfer-bound loop or placement runs out of SRAM. The TTNN binary joins the D2M binary at the runtime.

### Stage contract

| Stage | Reads | Writes | Fails when |
| --- | --- | --- | --- |
| Partition | Flow graph, mesh descriptor | Grid and shard shape per generic | No cut fits SRAM or tile alignment |
| Place | Grid, roles | Logical-to-physical core map | A group cannot stay a rectangle, or SRAM overflows |
| Materialize | Placement, layouts | Transfer ops in the data-movement threads | A reuse has no legal source core |
| Mapping | Transfer ops, placement, mesh descriptor | NoC id and shape (unicast, multicast, gather, chain) per transfer | A transfer has no legal shape, or no NoC assignment keeps the estimated load within budget |
| Route | Mapped transfers, placement | Path and ordering class per transfer, link-load map | Worst link exceeds the budget after the allowed rounds |
| Schedule | Routes, load map | Loop order, buffer depths, semaphore protocol | The loop is transfer-bound, or the wait-for graph has a cycle |

## HLD: flow changes needed for an AI NoC

Every stage of the flow changes, from the frontend that carries sharding intent to the runtime that loads route tables. The table lists each stage in order, what the base stack does, the change, and the new artifact it produces. Stage names follow the [tt-mlir architecture](https://docs.tenstorrent.com/tt-mlir/overview.html): StableHLO and other frontends, TTIR, then either TTNN or D2M, then TTKernel and TTMetal, then the flatbuffer binary and runtime.

| # | Stage | Base stack today | Change for the NoC | New artifact |
| --- | --- | --- | --- | --- |
| 0 | Mesh description | Module carries a system descriptor with architecture and grid | Extend it into a full mesh descriptor: core grid, harvested cores, DRAM bank coordinates, NoC count and routing order, legal multicast rectangles, per-core SRAM, link bandwidth and hop latency | `MeshDesc` attribute and a JSON or YAML file read by the compiler |
| 1 | Frontend ingestion | StableHLO, TOSA and TTNN-JIT inputs convert to TTIR | Accept optional sharding hints (mesh axes per tensor) and pass them through as TTIR attributes | Sharding hint attributes on TTIR ops |
| 2 | TTIR canonicalization and decomposition | Decompose complex ops into hardware-friendly primitives | Add a dataflow-graph view of the module: each tensor use becomes a flow with bytes and reuse count | `FlowGraph` analysis |
| 3 | Backend selection | TTNN path for library ops, D2M path for generated kernels | Keep both. On the TTNN path, extend the op model with NoC traffic estimates; on the D2M path, enable the new passes below | Backend choice per region |
| 4 | Partitioning | TTNN Optimizer chooses layouts and sharding; D2M GridSelection infers layouts for intermediates | Replace single-op layout choice with a search over (M, N, K) cuts onto mesh axes, scored by the NoC cost model | Grid, shard shape and block factors on each `d2m.generic` |
| 5 | Placement | None found in the docs I opened | New pass: map the logical grid to physical cores, assign roles, enforce rectangle, harvest and SRAM constraints | `PlacementMap` attribute (logical-to-physical core, role) |
| 6 | Communication materialization | Data movement is implicit in `d2m.generic` regions and layouts | New pass: turn each cross-core tile reuse into an explicit transfer op (unicast, multicast, forward, reduce-hop) | `d2m` transfer ops inside data-movement threads |
| 6a | Mapping | None found | New pass: choose the NoC and the shape of each transfer (unicast, rectangular multicast, direct gather, chain or tree), comparing choices with an estimated link load | MappingPlan attributes (NoC id and shape per transfer) |
| 7 | Routing | None found | New pass: derive each transfer's path from its NoC's dimension order, assign an ordering class, build the directed-link load map; reject plans over a congestion budget | `RoutePlan` attributes and a link-load report |
| 8 | Scheduling | Fusion of `d2m.generic` pairs; loop tiling | New pass: pick loop order, circular-buffer depth and semaphore protocol; estimate the makespan; send transfer-bound cases back to stage 4, 5, 6a or 7 | `SchedulePlan` attributes |
| 9 | Fusion and buffer allocation | Fusion exists; allocation is per generic | Make fusion legality depend on circular-buffer capacity and link load, and allocate SRAM across the whole fused region | Fused generics with allocated buffers |
| 10 | Lowering to TTKernel | TTKernel maps 1-to-1 to tt-metalium kernels | Lower transfer ops to multicast writes, semaphore waits and increments, and circular-buffer calls; split each core role into reader, compute and writer kernels | TTKernel functions per role, with argument specs |
| 11 | Host program generation | `ttmetal.enqueue_program` dispatches a grid; `ttnn.generic` carries a program descriptor | Emit core-range sets per role, semaphore and circular-buffer tables, and route tables | TTMetal host ops, program descriptors |
| 12 | Serialization | TTMetal and TTNN flatbuffers define the compiler-runtime interface | Add mesh, role, route, semaphore and circular-buffer tables to the schema, with a version bump | Flatbuffer schema revision |
| 13 | Runtime | Binary loading, device and tensor management, program cache | Validate the binary against the live device descriptor, include the plan hash in the program-cache key, apply core ranges, collect NoC counters | Runtime validator and counter hooks |
| 14 | Device kernels and firmware | Reader, compute and writer kernels with circular buffers; multicast and semaphore APIs | Add reusable kernel templates for multicast sender and receiver, chain reduce, and ring forward; add NoC counter reads | Kernel library headers |
| 15 | Feedback and tooling | Performance tracing | Feed measured link load and stall time back into the cost model; add a visualizer that overlays the route plan on the mesh | Calibrated cost tables, mesh visualizer |

### Cross-cutting changes

- Cost model: one analytical model, shared by stages 4 to 9, that estimates DRAM bytes, tile-hops, worst-link load, SRAM use and makespan from the mesh descriptor.
- Verification: after each new pass, a checker proves rectangle legality, SRAM fit, credit-protocol deadlock freedom and route validity; failures name the offending flow.
- Determinism: every pass is a pure function of the module and the mesh descriptor, so the same input always yields the same binary and the same program-cache key.
- Compatibility: a module without the new attributes still compiles through the existing path, with default placement and routing, so the change lands incrementally.

## HLD: IR and dialect stack

The dialects are the ones tt-mlir already defines ([overview](https://docs.tenstorrent.com/tt-mlir/overview.html)); the design adds plan data to D2M and teaches TTKernel and TTMetal to consume it.

&#91;embedded content: IR and dialect stack · 5 layers, 2 backends\]

TTNN and D2M are alternatives, not stages: TTNN keeps library ops as named operations, while D2M expands compute, data movement and synchronization into generic regions, which is why the plan lives there.

### What each dialect carries after the change

| Dialect | Carries today | Added by this design |
| --- | --- | --- |
| `ttcore` | Tile, grid, metal layout types | Mesh descriptor attribute; rectangle and harvest helpers |
| TTIR | Named ops on tensors | Sharding hint attributes; flow graph analysis result |
| TTNN | Ops that mirror the tt-nn API, with layouts | NoC traffic estimate in the op model |
| D2M | `d2m.generic` regions with grid, block factors, indexing maps, iterator types, threads; `d2m.to_layout` | Transfer ops; route, semaphore and circular-buffer plan attributes; placement attribute |
| TTKernel | Device kernel ops with argument specs | Multicast write, semaphore set, increment and wait with NoC id; rectangle and semaphore arguments |
| TTMetal | Host ops such as `enqueue_program` | Core-range sets per role; semaphore and circular-buffer creation |

## HLD: runtime and hardware interface

The compiler decides; the runtime and the device only execute and check. Keeping that split means the new binary tables are data, and the device-side code stays small.

### Binary contract

The flatbuffer binary is the interface between compiler and runtime ([tt-mlir wiki](https://deepwiki.com/tenstorrent/tt-mlir)). The revision adds these tables:

| Table | Content | Used by |
| --- | --- | --- |
| `MeshDesc` | Grid, harvested cores, DRAM bank coordinates, NoC count and order, legal multicast rectangles, SRAM size | Runtime validator |
| `CoreRoleMap` | For each logical core: physical coordinate, role set (compute, A-sender, B-sender, reducer, DRAM reader), kernel ids | Host program loader |
| `RoutePlan` | Per transfer: NoC id, shape, source, destination rectangle, ordering class, byte count | Host loader, kernel argument builder, visualizer |
| `SemaphoreTable` | Semaphore id, owner core, initial value, protocol role (receiver-ready, sender-valid) | Host loader, kernels |
| `CBTable` | Circular-buffer id, core range, page size, depth, data format | Host loader |
| `PlanHash` | Hash of all plan tables and the mesh descriptor | Program cache |

### Runtime responsibilities

1. Load the binary and compare its `MeshDesc` with the live device descriptor; refuse to run on a mismatch, with a message that names the differing field.
2. Create buffers and semaphores, apply the core-range sets, and compile or fetch kernels through the program cache keyed by the plan hash.
3. Launch programs in the order the schedule fixes: receivers armed before senders start.
4. Enforce a watchdog on semaphore waits, so a protocol bug becomes a reported timeout and not a silent hang.
5. Optionally read NoC counters after a run and write per-link measurements to a trace for the calibration loop.

### Device-side interface

Kernels use the existing tt-metal APIs: circular buffers (`reserve_back`, `push_back`, `wait_front`), NoC reads and writes, multicast writes and semaphores ([Device 2.0 data-movement guide](https://docs.tenstorrent.com/tt-metal/latest/tt-metalium/tt_metal/apis/kernel_apis/data_movement/device_api_migration_guide.html)). The design adds no new instructions. It adds templated kernel bodies that the compiler instantiates with compile-time arguments, plus read access to NoC counters for the calibration loop.

### Multi-chip path

For several chips, the same flow extends over tt-fabric, which supports 1D line and ring, 2D mesh and torus, and several parallel routing planes ([overview deck](https://speakerdeck.com/tenstorrent_japan/ttdebaisujian-tong-xin-wozhi-erutt-fablicjie-shuo-part1)). The mesh descriptor gains a chip level, and partitioning gains a chip-axis cut. This is a later phase; the first phase targets one chip.

## HLD: fit with a general AI compiler

The NoC compiler is a planner for one kind of chip. A general AI compiler, such as the layered, multi-target compiler described in the Aether high-level design (five layers plus an auto-tuner), covers many targets and plans one operator's loop nest at a time. This section says how the two relate and where the NoC compiler plugs in.

### How the two compilers differ

| Aspect | General AI compiler (Aether) | NoC compiler (this design) |
| --- | --- | --- |
| Scope | Many targets: CPU, GPU, NPU, edge | One mesh NoC accelerator |
| Unit of planning | One fused operator as a loop nest | A whole subgraph spread over the core grid |
| What a schedule contains | Tile, reorder, vectorize, parallelize, cache | Grid, core placement, NoC and shape per transfer, circular-buffer depth, semaphore protocol |
| Memory plan | One static arena in device memory | Per-core SRAM and circular buffers, plus DRAM bank assignment |
| Multi-device | Shards a model across devices | Shards a tensor across cores inside one chip; across chips only in a later phase |
| Tuning | Learned cost model plus measured timings per kernel | Analytical cost model calibrated from NoC counters |

### Where it fits

&#91;embedded content: Stack view · 5 Aether layers, 4 NoC compiler stages, 2 hardware targets\]

The recommended first integration is an external provider through Aether's bring-your-own-codegen path: Aether's partitioner marks the subgraphs the mesh can run, hands them out as StableHLO, and calls the returned binary at run time. Aether keeps its frontends, graph optimizer, quantizer, CPU and GPU paths, artifact format and runtime. The NoC compiler replaces Aether's Tensor IR scheduler and code generation for this one target.

| Option | What changes | Strength | Cost |
| --- | --- | --- | --- |
| External provider (start here) | Aether registers a pattern table for the mesh and embeds the returned binary | Small change to Aether; clear ownership of each side | Two cost models and two buffer planners |
| Native Aether backend | Aether's Tensor IR and schedule primitives gain a spatial dimension: core grid, placement, routes | One tuner and one memory planner | Large change to Aether; revisit once the provider path is stable |

### Data flow

&#91;embedded content: Data flow · 9 artifacts, 2 planning inputs, 1 feedback path\]

The artifacts change owner at the third box. Everything above it is Aether data. Below it the NoC compiler adds hints, plans and tables until the binary is returned. The mesh descriptor and cost model feed planning, and NoC counters from real runs feed the cost model back.

| Handoff | Direction | Content |
| --- | --- | --- |
| Request | Aether to NoC compiler | Subgraph in StableHLO, constants, mesh descriptor name, optimization level, planning round limit |
| Response | NoC compiler to Aether | Binary with plan tables, plan report (link load, estimated makespan), list of ops sent back for fallback |
| Run-time call | Aether runtime to mesh device | Load binary, bind input tensors, launch, read outputs and counters |

### Sequence

&#91;embedded content: Sequence · 15 steps, 4 parties, 1 re-plan loop\]

Compile time covers steps 1 to 11. Aether optimizes and marks regions; the NoC compiler legalizes the ops, runs the bounded plan loop (partition, place and map, route, schedule, verify, back to partition if a budget fails) and returns a binary that Aether embeds in its artifact. An op that cannot be legalized goes back to Aether's normal code generation. Run time is steps 12 to 14, and step 15 is the offline calibration of the cost model from the counters.

In a native backend the same planning loop would run inside Aether's compiler, between its Tensor IR and code generation stages, and steps 3, 10 and 11 would disappear.

### Open decisions

- Whether to keep the two cost models separate or share one later.
- How Aether's DRAM arena and the NoC compiler's per-core SRAM plan are reconciled at the boundary; today they do not overlap.
- Whether StableHLO is the permanent handoff format or only the first one.
- What the fallback rule is when only part of a subgraph can be legalized.

## LLD: data structures and algorithms

This section fixes the exact data each pass reads and writes, and the algorithm each one runs. Names are proposed; types in angle brackets are C++ or TableGen types.

### Core data structures

| Structure | Fields | Produced by | Consumed by |
| --- | --- | --- | --- |
| `MeshDesc` | `rows`, `cols`, `harvested: set<Coord>`, `dramBanks: vector<{id, Coord}>`, `numNoc`, `nocOrder[noc]: {XY, YX}`, `legalRects: predicate`, `l1Bytes`, `linkBw`, `hopLat` | Descriptor loader | All passes, runtime validator |
| `ShardSpec` | `tensorId`, `gridShape[2]`, `shardShape[2]`, `tileDims`, `memSpace: {L1, DRAM}`, `interleave: bool` | Partitioner | Placer, allocator |
| `Flow` | `id`, `srcShard`, `dstShards: set`, `bytes`, `reuse`, `kind: {read, write, fwd, reduce}`, `deadlineStep` | FlowGraph builder | Placer, mapper, router, scheduler |
| `PlacementMap` | `logical -> physical: map<Coord, Coord>`, `role: map<Coord, RoleSet>`, `groups: vector<Rect>` | Placer | Router, scheduler, lowering |
| MappingPlan | per flow: noc, shape: {uni, mcast, gather, chain, tree}, rect | Mapper | Router, scheduler, lowering |
| `RoutePlan` | per flow: `path: vector<DirectedLink>`, `mapping: ref to MappingPlan`, `rect`, `order`, `vc` | Router | Scheduler, lowering |
| `LinkLoad` | `map<DirectedLink, uint64 bytes>` per NoC | Router | Scheduler, visualizer |
| `SchedulePlan` | `loopOrder`, `cbDepth: map<CbId, int>`, `semProtocol`, `startOrder`, `estMakespan` | Scheduler | Lowering |

### Cost model

One function scores any plan and is shared by all five passes. Let t\_compute be the time of one tile step, t\_xfer the time to bring that step's tiles over the busiest link on the path, h the hop count and N\_steps the loop length:

```latex
T_{\mathrm{step}} = \max\big(t_{\mathrm{compute}},\; t_{\mathrm{xfer}}\big), \qquad t_{\mathrm{xfer}} = \max_{\ell \in \mathrm{path}} \frac{\mathrm{load}_\ell}{B_{\mathrm{link}}} + h \cdot t_{\mathrm{hop}}
```

```latex
\mathrm{makespan} \approx t_{\mathrm{fill}} + N_{\mathrm{steps}} \cdot T_{\mathrm{step}} + t_{\mathrm{drain}}, \qquad \text{valid only if } \sum_{b} \mathrm{depth}_b \cdot \mathrm{page}_b + \mathrm{code} \le L1
```

The model is calibrated per chip from NoC counters (stage 15 of the HLD table), so its constants come from measurement, not from the examples in this document.

### Algorithm 1: partition search

```text
for each d2m.generic G in topological order:
    cuts = enumerate assignments of loop dims {M, N, K} to mesh axes {rows, cols}
           with factors dividing the tile counts
    cuts = drop cuts where shard bytes > L1 budget or shard not tile-aligned
    for cut in cuts:
        flows = build_flows(G, cut)            # reuse = number of cores needing the tile
        cost[cut] = dram_bytes(flows) + w1 * tile_hops(flows) + w2 * est_worst_link(flows)
    keep top-k cuts by cost                    # beam width k, default 4
    propagate layout to consumers; add d2m.to_layout where shards differ
beam search across the graph; pick the lowest total cost
```

### Algorithm 2: placement

```text
input: logical grid per generic, MeshDesc, roles from the cut
1. build physical candidate set = grid minus harvested cores
2. seed: row-major map of logical rows onto physical rows nearest the DRAM banks they read
3. enforce: every multicast group is a rectangle in the physical map
      if not, swap rows or columns; if still not, split the group and record it
4. improve by simulated annealing over row and column swaps:
      cost = sum(bytes * hops) + lambda * worst_link   # from the cost model
5. reserve sender roles on edge cores adjacent to the matching DRAM bank
6. check SRAM: sum of circular-buffer sizes + code <= L1 on every core; else return failure to partitioner
output: PlacementMap
```

### Algorithm 3: mapping and routing

```text
input: flows, PlacementMap, MeshDesc
1. for each flow choose shape:
      one destination -> unicast; destinations form a rectangle -> multicast;
      reduction -> chain if link budget is tight, else tree
2. assign NoC: reads to NoC A, writes to NoC B; balance remaining flows by current link load
3. compute path of each flow from endpoints and the NoC's dimension order; add its bytes to every link on the path
4. rip-up and reroute: while worst_link > budget and rounds < R:
      take the flow crossing the worst link with the most alternatives,
      move it to the other NoC or change its shape, recompute loads
5. emit credit protocol: for each flow add (receiver-ready, sender-valid) semaphores; verify the wait-for graph is acyclic
output: RoutePlan, LinkLoad
```

Steps 1 and 2 run in the Mapping pass; steps 3 to 5 run in the Routing pass, which only derives paths and loads from the mapped NoC and shape. If Mapping is removed later, its steps move into Routing unchanged.

### Algorithm 4: scheduling

```text
input: RoutePlan, LinkLoad, PlacementMap
1. choose loop order that makes the multicast operand the outer loop when its panel is reused
2. for each circular buffer, set depth = 2 (double buffer); raise to 3 if t_xfer jitter exceeds slack and SRAM allows
3. compute T_step; if t_xfer > t_compute:
      return TRANSFER_BOUND with the busiest flow id to the caller
4. set start order: all receivers arm buffers, then senders begin
5. software-pipeline across operators: issue the next operator's first reads before the current drains,
   if the SRAM budget holds both working sets
output: SchedulePlan, estMakespan
```

### Credit protocol for one multicast flow

Sender S writes tile k to the receiver range R only when every receiver has signalled free space. Each receiver owns a `ready` semaphore on the sender; the sender owns a `valid` semaphore on each receiver.

1. Receiver: `cb.reserve_back(1)`, then increment the sender's `ready` semaphore.
2. Sender: wait until `ready == |R|`, reset it, multicast the tile into the receivers' circular buffers.
3. Sender: write the `valid` flag to the receivers with the same multicast, after the data write completes.
4. Receiver: wait on `valid`, `cb.push_back(1)`, run compute, `cb.pop_front(1)`.

Because the sender never writes before every receiver has reserved space, the flow cannot overflow a buffer, and because each wait depends only on the previous step of the same flow, the wait-for graph of one flow is acyclic.

## LLD: leaf modules to change

Every row is one leaf module. "New" means the module does not exist in the public docs I opened; "Extend" means an existing module gains fields, patterns or options. Module names follow the layout described in the [tt-mlir wiki](https://deepwiki.com/tenstorrent/tt-mlir) (headers under `include/ttmlir`, implementations under `lib`, flatbuffer schema under `include/ttmlir/Target`); confirm exact file names against the commit you build on. Names of new ops and attributes are proposals.

Language key: TableGen (`.td`) defines dialect ops, attributes and pass options and generates C++; C++ is LLVM and MLIR code; Device C++ runs on the RISC-V cores of a tile; FlatBuffers IDL is the binary schema; Python is tooling, bindings and tests.

### A. Descriptors and IR definitions

| ID | Leaf module | Change | Why | Language |
| --- | --- | --- | --- | --- |
| A1 | Mesh descriptor file format and loader | New: JSON or YAML with grid size, harvested cores, DRAM bank coordinates, NoC count and routing order, legal multicast rectangles, SRAM size, link bandwidth, hop latency | Makes the compiler chip-agnostic; nothing is hard-coded | JSON or YAML, C++ loader |
| A2 | `ttcore` mesh descriptor attribute | New: module-level attribute that extends the existing system descriptor | Passes read the mesh from the IR, so dumps are self-describing | TableGen, C++ |
| A3 | `ttcore` core coordinate, range and rectangle types | Extend: add rectangle-legality predicate and harvest-aware logical-to-physical helpers | Placement and multicast need one definition of a legal rectangle | C++ |
| A4 | `ttcore` metal layout attribute (grid-prefixed layout) | Extend: record shard order and interleave flag next to the grid | The partitioner stores its choice in the type | TableGen, C++ |
| A5 | TTIR sharding hint attribute | New: optional mesh-axis hint per tensor | Frontends can express intent | TableGen |
| A6 | `d2m.generic` op | Extend: optional placement and schedule attributes; verifier checks the grid fits the mesh | Carries the plan on each compute region | TableGen, C++ verifier |
| A7 | D2M transfer ops: multicast, unicast, forward, reduce-hop | New: explicit transfer ops with source, destination rectangle, tile count and semaphore handles | Communication becomes visible to every later pass | TableGen, C++ |
| A8 | D2M route attribute | New: NoC id, shape, rectangle, ordering class | The router's output lives in the IR | TableGen |
| A9 | D2M semaphore and circular-buffer plan attributes | New: protocol role, initial value, depth, page size | The scheduler's output lives in the IR | TableGen |
| A10 | D2M transfer verifiers | New: rectangle legal on the mesh, bytes fit the receiver page, source address in SRAM range | Fail at compile time, not on silicon | C++ |
| A11 | TTKernel multicast and semaphore ops | Extend: ensure multicast write with rectangle, semaphore set, increment and wait carry a NoC id | Keeps the 1-to-1 mapping to tt-metalium calls | TableGen, C++ |
| A12 | TTKernel argument spec | Extend: runtime arguments for rectangle corners, semaphore ids, NoC id | Per-core values differ, kernels stay shared | TableGen, C++ |
| A13 | TTMetal host ops | Extend: core-range sets per role, semaphore creation, circular-buffer creation | Host side of the plan | TableGen, C++ |

### B. Analyses and passes

| ID | Leaf module | Change | Why | Language |
| --- | --- | --- | --- | --- |
| B1 | Flow graph analysis | New: derive flows, bytes and reuse counts from indexing maps and layouts | One source of truth for traffic | C++ |
| B2 | Cost model library | New: DRAM bytes, tile-hops, directed-link load, SRAM use, makespan | Shared scoring for five passes | C++ |
| B3 | Cost model calibration tables | New: per-chip constants fitted from NoC counter traces | Measured, not guessed, constants | JSON, Python fitter |
| B4 | Partitioner (extends D2M GridSelection) | Extend: beam search over (M, N, K) cuts with the NoC cost | Replaces single-op heuristics | C++ |
| B5 | Layout propagation and `d2m.to_layout` insertion | Extend: insert re-shard only where shards differ, and charge its cost | Re-sharding can erase a partition's gain | C++ |
| B6 | Placement pass | New: Algorithm 2 of the LLD | Core mapping and roles | C++ |
| B7 | Rectangle packer (placement helper) | New: keep each multicast group a rectangle under harvest | Hardware multicast needs rectangles | C++ |
| B8 | Seeded annealing engine (placement helper) | New: deterministic improvement over row and column swaps | Same input gives the same binary | C++ |
| B9 | Communication materialization pass | New: turn each cross-core reuse into transfer ops | Makes routing possible | C++ |
| B10 | Routing pass | New: steps 3 to 5 of Algorithm 3 | Path derivation, link-load map, congestion check | C++ |
| B11 | Link-load analysis and report | New: per-directed-link bytes per NoC | Router and visualizer both need it | C++ |
| B12 | Credit-protocol and deadlock verifier | New: check the wait-for graph is acyclic and buffers cannot overflow | Prevents hangs | C++ |
| B13 | Scheduling pass | New: Algorithm 4 | Overlap and loop order | C++ |
| B14 | Circular-buffer and SRAM allocator | Extend: allocate across a fused region and honour planned depths | SRAM is the hard limit | C++ |
| B15 | D2M fusion pass | Extend: legality depends on buffer capacity and link load | Fusion that overflows SRAM loses | C++ |
| B16 | TTNN Optimizer op-model hook | Extend: add NoC traffic estimates to the op constraint and runtime queries | TTNN path stays competitive | C++ |
| B17 | Pipeline registration for the TTIR-to-TTNN and TTIR-to-TTMetal pipelines | Extend: insert the new passes, add options for beam width, rounds and link budget | One switch turns the feature on | C++ |
| B18 | Pass diagnostics | New: remarks that name the flow, link or buffer behind a rejection | Debuggable failures | C++ |
| B19 | Mapping pass | New: steps 1 and 2 of Algorithm 3 (shape selection, NoC assignment) with an estimated link load to compare choices | Holds the real routing decisions, so Routing only derives paths; can be merged into placement or scheduling later | C++ |

### C. Conversion, lowering and emission

| ID | Leaf module | Change | Why | Language |
| --- | --- | --- | --- | --- |
| C1 | TTIR-to-D2M conversion (declared in `Conversion/Passes.td`) | Extend: carry sharding hints, take the grid from the partitioner, keep indexing maps | Entry to the D2M path | TableGen, C++ |
| C2 | D2M-to-TTKernel patterns for transfers | New: multicast write, semaphore wait and increment, forward, reduce-hop | Turns plan ops into kernel calls | C++ |
| C3 | Thread splitting into reader, compute and writer | Extend: role-based splitting, so sender and receiver cores get different kernel sets | Cores differ by role inside one grid | C++ |
| C4 | TTKernel-to-C++ emission (EmitC path) | Extend: emit instantiations of the kernel templates with compile-time arguments | Readable generated kernels | C++ |
| C5 | Program descriptor builder (`ttnn.generic` path) | Extend: circular-buffer, semaphore and core-range sections from the plan | JIT path needs the same plan data | C++ |
| C6 | TTNN-JIT Python front end | Extend: accept a mesh descriptor and plan options; add plan hash to the cache key | JIT cache must not reuse a kernel built for another plan | Python |
| C7 | StableHLO ingestion | Extend: import mesh sharding annotations into TTIR hints | Framework sharding reaches the compiler | C++ |
| C8 | Python bindings | Extend: expose the mesh descriptor, plan dumps and pass options | Scripting and tests | C++ binding layer, Python |
| C9 | Builder and test-op API | Extend: helpers to build modules with sharding hints | Fast unit tests | Python |

### D. Binary schema and runtime

| ID | Leaf module | Change | Why | Language |
| --- | --- | --- | --- | --- |
| D1 | Flatbuffer schema | Extend: `MeshDesc`, `CoreRoleMap`, `RoutePlan`, `SemaphoreTable`, `CBTable`, `PlanHash`; bump version | Compiler-runtime interface | FlatBuffers IDL |
| D2 | Flatbuffer serializer | Extend: write the new tables for both TTNN and TTMetal binaries | Schema needs a writer | C++ |
| D3 | Runtime binary loader and validator | Extend: compare binary mesh with live device, name the differing field | Catch wrong-chip binaries | C++ |
| D4 | Runtime program cache key | Extend: include the plan hash | Same ops with a different plan are different programs | C++ |
| D5 | Runtime core-range and semaphore setup | Extend: build core-range sets per role, create semaphores and circular buffers from tables | Applies the plan | C++ |
| D6 | Runtime watchdog for semaphore waits | New: timeout reports the flow id and core | Protocol bugs become errors, not hangs | C++ |
| D7 | Runtime NoC counter collection | New: read per-link counters after a run | Feeds calibration | C++ |
| D8 | `ttrt` runner | Extend: flags for plan dump, counter trace and watchdog timeout | Operator tooling | Python |
| D9 | Host wrappers over tt-metal host API (core range sets, semaphore and circular-buffer creation) | Extend: thin helpers that take table rows | Keep runtime code short | C++ |

### E. Device kernels

| ID | Leaf module | Change | Why | Language |
| --- | --- | --- | --- | --- |
| E1 | Multicast sender kernel template | New: wait for receivers ready, multicast tile, send valid flag | Implements the credit protocol | Device C++ |
| E2 | Multicast receiver kernel template | New: reserve space, signal ready, wait valid, push | Receiver half of the protocol | Device C++ |
| E3 | Chain-reduce kernel template | New: receive partial, add, forward to the next core | Avoids the hot link of a gather | Device C++ |
| E4 | Ring and forward kernel template | New: forward tiles hop by hop | Used where a rectangle multicast is illegal | Device C++ |
| E5 | Reader and writer kernels | Extend: NoC id and DRAM bank come from runtime arguments | One kernel serves many placements | Device C++ |
| E6 | Compute kernel templates | Extend: keep partial sums in the destination registers across K steps | Needed for output-stationary loops | Device C++ with LLK |
| E7 | Semaphore helper headers | New: set, increment and wait with a timeout hook | Shared by E1 to E4 | Device C++ |
| E8 | NoC counter read helper | New: expose per-link counters to the runtime | Calibration | Device C++, optional firmware hook |

### F. Tooling, tests, docs and build

| ID | Leaf module | Change | Why | Language |
| --- | --- | --- | --- | --- |
| F1 | Fast analytical simulator | New: replay a plan on the mesh model and report link load and makespan | Test plans without silicon | Python |
| F2 | Mesh visualizer | New: overlay placement, routes and link heat on the mesh | Humans can inspect plans | Python, HTML and SVG |
| F3 | Per-pass lit and FileCheck tests | New: one test file per pass, covering accept and reject cases | Regression guard | MLIR text, lit |
| F4 | Unit tests for helpers (packer, annealer, cost model) | New | Pure functions are cheap to test | C++ (gtest) |
| F5 | Silicon tests: matmul, softmax, reduce, fused chain | New | Proves overlap and correctness on hardware | Python (pytest) |
| F6 | Golden comparison against a reference framework | New: tolerance checks per dtype | Numerical correctness | Python |
| F7 | Performance regression tests with link-load thresholds | New | Stops silent congestion regressions | Python |
| F8 | Build flags | New: a feature flag for the plan passes and a flag for the counter hooks | Opt-in rollout | CMake |
| F9 | Dialect and pass documentation | Extend: generated op docs plus a plan specification | Contributors need the contract | Markdown, TableGen |
| F10 | CI configuration | Extend: run F3 to F7 per change, nightly silicon | Catch breakage early | YAML |

## LLD: end-to-end worked example on the 4x4 mesh

The example compiles C = A x B (A 128x256, B 256x128, bf16) followed by a row-wise softmax over C, and shows what each pass decides. Softmax is included because it needs a reduction across the four cores that hold one row of C, which exercises routing as well as partitioning.

&#91;embedded content: Matmul plan on the 4x4 mesh · 2 multicast streams, 8 DRAM banks\]

The picture shows the matmul half of the plan. Pink arrows are A tiles moving east along each row, and green arrows are B tiles moving south along each column; a row stream uses only horizontal links and a column stream only vertical links, so they never contend.

### What each pass decides

| Pass | Decision in the example |
| --- | --- |
| Partition | 4x4 grid; core (r,c) owns C tile (r,c) and loops over K = 8 tile steps. A shard is row panel r (8 tiles), B shard is column panel c (8 tiles). Softmax uses the same grid, so C stays in L1 and no `d2m.to_layout` is inserted between the two operations. |
| Place | Identity map from logical to physical cores (no harvested cores in the Reference Machine). A senders on column 0 read from the west bank of their row; B senders on row 0 read from the north bank of their column. The softmax reducer for row r is core (r,0). |
| Materialize | Per K-step, 4 A multicasts (one per row, to cores (r,1) to (r,3)) and 4 B multicasts (one per column, to cores (1,c) to (3,c)), 1 tile each; the sender keeps its own copy. Over 8 steps that is 64 DRAM tile reads. For softmax: partial row-max and partial row-sum, 1 tile each, from every core to (r,0), then a multicast of the result back along the row. |
| Route | Mapping assigns A and B streams to NoC 0 (reads); C stores and the softmax partial exchange on NoC 1 (writes). Busiest link carries 8 tiles. The softmax payload is 1 tile, so the router picks direct gather (latency-bound) over a chain: the link next to (r,0) carries 3 tiles per phase, against 12 tiles for the 4-tile case in the partitioning table, where it picks a chain. |
| Schedule | Circular buffers of depth 2 for A and B; the sender waits for all receivers to be ready, multicasts, then signals valid. After the K loop the order is: partial max, reduce, broadcast, exp and partial sum, reduce, broadcast, divide, store. The next operator's first reads are issued during the final stores. |

Per-core SRAM for circular buffers: A 2 pages (4 KB) + B 2 pages (4 KB) + output 1 page (2 KB) + max and sum partials 2 pages (4 KB) = 14 KB with 2 KB bf16 pages, far below the 1.5 MB of SRAM a Blackhole Tensix tile holds ([memory guide](https://docs.tenstorrent.com/tt-metal/latest/tt-metalium/tt_metal/advanced_topics/memory_for_kernel_developers.html)). Accumulators stay in destination registers across the K loop.

### Illustrative IR after the pipeline

The base op fields (`grid`, `block_factors`, `indexing_maps`, `iterator_types`, `threads`) are from the [D2M ops reference](https://docs.tenstorrent.com/tt-mlir/autogen/md/Dialect/D2MOp.html); the `placement`, `schedule`, `d2m.mcast` and `noc` fields are this design's proposed syntax.

```text
%c = d2m.generic {
    grid = #ttcore.grid<4x4>,
    block_factors = [1, 1, 8],
    indexing_maps = [#mapA, #mapB, #mapC],
    iterator_types = [parallel, parallel, reduction],
    placement = #d2m.placement<map = identity, a_senders = col(0), b_senders = row(0)>,
    schedule  = #d2m.schedule<cb_depth = {a = 2, b = 2, out = 1}, loop = [m, n, k]>
} ins(%a_shard, %b_shard) outs(%c_shard) {
  ^datamovement(%cb_a, %cb_b):
    d2m.mcast %cb_a to rect<(r,1)-(r,3)> {noc = 0, sem = #sem_a}   // row stream
    d2m.mcast %cb_b to rect<(1,c)-(3,c)> {noc = 0, sem = #sem_b}   // column stream
  ^compute(%cb_a, %cb_b, %cb_c):
    %a = d2m.wait %cb_a
    %b = d2m.wait %cb_b
    linalg.generic ...                                              // tile matmul, accumulate over k
}
```

## Verification, risks and phased roadmap

The plan is verified at three levels: each pass proves its own output, the analytical simulator checks the whole plan, and silicon tests check numbers and speed.

### Verification

| Level | Check | Pass criterion |
| --- | --- | --- |
| Pass | Rectangle legality, SRAM fit, route validity, acyclic wait-for graph | Verifier accepts; a seeded bad input is rejected with the flow named |
| Plan | Simulator replays the plan; compare estimated and counted link load | Estimate within a tolerance set from calibration |
| Numerics | Output against a reference framework on random and edge inputs | Within the dtype tolerance |
| Performance | Step time against the cost model; link load against the budget | No transfer-bound loop left unreported |
| Determinism | Compile twice, hash the binary | Hashes are equal |

### Risks

| Risk | Effect | Mitigation |
| --- | --- | --- |
| Search is too slow on large graphs | Long compile times | Beam width and round limits as options; cache plans by subgraph hash |
| Cost model drifts from silicon | Bad plans chosen | Calibration loop from NoC counters; regression tests on link load |
| Harvested cores break rectangles | More unicasts, less reuse | Packer splits groups; the cost model prices the split |
| Deadlock in a new protocol | Hung device | Credit protocol, acyclicity verifier, runtime watchdog |
| Schema change breaks old binaries | Runtime refuses to load | Version field, loader accepts the previous version in read-only mode |
| Gains differ across chips | Plans tuned to one chip | Mesh descriptor carries all chip facts; no constants in passes |

### Phased roadmap

| Phase | Scope | Exit gate |
| --- | --- | --- |
| 1 | Mesh descriptor, flow graph, cost model, visualizer; no behaviour change | Cost model reproduces measured link load on one matmul within the calibrated tolerance |
| 2 | Partitioner with NoC cost, placement pass, rectangle packer | 2D matmul plan with row and column multicast matches the hand-written reference |
| 3 | Transfer ops, mapping pass, routing pass, credit verifier, device kernel templates | Multicast and chain-reduce kernels run on silicon with correct results |
| 4 | Scheduling pass, CB allocator, fusion legality | Compute and transfer overlap measured in a steady-state loop; transfer-bound cases reported |
| 5 | Binary schema, runtime validator, program-cache key, watchdog | Wrong-chip binary refused; cache keys differ across plans |
| 6 | Multi-chip partitioning over tt-fabric | Same plan flow over a two-chip mesh |

## Sources

Search results read on 2026-12-10; the pages were retrieved as search excerpts, not opened in full. Module names in the leaf tables should be confirmed against the repository commit you build on.

- [tt-mlir overview and dialect examples](https://docs.tenstorrent.com/tt-mlir/overview.html): TTIR, TTNN, D2M, TTKernel, TTMetal flow
- [tt-mlir wiki (DeepWiki)](https://deepwiki.com/tenstorrent/tt-mlir): conversion passes, repository layout, flatbuffer interface
- [D2M ops](https://docs.tenstorrent.com/tt-mlir/autogen/md/Dialect/D2MOp.html): `d2m.generic` attributes, `d2m.to_layout`, metal layout
- [TTNN Optimizer specification](https://docs.tenstorrent.com/tt-mlir/specs/ttnn-optimizer.html) and [optimizer usage](https://docs.tenstorrent.com/tt-mlir/optimizer.html): layout and sharding choice, optimization levels
- [TTNN-JIT](https://docs.tenstorrent.com/tt-mlir/ttnn-jit.html): GridSelection, D2M fusion, `ttnn.generic` program descriptor
- [TT-MLIR print documentation](https://docs.tenstorrent.com/tt-mlir/print.html): system descriptor with architecture and grid
- [Metalium guide](https://github.com/tenstorrent/tt-metal/blob/main/METALIUM_GUIDE.md): reader, compute, writer kernels, circular buffers, 32x32 tiles
- [Device 2.0 data-movement guide](https://docs.tenstorrent.com/tt-metal/latest/tt-metalium/tt_metal/apis/kernel_apis/data_movement/device_api_migration_guide.html): NoC, circular-buffer and semaphore APIs
- [Memory for kernel developers](https://docs.tenstorrent.com/tt-metal/latest/tt-metalium/tt_metal/advanced_topics/memory_for_kernel_developers.html): shared SRAM, NoC addressing rules
- [Lab 3: multicast](https://docs.tenstorrent.com/tt-metal/latest/tt-metalium/tt_metal/labs/matmul/lab3/lab3.html): unicast and multicast over the 2D NoC, semaphores
- [QuietBox 2 architecture guide](https://docs.tenstorrent.com/tt-quietbox2-guide/builder-hacker/01-tt-metal-architecture/): Blackhole grid layout, no coherence
- [tt-fabric overview deck](https://speakerdeck.com/tenstorrent_japan/ttdebaisujian-tong-xin-wozhi-erutt-fablicjie-shuo-part1): topologies and routing planes
