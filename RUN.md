# Meridian: Build and Run

This guide covers building and using the current Meridian command-line application. It imports OSM XML node coordinates into a local database and runs point queries. The application does not automatically scan or import files from `data/raw`; provide an input file path explicitly when running `import`.

## Requirements

- CMake 3.22 or newer
- A C++20 compiler supported by CMake (GCC, Clang, or MSVC)

No additional packages or runtime dependencies are required.

## Configure and build

Open PowerShell in the `meridian-cpp` directory:

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

With the MinGW/Ninja single-configuration setup, the executable is:

```powershell
$exe = ".\build\meridian.exe"
```

For a Visual Studio multi-configuration generator, use:

```powershell
$exe = ".\build\Release\meridian.exe"
```

Check the command help:

```powershell
& $exe --help
```

## Import an OSM XML file

Choose an OSM XML input file and a new output database path:

```powershell
& $exe import ".\data\region.osm" ".\data\region.mdb"
```

The importer accepts `.osm` and `.xml` files. It reads node IDs and latitude/longitude coordinates; ways and tags are not imported. PBF (`.osm.pbf`) is not supported. The destination database must not already exist; select a different output path rather than overwriting an existing database.

## Inspect and query

Show the database format and number of stored nodes:

```powershell
& $exe inspect ".\data\region.mdb"
```

Find points in an inclusive bounding box. Arguments are minimum latitude, minimum longitude, maximum latitude, and maximum longitude:

```powershell
& $exe bbox ".\data\region.mdb" 12.90 77.50 13.05 77.70
```

Find points within a radius in metres of a latitude/longitude:

```powershell
& $exe radius ".\data\region.mdb" 12.9716 77.5946 1000
```

Return the nearest `k` points, ordered by Haversine distance and then node ID:

```powershell
& $exe knn ".\data\region.mdb" 12.9716 77.5946 10
```

Query results are CSV written to standard output. Summaries and errors are written to standard error. Invalid inputs and failed operations return a non-zero exit code.

## Run tests

From the project directory:

```powershell
ctest --test-dir build --output-on-failure
```

The tests use small temporary fixtures; they do not depend on the raw dataset files.

## Current scope

The database stores node records in a checksummed, versioned file. The packed R-tree is rebuilt in memory when the database is opened. Bounding-box and radius searches use that index; radius results receive an exact Haversine-distance check. k-NN currently sorts all stored points.

The current application does not yet implement PBF parsing, ways or tags, page-managed storage/WAL, R+-tree or R*-tree, road routing, VRP/VRPTW, the query language, an HTTP server, a web frontend, or benchmark commands.