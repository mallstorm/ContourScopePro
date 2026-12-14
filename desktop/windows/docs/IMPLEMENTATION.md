# Implementation supplement to approved revision 4
The unchanged final spec and four approved PNGs are in design/. The delegated instruction overrides its historical work/* branch suggestion: desktop/windows-port is based on a3d5ae41541ba47e83f86b862e1436d9246c4050, avoiding Android CI.

## Interfaces and invariants
- contour-domain owns URL/rule parsing, IPv4/IPv6/VLSM and WGS84 geometry, report serialization and bounded backup preview. Literal-marker/HTTP fixtures come from the exact Android SitePageStatusTest. Windows rejects excess subnet fields rather than silently ignoring them.
- contour-platform-win performs passive local snapshots and one bounded confirmed target at a time. No network calls occur in paint. DNS candidates, an independent TCP connection and WinHTTP's observed peer are separate facts; Windows' actual resolver server is not claimed. The reported interface is a best-route snapshot, not proof of binding.
- contour-store owns SQLite, a single migration version, WAL, FULL synchronous writes and transactions. A queued/running persisted task becomes interrupted on restart. Successful measurement completion and service-rule success are distinct.
- contour-ui owns four per-root histories, per-page input values, scroll position, native keyboard semantics and UIA Invoke providers for painted native buttons. Native EDIT/checkbox controls expose Value/Toggle through system providers. Native report view is inert text, with a CSP-protected, escaped, redacted HTML export.
- Worker cancellation is cooperative between bounded Windows API calls. A blocking WinHTTP call may take up to the configured per-call timeout to return; immediate abort is not promised.
- Redirects are manual, max 5, same origin only. Cross-origin targets require a new preview and ownership action. TLS hostname/certificate checks remain enabled. Cookies and automatic authentication are disabled.
- Limits: URL 4096 bytes; HTTP body 2 MiB; default call timeout 3s / total budget 20s checked between calls; Android preview 64 MiB and depth 64; 100000 items per section array, 500000 parser events, 1 MiB per string, typed database/nested row containers; VLSM/split max 1024 rows.
- Android marker length is 160 UTF-16 code units. Initial Windows validation uses a stricter 160 UTF-8 byte cap. This deliberate difference is visible and not parity.
- No raw HTTP bodies, URL credentials, paths/queries or marker contents are written into diagnostic reports. Export redaction also hides local adapter/DNS/TCP context. A native SQLite backup is a local snapshot that may include local addresses; its dialog states this.
- SQLite data is portable; credentials are not implemented. DPAPI migration is pending, so no invented password portability is promised.

## Next implementation order
1. Complete native Windows compiler and GUI-entry tests; inspect screenshots against four approved images, then clean Win10/11 DPI/Narrator acceptance.
2. Extend core: IPv4/IPv6/ICMP trace, bounded site batch/crawl, project/report lifecycle and transactional Android v14 restore with validated types.
3. Build one SessionManager/effective-route compiler and verified module supervisor with Job Objects. Add owner-SID IPC, ephemeral UAC and journaled rollback only after an authorized Windows lab is available.
4. Package signed supported Wintun/sing-box/Xray, then prove per-process TCP/UDP/DNS/IPv6 scenarios and failure recovery.
5. Complete embedded browser/PDF/media/RDP and protocol panels; no external-client fallback. Retain unavailable states until each protocol has its own test evidence.
6. Close all remaining matrix/hardware rows and signing/licensing gates; only then produce Portable Full and claim parity.

## Additional acceptance clarifications
A green build is evidence for that exact compiler/runtime host only. Windows Server CI cannot stand in for clean Windows 10/11, UAC refusal, WLAN/WWAN hardware, codecs or physical performance. Authenticode cannot be fabricated without an authorized certificate. No release key or paid service is requested by the current implementation.

Local increment 0.1.1 adds batch/history/schema2/partial v14 restore; see PARITY-STEP2.md for exact bounds and exclusions. It is not part of the proven 8e76d214 Windows CI baseline.

Local increment 0.1.2 adds a lazily loaded IMFMediaEngine local-file module; the engine/surface survive UI rebuilding, callbacks use generations and no source paths are persisted. MEDIA-STEP3.md adds concrete native runtime/GUI/video/N acceptance criteria and records the unresolved process-routing prerequisite.
