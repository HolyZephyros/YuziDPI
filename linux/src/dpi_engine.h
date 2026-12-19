#pragma once

#include <stdint.h>
#include <pthread.h>
#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <atomic>

struct DohCacheEntry {
    std::string ip;
    uint64_t expireTickMs{0};
};

// 6 Kademeli Paket Optimizasyon Merdiveni (En hafif 0ms'den en güçlüye)
enum BypassStage : int {
    STAGE_0_DIRECT            = 0, // Doğrudan geçiş (%0 müdahale)
    STAGE_1_FAST_TLS_REC      = 1, // Kademe 1 (En Hafif - 0ms): Tek Paket TLS Record SNI Bölme
    STAGE_2_DUAL_PKT_0MS      = 2, // Kademe 2 (Çok Hafif - 0ms): 1-Byte Başlık + Çift Paket Mikro Zarf
    STAGE_3_MICRO_1MS         = 3, // Kademe 3 (Hafif+ - 1ms): 3'lü Mikro TLS Zarfı + Hızlı TCP Bölme
    STAGE_4_HYBRID_SUPER      = 4, // Kademe 4 (Dengeli Güçlü): Hibrit Mikro TLS Zarfı + Ayrı Segment
    STAGE_5_ANYCAST_ULTRA     = 5, // Kademe 5 (Çok Güçlü): Anycast Temiz IP + Tam Mikro TLS Desync
    STAGE_6_UPSTREAM_TUNNEL   = 6  // Kademe 6 (Maksimum): Anycast + 1-Harflik Tam Granüler SNI Bölme
};

enum TunnelItemType : int {
    ITEM_APP_EXE = 0,
    ITEM_FOLDER  = 1,
    ITEM_DOMAIN  = 2
};

// 3 Kademeli Çalışma Kapsamı
enum TunnelScopeMode : int {
    SCOPE_ONLY_LISTED         = 0, // 1. Sadece Listedeki Uygulama, Klasör ve Siteler
    SCOPE_ALL_EXCEPT_EXCLUDED = 1, // 2. Belirtilenler Dışında Tüm Sistem (Hariç Tutma Modu)
    SCOPE_FULL_SYSTEM         = 2  // 3. Tüm Sistem (Her Şeyi Tünelle)
};

struct TunnelTargetItem {
    TunnelItemType type;
    std::string pathOrDomain; // UTF-8 binary tam yolu, klasör yolu veya domain adı
    std::string displayName;
    bool enabled{true};
    bool isExcluded{false};   // false = Tünelle, true = Hariç Tut
};

typedef void (*EngineLogCallback)(const char* msg);
typedef void (*EngineStateCallback)(BypassStage activeStage, bool running, int latencyMs);

class ZeroDpiEngine {
public:
    ZeroDpiEngine();
    ~ZeroDpiEngine();

    bool Start(uint16_t httpPort = 3131, uint16_t socksPort = 1080, bool applySystemProxy = true);
    void Stop();
    bool IsRunning() const { return m_running.load(); }

    BypassStage RunAutoDiscovery(int& outLatencyMs);

    // Sistem geneli PAC / Proxy yönlendirmesi (GNOME/Cinnamon/XFCE GSettings + KDE Plasma kioslaverc)
    bool EnableSystemSmartPac(bool enable);
    bool OwnsSystemProxy() const { return m_proxyOwned.load(); }
    bool IsCurrentSystemProxyMatching() const;
    static bool HasStaleYuziSystemProxy();
    void SetUseSystemPac(bool use) { m_useSystemPac.store(use); }
    bool GetUseSystemPac() const { return m_useSystemPac.load(); }

    void SetScopeMode(TunnelScopeMode mode);
    TunnelScopeMode GetScopeMode() const { return (TunnelScopeMode)m_scopeMode.load(); }

    void SetSelectedMode(int mode);
    void ApplyLiveSwitch(bool stageChanged = false);
    void OnSystemResume();
    int GetSelectedMode() const { return m_selectedMode.load(); }
    BypassStage GetActiveStage() const { return (BypassStage)m_activeStage.load(); }
    int GetLastDiscoveryLatency() const { return m_lastLatencyMs.load(); }
    uint16_t GetHttpPort() const { return m_httpPort.load(); }
    uint16_t GetSocksPort() const { return m_socksPort.load(); }

    void AddTunnelItem(TunnelItemType type, const std::string& pathOrDomain, bool isExcluded = false);
    void ToggleTunnelItemRule(int index);
    void RemoveTunnelItem(int index);
    std::vector<TunnelTargetItem> GetTunnelItems() const;

    // Ayarları ~/.config/yuzidpi/yuzidpi.ini dosyasına kaydet / yükle
    void LoadConfig(const std::string& iniPath, bool& outAutoConnect, bool& outStartMinimized,
                    bool& outCheckUpdates, bool& outAutoInstallUpdates, std::string& outLang);
    void SaveConfig(const std::string& iniPath, bool autoConnect, bool startMinimized,
                    bool checkUpdates, bool autoInstallUpdates, const std::string& lang);

    // XDG Autostart (~/.config/autostart/yuzidpi.desktop)
    static bool IsLinuxAutostartEnabled();
    static bool SetLinuxAutostart(bool enable, bool startMinimized = false);
    static std::string GetConfigDir();
    static std::string GetConfigIniPath();
    static std::string GetSelfExePath();
    static double GetCurrentRamMb();

    void SetCallbacks(EngineLogCallback logCb, EngineStateCallback stateCb) {
        m_logCb.store(logCb);
        m_stateCb.store(stateCb);
    }

    static const char* GetStageShortName(BypassStage stage);
    static bool FindTlsSniOffset(const uint8_t* data, int len, int& sniStart, int& sniLen, std::string& outHost);
    static std::vector<uint8_t> SplitIntoTlsRecords(const uint8_t* recordData, int recordLen, const std::vector<int>& hsSplitOffsets);

    std::string ResolveDoH(const std::string& host, BypassStage stage = STAGE_1_FAST_TLS_REC);
    bool SendInitialPayloadWithStage(int remoteSock, const uint8_t* data, int len, BypassStage stage);
    bool ProbeDomainAtStage(const std::string& host, uint16_t port, BypassStage stage, int& outLatencyMs);

private:
    static void* HttpAcceptThreadProc(void* param);
    static void* SocksAcceptThreadProc(void* param);
    static void* ClientWorkerThreadProc(void* param);
    static void* StartupWorkerThreadProc(void* param);

    void HandleHttpClient(int clientSock);
    void HandleSocks5Client(int clientSock);
    void ServePacFile(int clientSock);
    int RelaySockets(int s1, int s2, bool isPlainHttp = false);

    int ConnectToTarget(const std::string& host, uint16_t port, BypassStage stage);

    bool IsUserExcludedHost(const std::string& host) const;
    bool IsTargetInBypassList(const std::string& host) const;
    bool IsDiscordTargeted() const;
    void RescueStuckStartupDiscord();
    bool ResolveBypassDecisionFast(int clientSock, const std::string& host, std::string& outClientExe, std::string& outReason) const;
    bool ShouldBypassConnection(const std::string& host, const std::string& clientFullPath, const std::string& clientExeName, std::string& outReason) const;

    void RegisterRelaySocket(int s);
    void UnregisterRelaySocket(int s);
    void Log(const char* fmt, ...);

    void WriteProxyEnvFile(bool enable);

private:
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_proxyOwned{false};
    std::atomic<bool> m_applySystemProxy{true};
    std::atomic<bool> m_discovering{false};
    std::atomic<bool> m_didStartupRescue{false};
    std::atomic<bool> m_lastProbeOk{false};
    std::atomic<bool> m_useSystemPac{true};
    std::atomic<int>  m_scopeMode{SCOPE_ONLY_LISTED};
    std::atomic<int>  m_selectedMode{STAGE_2_DUAL_PKT_0MS};
    std::atomic<int>  m_activeStage{STAGE_2_DUAL_PKT_0MS};
    std::atomic<int>  m_lastLatencyMs{0};
    std::atomic<int>  m_activeWorkers{0};
    std::atomic<uint32_t> m_pacVersion{1};
    std::atomic<int>      m_bestDohProvider{0};
    std::atomic<uint64_t> m_lastResumeTick{0};

    std::atomic<uint16_t> m_httpPort{3131};
    std::atomic<uint16_t> m_socksPort{1080};

    int m_httpListenSock{-1};
    int m_socksListenSock{-1};
    bool m_hasHttpThread{false};
    bool m_hasSocksThread{false};
    pthread_t m_httpThread{};
    pthread_t m_socksThread{};

    mutable std::mutex m_mutex;
    std::map<std::string, DohCacheEntry> m_dohCache;
    std::vector<TunnelTargetItem> m_tunnelItems;
    std::vector<int> m_activeRelaySocks;

    std::atomic<EngineLogCallback> m_logCb{nullptr};
    std::atomic<EngineStateCallback> m_stateCb{nullptr};
};
