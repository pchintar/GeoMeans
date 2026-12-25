\set ON_ERROR_STOP on
\ir ../scripts/session.sql
-- Deliberately separated representatives; labels can differ by permutation.
CREATE TEMP TABLE separated(id bigint PRIMARY KEY,g geometry,expected int);
INSERT INTO separated VALUES
 (1,'POINT(0 0)',0),(2,'POINT M(1 1 10)',0),(3,'MULTIPOLYGON(((0 0,1 0,1 1,0 0)))',0),
 (4,'MULTILINESTRING((0 0,1 1),(1 1,2 2))',0),(5,'GEOMETRYCOLLECTION(POINT(0 0),POINT(1 1))',0),
 (6,'LINESTRING Z(0 0 99,0 0 101)',1),(7,'POINT Z(0 0 100)',1),
 (8,'MULTIPOINT Z((0 0 99),(0 0 101))',1),(9,'GEOMETRYCOLLECTION Z(POINT Z(0 0 99),POINT Z(0 0 101))',1),
 (10,NULL,-1),(11,'MULTIPOLYGON EMPTY',-1);
CREATE TEMP TABLE membership AS SELECT id,expected,
 public.ST_ClusterKMeans(g,2) OVER(ORDER BY id) AS stock,
 nextopt.ST_ClusterKMeans(g,2) OVER(ORDER BY id) AS geo FROM separated;
DO $$ BEGIN
 IF EXISTS(SELECT 1 FROM membership a CROSS JOIN membership b
 WHERE (a.expected=b.expected) IS DISTINCT FROM (a.geo=b.geo)
 OR (a.stock=b.stock) IS DISTINCT FROM (a.geo=b.geo)) THEN RAISE EXCEPTION 'representative geometry membership mismatch';END IF;
END $$;
SELECT '2D centroid/3D bbox, multis and collection membership passed';
CREATE TEMP TABLE dynamic_part AS
 SELECT id,g,expected%2 p,CASE WHEN expected=1 THEN 1 ELSE 2 END k FROM separated WHERE expected>=0;
CREATE TEMP TABLE dynamic_result AS
 SELECT id,p,k,nextopt.ST_ClusterKMeans(g,k) OVER(PARTITION BY p ORDER BY (id%3),id) cid FROM dynamic_part;
DO $$ BEGIN IF EXISTS(SELECT 1 FROM dynamic_result WHERE cid<0 OR cid>=k) THEN RAISE EXCEPTION 'dynamic K/order failed';END IF;END $$;
SELECT 'dynamic K and non-ID ordering passed';
CREATE TEMP TABLE invalid_fast(id bigint PRIMARY KEY,g geometry(PointZM));
INSERT INTO invalid_fast VALUES(1,ST_MakePoint(0,0,0,0)),(2,ST_MakePoint(1,1,1,1));
DO $$ BEGIN
 BEGIN PERFORM id,nextopt.ST_ClusterKMeans(g,1) OVER(ORDER BY id) FROM invalid_fast;RAISE EXCEPTION 'missing weight error';
 EXCEPTION WHEN OTHERS THEN IF SQLERRM NOT LIKE '%positive point weights%' AND SQLERRM NOT LIKE '%invalid POINTZM%' THEN RAISE;END IF;END;
END $$;
SELECT 'invalid weight error passed';
CREATE TEMP TABLE toasted AS
 SELECT i::bigint id,ST_MakeLine(ARRAY(SELECT ST_MakePoint(j::float8*.001,i::float8*100,j::float8*.001) FROM generate_series(1,10000)j)) g
 FROM generate_series(1,8)i;
ALTER TABLE toasted ADD PRIMARY KEY(id);
SELECT 'large/toasted geometry passed',count(*) FROM(
 SELECT id,nextopt.ST_ClusterKMeans(g,3) OVER(ORDER BY id) cid FROM toasted
) q WHERE cid>=0;
