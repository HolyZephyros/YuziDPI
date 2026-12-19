#pragma once

#include "https_client.h"
#include "dpi_engine.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <fstream>
#include <mutex>
#include <string>

#define YUZIDPI_VERSION_STR   "1.1.7"
#define YUZIDPI_VERSION_TAG   "v1.1.7"

enum OtaUiState : int {
    OTA_UI_IDLE       = 0,
    OTA_UI_CHECKING   = 1,
    OTA_UI_UP_TO_DATE = 2,
    OTA_UI_AVAILABLE  = 3,
    OTA_UI_INSTALLING = 4
};

typedef void (*OtaStatusNotifyCb)(OtaUiState state);
typedef void (*OtaRestartNotifyCb)();

struct OtaSharedState {
    std::atomic<int>  state{OTA_UI_IDLE};
    std::atomic<bool> busy{false};
    std::mutex        mtx;
    std::string       availableTag;
    std::string       availableUrl;
    std::atomic<OtaStatusNotifyCb>  statusCb{nullptr};
    std::atomic<OtaRestartNotifyCb> restartCb{nullptr};
};

static OtaSharedState g_ota;

struct OtaJobCtx {
    bool autoInstall;
    bool isManual;
    bool installCachedOnly;
};

static inline void CleanupOldOtaFilesLinux() {
    std::string exePath = ZeroDpiEngine::GetSelfExePath();
    if (exePath.empty() || exePath[0] != '/') return;
    unlink((exePath + ".old").c_str());
    unlink((exePath + ".update").c_str());
}

static inline void ParseSemVerLinux(const std::string& s, int& maj, int& min, int& pat) {
    maj = 0; min = 0; pat = 0;
    size_t i = 0;
    while (i < s.size() && (s[i] < '0' || s[i] > '9')) ++i;
    if (i < s.size()) {
        sscanf(s.c_str() + i, "%d.%d.%d", &maj, &min, &pat);
    }
}

static inline bool IsRemoteVersionNewerLinux(const std::string& localVer, const std::string& remoteTag) {
    int lMaj = 0, lMin = 0, lPat = 0;
    int rMaj = 0, rMin = 0, rPat = 0;
    ParseSemVerLinux(localVer, lMaj, lMin, lPat);
    ParseSemVerLinux(remoteTag, rMaj, rMin, rPat);
    if (rMaj != lMaj) return rMaj > lMaj;
    if (rMin != lMin) return rMin > lMin;
    return rPat > lPat;
}

static inline std::string ExtractJsonStringFieldLinux(const std::string& json, const char* key, size_t startPos = 0) {
    std::string pattern = std::string("\"") + key + "\"";
    size_t pos = json.find(pattern, startPos);
    if (pos == std::string::npos) return "";
    pos = json.find(':', pos + pattern.size());
    if (pos == std::string::npos) return "";
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return "";
    size_t endPos = json.find('"', pos + 1);
    if (endPos == std::string::npos) return "";
    return json.substr(pos + 1, endPos - (pos + 1));
}

static inline std::string FindLinuxAssetDownloadUrl(const std::string& json) {
    static const std::string kSuffix = "/yuzidpi-linux-x86_64";
    size_t pos = 0;
    while (true) {
        std::string url = ExtractJsonStringFieldLinux(json, "browser_download_url", pos);
        if (url.empty()) break;
        if (url.size() >= kSuffix.size() &&
            url.compare(url.size() - kSuffix.size(), kSuffix.size(), kSuffix) == 0) {
            return url;
        }
        size_t next = json.find(url, pos);
        if (next == std::string::npos) break;
        pos = next + url.size();
    }
    return "";
}

static inline bool IsSelfBinaryWritableLinux() {
    std::string exePath = ZeroDpiEngine::GetSelfExePath();
    if (exePath.empty() || exePath[0] != '/') return false;
    size_t sl = exePath.rfind('/');
    std::string parentDir = (sl != std::string::npos) ? exePath.substr(0, sl) : ".";
    return access(parentDir.c_str(), W_OK) == 0;
}

static inline bool VerifyStagedElfSafe(const std::string& filePath) {
    struct stat st{};
    if (stat(filePath.c_str(), &st) != 0) return false;
    if (st.st_size < 150 * 1024 || st.st_size > 50 * 1024 * 1024) return false;

    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs.is_open()) return false;
    uint8_t hdr[16] = {0};
    ifs.read((char*)hdr, sizeof(hdr));
    if (ifs.gcount() < 16) return false;
    // ELF64 magic: 0x7F 'E' 'L' 'F', class=2 (64-bit)
    return (hdr[0] == 0x7F && hdr[1] == 'E' && hdr[2] == 'L' && hdr[3] == 'F' && hdr[4] == 2);
}

static inline void NotifyOtaUiLinux(OtaUiState st) {
    g_ota.state.store((int)st);
    if (OtaStatusNotifyCb cb = g_ota.statusCb.load()) {
        cb(st);
    }
}

static inline bool StageAndRestartOtaLinux(const std::string& downloadUrl) {
    if (downloadUrl.empty()) return false;
    std::string exePath = ZeroDpiEngine::GetSelfExePath();
    if (exePath.empty() || exePath[0] != '/') return false;

    // Only attempt in-place binary replacement when binary's directory is writable by current user
    size_t sl = exePath.rfind('/');
    std::string parentDir = (sl != std::string::npos) ? exePath.substr(0, sl) : ".";
    if (access(parentDir.c_str(), W_OK) != 0) {
        return false;
    }

    std::string updPath = exePath + ".update";
    std::string oldPath = exePath + ".old";

    if (!YuziHttps::DownloadBinary(downloadUrl, updPath, 25, 150 * 1024, 50 * 1024 * 1024)) {
        unlink(updPath.c_str());
        return false;
    }

    if (!VerifyStagedElfSafe(updPath)) {
        unlink(updPath.c_str());
        return false;
    }

    chmod(updPath.c_str(), 0755);

    unlink(oldPath.c_str());
    if (rename(exePath.c_str(), oldPath.c_str()) != 0) {
        unlink(updPath.c_str());
        return false;
    }

    if (rename(updPath.c_str(), exePath.c_str()) != 0) {
        rename(oldPath.c_str(), exePath.c_str());
        unlink(updPath.c_str());
        return false;
    }

    if (OtaRestartNotifyCb cb = g_ota.restartCb.load()) {
        cb();
        return true;
    }
    return false;
}

static inline void* OtaWorkerThreadLinux(void* param) {
    OtaJobCtx* ctx = (OtaJobCtx*)param;
    if (!ctx) return nullptr;
    bool autoInstall = ctx->autoInstall;
    bool isManual = ctx->isManual;
    bool installCachedOnly = ctx->installCachedOnly;
    delete ctx;

    if (g_ota.busy.exchange(true)) return nullptr;

    if (installCachedOnly) {
        std::string cachedUrl;
        {
            std::lock_guard<std::mutex> lock(g_ota.mtx);
            cachedUrl = g_ota.availableUrl;
        }
        if (!cachedUrl.empty()) {
            NotifyOtaUiLinux(OTA_UI_INSTALLING);
            if (!StageAndRestartOtaLinux(cachedUrl)) {
                NotifyOtaUiLinux(OTA_UI_AVAILABLE);
            }
        } else {
            NotifyOtaUiLinux(OTA_UI_IDLE);
        }
        g_ota.busy.store(false);
        return nullptr;
    }

    if (!isManual) {
        sleep(2);
    } else {
        NotifyOtaUiLinux(OTA_UI_CHECKING);
    }

    std::string json;
    if (!YuziHttps::GetJson("https://api.github.com/repos/HolyZephyros/YuziDPI/releases/latest",
                            "application/vnd.github+json", 6, json)) {
        NotifyOtaUiLinux(OTA_UI_IDLE);
        g_ota.busy.store(false);
        return nullptr;
    }

    std::string latestTag = ExtractJsonStringFieldLinux(json, "tag_name");
    if (latestTag.empty() || !IsRemoteVersionNewerLinux(YUZIDPI_VERSION_STR, latestTag)) {
        NotifyOtaUiLinux(isManual ? OTA_UI_UP_TO_DATE : OTA_UI_IDLE);
        g_ota.busy.store(false);
        return nullptr;
    }

    std::string downloadUrl = FindLinuxAssetDownloadUrl(json);
    if (downloadUrl.empty()) {
        NotifyOtaUiLinux(OTA_UI_IDLE);
        g_ota.busy.store(false);
        return nullptr;
    }

    {
        std::lock_guard<std::mutex> lock(g_ota.mtx);
        g_ota.availableTag = latestTag;
        g_ota.availableUrl = downloadUrl;
    }

    if (autoInstall) {
        NotifyOtaUiLinux(OTA_UI_INSTALLING);
        if (!StageAndRestartOtaLinux(downloadUrl)) {
            NotifyOtaUiLinux(OTA_UI_AVAILABLE);
        }
    } else {
        NotifyOtaUiLinux(OTA_UI_AVAILABLE);
    }

    g_ota.busy.store(false);
    return nullptr;
}

static inline void StartOtaJobLinux(bool autoInstall, bool isManual, bool installCachedOnly = false) {
    if (g_ota.busy.load()) return;
    OtaJobCtx* ctx = new OtaJobCtx{ autoInstall, isManual, installCachedOnly };
    pthread_t tid{};
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&tid, &attr, OtaWorkerThreadLinux, ctx) != 0) {
        delete ctx;
    }
    pthread_attr_destroy(&attr);
}
