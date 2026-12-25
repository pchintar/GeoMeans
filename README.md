# GeoMeans

**Fast, memory-efficient population-weighted geospatial clustering in PostgreSQL.**

GeoMeans combines weighted [E-Means](https://github.com/facebookresearch/faiss/tree/b5f564c3caf134ca3a48bf52fd4d3200031829b1/contrib/e_means), exact grouped nearest-centroid search and a compact PostgreSQL execution path.

### What it does

GeoMeans splits a large set of map points into **K** geographic groups, giving heavier points more influence. With population as the weight, cluster centres are drawn towards where people are, rather than treating every location equally. This is useful for exploring service areas, planning candidate sites for facilities, or summarizing millions of locations as a few regions.

### Why use it

PostGIS already offers weighted K-Means through `ST_ClusterKMeans`, but on large inputs it can take many seconds and hundreds of megabytes of memory. GeoMeans targets that bottleneck. In the benchmarks below it ran **7.4× to 9.2× faster** than PostGIS, used **49% to 76% less peak memory** and produced **lower weighted SSE** (tighter clusters).

You call `nextopt.ST_ClusterKMeans` with an `OVER (ORDER BY id)` window and get a cluster label for every row. It is an experimental prototype for a specific query shape, not a full replacement for the PostGIS function; see [Build and try it](#build-and-try-it) for the limits.

![Real split-screen clustering trace](assets/comparison.gif)

[Watch the MP4](assets/comparison.mp4) · [How the animation was generated](demo/README.md) · [Benchmark protocol](benchmarks/PROTOCOL.md)

The animation replays recorded centroid updates from standalone runs of both solvers on all 1,844,502 eligible Census blocks. Land is coloured by its nearest current centroid. Both sides begin with identical centroids and share a clock, with the first 0.6 s shown in slow motion. SQL benchmark figures are measured separately.

## Results

| Dataset | Points | K | PostGIS | GeoMeans | Speedup | Peak RAM reduction | Weighted SSE reduction |
|---|---:|---:|---:|---:|---:|---:|---:|
| GeoNames | 207,431 | 64 | 1.485 s | 0.201 s | **7.40×** | 75.52% | 13.28% |
| GeoNames | 207,431 | 128 | 2.289 s | 0.250 s | **9.17×** | 49.27% | 22.81% |
| US Census | 1,844,502 | 64 | 12.164 s | 1.382 s | **8.80×** | **75.93%** | **6.55%** |

Five paired runs per configuration, GeoMeans first and unmodified PostGIS second, fresh backend per invocation. Full SQL result materialization is included. Peak RAM is Linux backend VmHWM (includes touched shared mappings); weighted SSE measures clustering quality, not ground-truth accuracy. All eligible records are included from GeoNames cities500 and the six Census states CA, TX, FL, NY, IL and OH. Nonpositive population weights are excluded because native PostGIS requires positive M weights. No input subsampling. **Zero label mismatches** between grouped search and the original scalar weighted E-Means reference across 2,259,364 output assignments.

PostgreSQL 17.12 / PostGIS 3.5.2, Intel Xeon Platinum 8573C, warm cache, JIT and parallel gather disabled, work_mem=256 MiB. These are end-to-end pipeline measurements, not solver-only gains. The [raw results](benchmarks/results/strict_reverse.csv), [full logs](benchmarks/results/strict_reverse.log), [source-data integrity checks](benchmarks/results/strict_input_audit.log) and [native binary audit](benchmarks/results/strict_binary_audit.log) are included. Other platforms and workloads may differ.

## How it works

- **Weighted E-Means:** three complete shuffled passes, exponential batch statistics, cosine learning-rate schedule, final weighted closing means and exact assignment.
- **Exact grouped search:** centroid groups ordered along the widest coordinate, exact lower-bound pruning and runtime AVX2 / SSE2 / scalar fallback. No approximate nearest-centroid decisions.
- **Compact SQL execution:** guarded custom scan avoids redundant WindowAgg buffering and geometry materialization, uses in-place signed-ID radix sorting and reuses the assignment buffer for shuffling. No additional persistent indexes. ID compression is disabled in these results.

## Build and try it

**Experimental prototype:** Linux, PostgreSQL 17 server development headers, PostGIS 3.5.2, C compiler, make. Use a disposable database with a development server and appropriate administrative permissions. Install locations follow pg_config.

    make PG_CONFIG=/usr/lib/postgresql/17/bin/pg_config
    make test
    sudo make PG_CONFIG=/usr/lib/postgresql/17/bin/pg_config install
    createdb geomeans_demo
    psql -d geomeans_demo -f scripts/setup.sql
    psql -d geomeans_demo -f tests/sql_smoke.sql

The C modules preserve the audited implementation and separate native PostGIS from GeoMeans. In a new psql session, before a supported query:

    \i scripts/session.sql
    -- points(id bigint primary key, geom geometry(PointZM))
    SELECT id, nextopt.ST_ClusterKMeans(geom, 64) OVER (ORDER BY id) AS cid
    FROM points;

Coordinates are finite XYZ values; M must be positive. The benchmarks use spherical Earth-centered XYZ in kilometres (radius 6371 km) and population weights. The squared-distance objective is weighted Euclidean chord distance rather than great-circle distance.

For comparison, the untouched native call is public.ST_ClusterKMeans. The optimized executor is intentionally restricted to a top-level, unpartitioned fixed-K, radius-free query with a unique ascending bigint ID, simple scan and ID/label output. This is **not a general drop-in replacement** for all ST_ClusterKMeans usage. Unsupported geometries, query plans, partition layouts and portability beyond the tested environment require further validation.

## Reproduce the benchmarks

Use a fresh database. The setup creates benchmark tables; never run it against a production database. Data downloads may require substantial bandwidth. The checksums pin the measured snapshots; if GeoNames changes, report that explicitly rather than pooling results across snapshots.

    cd benchmarks/data
    curl -fLsS https://download.geonames.org/export/dump/cities500.zip -o cities500.zip
    python3 prepare_geonames.py
    python3 fetch_census.py
    cd ../..
    createdb geomeans_bench
    PGDATABASE=geomeans_bench bash scripts/reproduce.sh

See [protocol and caveats](benchmarks/PROTOCOL.md) for exact method ordering, settings, sensitivity checks, and raw evidence. The Linux benchmark reads backend process metadata for memory and module audit, which requires the appropriate administrative database privileges.

## Attribution and license

GeoMeans is licensed under the GNU GPL, version 2 or later ([LICENSE](LICENSE)). It adapts code from [PostGIS](https://postgis.net) and uses formulas from [Faiss E-Means](https://github.com/facebookresearch/faiss) (MIT). Benchmark data comes from [GeoNames](https://www.geonames.org/) ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)) and the US Census Bureau. See [NOTICE](NOTICE) for copyright and license notices. GeoMeans is an independent project, not affiliated with or endorsed by PostGIS or Meta.
