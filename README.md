# YuziDPI

**YuziDPI**, Windows için geliştirilmiş, çekirdek sürücüsü gerektirmeyen, tek dosya (`.exe`), ultra hafif (**~1.2 MB RAM**) **Akıllı Yerel Tünel & Ağ Paket Optimizasyon** aracıdır.

*English summary:* **YuziDPI** is a free, open-source (MIT), driverless, single-file native Win32 C++ **Smart Local Proxy (HTTP/SOCKS5) & Network Packet Optimizer** for Windows (~1.2 MB RAM), featuring per-domain/per-application routing rules, Catppuccin Mocha UI with embedded Inter fonts, Per-Monitor High-DPI support, and 19 languages.

> **[⬇ Son Sürümü İndir / Download Latest Release (YuziDPI.exe — v1.1.7)](https://github.com/HolyZephyros/YuziDPI/releases/latest/download/YuziDPI.exe)**

---

## ✨ Özellikler / Features

- **Sürücüsüz & Sıfır Gecikme:** Çekirdek (kernel) sürücüsü kurmaz; sistem düzeyinde ağ filtresi eklemediği için diğer masaüstü uygulamalarıyla çakışmaz ve **0 ms ek gecikme** sağlar.
- **3 Çalışma Kapsamı:**
  1. **Sadece Liste:** Yalnızca eklediğiniz siteleri (`discord.com` vb.), uygulamaları (`.exe`) ve klasörleri tüneller.
  2. **Hariç Tutulanlar:** Belirttiğiniz liste dışındaki tüm bağlantıları yönlendirir.
  3. **Tüm Sistem:** Bilgisayardaki tüm trafiği seçili kademe üzerinden geçirir.
- **6 Canlı Kademe (`1..6`):** Kapatıp açmaya gerek kalmadan tek tıkla kademeler arasında anında canlı geçiş yapar.
- **Tam Discord Uyumluluğu:** Discord'un güncelleyicisi (`Update.exe` / `updater.node`), ses sunucuları ve medya CDN'leri ile kutudan çıktığı gibi çalışır; Windows açılışındaki güncelleme takılmalarını otomatik kurtarır.
- **Kullanıcı Kontrollü OTA Güncelleme:** `Güncelleme Kontrolü` ve `Sormadan Otomatik Kur` anahtarları ile ister tam otomatik, ister üst bardaki sürüm rozetinden tek tıkla manuel güncelleme yapılır.
- **19 Dil Desteği:** Türkçe, İngilizce, Almanca, Fransızca, İspanyolca, Portekizce, İtalyanca, Rusça, Japonca, Korece, Çince, Arapça, Felemenkçe, Lehçe, Hintçe, Endonezce, Tayca, Vietnamca ve Ukraynaca.
- **Catppuccin Mocha & Gömülü Inter Arayüz:** Göz yormayan mat Catppuccin Mocha karanlık tema, `.exe` içine gömülü resmi Inter v20 yazı tipi ve tam Per-Monitor High-DPI (`100%`–`200%`) uyumluluğu.

---

## 🚀 Kurulum & Kaldırma / Usage & Uninstallation

1. [**Releases**](https://github.com/HolyZephyros/YuziDPI/releases/latest) sayfasından `YuziDPI.exe` dosyasını indirin.
2. Herhangi bir kurulum gerektirmez; doğrudan çalıştırın ve **Başlat** düğmesine basın.
3. İsterseniz alt bardan **Oto Bağlan**, **Windows ile Aç** (varsayılan kapalı) ve **Gizli Başlat** seçeneklerini aktif edebilirsiniz.
4. **Kaldırma / Uninstall:** Uygulamadan **Çıkış** yapın (sistem proxy'si otomatik temizlenir), açıksa **Windows ile Aç** seçeneğini kapatın, `YuziDPI.exe` dosyasını ve isteğe bağlı olarak `%APPDATA%\YuziDPI` klasörünü silin.

---

## 🛠️ Derleme (Kaynaktan) / Build from Source

MinGW-w64 (`g++` ve `windres`) ile tek komutla derlenir:

```bat
build.bat
```

---

## 🔐 Code signing policy

Free code signing provided by [SignPath.io](https://signpath.io), certificate by [SignPath Foundation](https://signpath.org).

- **Policy & Privacy details:** See [CODE_SIGNING_POLICY.md](CODE_SIGNING_POLICY.md).
- **Committers, reviewers, and approvers:** [HolyZephyros](https://github.com/HolyZephyros).
- **Privacy policy:** This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.

---

## 📄 Lisans / License

Bu proje [MIT Lisansı](LICENSE) altında açık kaynak olarak lisanslanmıştır.
