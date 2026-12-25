# Trace-driven comparison

The animation uses actual centroid traces captured from the adapted PostGIS Lloyd numerical core and the production weighted E-Means solver, compiled into a separate instrumented standalone program. It is not a recording of stock PostgreSQL, nor a visual reconstruction of SQL benchmark durations. Both standalone solvers use the same ordered 1,844,502-point six-state Census input and the same initial centroids. The rendering uses a fixed random sample of 45,000 points solely to make the display legible; it colors them by their nearest centroid at each captured state. It does not use sampled points for fitting.

Both sides share a physical solver time axis at half speed. The final frame shows the actual measured instrumented time of each solver; the lower stripe instead reports the independent full SQL median results. No interpolation of centroid positions and no generative imagery. The solver captures have instrumentation overhead and should not be treated as a benchmark themselves.

Reproduce after obtaining the CSVs according to the top-level README:

    python3 demo/trace.py --points /tmp/census.bin --csv benchmarks/data/census_*.csv --out demo/trace-output --k 64
    OPENBLAS_NUM_THREADS=1 python3 demo/render.py --points /tmp/census.bin --trace demo/trace-output --out assets

Dependencies: Python 3, NumPy, Pillow, C compiler, FFmpeg, DejaVu Sans fonts. The published traces are compressed CSVs in demo/traces/ (gunzip or copy them to a separate trace directory to replay). CSV time is instrumented wall time since the standalone solver entered; grouped trace snapshots every 32 minibatch updates and each epoch end; Lloyd trace after each update.
