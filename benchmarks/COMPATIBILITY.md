# Compatibility benchmark

GeoMeans now has two paths: a compact executor for guarded single-table
primary-key queries (including ascending, descending and unordered scans),
and a general PostgreSQL window function. The general path accepts arbitrary
window partitions, ordering and expressions, including joined inputs and radius
constraints. The stock function is left installed and unchanged.

## Reproduce

Use a fresh development database, PostgreSQL 17 and PostGIS 3.5.2.

1. Build and install both modules. Run the original data preparation and
   `strict_reverse_setup.sh` (see [PROTOCOL.md](PROTOCOL.md)).
2. Run `psql -X -f tests/sql_smoke.sql`,
   `psql -X -f tests/compatibility.sql` and
   `psql -X -f tests/compatibility_edges.sql`.
3. Run `psql -X -f benchmarks/compatibility_fixtures.sql`. This creates
   benchmark-only unlogged tables; GeoMeans itself needs no additional storage.
4. Run `python benchmarks/compatibility_bench.py benchmarks/results/reproduction` and
   `python benchmarks/summarize_compatibility.py benchmarks/results/reproduction`.
5. Run `psql -X -f tests/full_fastpath_verification.sql` to compare full original datasets against scalar E-Means.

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
