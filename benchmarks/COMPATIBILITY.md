# Compatibility benchmark

GeoMeans now has two paths: a compact executor for guarded single-table
primary-key queries (including ascending, descending and unordered scans),
and a general PostgreSQL window function. The general path accepts arbitrary
window partitions, ordering and expressions, including joined inputs and radius
constraints. The stock function is left installed and unchanged.

## Reproduce

Use the [root README](../README.md#reproduce-the-benchmarks) to build and install
the benchmarked modules, prepare and audit the pinned datasets, then create a new
disposable local PostgreSQL database. Run from the repository root:

    createdb geomeans_bench
    PGDATABASE=geomeans_bench bash scripts/reproduce_compatibility.sh

The runner verifies source and input hashes, audits every prepared record, sets
work_mem=256MB, jit=off and max_parallel_workers_per_gather=0, loads the base
tables, runs smoke/compatibility tests and generates the benchmark-only fixtures.
It runs the original two case groups in their published order, summarizes the
18 configurations, checks that all 108 timed rows exist exactly once, then runs
edge and full-data label verification. The default output directory is
`benchmarks/results/reproduction/`; supply a new path as the first argument to
avoid overwriting results. Benchmark fixtures and logs are not requirements of
the runtime extension.

The final experiment uses three paired runs per case, alternating the order
(candidate first, stock first, candidate first). Every call runs in a fresh
backend. An identical untimed geometry-size scan precedes each call. Native
queries use the public PostGIS function with no GeoMeans library loaded. A
separate backend obtains the plan. Timing covers creation of the complete
temporary result table; Linux backend VmHWM is read immediately afterward,
before validation and independent SSE calculation.

The data are all 207,431 eligible GeoNames cities500 rows and all 1,844,502
eligible Census blocks from the six-state snapshot used in the original
benchmark. XY, XYZ, XYM, lines, polygons, and mixed geometries are derived
deterministically from the full GeoNames input. They exercise geometry
semantics and SQL execution, not real polygon/line datasets. The mixed fixture
deliberately replaces some geometry values with NULL or EMPTY; these must
return -1, not disappear from the output.

SSE is recomputed from returned labels using weighted arithmetic means.
For generated symmetric 3D lines, nominal representatives are the midpoint
of the generated endpoints; PostGIS may round cached bounding boxes to
float32, so this particular SSE check is based on nominal coordinates rather
than bit-identical internal GBOX centers. For partitioned queries, SSE uses
separate means per partition; the reported distinct label count is across
the returned integer labels, not the sum of all partition cluster counts.
For max_radius, record both achieved radius and output cluster count;
lower SSE is directly comparable only at the same cluster count.

The results are workload-specific. All labels need not match native Lloyd
iterations, and no universal superiority is asserted. Different PostgreSQL
and PostGIS versions, large/inheriting tables, additional query shapes, and
unusual numerical/geometry inputs need separate validation.

The initial exploratory matrix is retained independently from the final
implementation: it revealed the radius refinement bottleneck and the
descending-order window memory regression. Do not pool the two matrices.
