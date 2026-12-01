# Библиотека Xray с изменениями на ходу

`app/libs/libv2ray.jar` и `jniLibs/arm64-v8a/libgojni.so` собирает workflow `.github/workflows/xray-lib.yml`:
AndroidLibXrayLite (коммит `74e47ac`, Xray 26.6.1, Go 1.26.4) плюс `xray-hot/hot.go`.
Сборка запускается пушем в ветку `xray-hot`. Результат и протокол Go-проверок лежат в ветке `ci-xray-lib`.
Файлы библиотеки в приложении берутся из `libv2ray.aar` этой ветки.
