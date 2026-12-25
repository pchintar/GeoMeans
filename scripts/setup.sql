\set ON_ERROR_STOP on
CREATE EXTENSION IF NOT EXISTS postgis;
CREATE SCHEMA nextopt;
CREATE FUNCTION nextopt.ST_ClusterKMeans(geom geometry,k integer,max_radius float8 DEFAULT NULL)
RETURNS integer AS '$libdir/emeans_next','next_st_cluster' LANGUAGE C VOLATILE STRICT WINDOW COST 5000;
