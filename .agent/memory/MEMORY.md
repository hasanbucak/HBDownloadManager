# HB Download Manager — Proje Hafızası

Son Güncelleme: 2026-10-30

## 1. Proje Özeti ve Mimari
**HB Download Manager**, Qt 6 / C++17 ile yazılmış yüksek hızlı, çok parçalı (HTTP Range 1–16 segment, paralel bağlantı sınırı 6) dosya ve medya (`yt-dlp` + `ffmpeg`) indirme yöneticisi ve tarayıcı eklentisi (Chrome MV3, Firefox, Safari) sistemidir. Linux ve macOS üzerinde çapraz platform olarak çalışır.

### Ana Bileşenler
- **Motor (`src/core/`):**
  - `SegmentedDownloader`: HTTP Range parçalama (`RangePlanner`), güçlü ETag / `If-Range` doğrulaması, tek akış (200) fallback, stall dedektörü (monotonik saat), `m_generation` sayacı ile yarışsız retry, `fdatasync` (Linux) / `fsync` (macOS) tabanlı durable snapshot, `posix_fallocate` (Linux) / `fcntl(F_PREALLOCATE)` + `ftruncate` (macOS) disk ön-ayırma.
  - `VideoDownloader`: `yt-dlp`, `ffmpeg` ve `node` alt süreç grubu yönetimi (`setpgid`), macOS Finder/Native-Host minimal `PATH` ortamları için `/opt/homebrew/bin` ve `/usr/local/bin` otomatik keşfi ve `QProcessEnvironment` zenginleştirmesi, asenkron versiyon önbellekleme, rastgele `HBDM_FILE_<hex>:` işaretçisi ve dizin dışına çıkma (path confinement) kontrolü.
  - `DownloadManager`: Kuyruk, eşzamanlılık, atomik JSON durum kaydı, bozuk durum dosyası karantinası, yetim `.dm-*.part` temizliği.
- **Yerel Köprü & Güvenlik (`src/server/LocalServer.*`, `src/utils/BridgeToken.h`, `src/native_host/`):**
  - `127.0.0.1:48213` üzerinde HTTP sunucusu.
  - Ham token ağ üzerinden **asla gönderilmez**. `BridgeToken::getOrCreateToken()` ile `0600` izinli ve `flock` kilitli 64-hex token üretilir; tarayıcı eklentisi token'ı yalnızca `hbdm-native-host` üzerinden alır.
  - `/ping` portu ve nonce'u bağlayan HMAC kanıtı (`hbdm-ping:v1:<port>:<nonce>`) döner.
  - Diğer tüm istekler (`POST /download`, `GET /downloads`, `POST /action`) `X-HBDM-Ts`, `X-HBDM-Nonce`, `X-HBDM-Sig` başlıklarıyla `HMAC-SHA256` imzalıdır; ±30 sn zaman penceresi ve 120 sn replay önbelleği vardır.
  - Chrome sabit eklenti kimliği (`manifest.json` içindeki `key`): `fmlcahmlpfmfnnemigpbbbnmkikepjko`.
- **Arayüz (`src/ui/`, `resources/`):**
  - `MainWindow`, `NewDownloadDialog`, `DownloadDetailDialog`, `SettingsDialog`, `TrayManager`, `Theme` (`resources/theme.qss` + gömülü IBM Plex Sans fontları), `DownloadDelegates`.
  - Kaynak dil Türkçe, İngilizce çeviri `translations/hbdm_en.ts` (`:/i18n/` altına gömülü, 221/221 tamamlanmış çeviri).

---

## 2. Linux Tarafında Tamamlanan Durum (`development` dalı)
- 3 turluk kapsamlı kod ve güvenlik denetimi + kullanıcı kabul testleri tamamlandı.
- Hem `qmake` (`./run_tests.sh`) hem `CMake` (`ctest --test-dir build --output-on-failure`) %100 geçer durumda.

---

## 3. macOS Portu Tamamlanan Çalışmalar (`mac-development` dalı)
Apple Silicon (`arm64`, Qt 6.12.0, AppleClang 21.0.0, CMake 4.4.5, Node v26.13.0, `yt-dlp`, `ffmpeg`) ortamında tüm port fazları ve doğrulama kapıları **0 hata, 0 uyarı ve %100 test başarısı** ile tamamlandı:

1. **POSIX ve Motor Uyumluluğu (`src/core/SegmentedDownloader.h/.cpp`, `src/main.cpp`):**
   - glibc'ye özgü `off64_t` imzaları taşınabilir `qint64` / 64-bit `off_t` (`static_assert(sizeof(off_t) >= 8)`) ile değiştirildi; Linux'ta `::pwrite64`, macOS'ta `::pwrite` kullanıldı.
   - `syncFileData(int fd)` yardımcısıyla macOS'ta `::fsync`, Linux'ta `::fdatasync` çağrıldı.
   - macOS ön-ayırma için `fcntl(m_fileFd, F_PREALLOCATE, &store)` (`F_ALLOCATECONTIG` -> `F_ALLOCATEALL` fallback) + `::ftruncate` ve `ENOSPC`/`EFBIG` durumunda `ftruncate(fd, 0)` geri alma eklendi.
   - `main.cpp` içinde `SOCK_CLOEXEC` bulunmayan Darwin için `socketpair` + `fcntl(FD_CLOEXEC)` fallback'i eklendi.
   - macOS 104 baytlık `sockaddr_un.sun_path` sınırına karşı tek-örnek `QLocalServer` soket yolu `<= 96` bayt ile sınırlandırıldı (gerekirse `/tmp/hbdm-<uid>/s.sock`, `0700` ve `st_uid` doğrulamalı).
2. **Homebrew Araç Keşfi ve Native Host (`src/core/VideoDownloader.cpp`, `src/native_host/native_host_main.cpp`):**
   - `VideoDownloader` içinde `/opt/homebrew/bin` ve `/usr/local/bin` dizinleri hem ikili aramasına hem de alt süreç `QProcessEnvironment` `PATH` değişkenine eklendi (minimal `PATH=/usr/bin:/bin` ile canlı doğrulandı).
   - `native_host_main.cpp` içinde Chrome, Chrome Beta, Chrome Canary, Chromium, Brave, Edge, Opera, Vivaldi, Arc ve Firefox manifest yolları ile `.app` bundle / düz ikili `launchMainApplication()` keşfi eklendi.
3. **macOS Masaüstü Deneyimi (`src/ui/MainWindow.cpp`, `src/ui/TrayManager.cpp`, `src/main.cpp`, `translations/hbdm_en.ts`):**
   - macOS'ta pencere ve menü çubuğu ipucu başlığı `"HB Download Manager"` yapıldı.
   - `QuitRole`, `AboutRole`, `PreferencesRole` (`Cmd+,`) menü rolleri, `Qt::Key_Backspace` ile silme kısayolu, Dock ikonuna tıklayınca gizli pencereyi geri getiren `QEvent::ApplicationActivate` filtresi ve `hbdmQuitting` `closeEvent` koruması eklendi.
4. **Derleme Sistemleri, APFS ve Test İzolasyonu (`CMakeLists.txt`, `*.pro`, `run_tests.sh`, `tests/test_guard.h`):**
   - **Kritik macOS TestGuard Bulgusu:** macOS'ta CoreFoundation ev dizinini `QApplication` başlangıcında (`initTestCase()` öncesinde) önbelleğe alır ve `NativeFormat` `QSettings` (`CFPreferences`) `QSettings::setPath()` çağrısını yoksayar. `tests/test_guard.h` içine `main()` öncesi çalışan `MacEarlySandbox` eklenerek `HOME` ve `CFFIXED_USER_HOME` geçici dizine yönlendirildi; hem `QStandardPaths` hem `.plist` dosyaları gerçek kullanıcı dizininden %100 izole edildi. Ayrıca Foundation `stringByStandardizingPath`'in `/private` önekini kırpmasına karşı `TestGuard::sandboxPath()` uyumlu hale getirildi.
   - **Kritik APFS Büyük/Küçük Harf Bulgusu:** Büyük/küçük harf duyarsız APFS üzerinde depo kökündeki `VERSION` dosyası, C++ standart kütüphanesinin `#include <version>` başlığıyla çakışıyordu; `hb-download-manager.pro` ve `hbdm-native-host.pro` içine `macx { CONFIG += no_include_pwd; CONFIG -= depend_includepath; ... }` eklendi.
   - `CMakeLists.txt` içinde macOS `.framework` üst dizin RPATH çözümlemesi, `BUNDLE DESTINATION .` ve `if(UNIX AND NOT APPLE)` kurulum korumaları eklendi.
   - `run_tests.sh` macOS `/bin/bash` 3.2 ile tam uyumlu hale getirildi (`declare -A` kaldırıldı, `md5 -q` ve `sysctl -n hw.ncpu` eklendi, `~/Library/Preferences` güvenlik kontrolü eklendi).

---

## 4. Hızlı Derleme ve Test Komutları (macOS)
```bash
# CMake ile derleme ve 13/13 CTest doğrulaması
cmake -S . -B build
cmake --build build -j"$(sysctl -n hw.ncpu)"
ctest --test-dir build --output-on-failure

# qmake tabanlı tam test ve güvenlik doğrulaması (Bash 3.2 uyumlu)
./run_tests.sh

# Tarayıcı Native Messaging Host kaydı
./build/hbdm-native-host --install
```
