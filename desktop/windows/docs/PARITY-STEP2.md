# Local parity increment · 0.1.1-dev
The Windows-tested baseline is commit 8e76d214; this increment stays local. It is an executable implementation with bounded operations and tests, not accepted parity.

## Batch and history
Open Инструменты → Сайты и SEO → Проверка списка сайтов → Открыть локальный пакет.
Enter one numeric loopback HTTP(S) URL per line, review the 32-target/90-second limits, confirm ownership and start. Empty lines and # comments are ignored, exact canonical duplicates removed. A mixed invalid/external list starts no requests. DNS aliases, public ranges and LAN discovery are outside this initial batch mode.
One probe is active at a time. Cancellation retains finished child reports and does not request remaining targets. Group completion and HTTP-rule success are distinct. The total budget is checked between bounded transport calls; an in-flight system call can take its remaining per-call timeout.
Each completed child checkpoint and parent progress is a SQLite transaction. The pair (parent ID, child index) is unique, so progress and final save are idempotent. Addressed deletion is confirmed, protects active groups and deletes only the selected completed report/group.

## Android v14 import
Open Данные → Предпросмотр Android v14. Preview lists all sections and identifies the supported subset. Nothing changes before confirmation.
Allowed project fields: bounded name/type, sanitized target origin or CIDR, updatedAt, pinned, archived.
Allowed HTTP-history fields: sanitized target origin, timestamp, durationMs, httpCode. Other audit content is dropped. A derived HTTP classification is historical evidence, not a current Windows availability result or an imported marker rule.
Known credential-like names are replaced. All URL user-info, paths, queries, notes/tags, bodies, headers, connections, credentials, routes, preferences, TV and field data are excluded. The source JSON is not stored. Identical sanitized projections are deduplicated; paths with different secrets can collapse to the same safe projection, so this is deliberately partial restore.
The restore adds projects and history in one transaction, keeps existing Windows data and never activates a profile or network request. If any supported row fails validation/storage, the transaction makes no partial changes. Secret-including backups are blocked.
Limits: 64 MiB JSON, depth 64, 500000 parser events, 1 MiB single string, 100000 section-array rows, 5000 restored rows. Projects and history use bounded UI pages.

## Schema and rollback
Schema 1 is read without rewriting in read-only mode. A writable schema-1 database is copied to contour-before-schema2-*.sqlite3 before additive schema migration. Version 0.1.0 cannot open schema 2; to inspect the old state, copy the pre-migration snapshot into a separate Data directory for the older binary. Preserve the current Data directory.
Import mappings for Android package IDs, full TV/field state, connection credentials and route application remain future work.

## Verification boundary
Linux regression passed 83 existing + 53 new assertions, including a SQLite trigger that forces an import failure to prove rollback. Windows cross-compilation is checked. The WinHTTP fixture test gained a loopback batch scenario; GUI assertions gained report/history/project-restart checks. An automated GUI file-dialog/import scenario is still pending. This increment was not submitted to CI and has no Windows runtime acceptance yet.
The separate baseline CI artifact passed on Windows Server 2022 and 2025; that does not substitute for clean Windows 10/11 acceptance or for this increment's runtime tests.
