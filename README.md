# Meridian

Meridian is a C++20 spatial-data and vehicle-routing project described in the [technical PRD](meridian-cpp-technical-PRD.md). The current runnable slice includes a CLI, a loopback-only HTTP API, and a React/TypeScript frontend connected to that API.

## Available features

- Import OSM XML node coordinates (64-bit IDs) into a versioned, checksummed database.
- Query with an in-memory packed R-tree: inclusive bbox and exact Haversine radius searches.
- Run deterministic k-nearest queries, ordered by distance and then node ID.
- Serve health and spatial-query JSON endpoints from the C++ engine.
- Browse API health/results and run queries from the React frontend.
- Build and test with CMake and CTest.

## Quick start

Build the C++ CLI and server:

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build --output-on-failure

```

Import an OSM XML file to a new database:

```powershell
.\build\meridian.exe import ".\data\raw\region.osm" ".\data\region.mdb"

```

Start the API:

```powershell
.\build\meridian_server.exe ".\data\region.mdb" 8080

```

In another terminal, launch the frontend:

```powershell
Set-Location .\web
npm install
npm run dev

```

Open `http://127.0.0.1:5173`. See [RUN.md](RUN.md) for endpoint details, examples, and production frontend build steps.

The importer reads only the file path explicitly supplied. PBF, ways, and tags are not supported. The full PRD scope—WAL/page storage, R+-/R*-trees, graph routing, VRP/VRPTW, and other API endpoints—is not yet implemented.

## Data and licensing

Build and tests do not read files in `data/raw`. OSM-derived data is subject to OpenStreetMap attribution and ODbL requirements; retain applicable notices when distributing derived data.
