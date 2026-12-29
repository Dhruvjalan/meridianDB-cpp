# AGENTS.md — Meridian

## Mission

Build **Meridian**, a disk-backed spatial DBMS and deterministic C++20 vehicle-routing optimization engine, with a thin React/TypeScript visualization frontend.

Treat the technical PRD (`meridian-cpp-technical-PRD.md`, version 2.0) as the product specification. Read it before making architectural or implementation decisions. This repository is intended to become a reproducible, testable, systems-level engineering project—not a mock dashboard or a collection of disconnected demonstrations.

The implementation must be incremental, buildable, testable, and safe. Do not claim a feature is complete until it is implemented, tested, and documented.

## 1. Non-negotiable engineering rules

1. **Engine language:** C++20. Do not implement engine functionality in Python, JavaScript, or another language.
2. **No ML:** This is a deterministic, open-loop algorithmic system. Do not introduce machine learning, model training, inference services, or probabilistic prediction.
3. **Core isolation:** `engine/` must not depend on HTTP, React, browser APIs, or frontend code. The server and CLI are adapters around the core.
4. **Determinism:** Algorithms that use randomness must accept an explicit seed. The same input, configuration, and seed must produce reproducible results, subject to documented platform-level floating-point limitations.
5. **Measured timings:** Measure algorithm and engine timings inside C++ with `std::chrono::steady_clock`. Do not include HTTP serialization, network time, or frontend rendering in engine timing metrics.
6. **Correctness before performance:** Establish invariants and tests before optimizing data structures or hot loops.
7. **No fake functionality:** Never return fabricated query rows, route paths, benchmark results, metrics, or successful import counts. Unsupported operations must return a clear error.
8. **No silent data loss:** Failed imports, page writes, index updates, or WAL recovery must not silently discard records or report success.
9. **Explicit errors:** Validate API inputs, file paths, IDs, numeric ranges, capacities, time windows, and algorithm names. Return actionable errors without crashing the process.
10. **Portable development:** Prefer CMake-based, standard C++20 code that can build on Windows 11 and Linux/WSL2. Avoid shell-specific assumptions in core build logic.
11. **Keep dependencies deliberate:** Use the PRD's proposed technologies where practical: CMake, `cpp-httplib`, `nlohmann/json`, and Catch2 or GoogleTest. Pin or document dependency versions and acquisition methods. Do not add dependencies without explaining why.
12. **No destructive actions without approval:** Never delete, overwrite, reset, clean, reformat, or replace user data or existing project files unless the task explicitly requires it and the affected paths are clear. Before any destructive operation, inspect the target and explain the consequence. Do not run `git reset --hard`, `git clean -fdx`, broad recursive deletion, or equivalent commands.
13. **Preserve existing work:** Inspect the repository and its Git status before editing. Do not overwrite existing implementation merely to match a preferred layout. Extend or refactor carefully.
14. **No secrets:** Do not commit credentials, access tokens, private API keys, personal data, or machine-specific absolute paths. Use environment variables or local configuration files excluded by `.gitignore`.
15. **Documentation is part of completion:** Update build instructions, API documentation, design notes, and limitations whenever behavior changes.

## 2. Required workflow for every task

Before implementation:

1. Inspect the repository tree, current branch, `git status`, existing build system, and relevant source/tests.
2. Read the relevant PRD sections and this file.
3. Identify the smallest coherent implementation slice.
4. State the intended files and behavior before making broad changes.
5. Check whether the PRD leaves a decision unresolved. If it does, do not silently invent a product requirement. Choose a conservative, reversible implementation only when necessary, document the assumption, and ask the user when the choice materially changes architecture, data compatibility, or expected behavior.

During implementation:

1. Make small, logically grouped changes.
2. Keep public interfaces narrow and documented.
3. Add or update tests with each feature.
4. Build and run focused tests after each meaningful change.
5. Keep compiler warnings enabled and resolve warnings introduced by the change.
6. Avoid unrelated formatting churn and unrelated refactors.
7. Do not weaken or remove tests to make a build pass.

Before reporting completion:

1. Build the affected targets from a clean or clearly described build state.
2. Run the relevant unit, integration, and recovery tests.
3. Run formatting/static checks if configured.
4. Inspect `git diff` and `git status`.
5. Report exactly what works, what was tested, the commands used, and any remaining limitations. Distinguish implemented, partially implemented, and not implemented features.

If a build or test cannot be run, say why. Do not imply it passed.

## 3. Architecture and dependency boundaries

Follow the PRD's separation:

```text
React + TypeScript frontend
        |
        | HTTP / JSON
        v
Thin C++ HTTP server
        |
        v
C++20 Meridian core library
  |        |         |        |
Storage  Spatial    Graph     VRP/VRPTW
  |        |         |        |
  +--------+---------+--------+
           |
        CLI / Tests
```

Suggested repository structure:

```text
CMakeLists.txt
engine/
  storage/
  spatial/
  graph/
  vrp/
  query/
  bench/
server/
cli/
tests/
data/
web/
```

The existing repository may use a different structure. Do not reorganize it solely for cosmetic conformity. Keep the same logical boundaries.

### Core modules

- `storage/`: page file, pager, buffer pool, slotted pages, WAL, recovery.
- `spatial/`: MBR geometry, distance calculations, common spatial-index interface, R-tree, R+-tree, R*-tree.
- `graph/`: CSR graph, Dijkstra, A*, bidirectional A*.
- `vrp/`: VRP instance and solution models, feasibility validation, initial solutions, ALNS operators, local search, objective evaluation.
- `query/`: lexer, parser, AST, validation, executor for the supported query language.
- `bench/`: reproducible benchmark runner and CSV/JSON exporters.
- `server/`: HTTP routing, JSON validation/serialization, error mapping. Keep business logic out of handlers.
- `cli/`: command-line interface over the same core APIs.
- `web/`: visualization and user interaction only. Do not duplicate authoritative algorithms in the browser.

## 4. Storage engine requirements

### Page management

The PRD specifies fixed-size database pages of 4096 or 8192 bytes, a configurable buffer pool, and LRU or Clock eviction.

- Make page size a database-format property and validate it when opening a database.
- Define a stable, explicit on-disk format. Do not serialize raw C++ structs directly if padding, alignment, endianness, or compiler ABI can affect the format.
- Use explicit encode/decode routines and bounds checks for persistent fields.
- Validate page IDs, offsets, entry counts, lengths, and page checksums before accessing page contents.
- Track dirty state and pin/reference state correctly in the buffer pool.
- A page must not be evicted while pinned.
- Define and test behavior when the buffer pool is full and every frame is pinned.
- Avoid holding global locks across disk I/O unless the design explicitly requires it.
- Make file I/O failures visible to callers.

### Header and index pages

The PRD proposes a database header containing magic, schema version, page size, root page ID, index type, total page count, record count, free-list head, and checksum. It also proposes page headers with page ID, parent ID, leaf flag, entry count, free-page link, and LSN.

Treat these as logical fields, not permission to write native structs directly. Define exact byte offsets, widths, validation rules, and versioning.

The PRD's example magic value and comment should be treated as a proposed format identifier; verify its byte representation and document the chosen encoding before freezing the format.

### WAL and crash recovery

The WAL is append-only and records transaction/operation identity, page location, before/after bytes, and LSN information.

Before implementing recovery, write down and test the chosen WAL protocol, including:

- When a log record becomes durable.
- When a dirty data page may be flushed.
- How page LSNs are compared with log LSNs.
- How incomplete transactions are handled.
- How torn or truncated log records are detected.
- How checkpoints and log truncation work, if supported.
- Whether the implementation provides atomicity, durability, or a narrower documented guarantee.

Do not claim ACID compliance unless the implemented protocol and tests justify it. Start with a clearly scoped single-process/single-writer design unless concurrency is explicitly designed and tested.

A crash-recovery test must use a child process or another realistic interruption mechanism. A test that only calls a recovery function in the same uninterrupted process is not sufficient evidence of crash safety.

### Slotted data pages

Implement safe variable-length record handling with explicit slot metadata, bounds checks, and compaction behavior. Test insert, read, update, delete, reuse, page-full, and malformed-page cases.

## 5. Spatial indexing requirements

All spatial indexes must implement one common interface equivalent to:

```cpp
insert(const MBR& mbr, uint64_t rid)
remove(const MBR& mbr, uint64_t rid)
query_bbox(const MBR& box, std::vector<uint64_t>& out)
query_radius(double lat, double lon, double radius_m, std::vector<uint64_t>& out)
query_knn(double lat, double lon, size_t k, std::vector<uint64_t>& out)
```

Use consistent ownership and error semantics across implementations. Avoid leaking implementation-specific behavior through the common interface.

### Geometry correctness

- Define and document coordinate order as latitude/longitude at API boundaries and in storage.
- Validate finite coordinates and legal latitude/longitude ranges.
- Define MBR validity: minimum coordinates must not exceed maximum coordinates.
- Use a documented Earth-distance model for radius and nearest-neighbor queries. The PRD refers to Haversine distance; use it consistently for exact distance filtering and ranking.
- Do not treat a rectangular MBR prefilter as an exact radius result. Apply an exact distance check after candidate retrieval.
- Handle longitude wraparound and polar edge cases deliberately, or document supported geographic limits.
- Define deterministic tie-breaking for k-NN results, such as distance then record ID.
- Ensure query results do not contain duplicate RIDs unless the API explicitly documents that behavior. R+-tree object duplication must be hidden or deduplicated at the interface boundary.

### R-tree

Implement area-enlargement subtree selection and a documented split strategy. The PRD names quadratic splitting as the baseline.

### R+-tree

Enforce the intended zero-overlap property for internal-node regions. Document how spanning objects are clipped or duplicated, how duplicates are tracked, and how deletion remains correct. Do not claim zero overlap unless invariant tests verify it.

### R*-tree

Implement overlap-aware subtree selection, margin/perimeter-aware split selection, and forced reinsertion. The PRD proposes 30% reinsertion; make this a named, configurable or explicitly fixed policy and test it. Ensure reinsertion cannot recurse indefinitely.

### Spatial invariants and tests

At minimum test:

- Empty tree and single-entry tree.
- Root and non-root splits.
- Deep trees and repeated split cascades.
- Duplicate coordinates with distinct RIDs.
- Repeated insertion and deletion.
- Deletion of missing entries.
- Query boxes touching boundaries.
- Degenerate point MBRs.
- Radius zero and invalid radius.
- k = 0, k larger than result count, and equal-distance ties.
- Randomized operation sequences checked against a brute-force reference set.
- Persistence and reopen behavior if indexes are persisted.

Benchmark R-tree, R+-tree, and R*-tree only on equivalent data, page sizes, buffer-pool settings, and query workloads. Include warm/cold cache context and seeds.

## 6. OSM import and road graph

The PRD targets OSM nodes, ways, and tags, with regional extracts from Geofabrik.

- Support streaming import; do not load an arbitrarily large PBF/XML file wholly into memory.
- If using libosmium, document the dependency and supported input format. If using a custom XML parser, do not claim PBF support.
- Validate malformed records and report skipped records with reasons and counts.
- Preserve OSM IDs as 64-bit values.
- Handle missing way-node references explicitly.
- Define supported highway tags, speed defaults, access restrictions, one-way semantics, and unsupported road classes. Do not assume every OSM way is routable.
- Define how coordinates and node IDs are mapped to compact graph vertex IDs.
- Keep graph construction deterministic for the same input and configuration.
- Document whether turn restrictions, turn costs, traffic, elevation, and vehicle-specific access are unsupported. Do not silently imply they are modeled.

The CSR graph must have `row_ptr` of size `V + 1`, and edge arrays with consistent lengths. Validate monotonic row offsets, final offset equal to edge count, and every neighbor index within range.

The PRD lists distance and time edge weights. Define how travel time is derived from road length and speed, including fallback speeds. Treat the units as explicit API and code-level contracts.

## 7. Shortest-path algorithms

Implement:

- Dijkstra with a binary min-heap baseline.
- A* with an admissible Haversine-based heuristic.
- Bidirectional A* with a documented stopping condition and correctness argument.

Requirements:

- Define whether the optimized metric is distance or travel time.
- For time routing, ensure the heuristic remains admissible using a defensible maximum speed bound.
- Return a clear unreachable result when no path exists.
- Validate source and destination IDs.
- Reconstruct paths safely and detect invalid predecessor chains.
- Use deterministic tie-breaking where practical.
- Report settled/expanded nodes, peak priority-queue size, and engine elapsed time.
- Compare A* and bidirectional A* costs against Dijkstra on the same graph. Exact equality may require tolerance for floating-point weights; document the tolerance and ensure the algorithms use compatible cost arithmetic.

Do not report a path as optimal if the selected heuristic or stopping condition does not establish optimality.

## 8. VRP and VRPTW solver requirements

Support CVRP and CVRPTW with explicit instance, vehicle, customer, depot, and solution types.

### Feasibility

A solution validator is authoritative. It must independently verify:

- Every required customer is served exactly once, unless the instance explicitly permits optional customers.
- No unknown customer is served.
- Vehicle capacity is not exceeded.
- Routes start and end at the correct depot, according to the instance model.
- Time-window constraints and service durations are respected.
- Travel and waiting times are accumulated consistently.
- Vehicle availability/count constraints are respected.
- All objective components are finite and valid.

Do not rely on the solver's incremental feasibility bookkeeping as the only validation. Recompute feasibility independently before returning a solution.

### Initial solution methods

Implement the PRD's Clarke–Wright Savings and parallel greedy insertion approaches with capacity and time-window feasibility checks.

### ALNS

The PRD specifies:

Destroy operators:
- Random removal.
- Shaw/relatedness removal using documented distance, time-window, and demand terms.
- Worst removal.
- Route removal.

Repair operators:
- Greedy best-position insertion.
- Regret-2 insertion.
- Regret-3 insertion.
- Noise-perturbed insertion.

Also support the specified local-search moves where implemented:
- 2-opt.
- Relocate.
- Swap(1,1).

Use seeded random-number generators. Keep operator selection, scoring, weight updates, and acceptance criteria testable independently.

The PRD proposes simulated-annealing acceptance and segment-based roulette-wheel weight updates. Define all parameters (`rho`, cooling factor, initial temperature, segment length, operator scores, reward values, and minimum weights) in a configuration object with validated ranges. Do not bury unexplained magic constants in the implementation.

Record an anytime convergence trace from the C++ solver. Do not fabricate intermediate points or infer them from the final answer.

### Objectives and benchmark comparison

Define objective ordering explicitly. In VRPTW, the PRD notes that vehicle count is often a primary hierarchical objective. Do not replace a lexicographic objective with an arbitrary weighted sum without documenting and validating the choice.

Only the post-hoc evaluator may load Best-Known Solutions (BKS) for gap calculation. The solver must not read BKS data or use it to guide search.

Handle zero or missing BKS values without division by zero. Validate that the compared objective definitions and units match before reporting a gap.

## 9. Query language

Implement the query language as a real lexer → parser → AST → validation → executor pipeline.

The PRD gives examples for:

- `INSERT NODE ... TAGS ...`
- `SELECT ... WITHIN_RADIUS ... USING index=...`
- `SELECT ... IN_BBOX ...`
- `ROUTE FROM ... TO ... USING ...`
- `SOLVE VRPTW ...`

Do not implement SQL by splitting strings or using fragile regular expressions. Support only documented grammar. Return line/column-aware syntax errors where feasible.

Before implementing the full language, define a grammar and representative valid/invalid examples. Clarify the meaning of identifiers such as `node_101`, `query_set`, and the `CUSTOMERS` selector. If a query feature cannot be represented by the current data model, report it as unsupported rather than returning placeholder data.

## 10. HTTP API and server

Implement the PRD endpoints as thin adapters:

- `GET /health`
- `POST /osm/import`
- `POST /query`
- `POST /index/mbrs`
- `POST /route`
- `POST /solve/vrp`
- `POST /benchmark/run`

For each endpoint:

1. Validate required JSON fields and types.
2. Validate numeric ranges and enum values.
3. Enforce request-size and time-budget limits.
4. Return consistent JSON success/error structures.
5. Avoid exposing internal filesystem paths or sensitive host information in errors.
6. Keep handlers thin; delegate to core services.
7. Do not block unrelated requests indefinitely during long imports or solves. Use an explicit execution model and document cancellation/timeout behavior.
8. Do not accept arbitrary server-side file paths from untrusted clients. For OSM import, use a configured data directory, an allowlisted dataset identifier, or a local-only trusted mode. Reject path traversal and paths outside the approved root.
9. Bind to loopback by default during development. Do not expose the server publicly without an explicit deployment and security review.
10. Add endpoint-level tests for valid requests, malformed JSON, missing fields, invalid values, oversized requests, and core errors.

The PRD's `/osm/import` example includes a `filepath`; treat it as a local trusted development interface only unless a secure dataset-selection mechanism is implemented.

## 11. CLI

The CLI must use the same core APIs as the HTTP server. Provide clear help, argument validation, non-zero exit codes on failure, and stable machine-readable output modes where useful. Do not duplicate algorithms in CLI command handlers.

## 12. Frontend

Use React 18, Vite, and TypeScript as specified by the PRD. Use Leaflet or MapLibre for map rendering and Recharts or Chart.js for charts. Tailwind CSS is the proposed styling system.

Frontend responsibilities:

- Import/select a supported OSM dataset.
- Submit spatial queries and display results.
- Visualize R-tree-family MBRs when the API provides valid boxes.
- Visualize shortest paths and vehicle routes using returned coordinates.
- Display benchmark measurements and ALNS convergence/operator-weight traces.
- Show loading, empty, error, and partial-result states.
- Make units, algorithm selection, seed, and time budget visible where relevant.

Frontend must not:

- Reimplement spatial indexes, shortest-path algorithms, or VRP solvers.
- Invent data when the backend is unavailable.
- label data as live if it is a static sample.
- silently convert units or coordinate order.
- render untrusted server strings as HTML.

Use typed API request/response models. Handle network errors and cancellation. Keep map rendering responsive for large result sets; use clustering, canvas/WebGL, or limits when appropriate.

## 13. Benchmarking and telemetry

Collect metrics at the layer where they are defined.

### Storage and spatial

- Query p50, p95, p99, and mean latency.
- Page reads and disk I/O per query.
- Buffer-pool hit ratio.
- Tree height and fill factor.
- MBR overlap/dead-space metrics, with precise definitions.
- Index build/bulk-load time and insertion throughput.
- WAL bytes and data-page bytes for write-amplification calculations.

### Graph

- Query time.
- Settled/expanded nodes.
- Peak priority-queue size.
- Path-cost comparison against Dijkstra.

### VRP/VRPTW

- Total route cost and units.
- Optimality gap against compatible BKS.
- Vehicle count.
- Anytime `(elapsed_ms, cost)` trace.
- Operator selection/weight history.
- Iterations per second and feasibility rate.
- Multi-seed mean and standard deviation.

Benchmark requirements:

- Use `steady_clock`.
- Exclude HTTP serialization and frontend work from engine timings.
- Record compiler, build type, OS, CPU, page size, buffer-pool size, dataset identity, dataset size, algorithm settings, seed, and cache state.
- Separate setup/build time from query/solve time.
- Do not compare measurements from materially different configurations without labeling the difference.
- Run multiple seeds for stochastic ALNS experiments and report the number of runs.
- Export valid CSV and JSON with stable schemas.
- Avoid claiming one index or algorithm is faster based on a single noisy run.

## 14. Datasets and licensing

The PRD identifies:

- OSM regional extracts via Geofabrik.
- Solomon VRPTW instances.
- Homberger/Gehring instances.
- Synthetic clustered latitude/longitude data.

Do not download large datasets automatically. First estimate size, storage, and runtime, and ask before downloading or committing them. Prefer documented scripts or instructions that let the user obtain datasets locally.

Do not commit large raw datasets unless explicitly requested. Add appropriate ignore rules and document expected directory layout. Preserve dataset attribution and licensing notices. Do not assume that all benchmark files have identical formats or redistribution permissions.

Use small, deterministic fixtures for automated tests. Keep large performance benchmarks separate from normal unit-test runs.

## 15. Build, test, and development environment

Use CMake 3.22 or newer and C++20. Support a documented Windows 11 workflow and, where feasible, Linux/WSL2.

- Detect compiler and platform rather than hard-coding one compiler.
- Keep generated build output outside source directories, for example `build/`.
- Provide clear CMake options for tests, server, CLI, and optional dependencies.
- Do not require Python to build or run the engine.
- If helper scripts use Python, keep them outside engine runtime/build requirements and document them as optional tooling.
- Do not assume Visual Studio, MinGW, Ninja, or a particular generator is installed. Inspect the environment and provide commands appropriate to the available toolchain.
- Never delete a build directory without checking whether it contains user data or custom configuration.

Recommended test layers:

1. Unit tests for geometry, serialization, page management, tree operations, graph algorithms, parser, and VRP feasibility.
2. Property/randomized tests against simple reference implementations.
3. Integration tests for database reopen, import, query, route, solve, and API behavior.
4. Crash/recovery tests for WAL.
5. Deterministic regression tests with fixed seeds.
6. Separate performance benchmarks that do not make ordinary unit tests flaky.

## 16. Suggested implementation order

Follow the PRD roadmap, but keep each stage independently buildable:

### Stage 0 — Repository audit and foundations
- Inspect existing files and toolchain.
- Establish CMake targets, compiler warnings, test framework, formatting policy, and CI if appropriate.
- Add a minimal executable and test proving the build works.
- Document Windows and Linux/WSL2 build commands.

### Stage 1 — Geometry and storage foundation
- MBR and Haversine utilities.
- Explicit on-disk encoding and database header.
- Page file and pager.
- Buffer pool with selected eviction policy.
- Slotted pages.
- Unit and persistence tests.

### Stage 2 — Baseline R-tree
- Common spatial interface.
- R-tree insert, split, search, delete, and validation.
- Brute-force cross-check tests.
- Basic spatial benchmark harness.

### Stage 3 — OSM and graph
- Streaming OSM import.
- Way filtering and graph construction policy.
- CSR graph validation.
- Dijkstra, then A*, then bidirectional A*.
- Route correctness tests.

### Stage 4 — CVRP/CVRPTW
- Instance parser and data model.
- Independent feasibility validator.
- Clarke–Wright and greedy insertion.
- ALNS operators, acceptance, and adaptive weights.
- Local search and benchmark evaluator.

### Stage 5 — R+-tree, R*-tree, and WAL recovery
- R+-tree duplication/clipping and invariants.
- R*-tree selection, split, and forced reinsertion.
- WAL protocol, recovery, and process-interruption tests.
- Side-by-side index benchmarks.

### Stage 6 — Query language, CLI, and HTTP server
- Grammar, lexer, parser, AST, executor.
- CLI commands.
- Thin REST endpoints and API tests.
- Secure local dataset import behavior.

### Stage 7 — Frontend
- Typed API client.
- Map and MBR visualization.
- Query and route panels.
- VRP/VRPTW controls and result visualization.
- Benchmark and convergence charts.
- Loading/error/empty states.

### Stage 8 — Hardening and reproducibility
- Run full tests and sanitizers where supported.
- Test malformed files and API inputs.
- Profile memory, I/O, and hot loops.
- Record reproducible benchmark metadata.
- Review documentation, licensing, and repository cleanliness.

Do not begin every stage at once. Complete and verify one coherent stage before proceeding, unless the user explicitly asks for a broader parallel implementation.

## 17. PRD ambiguities and decisions to surface

The PRD is a strong target architecture, but it does not fully specify several implementation contracts. Do not silently treat the following as settled:

- Whether the first release uses 4096-byte or 8192-byte pages.
- Whether the initial buffer pool uses LRU or Clock.
- Whether database concurrency is single-threaded, single-writer, or multi-writer.
- Exact WAL transaction and recovery semantics.
- Exact persistent record layouts, endianness, checksums, and schema migration behavior.
- Whether R-tree, R+-tree, and R*-tree are all required in the first milestone.
- Whether OSM input must support PBF, XML, or both.
- Supported OSM road classes, access restrictions, speed defaults, and turn restrictions.
- Whether graph weights are distance, travel time, or both in every endpoint.
- Exact vehicle routing objective hierarchy and treatment of optional/unserved customers.
- Exact Solomon/Homberger file formats and BKS objective conventions.
- Exact query-language grammar and identifier resolution.
- API response schemas beyond the summaries in the PRD.
- Whether the frontend uses Leaflet or MapLibre, and Recharts or Chart.js.
- How large datasets are acquired, stored, and licensed.

For each decision, propose a default with trade-offs and request user confirmation when it affects persistent compatibility, correctness semantics, security, or substantial scope. Keep reversible choices in configuration.

## 18. Definition of done

A feature is complete only when all applicable criteria are met:

- Implementation matches a documented contract.
- Input validation and failure behavior are defined.
- Unit tests cover normal, boundary, and failure cases.
- Integration tests cover interactions with dependent modules.
- Persistent formats are versioned and validated.
- Determinism is tested where promised.
- Metrics are measured at the correct layer.
- No placeholder or fabricated success path remains.
- Documentation and example usage are updated.
- The feature builds on the supported toolchain, or any platform limitation is explicit.
- The final report lists files changed, commands run, test results, and known limitations.

## 19. Agent communication

When working on Meridian:

- Explain the plan briefly before a large implementation.
- Use precise engineering language, but explain unfamiliar concepts when the user asks.
- Do not dump the entire repository or replace many files without need.
- Do not ask the user to decide details that can safely remain internal implementation choices.
- Ask one focused question when a decision blocks safe or correct implementation.
- If the user asks for code, provide complete, internally consistent files rather than disconnected fragments.
- Never claim a benchmark, test, import, or recovery scenario was run unless it actually was.
- At the end of each milestone, summarize:
  - Implemented functionality.
  - Important design decisions and assumptions.
  - Build and test commands executed.
  - Test results.
  - Known limitations and next recommended milestone.
