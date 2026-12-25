\set ON_ERROR_STOP on
\ir ../scripts/session.sql
-- Full original datasets, not subsamples. The scalar and grouped paths must
-- return identical labels for the same E-Means initialization and seed.
CREATE TEMP TABLE verify_config(name text,k integer);
INSERT INTO verify_config VALUES('geo',64),('geo',128),('census',64);
DO $$ DECLARE row record; n bigint; mismatches bigint; BEGIN
 FOR row IN SELECT * FROM verify_config LOOP
  PERFORM set_config('emeans_fused.verify','off',false);
  PERFORM set_config('emeans_fused.search_kernel','0',false);
  EXECUTE format('CREATE TEMP TABLE scalar_result AS SELECT id,nextopt.ST_ClusterKMeans(geom,%s) OVER(ORDER BY id) cid FROM %I',row.k,row.name);
  PERFORM set_config('emeans_fused.search_kernel','3',false);
  PERFORM set_config('emeans_fused.verify','on',false);
  EXECUTE format('CREATE TEMP TABLE grouped_result AS SELECT id,nextopt.ST_ClusterKMeans(geom,%s) OVER(ORDER BY id) cid FROM %I',row.k,row.name);
  SELECT count(*),count(*) FILTER(WHERE s.id IS NULL OR g.id IS NULL OR s.cid IS DISTINCT FROM g.cid) INTO n,mismatches
  FROM scalar_result s FULL JOIN grouped_result g USING(id);
  IF mismatches<>0 THEN RAISE EXCEPTION 'scalar/grouped mismatch on %',row.name;END IF;
  RAISE NOTICE 'dataset=% K=% compared=% mismatches=%',row.name,row.k,n,mismatches;
  DROP TABLE scalar_result,grouped_result;
 END LOOP;
END $$;
