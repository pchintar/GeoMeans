\set ON_ERROR_STOP on
CREATE UNLOGGED TABLE compat_xy AS SELECT id,x,y,0::float8 z,1::float8 w,ST_MakePoint(x,y) geom FROM geo;
ALTER TABLE compat_xy ADD PRIMARY KEY(id);
CREATE UNLOGGED TABLE compat_polygon AS SELECT id,x,y,0::float8 z,1::float8 w,ST_MakeEnvelope(x-.125,y-.125,x+.125,y+.125) geom FROM geo;
ALTER TABLE compat_polygon ADD PRIMARY KEY(id);
CREATE UNLOGGED TABLE compat_line AS SELECT id,x,y,z,1::float8 w,ST_MakeLine(ST_MakePoint(x-.125,y-.125,z-.125),ST_MakePoint(x+.125,y+.125,z+.125)) geom FROM geo;
ALTER TABLE compat_line ADD PRIMARY KEY(id);
CREATE UNLOGGED TABLE compat_mixed AS
SELECT id,x,y,CASE WHEN id%4=0 OR id%4=1 THEN 0 ELSE z END z,
 CASE WHEN id%4=0 OR id%4=2 THEN w ELSE 1 END w,
 CASE WHEN id%29=0 THEN NULL::geometry WHEN id%31=0 THEN 'POINT EMPTY'::geometry
 WHEN id%4=0 THEN ST_MakePointM(x,y,w)
 WHEN id%4=1 THEN ST_MakeEnvelope(x-.125,y-.125,x+.125,y+.125)
 WHEN id%4=2 THEN geom
 ELSE ST_MakeLine(ST_MakePoint(x-.125,y-.125,z-.125),ST_MakePoint(x+.125,y+.125,z+.125)) END geom FROM geo;
ALTER TABLE compat_mixed ADD PRIMARY KEY(id);
ANALYZE compat_xy;ANALYZE compat_polygon;ANALYZE compat_line;ANALYZE compat_mixed;
