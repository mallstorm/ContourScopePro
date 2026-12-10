# Отбор альтернативных сетей (2026-12-10)

Различаем сопровождение upstream, ответ транспортного посредника, работу протокола и проверку на Android. В этой проверке ни один новый кандидат не подтвердил все критерии ТЗ; ни один не добавлен как работающая карточка.

| Сеть | Подтверждено по официальным источникам | Решение |
|---|---|---|
| Tor | [Security release 0.4.9.18](https://forum.torproject.org/t/security-release-0-4-9-18/22725), 3 декабря. В APK исходной линии 0.4.9.5; встроенный клиент активно используемой сети, но бинарник устарел. | Изменён lifecycle и HTTPS-проверка, обновление нативного движка и Android bootstrap не подтверждены. |
| I2P | [Java I2P](https://i2p.net/en/), [i2pd 3.0.0](https://github.com/PurpleI2P/i2pd/releases/tag/3.0.0), [Android](https://github.com/PurpleI2P/i2pd-android/releases). В репозитории i2pd 2.60.0. | Исправлена остановка при bootstrap; обновление JNI, 16 КБ и живые запросы Android не подтверждены. |
| Yggdrasil | [0.5.15](https://github.com/yggdrasil-network/yggdrasil-go/releases/tag/v0.5.15), октябрь; [Android](https://github.com/yggdrasil-network/yggdrasil-android/releases). | Активен; нет проверенной IPv6-маршрутизации и совместимости с Android VPN приложения. |
| IPFS | [Kubo 0.43.2](https://github.com/ipfs/kubo/releases/tag/v0.43.2), ноябрь, [Helia](https://github.com/ipfs/helia/releases). | Raw CID вернул 3 байта по HTTPS на одном шлюзе. SHA-256 содержимого совпал с multihash CID. Пробы пути CIDv0 и IPNS/DNSLink не завершили приёмку; это не собственный узел и не три рабочих сценария. |
| Hyphanet | [Fred](https://github.com/hyphanet/fred/releases), сентябрь 2026, это не новый Freenet. | Не проверены Android-движок, FProxy/FCP и публичные ресурсы. |
| Reticulum | [1.6.2](https://github.com/markqvist/Reticulum/releases), декабрь. | Активен, не IP-сеть. Не проверено взаимодействие с Android-узлом и приложениями LR. |
| GNUnet | [Официальный статус](https://docs.gnunet.org/latest/status.html). | Активный проект, не подтверждён готовый Android-движок с проверенным набором функций. |
| Nym | [Релизы](https://github.com/nymtech/nym/releases), декабрь. | Активен, совместное использование Android VpnService, учётные данные и SDK не проверены. |
| Lokinet | [Релизы](https://github.com/oxen-io/lokinet/releases), обновление bootstrap. | Не подтверждён Android-артефакт с работающим маршрутом. |
| Cjdns | [Upstream](https://github.com/cjdelisle/cjdns). | Не подтверждены поддерживаемый Android-движок и три публичных сценария. |
| ZeroNet | [История оригинального upstream](https://github.com/HelloZeroNet/ZeroNet/blob/py3/CHANGELOG.md), 0.7.1, июль 2019. | Исключён: недостаточно доказательств поддержки и работы оригинальной сети. |

Проверка IPFS из облачной сети через HTTPS, не на Android: raw
`bafkreif2pall7dybz7vecqka3zo24irdwabwdi4wc55jznaq75q7eaavvu`
на gateway.pinata.cloud дала HTTP 200 и байты `abc`,
SHA-256 `ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad`.
Для пути CIDv0 на ipfs.io получен HTTP 429; для IPNS `docs.ipfs.tech` ipfs.io дал 429 и Pinata 403. Это ограничения проверенных маршрутов, а не доказательство, что протокол не работает. Прочие HTTP-коды/тайм-ауты в зачёт не включены.
