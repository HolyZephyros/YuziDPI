#include "dpi_engine.h"
#include "https_client.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <limits.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <fstream>
#include <sstream>

static uint64_t GetTickCount64Ms() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

static void SleepMs(uint32_t ms) {
    struct timespec req{};
    req.tv_sec = ms / 1000;
    req.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {}
}

static bool SpawnThread(pthread_t* outThread, void* (*fn)(void*), void* arg, bool detached) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    size_t stackSz = 256 * 1024;
#ifdef PTHREAD_STACK_MIN
    if (stackSz < (size_t)PTHREAD_STACK_MIN) stackSz = (size_t)PTHREAD_STACK_MIN;
#endif
    pthread_attr_setstacksize(&attr, stackSz);
    if (detached) {
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    }
    pthread_t tid{};
    int rc = pthread_create(outThread ? outThread : &tid, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return (rc == 0);
}

static void SetSocketTimeouts(int fd, int recvMs, int sendMs) {
    if (fd < 0) return;
    if (recvMs > 0) {
        struct timeval tv{};
        tv.tv_sec = recvMs / 1000;
        tv.tv_usec = (recvMs % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    }
    if (sendMs > 0) {
        struct timeval tv{};
        tv.tv_sec = sendMs / 1000;
        tv.tv_usec = (sendMs % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }
}

static bool SendAllExact(int fd, const uint8_t* buf, int len) {
    int total = 0;
    while (total < len) {
        ssize_t n = send(fd, buf + total, (size_t)(len - total), MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        total += (int)n;
    }
    return true;
}

static std::string ToLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return out;
}

static bool ContainsCaseInsensitive(const std::string& hay, const std::string& needle) {
    if (needle.empty() || hay.size() < needle.size()) return false;
    std::string lh = ToLowerAscii(hay);
    std::string ln = ToLowerAscii(needle);
    return lh.find(ln) != std::string::npos;
}

static std::string ExtractFileName(const std::string& path) {
    size_t pos = path.find_last_of('/');
    if (pos != std::string::npos && pos + 1 < path.size()) {
        return path.substr(pos + 1);
    }
    return path;
}

static std::string TrimSpaces(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

static std::string GetUserHomeDir() {
    const char* home = getenv("HOME");
    if (home && home[0]) return std::string(home);
    struct passwd* pw = getpwuid(getuid());
    if (pw && pw->pw_dir) return std::string(pw->pw_dir);
    return "/tmp";
}

static bool EnsureDirRecursive(const std::string& path, mode_t mode = 0755) {
    if (path.empty()) return false;
    std::string cur;
    size_t start = 0;
    if (path[0] == '/') {
        cur = "/";
        start = 1;
    }
    while (start <= path.size()) {
        size_t slash = path.find('/', start);
        std::string part = (slash == std::string::npos) ? path.substr(start) : path.substr(start, slash - start);
        if (!part.empty()) {
            if (!cur.empty() && cur.back() != '/') cur.push_back('/');
            cur += part;
            if (mkdir(cur.c_str(), mode) != 0 && errno != EEXIST) {
                return false;
            }
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return true;
}

static bool PathExists(const std::string& p) {
    struct stat st{};
    return (stat(p.c_str(), &st) == 0);
}

struct ClientWorkerCtx {
    ZeroDpiEngine* engine;
    int sock;
    bool isSocks5;
};

struct RelayHalfCtx {
    int src;
    int dst;
    bool isPlainHttp;
};

static bool NormalizeHttpProxyRequest(const char* buf, int len, std::string& outData) {
    if (len < 14) return false;
    const char* sp1 = (const char*)memchr(buf, ' ', 10);
    if (!sp1) return false;
    size_t methodLen = (size_t)(sp1 - buf);
    if (methodLen < 3 || methodLen > 7) return false;
    if ((size_t)len < methodLen + 10) return false;
    if (strncasecmp(sp1 + 1, "http://", 7) != 0) return false;

    const char* lineEnd = (const char*)memchr(sp1 + 8, '\n', (size_t)(len - (int)(sp1 + 8 - buf)));
    if (!lineEnd) return false;

    const char* hostStart = sp1 + 8;
    const char* sp2 = (const char*)memchr(hostStart, ' ', (size_t)(lineEnd - hostStart));
    if (!sp2) return false;

    const char* slashPos = (const char*)memchr(hostStart, '/', (size_t)(sp2 - hostStart));
    outData.clear();
    outData.reserve((size_t)len);
    outData.append(buf, methodLen + 1);
    if (slashPos && slashPos < sp2) {
        outData.append(slashPos, (size_t)(len - (int)(slashPos - buf)));
    } else {
        outData.push_back('/');
        outData.append(sp2, (size_t)(len - (int)(sp2 - buf)));
    }

    size_t hdrEnd = outData.find("\r\n\r\n");
    size_t pPos = outData.find("\r\nProxy-Connection:");
    if (pPos == std::string::npos || (hdrEnd != std::string::npos && pPos > hdrEnd)) {
        pPos = outData.find("\r\nproxy-connection:");
    }
    if (pPos != std::string::npos && (hdrEnd == std::string::npos || pPos < hdrEnd)) {
        outData.erase(pPos + 2, 6);
    }
    return true;
}

static void* RelayHalfThread(void* param) {
    RelayHalfCtx* ctx = (RelayHalfCtx*)param;
    std::vector<char> buf(16384);
    std::string rewritten;
    while (true) {
        ssize_t r = recv(ctx->src, buf.data(), buf.size(), 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        const char* sendPtr = buf.data();
        int sendLen = (int)r;
        if (ctx->isPlainHttp && NormalizeHttpProxyRequest(buf.data(), (int)r, rewritten)) {
            sendPtr = rewritten.data();
            sendLen = (int)rewritten.size();
        }
        if (!SendAllExact(ctx->dst, (const uint8_t*)sendPtr, sendLen)) break;
    }
    shutdown(ctx->dst, SHUT_RDWR);
    shutdown(ctx->src, SHUT_RDWR);
    delete ctx;
    return nullptr;
}

std::string ZeroDpiEngine::GetConfigDir() {
    const char* xdg = getenv("XDG_CONFIG_HOME");
    std::string base = (xdg && xdg[0]) ? std::string(xdg) : (GetUserHomeDir() + "/.config");
    std::string dir = base + "/yuzidpi";
    EnsureDirRecursive(dir, 0700);
    return dir;
}

std::string ZeroDpiEngine::GetConfigIniPath() {
    return GetConfigDir() + "/yuzidpi.ini";
}

std::string ZeroDpiEngine::GetSelfExePath() {
    char buf[PATH_MAX] = {0};
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        std::string s(buf);
        const std::string delSuffix = " (deleted)";
        if (s.size() > delSuffix.size() && s.compare(s.size() - delSuffix.size(), delSuffix.size(), delSuffix) == 0) {
            s.resize(s.size() - delSuffix.size());
        }
        return s;
    }
    return "yuzidpi";
}

double ZeroDpiEngine::GetCurrentRamMb() {
    std::ifstream ifs("/proc/self/statm");
    long sizePages = 0, rssPages = 0;
    if (ifs >> sizePages >> rssPages && rssPages > 0) {
        long pageSz = sysconf(_SC_PAGESIZE);
        if (pageSz <= 0) pageSz = 4096;
        return ((double)rssPages * (double)pageSz) / (1024.0 * 1024.0);
    }
    return 2.0;
}

ZeroDpiEngine::ZeroDpiEngine() {
    signal(SIGPIPE, SIG_IGN);

    const char* defaultDomains[] = {
        "discord.com",
        "updates.discord.com",
        "gateway.discord.gg",
        "cdn.discordapp.com",
        "media.discordapp.net",
        "dl.discordapp.net",
        "discord.gg",
        "discordapp.com",
        "discord.media",
        "roblox.com",
        "wattpad.com",
        "imgur.com",
        "pastebin.com"
    };

    std::string home = GetUserHomeDir();
    std::vector<std::string> discordDirs = {
        "/usr/share/discord",
        "/opt/discord",
        "/opt/Discord",
        "/usr/lib/discord",
        "/usr/lib64/discord",
        "/var/lib/flatpak/app/com.discordapp.Discord",
        home + "/.local/share/flatpak/app/com.discordapp.Discord",
        "/var/lib/flatpak/app/dev.vencord.Vesktop",
        home + "/.local/share/flatpak/app/dev.vencord.Vesktop",
        "/snap/discord",
        home + "/.local/share/discord"
    };
    for (const auto& dir : discordDirs) {
        if (PathExists(dir)) {
            AddTunnelItem(ITEM_FOLDER, dir);
        }
    }

    for (const char* d : defaultDomains) {
        AddTunnelItem(ITEM_DOMAIN, d);
    }
}

ZeroDpiEngine::~ZeroDpiEngine() {
    Stop();
    if (m_proxyOwned.load()) {
        EnableSystemSmartPac(false);
    }
}

const char* ZeroDpiEngine::GetStageShortName(BypassStage stage) {
    switch (stage) {
        case STAGE_0_DIRECT:          return "Kademe 0 - Doğrudan Geçiş";
        case STAGE_1_FAST_TLS_REC:    return "Kademe 1 - En Hafif";
        case STAGE_2_DUAL_PKT_0MS:    return "Kademe 2 - Hafif";
        case STAGE_3_MICRO_1MS:       return "Kademe 3 - Orta";
        case STAGE_4_HYBRID_SUPER:    return "Kademe 4 - Güçlü";
        case STAGE_5_ANYCAST_ULTRA:   return "Kademe 5 - Çok Güçlü";
        case STAGE_6_UPSTREAM_TUNNEL: return "Kademe 6 - Maksimum";
        default:                      return "Bilinmeyen Kademe";
    }
}

void ZeroDpiEngine::Log(const char* fmt, ...) {
    EngineLogCallback cb = m_logCb.load();
    if (!cb) return;
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    cb(buf);
}

void ZeroDpiEngine::RegisterRelaySocket(int s) {
    if (s < 0) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    m_activeRelaySocks.push_back(s);
}

void ZeroDpiEngine::UnregisterRelaySocket(int s) {
    if (s < 0) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = std::find(m_activeRelaySocks.begin(), m_activeRelaySocks.end(), s);
    if (it != m_activeRelaySocks.end()) {
        m_activeRelaySocks.erase(it);
    }
}

void ZeroDpiEngine::ApplyLiveSwitch(bool stageChanged) {
    std::vector<int> toReset;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (stageChanged) {
            m_dohCache.clear();
        }
        toReset = m_activeRelaySocks;
    }

    if (m_running.load()) {
        if (!stageChanged && m_applySystemProxy.load() && m_useSystemPac.load()) {
            EnableSystemSmartPac(true);
        }
        for (int s : toReset) {
            if (s >= 0) shutdown(s, SHUT_RDWR);
        }
        if (EngineStateCallback cb = m_stateCb.load()) {
            cb((BypassStage)m_activeStage.load(), true, m_lastLatencyMs.load());
        }
    }
}

void ZeroDpiEngine::SetScopeMode(TunnelScopeMode mode) {
    int m = (int)mode;
    if (m < SCOPE_ONLY_LISTED || m > SCOPE_FULL_SYSTEM) m = SCOPE_ONLY_LISTED;
    int prev = m_scopeMode.exchange(m);
    if (prev != m && m_running.load()) {
        ApplyLiveSwitch(false);
    }
}

void ZeroDpiEngine::SetSelectedMode(int mode) {
    int st = (mode >= STAGE_1_FAST_TLS_REC && mode <= STAGE_6_UPSTREAM_TUNNEL) ? mode : STAGE_2_DUAL_PKT_0MS;
    int prev = m_selectedMode.exchange(st);
    m_activeStage.store(st);
    if (prev != st && m_running.load()) {
        ApplyLiveSwitch(true);
    }
}

void ZeroDpiEngine::AddTunnelItem(TunnelItemType type, const std::string& pathOrDomain, bool isExcluded) {
    if (pathOrDomain.empty()) return;
    std::string cleanVal = TrimSpaces(pathOrDomain);
    if (type == ITEM_DOMAIN) {
        while (!cleanVal.empty() && cleanVal.back() == '/') cleanVal.pop_back();
        if (strncasecmp(cleanVal.c_str(), "https://", 8) == 0) cleanVal.erase(0, 8);
        else if (strncasecmp(cleanVal.c_str(), "http://", 7) == 0) cleanVal.erase(0, 7);
        if (strncasecmp(cleanVal.c_str(), "*.", 2) == 0) cleanVal.erase(0, 2);
        if (strncasecmp(cleanVal.c_str(), "www.", 4) == 0) cleanVal.erase(0, 4);
        size_t cutPos = cleanVal.find_first_of("/?#: \t'\"\\");
        if (cutPos != std::string::npos) cleanVal.resize(cutPos);
        while (!cleanVal.empty() && cleanVal.front() == '.') cleanVal.erase(cleanVal.begin());
        while (!cleanVal.empty() && cleanVal.back() == '.') cleanVal.pop_back();
        if (cleanVal.find('.') == std::string::npos) return;
        cleanVal = ToLowerAscii(cleanVal);
    }
    if (cleanVal.empty()) return;

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (const auto& existing : m_tunnelItems) {
            if (existing.type == type && existing.isExcluded == isExcluded &&
                strcasecmp(existing.pathOrDomain.c_str(), cleanVal.c_str()) == 0) {
                return;
            }
        }
        TunnelTargetItem item;
        item.type = type;
        item.pathOrDomain = cleanVal;
        item.displayName = (type == ITEM_DOMAIN) ? cleanVal : ExtractFileName(cleanVal);
        item.enabled = true;
        item.isExcluded = isExcluded;
        m_tunnelItems.push_back(item);
    }
    if (m_running.load()) ApplyLiveSwitch(false);
}

void ZeroDpiEngine::ToggleTunnelItemRule(int index) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (index >= 0 && index < (int)m_tunnelItems.size()) {
            m_tunnelItems[index].isExcluded = !m_tunnelItems[index].isExcluded;
        }
    }
    if (m_running.load()) ApplyLiveSwitch(false);
}

void ZeroDpiEngine::RemoveTunnelItem(int index) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (index >= 0 && index < (int)m_tunnelItems.size()) {
            m_tunnelItems.erase(m_tunnelItems.begin() + index);
        }
    }
    if (m_running.load()) ApplyLiveSwitch(false);
}

std::vector<TunnelTargetItem> ZeroDpiEngine::GetTunnelItems() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_tunnelItems;
}

bool ZeroDpiEngine::IsUserExcludedHost(const std::string& host) const {
    std::string h = ToLowerAscii(host);
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& item : m_tunnelItems) {
        if (!item.isExcluded || !item.enabled || item.type != ITEM_DOMAIN) continue;
        std::string d = ToLowerAscii(item.pathOrDomain);
        if (d.empty()) continue;
        if (h == d) return true;
        if (h.size() > d.size() && h.compare(h.size() - d.size(), d.size(), d) == 0 &&
            h[h.size() - d.size() - 1] == '.') {
            return true;
        }
    }
    return false;
}

bool ZeroDpiEngine::IsTargetInBypassList(const std::string& host) const {
    int scope = m_scopeMode.load();
    if (scope == SCOPE_FULL_SYSTEM) return true;
    if (scope == SCOPE_ALL_EXCEPT_EXCLUDED) {
        return !IsUserExcludedHost(host);
    }

    std::string h = ToLowerAscii(host);
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& item : m_tunnelItems) {
        if (item.isExcluded || !item.enabled) continue;
        if (item.type == ITEM_DOMAIN) {
            std::string d = ToLowerAscii(item.pathOrDomain);
            if (d.empty()) continue;
            if (h == d) return true;
            if (h.size() > d.size() && h.compare(h.size() - d.size(), d.size(), d) == 0 &&
                h[h.size() - d.size() - 1] == '.') {
                return true;
            }
        }
    }
    return false;
}

struct CachedPidImage {
    std::string fullPath;
    std::string exeName;
    uint64_t expireTickMs{0};
};

// /proc/net/tcp + /proc/<pid>/fd üzerinden yerel loopback soketinin sahibi olan süreci root gerekmeden bulur
static unsigned long FindLoopbackClientInode(uint16_t clientPortHost) {
    char portHex[8];
    snprintf(portHex, sizeof(portHex), "%04X", (unsigned)clientPortHost);
    std::string matchV4 = std::string("0100007F:") + portHex;
    std::string matchV6 = std::string("0000000000000000FFFF00000100007F:") + portHex;

    auto scanProcNet = [&](const char* path, const std::string& matchAddr) -> unsigned long {
        std::ifstream ifs(path);
        if (!ifs.is_open()) return 0;
        std::string line;
        std::getline(ifs, line); // header
        while (std::getline(ifs, line)) {
            std::istringstream iss(line);
            std::string sl, localAddr, remAddr, st, txrx, trtm, retrnsmt, uidStr, timeout;
            unsigned long inode = 0;
            if (!(iss >> sl >> localAddr >> remAddr >> st >> txrx >> trtm >> retrnsmt >> uidStr >> timeout >> inode)) {
                continue;
            }
            if (localAddr == matchAddr && inode > 0) {
                return inode;
            }
        }
        return 0;
    };

    unsigned long ino = scanProcNet("/proc/net/tcp", matchV4);
    if (ino == 0) ino = scanProcNet("/proc/net/tcp6", matchV6);
    return ino;
}

static pid_t ReadProcParentPid(pid_t pid) {
    char stPath[64];
    snprintf(stPath, sizeof(stPath), "/proc/%d/status", (int)pid);
    std::ifstream ifs(stPath);
    if (!ifs.is_open()) return 0;
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.rfind("PPid:", 0) == 0) {
            return (pid_t)atoi(TrimSpaces(line.substr(5)).c_str());
        }
    }
    return 0;
}

static std::string UnescapeSystemdUnitName(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 3 < s.size() && s[i + 1] == 'x') {
            char hex[3] = { s[i + 2], s[i + 3], '\0' };
            char* endp = nullptr;
            unsigned long v = strtoul(hex, &endp, 16);
            if (endp == hex + 2 && v > 0 && v < 128) {
                out.push_back((char)v);
                i += 3;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

static std::string ReadProcFlatpakIdFromCgroup(pid_t pid) {
    char cgPath[64];
    snprintf(cgPath, sizeof(cgPath), "/proc/%d/cgroup", (int)pid);
    std::ifstream ifs(cgPath);
    if (!ifs.is_open()) return "";
    std::string line;
    while (std::getline(ifs, line)) {
        size_t pos = line.find("app-flatpak-");
        if (pos == std::string::npos) continue;
        size_t idStart = pos + 12;
        size_t scopePos = line.find(".scope", idStart);
        if (scopePos == std::string::npos || scopePos <= idStart) continue;
        std::string middle = line.substr(idStart, scopePos - idStart);
        size_t dash = middle.rfind('-');
        if (dash != std::string::npos && dash + 1 < middle.size()) {
            bool allDigits = true;
            for (size_t i = dash + 1; i < middle.size(); ++i) {
                if (middle[i] < '0' || middle[i] > '9') { allDigits = false; break; }
            }
            if (allDigits) middle.resize(dash);
        }
        if (!middle.empty()) return UnescapeSystemdUnitName(middle);
    }
    return "";
}

static bool IsYuziProxyUrlValue(const std::string& val, uint16_t activeHttpPort) {
    if (val.rfind("http://127.0.0.1:31", 0) == 0) return true;
    if (activeHttpPort > 0) {
        std::string exact = "http://127.0.0.1:" + std::to_string(activeHttpPort);
        if (val == exact) return true;
    }
    return false;
}

static void ReadProcEnvironSingle(pid_t pid, uint16_t activeHttpPort, std::string& outFlatpakId, bool& outHasYuziProxy) {
    char envPath[64];
    snprintf(envPath, sizeof(envPath), "/proc/%d/environ", (int)pid);
    int fd = open(envPath, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;

    std::string buf;
    buf.reserve(4096);
    char chunk[4096];
    ssize_t r = 0;
    while (buf.size() < 65536 && (r = read(fd, chunk, sizeof(chunk))) > 0) {
        buf.append(chunk, (size_t)r);
    }
    close(fd);

    size_t pos = 0;
    while (pos < buf.size()) {
        size_t nul = buf.find('\0', pos);
        size_t end = (nul == std::string::npos) ? buf.size() : nul;
        if (end > pos) {
            std::string entry = buf.substr(pos, end - pos);
            if (outFlatpakId.empty() && entry.rfind("FLATPAK_ID=", 0) == 0) {
                outFlatpakId = entry.substr(11);
            } else if (!outHasYuziProxy) {
                const char* prefixes[] = { "https_proxy=", "HTTPS_PROXY=", "http_proxy=", "HTTP_PROXY=" };
                for (const char* pref : prefixes) {
                    size_t plen = strlen(pref);
                    if (entry.rfind(pref, 0) == 0 && IsYuziProxyUrlValue(entry.substr(plen), activeHttpPort)) {
                        outHasYuziProxy = true;
                        break;
                    }
                }
            }
        }
        if (nul == std::string::npos) break;
        pos = nul + 1;
    }
}

// Flatpak Electron (zypak) wipes child /proc/<pid>/environ; combine cgroup scope + PPid ancestor walk.
static bool ReadProcEnvironInfo(pid_t pid, uint16_t activeHttpPort, std::string& outFlatpakId, bool& outHasYuziProxy) {
    outFlatpakId = ReadProcFlatpakIdFromCgroup(pid);
    outHasYuziProxy = false;

    uid_t myUid = getuid();
    pid_t cur = pid;
    for (int depth = 0; depth < 6 && cur > 1; ++depth) {
        char pidDir[64];
        snprintf(pidDir, sizeof(pidDir), "/proc/%d", (int)cur);
        struct stat pst{};
        if (stat(pidDir, &pst) != 0 || pst.st_uid != myUid) break;

        ReadProcEnvironSingle(cur, activeHttpPort, outFlatpakId, outHasYuziProxy);
        if (!outFlatpakId.empty() && outHasYuziProxy) break;

        pid_t ppid = ReadProcParentPid(cur);
        if (ppid <= 1 || ppid == cur) break;
        cur = ppid;
    }
    return (!outFlatpakId.empty() || outHasYuziProxy);
}

static std::string MapFlatpakSandboxExePath(pid_t pid, const std::string& rawExePath) {
    if (rawExePath.rfind("/app/", 0) != 0) return rawExePath;
    std::string flatpakId;
    bool hasProxy = false;
    ReadProcEnvironInfo(pid, 0, flatpakId, hasProxy);
    if (flatpakId.empty()) return rawExePath;

    std::string suffix = rawExePath.substr(4); // keep leading '/'
    std::string sysBase = "/var/lib/flatpak/app/" + flatpakId;
    if (PathExists(sysBase)) return sysBase + suffix;
    std::string usrBase = GetUserHomeDir() + "/.local/share/flatpak/app/" + flatpakId;
    if (PathExists(usrBase)) return usrBase + suffix;
    return sysBase + suffix;
}

static bool GetSocketOwnerProcess(int clientSock, std::string& outFullPath, std::string& outExeName) {
    outFullPath.clear();
    outExeName.clear();

    struct sockaddr_in peerAddr{};
    socklen_t peerLen = sizeof(peerAddr);
    if (getpeername(clientSock, (struct sockaddr*)&peerAddr, &peerLen) != 0) {
        return false;
    }
    uint16_t clientPort = ntohs(peerAddr.sin_port);
    unsigned long targetInode = FindLoopbackClientInode(clientPort);
    if (targetInode == 0) return false;

    char needle[64];
    snprintf(needle, sizeof(needle), "socket:[%lu]", targetInode);
    size_t needleLen = strlen(needle);

    uid_t myUid = getuid();
    pid_t ownerPid = 0;

    DIR* procDir = opendir("/proc");
    if (!procDir) return false;

    struct dirent* ent = nullptr;
    while ((ent = readdir(procDir)) != nullptr && ownerPid == 0) {
        if (ent->d_name[0] < '0' || ent->d_name[0] > '9') continue;
        pid_t pid = (pid_t)atoi(ent->d_name);
        if (pid <= 0) continue;

        char pidDir[64];
        snprintf(pidDir, sizeof(pidDir), "/proc/%d", (int)pid);
        struct stat pst{};
        if (stat(pidDir, &pst) != 0 || pst.st_uid != myUid) continue;

        char fdDirPath[80];
        snprintf(fdDirPath, sizeof(fdDirPath), "/proc/%d/fd", (int)pid);
        DIR* fdDir = opendir(fdDirPath);
        if (!fdDir) continue;

        struct dirent* fent = nullptr;
        while ((fent = readdir(fdDir)) != nullptr) {
            if (fent->d_name[0] == '.') continue;
            char linkPath[320];
            char targetBuf[128];
            snprintf(linkPath, sizeof(linkPath), "/proc/%d/fd/%s", (int)pid, fent->d_name);
            ssize_t len = readlink(linkPath, targetBuf, sizeof(targetBuf) - 1);
            if (len == (ssize_t)needleLen && memcmp(targetBuf, needle, needleLen) == 0) {
                ownerPid = pid;
                break;
            }
        }
        closedir(fdDir);
    }
    closedir(procDir);

    if (ownerPid <= 0) return false;

    static std::mutex s_pidCacheMutex;
    static std::map<pid_t, CachedPidImage> s_pidCache;
    uint64_t nowMs = GetTickCount64Ms();
    {
        std::lock_guard<std::mutex> lk(s_pidCacheMutex);
        auto it = s_pidCache.find(ownerPid);
        if (it != s_pidCache.end() && nowMs < it->second.expireTickMs) {
            outFullPath = it->second.fullPath;
            outExeName = it->second.exeName;
            return true;
        }
    }

    char exeLink[64];
    char exeBuf[PATH_MAX] = {0};
    snprintf(exeLink, sizeof(exeLink), "/proc/%d/exe", (int)ownerPid);
    ssize_t n = readlink(exeLink, exeBuf, sizeof(exeBuf) - 1);
    if (n <= 0) return false;
    exeBuf[n] = '\0';

    outFullPath = exeBuf;
    const std::string delSuffix = " (deleted)";
    if (outFullPath.size() > delSuffix.size() &&
        outFullPath.compare(outFullPath.size() - delSuffix.size(), delSuffix.size(), delSuffix) == 0) {
        outFullPath.resize(outFullPath.size() - delSuffix.size());
    }
    outFullPath = MapFlatpakSandboxExePath(ownerPid, outFullPath);
    outExeName = ExtractFileName(outFullPath);

    std::lock_guard<std::mutex> lk(s_pidCacheMutex);
    if (s_pidCache.size() >= 128) s_pidCache.clear();
    s_pidCache[ownerPid] = CachedPidImage{ outFullPath, outExeName, nowMs + 15000ULL };
    return true;
}

static bool PathStartsWithFolder(const std::string& fullPath, const std::string& folderPath) {
    if (folderPath.empty() || fullPath.size() < folderPath.size()) return false;
    if (fullPath.compare(0, folderPath.size(), folderPath) != 0) return false;
    if (fullPath.size() == folderPath.size()) return true;
    return (fullPath[folderPath.size()] == '/' || folderPath.back() == '/');
}

bool ZeroDpiEngine::ResolveBypassDecisionFast(int clientSock, const std::string& host, std::string& outClientExe, std::string& outReason) const {
    outClientExe.clear();
    outReason.clear();
    int scope = m_scopeMode.load();

    if (scope == SCOPE_FULL_SYSTEM) {
        outReason = "Tüm Sistem";
        return true;
    }

    if (scope == SCOPE_ONLY_LISTED) {
        if (IsTargetInBypassList(host)) {
            outReason = "Site Kuralı";
            return true;
        }
        bool hasAppOrFolderRules = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            for (const auto& item : m_tunnelItems) {
                if (!item.isExcluded && item.enabled && (item.type == ITEM_APP_EXE || item.type == ITEM_FOLDER)) {
                    hasAppOrFolderRules = true;
                    break;
                }
            }
        }
        if (!hasAppOrFolderRules) return false;
        std::string clientFullPath;
        GetSocketOwnerProcess(clientSock, clientFullPath, outClientExe);
        return ShouldBypassConnection(host, clientFullPath, outClientExe, outReason);
    }

    if (IsUserExcludedHost(host)) return false;
    bool hasExclAppOrFolderRules = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (const auto& item : m_tunnelItems) {
            if (item.isExcluded && item.enabled && (item.type == ITEM_APP_EXE || item.type == ITEM_FOLDER)) {
                hasExclAppOrFolderRules = true;
                break;
            }
        }
    }
    if (!hasExclAppOrFolderRules) {
        outReason = "Hariç Dışı Sistem";
        return true;
    }
    std::string clientFullPath;
    GetSocketOwnerProcess(clientSock, clientFullPath, outClientExe);
    return ShouldBypassConnection(host, clientFullPath, outClientExe, outReason);
}

bool ZeroDpiEngine::ShouldBypassConnection(const std::string& host, const std::string& clientFullPath, const std::string& clientExeName, std::string& outReason) const {
    outReason.clear();
    int scope = m_scopeMode.load();

    if (scope == SCOPE_FULL_SYSTEM) {
        outReason = "Tüm Sistem";
        return true;
    }

    if (scope == SCOPE_ALL_EXCEPT_EXCLUDED) {
        if (IsUserExcludedHost(host)) return false;
        if (!clientFullPath.empty()) {
            std::lock_guard<std::mutex> lock(m_mutex);
            for (const auto& item : m_tunnelItems) {
                if (!item.isExcluded || !item.enabled) continue;
                if (item.type == ITEM_FOLDER && PathStartsWithFolder(clientFullPath, item.pathOrDomain)) {
                    return false;
                }
                if (item.type == ITEM_APP_EXE &&
                    (clientFullPath == item.pathOrDomain ||
                     strcasecmp(clientExeName.c_str(), item.displayName.c_str()) == 0)) {
                    return false;
                }
            }
        }
        outReason = "Hariç Dışı Sistem";
        return true;
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!clientFullPath.empty()) {
            for (const auto& item : m_tunnelItems) {
                if (item.isExcluded || !item.enabled) continue;
                if (item.type == ITEM_FOLDER && PathStartsWithFolder(clientFullPath, item.pathOrDomain)) {
                    outReason = "Klasör: " + item.displayName;
                    return true;
                }
                if (item.type == ITEM_APP_EXE &&
                    (clientFullPath == item.pathOrDomain ||
                     strcasecmp(clientExeName.c_str(), item.displayName.c_str()) == 0)) {
                    outReason = "Uygulama: " + item.displayName;
                    return true;
                }
            }
        }
    }

    if (IsTargetInBypassList(host)) {
        outReason = "Site Kuralı";
        return true;
    }
    return false;
}

bool ZeroDpiEngine::FindTlsSniOffset(const uint8_t* data, int len, int& sniStart, int& sniLen, std::string& outHost) {
    sniStart = -1;
    sniLen = 0;
    outHost.clear();

    if (len < 43 || data[0] != 0x16 || data[1] != 0x03 || data[5] != 0x01) {
        return false;
    }

    int pos = 9 + 2 + 32;
    if (pos >= len) return false;

    int sessionIdLen = data[pos];
    pos += 1 + sessionIdLen;
    if (pos + 2 > len) return false;

    int cipherLen = (data[pos] << 8) | data[pos + 1];
    pos += 2 + cipherLen;
    if (pos + 1 > len) return false;

    int compLen = data[pos];
    pos += 1 + compLen;
    if (pos + 2 > len) return false;

    int extTotalLen = (data[pos] << 8) | data[pos + 1];
    pos += 2;
    int extEnd = pos + extTotalLen;
    if (extEnd > len) extEnd = len;

    while (pos + 4 <= extEnd) {
        int extType = (data[pos] << 8) | data[pos + 1];
        int extLen  = (data[pos + 2] << 8) | data[pos + 3];
        pos += 4;
        if (pos + extLen > extEnd) break;

        if (extType == 0x0000 && extLen >= 5) {
            int nameType = data[pos + 2];
            int nameLen  = (data[pos + 3] << 8) | data[pos + 4];
            if (nameType == 0x00 && pos + 5 + nameLen <= extEnd && nameLen > 0) {
                sniStart = pos + 5;
                sniLen = nameLen;
                outHost.assign((const char*)(data + sniStart), (size_t)sniLen);
                return true;
            }
        }
        pos += extLen;
    }
    return false;
}

std::vector<uint8_t> ZeroDpiEngine::SplitIntoTlsRecords(const uint8_t* recordData, int recordLen, const std::vector<int>& hsSplitOffsets) {
    if (recordLen <= 5 || recordData[0] != 0x16 || recordData[1] != 0x03) {
        return std::vector<uint8_t>(recordData, recordData + recordLen);
    }

    int declaredRecLen = (recordData[3] << 8) | recordData[4];
    int totalFirstRec = 5 + declaredRecLen;
    if (totalFirstRec > recordLen) {
        return std::vector<uint8_t>(recordData, recordData + recordLen);
    }

    const uint8_t* hsData = recordData + 5;
    int hsLen = declaredRecLen;
    uint8_t verMajor = recordData[1];
    uint8_t verMinor = recordData[2];

    std::vector<uint8_t> out;
    int prev = 0;
    for (int splitPos : hsSplitOffsets) {
        if (splitPos <= prev || splitPos >= hsLen) continue;
        int chunkLen = splitPos - prev;
        out.push_back(0x16);
        out.push_back(verMajor);
        out.push_back(verMinor);
        out.push_back((uint8_t)((chunkLen >> 8) & 0xFF));
        out.push_back((uint8_t)(chunkLen & 0xFF));
        out.insert(out.end(), hsData + prev, hsData + splitPos);
        prev = splitPos;
    }

    int remLen = hsLen - prev;
    if (remLen > 0) {
        out.push_back(0x16);
        out.push_back(verMajor);
        out.push_back(verMinor);
        out.push_back((uint8_t)((remLen >> 8) & 0xFF));
        out.push_back((uint8_t)(remLen & 0xFF));
        out.insert(out.end(), hsData + prev, hsData + hsLen);
    }

    if (recordLen > totalFirstRec) {
        out.insert(out.end(), recordData + totalFirstRec, recordData + recordLen);
    }
    return out;
}

static bool IsPoisonedOrInvalidIp(const std::string& ip) {
    if (ip.empty()) return true;
    const char* badPrefixes[] = {
        "127.", "0.", "10.", "192.168.",
        "195.175.", "212.156.", "212.252.", "85.29.", "176.240.", "31.145."
    };
    for (const char* pref : badPrefixes) {
        if (ip.find(pref) == 0) return true;
    }
    return false;
}

static std::string GetVerifiedDiscordFallbackIp(const std::string& lowerHost, int variant = 0) {
    if (lowerHost == "dl.discordapp.net") {
        return (variant % 2 == 0) ? "104.18.48.115" : "104.18.52.172";
    }
    if (lowerHost == "gateway.discord.gg" || lowerHost.find(".discord.gg") != std::string::npos) {
        const char* gwIps[] = { "162.159.136.234", "162.159.135.234", "162.159.134.234", "162.159.133.234" };
        return gwIps[variant & 3];
    }
    if (lowerHost == "cdn.discordapp.com") {
        const char* cdnIps[] = { "162.159.135.233", "162.159.134.233", "162.159.133.233", "162.159.130.233" };
        return cdnIps[variant & 3];
    }
    if (lowerHost == "media.discordapp.net" || lowerHost.find(".discordapp.net") != std::string::npos) {
        const char* medIps[] = { "162.159.128.232", "162.159.129.232", "162.159.133.232", "162.159.134.232" };
        return medIps[variant & 3];
    }
    if (lowerHost.find("discord") != std::string::npos) {
        const char* mainIps[] = { "162.159.135.232", "162.159.136.232", "162.159.137.232", "162.159.138.232", "162.159.128.233" };
        return mainIps[variant % 5];
    }
    return "";
}

std::string ZeroDpiEngine::ResolveDoH(const std::string& host, BypassStage stage) {
    struct sockaddr_in sa{};
    if (inet_pton(AF_INET, host.c_str(), &(sa.sin_addr)) == 1) {
        return host;
    }
    struct sockaddr_in6 sa6{};
    if (inet_pton(AF_INET6, host.c_str(), &(sa6.sin6_addr)) == 1) {
        return host;
    }

    std::string lowerHost = ToLowerAscii(host);

    if (stage == STAGE_5_ANYCAST_ULTRA || stage == STAGE_6_UPSTREAM_TUNNEL) {
        std::string anycastIp = GetVerifiedDiscordFallbackIp(lowerHost, (int)(GetTickCount64Ms() & 0x7F));
        if (!anycastIp.empty()) return anycastIp;
    }

    uint64_t nowMs = GetTickCount64Ms();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_dohCache.find(lowerHost);
        if (it != m_dohCache.end()) {
            if (nowMs < it->second.expireTickMs) {
                return it->second.ip;
            }
            m_dohCache.erase(it);
        }
    }

    std::string resolvedIp;

    // 0. Normal (engelsiz / STAGE_0_DIRECT) siteler için sistem DNS önbelleğini kullan (0ms)
    if (stage == STAGE_0_DIRECT && !IsTargetInBypassList(lowerHost)) {
        struct addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(lowerHost.c_str(), nullptr, &hints, &res) == 0 && res) {
            char ipStr[INET_ADDRSTRLEN] = {0};
            inet_ntop(AF_INET, &(((struct sockaddr_in*)res->ai_addr)->sin_addr), ipStr, sizeof(ipStr));
            freeaddrinfo(res);
            resolvedIp = ipStr;
        }
        if (!resolvedIp.empty()) {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_dohCache.size() >= 512) m_dohCache.clear();
            m_dohCache[lowerHost] = DohCacheEntry{ resolvedIp, GetTickCount64Ms() + 180000ULL };
            return resolvedIp;
        }
    }

    // 1. Şifreli DoH (Google 8.8.8.8 / 8.8.4.4 -> Cloudflare 1.0.0.1 -> Quad9 9.9.9.9 -> 1.1.1.1)
    {
        struct DohProvider { const char* urlFmt; };
        const DohProvider providers[] = {
            { "https://8.8.8.8/resolve?name=%s&type=A" },
            { "https://8.8.4.4/resolve?name=%s&type=A" },
            { "https://1.0.0.1/dns-query?name=%s&type=A" },
            { "https://9.9.9.9/dns-query?name=%s&type=A" },
            { "https://1.1.1.1/dns-query?name=%s&type=A" }
        };
        const int providerCount = (int)(sizeof(providers) / sizeof(providers[0]));
        int startIdx = m_bestDohProvider.load();
        if (startIdx < 0 || startIdx >= providerCount) startIdx = 0;

        for (int step = 0; step < providerCount; ++step) {
            int idx = (startIdx + step) % providerCount;
            char urlBuf[512];
            snprintf(urlBuf, sizeof(urlBuf), providers[idx].urlFmt, lowerHost.c_str());

            std::string body;
            if (YuziHttps::GetJson(urlBuf, "application/dns-json", 2, body)) {
                size_t searchPos = 0;
                while ((searchPos = body.find("\"data\"", searchPos)) != std::string::npos) {
                    size_t colon = body.find(':', searchPos);
                    size_t q1 = (colon != std::string::npos) ? body.find('"', colon + 1) : std::string::npos;
                    size_t q2 = (q1 != std::string::npos) ? body.find('"', q1 + 1) : std::string::npos;
                    if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1) {
                        std::string candidate = body.substr(q1 + 1, q2 - q1 - 1);
                        struct sockaddr_in testSa{};
                        if (inet_pton(AF_INET, candidate.c_str(), &(testSa.sin_addr)) == 1 && !IsPoisonedOrInvalidIp(candidate)) {
                            resolvedIp = candidate;
                            m_bestDohProvider.store(idx);
                            break;
                        }
                    }
                    searchPos = (q2 != std::string::npos) ? q2 + 1 : searchPos + 6;
                }
            }
            if (!resolvedIp.empty()) break;
        }
    }

    if (resolvedIp.empty()) {
        resolvedIp = GetVerifiedDiscordFallbackIp(lowerHost, 0);
    }

    if (resolvedIp.empty()) {
        struct addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(lowerHost.c_str(), nullptr, &hints, &res) == 0 && res) {
            char ipStr[INET_ADDRSTRLEN] = {0};
            inet_ntop(AF_INET, &(((struct sockaddr_in*)res->ai_addr)->sin_addr), ipStr, sizeof(ipStr));
            freeaddrinfo(res);
            if (!IsPoisonedOrInvalidIp(ipStr)) {
                resolvedIp = ipStr;
            }
        }
    }

    if (!resolvedIp.empty()) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_dohCache.size() >= 512) m_dohCache.clear();
        m_dohCache[lowerHost] = DohCacheEntry{ resolvedIp, GetTickCount64Ms() + 600000ULL };
    }
    return resolvedIp;
}

static bool SendTlsRecordsSegmented(int sock, const std::vector<uint8_t>& multiRec, int maxSegmentedRecords, uint32_t delayMs) {
    int pos = 0;
    int total = (int)multiRec.size();
    int recIdx = 0;

    while (pos + 5 <= total && recIdx < maxSegmentedRecords) {
        if (multiRec[pos] != 0x16) break;
        int recPayloadLen = (multiRec[pos + 3] << 8) | multiRec[pos + 4];
        int frameLen = 5 + recPayloadLen;
        if (pos + frameLen > total) break;

        if (!SendAllExact(sock, multiRec.data() + pos, frameLen)) return false;
        pos += frameLen;
        recIdx++;
        if (pos < total && delayMs > 0) {
            SleepMs(delayMs);
        }
    }

    if (pos < total) {
        return SendAllExact(sock, multiRec.data() + pos, total - pos);
    }
    return true;
}

bool ZeroDpiEngine::SendInitialPayloadWithStage(int remoteSock, const uint8_t* data, int len, BypassStage stage) {
    if (len <= 0) return true;

    int noDelay = 1;
    setsockopt(remoteSock, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay));

    if (stage <= STAGE_0_DIRECT) {
        return SendAllExact(remoteSock, data, len);
    }

    int sniStart = -1, sniLen = 0;
    std::string sniHost;
    bool isTlsWithSni = FindTlsSniOffset(data, len, sniStart, sniLen, sniHost);

    if (stage == STAGE_1_FAST_TLS_REC) {
        if (isTlsWithSni && sniStart > 9 && sniLen >= 4) {
            int sniHsBase = sniStart - 5;
            std::vector<int> splits = { 2, sniHsBase + 2, sniHsBase + (sniLen / 2), sniHsBase + sniLen - 2 };
            std::vector<uint8_t> multiRec = SplitIntoTlsRecords(data, len, splits);
            return SendAllExact(remoteSock, multiRec.data(), (int)multiRec.size());
        }
        int splitPos = (len > 2) ? 2 : 1;
        if (!SendAllExact(remoteSock, data, splitPos)) return false;
        return SendAllExact(remoteSock, data + splitPos, len - splitPos);
    }

    if (stage == STAGE_2_DUAL_PKT_0MS) {
        if (isTlsWithSni && sniStart > 9 && sniLen >= 2) {
            int sniHsBase = sniStart - 5;
            std::vector<int> splits;
            splits.push_back(1);
            splits.push_back(4);
            for (int off = 2; off < sniLen; off += 3) splits.push_back(sniHsBase + off);
            std::vector<uint8_t> multiRec = SplitIntoTlsRecords(data, len, splits);
            return SendTlsRecordsSegmented(remoteSock, multiRec, 2, 0);
        }
        int splitPos = (len > 2) ? 2 : 1;
        if (!SendAllExact(remoteSock, data, splitPos)) return false;
        return SendAllExact(remoteSock, data + splitPos, len - splitPos);
    }

    if (stage == STAGE_3_MICRO_1MS) {
        if (isTlsWithSni && sniStart > 9 && sniLen >= 2) {
            int sniHsBase = sniStart - 5;
            std::vector<int> splits;
            splits.push_back(1);
            splits.push_back(4);
            for (int off = 2; off < sniLen; off += 3) splits.push_back(sniHsBase + off);
            std::vector<uint8_t> multiRec = SplitIntoTlsRecords(data, len, splits);
            return SendTlsRecordsSegmented(remoteSock, multiRec, 5, 1);
        }
        int splitPos = (len > 3) ? 3 : 1;
        if (!SendAllExact(remoteSock, data, splitPos)) return false;
        return SendAllExact(remoteSock, data + splitPos, len - splitPos);
    }

    if (stage == STAGE_4_HYBRID_SUPER) {
        if (isTlsWithSni && sniStart > 9 && sniLen >= 2) {
            int sniHsBase = sniStart - 5;
            std::vector<int> splits;
            splits.push_back(1);
            splits.push_back(4);
            splits.push_back(sniHsBase);
            for (int off = 2; off < sniLen; off += 2) splits.push_back(sniHsBase + off);
            std::vector<uint8_t> multiRec = SplitIntoTlsRecords(data, len, splits);
            return SendTlsRecordsSegmented(remoteSock, multiRec, 8, 2);
        }
        return SendAllExact(remoteSock, data, len);
    }

    if (stage == STAGE_5_ANYCAST_ULTRA) {
        if (isTlsWithSni && sniStart > 9 && sniLen >= 2) {
            int sniHsBase = sniStart - 5;
            std::vector<int> splits;
            splits.push_back(1);
            splits.push_back(4);
            splits.push_back(sniHsBase);
            for (int off = 1; off < sniLen; off += 2) splits.push_back(sniHsBase + off);
            std::vector<uint8_t> multiRec = SplitIntoTlsRecords(data, len, splits);
            return SendTlsRecordsSegmented(remoteSock, multiRec, 12, 3);
        }
        return SendAllExact(remoteSock, data, len);
    }

    if (stage == STAGE_6_UPSTREAM_TUNNEL) {
        if (isTlsWithSni && sniStart > 9 && sniLen >= 2) {
            int sniHsBase = sniStart - 5;
            std::vector<int> splits;
            splits.push_back(1);
            splits.push_back(2);
            splits.push_back(4);
            splits.push_back(sniHsBase);
            for (int off = 1; off < sniLen; off += 1) splits.push_back(sniHsBase + off);
            std::vector<uint8_t> multiRec = SplitIntoTlsRecords(data, len, splits);
            return SendTlsRecordsSegmented(remoteSock, multiRec, 16, 3);
        }
        return SendAllExact(remoteSock, data, len);
    }

    return SendAllExact(remoteSock, data, len);
}

static std::vector<uint8_t> BuildValidTls12ClientHello(const std::string& host) {
    std::vector<uint8_t> exts;

    uint16_t hostLen = (uint16_t)host.size();
    uint16_t listLen = (uint16_t)(hostLen + 3);
    uint16_t extLen  = (uint16_t)(listLen + 2);

    exts.push_back(0x00); exts.push_back(0x00);
    exts.push_back((uint8_t)(extLen >> 8)); exts.push_back((uint8_t)(extLen & 0xFF));
    exts.push_back((uint8_t)(listLen >> 8)); exts.push_back((uint8_t)(listLen & 0xFF));
    exts.push_back(0x00);
    exts.push_back((uint8_t)(hostLen >> 8)); exts.push_back((uint8_t)(hostLen & 0xFF));
    exts.insert(exts.end(), host.begin(), host.end());

    const uint8_t stdExts[] = {
        0x00, 0x0b, 0x00, 0x04, 0x03, 0x00, 0x01, 0x02,
        0x00, 0x0a, 0x00, 0x0a, 0x00, 0x08, 0x00, 0x1d, 0x00, 0x17, 0x00, 0x18, 0x00, 0x19,
        0x00, 0x0d, 0x00, 0x12, 0x00, 0x10, 0x04, 0x01, 0x04, 0x03, 0x05, 0x01, 0x05, 0x03, 0x06, 0x01, 0x06, 0x03, 0x02, 0x01, 0x02, 0x03,
        0xff, 0x01, 0x00, 0x01, 0x00
    };
    exts.insert(exts.end(), stdExts, stdExts + sizeof(stdExts));

    uint16_t padDataLen = 512;
    exts.push_back(0x00); exts.push_back(0x15);
    exts.push_back((uint8_t)(padDataLen >> 8));
    exts.push_back((uint8_t)(padDataLen & 0xFF));
    for (uint16_t i = 0; i < padDataLen; ++i) exts.push_back(0x00);

    std::vector<uint8_t> body;
    body.push_back(0x03); body.push_back(0x03);
    uint64_t seed = GetTickCount64Ms();
    for (int i = 0; i < 32; ++i) body.push_back((uint8_t)((seed + (uint64_t)i * 29ULL) & 0xFF));
    body.push_back(0x00);

    const uint8_t ciphers[] = {
        0x00, 0x18,
        0xc0, 0x2b, 0xc0, 0x2f, 0xc0, 0x2c, 0xc0, 0x30,
        0xcc, 0xa9, 0xcc, 0xa8, 0xc0, 0x13, 0xc0, 0x14,
        0x00, 0x9c, 0x00, 0x9d, 0x00, 0x2f, 0x00, 0x35
    };
    body.insert(body.end(), ciphers, ciphers + sizeof(ciphers));
    body.push_back(0x01); body.push_back(0x00);

    uint16_t totalExtLen = (uint16_t)exts.size();
    body.push_back((uint8_t)(totalExtLen >> 8));
    body.push_back((uint8_t)(totalExtLen & 0xFF));
    body.insert(body.end(), exts.begin(), exts.end());

    uint32_t hsLen = (uint32_t)body.size();
    std::vector<uint8_t> hs;
    hs.push_back(0x01);
    hs.push_back((uint8_t)((hsLen >> 16) & 0xFF));
    hs.push_back((uint8_t)((hsLen >> 8) & 0xFF));
    hs.push_back((uint8_t)(hsLen & 0xFF));
    hs.insert(hs.end(), body.begin(), body.end());

    uint16_t recLen = (uint16_t)hs.size();
    std::vector<uint8_t> pkt;
    pkt.push_back(0x16);
    pkt.push_back(0x03); pkt.push_back(0x01);
    pkt.push_back((uint8_t)(recLen >> 8));
    pkt.push_back((uint8_t)(recLen & 0xFF));
    pkt.insert(pkt.end(), hs.begin(), hs.end());
    return pkt;
}

static int ConnectTcpWithTimeout(const std::string& ip, uint16_t port, int timeoutMs) {
    bool isV6 = (ip.find(':') != std::string::npos);
    int s = socket(isV6 ? AF_INET6 : AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    if (s < 0) return -1;

    int flags = fcntl(s, F_GETFL, 0);
    if (flags >= 0) fcntl(s, F_SETFL, flags | O_NONBLOCK);

    int cr = -1;
    if (isV6) {
        struct sockaddr_in6 addr6{};
        addr6.sin6_family = AF_INET6;
        addr6.sin6_port = htons(port);
        if (inet_pton(AF_INET6, ip.c_str(), &addr6.sin6_addr) != 1) {
            close(s);
            return -1;
        }
        cr = connect(s, (struct sockaddr*)&addr6, sizeof(addr6));
    } else {
        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
            close(s);
            return -1;
        }
        cr = connect(s, (struct sockaddr*)&addr, sizeof(addr));
    }
    if (cr < 0 && errno != EINPROGRESS) {
        close(s);
        return -1;
    }

    if (cr != 0) {
        struct pollfd pfd{};
        pfd.fd = s;
        pfd.events = POLLOUT;
        int pr = poll(&pfd, 1, timeoutMs);
        if (pr <= 0 || !(pfd.revents & POLLOUT)) {
            close(s);
            return -1;
        }
        int soErr = 0;
        socklen_t soLen = sizeof(soErr);
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, &soErr, &soLen) != 0 || soErr != 0) {
            close(s);
            return -1;
        }
    }

    if (flags >= 0) fcntl(s, F_SETFL, flags);
    return s;
}

bool ZeroDpiEngine::ProbeDomainAtStage(const std::string& host, uint16_t port, BypassStage stage, int& outLatencyMs) {
    uint64_t t0 = GetTickCount64Ms();

    std::string ip = ResolveDoH(host, stage);
    if (ip.empty()) return false;
    int s = ConnectTcpWithTimeout(ip, port, 1800);
    if (s < 0) return false;

    SetSocketTimeouts(s, 2500, 2500);

    std::vector<uint8_t> hello = BuildValidTls12ClientHello(host);
    if (!SendInitialPayloadWithStage(s, hello.data(), (int)hello.size(), stage)) {
        close(s);
        return false;
    }

    uint8_t resp[256] = {0};
    ssize_t r = recv(s, resp, sizeof(resp), 0);
    close(s);

    if (r >= 10 && resp[0] == 0x16 && resp[1] == 0x03 && resp[5] == 0x02) {
        outLatencyMs = (int)(GetTickCount64Ms() - t0);
        if (outLatencyMs <= 0) outLatencyMs = 1;
        return true;
    }
    return false;
}

BypassStage ZeroDpiEngine::RunAutoDiscovery(int& outLatencyMs) {
    outLatencyMs = 0;
    if (m_discovering.exchange(true)) {
        outLatencyMs = m_lastLatencyMs.load();
        return (BypassStage)m_activeStage.load();
    }

    int selMode = m_selectedMode.load();
    if (selMode < STAGE_1_FAST_TLS_REC || selMode > STAGE_6_UPSTREAM_TUNNEL) {
        selMode = STAGE_2_DUAL_PKT_0MS;
        m_selectedMode.store(selMode);
    }

    BypassStage fixed = (BypassStage)selMode;
    m_activeStage.store((int)fixed);

    ResolveDoH("updates.discord.com", fixed);
    ResolveDoH("discord.com", fixed);

    int lat = 0;
    bool probed = ProbeDomainAtStage("discord.com", 443, fixed, lat);
    m_lastProbeOk.store(probed);
    if (lat <= 0) lat = 15;

    m_lastLatencyMs.store(lat);
    outLatencyMs = lat;
    Log("[✓] Seçili Kademe Aktif: %s (%d ms)", GetStageShortName(fixed), lat);
    if (EngineStateCallback cb = m_stateCb.load()) cb(fixed, m_running.load(), lat);
    m_discovering.store(false);
    return fixed;
}

int ZeroDpiEngine::ConnectToTarget(const std::string& host, uint16_t port, BypassStage stage) {
    std::string ip = ResolveDoH(host, stage);
    if (ip.empty()) return -1;
    return ConnectTcpWithTimeout(ip, port, 3000);
}

void ZeroDpiEngine::ServePacFile(int clientSock) {
    std::vector<TunnelTargetItem> items = GetTunnelItems();
    int scope = m_scopeMode.load();

    std::string callerFullPath, callerExeName;
    GetSocketOwnerProcess(clientSock, callerFullPath, callerExeName);

    char proxyRet[160];
    snprintf(proxyRet, sizeof(proxyRet),
        "PROXY 127.0.0.1:%u; SOCKS5 127.0.0.1:%u",
        (unsigned)m_httpPort.load(), (unsigned)m_socksPort.load());

    auto sanitizePacDomain = [](const std::string& raw) -> std::string {
        std::string out;
        out.reserve(raw.size());
        for (char c : raw) {
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-') {
                out.push_back(c);
            }
        }
        return out;
    };

    std::string pacBody =
        "function FindProxyForURL(url, host) {\r\n"
        "  host = host.toLowerCase();\r\n"
        "  if (isPlainHostName(host) || shExpMatch(host, 'localhost') || shExpMatch(host, '127.*') || shExpMatch(host, '192.168.*') || shExpMatch(host, '10.*') || shExpMatch(host, '172.16.*')) {\r\n"
        "    return 'DIRECT';\r\n"
        "  }\r\n";

    if (scope == SCOPE_FULL_SYSTEM) {
        pacBody += std::string("  return '") + proxyRet + "';\r\n}\r\n";
    } else if (scope == SCOPE_ALL_EXCEPT_EXCLUDED) {
        bool callerExcluded = false;
        if (!callerFullPath.empty()) {
            for (const auto& it : items) {
                if (!it.isExcluded || !it.enabled) continue;
                if (it.type == ITEM_FOLDER && PathStartsWithFolder(callerFullPath, it.pathOrDomain)) {
                    callerExcluded = true;
                    break;
                }
                if (it.type == ITEM_APP_EXE &&
                    (callerFullPath == it.pathOrDomain ||
                     strcasecmp(callerExeName.c_str(), it.displayName.c_str()) == 0)) {
                    callerExcluded = true;
                    break;
                }
            }
        }
        if (callerExcluded) {
            pacBody += "  return 'DIRECT';\r\n}\r\n";
        } else {
            for (const auto& it : items) {
                if (!it.isExcluded || !it.enabled || it.type != ITEM_DOMAIN) continue;
                std::string d = sanitizePacDomain(ToLowerAscii(it.pathOrDomain));
                if (d.empty()) continue;
                pacBody += "  if (host === '" + d + "' || dnsDomainIs(host, '." + d + "')) return 'DIRECT';\r\n";
            }
            pacBody += std::string("  return '") + proxyRet + "';\r\n}\r\n";
        }
    } else {
        bool callerDirectlyMatched = false;
        bool hasDiscordAppRule = false;
        for (const auto& it : items) {
            if (it.isExcluded || !it.enabled) continue;
            if (it.type == ITEM_FOLDER || it.type == ITEM_APP_EXE) {
                if (ContainsCaseInsensitive(it.pathOrDomain, "discord")) hasDiscordAppRule = true;
                if (!callerFullPath.empty()) {
                    if (it.type == ITEM_FOLDER && PathStartsWithFolder(callerFullPath, it.pathOrDomain)) {
                        callerDirectlyMatched = true;
                    } else if (it.type == ITEM_APP_EXE &&
                               (callerFullPath == it.pathOrDomain ||
                                strcasecmp(callerExeName.c_str(), it.displayName.c_str()) == 0)) {
                        callerDirectlyMatched = true;
                    }
                }
            }
        }

        if (callerDirectlyMatched) {
            pacBody += std::string("  return '") + proxyRet + "';\r\n}\r\n";
        } else {
            std::vector<std::string> pacDomains;
            auto addUniqueDom = [&](const std::string& rawDom) {
                std::string dom = sanitizePacDomain(rawDom);
                if (dom.empty()) return;
                for (const auto& ex : pacDomains) if (ex == dom) return;
                pacDomains.push_back(dom);
            };

            for (const auto& it : items) {
                if (it.type != ITEM_DOMAIN || !it.enabled || it.isExcluded) continue;
                addUniqueDom(ToLowerAscii(it.pathOrDomain));
            }
            if (hasDiscordAppRule) {
                addUniqueDom("discord.com");
                addUniqueDom("discordapp.com");
                addUniqueDom("discordapp.net");
                addUniqueDom("discord.gg");
                addUniqueDom("discord.media");
            }

            if (pacDomains.empty()) {
                pacBody += "  return 'DIRECT';\r\n}\r\n";
            } else {
                pacBody += "  if (";
                for (size_t i = 0; i < pacDomains.size(); ++i) {
                    if (i > 0) pacBody += " ||\r\n      ";
                    pacBody += "host === '" + pacDomains[i] + "' || dnsDomainIs(host, '." + pacDomains[i] + "')";
                }
                pacBody += std::string(") {\r\n    return '") + proxyRet + "';\r\n  }\r\n  return 'DIRECT';\r\n}\r\n";
            }
        }
    }

    char header[512];
    snprintf(header, sizeof(header),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/x-ns-proxy-autoconfig\r\n"
        "Cache-Control: no-cache, no-store, must-revalidate\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n\r\n",
        pacBody.size());

    SendAllExact(clientSock, (const uint8_t*)header, (int)strlen(header));
    SendAllExact(clientSock, (const uint8_t*)pacBody.data(), (int)pacBody.size());
}

int ZeroDpiEngine::RelaySockets(int s1, int s2, bool isPlainHttp) {
    SetSocketTimeouts(s1, 180000, 30000);
    SetSocketTimeouts(s2, 180000, 30000);
    int on = 1;
    setsockopt(s1, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
    setsockopt(s2, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
    setsockopt(s1, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    setsockopt(s2, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));

    RegisterRelaySocket(s1);
    RegisterRelaySocket(s2);

    RelayHalfCtx* c1 = new RelayHalfCtx{ s1, s2, isPlainHttp };
    pthread_t hThread{};
    bool hasThread = SpawnThread(&hThread, RelayHalfThread, c1, false);
    if (!hasThread) delete c1;

    int totalFromServer = 0;
    std::vector<char> buf(16384);
    while (m_running.load()) {
        ssize_t r = recv(s2, buf.data(), buf.size(), 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        totalFromServer += (int)r;
        if (!SendAllExact(s1, (const uint8_t*)buf.data(), (int)r)) break;
    }

    UnregisterRelaySocket(s1);
    UnregisterRelaySocket(s2);

    shutdown(s1, SHUT_RDWR);
    shutdown(s2, SHUT_RDWR);
    if (hasThread) {
        pthread_join(hThread, nullptr);
    }
    close(s2);
    close(s1);
    return totalFromServer;
}

static int RecvCompleteTlsPayload(int sock, uint8_t* buf, int maxCap) {
    ssize_t total = recv(sock, buf, (size_t)maxCap, 0);
    if (total <= 0) return (int)total;

    if (total >= 5 && buf[0] == 0x16 && buf[1] == 0x03) {
        int recLen = (buf[3] << 8) | buf[4];
        int targetLen = 5 + recLen;
        if (targetLen > maxCap) targetLen = maxCap;
        while (total < targetLen) {
            ssize_t r = recv(sock, buf + total, (size_t)(targetLen - total), 0);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            total += r;
        }
    }
    return (int)total;
}

void ZeroDpiEngine::HandleHttpClient(int clientSock) {
    SetSocketTimeouts(clientSock, 8000, 8000);
    int noDelay = 1;
    setsockopt(clientSock, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay));

    char reqBuf[8192];
    int n = 0;
    const char* hdrEndPtr = nullptr;
    while (n < (int)sizeof(reqBuf) - 1) {
        ssize_t r = recv(clientSock, reqBuf + n, (size_t)((int)sizeof(reqBuf) - 1 - n), 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        n += (int)r;
        reqBuf[n] = '\0';
        hdrEndPtr = strstr(reqBuf, "\r\n\r\n");
        if (hdrEndPtr) break;
    }
    if (n <= 0) { close(clientSock); return; }
    reqBuf[n] = '\0';

    const char* firstLineEnd = strstr(reqBuf, "\r\n");
    size_t firstLineLen = firstLineEnd ? (size_t)(firstLineEnd - reqBuf) : (size_t)n;
    std::string firstLine(reqBuf, firstLineLen);
    if (strncmp(reqBuf, "GET /pac", 8) == 0 || strncmp(reqBuf, "GET /proxy.pac", 14) == 0 ||
        (strncasecmp(reqBuf, "GET ", 4) == 0 && firstLine.find("/proxy.pac") != std::string::npos)) {
        ServePacFile(clientSock);
        close(clientSock);
        return;
    }

    // 1. HTTPS CONNECT
    if (strncasecmp(reqBuf, "CONNECT ", 8) == 0) {
        std::string target(reqBuf + 8);
        size_t sp = target.find(' ');
        if (sp != std::string::npos) target.resize(sp);

        std::string host = target;
        uint16_t port = 443;
        if (!target.empty() && target.front() == '[') {
            size_t rb = target.find(']');
            if (rb != std::string::npos) {
                host = target.substr(1, rb - 1);
                if (rb + 1 < target.size() && target[rb + 1] == ':') {
                    port = (uint16_t)atoi(target.substr(rb + 2).c_str());
                    if (port == 0) port = 443;
                }
            }
        } else {
            size_t colon = target.rfind(':');
            if (colon != std::string::npos) {
                host = target.substr(0, colon);
                port = (uint16_t)atoi(target.substr(colon + 1).c_str());
                if (port == 0) port = 443;
            }
        }

        const char* okResp = "HTTP/1.1 200 Connection Established\r\n\r\n";
        SendAllExact(clientSock, (const uint8_t*)okResp, (int)strlen(okResp));

        uint8_t firstPayload[8192];
        int firstLen = 0;
        if (hdrEndPtr) {
            int hdrBytes = (int)((hdrEndPtr + 4) - reqBuf);
            if (n > hdrBytes) {
                int extra = n - hdrBytes;
                if (extra > (int)sizeof(firstPayload)) extra = (int)sizeof(firstPayload);
                memcpy(firstPayload, reqBuf + hdrBytes, (size_t)extra);
                firstLen = extra;
            }
        }
        if (firstLen == 0) {
            firstLen = RecvCompleteTlsPayload(clientSock, firstPayload, sizeof(firstPayload));
        }
        if (firstLen <= 0) { close(clientSock); return; }

        int sniStart = -1, sniLen = 0;
        std::string sniHost;
        if (FindTlsSniOffset(firstPayload, firstLen, sniStart, sniLen, sniHost) && !sniHost.empty()) {
            if (host.empty() || isdigit((unsigned char)host[0])) {
                host = sniHost;
            }
        }

        std::string clientExeName, matchReason;
        bool shouldBypass = ResolveBypassDecisionFast(clientSock, host, clientExeName, matchReason);
        BypassStage usedStage = shouldBypass ? (BypassStage)m_activeStage.load() : STAGE_0_DIRECT;

        int remoteSock = ConnectToTarget(host, port, usedStage);
        if (remoteSock < 0) {
            close(clientSock);
            return;
        }

        if (!SendInitialPayloadWithStage(remoteSock, firstPayload, firstLen, usedStage)) {
            close(remoteSock);
            close(clientSock);
            return;
        }

        RelaySockets(clientSock, remoteSock, false);
        return;
    }

    // 2. Düz HTTP İstekleri
    std::string reqStr(reqBuf, (size_t)n);
    size_t hostPos = reqStr.find("Host: ");
    if (hostPos == std::string::npos) hostPos = reqStr.find("host: ");
    if (hostPos != std::string::npos) {
        size_t lineEnd = reqStr.find("\r\n", hostPos);
        if (lineEnd != std::string::npos) {
            std::string host = TrimSpaces(reqStr.substr(hostPos + 6, lineEnd - (hostPos + 6)));
            uint16_t port = 80;
            size_t colon = host.rfind(':');
            if (colon != std::string::npos) {
                port = (uint16_t)atoi(host.substr(colon + 1).c_str());
                host = host.substr(0, colon);
                if (port == 0) port = 80;
            }
            int remoteSock = ConnectToTarget(host, port, STAGE_0_DIRECT);
            if (remoteSock >= 0) {
                std::string normalizedReq;
                if (NormalizeHttpProxyRequest(reqBuf, n, normalizedReq)) {
                    SendAllExact(remoteSock, (const uint8_t*)normalizedReq.data(), (int)normalizedReq.size());
                } else {
                    SendAllExact(remoteSock, (const uint8_t*)reqBuf, n);
                }
                RelaySockets(clientSock, remoteSock, true);
                return;
            }
        }
    }

    close(clientSock);
}

static bool RecvExact(int fd, void* dst, size_t len) {
    size_t got = 0;
    uint8_t* p = (uint8_t*)dst;
    while (got < len) {
        ssize_t r = recv(fd, p + got, len - got, 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return false;
        got += (size_t)r;
    }
    return true;
}

void ZeroDpiEngine::HandleSocks5Client(int clientSock) {
    SetSocketTimeouts(clientSock, 8000, 8000);
    int noDelay = 1;
    setsockopt(clientSock, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay));

    uint8_t buf[512];
    if (!RecvExact(clientSock, buf, 2) || buf[0] != 0x05) { close(clientSock); return; }
    int nmethods = buf[1];
    if (nmethods > 0 && !RecvExact(clientSock, buf, (size_t)nmethods)) { close(clientSock); return; }

    uint8_t authResp[2] = { 0x05, 0x00 };
    SendAllExact(clientSock, authResp, 2);

    if (!RecvExact(clientSock, buf, 4) || buf[0] != 0x05 || buf[1] != 0x01) { close(clientSock); return; }

    std::string host;
    uint16_t port = 0;
    uint8_t atyp = buf[3];

    if (atyp == 0x01) {
        uint8_t ip4[4];
        if (!RecvExact(clientSock, ip4, 4)) { close(clientSock); return; }
        char ipStr[INET_ADDRSTRLEN] = {0};
        inet_ntop(AF_INET, ip4, ipStr, sizeof(ipStr));
        host = ipStr;
    } else if (atyp == 0x03) {
        uint8_t dlen = 0;
        if (!RecvExact(clientSock, &dlen, 1) || dlen == 0) { close(clientSock); return; }
        std::vector<char> dname((size_t)dlen + 1, 0);
        if (!RecvExact(clientSock, dname.data(), dlen)) { close(clientSock); return; }
        host = dname.data();
    } else {
        uint8_t errReply[10] = { 0x05, 0x08, 0x00, 0x01, 0,0,0,0, 0,0 };
        SendAllExact(clientSock, errReply, 10);
        close(clientSock);
        return;
    }

    uint8_t portBytes[2];
    if (!RecvExact(clientSock, portBytes, 2)) { close(clientSock); return; }
    port = (uint16_t)((portBytes[0] << 8) | portBytes[1]);

    uint8_t okReply[10] = { 0x05, 0x00, 0x00, 0x01, 0,0,0,0, 0,0 };
    SendAllExact(clientSock, okReply, 10);

    uint8_t firstPayload[8192];
    int firstLen = RecvCompleteTlsPayload(clientSock, firstPayload, sizeof(firstPayload));
    if (firstLen <= 0) { close(clientSock); return; }

    int sniStart = -1, sniLen = 0;
    std::string sniHost;
    if (FindTlsSniOffset(firstPayload, firstLen, sniStart, sniLen, sniHost) && !sniHost.empty()) {
        if (host.empty() || isdigit((unsigned char)host[0])) {
            host = sniHost;
        }
    }

    std::string clientExeName, matchReason;
    bool shouldBypass = ResolveBypassDecisionFast(clientSock, host, clientExeName, matchReason);
    BypassStage usedStage = shouldBypass ? (BypassStage)m_activeStage.load() : STAGE_0_DIRECT;

    int remoteSock = ConnectToTarget(host, port, usedStage);
    if (remoteSock < 0) { close(clientSock); return; }

    if (!SendInitialPayloadWithStage(remoteSock, firstPayload, firstLen, usedStage)) {
        close(remoteSock);
        close(clientSock);
        return;
    }

    RelaySockets(clientSock, remoteSock, false);
}

void* ZeroDpiEngine::ClientWorkerThreadProc(void* param) {
    ClientWorkerCtx* ctx = (ClientWorkerCtx*)param;
    ZeroDpiEngine* self = ctx->engine;
    if (ctx->isSocks5) self->HandleSocks5Client(ctx->sock);
    else self->HandleHttpClient(ctx->sock);
    delete ctx;
    self->m_activeWorkers.fetch_sub(1);
    return nullptr;
}

static int CreateLocalListenSocket(uint16_t port) {
    int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    if (s < 0) return -1;

    int reuse = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) != 0 || listen(s, SOMAXCONN) != 0) {
        close(s);
        return -1;
    }
    return s;
}

void* ZeroDpiEngine::HttpAcceptThreadProc(void* param) {
    ZeroDpiEngine* self = (ZeroDpiEngine*)param;
    while (self->m_running.load()) {
        int client = accept4(self->m_httpListenSock, nullptr, nullptr, SOCK_CLOEXEC);
        if (client < 0) {
            if (errno == EINTR && self->m_running.load()) continue;
            break;
        }
        if (!self->m_running.load()) { close(client); break; }
        self->m_activeWorkers.fetch_add(1);
        ClientWorkerCtx* ctx = new ClientWorkerCtx{ self, client, false };
        if (!SpawnThread(nullptr, ClientWorkerThreadProc, ctx, true)) {
            self->m_activeWorkers.fetch_sub(1);
            close(client);
            delete ctx;
        }
    }
    return nullptr;
}

void* ZeroDpiEngine::SocksAcceptThreadProc(void* param) {
    ZeroDpiEngine* self = (ZeroDpiEngine*)param;
    while (self->m_running.load()) {
        int client = accept4(self->m_socksListenSock, nullptr, nullptr, SOCK_CLOEXEC);
        if (client < 0) {
            if (errno == EINTR && self->m_running.load()) continue;
            break;
        }
        if (!self->m_running.load()) { close(client); break; }
        self->m_activeWorkers.fetch_add(1);
        ClientWorkerCtx* ctx = new ClientWorkerCtx{ self, client, true };
        if (!SpawnThread(nullptr, ClientWorkerThreadProc, ctx, true)) {
            self->m_activeWorkers.fetch_sub(1);
            close(client);
            delete ctx;
        }
    }
    return nullptr;
}

static void CollectLinuxDiscordPids(uint16_t activeHttpPort, std::vector<pid_t>& outPids, std::string& outExePath,
                                    std::string& outFlatpakId, bool& outHasYuziProxyEnv) {
    outPids.clear();
    outExePath.clear();
    outFlatpakId.clear();
    outHasYuziProxyEnv = false;
    uid_t myUid = getuid();
    DIR* procDir = opendir("/proc");
    if (!procDir) return;

    struct dirent* ent = nullptr;
    while ((ent = readdir(procDir)) != nullptr) {
        if (ent->d_name[0] < '0' || ent->d_name[0] > '9') continue;
        pid_t pid = (pid_t)atoi(ent->d_name);
        if (pid <= 0 || pid == getpid()) continue;

        char pidDir[64];
        snprintf(pidDir, sizeof(pidDir), "/proc/%d", (int)pid);
        struct stat pst{};
        if (stat(pidDir, &pst) != 0 || pst.st_uid != myUid) continue;

        char exeLink[64];
        char exeBuf[PATH_MAX] = {0};
        snprintf(exeLink, sizeof(exeLink), "/proc/%d/exe", (int)pid);
        ssize_t n = readlink(exeLink, exeBuf, sizeof(exeBuf) - 1);
        if (n <= 0) continue;
        exeBuf[n] = '\0';

        std::string pathStr(exeBuf);
        std::string exe = ExtractFileName(pathStr);
        bool isDiscordProc = (strcasecmp(exe.c_str(), "Discord") == 0 ||
                              strcasecmp(exe.c_str(), "DiscordCanary") == 0 ||
                              strcasecmp(exe.c_str(), "DiscordPTB") == 0 ||
                              strcasecmp(exe.c_str(), "vesktop") == 0 ||
                              (ContainsCaseInsensitive(pathStr, "/discord") && ContainsCaseInsensitive(exe, "discord")));
        if (isDiscordProc) {
            outPids.push_back(pid);
            if (outExePath.empty() &&
                (strcasecmp(exe.c_str(), "Discord") == 0 ||
                 strcasecmp(exe.c_str(), "DiscordCanary") == 0 ||
                 strcasecmp(exe.c_str(), "DiscordPTB") == 0 ||
                 strcasecmp(exe.c_str(), "vesktop") == 0)) {
                outExePath = pathStr;
            }
            if (outFlatpakId.empty() || !outHasYuziProxyEnv) {
                std::string fpid;
                bool hasPrx = false;
                if (ReadProcEnvironInfo(pid, activeHttpPort, fpid, hasPrx)) {
                    if (!fpid.empty() && outFlatpakId.empty()) outFlatpakId = fpid;
                    if (hasPrx) outHasYuziProxyEnv = true;
                }
            }
        }
    }
    closedir(procDir);
}

static bool HasDiscordRpcListenerLinux(const std::vector<pid_t>& pids) {
    if (pids.empty()) return false;
    std::vector<unsigned long> listenInodes;

    auto collectInodes = [&](const char* path) {
        std::ifstream ifs(path);
        if (!ifs.is_open()) return;
        std::string line;
        std::getline(ifs, line);
        while (std::getline(ifs, line)) {
            std::istringstream iss(line);
            std::string sl, localAddr, remAddr, st, txrx, trtm, retrnsmt, uidStr, timeout;
            unsigned long inode = 0;
            if (!(iss >> sl >> localAddr >> remAddr >> st >> txrx >> trtm >> retrnsmt >> uidStr >> timeout >> inode)) continue;
            if (st != "0A" || inode == 0) continue; // 0A = TCP_LISTEN
            size_t colon = localAddr.rfind(':');
            if (colon == std::string::npos) continue;
            unsigned long port = strtoul(localAddr.c_str() + colon + 1, nullptr, 16);
            if (port >= 6463 && port <= 6472) {
                listenInodes.push_back(inode);
            }
        }
    };
    collectInodes("/proc/net/tcp");
    collectInodes("/proc/net/tcp6");
    if (listenInodes.empty()) return false;

    for (pid_t pid : pids) {
        char fdDirPath[80];
        snprintf(fdDirPath, sizeof(fdDirPath), "/proc/%d/fd", (int)pid);
        DIR* fdDir = opendir(fdDirPath);
        if (!fdDir) continue;
        struct dirent* fent = nullptr;
        while ((fent = readdir(fdDir)) != nullptr) {
            if (fent->d_name[0] == '.') continue;
            char linkPath[320], targetBuf[128];
            snprintf(linkPath, sizeof(linkPath), "/proc/%d/fd/%s", (int)pid, fent->d_name);
            ssize_t len = readlink(linkPath, targetBuf, sizeof(targetBuf) - 1);
            if (len > 8 && memcmp(targetBuf, "socket:[", 8) == 0) {
                unsigned long ino = strtoul(targetBuf + 8, nullptr, 10);
                if (std::find(listenInodes.begin(), listenInodes.end(), ino) != listenInodes.end()) {
                    closedir(fdDir);
                    return true;
                }
            }
        }
        closedir(fdDir);
    }
    return false;
}

bool ZeroDpiEngine::IsDiscordTargeted() const {
    int scope = m_scopeMode.load();
    if (scope == SCOPE_FULL_SYSTEM) return true;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (scope == SCOPE_ALL_EXCEPT_EXCLUDED) {
        for (const auto& item : m_tunnelItems) {
            if (!item.enabled || !item.isExcluded) continue;
            if (ContainsCaseInsensitive(item.pathOrDomain, "discord")) return false;
        }
        return true;
    }
    for (const auto& item : m_tunnelItems) {
        if (!item.enabled || item.isExcluded) continue;
        if (ContainsCaseInsensitive(item.pathOrDomain, "discord")) return true;
    }
    return false;
}

void ZeroDpiEngine::RescueStuckStartupDiscord() {
    if (!m_running.load() || !m_applySystemProxy.load() || !IsDiscordTargeted()) return;

    uint16_t hp = m_httpPort.load();
    std::vector<pid_t> pids;
    std::string discordExe;
    std::string flatpakId;
    bool hasYuziProxyEnv = false;
    CollectLinuxDiscordPids(hp, pids, discordExe, flatpakId, hasYuziProxyEnv);
    if (pids.empty() || (discordExe.empty() && flatpakId.empty())) return;

    if (!m_lastProbeOk.load()) {
        BypassStage st = (BypassStage)m_activeStage.load();
        for (int attempt = 0; attempt < 6 && m_running.load(); ++attempt) {
            for (int w = 0; w < 20 && m_running.load(); ++w) SleepMs(100);
            if (!m_running.load()) return;
            int lat = 0;
            if (ProbeDomainAtStage("discord.com", 443, st, lat)) {
                m_lastProbeOk.store(true);
                break;
            }
        }
        if (!m_lastProbeOk.load()) return;
    }

    if (HasDiscordRpcListenerLinux(pids)) return;

    // Flatpak Discord launched before YuziDPI cannot inherit new proxy overrides without restart;
    // still wait briefly to ensure it is not already healthy via another route.
    int waitSteps = (!flatpakId.empty() && !hasYuziProxyEnv) ? 5 : 15;
    for (int step = 0; step < waitSteps && m_running.load(); ++step) {
        for (int s = 0; s < 5 && m_running.load(); ++s) SleepMs(100);
        if (!m_running.load()) return;
        CollectLinuxDiscordPids(hp, pids, discordExe, flatpakId, hasYuziProxyEnv);
        if (pids.empty() || HasDiscordRpcListenerLinux(pids)) return;
    }

    if (!flatpakId.empty()) {
        pid_t killer = fork();
        if (killer == 0) {
            int devnull = open("/dev/null", O_WRONLY);
            if (devnull >= 0) { dup2(devnull, STDOUT_FILENO); dup2(devnull, STDERR_FILENO); close(devnull); }
            execlp("flatpak", "flatpak", "kill", flatpakId.c_str(), (char*)nullptr);
            _exit(127);
        } else if (killer > 0) {
            int st = 0;
            waitpid(killer, &st, 0);
        }
        SleepMs(400);
        for (pid_t pid : pids) {
            if (kill(pid, 0) == 0) kill(pid, SIGTERM);
        }
        SleepMs(300);
        for (pid_t pid : pids) {
            if (kill(pid, 0) == 0) kill(pid, SIGKILL);
        }
        SleepMs(200);
        if (!m_running.load()) return;

        // Double-fork so relaunched Flatpak Discord is reparented to init (zero zombies)
        pid_t p1 = fork();
        if (p1 == 0) {
            setsid();
            pid_t p2 = fork();
            if (p2 == 0) {
                int devnull = open("/dev/null", O_RDWR);
                if (devnull >= 0) {
                    dup2(devnull, STDIN_FILENO);
                    dup2(devnull, STDOUT_FILENO);
                    dup2(devnull, STDERR_FILENO);
                    close(devnull);
                }
                execlp("flatpak", "flatpak", "run", flatpakId.c_str(), (char*)nullptr);
                _exit(127);
            }
            _exit(0);
        } else if (p1 > 0) {
            int st = 0;
            waitpid(p1, &st, 0);
        }
        Log("[↻] Flatpak Discord (%s) aktif proxy ile otomatik yeniden başlatıldı.", flatpakId.c_str());
        return;
    }

    if (!PathExists(discordExe)) return;

    for (pid_t pid : pids) kill(pid, SIGTERM);
    SleepMs(700);
    for (pid_t pid : pids) {
        if (kill(pid, 0) == 0) kill(pid, SIGKILL);
    }
    SleepMs(150);
    if (!m_running.load()) return;

    // Double-fork so relaunched native Discord leaves zero zombie children
    pid_t p1 = fork();
    if (p1 == 0) {
        setsid();
        pid_t p2 = fork();
        if (p2 == 0) {
            unsetenv("HTTP_PROXY"); unsetenv("HTTPS_PROXY"); unsetenv("ALL_PROXY");
            unsetenv("http_proxy"); unsetenv("https_proxy"); unsetenv("all_proxy");
            execl(discordExe.c_str(), discordExe.c_str(), "--enable-features=EncryptedClientHello", (char*)nullptr);
            _exit(127);
        }
        _exit(0);
    } else if (p1 > 0) {
        int st = 0;
        waitpid(p1, &st, 0);
    }
    Log("[↻] Başlangıçta takılı kalan Discord otomatik kurtarıldı.");
}

void* ZeroDpiEngine::StartupWorkerThreadProc(void* param) {
    ZeroDpiEngine* self = (ZeroDpiEngine*)param;
    if (!self->m_running.load()) {
        self->m_activeWorkers.fetch_sub(1);
        return nullptr;
    }
    int lat = 0;
    BypassStage st = (BypassStage)self->m_selectedMode.load();
    if (self->m_running.load()) {
        st = self->RunAutoDiscovery(lat);
        if (self->m_running.load() && self->m_applySystemProxy.load() && !self->m_didStartupRescue.exchange(true)) {
            self->RescueStuckStartupDiscord();
        }
    }
    if (EngineStateCallback cb = self->m_stateCb.load()) {
        cb(st, self->m_running.load(), lat);
    }
    self->m_activeWorkers.fetch_sub(1);
    return nullptr;
}

void ZeroDpiEngine::OnSystemResume() {
    uint64_t now = GetTickCount64Ms();
    uint64_t prev = m_lastResumeTick.load();
    if (prev != 0 && now >= prev && (now - prev) < 3000) return;
    m_lastResumeTick.store(now);

    std::vector<int> staleSocks;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_dohCache.clear();
        staleSocks = m_activeRelaySocks;
    }
    if (m_running.load()) {
        for (int s : staleSocks) if (s >= 0) shutdown(s, SHUT_RDWR);
        if (m_applySystemProxy.load() && !IsCurrentSystemProxyMatching()) {
            EnableSystemSmartPac(true);
        }
    }
}

bool ZeroDpiEngine::Start(uint16_t httpPort, uint16_t socksPort, bool applySystemProxy) {
    if (m_running.load()) return true;

    m_applySystemProxy.store(applySystemProxy);
    m_httpListenSock = -1;
    m_socksListenSock = -1;

    for (uint16_t offset = 0; offset < 25; ++offset) {
        uint16_t cand = (uint16_t)(httpPort + offset);
        int s = CreateLocalListenSocket(cand);
        if (s >= 0) {
            m_httpListenSock = s;
            m_httpPort.store(cand);
            break;
        }
    }

    for (uint16_t offset = 0; offset < 25; ++offset) {
        uint16_t cand = (uint16_t)(socksPort + offset);
        if (cand == m_httpPort.load()) continue;
        int s = CreateLocalListenSocket(cand);
        if (s >= 0) {
            m_socksListenSock = s;
            m_socksPort.store(cand);
            break;
        }
    }

    if (m_httpListenSock < 0 || m_socksListenSock < 0) {
        if (m_httpListenSock >= 0) close(m_httpListenSock);
        if (m_socksListenSock >= 0) close(m_socksListenSock);
        m_httpListenSock = -1;
        m_socksListenSock = -1;
        Log("[!] Hata: Yerel portlar (%u / %u) kullanımda!", (unsigned)httpPort, (unsigned)socksPort);
        return false;
    }

    m_running.store(true);
    if (applySystemProxy) {
        EnableSystemSmartPac(true);
    }

    m_hasHttpThread = SpawnThread(&m_httpThread, HttpAcceptThreadProc, this, false);
    m_hasSocksThread = SpawnThread(&m_socksThread, SocksAcceptThreadProc, this, false);

    Log("[+] Tünel Aktif (127.0.0.1:%u / SOCKS5:%u)", (unsigned)m_httpPort.load(), (unsigned)m_socksPort.load());

    if (applySystemProxy) {
        m_activeWorkers.fetch_add(1);
        if (!SpawnThread(nullptr, StartupWorkerThreadProc, this, true)) {
            m_activeWorkers.fetch_sub(1);
        }
    }

    return true;
}

void ZeroDpiEngine::Stop() {
    if (!m_running.exchange(false)) return;
    m_didStartupRescue.store(false);

    if (m_proxyOwned.load()) {
        EnableSystemSmartPac(false);
    }

    if (m_httpListenSock >= 0) {
        shutdown(m_httpListenSock, SHUT_RDWR);
        close(m_httpListenSock);
        m_httpListenSock = -1;
    }
    if (m_socksListenSock >= 0) {
        shutdown(m_socksListenSock, SHUT_RDWR);
        close(m_socksListenSock);
        m_socksListenSock = -1;
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (int s : m_activeRelaySocks) {
            if (s >= 0) shutdown(s, SHUT_RDWR);
        }
    }

    if (m_hasHttpThread) {
        pthread_join(m_httpThread, nullptr);
        m_hasHttpThread = false;
    }
    if (m_hasSocksThread) {
        pthread_join(m_socksThread, nullptr);
        m_hasSocksThread = false;
    }

    for (int i = 0; i < 30 && m_activeWorkers.load() > 0; ++i) {
        SleepMs(25);
    }

    Log("[■] Servis durduruldu, sistem proxy ayarları kapatıldı.");
    if (EngineStateCallback cb = m_stateCb.load()) {
        cb((BypassStage)m_activeStage.load(), false, 0);
    }
}

// ---------- Native Linux System Proxy (GNOME GSettings + KDE kioslaverc + proxy.env) ----------

static bool HasGnomeProxySchema() {
    GSettingsSchemaSource* src = g_settings_schema_source_get_default();
    if (!src) return false;
    GSettingsSchema* schema = g_settings_schema_source_lookup(src, "org.gnome.system.proxy", TRUE);
    if (!schema) return false;
    g_settings_schema_unref(schema);
    return true;
}

static std::string GetKioSlaveRcPath() {
    const char* xdg = getenv("XDG_CONFIG_HOME");
    std::string base = (xdg && xdg[0]) ? std::string(xdg) : (GetUserHomeDir() + "/.config");
    return base + "/kioslaverc";
}

static bool IsKdeEnvironment() {
    const char* desk = getenv("XDG_CURRENT_DESKTOP");
    if (desk && ContainsCaseInsensitive(desk, "kde")) return true;
    const char* kdeSess = getenv("KDE_FULL_SESSION");
    if (kdeSess && kdeSess[0]) return true;
    return PathExists(GetKioSlaveRcPath());
}

static void UpdateKdeKioSlaveRc(bool enable, int scope, uint16_t httpPort, uint16_t socksPort, const std::string& pacUrl) {
    std::string path = GetKioSlaveRcPath();
    std::vector<std::string> lines;
    {
        std::ifstream ifs(path);
        std::string line;
        while (std::getline(ifs, line)) lines.push_back(line);
    }

    std::vector<std::string> outLines;
    bool inProxySec = false;
    bool wroteSection = false;

    auto emitProxySection = [&]() {
        outLines.push_back("[Proxy Settings]");
        if (!enable) {
            outLines.push_back("ProxyType=0");
            outLines.push_back("Proxy Config Script=");
            outLines.push_back("httpProxy=");
            outLines.push_back("httpsProxy=");
            outLines.push_back("socksProxy=");
        } else if (scope == SCOPE_FULL_SYSTEM) {
            outLines.push_back("ProxyType=1");
            outLines.push_back("httpProxy=http://127.0.0.1:" + std::to_string(httpPort));
            outLines.push_back("httpsProxy=http://127.0.0.1:" + std::to_string(httpPort));
            outLines.push_back("socksProxy=socks://127.0.0.1:" + std::to_string(socksPort));
            outLines.push_back("NoProxyFor=localhost,127.0.0.0/8,192.168.0.0/16,10.0.0.0/8,172.16.0.0/12");
            outLines.push_back("Proxy Config Script=");
        } else {
            outLines.push_back("ProxyType=2");
            outLines.push_back("Proxy Config Script=" + pacUrl);
            outLines.push_back("httpProxy=http://127.0.0.1:" + std::to_string(httpPort));
            outLines.push_back("httpsProxy=http://127.0.0.1:" + std::to_string(httpPort));
            outLines.push_back("socksProxy=socks://127.0.0.1:" + std::to_string(socksPort));
            outLines.push_back("NoProxyFor=localhost,127.0.0.0/8,192.168.0.0/16,10.0.0.0/8,172.16.0.0/12");
        }
        wroteSection = true;
    };

    for (const auto& l : lines) {
        std::string t = TrimSpaces(l);
        if (!t.empty() && t.front() == '[' && t.back() == ']') {
            if (inProxySec) inProxySec = false;
            if (t == "[Proxy Settings]") {
                inProxySec = true;
                emitProxySection();
                continue;
            }
        }
        if (inProxySec) {
            if (t.rfind("ProxyType=", 0) == 0 ||
                t.rfind("Proxy Config Script=", 0) == 0 ||
                t.rfind("httpProxy=", 0) == 0 ||
                t.rfind("httpsProxy=", 0) == 0 ||
                t.rfind("socksProxy=", 0) == 0 ||
                t.rfind("NoProxyFor=", 0) == 0) {
                continue;
            }
        }
        outLines.push_back(l);
    }

    if (!wroteSection) {
        if (!outLines.empty() && !outLines.back().empty()) outLines.push_back("");
        emitProxySection();
    }

    std::string tmpPath = path + ".yuzitmp";
    {
        std::ofstream ofs(tmpPath, std::ios::trunc);
        if (!ofs.is_open()) return;
        for (const auto& l : outLines) ofs << l << "\n";
    }
    rename(tmpPath.c_str(), path.c_str());

    // Notify KDE KIO via session D-Bus without spawning external processes
    GError* err = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (bus) {
        g_dbus_connection_emit_signal(bus, nullptr, "/KIO/Scheduler",
            "org.kde.KIO.Scheduler", "reparseSlaveConfiguration",
            g_variant_new("(s)", ""), nullptr);
        g_object_unref(bus);
    } else if (err) {
        g_error_free(err);
    }
}

static std::string GetFlatpakGlobalOverridePath() {
    const char* xdgData = getenv("XDG_DATA_HOME");
    std::string base = (xdgData && xdgData[0]) ? std::string(xdgData) : (GetUserHomeDir() + "/.local/share");
    return base + "/flatpak/overrides/global";
}

static bool IsFlatpakInstalled() {
    const char* xdgData = getenv("XDG_DATA_HOME");
    std::string userFlatpak = ((xdgData && xdgData[0]) ? std::string(xdgData) : (GetUserHomeDir() + "/.local/share")) + "/flatpak";
    return PathExists("/var/lib/flatpak") || PathExists(userFlatpak) || PathExists("/usr/bin/flatpak");
}

static void UpdateFlatpakGlobalProxy(bool enable, int scope, uint16_t httpPort, const std::vector<TunnelTargetItem>& items) {
    std::string path = GetFlatpakGlobalOverridePath();
    if (!enable && !PathExists(path)) return;
    if (enable && !IsFlatpakInstalled()) return;

    GKeyFile* kf = g_key_file_new();
    if (!kf) return;

    if (PathExists(path)) {
        g_key_file_load_from_file(kf, path.c_str(),
            (GKeyFileFlags)(G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS), nullptr);
    }

    const char* envGroup = "Environment";
    const char* proxyKeys[] = { "http_proxy", "https_proxy", "HTTP_PROXY", "HTTPS_PROXY" };

    if (enable) {
        size_t sl = path.rfind('/');
        if (sl != std::string::npos) EnsureDirRecursive(path.substr(0, sl), 0755);

        std::string proxyVal = "http://127.0.0.1:" + std::to_string(httpPort);
        std::string noProxyVal = "localhost,127.0.0.1,::1,10.0.0.0/8,172.16.0.0/12,192.168.0.0/16";
        if (scope == SCOPE_ALL_EXCEPT_EXCLUDED) {
            for (const auto& it : items) {
                if (it.isExcluded && it.enabled && it.type == ITEM_DOMAIN && !it.pathOrDomain.empty()) {
                    noProxyVal += "," + it.pathOrDomain + ",." + it.pathOrDomain;
                }
            }
        }

        for (const char* k : proxyKeys) {
            g_key_file_set_string(kf, envGroup, k, proxyVal.c_str());
        }
        g_key_file_set_string(kf, envGroup, "no_proxy", noProxyVal.c_str());
        g_key_file_set_string(kf, envGroup, "NO_PROXY", noProxyVal.c_str());

        gsize outLen = 0;
        gchar* data = g_key_file_to_data(kf, &outLen, nullptr);
        if (data) {
            std::string tmpPath = path + ".yuzitmp";
            std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
            if (ofs.is_open()) {
                ofs.write(data, (std::streamsize)outLen);
                ofs.close();
                rename(tmpPath.c_str(), path.c_str());
            }
            g_free(data);
        }
    } else {
        bool removedAny = false;
        if (g_key_file_has_group(kf, envGroup)) {
            for (const char* k : proxyKeys) {
                gchar* val = g_key_file_get_string(kf, envGroup, k, nullptr);
                if (val) {
                    if (IsYuziProxyUrlValue(val, httpPort)) {
                        g_key_file_remove_key(kf, envGroup, k, nullptr);
                        removedAny = true;
                    }
                    g_free(val);
                }
            }
            if (removedAny) {
                const char* npKeys[] = { "no_proxy", "NO_PROXY" };
                for (const char* nk : npKeys) {
                    gchar* nv = g_key_file_get_string(kf, envGroup, nk, nullptr);
                    if (nv) {
                        if (strncmp(nv, "localhost,127.0.0.1,::1,10.0.0.0/8", 34) == 0) {
                            g_key_file_remove_key(kf, envGroup, nk, nullptr);
                        }
                        g_free(nv);
                    }
                }
            }
            gsize envKeyCount = 0;
            gchar** envKeys = g_key_file_get_keys(kf, envGroup, &envKeyCount, nullptr);
            if (envKeys) g_strfreev(envKeys);
            if (envKeyCount == 0) {
                g_key_file_remove_group(kf, envGroup, nullptr);
            }
        }

        if (removedAny) {
            gsize groupCount = 0;
            gchar** groups = g_key_file_get_groups(kf, &groupCount);
            if (groups) g_strfreev(groups);
            if (groupCount == 0) {
                unlink(path.c_str());
            } else {
                gsize outLen = 0;
                gchar* data = g_key_file_to_data(kf, &outLen, nullptr);
                if (data) {
                    std::string tmpPath = path + ".yuzitmp";
                    std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
                    if (ofs.is_open()) {
                        ofs.write(data, (std::streamsize)outLen);
                        ofs.close();
                        rename(tmpPath.c_str(), path.c_str());
                    }
                    g_free(data);
                }
            }
        }
    }

    g_key_file_free(kf);
}

void ZeroDpiEngine::WriteProxyEnvFile(bool enable) {
    std::string envPath = GetConfigDir() + "/proxy.env";
    if (!enable) {
        unlink(envPath.c_str());
        return;
    }
    std::ofstream ofs(envPath, std::ios::trunc);
    if (!ofs.is_open()) return;
    uint16_t hp = m_httpPort.load();
    uint16_t sp = m_socksPort.load();
    ofs << "export http_proxy=http://127.0.0.1:" << hp << "\n";
    ofs << "export https_proxy=http://127.0.0.1:" << hp << "\n";
    ofs << "export all_proxy=socks5h://127.0.0.1:" << sp << "\n";
    ofs << "export HTTP_PROXY=http://127.0.0.1:" << hp << "\n";
    ofs << "export HTTPS_PROXY=http://127.0.0.1:" << hp << "\n";
    ofs << "export ALL_PROXY=socks5h://127.0.0.1:" << sp << "\n";
    ofs << "export no_proxy=localhost,127.0.0.1,192.168.0.0/16,10.0.0.0/8,172.16.0.0/12\n";
}

bool ZeroDpiEngine::HasStaleYuziSystemProxy() {
    if (HasGnomeProxySchema()) {
        GSettings* s = g_settings_new("org.gnome.system.proxy");
        if (s) {
            gchar* mode = g_settings_get_string(s, "mode");
            gchar* pac  = g_settings_get_string(s, "autoconfig-url");
            bool stale = false;
            if (mode && strcmp(mode, "auto") == 0 && pac &&
                ContainsCaseInsensitive(pac, "http://127.0.0.1:31") &&
                ContainsCaseInsensitive(pac, "/proxy.pac")) {
                stale = true;
            } else if (mode && strcmp(mode, "manual") == 0) {
                GSettings* hs = g_settings_new("org.gnome.system.proxy.http");
                if (hs) {
                    gchar* host = g_settings_get_string(hs, "host");
                    gint port   = g_settings_get_int(hs, "port");
                    if (host && strcmp(host, "127.0.0.1") == 0 && port >= 3131 && port <= 3155) {
                        stale = true;
                    }
                    g_free(host);
                    g_object_unref(hs);
                }
            }
            g_free(mode);
            g_free(pac);
            g_object_unref(s);
            if (stale) return true;
        }
    }

    if (PathExists(GetKioSlaveRcPath())) {
        std::ifstream ifs(GetKioSlaveRcPath());
        std::string line;
        while (std::getline(ifs, line)) {
            if (ContainsCaseInsensitive(line, "http://127.0.0.1:31") &&
                (ContainsCaseInsensitive(line, "/proxy.pac") || line.rfind("httpProxy=", 0) == 0)) {
                return true;
            }
        }
    }

    std::string flatpakPath = GetFlatpakGlobalOverridePath();
    if (PathExists(flatpakPath)) {
        std::ifstream ifs(flatpakPath);
        std::string line;
        while (std::getline(ifs, line)) {
            if (ContainsCaseInsensitive(line, "proxy=http://127.0.0.1:31")) {
                return true;
            }
        }
    }
    return false;
}

bool ZeroDpiEngine::IsCurrentSystemProxyMatching() const {
    if (!m_running.load() || !m_applySystemProxy.load()) return false;
    if (!HasGnomeProxySchema()) return true;

    GSettings* s = g_settings_new("org.gnome.system.proxy");
    if (!s) return false;
    gchar* mode = g_settings_get_string(s, "mode");
    bool ok = false;
    if (m_scopeMode.load() == SCOPE_FULL_SYSTEM) {
        if (mode && strcmp(mode, "manual") == 0) {
            GSettings* hs = g_settings_new("org.gnome.system.proxy.http");
            if (hs) {
                gchar* host = g_settings_get_string(hs, "host");
                gint port = g_settings_get_int(hs, "port");
                ok = (host && strcmp(host, "127.0.0.1") == 0 && port == (gint)m_httpPort.load());
                g_free(host);
                g_object_unref(hs);
            }
        }
    } else {
        if (mode && strcmp(mode, "auto") == 0) {
            gchar* pac = g_settings_get_string(s, "autoconfig-url");
            char prefix[64];
            snprintf(prefix, sizeof(prefix), "http://127.0.0.1:%u/proxy.pac", (unsigned)m_httpPort.load());
            ok = (pac && strncmp(pac, prefix, strlen(prefix)) == 0);
            g_free(pac);
        }
    }
    g_free(mode);
    g_object_unref(s);
    return ok;
}

bool ZeroDpiEngine::EnableSystemSmartPac(bool enable) {
    int scope = m_scopeMode.load();
    uint16_t hp = m_httpPort.load();
    uint16_t sp = m_socksPort.load();
    uint32_t ver = enable ? (m_pacVersion.fetch_add(1) + 1) : m_pacVersion.load();

    char pacUrlBuf[128];
    snprintf(pacUrlBuf, sizeof(pacUrlBuf), "http://127.0.0.1:%u/proxy.pac?v=%u", (unsigned)hp, ver);
    std::string pacUrl(pacUrlBuf);

    if (HasGnomeProxySchema()) {
        GSettings* s = g_settings_new("org.gnome.system.proxy");
        GSettings* hs = g_settings_new("org.gnome.system.proxy.http");
        GSettings* hss = g_settings_new("org.gnome.system.proxy.https");
        GSettings* ss = g_settings_new("org.gnome.system.proxy.socks");
        if (s) {
            if (enable) {
                std::vector<std::string> ignoreList = {
                    "localhost", "127.0.0.0/8", "::1", "10.0.0.0/8", "192.168.0.0/16", "172.16.0.0/12"
                };
                if (scope == SCOPE_ALL_EXCEPT_EXCLUDED) {
                    auto items = GetTunnelItems();
                    for (const auto& it : items) {
                        if (it.isExcluded && it.enabled && it.type == ITEM_DOMAIN && !it.pathOrDomain.empty()) {
                            ignoreList.push_back(it.pathOrDomain);
                            ignoreList.push_back("*." + it.pathOrDomain);
                        }
                    }
                }
                std::vector<const char*> cIgnore;
                cIgnore.reserve(ignoreList.size() + 1);
                for (const auto& entry : ignoreList) cIgnore.push_back(entry.c_str());
                cIgnore.push_back(nullptr);

                g_settings_set_strv(s, "ignore-hosts", cIgnore.data());
                if (hs)  { g_settings_set_string(hs, "host", "127.0.0.1");  g_settings_set_int(hs, "port", (gint)hp); }
                if (hss) { g_settings_set_string(hss, "host", "127.0.0.1"); g_settings_set_int(hss, "port", (gint)hp); }
                if (ss)  { g_settings_set_string(ss, "host", "127.0.0.1");  g_settings_set_int(ss, "port", (gint)sp); }

                if (scope == SCOPE_FULL_SYSTEM) {
                    g_settings_set_string(s, "autoconfig-url", "");
                    g_settings_set_string(s, "mode", "manual");
                } else {
                    g_settings_set_string(s, "autoconfig-url", pacUrl.c_str());
                    g_settings_set_string(s, "mode", "auto");
                }
            } else {
                g_settings_set_string(s, "mode", "none");
                g_settings_set_string(s, "autoconfig-url", "");
                if (hs)  { g_settings_set_string(hs, "host", "");  g_settings_set_int(hs, "port", 0); }
                if (hss) { g_settings_set_string(hss, "host", ""); g_settings_set_int(hss, "port", 0); }
                if (ss)  { g_settings_set_string(ss, "host", "");  g_settings_set_int(ss, "port", 0); }
            }
            g_settings_sync();
            g_object_unref(s);
        }
        if (hs) g_object_unref(hs);
        if (hss) g_object_unref(hss);
        if (ss) g_object_unref(ss);
    }

    if (IsKdeEnvironment()) {
        UpdateKdeKioSlaveRc(enable, scope, hp, sp, pacUrl);
    }

    UpdateFlatpakGlobalProxy(enable, scope, hp, GetTunnelItems());
    WriteProxyEnvFile(enable);
    m_proxyOwned.store(enable);
    return true;
}

// ---------- Config INI Persistence (~/.config/yuzidpi/yuzidpi.ini) ----------

void ZeroDpiEngine::LoadConfig(const std::string& iniPath, bool& outAutoConnect, bool& outStartMinimized,
                               bool& outCheckUpdates, bool& outAutoInstallUpdates, std::string& outLang) {
    outAutoConnect = true;
    outStartMinimized = true;
    outCheckUpdates = true;
    outAutoInstallUpdates = true;
    outLang.clear();

    std::ifstream ifs(iniPath);
    if (!ifs.is_open()) return;

    std::map<std::string, std::string> settings;
    std::map<std::string, std::string> targets;
    std::string section, line;

    while (std::getline(ifs, line)) {
        std::string t = TrimSpaces(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t.front() == '[' && t.back() == ']') {
            section = t.substr(1, t.size() - 2);
            continue;
        }
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string k = TrimSpaces(t.substr(0, eq));
        std::string v = TrimSpaces(t.substr(eq + 1));
        if (section == "Settings") settings[k] = v;
        else if (section == "Targets") targets[k] = v;
    }

    auto getInt = [&](const std::map<std::string, std::string>& m, const std::string& k, int defVal) -> int {
        auto it = m.find(k);
        return (it != m.end() && !it->second.empty()) ? atoi(it->second.c_str()) : defVal;
    };

    SetScopeMode((TunnelScopeMode)getInt(settings, "ScopeMode", 0));
    SetSelectedMode(getInt(settings, "StageMode", 2));
    outAutoConnect        = (getInt(settings, "AutoConnect", 1) != 0);
    outStartMinimized     = (getInt(settings, "StartMinimized", 1) != 0);
    outCheckUpdates       = (getInt(settings, "CheckUpdates", 1) != 0);
    outAutoInstallUpdates = (getInt(settings, "AutoInstallUpdates", 1) != 0);
    if (settings.count("Language")) outLang = settings["Language"];

    int itemCount = getInt(targets, "Count", -1);
    if (itemCount >= 0) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_tunnelItems.clear();
        for (int i = 0; i < itemCount; ++i) {
            std::string kType = "Type_" + std::to_string(i);
            std::string kVal  = "Value_" + std::to_string(i);
            std::string kExcl = "Excl_" + std::to_string(i);
            auto itV = targets.find(kVal);
            if (itV == targets.end() || itV->second.empty()) continue;

            TunnelTargetItem item;
            item.type = (TunnelItemType)getInt(targets, kType, 2);
            item.pathOrDomain = itV->second;
            item.displayName = (item.type == ITEM_DOMAIN) ? itV->second : ExtractFileName(itV->second);
            item.enabled = true;
            item.isExcluded = (getInt(targets, kExcl, 0) != 0);
            m_tunnelItems.push_back(item);
        }
    }
}

void ZeroDpiEngine::SaveConfig(const std::string& iniPath, bool autoConnect, bool startMinimized,
                               bool checkUpdates, bool autoInstallUpdates, const std::string& lang) {
    size_t sl = iniPath.rfind('/');
    if (sl != std::string::npos) {
        EnsureDirRecursive(iniPath.substr(0, sl), 0700);
    }

    std::string tmpPath = iniPath + ".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::trunc);
        if (!ofs.is_open()) return;
        ofs << "[Settings]\n";
        ofs << "ScopeMode=" << m_scopeMode.load() << "\n";
        ofs << "StageMode=" << m_selectedMode.load() << "\n";
        ofs << "UseSystemPac=" << (m_useSystemPac.load() ? 1 : 0) << "\n";
        ofs << "AutoConnect=" << (autoConnect ? 1 : 0) << "\n";
        ofs << "StartMinimized=" << (startMinimized ? 1 : 0) << "\n";
        ofs << "CheckUpdates=" << (checkUpdates ? 1 : 0) << "\n";
        ofs << "AutoInstallUpdates=" << (autoInstallUpdates ? 1 : 0) << "\n";
        if (!lang.empty()) ofs << "Language=" << lang << "\n";

        std::vector<TunnelTargetItem> items = GetTunnelItems();
        ofs << "\n[Targets]\n";
        ofs << "Count=" << items.size() << "\n";
        for (size_t i = 0; i < items.size(); ++i) {
            ofs << "Type_" << i << "=" << (int)items[i].type << "\n";
            ofs << "Value_" << i << "=" << items[i].pathOrDomain << "\n";
            ofs << "Excl_" << i << "=" << (items[i].isExcluded ? 1 : 0) << "\n";
        }
    }
    rename(tmpPath.c_str(), iniPath.c_str());
}

// ---------- XDG Autostart (~/.config/autostart/yuzidpi.desktop) ----------

static std::string GetAutostartDesktopPath() {
    const char* xdg = getenv("XDG_CONFIG_HOME");
    std::string base = (xdg && xdg[0]) ? std::string(xdg) : (GetUserHomeDir() + "/.config");
    return base + "/autostart/yuzidpi.desktop";
}

bool ZeroDpiEngine::IsLinuxAutostartEnabled() {
    return PathExists(GetAutostartDesktopPath());
}

bool ZeroDpiEngine::SetLinuxAutostart(bool enable, bool startMinimized) {
    std::string path = GetAutostartDesktopPath();
    if (!enable) {
        unlink(path.c_str());
        return true;
    }
    size_t sl = path.rfind('/');
    if (sl != std::string::npos) EnsureDirRecursive(path.substr(0, sl), 0755);

    std::string exePath = GetSelfExePath();
    std::ofstream ofs(path, std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs << "[Desktop Entry]\n";
    ofs << "Type=Application\n";
    ofs << "Name=YuziDPI\n";
    ofs << "Comment=Smart Local Proxy & Network Packet Optimizer\n";
    ofs << "Exec=\"" << exePath << "\"" << (startMinimized ? " --minimized" : "") << "\n";
    ofs << "Terminal=false\n";
    ofs << "Categories=Network;\n";
    ofs << "Hidden=false\n";
    ofs << "X-GNOME-Autostart-enabled=true\n";
    return true;
}
