#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
: "${PGDATABASE:?Set PGDATABASE to a new disposable database; setup creates benchmark tables}"
cd "$ROOT/benchmarks/data"
sha256sum -c dataset_sha256.txt
python3 audit_inputs.py
export PGOPTIONS="${PGOPTIONS:-} -c jit=off -c max_parallel_workers_per_gather=0 -c work_mem=256MB"
# Destructive on existing data: always use a freshly created disposable database.
bash ../strict_reverse_setup.sh
bash ../strict_reverse_bench.sh | tee "$ROOT/benchmarks/run.log"
python3 ../summarize_strict.py "$ROOT/benchmarks/run.log" > "$ROOT/benchmarks/run.csv"
