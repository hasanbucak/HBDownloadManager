# HB Download Manager — Proje Hafızası

Son Güncelleme: 2026-12-05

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
  - Kaynak dil Türkçe, İngilizce çeviri `translations/hbdm_en.ts` (`:/i18n/` altına gömülü, 244/244 tamamlanmış çeviri).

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
   - **Kritik macOS TestGuard Bulgusu:** macOS'ta CoreFoundation ev dizinini `QApplication` başlangıcında (`initTestCase()` öncesinde) önbelleğe alır ve süreç dışı `cfprefsd` servisi XPC üzerinden yapılan `NativeFormat` yazmalarında istemci `HOME` değişkenini yoksayar. Bu nedenle uygulama içindeki `QSettings` çağrıları `QSettings(QSettings::defaultFormat(), QSettings::UserScope, ...)` formuna geçirildi (üretimde `NativeFormat` `.plist`, testlerde `TestGuard` içindeki `QSettings::setDefaultFormat(QSettings::IniFormat)` ile süreç içi `.ini`), ayrıca `main()` öncesi çalışan `MacEarlySandbox` ile `HOME` ve `CFFIXED_USER_HOME` geçici dizine yönlendirildi; hem `QStandardPaths` hem ayar dosyaları gerçek kullanıcı dizininden %100 izole edildi. Foundation `stringByStandardizingPath`'in `/private` önekini kırpmasına karşı `TestGuard::sandboxPath()` uyumlu hale getirildi.
   - **Kritik APFS Büyük/Küçük Harf Bulgusu:** Büyük/küçük harf duyarsız APFS üzerinde depo kökündeki `VERSION` dosyası, C++ standart kütüphanesinin `#include <version>` başlığıyla çakışıyordu; `hb-download-manager.pro` ve `hbdm-native-host.pro` içine `macx { CONFIG += no_include_pwd; CONFIG -= depend_includepath; ... }` eklendi.
   - `CMakeLists.txt` içinde macOS `.framework` üst dizin RPATH çözümlemesi, `BUNDLE DESTINATION .` ve `if(UNIX AND NOT APPLE)` kurulum korumaları eklendi.
   - `run_tests.sh` macOS `/bin/bash` 3.2 ile tam uyumlu hale getirildi (`declare -A` kaldırıldı, `md5 -q` ve `sysctl -n hw.ncpu` eklendi, `~/Library/Preferences` ve `~/Library/LaunchAgents` güvenlik kontrolleri eklendi).

---

## 4. IDM Esinlenmeli Ek Özellikler ve Arka Plan Modu (`mac-development` dalı)
1. **Arka Planda Başlatma, Oturum Açılışında Otomatik Başlatma ve macOS Menü Çubuğu Modu (`src/main.cpp`, `src/utils/AutoStart.*`, `src/utils/MacPlatform.*`, `src/native_host/native_host_main.cpp`, `extension/background.js`):**
   - `--background` (ve `--minimized` / `--tray`) argümanıyla uygulama ana pencere açılmadan doğrudan arka planda (HTTP köprüsü `48213`, pano izleyici ve menü çubuğu ikonu aktif) başlar; çalışırken gelen ikinci `--background` çağrısı pencereyi öne fırlatmaz.
   - Tarayıcı eklentisi indirme yakalayıp uygulamayı otomatik uyandırdığında (`ensureApp`) `launchApp(true)` -> `--background` ile sessizce başlatır; eklenti popup'ındaki açık başlatma düğmesi ise pencereyi normal açar.
   - `AutoStart`: macOS'ta `~/Library/LaunchAgents/com.hasanbucak.hbdownloadmanager.plist`, Linux'ta `$XDG_CONFIG_HOME/autostart/hb-download-manager.desktop` dosyasını `--background` argümanıyla oluşturur/kaldırır (`SettingsDialog` üzerinden tek tık).
   - `MacPlatform`: macOS'ta pencere kapatıldığında / arka planda başladığında `NSApplicationActivationPolicyAccessory` ile Dock sekmesini gizler (`hideDockIcon` macOS'ta varsayılan `true`), pencere tekrar gösterildiğinde `NSApplicationActivationPolicyRegular` ile geri getirir.
2. **Kategoriye Göre Otomatik Alt Klasör (`organizeByCategory`):**
   - `DownloadItem::categorySubfolderName` ve `DownloadManager::resolveTargetDirectory` ile varsayılan dizin altında `Video`, `Music`, `Programs` (`.dmg` ve `.pkg` dahil), `Documents`, `Compressed`, `Images` alt klasörlerine otomatik yönlendirme (`NewDownloadDialog` canlı önizleme + tarayıcı `/download` entegrasyonu).
3. **Küresel Hız Sınırlayıcı (`speedLimitKbps`):**
   - `SegmentedDownloader` içinde `QNetworkReply::setReadBufferSize` TCP geri-basıncı + 100 ms token-bucket zamanlayıcısı (`m_throttleTimer`, stall dedektörü korumalı ve EOF tampon boşaltmalı) ve `VideoDownloader` içinde `yt-dlp --limit-rate` entegrasyonu; aktif indirmeler arasında dinamik paylaştırma; durum çubuğunda hızlı seçim menüsü (`Sınırsız`, `10/5/2/1 MB/s`, `512 KB/s`, `Özel...`).
4. **Süresi Dolan İndirme Adresini Güncelleme (`updateDownloadUrl` / `m_reprobeKeepSegments`):**
   - Sağ tık menüsünden (`İndirme Adresini Güncelle...`) ve yerel köprüden (`POST /action` `"refreshUrl"`) süresi dolan imzalı/CDN bağlantılarını mevcut `.part` dosyasını ve segment ilerlemesini silmeden yeniler; devam etmeden önce yeni URL üzerinde `Range` (206) ve birebir dosya boyutu doğrulaması yapar (uyuşmazlıkta `.part` korunarak temiz hata verilir).
5. **Evrensel Kurumsal/SPA Video Akışı Yakalama, Özel İstek Başlıkları ve Bellek (Blob) Fallback (`extension/media_hook.js`, `extension/background.js`, `extension/content.js`, `extension/popup.js`, `src/server/LocalServer.cpp`, `src/core/VideoDownloader.cpp`, `src/core/SegmentedDownloader.cpp`, `src/core/DownloadManager.cpp`):**
   - `media_hook.js` (`MAIN` world, `document_start`): `URL.createObjectURL` çağrılarını izleyerek gerçek `Blob` nesneleri ile MSE `MediaSource` akışlarını ayırt eder; ayrıca `fetch` ve `XMLHttpRequest` yanıtlarını pasif olarak inceleyerek uzantısız veya `text/plain` olarak sunulan `#EXTM3U` / `#EXT-X-STREAM-INF` master HLS listelerini, çözünürlüklerini ve `<MPD` DASH manifestlerini yakalar.
   - `background.js`: `webRequest.onSendHeaders` ile medya/manifest isteklerindeki güvenli başlıkları (`Authorization`, `Origin`, `X-CSRF-Token`, `X-XSRF-Token`, `X-Auth-Token`, `X-Requested-With`) yakalar; uzantısız `application/octet-stream` medya akışlarını (`resourceType === 'media'` veya `Content-Range` >= 1 MB) algılar; SPA `pushState` geçişlerinde yakalanan medyayı silmez; `cookiesFor(url, referer)` ile hem CHIPS bölümlenmiş (partitioned) çerezleri hem de aynı sitedeki alt yol çerezlerini (örn. Tomcat `/ilkadim/eep` `JSESSIONID`) birleştirir; `smartVideoDownload` ile bilinen platformlar dışındaki sitelerde sayfa URL'si yerine yakalanan master HLS/DASH veya doğrudan medya akışını (ya da `Blob` bellek kaydını / gömülü oynatıcı `<iframe>` adresini) otomatik çözer.
   - `LocalServer` / `VideoDownloader` / `SegmentedDownloader` / `DownloadManager`: `/download` uç noktasında CRLF ve hop-by-hop başlık arındırmalı `headers` ve `title` desteği; `VideoDownloader`'da `--add-header` aktarımı ve ham `.m3u8`/`.mpd` adreslerinde sayfa başlığının korunması; `SegmentedDownloader`'da farklı host yönlendirmelerinde `Authorization` sızıntısı koruması; indirme bittiğinde/hataya düştüğünde hassas `Authorization`/`X-*Token` başlıklarının `downloads.json`'dan temizlenmesi (`scrubSensitiveAuth`).
6. **Video Üstü İndirme Butonunu Kapatma / Sitede Gizleme Kontrolleri (`extension/content.js`, `extension/popup.html`, `extension/popup.js`):**
   - Yüzen **"Bu Videoyu İndir"** çubuğuna tek tıkla o videoda gizleyen `✕` düğmesi eklendi.
   - Açılır menüye (`▾`) **Bu videoda gizle**, **Bu sitede gösterme (`<alan-adı>`)** ve **Video üstü butonu tamamen kapat** seçenekleri eklendi.
   - Eklenti popup penceresine küresel **"Video üstünde indirme butonunu göster"** (`showOverlay`) ve aktif sekme için **"Bu sitede butonu göster (`<alan-adı>`)"** (`disabledHosts`) anahtarları eklendi (`storage.onChanged` ile sayfa yenilemeden anlık senkronize olur). Sessiz ve kontrolsüz arka plan dekoratif döngü videoları otomatik filtrelenir.
7. **macOS `/Applications/HB Download Manager.app` Paketi, Kalıcı Menü Çubuğu İkonu ve Açılışta Başlatma (`scripts/install_macos_app.sh`, `src/ui/TrayManager.*`, `src/utils/MacPlatform.*`, `src/utils/AutoStart.cpp`, `src/main.cpp`):**
   - `scripts/install_macos_app.sh`: Tam çözünürlüklü Retina `AppIcon.icns`, `Info.plist`, ad-hoc `codesign`, `lsregister` kaydı, Native Messaging manifestleri ve `launchctl bootstrap` ile `/Applications/HB Download Manager.app` paketini kurar (macOS Apps / Launchpad / Spotlight'ta kapalıyken de görünür).
   - `TrayManager`: macOS üst menü çubuğu için koyu/açık temaya otomatik uyum sağlayan `@1x`/`@2x` şablon ikonu (`setIsMask(true)`) ve oturum açılış yarışlarına karşı tekrar denemeli `show()` mekanizması eklendi.
   - `MacPlatform::installReopenHandler`: Uygulama arka plan menü çubuğu (`Accessory`) modunda çalışırken `/Applications` veya Apps üzerinden tıklandığında `kAEReopenApplication` (`'rapp'`) olayını yakalayıp ana pencereyi öne getirir.
   - `AutoStart`: `LimitLoadToSessionType=Aqua` ve `KeepAlive={SuccessfulExit=false}` ile her açılışta otomatik başlar ve beklenmedik kapanmalarda menü çubuğu ikonunu korur.
8. **Windows 64-Bit (`x86_64` / MSVC 2022) Portu ve Taşınabilir Paketleme (`src/`, `CMakeLists.txt`, `.github/workflows/ci.yml`):**
   - `SegmentedDownloader`: Windows üzerinde `_wsopen_s` (`_SH_DENYWR`), `WriteFile` + `OVERLAPPED` atomik konumsal yazma, `FlushFileBuffers` durable senkronizasyon ve `_chsize_s` disk ön-ayırma.
   - `BridgeToken`: Win32 `CreateFileW` + `LockFileEx` süreç/iş-parçacığı kilidi, `FILE_FLAG_OPEN_REPARSE_POINT` kontrolü ve atomik `MoveFileExW` yayınlama.
   - `VideoDownloader`: `CREATE_NO_WINDOW` bayrağıyla konsolsuz `yt-dlp.exe`/`ffmpeg.exe` çalıştırma, uygulama dizini ve WinGet/Scoop/Chocolatey keşfi, `taskkill /T /F` süreç ağacı sonlandırma.
   - `native_host_main` & `AutoStart`: `stdin`/`stdout` `_O_BINARY` modu, Chrome/Edge/Brave/Chromium/Vivaldi/Firefox `HKCU\...\NativeMessagingHosts` kayıt defteri kurulumu ve `HKCU\...\CurrentVersion\Run` otomatik başlatma.
   - CI (`windows-x64`): MSVC 2022 x64 + Qt 6.8.3 Release derlemesi, Windows CTest doğrulaması, `windeployqt` çalışma zamanı + gömülü `yt-dlp.exe` & `ffmpeg.exe` ile `HBDownloadManager-Windows-x64.zip` üretimi.

---

## 5. Hızlı Derleme ve Test Komutları (macOS)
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
