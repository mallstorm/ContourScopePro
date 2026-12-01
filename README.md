# Contour Scope Pro («Контур»)

Android-приложение: маршрутизация приложений через VPN и прокси-серверы (Xray, sing-box), запись и разбор трафика, проверка сайтов, исследование своей сети, удалённые подключения, IPTV, Tor/I2P. Android 9+ (API 28), arm64; целевая версия — API 36. Пакет: `ms.contour.scope`.

Текущая версия: **1.4.0**.

## Сборка

Нужны JDK 17, Android SDK 36 и NDK:

```bash
bash gradlew --no-daemon testReleaseUnitTest lintRelease assembleRelease
```

GitHub Actions («Build APK») выполняет те же проверки при пуше в `main` и `work/**`. Ядро sing-box скачивается при сборке с проверкой SHA-256. Библиотека Xray описана в [native/README.md](native/README.md).

## Подпись

Ключа в репозитории нет. Для подписанной сборки в Settings → Secrets and variables → Actions нужны два секрета:

- `CONTOUR_SIGNING_P12_BASE64` — файл ключа PKCS12 в base64;
- `CONTOUR_SIGNING_PASSWORD` — пароль (псевдоним ключа `contour`).

С ними сборка из `main` публикуется релизом `v<версия>`. Без них получается неподписанный APK в черновом релизе `latest-build`.

## Резервные копии

Формат — версия 14. Копии, сделанные до переименования приложения, импортируются. Пароли и ключи не экспортируются.

## Документы

Действующее описание — [docs/01_ARCHITECTURE_RU.md](docs/01_ARCHITECTURE_RU.md), итог консолидации и список проверок на телефоне — [docs/arch/final-report.md](docs/arch/final-report.md). Остальные документы `docs/` и каталог `legacy/` — исторические. Записи о сборках до версии 1.0.0 относятся к прежним сборкам под старым названием.
