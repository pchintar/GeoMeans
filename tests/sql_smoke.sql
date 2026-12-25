\set ON_ERROR_STOP on
\ir ../scripts/session.sql
CREATE TEMP TABLE edge(id bigint PRIMARY KEY,geom geometry(PointZM));
INSERT INTO edge SELECT ((g*7919)%10007)-5000, ST_MakePoint(sin(g::float8)*100,cos(g::float8)*100,g%23+0.0,g%7+1.0) FROM generate_series(1,5000) g;
INSERT INTO edge VALUES ('-9223372036854775808',ST_MakePoint(12.,5.,7.,1.)),('9223372036854775807',ST_MakePoint(15.,21.,1.,2.));
ANALYZE edge;
SET emeans_fused.search_kernel=0;
CREATE TEMP TABLE a AS SELECT id,nextopt.ST_ClusterKMeans(geom,8) OVER(ORDER BY id) cid FROM edge;
SET emeans_fused.search_kernel=3;
SET emeans_fused.verify=on;
CREATE TEMP TABLE b AS SELECT id,nextopt.ST_ClusterKMeans(geom,8) OVER(ORDER BY id) cid FROM edge;
DO $$ BEGIN
 IF (SELECT count(*) FROM a)<>5002 OR (SELECT count(*) FROM b)<>5002 OR
 EXISTS(SELECT 1 FROM a FULL JOIN b USING(id) WHERE a.id IS NULL OR b.id IS NULL OR a.cid IS DISTINCT FROM b.cid) THEN RAISE EXCEPTION 'Grouped Search mismatch'; END IF;
END $$;
SELECT 'SQL smoke passed' result,count(*) assignments FROM b;
