# YuziDPI

**YuziDPI**, Windows ve Linux için geliştirilmiş, çekirdek sürücüsü gerektirmeyen, tek dosya, ultra hafif (**~1–3 MB RAM**) **Akıllı Yerel Tünel & Ağ Paket Optimizasyon** aracıdır.

*English summary:* **YuziDPI** is a free, open-source (MIT), driverless, single-file native **Smart Local Proxy (HTTP/SOCKS5) & Network Packet Optimizer** for **Windows (Win32 C++)** and **Linux (GTK3 C++17 + `--headless` CLI)**, featuring per-domain/per-application routing rules, Catppuccin Mocha UI with embedded Inter v20 fonts, High-DPI support, and 19 languages.

### ⬇ İndirme / Download (v1.1.7)

| Platform | Paket / Dosya | İndirme |
|---|---|---|
| **Windows (64-bit)** | Tek dosya taşınabilir `.exe` | [**YuziDPI.exe**](https://github.com/HolyZephyros/YuziDPI/releases/latest/download/YuziDPI.exe) |
| **Fedora / openSUSE / RHEL** | Çift tıkla kurulum (`.rpm`) | [**yuzidpi-x86_64.rpm**](https://github.com/HolyZephyros/YuziDPI/releases/latest/download/yuzidpi-x86_64.rpm) |
| **Ubuntu / Debian / Mint** | Çift tıkla kurulum (`.deb`) | [**yuzidpi-amd64.deb**](https://github.com/HolyZephyros/YuziDPI/releases/latest/download/yuzidpi-amd64.deb) |
| **Diğer Linux (Arch / Taşınabilir)** | Evrensel tek dosya (`x86_64`) | [**yuzidpi-linux-x86_64**](https://github.com/HolyZephyros/YuziDPI/releases/latest/download/yuzidpi-linux-x86_64) |

---

## ✨ Özellikler / Features

- **Sürücüsüz & Sıfır Gecikme:** Çekirdek (kernel) sürücüsü kurmaz; sistem düzeyinde ağ filtresi eklemediği için diğer masaüstü uygulamalarıyla çakışmaz ve **0 ms ek gecikme** sağlar.
- **Çapraz Platform Native (Windows & Linux):** Windows'ta saf Win32/GDI+, Linux'ta saf GTK3/Cairo (Wayland & X11 uyumlu, GNOME/Cinnamon/XFCE `GSettings` + KDE Plasma `kioslaverc` otomatik sistem proxy, `/proc` süreç algılama, AppIndicator3 tepsi ikonu ve dahili `--headless` CLI modu).
- **3 Çalışma Kapsamı:**
  1. **Sadece Liste:** Yalnızca eklediğiniz siteleri (`discord.com` vb.), uygulamaları ve klasörleri tüneller.
  2. **Hariç Tutulanlar:** Belirttiğiniz liste dışındaki tüm bağlantıları yönlendirir.
  3. **Tüm Sistem:** Bilgisayardaki tüm trafiği seçili kademe üzerinden geçirir.
- **6 Canlı Kademe (`1..6`):** Kapatıp açmaya gerek kalmadan tek tıkla kademeler arasında anında canlı geçiş yapar.
- **Tam Discord Uyumluluğu:** Discord güncelleyicisi, ses sunucuları ve medya CDN'leri ile kutudan çıktığı gibi çalışır; açılış takılmalarını otomatik kurtarır.
- **Kullanıcı Kontrollü OTA Güncelleme:** `Güncelleme Kontrolü` ve `Sormadan Otomatik Kur` anahtarları ile ister otomatik, ister üst bardaki sürüm rozetinden tek tıkla manuel güncelleme yapılır.
- **19 Dil Desteği:** Türkçe, İngilizce, Almanca, Fransızca, İspanyolca, Portekizce, İtalyanca, Rusça, Japonca, Korece, Çince, Arapça, Felemenkçe, Lehçe, Hintçe, Endonezce, Tayca, Vietnamca ve Ukraynaca.
- **Catppuccin Mocha & Gömülü Inter Arayüz:** Göz yormayan mat Catppuccin Mocha karanlık tema, ikili içine gömülü resmi Inter v20 yazı tipi ve tam Yüksek DPI (`100%`–`200%`) uyumluluğu.

---

## 🚀 Kurulum & Kullanım / Usage

### Windows
1. [**YuziDPI.exe**](https://github.com/HolyZephyros/YuziDPI/releases/latest/download/YuziDPI.exe) dosyasını indirin ve çalıştırın.
2. **Kaldırma:** Uygulamadan **Çıkış** yapın (sistem proxy'si otomatik temizlenir), açıksa **Windows ile Aç** seçeneğini kapatın, `YuziDPI.exe` ve isteğe bağlı `%APPDATA%\YuziDPI` klasörünü silin.

### Linux — Hazır Paketle Kurulum (Önerilen)
- **Fedora / openSUSE / RHEL:** [**yuzidpi-x86_64.rpm**](https://github.com/HolyZephyros/YuziDPI/releases/latest/download/yuzidpi-x86_64.rpm) dosyasına çift tıklayıp kurun (veya `sudo dnf install ./yuzidpi-x86_64.rpm`) ve uygulama menüsünden **YuziDPI**'ı açın.
- **Ubuntu / Debian / Mint / Pop!_OS:** [**yuzidpi-amd64.deb**](https://github.com/HolyZephyros/YuziDPI/releases/latest/download/yuzidpi-amd64.deb) dosyasına çift tıklayıp kurun (veya `sudo apt install ./yuzidpi-amd64.deb`) ve uygulama menüsünden **YuziDPI**'ı açın.
- **Taşınabilir Tek Dosya (Arch / Diğer Dağıtımlar / Sunucu):**
  ```bash
  chmod +x yuzidpi-linux-x86_64
  ./yuzidpi-linux-x86_64              # Masaüstü arayüzü (Wayland / X11)
  ./yuzidpi-linux-x86_64 --headless   # Arayüzsüz CLI / daemon modu
  ```
- **Kaldırma (Linux):** Uygulamadan çıkın (`org.gnome.system.proxy` / `kioslaverc` otomatik sıfırlanır), paketi kaldırın (`sudo dnf remove yuzidpi` / `sudo apt remove yuzidpi`) ve isteğe bağlı `~/.config/yuzidpi` klasörünü silin.

---

## 🛠️ Kaynaktan Derleme / Build from Source

### Windows
MinGW-w64 (`g++` ve `windres`) ile tek komutla derlenir:
```bat
build.bat
```

### Linux
```bash
# Derleme bağımlılıkları:
# Ubuntu / Debian: sudo apt install -y g++ pkg-config libgtk-3-dev libfontconfig1-dev
# Fedora:          sudo dnf install -y gcc-c++ pkgconf-pkg-config gtk3-devel fontconfig-devel
# Arch Linux:      sudo pacman -S --needed base-devel gtk3 fontconfig

bash linux/build-linux.sh
./linux/yuzidpi-linux-x86_64
```

---

## 📄 Lisans / License

Bu proje [MIT Lisansı](LICENSE) altında açık kaynak olarak lisanslanmıştır.
