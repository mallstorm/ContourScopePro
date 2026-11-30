# UCE: архитектура

Код: `app/src/main/kotlin/pro/sitescope/app/uce/`.

| Файл | Назначение |
|---|---|
| Model, Policy | протоколы, статусы, правила Dead, рейтинг, анонимность, расписание перепроверки |
| LinkParser, AddressGuard | разбор и дедупликация, экспорт, защита от внутренних адресов |
| Database, SecretBox | SQLite (10 таблиц `connection_*`), шифрование секретов ключом из Android Keystore |
| Sources | реестр источников, подписанные обновления, загрузчик с лимитами |
| ProxyClient | HTTP/CONNECT, HTTPS-прокси, SOCKS4/4a/5; TLS с проверкой имени и цепочки |
| TestTargets, Validator | тестовые ресурсы, диагностика массовых отказов, проверка реальным трафиком |
| Scanner | конвейер с ограниченными очередями |
| Rotation, ConnectionManager | резервный пул, ограничитель переключений, конечный автомат |
| Gateway, Transports | локальный шлюз, транспорты прокси и VPN |
| UceEngine, UceService, Migration, Config, Routes | сборка компонентов, служба и WorkManager, перенос данных, настройки, контракт маршрутов |
| UceScreen, Uce*Tab(s) | интерфейс Compose |

Повторно используются: разбор Xray-профилей, `XrayKeyValidator`, `SingBoxValidator`, `SingBoxRuntime` и `HostsVpnService` (второй VPN-сервис не создаётся). Room не используется: выбран `SQLiteOpenHelper`, чтобы не добавлять KSP.

Контракт маршрутов (`RouteResolver`) реализован и покрыт тестом, но остальные инструменты приложения к нему **пока не подключены**: их сетевое поведение не изменено.
