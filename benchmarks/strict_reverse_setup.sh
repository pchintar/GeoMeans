#!/bin/bash
set -euo pipefail
psql -X -v ON_ERROR_STOP=1 <<'SQL'
CREATE EXTENSION postgis;
SELECT version(),postgis_full_version();
CREATE TABLE geo(id bigint PRIMARY KEY, country text, x float8, y float8,z float8,w float8,geom geometry(PointZM));
\copy geo(id,country,x,y,z,w) FROM 'cities.csv' CSV
UPDATE geo SET geom=ST_MakePoint(x,y,z,w);
ANALYZE geo;
SQL
psql -X -v ON_ERROR_STOP=1 -f "$(dirname "$0")/census_load.sql"
psql -X -v ON_ERROR_STOP=1 <<'SQL'
CREATE SCHEMA nextopt;
CREATE FUNCTION nextopt.ST_ClusterKMeans(geom geometry,k integer,max_radius float8 DEFAULT NULL) RETURNS integer AS '$libdir/emeans_next','next_st_cluster' LANGUAGE C VOLATILE STRICT WINDOW COST 5000;
SELECT n.nspname,p.proname,p.probin,p.prosrc,p.prokind,e.extname,p.oid::regprocedure
FROM pg_proc p JOIN pg_namespace n ON n.oid=p.pronamespace
LEFT JOIN pg_depend d ON d.classid='pg_proc'::regclass AND d.objid=p.oid AND d.deptype='e'
LEFT JOIN pg_extension e ON d.refclassid='pg_extension'::regclass AND e.oid=d.refobjid
WHERE p.proname='st_clusterkmeans' ORDER BY n.nspname;
SELECT name,setting,unit FROM pg_settings WHERE name IN ('work_mem','shared_buffers','jit','max_parallel_workers_per_gather','enable_indexscan','enable_seqscan','enable_sort','shared_preload_libraries','session_preload_libraries','local_preload_libraries') ORDER BY name;
SELECT 'geo' dataset,count(*) n,count(DISTINCT id) distinct_ids,count(geom) valid_geometry,sum(w) weight,count(*) FILTER (WHERE w<=0 OR ST_M(geom) IS DISTINCT FROM w OR ST_X(geom) IS DISTINCT FROM x OR ST_Y(geom) IS DISTINCT FROM y OR ST_Z(geom) IS DISTINCT FROM z) invalid FROM geo
UNION ALL
SELECT 'census',count(*),count(DISTINCT id),count(geom),sum(w),count(*) FILTER (WHERE w<=0 OR ST_M(geom) IS DISTINCT FROM w OR ST_X(geom) IS DISTINCT FROM x OR ST_Y(geom) IS DISTINCT FROM y OR ST_Z(geom) IS DISTINCT FROM z) FROM census;
SQL
