# Встроенные Tor и I2P

| Компонент | Файл | Версия | SHA-256 | Лицензия |
|---|---|---|---|---|
| Tor (исполняемый файл для Android arm64) | `app/src/main/jniLibs/arm64-v8a/libtor.so` | 0.4.9.18 | `2b75a5d76ee5baa739c1cf507252ce04f81d39fb3128117cf02e3c110598378e` | BSD-3-Clause (Tor Project) |
| i2pd (JNI-библиотека PurpleI2P для Android arm64) | `app/src/main/jniLibs/arm64-v8a/libi2pd.so` | 2.60.0 | `b17b41807e9f6464af6b399dfbbfcf7b3d649d15acc0bf16cd627a5649092a56` | BSD-3-Clause (PurpleI2P) |
| JNI-обёртка | `app/src/main/java/org/purplei2p/i2pd/I2PD_JNI.java` | — | — | BSD-3-Clause (PurpleI2P); имя пакета и класса определяется символами `Java_org_purplei2p_i2pd_I2PD_1JNI_*` в библиотеке |
| Сертификаты reseed | `app/src/main/assets/i2pd/certificates/` | комплект i2pd | — | из дистрибутива i2pd |

**Происхождение Tor.** Android arm64 executable из официального Guardian Project AAR `info.guardianproject:tor-android:0.4.9.18.1`, [репозиторий](https://github.com/guardianproject/gpmaven/tree/master/info/guardianproject/tor-android/0.4.9.18.1), [исходники сборки и лицензии](https://github.com/guardianproject/tor-android), [исходники Tor](https://gitlab.torproject.org/tpo/core/tor/-/tree/tor-0.4.9.18), [security release](https://forum.torproject.org/t/security-release-0-4-9-18/22725). SHA-256 AAR: `85083f2e4dcffdda46849b10cda81cbfaf7e484fb0fad3c23b91ee5f7c9ab061`. Отдельная PGP-подпись проверена с полным отпечатком официального [ключа релизов Guardian](https://guardianproject.info/signing-keys/) `BBE20FD6DA48A3DD4CC7DF41A801183E69B37AA9` (VALIDSIG). В CI `native/bundle-tor.sh` сверяет SHA-256 AAR и ELF, ABI, версию и выравнивание; Gradle и проверка APK не пропускают старое ядро. Пересборка из исходников не заявлена.

**Происхождение I2P.** Готовые бинарные файлы I2P взяты из архивов, предоставленных владельцем приложения (RouteMatrix PRO 1.0.0-pro.4.2 и L2Ray 2.5.2, в обоих файлы совпадают побайтно). В этом репозитории они **не собираются из исходного кода**, воспроизводимость сборки не подтверждена. Перед публичным выпуском их нужно пересобрать из закреплённых исходников официальных проектов (torproject.org, github.com/PurpleI2P/i2pd) и обновить хеши.

Tor запускается как отдельный процесс из `nativeLibraryDir`, i2pd загружается через `System.loadLibrary("i2pd")` в отдельном процессе `:i2pcore`. Для Tor нет клиента подключаемых транспортов (obfs4, snowflake, webtunnel); поддерживаются только простые мосты IP:порт. Tor ELF имеет выравнивание 16 КБ. I2P остаётся выровненным по 4 КБ; на устройствах со страницей 16 КБ его загрузка может не удаться.
