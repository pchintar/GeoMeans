# Trace-driven comparison

The animation uses centroid traces recorded from the adapted PostGIS Lloyd numerical core and the production weighted E-Means solver, compiled into a separate instrumented standalone program. It is not a recording of stock PostgreSQL, nor a reconstruction of SQL benchmark durations. Both solvers use the same ordered 1,844,502-point six-state Census input and the same initial centroids.

The renderer enlarges Texas and California, two views of the full six-state run. Land is coloured by the nearest current centroid using chord distance; it is not a scatter plot of individual Census blocks. Colours identify centroid IDs consistently across both sides. Each state is scaled independently to fit its tile.

Both sides use a shared, piecewise-remapped solver clock: the busy opening is expanded and the nearly stationary finishing tail is compressed. The preview shows the shared starting centroids before their recorded initialization times. Every displayed position comes from a captured state; white trails join recorded positions, and rings mark the largest moving centroids visible in each tile. No intermediate centroid positions are invented. The shift indicator measures the maximum Euclidean displacement among all 64 centroids since the previous captured state, and the logarithmic chart plots this measure per capture (values at or below 10 m share the bottom of the chart).

The final card reads the Census weighted-point results from [the published SQL benchmark summary](../benchmarks/results/compatibility_final/summary.csv). The instrumented solver timings are not SQL benchmark timings. The renderer creates the GIF, MP4 and final comparison still from the same replay.

Render from the published traces:

    python3 demo/render.py

To record new traces after obtaining the CSVs according to the top-level README, then render them:

    python3 demo/trace.py --points /tmp/census.bin --csv benchmarks/data/census_*.csv --out demo/trace-output --k 64
    python3 demo/render.py --trace demo/trace-output

Dependencies: Python 3, NumPy, Pillow, FFmpeg, DejaVu Sans fonts, and a C compiler for recording traces. CSV time is instrumented wall time since the standalone solver entered. The grouped trace records every 32 minibatch updates and each epoch end; the Lloyd trace records each update.

State outlines in `states.json` are extracted from [us-atlas](https://github.com/topojson/us-atlas) 3.0.1 (ISC license), derived from US Census Bureau cartographic boundaries.

## SQL benchmark replay and matrix

The second animation and the workload matrix are generated directly from the published [18-workload summary](../benchmarks/results/compatibility_final/summary.csv). The timeline represents measured median SQL latency; it is not a live query recording or an internal solver trace. Each workload has a shared measured time axis, but playback speed changes between workloads so the comparisons remain readable. RAM and SSE values are copied from the measured results.

Regenerate the GIF, MP4, cover and matrix from the repository root:

    python3 demo/benchmark_replay.py

Dependencies: Python 3, Pillow and FFmpeg. The renderer uses locally available fonts with fallbacks. See [benchmark methodology](../benchmarks/COMPATIBILITY.md).
