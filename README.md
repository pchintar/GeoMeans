# GeoMeans

**Better & Faster spatial clustering alternative to PostGIS's `ST_ClusterKMeans` in PostgreSQL, with lower memory use and lower clustering error.**

GeoMeans groups spatial geometries into K clusters for tasks such as service-area planning, facility location and geographic data analysis. Optional weights, such as population, let some locations contribute more to the cluster centres than others.

On **1,844,502 US Census blocks**, clustering into 64 groups using our approach took **only 1.305 seconds compared to 12.644 seconds** with unmodified PostGIS:

| Execution speed | Peak backend memory | Clustering quality |
| :---: | :---: | :---: |
| **9.69× speedup** | **73.51% less** | **6.55% lower weighted SSE** |

All three gains come from the same end-to-end SQL benchmark. Weighted SSE measures the sum of weighted squared distances to the assigned cluster centres; lower is better under this objective.

## Why GeoMeans?

[PostGIS](https://postgis.net/) uses Lloyd's K-Means algorithm, which repeatedly assigns geometries to their nearest centroid and recomputes cluster centres. For large datasets, these iterations are expensive. PostgreSQL also incurs overhead from buffering window partitions and materializing geometries before clustering can begin.

GeoMeans tackles both the algorithmic cost and the database overhead:

- **Better clustering:** Weighted [E-Means](https://github.com/facebookresearch/faiss/tree/b5f564c3caf134ca3a48bf52fd4d3200031829b1/contrib/e_means) replaces Lloyd's iterations with adaptive batch updates. It achieved lower SSE in 17 of 18 tested workloads and matched PostGIS for K=1.
- **Faster computation:** Exact grouped nearest-centroid search skips groups of centroids that cannot contain the nearest one, without approximating assignments.
- **Lower memory use:** A compact execution path avoids redundant partition buffering and geometry materialization in eligible queries, reusing temporary memory instead of allocating additional buffers.

No GPU or additional persistent storage is required. Call `nextopt.ST_ClusterKMeans` using the same arguments and window syntax as the original function. GeoMeans runs alongside PostGIS, which remains installed and unchanged.

![Real split-screen clustering trace](assets/comparison.gif)

[Watch the MP4](assets/comparison.mp4) · [How the animation was generated](demo/README.md)

Recorded solver updates on all 1,844,502 eligible Census blocks, starting from identical centroids. Texas and California are enlarged to highlight movement; the trails connect actual recorded positions and the charts track the largest centroid shift across all 64 clusters. Both solvers share a time-remapped clock. The end card reports the separately measured end-to-end SQL benchmark.

## Benchmarks

Across **18 workload configurations**, GeoMeans reduced median SQL latency and peak backend memory in every case. The clustering objective (SSE) improved in 17 and tied for K=1.

![Animated replay of six measured SQL workloads](assets/benchmark-replay.gif)

[Watch the MP4](assets/benchmark-replay.mp4) · [Replay source](demo/benchmark_replay.py)

Six representative workloads replayed at their measured median elapsed times. Playback speed varies between workloads; the bars represent elapsed SQL time, not live solver progress.

![All 18 benchmark configurations: speedup, peak RAM reduction and SSE reduction](assets/benchmark-matrix.png)

| Workload | PostGIS | GeoMeans | Speedup | Peak RAM saved | SSE reduction |
|---|---:|---:|---:|---:|---:|
| Census weighted points, K=64 | 12.644 s | 1.305 s | **9.69×** | 73.51% | 6.55% |
| Stored 2D points | 4.965 s | 0.231 s | **21.45×** | 50.02% | 6.92% |
| Stored 2D polygons | 4.985 s | 0.400 s | **12.47×** | 66.04% | 6.92% |
| Stored 3D lines | 3.301 s | 0.274 s | **12.06×** | 62.22% | 5.22% |
| Mixed / null / empty | 1.007 s | 0.289 s | **3.49×** | 58.50% | 11.81% |
| Joined input | 1.463 s | 0.332 s | **4.41×** | 28.60% | 13.28% |
| Radius limit (1,200 km) | 14.087 s | 4.585 s | **3.07×** | 34.83% | 2.63% |
| Partitioned window | 0.347 s | 0.327 s | **1.06×** | 7.80% | 11.72% |

Three paired runs per configuration (54 pairs, 108 timed SQL executions), alternating method order in fresh backends. Full SQL result materialization is timed against unmodified native PostGIS. The data include all 207,431 eligible GeoNames cities500 rows and 1,844,502 eligible Census blocks across six states. Polygon, line and mixed fixtures are derived from GeoNames, not independent shape datasets. The radius-limited case produced 180 clusters with each method. The partitioned latency gain is marginal; one paired run was slower.

PostgreSQL 17.12 / PostGIS 3.5.2, Intel Xeon Platinum 8573C, warm cache, JIT and parallel gather disabled, work_mem=256 MiB. Peak RAM is Linux backend VmHWM (includes touched shared mappings). SSE is the weighted squared-error objective, not ground-truth accuracy; lower SSE need not mean a smaller maximum radius. Results are workload-specific.

[All 18 results (CSV)](benchmarks/results/compatibility_final/summary.csv) · [Raw runs and audits](benchmarks/results/compatibility_final) · [Benchmark protocol](benchmarks/COMPATIBILITY.md) · [Full-label verification](tests/full_fastpath_verification.log)

<details>
<summary>Original weighted-point benchmark (five paired runs per case)</summary>

| Dataset | Points | K | PostGIS | GeoMeans | Speedup | Peak RAM saved | Weighted SSE reduction |
|---|---:|---:|---:|---:|---:|---:|---:|
| GeoNames | 207,431 | 64 | 1.485 s | 0.201 s | 7.40× | 75.52% | 13.28% |
| GeoNames | 207,431 | 128 | 2.289 s | 0.250 s | 9.17× | 49.27% | 22.81% |
| US Census | 1,844,502 | 64 | 12.164 s | 1.382 s | 8.80× | 75.93% | 6.55% |

GeoMeans first, stock PostGIS second, fresh backend per invocation. Full eligible inputs, no subsampling. Nonpositive population weights excluded because PostGIS requires positive M weights. Zero label mismatches between grouped search and the original scalar weighted E-Means reference across 2,259,364 assignments. These measurements are separate from the expanded benchmark above.

[Raw results](benchmarks/results/strict_reverse.csv) · [Logs](benchmarks/results/strict_reverse.log) · [Input audit](benchmarks/results/strict_input_audit.log) · [Native binary audit](benchmarks/results/strict_binary_audit.log) · [Protocol](benchmarks/PROTOCOL.md)

</details>

## How it works

- **Weighted E-Means:** three complete shuffled passes, exponential batch statistics, cosine learning-rate schedule, final weighted closing means and exact assignment.
- **Exact grouped search:** centroid groups ordered along the widest coordinate, exact lower-bound pruning and runtime AVX2 / SSE2 / scalar fallback. No approximate nearest-centroid decisions.
- **Compact SQL execution:** guarded custom scan avoids redundant WindowAgg buffering and geometry materialization, uses in-place signed-ID radix sorting and reuses the assignment buffer for shuffling. No additional persistent indexes or storage required; ID compression is disabled.
- **General SQL execution:** a window function handles partitions, joins, geometry expressions and radius constraints using the same clustering engine, without changing native PostGIS.

## Build and try it

**Experimental prototype:** Linux, PostgreSQL 17 server development headers, PostGIS 3.5.2, C compiler, make. Use a disposable database with a development server and appropriate administrative permissions. Install locations follow pg_config.

    make PG_CONFIG=/usr/lib/postgresql/17/bin/pg_config
    make test
    sudo make PG_CONFIG=/usr/lib/postgresql/17/bin/pg_config install
    createdb geomeans_demo
    psql -d geomeans_demo -f scripts/setup.sql
    psql -d geomeans_demo -f tests/sql_smoke.sql
    psql -d geomeans_demo -f tests/compatibility.sql
    psql -d geomeans_demo -f tests/compatibility_edges.sql

The C modules preserve the audited implementation and separate native PostGIS from GeoMeans. In a new psql session, before a supported query:

    \i scripts/session.sql
    -- points(id bigint primary key, geom geometry(PointZM))
    SELECT id, nextopt.ST_ClusterKMeans(geom, 64) OVER (ORDER BY id) AS cid
    FROM points;

Coordinates are finite XY or XYZ values; a point's M, when present, must be positive. The benchmarks use spherical Earth-centered XYZ in kilometres (radius 6371 km) and population weights. The squared-distance objective is weighted Euclidean chord distance rather than great-circle distance.

The general implementation supports points (XY, XYZ, XYM, XYZM), 2D geometry centroids, 3D bounding-box centers, null/empty geometries, partitioned and joined queries, arbitrary window ordering and `max_radius`. The compact executor is used for guarded, unpartitioned fixed-K, radius-free queries on a single table with a unique bigint primary key and ID/label output, including ascending, descending and unordered scans. Other supported queries use the general window path. GeoMeans returns different cluster assignments from native Lloyd iterations; lower SSE is a workload-dependent result, not a guarantee.

For comparison, the untouched native call is `public.ST_ClusterKMeans`. GeoMeans remains experimental, validated on PostgreSQL 17.12 and PostGIS 3.5.2. It is not certified across every geometry edge case or PostgreSQL version. Existing installs can run `scripts/upgrade.sql` after installing the rebuilt modules, then reconnect.

## Reproduce the benchmarks

### 1. Build and prepare the data

Use a dedicated, local Linux PostgreSQL instance with administrative database privileges (the memory audit reads the backend's Linux process metadata). The reference environment used PostgreSQL **17.12**, unmodified PostGIS **3.5.2**, GCC 14.2 and an Intel Xeon Platinum 8573C. Install the matching server, client, server development headers and PostGIS extension, plus a C compiler, make, Python 3, curl, Bash and coreutils.

```bash
git clone https://github.com/pchintar/GeoMeans.git
cd GeoMeans

export PG_CONFIG=/usr/lib/postgresql/17/bin/pg_config
export PATH="$("$PG_CONFIG" --bindir):$PATH"
sha256sum -c benchmarks/results/compatibility_final/source.sha256
make clean
make
make test
sudo make PG_CONFIG="$PG_CONFIG" install
cmp build/emeans_fused.so "$("$PG_CONFIG" --pkglibdir)/emeans_fused.so"
cmp build/emeans_next.so "$("$PG_CONFIG" --pkglibdir)/emeans_next.so"
```

Set `PGHOST`, `PGPORT` and `PGUSER` for the disposable **local** server if needed. Do not preload the GeoMeans libraries globally; stock PostGIS must run in a clean backend.

```bash
cd benchmarks/data
curl -fLsS https://download.geonames.org/export/dump/cities500.zip -o cities500.zip
python3 prepare_geonames.py
python3 fetch_census.py
sha256sum -c dataset_sha256.txt
python3 audit_inputs.py
cd ../..
```

The Census downloader retrieves complete DBF entries from the six 2020 TIGER/Line state archives, rather than downloading polygon boundaries. Both methods use every positive-population record (207,431 GeoNames cities and 1,844,502 Census blocks). The converters produce XYZ coordinates in kilometres and population weights.

**Exact snapshot requirement:** GeoNames is updated daily. The measured ZIP contains a cities500.txt entry dated December 25, 2026; the original ZIP is not bundled in this repository. If the downloaded file's SHA-256 differs from [the recorded hashes](benchmarks/data/dataset_sha256.txt), obtain the original snapshot before claiming an exact reproduction. Do not bypass the checksum, or compare results on newer inputs as though they used the original data. The independent row-by-row audit also verifies the generated CSVs.

### 2. Run the full 18-workload benchmark

```bash
createdb geomeans_bench
PGDATABASE=geomeans_bench bash scripts/reproduce_compatibility.sh
```

Use a **new, empty database**. The script loads both datasets, builds the benchmark-only geometry fixtures, runs the SQL smoke and compatibility tests, measures 54 paired runs (108 timed SQL executions), checks complete output coverage and independently validates cluster quality, then runs the edge-case and full-data scalar-versus-grouped label tests. It refuses to overwrite an existing results directory; pass a different output path for a subsequent run in a fresh database.

The two methods run in alternating order in separate fresh backends, with a warm-cache protocol and identical settings (`work_mem=256MB`, JIT off, parallel gather off). The measured operation is full SQL result materialization; setup, warm-up and independent validation are excluded. Peak backend memory is read immediately afterward.

New output appears under `benchmarks/results/reproduction/`:

- `summary.csv` — medians, speedup, memory, SSE, cluster counts and radius for all 18 workloads.
- `expanded/` and `original_and_general/` — per-run CSVs, query plans and logs.
- `input_audit.log`, `source_audit.log`, `setup.log` and test logs — data integrity and validation evidence.

A separate [fresh-database reproduction check](benchmarks/results/reproduced/README.md) completed all 108 timed executions and the full-label validation without changing the original results.

Compare with the [published summary](benchmarks/results/compatibility_final/summary.csv), [raw runs and audits](benchmarks/results/compatibility_final), and [compatibility protocol](benchmarks/COMPATIBILITY.md). The native [package hashes](benchmarks/results/compatibility_final/native_packages.sha256) and [binary audit](benchmarks/results/compatibility_final/native_binary_audit.log) identify the reference binaries; archived absolute paths are from the reference machine, not paths required on yours. To check your native binaries, run `sha256sum "$("$PG_CONFIG" --bindir)/postgres" "$("$PG_CONFIG" --pkglibdir)/postgis-3.so"` and compare the hashes. Absolute latency and peak memory depend on platform and cache state.

<details>
<summary>Reproduce the original three-workload benchmark (five pairs, GeoMeans first)</summary>

The historical table and original video's end card come from the earlier implementation. To reproduce that version rather than measure the expanded implementation using the old protocol, check out the original revision in a separate worktree:

```bash
git worktree add --detach ../GeoMeans-original 23e098de9cbeda5475c028c6bbee9a295adc69cc
cp -aL benchmarks/data/cities500.zip benchmarks/data/cities.csv \
    benchmarks/data/census_*.csv benchmarks/data/??_files ../GeoMeans-original/benchmarks/data/
cd ../GeoMeans-original
make clean
make
make test
sudo make PG_CONFIG="$PG_CONFIG" install
createdb geomeans_original_bench
PGDATABASE=geomeans_original_bench bash scripts/reproduce.sh
```

Run on a separate disposable server installation or stop other GeoMeans workloads before replacing installed modules; reconnect all sessions after installing a different version. Restore the current build afterward. The historical runner writes `benchmarks/run.csv` and `benchmarks/run.log`. See the [original protocol](benchmarks/PROTOCOL.md). Do not pool these results with the later 18-workload matrix.

</details>

To regenerate the benchmark visualizations from the published data, see [demo instructions](demo/README.md).

## Attribution and license

GeoMeans is distributed under the **GNU General Public License, version 2 or later** ([GPL text](LICENSE)). This covers the GeoMeans software; separately sourced material retains its upstream license.

| Component | Source and attribution |
|---|---|
| Numerical core | Adapted from [PostGIS 3.5.2](https://github.com/postgis/postgis/blob/3.5.2/liblwgeom/lwkmeans.c), GPL; original copyrights retained in `src/core.h`. |
| Clustering method | Independent weighted adaptation of [Faiss E-Means](https://github.com/facebookresearch/faiss/tree/b5f564c3caf134ca3a48bf52fd4d3200031829b1/contrib/e_means), whose upstream implementation is MIT-licensed. |
| GeoNames dataset | [GeoNames](https://www.geonames.org/), [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Prepared inputs filter nonpositive population records and convert geographic coordinates to spherical XYZ. |
| Census dataset | U.S. Census Bureau [2020 TIGER/Line tabulation blocks](https://www.census.gov/geographies/mapping-files/2020/geo/tiger-line-file.html), with population weights and internal point coordinates. |
| Map outlines in the demo | Derived from [us-atlas 3.0.1](https://github.com/topojson/us-atlas/tree/v3.0.1), ISC license, based on U.S. Census cartographic boundaries. |

See [NOTICE](NOTICE) for upstream copyright and license notices. GeoMeans is an independent project, not affiliated with or endorsed by PostGIS, Meta, GeoNames or the U.S. Census Bureau. The software is provided without warranty under the applicable license.
