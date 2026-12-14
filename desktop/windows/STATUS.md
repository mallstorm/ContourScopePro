# Windows port checkpoint · 2026-12-14
Base: Android 1.10.18 / build 279 / a3d5ae41541ba47e83f86b862e1436d9246c4050.
Branch: desktop/windows-port. Android sources, signing and release workflow are untouched.

Implementation in progress; this is a development build, not Core/Full acceptance or parity.
- Final revision 4 and four approved dark PNGs reviewed. Atlas is excluded.
- C++20 Win32/Direct2D/DirectWrite source exists, native controls with UI Automation, four roots and independent input state, tray, themes, DPI and zoom.
- Implemented diagnostic path: preview and ownership confirmation, direct Windows DNS/TCP/Schannel+WinHTTP, explicit HTTP/rule outcomes, bounded bodies/redirects/timeouts, cooperative cancellation, in-app text report and redacted offline HTML export.
- SQLite statically linked, WAL + transactions, startup interruption recovery, project/settings/report persistence, consistent backup, read-only fallback.
- IPv4/IPv6 subnet rules, bounded splitting/VLSM and WGS84 satellite calculation ported.
- All 28 Android tool entries are represented with explicit available/partial/unavailable reasons.
- Android backup v14 has a bounded, non-mutating section preview; restore is not implemented.
- System tunnel, browser, PDF renderer, media, RDP and other protocol modules are not claimed. No external fallback or system network changes exist.

Verification: domain/store compilation started on Linux with official llvm-mingw Clang targeting Linux. Windows cross-build and MSVC/GUI CI are next. Do not interpret source presence as device acceptance.
Next: complete compiler checks; run Windows loopback/GUI fixture tests; capture CI evidence; then continue missing matrix rows.

MSVC correction checkpoint: Windows SDK COM prerequisites are included explicitly before UI Automation in the app and GUI test. Owner authorized this correction in desktop/windows-port and Windows CI on 2026-12-14. Runtime results will be recorded after the new run. This commit contains only the header correction and this status note; local parity work is kept separate.
