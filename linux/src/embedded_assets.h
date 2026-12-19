#pragma once

#include <fontconfig/fontconfig.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <pwd.h>
#include <fstream>
#include <string>

extern "C" {
    extern const uint8_t _binary_inter_regular_ttf_start[];
    extern const uint8_t _binary_inter_regular_ttf_end[];
    extern const uint8_t _binary_inter_semibold_ttf_start[];
    extern const uint8_t _binary_inter_semibold_ttf_end[];
    extern const uint8_t _binary_logo_png_start[];
    extern const uint8_t _binary_logo_png_end[];
}

namespace YuziAssets {

static inline std::string GetCacheDir() {
    const char* xdg = getenv("XDG_CACHE_HOME");
    std::string base;
    if (xdg && xdg[0]) {
        base = xdg;
    } else {
        const char* home = getenv("HOME");
        if (!home || !home[0]) {
            struct passwd* pw = getpwuid(getuid());
            home = (pw && pw->pw_dir) ? pw->pw_dir : "/tmp";
        }
        base = std::string(home) + "/.cache";
    }
    mkdir(base.c_str(), 0755);
    std::string dir = base + "/yuzidpi";
    mkdir(dir.c_str(), 0755);
    return dir;
}

static inline bool EnsureBlobExtracted(const std::string& path, const uint8_t* start, const uint8_t* end) {
    size_t expectedSz = (size_t)(end - start);
    if (expectedSz == 0) return false;
    struct stat st{};
    if (stat(path.c_str(), &st) == 0 && (size_t)st.st_size == expectedSz) {
        return true;
    }
    std::string tmp = path + ".tmp";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write((const char*)start, (std::streamsize)expectedSz);
    ofs.close();
    if (!ofs.good()) {
        unlink(tmp.c_str());
        return false;
    }
    return (rename(tmp.c_str(), path.c_str()) == 0);
}

static inline void InitEmbeddedFontsAndIcon(bool& outHasInter, std::string& outIconDir, std::string& outIconPath) {
    outHasInter = false;
    std::string cacheDir = GetCacheDir();
    outIconDir = cacheDir;
    outIconPath = cacheDir + "/yuzidpi.png";

    EnsureBlobExtracted(outIconPath, _binary_logo_png_start, _binary_logo_png_end);

    std::string regPath  = cacheDir + "/Inter-Regular.ttf";
    std::string semiPath = cacheDir + "/Inter-SemiBold.ttf";
    bool okReg  = EnsureBlobExtracted(regPath,  _binary_inter_regular_ttf_start,  _binary_inter_regular_ttf_end);
    bool okSemi = EnsureBlobExtracted(semiPath, _binary_inter_semibold_ttf_start, _binary_inter_semibold_ttf_end);

    if (okReg || okSemi) {
        FcInit();
        FcConfig* cfg = FcConfigGetCurrent();
        bool added1 = okReg  && (FcConfigAppFontAddFile(cfg, (const FcChar8*)regPath.c_str())  == FcTrue);
        bool added2 = okSemi && (FcConfigAppFontAddFile(cfg, (const FcChar8*)semiPath.c_str()) == FcTrue);
        outHasInter = (added1 || added2);
    }
}

static inline GdkPixbuf* LoadEmbeddedLogoPixbuf() {
    size_t sz = (size_t)(_binary_logo_png_end - _binary_logo_png_start);
    if (sz == 0) return nullptr;
    GdkPixbufLoader* loader = gdk_pixbuf_loader_new_with_type("png", nullptr);
    if (!loader) return nullptr;
    GdkPixbuf* pix = nullptr;
    if (gdk_pixbuf_loader_write(loader, _binary_logo_png_start, sz, nullptr) &&
        gdk_pixbuf_loader_close(loader, nullptr)) {
        pix = gdk_pixbuf_loader_get_pixbuf(loader);
        if (pix) g_object_ref(pix);
    }
    g_object_unref(loader);
    return pix;
}

} // namespace YuziAssets
