\set ON_ERROR_STOP on
-- Run after installing rebuilt modules. Reconnect any sessions that previously
-- loaded the modules; the original public PostGIS function is not modified.
CREATE OR REPLACE FUNCTION nextopt.ST_ClusterKMeans(geom geometry,k integer,max_radius float8 DEFAULT NULL)
 RETURNS integer AS '$libdir/emeans_next','next_st_cluster'
 LANGUAGE C VOLATILE STRICT WINDOW COST 5000;
