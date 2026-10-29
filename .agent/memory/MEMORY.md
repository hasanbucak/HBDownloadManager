# HB Download Manager — Proje Hafızası & macOS Devir Kılavuzu

Son Güncelleme: 2026-10-30

## 1. Proje Özeti ve Mimari
**HB Download Manager**, Qt 6 / C++17 ile yazılmış yüksek hızlı, çok parçalı (HTTP Range 1–16 segment, paralel bağlantı sınırı 6) dosya ve medya (`yt-dlp` + `ffmpeg`) indirme yöneticisi ve tarayıcı eklentisi (Chrome MV3, Firefox, Safari) sistemidir.

### Ana Bileşenler
- **Motor (`src/core/`):**
  - `SegmentedDownloader`: HTTP Range parçalama (`RangePlanner`), güçlü ETag / `If-Range` doğrulaması, tek akış (200) fallback, stall dedektörü (monotonik saat), `m_generation` sayacı ile yarışsız retry, `fdatasync` tabanlı durable snapshot.
  - `VideoDownloader`: `yt-dlp` ve `ffmpeg` alt süreç grubu yönetimi (`setpgid`), asenkron versiyon önbellekleme, rastgele `HBDM_FILE_<hex>:` işaretçisi ve dizin dışına çıkma (path confinement) kontrolü.
  - `DownloadManager`: Kuyruk, eşzamanlılık, atomik JSON durum kaydı, bozuk durum dosyası karantinası, yetim `.dm-*.part` temizliği.
- **Yerel Köprü & Güvenlik (`src/server/LocalServer.*`, `src/utils/BridgeToken.h`, `src/native_host/`):**
  - `127.0.0.1:48213` üzerinde HTTP sunucusu.
  - Ham token ağ üzerinden **asla gönderilmez**. `BridgeToken::getOrCreateToken()` ile `0600` izinli ve `flock` kilitli 64-hex token üretilir; tarayıcı eklentisi token'ı yalnızca `hbdm-native-host` üzerinden alır.
  - `/ping` portu ve nonce'u bağlayan HMAC kanıtı (`hbdm-ping:v1:<port>:<nonce>`) döner.
  - Diğer tüm istekler (`POST /download`, `GET /downloads`, `POST /action`) `X-HBDM-Ts`, `X-HBDM-Nonce`, `X-HBDM-Sig` başlıklarıyla `HMAC-SHA256` imzalıdır; ±30 sn zaman penceresi ve 120 sn replay önbelleği vardır.
  - Chrome sabit eklenti kimliği (`manifest.json` içindeki `key`): `fmlcahmlpfmfnnemigpbbbnmkikepjko`.
- **Arayüz (`src/ui/`, `resources/`):**
  - `MainWindow`, `NewDownloadDialog` (URL kuyruğu, boş alan ve dosya çakışma kontrolü, video kalite seçimi), `DownloadDetailDialog`, `SettingsDialog`, `TrayManager`, `Theme` (`resources/theme.qss` + gömülü IBM Plex Sans fontları), `DownloadDelegates`.
  - Kaynak dil Türkçe, İngilizce çeviri `translations/hbdm_en.ts` (`:/i18n/` altına gömülü).

---

## 2. Linux Tarafında Tamamlanan Durum (`development` dalı)
- 3 turluk kapsamlı kod ve güvenlik denetimi (Review 1, 2, 3) + kullanıcı kabul testleri tamamlandı.
- Hem `qmake` (`./run_tests.sh`) hem `CMake` (`ctest --test-dir build --output-on-failure`) %100 geçer durumda:
  - `test_rangeplanner` (8/8), `test_range_validation` (10/10), `test_pathutils`, `test_json_roundtrip`, `test_bridge_auth` (20/20), `test_download_lifecycle`, `test_engine_integration` (19/19 — 16 MiB çok segmentli yük), `test_server.py --self-test` (13/13), `node --check`, `check_version.sh` (`1.3.0`).
- Yeni modern tema (`Theme`, `DownloadDelegates`, `theme.qss`) eklendi.

---

## 3. macOS Porting Yapılacaklar Listesi (`mac-development` dalı)

MacBook üzerinde geliştirme yaparken sırasıyla ele alınacak teknik maddeler:

### A. Derleme Kırıcı POSIX Farkları (`src/core/SegmentedDownloader.cpp`) — İLK ÖNCELİK
1. **`pwrite64` -> `pwrite` (`SegmentedDownloader.cpp:32`):**
   - Linux'ta `::pwrite64(...)` kullanılıyor. macOS (Darwin)'de `off_t` zaten 64-bit'tir ve `pwrite64` fonksiyonu yoktur.
   - Çözüm: `#ifdef Q_OS_MACOS` (veya `#ifndef Q_OS_LINUX`) altında standart `::pwrite(...)` kullanılmalı.
2. **`fdatasync` -> `fsync` (`SegmentedDownloader.cpp:140, 628`):**
   - macOS `<unistd.h>` içinde `fdatasync` bildirimi bulunmaz (veya yalnızca syscall olarak gizlidir).
   - Çözüm: `#ifdef Q_OS_MACOS` altında `::fsync(m_fileFd)` kullanılmalı.
3. **`posix_fallocate` -> `fcntl(F_PREALLOCATE)` (`SegmentedDownloader.cpp:605`):**
   - macOS'ta `posix_fallocate` yoktur.
   - Çözüm: `#ifdef Q_OS_MACOS` altında `fstore_t store = {F_ALLOCATECONTIG, F_PEOFPOSMODE, 0, total, 0};` ile `fcntl(fd, F_PREALLOCATE, &store)` denenmeli (başarısız olursa `F_ALLOCATEALL`), ardından `ftruncate(fd, total)` çağrılmalı; `ENOSPC` durumunda dosya boyutu `0`'a geri çekilmeli.

### B. Süreç, Dizin ve Binary Keşfi (`VideoDownloader`, `BridgeToken`, `main.cpp`)
4. **Homebrew Binary Yolları (`src/core/VideoDownloader.cpp`):**
   - macOS GUI uygulamaları Finder/LaunchServices veya Native Host üzerinden başlatıldığında `PATH` genellikle yalnızca `/usr/bin:/bin:/usr/sbin:/sbin` içerir; `/opt/homebrew/bin` (Apple Silicon) ve `/usr/local/bin` (Intel Mac) `PATH` içinde olmayabilir!
   - `yt-dlp` ve `ffmpeg` aranırken ve çalıştırılırken (`QProcessEnvironment`) `/opt/homebrew/bin` ve `/usr/local/bin` dizinleri mutlaka kontrol edilmeli ve alt süreç `PATH` ortamına eklenmelidir.
5. **Yapılandırma ve Token Dizinleri (`BridgeToken.h`, `DownloadManager.cpp`, `test_guard.h`):**
   - `BridgeToken.h` şu an `$XDG_CONFIG_HOME` boşsa `~/.config/hb-download-manager` kullanıyor (`native_host_main.cpp` ve ana uygulama aynı yolu paylaşıyor — bu tutarlılık bozulmamalı!).
   - `QStandardPaths::RuntimeLocation` macOS'ta boş dönebilir veya `~/Library/Caches/TemporaryItems` dönebilir; `main.cpp` içindeki tek-örnek (single-instance) `QLockFile` + `QLocalServer` soket yolu uzunluk sınırı (`sun_path` macOS'ta maks 104 bayt!) kontrol edilmeli.
6. **`.app` Bundle vs Konsol İkilisi (`CMakeLists.txt`, `hb-download-manager.pro`, `native_host_main.cpp`):**
   - qmake varsayılan olarak macOS'ta `hb-download-manager.app` bundle üretir (`hbdm-native-host.pro` içinde `CONFIG -= app_bundle` zaten var).
   - `native_host_main.cpp` içindeki `launchMainApplication()` fonksiyonu macOS'ta hem yanındaki binary'yi hem de `.app` bundle içindeki yolu (`.../hb-download-manager.app/Contents/MacOS/hb-download-manager` veya `open -a`) bulabilmelidir.
   - `run_tests.sh` içindeki test çalıştırıcı macOS'ta `qmake` test hedefleri `CONFIG -= app_bundle` değilse `.app` üretmemesi için `tests/tests.pro` ve `run_tests.sh` (`md5sum` yerine macOS'ta `md5 -q` uyumu, `nproc` yerine `sysctl -n hw.ncpu` uyumu!) güncellenmelidir.

### C. Tarayıcı Native Host & macOS UI İnce Ayarları
7. **Native Host Kurulumu (`./hbdm-native-host --install`):**
   - `native_host_main.cpp` içinde `#ifdef Q_OS_MACOS` için `~/Library/Application Support/Google/Chrome/NativeMessagingHosts` (ve Chromium, Brave, Edge, Opera, Vivaldi, Firefox) yolları mevcuttur; MacBook üzerinde çalıştırılıp gerçek Chrome ile doğrulanacak.
8. **macOS UI & Sistem Tepsisi (`MainWindow`, `TrayManager`):**
   - macOS Menu Bar ikonu görünürlüğü, `Cmd+Q` / Dock'tan çıkış davranışı ve Retina ekranlarda QSS/ikon ölçeklemesi kontrol edilecek.

---

## 4. MacBook Hızlı Başlangıç Komutları
```bash
# Gerekli paketler (Apple Silicon / Intel Homebrew)
brew install qt yt-dlp ffmpeg cmake node python3

# Qt6 PATH ayarı (Apple Silicon için)
export PATH="/opt/homebrew/opt/qt/bin:$PATH"

# CMake ile derleme ve test
cmake -S . -B build -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build -j"$(sysctl -n hw.ncpu)"
ctest --test-dir build --output-on-failure
```
