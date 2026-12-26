# Fresh-database reproduction check

This independent rerun on the same reference machine started from a newly created empty database, using the published source hashes and original data snapshots. It exercised `scripts/reproduce_compatibility.sh` end to end, with no changes to the solver or stock PostGIS. All 18 configurations completed three paired runs (108 timed SQL executions). All 18 median latencies and peak backend memory values decreased. SSE reductions matched the published summary to its displayed precision, improving in 17 workloads and tying for K=1. The full-data scalar/grouped comparison covered 2,259,364 assignments with zero mismatches.

The Census median was 11.618 s (stock) versus 1.367 s (GeoMeans), a 8.50× speedup, 73.50% lower backend peak memory and 6.55% lower weighted SSE. Partitioned windows remained a marginal gain (1.06×). Timing and memory variability are expected; these results are separate from the original measurements.

See [summary.csv](summary.csv), [expanded runs](expanded/), [original and general runs](original_and_general/), [input audit](input_audit.log), [setup](setup.log) and [full label check](full_fastpath_verification.log). The original published measurements are unchanged in [compatibility_final](../compatibility_final/).
