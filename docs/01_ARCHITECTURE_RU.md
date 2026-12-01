# Архитектура Contour Scope Pro 1.4.0

Одно Android-приложение без собственного серверного бэкенда: Kotlin (Jetpack Compose) и Java, нативные ядра Xray (libv2ray), sing-box, byedpi, i2pd, Tor. Пакет `ms.contour.scope`, minSdk 28, targetSdk 36, arm64-v8a. R8 выключен: нативный код вызывает Java-классы по именам.

## Модули Gradle

```
:app ──► :core:ui ──► :core:common
 ├────► :core:common
 ├────► :core:network
 └────► :core:storage
```

| Модуль | Содержимое |
| --- | --- |
| `:core:common` | `core`: адреса экранов, разбор умной строки и подсетей, центр задач, журнал отчётов, экспорт документов |
| `:core:ui` | `design` (тема, общие элементы), `nav` (`AppState`, вкладки и переходы) |
| `:core:network` | `network`: `SafeHttp`, `AddressGuard`, `Socks5` |
| `:core:storage` | `storage`: `SecureStore` (Android Keystore) |
| `:app` | всё остальное: VPN, разделы, оболочка, нативные библиотеки, ресурсы, манифест |

Библиотечные модули настраиваются плагином `contour.android.library` (`build-logic`), версии — в `gradle/libs.versions.toml` (зависимости `:app` пока заданы строками). `:vpn` и `:feature:*` не выделены: см. «Известные долги».

## Пакеты внутри `:app`

| Пакет | Назначение |
| --- | --- |
| `ui` | оболочка: вкладки, `ToolActivity`, сборка экранов. От неё никто не зависит |
| `vpn`, `vpn.session` | настройки и инструменты VPN; менеджер сеансов |
| `uce` | движок маршрутизации, маршруты по приложениям |
| `keys` | сбор и проверка ключей |
| `dpi`, `anon` | обход DPI; Tor и I2P |
| `tv`, `ip`, `ipintel`, `site`, `net`, `wifi`, `radio`, `satellite`, `client`, `proto`, `scan`, `data` | разделы |
| корневой (Java) | компоненты манифеста, хранилища и движки, ещё не разнесённые по слоям |

`App.kt` — место сборки приложения.

## Правила зависимостей (проверяет `ArchitectureTest`)

- от `ui` не зависит никакой пакет;
- `core`, `network`, `storage` не зависят от других пакетов проекта; `nav` и `design` — только от `core`;
- `vpn` зависит только от нижних слоёв и корневого пакета;
- связи модулей Gradle соответствуют схеме выше;
- взаимные зависимости, прямые сетевые вызовы и файлы длиннее 800 строк перечислены в baseline; списки могут только сокращаться.

## VPN

Системный VPN-слот один. Исполнители — `HostsVpnService` (режимы Hosts, Xray, sing-box), `uce.AppRouteService` (маршруты по приложениям), `dpi.DpiVpnService`. Запуск и остановка — только через `vpn.session.VpnSessionManager`; он не ссылается на классы сервисов (имена и команды — `VpnContract`). Подробности и таблица переходов — [arch/vpn-sessions.md](arch/vpn-sessions.md).

```
IDLE → AWAITING_CONSENT → STARTING → ACTIVE ⇄ SWITCHING
                              │          │
                              ▼          ▼
                            ERROR     BLOCKED → STOPPING → IDLE
```

BLOCKED — трафик удерживается защитным туннелем; ошибка сама не открывает прямой выход. Локальные прокси DPI, Tor, I2P и служба `UceService` слот не занимают.

## Сеть

Общий слой — `network.SafeHttp`: тайм-ауты, лимиты объёма, времени и перенаправлений, отмена, стандартная проверка TLS, запрет частных адресов для публичных источников на каждом переходе. Через него работают загрузка источников UCE и обход источников ключей. Ограничение: имя повторно разрешается самим `HttpURLConnection`, поэтому подмена DNS между проверкой и подключением не исключена. Остальные прямые вызовы перечислены в `ArchitectureTest` и [arch/stage-3-report.md](arch/stage-3-report.md).

## Данные

Базы (не объединяются): `contour_app.db`, `ip_intelligence.db`, `radio-surveys.db`, `dish-feeds.db`, `uce.db`. Секреты шифруются ключом Android Keystore (`SecureStore`, `uce.SecretBox`). Резервная копия — формат 14 (`BackupManager`), копии до переименования импортируются (`BackupLegacyTest`). Имена баз, настроек и ключей при консолидации не менялись, миграций не потребовалось.

SharedPreferences (имя — файлы, где оно встречается):

| Имя | Файлы |
| --- | --- |
| `anon_net` | AnonNet.kt, BackupManager.java |
| `browser_tabs` | AnonScreen.kt, WebClientActivity.java |
| `connection_profiles` | AppDatabase.java, BackupManager.java, ConnectionProfileStore.java |
| `connection_sessions` | ConnectionSessionStore.java, Database.kt |
| `contour_data_v1` | AppDatabase.java, BackupManager.java, DataStore.java |
| `contour_iptv` | BackupManager.java, TvStore.kt |
| `contour_secure_v1` | SecureStore.java |
| `contour_settings_v1` | SettingsStore.java, ThemePrefs.kt |
| `contour_tls_pins_v1` | TlsTrustStore.java |
| `contour_xray_profile_meta_v1` | XrayProfileStore.java |
| `contour_xray_profiles_v2` | XrayProfileStore.java |
| `device_inventory` | DeviceInventoryStore.java |
| `dish-install` | BackupManager.java, DishFeeds.kt, DishScreen.kt |
| `dpi_bypass` | BackupManager.java, DpiSearch.kt, DpiStore.kt |
| `dpi_ui` | DpiViewModel.kt |
| `hosts_manager_state` | DpiRuntime.kt, HostsVpnService.java, VpnContract.kt |
| `ip_recent` | BackupManager.java, IpViewModel.kt |
| `iptv_discovery` | SettingsStore.java |
| `keyhub` | KeyHub.kt, Migration.kt, UceEngine.kt |
| `net_monitor` | BackupManager.java, NetMonitor.kt |
| `network_scope_local` | NetworkScope.java |
| `protocol_router_preferences` | BackupManager.java, ProtocolPreferences.java, SettingsScreen.kt |
| `radio-options` | BackupManager.java, RadioScreen.kt, SurveyMapScreen.kt, SurveyService.kt |
| `radio-widget` | BackupManager.java, RadioOptions.kt, RadioWidget.kt, SurveyService.kt |
| `rdp_manager` | ClientActivity.kt |
| `report_log` | ReportLog.kt |
| `router_changes_v1` | RouterChangeJournal.java |
| `site_monitor` | BackupManager.java, SiteMonitor.kt |
| `speed_test` | BackupManager.java, SpeedEngine.kt |
| `ssh_manager` | ClientScreens.kt |
| `tool_routes` | ToolRoutes.kt |
| `tv_mask` | BackupManager.java, MaskSearchScreen.kt |
| `vpn_failover` | VpnScreen.kt |
| `vpn_rotation` | VpnRotation.kt |
| `vpn_settings` | BackupManager.java, Tunnel.kt |
| `wake_on_lan` | BackupManager.java, NetViewModel.kt |

## Сборка и подпись

CI «Build APK»: `testReleaseUnitTest lintRelease assembleRelease` по всем модулям, проверка APK `apksigner`, `aapt2`, `zipalign -P 16`, SHA-256 архива sing-box. Отчёт проверки APK прикладывается к релизу (сам шаг проверки сборку не останавливает). Ключ — только в секретах Actions.

## Как добавить раздел

1. Пакет раздела в `:app`; экран не ссылается на `ui`, переходы — через `nav.AppState` и `core.Screens`.
2. Подключение экрана — в `ui` (маршрут и пункт инструментов).
3. HTTP — через `network.SafeHttp`; для адресов не от пользователя `userProvided = false`.
4. VPN — только через `VpnSessionManager`.
5. Асинхронный код — корутины в управляемой области с отменой.
6. Запустить тесты: `ArchitectureTest` не допускает новых нарушений.

## Известные долги

- Транзитивный цикл зависимостей объединяет 14 пакетов `:app` вокруг корневого Java-пакета; прямых взаимных пар 6 (было 32). Пока он есть, `:vpn` и `:feature:*` нельзя выделить в модули.
- Структура `feature.<name>.(ui|domain|data)` и репозитории не введены.
- 13 файлов вне `network` открывают соединения сами; 7 файлов длиннее 800 строк.
- Часть экранов читает состояние VPN из сервисов и `hosts_manager_state`, а не только из `VpnSessionManager.state`.
