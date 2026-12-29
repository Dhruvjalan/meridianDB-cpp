# Meridian: Build and Run

Meridian includes a C++20 CLI, a loopback-only HTTP API, and a React frontend. The frontend calls the C++ API; all spatial queries run in the engine. Build and test commands do not read files in `data/raw`.

## Requirements

- CMake 3.22+
- C++20 compiler supported by CMake (GCC, Clang, or MSVC)
- Node.js and npm (frontend only)

## Build the C++ programs

Run from the `meridian-cpp` project directory:

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```

With the project's MinGW/Ninja generator, programs are `.\build\meridian.exe` and `.\build\meridian_server.exe`. With Visual Studio, use `.\build\Release\meridian.exe` and `.\build\Release\meridian_server.exe`.

## Prepare a database

The API loads one existing Meridian `.mdb` database at startup. Import an OSM XML file using the CLI first:

```powershell
.\build\meridian.exe import ".\data\region.osm" ".\data\region.mdb"
```

The input must be OSM XML (`.osm` or `.xml`); PBF is not supported. The importer stores node IDs and coordinates only, not ways or tags. The output path must not already exist. The app does not import any `data/raw` file unless you explicitly pass its path.

## Start the HTTP API

In a PowerShell terminal, from `meridian-cpp`:

```powershell
.\build\meridian_server.exe ".\data\region.mdb" 8080
```

The port is optional and defaults to `8080`. The server binds to `127.0.0.1` only. Keep this terminal open; press Ctrl+C to stop the server. It loads the database once at startup, so restart it to use another database.

### API endpoints

All endpoints are read-only `GET` requests and return JSON.

| Endpoint | Parameters |
| --- | --- |
| `/api/health` | None |
| `/api/query/bbox` | `min_lat`, `min_lon`, `max_lat`, `max_lon` |
| `/api/query/radius` | `lat`, `lon`, `radius_m` |
| `/api/query/knn` | `lat`, `lon`, `k` (maximum 5000) |

Examples from another PowerShell terminal:

```powershell
Invoke-RestMethod "http://127.0.0.1:8080/api/health"
Invoke-RestMethod "http://127.0.0.1:8080/api/query/bbox?min_lat=12.90&min_lon=77.50&max_lat=13.05&max_lon=77.70"
Invoke-RestMethod "http://127.0.0.1:8080/api/query/radius?lat=12.9716&lon=77.5946&radius_m=1000"
Invoke-RestMethod "http://127.0.0.1:8080/api/query/knn?lat=12.9716&lon=77.5946&k=25"
```

Health response:

```json
{"status":"ok","node_count":3,"max_response_points":5000}
```

Query response:

```json
{
  "returned_count": 2,
  "points": [
    {"id": "101", "latitude": 12.9716, "longitude": 77.5946},
    {"id": "102", "latitude": 12.9721, "longitude": 77.5951}
  ],
  "matched_count": 2,
  "truncated": false
}
```

Bounding-box and radius responses return at most 5,000 point records. `matched_count` is the number found before that response cap; `truncated` indicates whether records were omitted. Invalid/missing parameters return HTTP 400 with `{"error":"..."}`. Unknown endpoints return 404.

## Start the frontend

Keep the API running on port 8080. Open a second PowerShell terminal:

```powershell
Set-Location .\web
npm install
npm run dev
```

Open the Vite URL shown in the terminal (normally `http://127.0.0.1:5173`). Vite proxies `/api` requests to `http://127.0.0.1:8080`. The dashboard shows API health, lets you run bbox, radius, and k-NN queries, plots returned coordinates schematically, and displays a short result table. The plot is not a street basemap.

To create and check the production frontend bundle:

```powershell
npm run build
npm run preview
```

The preview process serves the production bundle and proxies `/api` to the C++ API. Keep the API running separately.

## Current scope

The HTTP API exposes the existing point database and spatial queries. It does not expose import or arbitrary server-side paths. The current release still does not implement PBF, way/tag persistence, page-managed storage/WAL, R+-tree/R*-tree, road routing, VRP/VRPTW, the PRD query language, a production web server, or benchmark endpoints. k-NN currently sorts all stored points.
