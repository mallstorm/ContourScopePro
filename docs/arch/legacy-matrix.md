# Матрица старого слоя (этап 1)

Все 25 классов: **решение «удалить»**. Восстановление: тег/коммит `dc50f56`.

Доказательство: на классы не было ссылок из Kotlin (кроме неиспользуемых импортов), из достижимых Java-классов, ресурсов и тестов; в манифесте они были объявлены без intent-filter и с `exported=false`. Строковых запусков по имени нет. Значит, в 1.0.0 пользователь не мог открыть эти экраны.

| Классы | Что делали | Где это в новом интерфейсе |
| --- | --- | --- |
| BaseContourScopeActivity, ClientUi, FeatureReadiness | каркас и вспомогательные элементы старых экранов | ui/ShellActivity, ui/Components |
| ProjectsActivity, HistoryActivity | списки проектов и истории | data/DataScreen |
| SettingsActivity | настройки сканера, резервная копия, сброс обработчиков | ui/SettingsScreen (BackupManager), ui/ScanTuningControls, client/ClientActivity (ProtocolPreferences) |
| IptvActivity | плейлисты, XMLTV, udpxy, SAP, проверка потоков | tv/TvScreen, tv/TvLanScreen, tv/Epg, tv/StreamChecker |
| SeoActivity, SearchMetricsActivity | аудит, обход, PageSpeed, Search Console, Вебмастер | site/SiteScreen, site/SiteViewModel (CrawlerEngine), site/MetricsScreen |
| IpIntelligenceActivity, IpEngineeringActivity, ProviderLookupPanel, NetworkEngine | IP/ASN, база диапазонов, провайдер, меню IP | ip/IpScreen, ip/IpDbScreen, ip/IpViewModel, ip/IpTools |
| ScannerActivity, DiscoveryActivity, InventoryActivity | сканер, обнаружение, инвентаризация | net/NetworkScreen, net/NetViewModel |
| ConnectionsActivity, ServiceActionActivity | сохранённые подключения и центр подключения | client/ClientScreens, client/ClientActivity, net/NetworkScreen |
| SshClientActivity, VncClientActivity, SnmpClientActivity, MqttClientActivity, OnvifClientActivity, NativeFileClientActivity, DlnaBrowserActivity | SSH/SFTP с ключом, VNC, SNMP, MQTT, ONVIF, FTP/WebDAV, DLNA | client/*, proto/Protocols, proto/Files |

Замены сопоставлены по группам функций (поиск по коду), а не построчно по каждой кнопке.

## Отступление от ТЗ

Для части мелких действий старых экранов прямой замены поиск не нашёл или она не подтверждена. Классы всё равно удалены, потому что эти действия были недоступны и в 1.0.0:

- просмотр журнала подключений (`ConnectionSessionStore` по-прежнему ведётся и входит в резервную копию);
- правка названия, тегов и заметок, закрепление и архив проектов из `ProjectsActivity`.

`MainActivity` оставлен как перенаправление. Каталог `legacy/` и старые документы не удалялись.
