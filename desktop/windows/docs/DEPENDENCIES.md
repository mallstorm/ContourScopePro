# Dependencies, provenance and distribution boundary
| Component | Pinned version | Source | SHA-256 / terms |
|---|---|---|---|
| SQLite amalgamation | 3.50.4 | https://www.sqlite.org/2025/sqlite-amalgamation-3500400.zip | 1d3049dd0f830a025a53105fc79fd2ab9431aea99e137809d064d8ee8356b032; public domain (https://www.sqlite.org/copyright.html) |
| nlohmann/json | 3.11.3 | https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz | d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d; MIT, bundled license installed |
| Win32, Direct2D, DirectWrite, WinHTTP, Schannel, IP Helper, WLAN, UI Automation | Windows inbox | Microsoft Windows SDK / OS | System components, no third-party runtime distribution |
| llvm-mingw (cross-build tool only) | 20261202, Clang 23.1.7 | https://github.com/mstorsjo/llvm-mingw/releases/tag/20261202 | a6e2251b0e80035795726afe6b8f5be7c095826ff28434188ce18c4b82f0802b; official asset digest verified |
| CMake / Ninja (build only) | 4.5.1 / 1.13.2 in cloud | Official PyPI distributions | Not shipped |
| Xray native core | 26.12.22 | https://github.com/XTLS/Xray-core/releases/tag/v26.12.22 | archive 911102b2e68f91e38c44a54081657c25c586a1f4119a809b68e24c2e382a369d; exe ae822a90c80378365c4656b6606b3f226d36aa7cd4c1255c37fb8f031fcab3eb; bundled upstream license |
| sing-box alternate native core | 1.14.11 | https://github.com/SagerNet/sing-box/releases/tag/v1.14.11 | archive 8cccfc8e6c8f1fe5c52095f62140b86c0b507a94b94010db4281b7dec7c27405; exe 221a7ecb4e3caa723f77976ed4e085d625f54d776d1425492aeef4a90cb814d6; GPL-3.0-or-later, exact upstream source and GPL text included, separate process, Naive/libcronet omitted |
| Wintun signed amd64 | 0.14.1 | https://www.wintun.net/ | vendor archive 07c256185d6ee3652e09fa55c0b673e2624b565e02c4b9091c79ca7d2f24ef51; dll e5da8447dc2c320edc0fc52fa01885c103de8c118481f683643cacc3220dafce; prebuilt binaries license included; no automatic installation |
| libcurl (static Schannel) | 8.24.0 | https://curl.se/download.html | fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174; COPYING included; not a runtime DLL |

The authoritative dependency archive hashes are also enforced by CMake. JSON's MIT license is included in the package. SQLite's public-domain statement is reproduced by reference; no extension loading is enabled.

Contour source ownership/redistribution terms and approval for original artwork need documenting before public distribution: the Android baseline has no top-level LICENSE. No release is authorized or published. Test-only unsigned development binaries must not be described as signed.

Full modules are listed explicitly in resources/modules.json with their actual state. The verified, hash-pinned Xray executable is launched only inside a supervised Job Object for explicit local-proxy or health-check operations. No driver is installed automatically and no unverified module is advertised as active. Wintun is shipped only as the verified vendor DLL with license; live TUN tests execute only in a disposable elevated CI machine for an isolated documentation-prefix route. Wintun vendor signatures, sing-box/Xray redistribution obligations, supported browser updates and codec licensing remain release gates.

Media uses the optional Windows inbox Media Foundation/IMFMediaEngine, loaded lazily from System32. mfuuid/uuid are SDK GUID libraries, not shipped runtimes. No decoder binaries or codec packs are downloaded or bundled. Windows N may lack these APIs. Media runtime, codec/device support and redistribution/format acceptance remain unverified; see MEDIA-STEP3.md.

The alternate core is the unmodified upstream executable, independently supervised and communicating through authenticated loopback SOCKS/HTTP and an inherited private configuration pipe. CI download verifies exact archive, executable, tagged source archive and complete GPL text. Public redistribution compliance (including corresponding dependency/build source requirements) remains a release gate; no affiliation or endorsement is implied.


Offline barcode decoder: ZXing-C++ v3.2.2, official release source archive https://github.com/zxing-cpp/zxing-cpp/releases/download/v3.2.2/zxing-cpp-3.2.2.tar.gz, SHA-256 b862b3207e482f9259be0f9bde70c009e632969d0caf35807143c80153182dfb (official release asset digest; enforced by CMake). Reader-only static CRT, QR/Data Matrix/Aztec; examples, writers, C API and unrelated formats disabled. Upstream Apache-2.0 LICENSE and bundled libzueci BSD-3-Clause / UTF-8 notice installed; no Zint, no new DLL or managed runtime. WIC Windows inbox decoder for explicitly chosen local PNG/JPEG/BMP. Native CI verification required. No camera claim.


DB-IP Lite is optional user-downloaded data under CC BY 4.0, IP Geolocation by DB-IP.com (https://db-ip.com/db/lite.php). Contour imports it into SQLite (local representation modified), never bundles an external dataset. Date in local filename is unverified; official acquisition is fixed authenticated HTTPS URL, not a signed feed. The source, build and redistribution of the decompressor are separate: zlib v1.4 static CRT, official source archive https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.gz, SHA256 02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584 (GitHub release digest; CMake enforces), zlib license included, no new DLL. Native CI pending.
