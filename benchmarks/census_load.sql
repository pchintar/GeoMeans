\set ON_ERROR_STOP on
CREATE TABLE IF NOT EXISTS census(id bigint PRIMARY KEY, country text, x float8, y float8, z float8, w float8, geom geometry(PointZM));
TRUNCATE census;
\copy census(id,country,x,y,z,w) FROM 'census_06.csv' CSV
\copy census(id,country,x,y,z,w) FROM 'census_48.csv' CSV
\copy census(id,country,x,y,z,w) FROM 'census_12.csv' CSV
\copy census(id,country,x,y,z,w) FROM 'census_36.csv' CSV
\copy census(id,country,x,y,z,w) FROM 'census_17.csv' CSV
\copy census(id,country,x,y,z,w) FROM 'census_39.csv' CSV
UPDATE census SET geom=ST_MakePoint(x,y,z,w);
ANALYZE census;
SELECT country,count(*),sum(w) FROM census GROUP BY country ORDER BY country;
SELECT count(*),sum(w) FROM census;
