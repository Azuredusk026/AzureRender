---
name: codemap-query
description: Use for counting, ranking, aggregation, or custom graph queries through the codemap run_native_query tool.
compatibility: Requires the codemap MCP run_native_query tool
---

# Native graph queries

## Workflow

1. Call `run_native_query({"action":"schema"})` for the selected repo. Read `engine`, `language`, actual objects and examples. Rediscover after selecting another repo or replacing its database.
2. Generate one native read-only query: SQL for SQLite, Cypher for LadybugDB. Use the returned physical schema; SQLite edges join node integer `pk` through `src`/`dst`, while symbol `id` is the stable business identifier.
3. Call `run_native_query({"query":"...","limit":50})`. Read the JSON `columns`, `rows`, `truncated` and `values_truncated`; empty results are JSON with zero rows. Multi-repo responses include `repo_name` and `repo_path` inside JSON.
4. Report the result and any truncation. Use `get_symbol_detail` for complete source bodies.

Queries have a 60-second tool budget and at most 500 returned rows. Values longer than 200 characters/bytes are bounded and indicated. SQLite accepts SELECT, WITH, VALUES and read-only EXPLAIN; mutations, PRAGMA statements, attachment and multiple statements are rejected. LadybugDB executes native prepared statements inside a read-only transaction.

## SQLite examples

```sql
SELECT kind,count(*) AS total FROM Symbol GROUP BY kind ORDER BY total DESC
```

```sql
SELECT callee.id,callee.name,count(*) AS callers
FROM CALLS e JOIN Symbol callee ON callee.pk=e.dst
GROUP BY callee.pk,callee.id,callee.name
ORDER BY callers DESC LIMIT 20
```

Use native SQLite recursive CTEs for multi-hop traversal. Track edge identities when relation-unique paths are required. Query actual table/view definitions before using engine-specific storage tables.

## LadybugDB examples

```cypher
MATCH (s:Symbol) RETURN s.kind,count(*) AS total ORDER BY total DESC
```

```cypher
MATCH (:Symbol)-[e:CALLS]->(callee:Symbol)
RETURN callee.id,callee.name,count(e) AS callers ORDER BY callers DESC LIMIT 20
```

Use native LadybugDB syntax and read-only procedures. The public tool performs no cross-dialect translation.
