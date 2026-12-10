# Аудит веток ContourScopePro

- Снимок: 2026-12-10 UTC. Репозиторий `mallstorm/ContourScopePro`.
- `main`: `c246da2eef8654f289c5f9c7d3e9d10bc73191e2` (1.10.4).
- База работ: `19673a7e330cfa55642448bc90bae61e3b7faffb` (1.10.11, последняя линия исправлений с локальным браузером). `main` не меняется.
- `git fetch --all --tags`: 49 веток, 28 тегов. Столбец «вперёд/позади» показывает отношение к базе. Это инвентаризация истории, не сборка каждой исторической ветки.
- Найдены существующие встроенные Tor (процесс), i2pd (JNI в другом процессе), отдельные профили браузера, SOCKS5/HTTP, DNS, VPN, Xray/sing-box и маршрутизация. Ветки браузера и сетевых сервисов уже в истории выбранной базы. Реализации остальных кандидатов не найдены по дереву и истории соответствующих модулей.
- `AGENTS.md` в дереве снимка отсутствует. Проверены README, Gradle, workflow сборки и `third_party/anon/NOTICE.md`. Теги: beta, beta-keyhub-exhaustive, beta-singbox, beta-singbox-vpn, beta-uce, beta-v2, beta-verified-keys, latest-build, v1.0.0, v1.1.0, v1.10.0, v1.10.1, v1.10.2, v1.10.3, v1.10.4, v1.2.0, v1.3.0, v1.4.0, v1.4.1, v1.4.2, v1.5.0, v1.6.0, v1.6.1, v1.7.0, v1.7.1, v1.8.0, v1.8.1, v1.9.0

| Ветка | SHA | Вперёд/позади | Решение | Последний коммит |
|---|---|---:|---|---|
| `backup/pre-radio-satellite-20261127` | `a95adf697d480cb42f93c799218e047c05f94332` | 0/209 | В истории базы; повторно не переносилась | Ключи: стабильность — работа в фоне, лимиты памяти и нагрузки, режимы Щадящая/Обычная/Максимум |
| `backup/pre-radio-survey-20261127` | `a95adf697d480cb42f93c799218e047c05f94332` | 0/209 | В истории базы; повторно не переносилась | Ключи: стабильность — работа в фоне, лимиты памяти и нагрузки, режимы Щадящая/Обычная/Максимум |
| `backup/pre-uce-20261130` | `25414230ccd0fdd11f677a67ba7a65a399061f24` | 0/194 | В истории базы; повторно не переносилась | Improve app navigation, tool discovery, and reliable exports |
| `baseline/alpha37` | `1799c35a6d00523d06cb957543b9585c3094c0ee` | 0/325 | В истории базы; повторно не переносилась | Restore SiteScope Pro 0.39.0-alpha37 sources (unmodified snapshot) |
| `ci-logs` | `e97bc20eb93300131c491abea30e37e7e7f341ba` | 1/344 | Сборочная/отчётная ветка, не источник для слияния | CI log for 381db957d285531dd0705a096ae681c74699b088 |
| `ci-logs-keyhub-exhaustive` | `677b37605b9c4d3d22faa5ab2b45ec822fff6629` | 1/344 | Сборочная/отчётная ветка, не источник для слияния | CI log for b8580fd07fade7792863c57319a3d12cc44ef67e |
| `ci-logs-singbox` | `491ad8b385a90ce5bc4bb66b4e75f34a5576d71a` | 1/344 | Сборочная/отчётная ветка, не источник для слияния | CI log for cca7fe92cb04e5f640568ba921fcca9cff20d863 |
| `ci-logs-singbox-vpn` | `5483d32ce7a14a5114c0f0f28d655e50643d87a3` | 1/344 | Сборочная/отчётная ветка, не источник для слияния | CI log for 410aa7ca308f73f6fb094675410e8b9d9d63766b |
| `ci-logs-uce` | `19fa08c08feb6f19f9bd08088d46fe4f97e18947` | 1/344 | Сборочная/отчётная ветка, не источник для слияния | CI log for ad722932467c44635d4c48cedf00744f0be6e6cc |
| `ci-logs-v2` | `107bde8762214a501ee998e4b087a0b55578eb0f` | 1/344 | Сборочная/отчётная ветка, не источник для слияния | CI log for a95adf697d480cb42f93c799218e047c05f94332 |
| `ci-logs-verified-keys` | `6b4917a52069aba7dd46557f8d32a0d017c7722a` | 1/344 | Сборочная/отчётная ветка, не источник для слияния | CI log for 9b2cc6d6d0dda33b6011fa04a28cba1254b1418d |
| `ci-xray-lib` | `0d896ddf91738f90c5e010bfe079d275531bee57` | 1/344 | Сборочная/отчётная ветка, не источник для слияния | Xray library for 54d9dc0fe68dda028318a816e886944f3bfd3f43 |
| `docs/readme-refresh` | `f15145fef4da1df3c4698ce7bded00577906f0bf` | 1/326 | Документация | docs: refresh README |
| `feature/https-content-viewer` | `4e61b74e25fb8fdf45a86203819dc3265a2ddd94` | 0/249 | В истории базы; повторно не переносилась | build: bump beta36 for in-app HTTPS content viewer |
| `feature/https-quic-inspection` | `5ed0b820c3942f5be4130990cfc636dca77637da` | 0/256 | В истории базы; повторно не переносилась | build: bump SiteScope beta35 for HTTPS capture and QUIC inspection |
| `feature/keyhub-exhaustive-scan` | `b8580fd07fade7792863c57319a3d12cc44ef67e` | 0/151 | В истории базы; повторно не переносилась | Фикс компиляции комбайна |
| `feature/singbox-full-vpn` | `410aa7ca308f73f6fb094675410e8b9d9d63766b` | 0/172 | В истории базы; повторно не переносилась | feat(vpn): show real verified HTTPS status instead of green core-start false positive |
| `feature/singbox-multiengine` | `cca7fe92cb04e5f640568ba921fcca9cff20d863` | 0/180 | В истории базы; повторно не переносилась | docs(licenses): bundle upstream sing-box GPL notice and full license text |
| `feature/tls-inspector` | `1949c361ba7e38a224cc89a4c11d32228e977032` | 0/264 | В истории базы; повторно не переносилась | build: bump beta34 for TLS Inspector |
| `feature/universal-connection-engine` | `ad722932467c44635d4c48cedf00744f0be6e6cc` | 0/85 | В истории базы; повторно не переносилась | alpha31: keep stacked icons readable; document alpha30 and alpha31 |
| `feature/verified-key-hub-sources` | `9b2cc6d6d0dda33b6011fa04a28cba1254b1418d` | 0/189 | В истории базы; повторно не переносилась | fix(keys): remove dead feeds and add verified public HTTP SOCKS and VPN lists |
| `fix/audit-followup-1.10.8` | `f0a9be9f8004fa2e6df44c823550129ef03d89e9` | 0/3 | В истории базы; повторно не переносилась | Continue audit: validate OpenVPN, backups, site monitoring and server speed |
| `fix/audit-redesign-1.10.7` | `c679c854b9e9c36b963eda7323433c1d5c5716e3` | 0/4 | В истории базы; повторно не переносилась | Give Android release packaging heap headroom and cap workers |
| `fix/cloud-browser-widget-1.10.9` | `d16d60376dcc6c355f9b6009b632845f3c7fde88` | 0/2 | В истории базы; повторно не переносилась | Add separate Tor and I2P cloud browser consoles and Android home widget |
| `fix/local-browser-widget-1.10.10` | `19673a7e330cfa55642448bc90bae61e3b7faffb` | 0/0 | В истории базы; повторно не переносилась | Fix local browser cold start and pin a single launcher icon (1.10.11) |
| `fix/session-and-route-isolation` | `2bf59c76a5cc6b5ac04c5171f7047735dfb1c4b0` | 0/24 | В истории базы; повторно не переносилась | Measure scanner concurrency on client workers, not delayed loopback callbacks |
| `fix/unified-routing-ui` | `d033b4b0e57014a1348b86980c46cc8f589eb4ff` | 0/8 | В истории базы; повторно не переносилась | Wire shared app icons into route rows and verify the new picker visuals |
| `integration/radio-survey` | `25414230ccd0fdd11f677a67ba7a65a399061f24` | 0/194 | В истории базы; повторно не переносилась | Improve app navigation, tool discovery, and reliable exports |
| `main` | `c246da2eef8654f289c5f9c7d3e9d10bc73191e2` | 0/23 | В истории базы; повторно не переносилась | Release Contour Scope Pro 1.10.4 |
| `redesign` | `39b45f7efe4ff1ecf751fd9c53ab96024b88ec92` | 0/247 | В истории базы; повторно не переносилась | fix(https): correct Kotlin decoder body and result property |
| `redesign-v2` | `a95adf697d480cb42f93c799218e047c05f94332` | 0/209 | В истории базы; повторно не переносилась | Ключи: стабильность — работа в фоне, лимиты памяти и нагрузки, режимы Щадящая/Обычная/Максимум |
| `work/1.4.2` | `43f3dfee59b9447417f63bdb4a05800b8d330ff4` | 0/61 | В истории базы; повторно не переносилась | 1.4.2: тесты SafeHttp под новые правила редиректа |
| `work/ads-watch` | `aafde6a3bfba86fd1baecc26ec9fce35789e0ce3` | 0/42 | В истории базы; повторно не переносилась | 1.8.0: тесты на Robolectric |
| `work/arch-1-cleanup` | `dfedab2a59e4fe6653ac3001ba4601aac446e6c6` | 0/80 | В истории базы; повторно не переносилась | 1.1.0, этап 1: удалён недостижимый слой старых Java-экранов (25 классов), матрица замен |
| `work/arch-2-vpn` | `8748ea40b9772fe769e52415e5e2ebd78ffed31c` | 0/78 | В истории базы; повторно не переносилась | 1.2.0, этап 2: единый менеджер сеансов VPN, модель состояний, тесты переходов и точек запуска |
| `work/arch-3-layers` | `f81e5a6f29ea0fe899496b9ea30309ec1e2bc6ca` | 0/70 | В истории базы; повторно не переносилась | Этап 3: режимы Hosts в менеджере совпадают с сервисом |
| `work/arch-4-modules` | `56fea6c604c1adf59e9e088e93878e3f4ce104b5` | 0/67 | В истории базы; повторно не переносилась | Этап 4: свои источники ключей отделены от найденных, архитектурный документ и отчёты этапов |
| `work/autostart` | `9cdebb14c2440145e4f0dbdf8ab36a729b8e9be4` | 0/35 | В истории базы; повторно не переносилась | 1.9.0: attach в эффекте, не в remember |
| `work/contour` | `e8e58a10def1264b82377d4e498bf6f740728aa9` | 0/83 | В истории базы; повторно не переносилась | Pin the Robolectric SDK in the backup test |
| `work/data-hub` | `426fa92a8984419fb62a25af116df7da195d9510` | 0/60 | В истории базы; повторно не переносилась | 1.5.0: раздел «Данные» без дублей — вкладки Проекты, История, Отчёты показывают только своё; единый переключатель |
| `work/hosts-theme` | `21e6a4d235faeac5dfe83806f6c8a5f1a02a6019` | 0/57 | В истории базы; повторно не переносилась | 1.6.0: Hosts на Compose в стиле приложения; ползунок оттенка темы |
| `work/pin-xray-address` | `51393bbba9194d9016c605e3575e88f24932d466` | 0/41 | В истории базы; повторно не переносилась | 1.8.1: адрес сервера профиля Xray закрепляется, имя остаётся в TLS и Host |
| `work/route-checks` | `682caa50e54d1dfbc1c23f122a58b0750a2a3fe5` | 0/55 | В истории базы; повторно не переносилась | 1.6.1: порядок параметров heal |
| `work/smooth-shade` | `27b7e7d3fd9788054ddeeee69b15818606b42901` | 0/45 | В истории базы; повторно не переносилась | 1.7.1: порог ошибки на средних фонах |
| `work/socks4-app-routes` | `2287685fb6d4e088edf4556cf9d78961a5dbd54c` | 0/64 | В истории базы; повторно не переносилась | Счётчик скрытых учитывает непроверенные; состояние маршрутов вынесено в отдельный файл |
| `work/subs-import` | `381db957d285531dd0705a096ae681c74699b088` | 0/29 | В истории базы; повторно не переносилась | Подписка в формате Xray JSON: каждый конфиг становится сервером (1.10.3) |
| `work/theme-slider` | `2811f442809d8e240d4ef105f7171003652638ce` | 0/53 | В истории базы; повторно не переносилась | 1.7.0: константа теста |
| `work/tls-inspector-decrypt-status` | `4521a2fd0d5dd10075bc75c74e458a76150f266b` | 1/60 | Отдельные изменения TLS; вне задания, не переносились | TLS-инспектор: статус расшифровки по каждому соединению |
| `xray-hot` | `54d9dc0fe68dda028318a816e886944f3bfd3f43` | 0/87 | В истории базы; повторно не переносилась | Fix the plan check |
