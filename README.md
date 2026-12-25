# GeoMeans

**Faster spatial clustering in PostgreSQL, with lower memory use and lower clustering error.**

GeoMeans is an alternative to PostGIS's `ST_ClusterKMeans`. It groups spatial geometries into K clusters for tasks such as service-area planning, facility location and geographic data analysis. Optional weights, such as population, let some locations contribute more to the cluster centres than others.

On **1,844,502 US Census blocks**, clustering into 64 groups took **1.305 seconds instead of 12.644 seconds** with unmodified PostGIS:

| Execution speed | Peak backend memory | Clustering quality |
| :---: | :---: | :---: |
| **9.69× speedup** | **73.51% less** | **6.55% lower weighted SSE** |

All three gains come from the same end-to-end SQL benchmark. Weighted SSE measures the sum of weighted squared distances to the assigned cluster centres; lower is better under this objective.

## Why GeoMeans?

PostGIS uses Lloyd's K-Means algorithm, which repeatedly assigns geometries to their nearest centroid and recomputes cluster centres. For large datasets, these iterations are expensive. PostgreSQL also incurs overhead from buffering window partitions and materializing geometries before clustering can begin.

GeoMeans tackles both the algorithmic cost and the database overhead:

- **Better clustering:** Weighted [E-Means](https://github.com/facebookresearch/faiss/tree/b5f564c3caf134ca3a48bf52fd4d3200031829b1/contrib/e_means) replaces Lloyd's iterations with adaptive batch updates. It achieved lower SSE in 17 of 18 tested workloads and matched PostGIS for K=1.
- **Faster computation:** Exact grouped nearest-centroid search skips groups of centroids that cannot contain the nearest one, without approximating assignments.
- **Lower memory use:** A compact execution path avoids redundant partition buffering and geometry materialization in eligible queries, reusing temporary memory instead of allocating additional buffers.

No GPU or additional persistent storage is required. Call `nextopt.ST_ClusterKMeans` using the same arguments and window syntax as the original function. GeoMeans runs alongside PostGIS, which remains installed and unchanged.

![Real split-screen clustering trace](assets/comparison.gif)

[Watch the MP4](assets/comparison.mp4) · [How the animation was generated](demo/README.md)

The animation replays recorded centroid updates from standalone runs of both solvers on all 1,844,502 eligible Census blocks. Land is coloured by its nearest current centroid. Both sides begin with identical centroids and share a clock, with the first 0.6 s shown in slow motion. Its end card reports the original weighted-point SQL benchmark.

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

Use a fresh database. The setup creates benchmark tables; never run it against a production database. Data downloads may require substantial bandwidth. The checksums pin the measured snapshots; if GeoNames changes, report that explicitly rather than pooling results across snapshots.

    cd benchmarks/data
    curl -fLsS https://download.geonames.org/export/dump/cities500.zip -o cities500.zip
    python3 prepare_geonames.py
    python3 fetch_census.py
    cd ../..
    createdb geomeans_bench
    PGDATABASE=geomeans_bench bash scripts/reproduce.sh

See [protocol and caveats](benchmarks/PROTOCOL.md) for exact method ordering, settings, sensitivity checks, and raw evidence. For the wider workload matrix, see the [compatibility benchmark](benchmarks/COMPATIBILITY.md). The Linux benchmark reads backend process metadata for memory and module audit, which requires the appropriate administrative database privileges.

## Attribution and license

GeoMeans is licensed under the GNU GPL, version 2 or later ([LICENSE](LICENSE)). It adapts code from [PostGIS](https://postgis.net) and uses formulas from [Faiss E-Means](https://github.com/facebookresearch/faiss) (MIT). Benchmark data comes from [GeoNames](https://www.geonames.org/) ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)) and the US Census Bureau. See [NOTICE](NOTICE) for copyright and license notices. GeoMeans is an independent project, not affiliated with or endorsed by PostGIS or Meta.
