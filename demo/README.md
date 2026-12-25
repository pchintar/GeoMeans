# Trace-driven comparison

The animation uses centroid traces recorded from the adapted PostGIS Lloyd numerical core and the production weighted E-Means solver, compiled into a separate instrumented standalone program. It is not a recording of stock PostgreSQL, nor a reconstruction of SQL benchmark durations. Both solvers use the same ordered 1,844,502-point six-state Census input and the same initial centroids.

The renderer draws no points. It colors the land in each state by the nearest centroid at each recorded state, using the same chord distance as the solvers, and marks the centroids that fall inside the state. Colors identify clusters and match across both sides. Each state is enlarged to fill its tile, so the states are not to relative scale.

Both sides always show the same solver time. The first 0.6 s plays at 0.1x, the video pauses briefly, and the rest plays in real time. No centroid positions are interpolated and there is no generative imagery. The end card reports the separately measured full SQL medians. The solver captures have instrumentation overhead and should not be treated as a benchmark.

Render from the published traces:

    python3 demo/render.py

To record new traces after obtaining the CSVs according to the top-level README, then render them:

    python3 demo/trace.py --points /tmp/census.bin --csv benchmarks/data/census_*.csv --out demo/trace-output --k 64
    python3 demo/render.py --trace demo/trace-output

Dependencies: Python 3, NumPy, Pillow, FFmpeg, DejaVu Sans fonts, and a C compiler for recording traces. CSV time is instrumented wall time since the standalone solver entered. The grouped trace records every 32 minibatch updates and each epoch end; the Lloyd trace records each update.

State outlines in `states.json` are extracted from [us-atlas](https://github.com/topojson/us-atlas) 3.0.1 (ISC license), derived from US Census Bureau cartographic boundaries.
