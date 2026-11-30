# UCE: формат источников

## Реестр (format 1)
```json
{"format":1,"version":2026113001,"sources":[{"id":"имя","name":"Название","url":"https://…","protocol":"http","period":60}]}
```
`protocol` — для строк без схемы; пусто — список полных ссылок. До 500 источников, только HTTPS. Обновление: файл и `<адрес>.sig` (Base64, ECDSA P-256/SHA-256), открытый ключ задаёт пользователь, версия должна расти; хранится предыдущая версия для отката.

## Содержимое списков
Ссылки, `ip:port`, `ip:port:user:pass`, CSV с заголовком, JSON, Clash YAML (http/socks5), Base64-подписки. Лимит 4 МБ, 4 перенаправления, 45 с. Для встроенных источников запрещены loopback, частные и link-local адреса (проверка после DNS и на каждом редиректе).

## Состояния
Active, Degraded, Unavailable (3 ошибки подряд), Quarantine (6), Disabled. Пауза до следующего запроса удваивается с каждой ошибкой, максимум сутки.

## Встроенные источники
Адреса отвечали HTTP 200 с данными 30.11.2026. Это не гарантия работоспособности серверов из них. api.proxyscrape.com из среды сборки проверить не удалось, для Proxio проверенного адреса нет — оба не включены.

- `speedx-http` (http): https://raw.githubusercontent.com/TheSpeedX/PROXY-List/master/http.txt
- `speedx-socks4` (socks4): https://raw.githubusercontent.com/TheSpeedX/PROXY-List/master/socks4.txt
- `speedx-socks5` (socks5): https://raw.githubusercontent.com/TheSpeedX/PROXY-List/master/socks5.txt
- `monosans-http` (http): https://raw.githubusercontent.com/monosans/proxy-list/main/proxies/http.txt
- `monosans-socks4` (socks4): https://raw.githubusercontent.com/monosans/proxy-list/main/proxies/socks4.txt
- `monosans-socks5` (socks5): https://raw.githubusercontent.com/monosans/proxy-list/main/proxies/socks5.txt
- `proxifly-http` (http): https://raw.githubusercontent.com/proxifly/free-proxy-list/main/proxies/protocols/http/data.txt
- `proxifly-socks4` (socks4): https://raw.githubusercontent.com/proxifly/free-proxy-list/main/proxies/protocols/socks4/data.txt
- `proxifly-socks5` (socks5): https://raw.githubusercontent.com/proxifly/free-proxy-list/main/proxies/protocols/socks5/data.txt
- `roosterkid-https` (http): https://raw.githubusercontent.com/roosterkid/openproxylist/main/HTTPS_RAW.txt
- `roosterkid-socks4` (socks4): https://raw.githubusercontent.com/roosterkid/openproxylist/main/SOCKS4_RAW.txt
- `roosterkid-socks5` (socks5): https://raw.githubusercontent.com/roosterkid/openproxylist/main/SOCKS5_RAW.txt
- `fusion-http` (http): https://raw.githubusercontent.com/FusionProxies/free-proxy-list/main/proxies/http.txt
- `fusion-socks5` (socks5): https://raw.githubusercontent.com/FusionProxies/free-proxy-list/main/proxies/socks5.txt
- `vakhov-https` (http): https://raw.githubusercontent.com/vakhov/fresh-proxy-list/master/https.txt
- `radikal-verified` (ссылки): https://raw.githubusercontent.com/0xRadikal/Free-v2ray-Configs/main/verified/configs.txt
- `kasesm-all` (ссылки): https://raw.githubusercontent.com/kasesm/Free-Config/main/all_raw.txt
- `barry-all` (ссылки): https://raw.githubusercontent.com/barry-far/V2ray-Config/main/All_Configs_Sub.txt
- `nomorewalls` (ссылки): https://raw.githubusercontent.com/peasoft/NoMoreWalls/master/list_raw.txt
- `mahdibland` (ссылки): https://raw.githubusercontent.com/mahdibland/V2RayAggregator/master/sub/sub_merge.txt
