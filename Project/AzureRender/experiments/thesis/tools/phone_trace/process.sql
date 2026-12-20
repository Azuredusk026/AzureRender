-- Scope CPU data to the child PID. Frequency events are system-wide.
-- Missing tracks and incomplete intervals are left missing.
WITH target AS (
  SELECT p.upid FROM process AS p
  WHERE p.pid = $PID AND (p.name GLOB '*benchmark' OR p.cmdline GLOB '*benchmark *')
),
spans AS (
  SELECT s.ts, s.dur, s.cpu, t.tid
  FROM sched AS s JOIN thread AS t USING (utid)
  WHERE t.upid IN (SELECT upid FROM target) AND s.dur > 0
),
bounds AS (
  SELECT min(ts) AS a, max(ts + dur) AS b FROM spans
),
events AS (
  SELECT 'process' AS kind, a AS ts, b - a AS dur, 'first to last scheduled slice' AS label,
         (SELECT count(*) FROM target) AS value, '' AS unit, 0 AS track
  FROM bounds
  UNION ALL
  SELECT 'scheduled', ts, dur, 'tid ' || tid, cpu, 'cpu', tid FROM spans
  UNION ALL
  SELECT 'frequency', c.ts, 0, coalesce(t.name,t.type), c.value, coalesce(t.unit,''), t.id
  FROM counter AS c JOIN counter_track AS t ON c.track_id=t.id, bounds
  WHERE c.ts BETWEEN a AND b AND
        (lower(t.name) LIKE '%freq%' OR lower(t.type) LIKE '%freq%')
  UNION ALL
  SELECT 'quality', 0, 0, name, value, severity, coalesce(idx,0) FROM stats
  WHERE value<>0 AND (severity IN ('error','data_loss') OR name LIKE '%lost%' OR name LIKE '%overrun%')
)
SELECT kind, ts, dur, label, value, unit, track FROM events ORDER BY ts,kind,track;
