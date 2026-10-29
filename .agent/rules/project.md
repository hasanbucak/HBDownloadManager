# HB Download Manager — Workspace Kuralları ve Cihazlar Arası Bağlam

Bu depo Linux (Ubuntu) ve macOS (MacBook) arasında aktif olarak geliştirilmektedir. Her yeni oturumda işe başlamadan önce **mutlaka `.agent/memory/MEMORY.md` dosyasını oku**.

## 1. Geliştirme ve Kodlama Kuralları
- **Dil / Standart:** C++17, Qt 6.x (Qt 5.15 geriye uyumluluğu korunmalı). *(Not: Global kurallardaki C++98 kuralı yalnızca gömülü PaySol/DCP cihaz projeleri içindir; HB Download Manager masaüstü projesi C++17 kullanır).*
- **İsimlendirme:** Üye değişkenler `m_`, statik değişkenler `s_` ile başlar.
- **Qt Kuralları:** QObject parent-child hiyerarşisi esastır. Sinyal yayarken `emit` zorunludur. Signal `at*`, slot `on*` ile başlar.
- **Çeviri:** Kaynak dil Türkçe'dir (`tr("...")`), İngilizce katalog `translations/hbdm_en.ts` içindedir.

## 2. Git ve Güvenlik Kuralları (KESİN)
- **Commit Formatı:** `type(scope): message` — İngilizce emir kipi, başlık ≤ 70 karakter.
- **`Co-Authored-By` YASAĞI:** Commit mesajlarına **KESİNLİKLE `Co-Authored-By` imzası EKLEME**.
- **`git push` YASAĞI:** Kullanıcıdan açık onay almadan **ASLA `git push` YAPMA**.
- **Test Güvenliği:** Testler gerçek kullanıcı yapılandırmasına (`~/.config/hb-download-manager/downloads.json`, `bridge-token` veya macOS eşdeğeri) **asla dokunmamalıdır**. Tüm testlerde `tests/test_guard.h` izolasyonu korunmalıdır.

## 3. Çoklu Platform (Linux / macOS / Windows) İlkeleri
- Linux tarafı `development` dalında tamamlanmış ve tüm birim/entegrasyon testleri (`./run_tests.sh` ve `ctest`) %100 geçer durumdadır.
- macOS çalışmaları `mac-development` dalında yürütülür; Linux uyumluluğunu bozmadan `#ifdef Q_OS_MACOS` / `#ifdef Q_OS_LINUX` / `#ifdef Q_OS_WIN` bloklarıyla platform farkları soyutlanmalıdır.
