\set ON_ERROR_STOP on
\ir ../scripts/session.sql
CREATE TEMP TABLE compat(id bigint PRIMARY KEY,p int,g geometry);
INSERT INTO compat VALUES
 (1,0,'POINT(1 2)'),(2,0,'POINT M(2 3 2)'),(3,0,'POINT Z(4 5 6)'),(4,0,'POINT ZM(8 2 1 5)'),
 (5,0,'POLYGON((0 0,1 0,1 1,0 0))'),(6,0,'LINESTRING Z(1 2 3,2 3 4)'),(7,0,NULL),(8,0,'POINT EMPTY'),
 (9,0,'GEOMETRYCOLLECTION EMPTY'),(10,0,'MULTIPOINT((0 0),(3 3))'),
 (11,1,'POINT(0 0)'),(12,1,'POINT(0 0)'),(13,1,'POINT(0 0)'),(14,1,'POINT(10 0)'),(15,1,'POINT(20 0)'),
 (16,2,NULL),(17,2,'POLYGON EMPTY'),(18,2,'MULTIPOINT EMPTY');
CREATE TEMP TABLE result AS
SELECT id,p,g,public.ST_ClusterKMeans(g,3) OVER(PARTITION BY p ORDER BY id DESC) stock,
 nextopt.ST_ClusterKMeans(g,3) OVER(PARTITION BY p ORDER BY id DESC) candidate FROM compat;
DO $$ BEGIN
 IF (SELECT count(*) FROM result)<>18 OR EXISTS(
 SELECT 1 FROM result WHERE (candidate=-1) IS DISTINCT FROM (stock=-1)
 OR (candidate IS NULL) IS DISTINCT FROM (stock IS NULL)
 OR candidate NOT BETWEEN -1 AND 2) THEN RAISE EXCEPTION 'mixed partition semantics';END IF;
END $$;
SELECT 'mixed partition/empty/duplicate/3D/2D/weights passed';
CREATE TEMP TABLE fast AS SELECT id,nextopt.ST_ClusterKMeans(g,4) OVER(ORDER BY id) cid FROM compat;
SET emeans_fused.enabled=off;
CREATE TEMP TABLE slow AS SELECT id,nextopt.ST_ClusterKMeans(g,4) OVER(ORDER BY id) cid FROM compat;
DO $$ BEGIN
 IF EXISTS(SELECT 1 FROM fast FULL JOIN slow USING(id) WHERE fast.cid IS DISTINCT FROM slow.cid)
 THEN RAISE EXCEPTION 'fused/window assignments differ'; END IF;
END $$;
SET emeans_fused.enabled=on;
SELECT 'mixed fused/window agreement passed';
CREATE TEMP TABLE edge AS SELECT id,
 nextopt.ST_ClusterKMeans(g,NULL::integer) OVER(ORDER BY id) a,
 nextopt.ST_ClusterKMeans(g,0) OVER(ORDER BY id) b,
 nextopt.ST_ClusterKMeans(g,-2) OVER(ORDER BY id) c,
 nextopt.ST_ClusterKMeans(g,1,NULL::float8) OVER(ORDER BY id) d,
 nextopt.ST_ClusterKMeans(g,1,-2) OVER(ORDER BY id) e
 FROM compat;
DO $$ BEGIN IF EXISTS(SELECT 1 FROM edge WHERE a IS NOT NULL OR b IS NOT NULL OR c IS NOT NULL OR d IS DISTINCT FROM e) THEN RAISE EXCEPTION 'K/radius argument semantics';END IF;END $$;
DO $$ BEGIN
 BEGIN PERFORM nextopt.ST_ClusterKMeans(g,19) OVER() FROM compat; RAISE EXCEPTION 'missing excessive K error'; EXCEPTION WHEN OTHERS THEN IF SQLERRM NOT LIKE 'K (%) must be smaller%' THEN RAISE; END IF; END;
 BEGIN PERFORM nextopt.ST_ClusterKMeans('POINT M(0 0 0)'::geometry,1) OVER(); RAISE EXCEPTION 'missing weight error'; EXCEPTION WHEN OTHERS THEN IF SQLERRM NOT LIKE '%positive point weights%' THEN RAISE; END IF; END;
END $$;
SELECT 'invalid K and weight, null/negative radius passed';
SET emeans_fused.verify=on;
CREATE TEMP TABLE rad AS
WITH pts AS (SELECT i,ST_MakePoint(i::float8,0.,0.,1.+(i%5)) g FROM generate_series(1,1000)i)
SELECT i,ST_X(g) x,ST_M(g) w,nextopt.ST_ClusterKMeans(g,3,20) OVER(ORDER BY i) cid FROM pts;
DO $$ BEGIN IF EXISTS(
 WITH means AS (SELECT cid,sum(x*w)/sum(w) mx FROM rad GROUP BY cid)
 SELECT 1 FROM rad JOIN means USING(cid) WHERE abs(x-mx)>20.00000001)
 OR (SELECT count(DISTINCT cid) FROM rad)<=3 THEN RAISE EXCEPTION 'radius constraint failure'; END IF;END $$;
SELECT 'radius limit passed',count(DISTINCT cid) clusters FROM rad;
SET emeans_fused.verify=off;
-- Row ordering / SQL shape: duplicated and nullable IDs must not use the fused path.
SELECT 'join/CTE/duplicate-ID passed',count(*) FROM (
 WITH q AS (SELECT c.id%3 AS id,c.g FROM compat c CROSS JOIN (VALUES(1),(2))j(v))
 SELECT id,nextopt.ST_ClusterKMeans(g,3) OVER(ORDER BY id ROWS BETWEEN 1 PRECEDING AND CURRENT ROW) cid FROM q
)q WHERE cid>=-1;
SELECT 'named arguments passed',count(*) FROM
 (SELECT id,nextopt.ST_ClusterKMeans(k=>3,geom=>g,max_radius=>NULL) OVER(ORDER BY id) cid FROM compat) q WHERE cid>=-1;

CREATE TEMP TABLE descending_fused AS SELECT id,nextopt.ST_ClusterKMeans(g,4) OVER(ORDER BY id DESC) cid FROM compat;
CREATE TEMP TABLE unordered_fused AS SELECT id,nextopt.ST_ClusterKMeans(g,4) OVER() cid FROM compat;
SET emeans_fused.enabled=off;
CREATE TEMP TABLE descending_window AS SELECT id,nextopt.ST_ClusterKMeans(g,4) OVER(ORDER BY id DESC) cid FROM compat;
CREATE TEMP TABLE unordered_window AS SELECT id,nextopt.ST_ClusterKMeans(g,4) OVER() cid FROM compat;
DO $$ BEGIN
 IF EXISTS(SELECT 1 FROM descending_fused FULL JOIN descending_window USING(id) WHERE descending_fused.cid IS DISTINCT FROM descending_window.cid)
 OR EXISTS(SELECT 1 FROM unordered_fused FULL JOIN unordered_window USING(id) WHERE unordered_fused.cid IS DISTINCT FROM unordered_window.cid)
 THEN RAISE EXCEPTION 'descending or unordered fused/window mismatch';END IF;
END $$;
SELECT 'descending and unordered fused/window agreement passed';
