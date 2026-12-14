# Android → Windows acceptance matrix
Base Android a3d5ae41541ba47e83f86b862e1436d9246c4050. Status describes this development implementation, not the intended full product. Every row remains part of the Full release gate.

| Spec block | Implemented now | Verification / remaining work |
|---|---|---|
| Four roots, input, task lifecycle | Native four roots, per-root/per-page state, tray, preview, ownership consent, cancellation | C++ GUI-entry/UIA test added; screenshots and target DPI/Narrator acceptance pending |
| Sites and SEO | DNS/TCP/TLS/HTTP, exact 2xx/marker rule, same-origin redirect budgets, report | Android rule fixture + local HTTP/TLS test added; batch/crawl/SEO/monitor/PDF pending |
| IP, subnet, trace | IPv4/IPv6, masks, bounded splitting/VLSM | Domain tests; RDAP/ASN/DB-IP/external IP/ICMP trace pending |
| LAN/WLAN/speed/exposure | Passive IP Helper adapters, current WLAN quality with age semantics | Runtime test needs Windows hardware; LAN identity/history/scanner/speed/external point pending |
| Routers and protocols | Visible unavailable reasons | SSH/SFTP/FTP/FTPS/WebDAV/RDP/VNC/Telnet/SNMP/MQTT/ONVIF/RTSP/DLNA/router panels pending |
| Connections and routes | Direct diagnostic route only; tunnel explicitly off | SessionManager, process identity, proxy/TUN, effective routing, rollback and UAC pending |
| Subscriptions and keys | Unsupported link preview never starts a profile | Format codecs, QR, quarantine, validation, encrypted credentials pending |
| Hosts / Smart DNS | No system modifications | Registry/provider preflight, DoH/DoT, A/AAAA, explicit apply/rollback pending |
| Blocking diagnostics | Raw stage facts; 403/429 remain distinct, no attribution | Comparison, explicit resolver choice, IPv6 matrix pending |
| Proxy / DPI / capture / TLS | Certificate validation on ordinary HTTPS only | Explicit metadata capture/session trust/Pktmon/PCAP pending; no covert interception |
| Web / Tor / I2P | Explicit unavailable state | Bundled supported local browser, private profiles, updater and fail-closed isolation pending |
| IPFS | Explicit unavailable state | CID/UnixFS/hash/path/budget verification pending |
| IPTV / archive / record / LAN | Visible unavailable states | Embedded decoder, M3U/EPG, first-frame, disk/record/multicast fixtures pending |
| Radio / coverage / satellites | Manual WGS84 dish geometry | Geometry boundary tests; maps/import/WWAN/GNSS/sensors/camera calibration pending |
| Data/projects/history/backup | SQLite WAL, projects, reports, settings, transaction backup, read-only fallback; Android v14 preview | Domain/store recovery test; transactional v14 restore, addressable cleanup and secret storage pending |

## Required target-machine record (unverified)
- Clean Windows 10 22H2 x64 and Windows 11 x64, standard user, no developer runtimes.
- 100/125/150% system DPI, 85/100/115% app zoom, both themes, high contrast, widths 800/1069/1366/1920, keyboard/Narrator.
- UAC refusal, foreign VPN, no network, sleep/network change, crash recovery and restoration of only Contour changes (Full).
- Bundled browser/PDF/media/RDP remain inside Contour, no external fallback.
- Core/Full separate disk/RAM/startup/5min CPU measurements; source and dependency/license/signature inventory.
- Full from one unpacked ZIP with actual modules and per-scenario traffic evidence. No row is accepted solely because a button or source file exists.
