\set ON_ERROR_STOP on
CREATE EXTENSION IF NOT EXISTS postgis;
CREATE SCHEMA nextopt;
CREATE FUNCTION nextopt.ST_ClusterKMeans(geometry,integer,float8 DEFAULT 0)
RETURNS integer AS '$libdir/emeans_next','next_st_cluster' LANGUAGE C WINDOW;
