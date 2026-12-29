# Meridian

Meridian is a C++20 spatial-data and vehicle-routing project described by the [technical PRD](meridian-cpp-technical-PRD.md). The repository now contains a small, runnable first release: a dependency-free CLI that imports OSM XML node coordinates into a checksummed local point database and provides bounding-box, radius, and nearest-neighbor queries.

## What works today

- Streaming OSM XML node extraction with 64-bit OSM IDs and coordinate validation.
- Versioned little-endian database persistence with checksums and safe refusal to overwrite an existing database.
- Packed in-memory R-tree rebuilt when a database is opened.
- Inclusive bounding-box and exact Haversine radius queries, including antimeridian handling.
- Deterministic k-nearest result ordering (distance, then OSM ID).
- CMake build and focused C++ tests.

## Quick start

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
.\build\meridian.exe --help
```

Use the full [RUN.md](RUN.md) guide for build variants, commands, query examples, and tests.

Example:

```powershell
.\build\meridian.exe import .\path\to\region.osm .\data\region.mdb
.\build\meridian.exe radius .\data\region.mdb 12.9716 77.5946 1000
```

Only pass an input dataset when you intend to import it. The importer supports OSM XML, not PBF. It does not access the files in `data/raw` automatically.

## Scope and limitations

This is a working initial slice, not full completion of the PRD. It stores OSM node coordinates only; it does not yet persist index pages or import ways/tags. PBF parsing, slotted pages, buffer pool, WAL/recovery, R+-tree/R*-tree, road graph and shortest paths, CVRP/CVRPTW solvers, query language, HTTP server, browser frontend, and benchmark suite remain future work. See [RUN.md](RUN.md) for precise runtime behavior.

## Data and licensing

The raw data directory is user-managed and is not read during build or tests. OSM-derived data is subject to the OpenStreetMap attribution and ODbL requirements; retain applicable notices when distributing derived data.
