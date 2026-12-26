# Contour Scope Pro · Windows development build
Native C++20 / Win32 / Direct2D / DirectWrite. Windows 10 22H2 x64 and Windows 11 x64 are the intended targets. This initial implementation is not Portable Core, Portable Full or accepted parity.

Build with Visual Studio 2022 C++ Desktop tools, Windows SDK and CMake 3.25+:
```powershell
cmake -S desktop/windows -B windows-build -A x64
cmake --build windows-build --config Release --parallel 2
python desktop/windows/scripts/test_windows.py windows-build Release
./desktop/windows/scripts/package.ps1
```
Dependencies are fetched at build time from pinned official URLs with SHA-256. SQLite and the CRT are static. Running the client needs no .NET/JVM/Node/WebView2/VC Redist. That property must still be verified on clean target Windows machines.

Unzip the development package into a writable folder and run Contour.exe normally. Data is in Data/ beside the EXE; --data-dir accepts an explicit absolute directory. In a protected folder the app offers read-only viewing and a folder picker. The app makes no startup network requests or system network changes.

Use Обзор → input your own URL → Открыть → review budgets/route and confirm ownership → Начать проверку. Reports open inside Задачи and Данные. The same app includes passive adapter/WLAN snapshots, IPv4/IPv6/VLSM calculation and satellite geometry. Ctrl+1..4 switches roots, Ctrl+K focuses input, Tab/Shift+Tab and Esc navigate. Settings include theme, zoom and window presets. Closing with an active task offers tray continuation or cancellation.

The current route is direct. No tunnel/UAC helper/driver, embedded browser/PDF/RDP or external-client substitution is implemented. A local-only IMFMediaEngine player has been implemented in source; its Windows runtime acceptance is pending. Each unavailable tool gives its reason. No captured HTTP body, password or subscription token is stored. HTML exports redact URL paths/queries and local endpoints. SQLite snapshots may contain local addresses; the UI explicitly previews that fact.

To stop: cancel the active task or use tray → Выход. No system DNS/proxy/hosts, adapter, service, startup entry or route needs rolling back because this build creates none. Back up Data/ before removing the portable folder.

See STATUS.md, docs/ACCEPTANCE.md, docs/IMPLEMENTATION.md and docs/DEPENDENCIES.md for exact coverage and outstanding acceptance.

Local 0.1.1-dev increment adds loopback-only batch diagnostics, transactional parent/child history and partial sanitized Android v14 restore. See docs/PARITY-STEP2.md and STATUS.md. The tested remote CI baseline and the unsubmitted local increment are tracked separately.

Local 0.1.2-dev adds Данные → Локальный плеер, a native optional Media Foundation WAV/MP3/MP4 module with real COM playback controls and embedded video HWND. Source paths/media bytes are not stored. No URL/playlist/recording support. Playback has not been executed on Windows yet; see docs/MEDIA-STEP3.md. Missing optional Media Foundation must leave diagnostic startup usable; this still needs Windows N verification.

## Компактная оболочка 0.1.5-dev

Размер нового окна по умолчанию — 660×520 DIP. Боковое меню открывает разделы в том же окне. Тёмная тема использует графит и тёплый бежевый текст. Левый клик по значку в системном трее показывает или скрывает окно; закрытие и сворачивание оставляют задачи активными при доступном трее. Для полного завершения выберите «Выход» в меню значка. При недоступном трее обычное закрытие завершает приложение. Сетевой туннель, DPI и Smart DNS пока не реализованы; их нельзя считать активными по одному лишь макету. Эталон функциональности следующего цикла — Android 1.10.36 (308).
