#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
: "${PGDATABASE:?Set PGDATABASE to a newly created disposable database}"
cd "$ROOT"
OUT="${1:-benchmarks/results/reproduction}"
mkdir -p "$(dirname "$OUT")"
mkdir "$OUT"  # Refuse to overwrite or pool an earlier run.
OUT="$(cd "$OUT" && pwd)"
export PGOPTIONS="${PGOPTIONS:-} -c jit=off -c max_parallel_workers_per_gather=0 -c work_mem=256MB"
clean=$(psql -X -qAt -v ON_ERROR_STOP=1 -c "
SELECT current_database() NOT IN ('postgres','template0','template1')
 AND NOT EXISTS (SELECT 1 FROM pg_extension WHERE extname <> 'plpgsql')
 AND NOT EXISTS (SELECT 1 FROM pg_namespace WHERE nspname='nextopt')
 AND NOT EXISTS (SELECT 1 FROM pg_class c JOIN pg_namespace n ON n.oid=c.relnamespace
                 WHERE n.nspname='public');")
if [[ "$clean" != t ]]; then
    echo 'Use a new, empty benchmark database (not postgres or a template).' >&2
    exit 1
fi

sha256sum -c benchmarks/results/compatibility_final/source.sha256 | tee "$OUT/source_audit.log"
(
    cd benchmarks/data
    sha256sum -c dataset_sha256.txt
    python3 audit_inputs.py
) | tee "$OUT/input_audit.log"
(
    cd benchmarks/data
    bash ../strict_reverse_setup.sh
) | tee "$OUT/setup.log"

for test in sql_smoke compatibility; do
    psql -X -v ON_ERROR_STOP=1 -f "tests/$test.sql" 2>&1 | tee "$OUT/$test.log"
done
psql -X -v ON_ERROR_STOP=1 -f benchmarks/compatibility_fixtures.sql | tee "$OUT/fixtures.log"
psql -X -v ON_ERROR_STOP=1 -c 'CHECKPOINT;'

# Same case groups and order as the published final experiment.
GEOMEANS_REPEATS=3 GEOMEANS_ONLY=radius,descending,unordered,stored_xy,stored_polygon,stored_line3d,mixed_missing,joined \
    python3 benchmarks/compatibility_bench.py "$OUT/expanded"
GEOMEANS_REPEATS=3 GEOMEANS_ONLY=geo_weighted64,geo_weighted128,census_weighted64,xy,xyz,xym,polygon2d,line3d,partitioned,k1 \
    python3 benchmarks/compatibility_bench.py "$OUT/original_and_general"
python3 benchmarks/summarize_compatibility.py "$OUT" > "$OUT/summary.csv"

# Confirm complete paired results; no accidental subset or missing method.
python3 - "$OUT" <<'PY'
import csv, sys
from collections import Counter
from pathlib import Path
root = Path(sys.argv[1])
with (root / "summary.csv").open() as f:
    summary = list(csv.DictReader(f))
assert len(summary) == 18 and all(int(r["paired_runs"]) == 3 for r in summary)
counts = Counter()
for p in root.rglob("compatibility_raw.csv"):
    with p.open() as f:
        for r in csv.DictReader(f):
            counts[r["case"], r["repeat"], r["method"]] += 1
expected = {(r["case"], str(i), method)
            for r in summary for i in (1, 2, 3) for method in ("geo", "stock")}
assert set(counts) == expected and all(n == 1 for n in counts.values())
assert sum(counts.values()) == 108
print("Verified 18 workloads, 54 complete pairs and 108 timed executions.")
PY

for test in compatibility_edges full_fastpath_verification; do
    psql -X -v ON_ERROR_STOP=1 -f "tests/$test.sql" 2>&1 | tee "$OUT/$test.log"
done
printf 'Results: %s/summary.csv\n' "$OUT"
