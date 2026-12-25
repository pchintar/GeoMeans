\set ON_ERROR_STOP on
LOAD '$libdir/emeans_fused';
SET emeans_fused.enabled=on;
SET emeans_fused.compact_sort=on;
SET emeans_fused.search_kernel=3;
SET emeans_fused.pack_ids=off;
