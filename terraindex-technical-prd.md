# Technical PRD: TerraIndex — Disk-Backed Spatial DBMS & C++ VRP/VRPTW Optimization Engine

**Version:** 2.0\
**Core Language:** C++20 (Zero Python in Engine Core)\
**Domain:** Spatial Database Management Systems (DBMS), Computational Geometry, Graph Theory & Operations Research (OR)\
**Target Standard:** Resume-flagship, reproducible, systems-level engineering project (strictly non-ML, deterministic open-loop optimization)

---

## 1. Executive Summary & Problem Statement

Modern geospatial logistics systems solve two tightly coupled, computationally hard problems:

1. **Spatial Indexing & Data Retrieval:** Storing millions of real-world geographic nodes (`lat, lon`), road segments (`ways`), and POIs from datasets like **OpenStreetMap (OSM)** on disk with low-latency proximity (`WITHIN_RADIUS`), bounding-box (`BBOX`), and $k$-nearest-neighbor ($k$-NN) queries.
2. **Combinatorial Route Optimization:** Computing near-optimal routes for **Capacitated Vehicle Routing (CVRP)** and **Vehicle Routing with Time Windows (CVRPTW)** over real road networks or standard OR benchmarks (Solomon / Homberger) under strict time and capacity constraints.

Existing solutions either rely on heavy general-purpose databases (PostGIS) paired with high-level scripting runtimes (Python) that obscure memory/page behavior, or decouple the spatial index from the routing solver.

**Solution (`TerraIndex`):** A unified, persistent, zero-dependency **C++20 backend** featuring:

* A custom **page-managed storage engine** with an LRU/Clock buffer pool and Write-Ahead Log (WAL).
* Pluggable **R-tree, R+-tree, and R\*-tree** spatial indexes for side-by-side algorithmic benchmarking on OSM `(lat, lon)` nodes and `way` MBRs.
* A **Compressed Sparse Row (CSR)** road graph supporting **Dijkstra, A\*, and Bidirectional A\*** to compute real road-network distance/time matrices.
* A pure C++ **CVRP/CVRPTW Solver Suite** centered on **Adaptive Large Neighborhood Search (ALNS)** alongside baseline heuristics (**Clarke–Wright Savings**, **Greedy/Regret-$k$**, **2-opt/Relocate**).
* A thin **Web Frontend** (React + TypeScript + Leaflet/MapLibre) communicating over HTTP/JSON to visualize MBR trees, radius queries, shortest paths, vehicle routes, and `N` vs. `T` / anytime convergence charts.

---

## 2. System Architecture

```text
+-------------------------------------------------------------------+
|                   Thin Web Client (React + TS)                    |
|   MapLibre/Leaflet (OSM, MBRs, Routes) | Recharts (N vs T, Gaps)  |
+-------------------------------+-----------------------------------+
                                | HTTP / JSON (REST)
                                v
+-------------------------------------------------------------------+
|              Thin C++ HTTP Server (cpp-httplib / Crow)            |
|        /query   /osm/import   /route   /solve/vrp   /bench        |
+-------------------------------+-----------------------------------+
                                | Links static libterraindex.a
                                v
+-------------------------------------------------------------------+
|                    TerraIndex Core Engine (C++20)                 |
| +-----------------+ +-----------------+ +-----------------------+ |
| | Query Parser &  | |  Graph & Matrix | |   VRP / VRPTW Solver  | |
| | AST Executor    | |  CSR + A*/Bidir | |  ALNS + Local Search  | |
| +--------+--------+ +--------+--------+ +-----------+-----------+ |
|          |                   |                      |             |
| +--------v-------------------v----------------------v-----------+ |
| |            Spatial Index Layer (Unified Interface)            | |
| |        [R-Tree]          [R+-Tree]          [R*-Tree]         | |
| +----------------------------+----------------------------------+ |
|                              |                                    |
| +----------------------------v----------------------------------+ |
| |        Storage Layer: Buffer Pool (Clock/LRU) + WAL           | |
| |         4 KB / 8 KB Slotted Pages -> terraindex.db            | |
| +---------------------------------------------------------------+ |
+-------------------------------------------------------------------+
```

### Design Rule: Pure Algorithmic Separation

* **No ML Training:** All routing and spatial algorithms are deterministic (given a `seed`). Ground-truth Best-Known Solutions (BKS) from Solomon/Homberger are loaded *only* by the post-hoc evaluator to compute optimality gaps (`% gap`).
* **Engine Timing Isolation:** All `T` metrics are recorded inside C++ using `std::chrono::steady_clock` (microseconds/nanoseconds), completely isolated from HTTP/JSON serialization and frontend rendering.

---

## 3. Tech Stack Specification

### Backend (Core Engine + Server)

| Component | Technology Choice | Rationale |
| :--- | :--- | :--- |
| **Core Language** | C++20 (`g++ 13+` / `clang++ 16+` / MinGW) | Zero GC pauses, explicit memory layout, SIMD-friendly flat arrays |
| **Build System** | CMake 3.22+ | Cross-platform builds (Windows / Linux / WSL2) |
| **HTTP Server** | `cpp-httplib` (header-only) | Drop-in replacement for raw Winsock/POSIX sockets with thread-pool support |
| **JSON** | `nlohmann/json` (header-only) | Clean serialization for API responses and benchmark dumps |
| **OSM Parsing** | `libosmium` (or custom streaming XML `.osm` parser) | Handles OpenStreetMap nodes, ways, and highway tags |
| **Testing** | Catch2 or GoogleTest | Unit tests for MBR math, split invariants, WAL recovery, and VRP feasibility |
| **Profiling** | `perf` / Valgrind (Linux) or Windows Performance Analyzer | Verify cache misses, page faults, and heap allocations |

### Frontend (Thin Visualization Client)

| Component | Technology Choice | Rationale |
| :--- | :--- | :--- |
| **Framework** | React 18 + Vite + TypeScript | Fast dev server, strong typing for API contracts |
| **Map Engine** | Leaflet or MapLibre GL JS | Smooth rendering of 10k+ nodes, R\*-tree MBR overlays, and multi-vehicle polylines |
| **Charts** | Recharts or Chart.js | Anytime convergence curves, `N` vs. `T` scaling, ALNS operator weight shifts |
| **Styling** | Tailwind CSS | Clean dashboard layout with split map/editor/telemetry panels |

---

## 4. Storage Engine & Data Layout Specifications

### 4.1 Disk Page Layout (`4096` Bytes / `8192` Bytes)

All database files (`.db`) are organized into fixed-size pages managed by a **Buffer Pool** (configurable capacity, e.g., 256–4096 frames) with **Clock (Second-Chance)** or **LRU** eviction.

```cpp
// File Header Page (Page 0)
struct DbHeaderPage {
    uint32_t magic;            // 0x54455252 ("TERR")
    uint32_t version;          // Schema version
    uint32_t page_size;        // 4096 or 8192
    uint32_t root_page_id;     // Current R/R+/R*-tree root page
    uint32_t index_type;       // 0 = R-Tree, 1 = R+-Tree, 2 = R*-Tree
    uint64_t total_pages;
    uint64_t record_count;
    uint32_t free_list_head;
    uint32_t checksum;         // CRC32
};

// Generic Tree Node Header (resides at byte 0 of every index page)
struct NodePageHeader {
    uint32_t page_id;
    uint32_t parent_page_id;
    uint16_t is_leaf;          // 1 = leaf, 0 = internal
    uint16_t entry_count;      // Number of active MBR entries
    uint32_t next_free_page;
    uint32_t lsn;              // Log Sequence Number for WAL recovery
};

// 2D Minimum Bounding Rectangle (16 bytes with float, or 32 bytes with double)
struct MBR {
    double min_lat;
    double max_lat;
    double min_lon;
    double max_lon;
};

// Entry inside an Internal or Leaf Node
struct SpatialEntry {
    MBR mbr;                   // For point nodes: min == max
    uint64_t target_id;        // Internal: child page_id | Leaf: record_id (RID)
};
```

### 4.2 Storing OpenStreetMap (`nodes`, `ways`, `tags`)

1. **Node Records (Slotted Data Pages):**
   * `node_id` (`uint64_t` OSM ID), `lat` (`double`), `lon` (`double`), `active` (`uint8_t`), `flags` (`uint8_t` — e.g., depot, charging station, customer).
2. **Way Records (Variable-Length Heap/Slotted Pages):**
   * `way_id` (`uint64_t`), `speed_limit_kmh` (`float`), `oneway` (`uint8_t`), `road_class` (`uint8_t` — motorway, primary, residential), `node_count` (`uint16_t`), followed by packed `node_id[]` references.
   * **Way MBR Indexing:** Each `way` computes its bounding box over its constituent nodes and is inserted into the R\*-tree for fast map-viewport rendering (`BBOX` queries).
3. **Graph Adjacency (CSR — Compressed Sparse Row):**
   * Converted directly from OSM `ways` (or synthetic clusters) into flat, cache-aligned arrays:
     * `row_ptr` (`std::vector<uint32_t>`, size `V + 1`)
     * `col_idx` (`std::vector<uint32_t>`, size `E`)
     * `edge_dist_m` (`std::vector<float>`, size `E`)
     * `edge_time_s` (`std::vector<float>`, size `E`)
4. **Write-Ahead Log (WAL):**
   * Append-only binary log (`terraindex.wal`) recording `(LSN, tx_id, op_type, page_id, offset, before_bytes, after_bytes)` before dirty pages are flushed to disk.

---

## 5. Spatial Indexing Module (`R`, `R+`, `R*` Comparison)

All three spatial indexes implement a common C++ interface `ISpatialIndex` so queries and benchmarks can swap them seamlessly:

* `insert(const MBR& mbr, uint64_t rid)`
* `remove(const MBR& mbr, uint64_t rid)`
* `query_bbox(const MBR& box, std::vector<uint64_t>& out)`
* `query_radius(double lat, double lon, double radius_m, std::vector<uint64_t>& out)`
* `query_knn(double lat, double lon, size_t k, std::vector<uint64_t>& out)`

| Variant | Key Mechanism | Expected Behavior / Benchmark Focus |
| :--- | :--- | :--- |
| **R-Tree (Baseline)** | Area-enlargement `ChooseLeaf` + Quadratic `SplitNode` | Simple, fast inserts, but higher MBR overlap on clustered cities |
| **R+-Tree** | Zero-overlap internal MBR partitioning (clips/duplicates spanning objects like `ways`) | Faster point lookups & fewer multi-path descents; higher storage overhead on overlapping `ways` |
| **R\*-Tree (Primary)** | Overlap-minimizing `ChooseSubtree`, **30% forced re-insertion** on overflow, perimeter/margin-aware splits | Lowest query disk I/O and dead space on skewed/clustered `(lat, lon)` datasets |

---

## 6. Routing & VRP/VRPTW Optimization Engine

### 6.1 Shortest-Path Matrix Builder (Real OSM Networks)

For any selected subset of $N$ depot/customer nodes on the OSM map, compute the $N \times N$ travel-time and distance matrix using the CSR graph:

* **Dijkstra** (binary min-heap baseline)
* **A\*** with admissible Haversine heuristic $h(u, v) = d_{\text{hav}}(u, v) / v_{\max}$
* **Bidirectional A\*** (for long-distance point-to-point routes)

### 6.2 VRP & VRPTW Solver Suite

Represent solutions using flat `std::vector` route arrays and precomputed **time-window slack arrays** so insertion feasibility checks run in $O(1)$ amortized time.

* **Initial Solution Generators:**
  * Clarke–Wright Savings algorithm (with capacity & time-window checks)
  * Parallel Greedy Insertion
* **ALNS Metaheuristic Core:**
  * **Destroy Operators:**
    1. *Random Removal* (diversification)
    2. *Shaw / Relatedness Removal* (distance + time-window + demand similarity)
    3. *Worst Removal* (removes stops causing maximum detour or time penalty)
    4. *Route Removal* (eliminates an entire under-utilized vehicle route)
  * **Repair Operators:**
    1. *Greedy Best-Position Insertion*
    2. *Regret-2 & Regret-3 Insertion* (prioritizes customers with fewest cheap feasible slots)
    3. *Noise-Perturbed Insertion* (breaks ties to escape local basins)
  * **Local Search Polish (Optional Intra/Inter-Route):**
    * `2-opt` (intra-route edge swaps), `Relocate`, `Swap(1,1)`
  * **Acceptance & Adaptive Weights:**
    * Simulated Annealing acceptance with linear/geometric cooling $\tau_{t+1} = \alpha \tau_t$
    * Segment-based roulette-wheel weight updates:

      $$
      w_i \leftarrow (1 - \rho) w_i + \rho \frac{\pi_i}{\max(\theta_i, 1)}
      $$

---

## 7. Custom Query Language (CLI & HTTP)

```sql
-- Spatial queries
INSERT NODE (12.9716, 77.5946) TAGS {type="depot", name="BLR_Center"};
SELECT * FROM nodes WITHIN_RADIUS(12.9716, 77.5946, 5000) USING index="r_star_tree";
SELECT * FROM ways IN_BBOX(12.90, 13.05, 77.50, 77.70);

-- Point-to-point graph routing
ROUTE FROM node_101 TO node_8842 USING algo="astar", metric="time";

-- VRP / VRPTW optimization
SOLVE VRPTW DEPOT=node_101 CUSTOMERS=query_set VEHICLES=12 CAPACITY=200
  ALGO="alns" TIME_BUDGET_MS=5000 SEED=42;
```

---

## 8. Comprehensive Metrics & Telemetry Suite

### A. Spatial Database & Storage Metrics

| Metric | Unit | Purpose |
| :--- | :--- | :--- |
| **Query Latency (`p50`, `p95`, `p99`, mean)** | $\mu\text{s}$ / $\text{ms}$ | Track `N` vs. `T` scaling across point, bbox, radius, and $k$-NN queries |
| **Page Reads / Disk I/O per Query** | count | Prove R\*-tree visits fewer pages than R-tree |
| **Buffer Pool Hit Ratio** | `%` | Measure cold vs. warm cache efficiency |
| **Tree Height & Fill Factor** | int / `%` | Verify balanced depth and page utilization |
| **MBR Overlap Area & Dead Space Ratio** | `%` | Direct visual/numeric comparison of R vs. R+ vs. R\* |
| **Index Build / Bulk-Load Time** | $\text{ms}$ / $\text{s}$ | Track insertion throughput (points/sec) |
| **Write Amplification / WAL Overhead** | ratio | Compare raw page bytes vs. WAL bytes written |

### B. Shortest-Path Graph Metrics

| Metric | Unit | Purpose |
| :--- | :--- | :--- |
| **Query Time (`T`)** | $\mu\text{s}$ | Compare Dijkstra vs. A\* vs. Bidirectional A\* |
| **Settled / Expanded Nodes** | count | Show heuristic pruning efficiency |
| **Peak Priority Queue Size** | count | Measure frontier memory footprint |
| **Path Optimality Check** | `% diff` | Verify A\* matches exact Dijkstra cost (0.00% gap) |

### C. VRP / VRPTW & ALNS Metrics

| Metric | Unit | Purpose |
| :--- | :--- | :--- |
| **Total Route Cost (Distance / Time)** | $\text{km}$ / $\text{min}$ | Primary objective value $f(x^*)$ |
| **Optimality Gap vs. BKS** | `%` | $\frac{f(x^*) - \text{BKS}}{\text{BKS}} \times 100$ on Solomon/Homberger |
| **Vehicle Count Used** | count | Often primary hierarchical objective in VRPTW |
| **Time-to-Target / Anytime Curve** | `(t_ms, cost)` | Plot convergence speed over the time budget |
| **Operator Selection & Weight History** | `(segment, w_i)` | Show ALNS adapting weights across search phases |
| **Iterations/sec & Feasibility Rate** | count/s, `%` | Measure C++ inner-loop speed & constraint tightness |
| **Multi-Seed Variance (Mean ± StdDev)** | cost | Statistical rigor across 10+ deterministic seeds |

---

## 9. Public Datasets & Benchmark Suites

1. **OpenStreetMap (OSM) via Geofabrik:** Regional `.osm.pbf` extracts (e.g., Bengaluru / Southern India or a compact European city extract for fast local dev).
2. **Solomon VRPTW Benchmarks (25, 50, 100 customers):** Classic `C1/C2` (clustered), `R1/R2` (random), `RC1/RC2` (mixed) instances with published Best-Known Solutions.
3. **Homberger & Gehring Extended VRPTW (200–1000 customers):** Stress-tests C++ ALNS memory layout, delta-evaluation speed, and anytime convergence.
4. **Synthetic Clustered `(lat, lon)` Generator:** Parameterized by `(num_clusters, k_per_cluster, deactivation_ratio, seed)` for controlled `N` vs. `T` sweeps.

---

## 10. REST API Contract (C++ Backend ↔ Frontend)

| Method & Endpoint | Request Payload | Response Summary |
| :--- | :--- | :--- |
| `GET /health` | — | `{ status, index_type, node_count, page_size }` |
| `POST /osm/import` | `{ filepath, index_type }` | `{ nodes_loaded, ways_loaded, build_ms, tree_height }` |
| `POST /query` | `{ sql, index_type }` | `{ rows[], metrics: { elapsed_us, page_reads, buffer_hits, nodes_visited } }` |
| `POST /index/mbrs` | `{ max_depth }` | `{ boxes: [{ level, min_lat, max_lat, min_lon, max_lon }] }` (for map overlay) |
| `POST /route` | `{ src_id, dst_id, algo }` | `{ path_coords[], cost, settled_nodes, elapsed_us }` |
| `POST /solve/vrp` | `{ dataset, depot_id, vehicles, capacity, algo, time_budget_ms, seed }` | `{ routes[], total_cost, gap_pct, convergence[], operator_weights[] }` |
| `POST /benchmark/run` | `{ suite, n_values[], seeds[] }` | CSV/JSON arrays ready for `N` vs. `T` plotting |

---

## 11. Suggested Repository Layout

```text
terraindex/
├── CMakeLists.txt
├── engine/                     # Pure C++20 core (zero web deps)
│   ├── storage/                # pager, buffer_pool, wal, slotted_page
│   ├── spatial/                # mbr, haversine, r_tree, r_plus_tree, r_star_tree
│   ├── graph/                  # csr_graph, dijkstra, astar, bidir_astar
│   ├── vrp/                    # instance, solution, savings, alns, operators, local_search
│   ├── query/                  # lexer, parser, ast, executor
│   └── bench/                  # n_vs_t_runner, csv_exporter
├── server/                     # Thin cpp-httplib REST wrapper
├── cli/                        # Standalone CLI binary
├── tests/                      # Catch2/GTest unit & crash-recovery tests
├── data/                       # Sample OSM extracts & Solomon instances
└── web/                        # React + TS + Leaflet + Recharts frontend
```

---

## 12. Phased Implementation Roadmap

* **Phase 1 — Storage & Spatial Core (Weeks 1–2):** Fixed 4 KB pages, LRU/Clock buffer pool, `MBR` + Haversine math, **R-tree** and **R\*-tree** with unit tests verifying zero lost records across splits and deletions.
* **Phase 2 — OSM Import & CSR Routing (Weeks 3–4):** Import a city `.osm` extract into slotted pages + R\*-tree, build the CSR road graph, and implement **Dijkstra / A\* / Bidirectional A\***.
* **Phase 3 — ALNS CVRP/CVRPTW Solver (Weeks 5–6):** Solomon parser, Clarke–Wright baseline, **ALNS** (Shaw/Worst/Random destroy + Greedy/Regret-2 repair + Simulated Annealing), CSV convergence & operator-weight exporter.
* **Phase 4 — R+-Tree, WAL & Web Visualizer (Weeks 7–8):** Add **R+-tree** comparison mode, minimal WAL recovery test, hook up `cpp-httplib`, and build the React + MapLibre/Leaflet dashboard displaying MBR overlays, routes, and `N` vs. `T` charts.