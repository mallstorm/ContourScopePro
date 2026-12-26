# Windows checkpoint · 2026-12-14
Android reference: 1.10.18 / Actions build 279 / a3d5ae41541ba47e83f86b862e1436d9246c4050.
Working directory: desktop/windows. Branch: desktop/windows-port.
Android files, package, signing keys, main and releases are unchanged. No release was published.

## Verified Windows CI baseline
Exact tested commit: 8e76d2140037ccb002118c7afa7555e2abdad5b5.
Run: https://github.com/mallstorm/ContourScopePro/actions/runs/49341037643
Both windows-2022 and windows-2025 jobs passed MSVC x64 static-CRT compilation, all three CTest groups and unsigned ZIP packaging.
- 78 domain/store assertions, including Android HTTP-rule fixtures.
- 23 real Windows loopback assertions: HTTP 200/403/404/429/503, redirects and limits, literal marker, body budget, cancellation, untrusted TLS rejected.
- Contour.exe launched through its ordinary entry point. UI Automation switched four roots, set a target, confirmed ownership, ran a loopback diagnostic, observed a completed GUI task and closed cleanly. Screenshots are in CI artifacts.
- MSVC PE imports are 17 Windows system DLLs; no VC Redist, CLR/JVM/Node/WebView2 runtime import.
- Server 2022 ZIP SHA-256: ffa36b2d58edc0fe0a68d5c919788f646bbb08b071d345bbdbdda9406c335a60.
- Server 2022 EXE SHA-256: 38ec3a1952618912d1ec594902263f56861268cc5d314a5fff45f68c10a7df78.
- Authenticode: unsigned development artifact.
The owner explicitly authorized the corrective branch updates and Windows CI. The earlier publication denial was resolved for these corrections. COM header prerequisites, duplicate MSVC manifest, asynchronous DNS timeout/lifetime and viewport repaint were fixed in separate corrective commits.

## Local next portion · Windows 0.1.1-dev
This portion is separate from the tested remote baseline and has NOT been pushed.
- Loopback batch: 1..32 unique HTTP(S) literal targets in 127.0.0.0/8 or ::1, one probe at a time, 90-second group budget, cancellation and per-target reports. Public/DNS-named targets and invalid mixed lists are rejected before execution.
- Parent/child history is checkpointed transactionally. Repeated checkpoints update child slots rather than duplicate them. Active groups protect their reports from deletion.
- History pages contain at most 100 rows; project pages at most 50. Project metadata and child reports open inside Contour.
- SQLite schema 2 preserves schema-1 data and takes a native snapshot before migration. Startup interruption recovery includes unfinished records beyond the newest 1000 rows.
- Android v14: immutable preview followed by explicit confirmation, then one append-only transaction for sanitized project metadata and historical HTTP facts. Repeated sanitized records are idempotent. Credentials, URL path/query, notes/tags, page bodies, headers, profiles, preferences, TV and field records are excluded. Imported history is labelled historical, never a current Windows measurement. No imported profile/network action is started.
- Local regression: 83 existing checks + 53 batch/import/history checks passed on Linux. The latter includes cancellation, budgets, secret exclusions, SQLite fault-injection rollback, migration and paged recovery.
- Updated Windows x64 sources compile with llvm-mingw. The new batch/import GUI and extended GUI assertions have not been run on Windows. No local Windows host or Wine runtime was available.

## Remaining acceptance
This is development progress, not Portable Core, Portable Full or parity.
Clean Windows 10 22H2 / Windows 11 standard-user runs, DPI/zoom/Narrator/high contrast and performance measurements remain pending.
The bundled tunnel/UAC helper/driver, browser/PDF/RDP, full media/TV acceptance, other protocols and hardware-dependent matrix rows remain incomplete and visibly unavailable.
Signing and public distribution/licensing gates remain open. No hidden external fallback, driver install or system DNS/proxy/hosts/route change is implemented.
Next: run the local batch/import and media increments on an authorized Windows host; keep the new functional commits local until separately authorized for publication/CI.

## Local next portion · Windows 0.1.2-dev (parent 3379a3e7)
- Implemented an optional native IMFMediaEngine module, not an external-player launch: read-only local IMFByteStream, embedded video HWND, explicit play/pause/seek, per-player volume, close/reopen and an explicit path-free observation report.
- Engine and video HWND survive tab switches and UI rebuilding. File-generation callbacks reject stale events. Native first-frame is separate from ready/playing; a successful API call never fabricates a decoded frame.
- Lazy System32 Media Foundation loading has no static MF import. Missing optional APIs show unavailable. No decoder/driver was downloaded or installed; no network playback input is exposed.
- Container preflight: WAV/MP3/MP4 only, bounded 64 KiB prefix, 2 GiB file budget, no URL/UNC/ADS input or mapped remote drives. It identifies containers, not decoder validity or network isolation.
- Passed Linux portable CTest: 3/3 groups (83 domain/store + 53 batch/import/history + 35 media checks + 4096 malformed-prefix cases). All Windows x64 application and test EXEs cross-compiled. Native Windows media/GUI entry tests were added and cross-compiled, NOT executed.
- Media address/undefined-behavior sanitizer run passed with leak scanning disabled; LeakSanitizer is unsupported under this host’s ptrace environment.
- No local Windows/Wine runtime was available. Existing CI success for 8e76d214 does not validate this local code. Playback, video first frame, Windows N behavior, audio devices, Win10/11 and DPI/performance are still pending.
- Process binding/capture and Direct→Smart DNS remain unimplemented: a verified signed routing backend and a Windows lab to prove traffic/rollback are missing. Continued the expressly authorized genuine native media fallback. System DNS/proxy/hosts/routes remain untouched.
- New functional work stays LOCAL ONLY. No push, CI dispatch, main/release/signing change. See docs/MEDIA-STEP3.md and the next checkpoint receipt/ZIPs for exact commit and artifact hashes.

## Local design continuation · Windows 0.1.3-dev
Base: saved media checkpoint 64231daf. Reviewed all four approved 1336×768 design images from revision 4, not the rejected Atlas mockup. No Android, main, release, signing or external routing changes.
- Overview keeps the direct-route card, connection and active task cards at both compact and wide widths. Added short tile descriptions and moved quick launch onto one row.
- Tools uses one-line search, category chips and the approved two-column grouping when space allows. Capability availability is still shown inside, no placeholders are presented as functional.
- Tasks shows the selected task separately, with actual progress and in-app report access. Compact windows stack the detail and list. No fabricated progress or example task is rendered.
- Data places projects next to the real SQLite usage card, opens projects directly, retains backup/import/media and stacks cards on small widths.
- Light/dark/high-contrast roles remain distinct. Keyboard/invocation paths stay native. Added width-transition regression and extended the Windows smoke to exercise compact views and persisted in-app browsing.
- Portable unsigned cross-build only for this increment. Native GUI smoke, display fidelity, Media Foundation and Windows 10/11 acceptance require a Windows runtime. PDF, system tunnel and per-app routing remain outside this checkpoint.

## Local workflow continuation · Windows 0.1.4-dev
Based on the 0.1.3 four-screen visual pass. This increment connects the design surfaces to working flows instead of adding sample data.
- Overview has the approved route-card visual treatment and a local connection label. Adapter type is inferred only from the active interfaces with a configured gateway (Windows GetAdaptersAddresses with GAA_FLAG_INCLUDE_GATEWAYS). It does not claim internet access, infer the route chosen by an arbitrary application, probe a remote endpoint, or alter Windows DNS.
- Quick launch accepts bare domains such as example.com, normalizes them to HTTPS and opens an explicit check preview. Literal standalone IP/CIDR opens the subnet tool. Explicit HTTP(S) preserves the entered path; no request is sent before ownership confirmation. Unsupported profile links are not forwarded, displayed or written to disk and are immediately cleared from the app field.
- Tools opens a compact two-pane site-check form without an external browser. Task cards use the same result model as the in-app report, and scroll moves existing controls rather than re-creating them. Frequent display refreshes from the worker are coalesced.
- Tasks opens an in-app report with an explicit finding and a list of observed DNS/TCP/TLS/HTTP or local stages; raw diagnostics remain available under Technical details. HTTP access denials and rate limiting remain server responses, not a blocking diagnosis.
- Data distinguishes launch history from finished top-level reports using database-side filtering. Batch children remain accessible in the parent report. Projects open a named details view backed by SQLite. Backup/import and the separate local player are retained.
- Browser, PDF, system tunnel and per-app routing are not implemented in this build. No new GitHub push, release, signing or Android modification is included.
- Microsoft IP Helper API reference: https://learn.microsoft.com/en-us/windows/win32/api/iphlpapi/nf-iphlpapi-getadaptersaddresses

## Windows 0.1.5-dev — 26.12.2026, compact tray-first shell
Reference Android release: v1.10.36 (308), cff8a9ce8f1976febe926c4c49a1bd5d9762871f. Approved visual concept: compact 660×520 DIP at 1366×768, graphite, warm beige, green accents, vertical navigation. Existing native C++20 shell, diagnostic workflows, SQLite and media entry retained. Main Android branch is untouched.
- Sidebar exposes navigation to real existing features and their explicitly unavailable states, plus the four original roots. No illustrative routes, traffic, or service metrics are presented as live data.
- Real notification-area icon, single-click toggling (mouse and keyboard), explicit context-menu exit, hide on close/minimize while icon registered. The process and task remain alive when hidden; icon restarts after Explorer. Tray open uses the tray monitor work area. If notification registration fails the normal close path remains usable.
- Native media: removed redundant reload after byte stream open; hypothesis for native ERROR_FILE_NOT_FOUND on baseline CI 49376066272. Test remains mandatory.
- Windows CI required for all regressions, actual tray and display acceptance on Windows 10/11 pending.
- Next: implement route domain/config with actual bundled native core, signed system tunnel and per-app identity; source scan/Smart DNS/DPI, followed by diagnostics and network tools, isolated browser/Tor/I2P, protocols/media/TV and complete import. Android API-specific camera/phone/radio features require Windows hardware equivalents, not simulated outputs.

### CI 7 and media corrective cycle
Run 51998514703 compiled on Windows Server 2022/2025; 7/9 tests passed on both, including the revised native UI entry/compact layout and diagnostic workflow. Two media tests remain failing. Removing the byte-stream reload changed ERROR_FILE_NOT_FOUND (0x80070002) to MF_E_CANNOT_CREATE_SINK (0xC00D36FA). WAV/MP3 now explicitly use audio-only Media Engine without video HWND. If and only if native sink creation reports this exact error and independent Core Audio enumeration succeeds with zero active playback devices, the endpoint is recorded absent, not decoded or passed; native test reports conditional skip. Other errors remain failures. GUI test now sets the actual filename EDIT via marshalled Win32 messages rather than cross-process CDM_SETCONTROLTEXT (WM_USER payload). It checks the filename and closure of dialog and status via WM_GETTEXT. The physical playback gate remains open; no release accepted on a skipped test. Sources: https://learn.microsoft.com/en-us/windows/win32/api/mfmediaengine/ne-mfmediaengine-mf_media_engine_createflags and https://learn.microsoft.com/en-us/windows/win32/api/mmdeviceapi/nf-mmdeviceapi-immdeviceenumerator-getdefaultaudioendpoint .

## CI 8 — подтверждённая компактная оболочка
CI 51999063282: Windows Server 2022 и 2025 успешно скомпилировали и упаковали новый unsigned development ZIP. Семь из девяти тестовых групп прошли на каждой системе. Два медиа-теста корректно пропущены при недоступном аудио-выходе; не выдавать это за проверку воспроизведения. Физические тесты Windows 10/11 остаются.

## Сетевой этап — локальный Xray
Подробная сверка функциональности Android: docs/ANDROID-1.10.36-PARITY.md. Официальный Windows x64 Xray 26.7.28: архив SHA256 c7172078fca4711bcd92a4774dcd1822544579c58816197575c47533317fd8d1, исполняемый файл SHA256 1d9674327972a21afd4c906a7a72bb0856935aa9e0227c87f34f03d11a88bddf. Архив и вложенный хеш подтверждены фактической загрузкой. Сборка включает только xray.exe, базы и лицензию; Wintun не устанавливается и не пакетируется. Контроль SHA-256 также перед запуском. Дочерний процесс Job Object, явный список наследуемых стандартных дескрипторов, конфигурация передаётся по закрываемому stdin (не запись на диск), лог отключён. Loopback TCP только, случайный пароль, статус подтверждается PID слушателя. Поддерживаются direct, SOCKS5, HTTP CONNECT, VLESS TCP/TLS (без игнорирования неизвестных параметров и отключения TLS); остальные форматы явно неподдерживаемые. Нет автопереключения на direct.
- Локальный прокси доступен через Маршрутизация → Локальный прокси Xray. Реальные операции запуска/остановки, копирования адреса, статус в трее; внешние приложения пока требуют явного SOCKS5, системной маршрутизации нет.
- Локально GCC C++20: тесты формата и построения конфигурации прошли. Windows CI должен выполнить реальные HTTP-запросы через один и два локальных экземпляра Xray, отрицательный тест без пароля/при исчезновении upstream, остановку, GUI с реальным ядром.
- Следующее: результаты CI, при необходимости исправление; полноценные профили (DPAPI и подписки), мониторинг, системный туннель с идентичностью процесса и независимая проверка.

### CI 9: исправление компиляции
Run 52002531909: обе Windows-сборки остановились в тесте шлюза C2064/C2660. LoopbackFixture::port является полем, не функцией. Исправлено обращение; сами требования теста без изменений. Повторный CI обязателен.

### CI 10 и защищённые серверные профили
Run 52005410009, commit fe6a8e84: обе ОС компилируют; реальный Xray-аутентифицированный SOCKS5 и HTTP через два ядра, остановка и отсутствие direct fallback прошли на обеих ОС. Server 2022: 9 прошли, 2 медиа пропущены из-за отсутствия аудиоустройства. Server 2025: 8 прошли, 2 медиа пропущены, GUI вернул UIA_E_ELEMENTNOTAVAILABLE (0x80040201, уничтоженный control во время rebuild). Тест получает свежий control по ID/имени только после явно stale-provider; ни один успешно посланный клик не повторяется, проверки результатов сохранены. https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-error-codes
- Новый раздел сохранённых профилей шлюза: явное сохранение/подключение/удаление, проверка формата, устранение дублей. DPAPI пользователя Windows, запрет UI DPAPI, зашифрованная запись SQLite; ключи не помещаются в историю и не кэшируются в UI по смене страницы. Перенос базы на другой Windows обычно требует повторного импорта профилей. В случае повреждения ciphertext данные не перезаписываются. Независимый native DPAPI тест: повторное открытие БД, отсутствие открытого ключа, дубль, удаление, защита от перезаписи повреждённой записи. UI тест сохраняет тестовый профиль через настоящее поле ввода. https://learn.microsoft.com/en-us/windows/win32/api/dpapi/nf-dpapi-cryptprotectdata
- Требуется CI 11; следующий этап: подписки и расширенные транспорты VLESS (включая REALITY, WS, gRPC), серверный сканер, затем системный туннель/per-app. Основная ветка Android и релизы не менялись.

### CI 11 — хранение профилей подтверждено, GUI требует коррекции
Run 52005847873: обе платформы собраны, windows-protected-profiles и windows-real-xray-gateway прошли на обеих. По 9 из 12 тестов прошли, 2 медиа условно пропущены, GUI не дождался окна подтверждения сохранения. Факт сохранения через GUI ещё не заявляется. Вместо отдельного модального подтверждения введено устойчивое сообщение на странице, в том числе конкретная ошибка сохранения; тест требует и реальное сообщение об успехе, и фактическое появление нового профиля в списке, сохраняет снимки при ошибке. Профиль и пароль синтетические. Следующая сборка проверяет это через реальную кнопку.

### CI 12 — подтверждённое хранение профилей через настоящий интерфейс
Run 52006420652, commit ada436c2: обе Windows Server 2022/2025 успешно собраны и упакованы; 10 из 12 тестов прошли на каждой, 2 media условно пропущены из-за отсутствия активного аудио-выхода. Реальный GUI сохранил синтетический профиль через кнопку и показал его в списке, native DPAPI и Xray прошли. Готовая только промежуточная developer сборка; не релиз и не системный VPN.
### Расширение VLESS
Поддержка строгих ссылок TLS: TCP/RAW, WebSocket, gRPC, HTTPUpgrade, XHTTP; REALITY: TCP/RAW, gRPC, XHTTP. Поддерживаемые поля SNI, fingerprint, ALPN, transport host/path, gRPC service/authority/mode, XHTTP mode, REALITY key/short ID/spider path; неизвестные, небезопасные и несовместимые сочетания отклоняются, сертификатная проверка TLS не отключается. UUID, порт, duplicate query, key encoding, параметры flow проверяются; метка UTF-8 после # не участвует в соединении. Сверено с pinned source https://github.com/XTLS/Xray-core/tree/v26.7.28/infra/conf и https://github.com/XTLS/Xray-core/discussions/716.
- Linux GCC с фактическим domain.cpp: regression + 8 синтетических конфигураций приняты Xray 26.7.28 run -test; официальный Linux архив digest SHA256 8195d909f1109b8f3d99eefe401a3c451d7bf4af71f24d3815420f77e5dd2a40 подтверждён фактической загрузкой. Через настоящий SOCKS5 -> VLESS TLS -> локальный Xray сервер -> локальный HTTP endpoint получены реальные HTTP 200 и контрольное тело для всех пяти TLS транспортов. Изолированный временный сертификат, без системной установки; точное разрешение 127.0.0.1/32 и порта тестового сервера задано только в тестовой серверной конфигурации, остальное блокируется. REALITY пока проверен только config, без handshake. gRPC/WebSocket/HTTPUpgrade оставлены для совместимости с существующими ссылками (ядро помечает их deprecated, предпочитает XHTTP). Добавлены окна CI для core config и живых TLS тестов. Следующие этапы: подписки, сканирование профилей, наблюдение, далее подписанный Windows туннель и приложение-ориентированная маршрутизация.

### CI 13 — VLESS Windows
Run 52007035059, 8fc2a104: компиляция и упаковка успешны на Windows Server 2022 и 2025. По 12 из 14 тестов прошли, 2 медиа корректно пропущены по отсутствию аудиоустройства. windows-xray-transport-configs (8 конфигов) и windows-xray-tls-transports (5 реальных HTTP-передач через VLESS TLS) прошли на обеих системах. REALITY остаётся проверкой конфигурации, без handshake.
### Импорт подписок
- Поддерживаемые форматы ссылок, построчный список, обычный и URL-safe Base64; UTF-8/BOM, повторы, недопустимые записи, известная заглушка «Ошибка импорта ключа», размеры до 1 МиБ и 4096 входных строк. Поддерживаемые VLESS/SOCKS/HTTP сохраняются через общий DPAPI в одной транзакции (до 256 личных профилей), невалидные не добавляются. Нет автоактивации или автозагрузки подписок.
- Нативный HTTPS через WinHTTP в отдельном отменяемом рабочем потоке; стандартная TLS-проверка, без передачи cookie/автоаутентификации, не более трёх same-origin HTTPS redirect; иные origins отклоняются. URL и ответ не заносятся в историю или журнал, ошибка не содержит URL. Пользователь явно запускает импорт; результат показывает добавленные/дубли/отклонённые. https://learn.microsoft.com/en-us/windows/win32/winhttp/option-flags
- Windows тесты: parser regression, DPAPI atomic batch/repeated import, GUI paste import via ordinary controls, собственный локальный HTTPS fixture (на одноразовом CI runner сертификат временный, удаляется; production не меняет trust store). Проверка WinHTTP untrusted rejection, valid HTTPS, same-origin redirect, cross-origin rejection, response budget, HTTP reject. До CI 14 это реализовано, а не подтверждено. Следующее: проверка реального выхода каждого профиля, сканер, балансировка/резервы, системное туннелирование. Android main не меняется.

### CI 14 — импорт списка и GUI подтверждены; HTTPS fixture требует исправления
Run 52008372170: на обеих ОС компиляция успешна; 13 из 16 прошли (включая parser, DPAPI batch, UI paste + отображение реальных счётчиков), 2 media пропущены, 1 HTTPS fixture превысил 120 секунд после успешного отклонения недоверенного сертификата (WINHTTP 12175). Гипотеза: certutil -user -addstore Root ожидает системное подтверждение. Тест ограничивает выполнение certutil, использует только ephemeral GitHub Actions VM, machine Root вместо current-user, удаляет ровно этот сертификат; обычный ПК не меняет trust store, лишь проверяет отрицательный TLS и пропускает positive fixture. Не отключаем TLS validation. Повторный CI обязателен.
### Сканер сохранённых серверов
- Отдельный экран отделён от сканера портов; проверка всех сохранённых профилей по заданному HTTP(S) URL и ожидаемому HTTP-коду (по умолчанию HTTPS gstatic 204). Реальный запрос по отдельному Xray, authenticated HTTP ingress только 127.0.0.1, случайные учётные данные, WinHTTP proxy credentials, explicit proxy без fallback. Проверка PID слушателя, TLS системная, редиректы выключены, время до HTTP ответа отдельно от запуска Xray. Профили проверяются последовательно для слабого ноутбука, отмена, статус и сортировка по реальному времени ответа. Выбор проверенного профиля повторно проверяет неизменность сохранённого профиля. Не меняет существующий системный или локальный маршрут до явного подключения. Цель HTTP/HTTPS указана пользователю, результат не объявляется ICMP ping или глобальной доступностью. Только рабочие после точного ожидаемого кода. https://xtls.github.io/en/config/inbounds/http.html ; https://learn.microsoft.com/en-us/windows/win32/winhttp/authentication-in-winhttp
- CI тест: фактический локальный HTTP fixture через прямой и через два Xray с SOCKS5 upstream, отклонение HTTP 403, запрет direct fallback при остановленном upstream, отмена. GUI подтверждает реальный отдельный экран. Предварительные результаты CI 15 ещё не получены, Android main и релиз не изменены. Далее: HTTPS проверка профилей, параллелизм, источники списков, Smart DNS и системная маршрутизация.
