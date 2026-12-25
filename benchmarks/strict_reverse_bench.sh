#!/bin/bash
set -euo pipefail
run(){
 local t=$1 k=$2 v=$3 n=207431 schema=public opts= order='ORDER BY id'
 if [ "$t" = census ]; then n=1844502;fi
 if [ "$v" = grouped ]; then
  schema=nextopt
  opts="LOAD '\$libdir/emeans_fused'; SET emeans_fused.enabled=on; SET emeans_fused.compact_sort=on; SET emeans_fused.search_kernel=3; SET emeans_fused.pack_ids=off;"
 fi
 if [ "$v" = stock_unordered ]; then order='';fi
 if [ "$v" = stock_seqsort ]; then opts="SET enable_indexscan=off; SET enable_indexonlyscan=off;";fi
 # Identical untimed warm scan in its own fresh backend before every measurement.
 psql -X -v ON_ERROR_STOP=1 -q -c "SELECT sum(ST_X(geom)) FROM $t" >/dev/null
 echo "TEST $t $k $v"
 psql -X -v ON_ERROR_STOP=1 <<SQL
$opts
SELECT current_setting('emeans_fused.enabled',true) IS NOT NULL AS custom_guc_exists,
 position('emeans_fused.so' in pg_read_file('/proc/self/maps',0,1048576))>0 AS custom_module_mapped;
\timing on
CREATE TEMP TABLE result AS SELECT id,$schema.ST_ClusterKMeans(geom,$k) OVER($order) cid FROM $t;
\timing off
SELECT substring(pg_read_file('/proc/self/status',0,16384) from 'VmHWM:[[:space:]]*([0-9]+)') AS peak_kib;
SELECT count(*) n,count(DISTINCT id) unique_ids,count(cid) assigned,count(*) FILTER (WHERE cid<0 OR cid>=$k) invalid_labels FROM result;
DO \$\$ BEGIN
 IF (SELECT count(*)<$n OR count(*)>$n OR count(DISTINCT id)<>$n OR count(cid)<>$n OR count(*) FILTER(WHERE cid<0 OR cid>=$k)<>0 FROM result) THEN RAISE EXCEPTION 'result coverage failure'; END IF;
END \$\$;
SQL
}
for r in 1 2 3 4 5; do
 echo "ROUND $r"
 for pair in 'geo 64' 'geo 128' 'census 64'; do
  read -r t k <<< "$pair"
  run "$t" "$k" grouped
  run "$t" "$k" stock
 done
done
echo 'SENSITIVITY census 64 (not identical ordered query; one run each)'
run census 64 stock_unordered
run census 64 stock_seqsort
# Plans and independent label/SSE validation (not timed).
for pair in 'geo 64' 'geo 128' 'census 64'; do
 read -r t k <<< "$pair"
 echo "VALIDATE $t $k STOCK"
 psql -X -v ON_ERROR_STOP=1 <<SQL
EXPLAIN (VERBOSE,COSTS OFF) SELECT id,public.ST_ClusterKMeans(geom,$k) OVER(ORDER BY id) cid FROM $t;
SQL
 echo "VALIDATE $t $k GROUPED"
 psql -X -v ON_ERROR_STOP=1 <<SQL
LOAD '\$libdir/emeans_fused';
SET emeans_fused.enabled=on;
SET emeans_fused.compact_sort=on;
SET emeans_fused.pack_ids=off;
SET emeans_fused.search_kernel=3;
EXPLAIN (VERBOSE,COSTS OFF) SELECT id,nextopt.ST_ClusterKMeans(geom,$k) OVER(ORDER BY id) cid FROM $t;
SET emeans_fused.verify=on;
CREATE TEMP TABLE grouped AS SELECT id,nextopt.ST_ClusterKMeans(geom,$k) OVER(ORDER BY id) cid FROM $t;
SET emeans_fused.search_kernel=0;
CREATE TEMP TABLE ref AS SELECT id,nextopt.ST_ClusterKMeans(geom,$k) OVER(ORDER BY id) cid FROM $t;
SELECT count(*) n,count(*) FILTER(WHERE ref.id IS NULL OR grouped.id IS NULL OR ref.cid IS DISTINCT FROM grouped.cid) mismatches FROM ref FULL OUTER JOIN grouped USING(id);
SQL
done
# Recompute SSE using clean native baseline in separate sessions;
# use same returned labels as independently verified in preceding stage.
# Separate backend for stock quality, grouped quality; no cross-contamination.
for pair in 'geo 64' 'geo 128' 'census 64'; do
 read -r t k <<< "$pair"
 for v in grouped stock; do
  schema=public;opts=''
  if [ "$v" = grouped ]; then schema=nextopt;opts="LOAD '\$libdir/emeans_fused';SET emeans_fused.enabled=on;SET emeans_fused.compact_sort=on;SET emeans_fused.pack_ids=off;SET emeans_fused.search_kernel=3;";fi
  echo "QUALITY $t $k $v"
  psql -X -v ON_ERROR_STOP=1 <<SQL
$opts
CREATE TEMP TABLE result AS SELECT id,$schema.ST_ClusterKMeans(geom,$k) OVER(ORDER BY id) cid FROM $t;
SELECT count(*) matched FROM result JOIN $t USING(id);
WITH means AS (SELECT cid,sum(w*x)/sum(w) mx,sum(w*y)/sum(w) my,sum(w*z)/sum(w) mz FROM result JOIN $t USING(id) GROUP BY cid)
SELECT sum(w*((x-mx)*(x-mx)+(y-my)*(y-my)+(z-mz)*(z-mz))) weighted_sse,count(DISTINCT cid) clusters FROM result JOIN $t USING(id) JOIN means USING(cid);
SQL
 done
done
