#!/usr/bin/env python3
"""Check deployment settings without printing credentials."""
import pathlib
import re
import sys

file = pathlib.Path(__file__).with_name(".env")
if not file.is_file():
    sys.exit("Сначала создайте cloud-browser/.env на своём сервере из .env.example.")
values = {}
for line in file.read_text().splitlines():
    line = line.strip()
    if not line or line.startswith("#"):
        continue
    key, sep, val = line.partition("=")
    if not sep or key not in {
        "TOR_BROWSER_HOST", "TOR_BROWSER_USER", "TOR_BROWSER_HASH",
        "I2P_BROWSER_HOST", "I2P_BROWSER_USER", "I2P_BROWSER_HASH",
    } or key in values:
        sys.exit("Неверные или повторные параметры .env.")
    values[key] = val.strip().removeprefix("'").removesuffix("'")
for mode in ("TOR", "I2P"):
    host = values.get(mode + "_BROWSER_HOST", "")
    if len(host) > 253 or not re.fullmatch(r"(?:[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\.)+[a-z]{2,63}", host):
        sys.exit(f"{mode}: нужен отдельный действительный DNS-хост без схемы и порта.")
    if not re.fullmatch(r"[a-zA-Z0-9_-]{1,48}", values.get(mode + "_BROWSER_USER", "")):
        sys.exit(f"{mode}: неверное имя пользователя.")
    if not re.fullmatch(r"\$2[aby]\$\d{2}\$[./A-Za-z0-9]{53}", values.get(mode + "_BROWSER_HASH", "")):
        sys.exit(f"{mode}: необходим хэш bcrypt (caddy hash-password).")
if values["TOR_BROWSER_HOST"] == values["I2P_BROWSER_HOST"]:
    sys.exit("Tor и I2P требуют разные HTTPS-источники.")
if values["TOR_BROWSER_USER"] == values["I2P_BROWSER_USER"] or values["TOR_BROWSER_HASH"] == values["I2P_BROWSER_HASH"]:
    sys.exit("Задайте разные имена и пароли для двух сеансов.")
print("Параметры двух приватных HTTPS-входов прошли проверку формата.")
