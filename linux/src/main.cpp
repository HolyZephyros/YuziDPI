#include "dpi_engine.h"
#include "i18n_utf8.h"
#include "embedded_assets.h"
#include "ota_updater.h"

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <string>
#include <vector>

// ---------- Optional AppIndicator3 / Ayatana AppIndicator3 via dlopen ----------
namespace TrayHelper {

typedef void* (*PFN_app_indicator_new)(const char* id, const char* icon_name, int category);
typedef void  (*PFN_app_indicator_set_icon_theme_path)(void* ind, const char* path);
typedef void  (*PFN_app_indicator_set_icon_full)(void* ind, const char* icon_name, const char* desc);
typedef void  (*PFN_app_indicator_set_status)(void* ind, int status);
typedef void  (*PFN_app_indicator_set_menu)(void* ind, GtkMenu* menu);
typedef void  (*PFN_app_indicator_set_title)(void* ind, const char* title);

static void* g_lib = nullptr;
static void* g_indicator = nullptr;
static GtkWidget* g_trayMenu = nullptr;
static GtkWidget* g_itemOpen = nullptr;
static GtkWidget* g_itemToggle = nullptr;
static GtkWidget* g_itemExit = nullptr;

static bool Init(const std::string& iconDir,
                 GCallback onOpen, GCallback onToggle, GCallback onExit) {
    const char* candidates[] = {
        "libayatana-appindicator3.so.1",
        "libappindicator3.so.1"
    };
    for (const char* libName : candidates) {
        g_lib = dlopen(libName, RTLD_LAZY);
        if (g_lib) break;
    }
    if (!g_lib) return false;

    auto pNew       = (PFN_app_indicator_new)dlsym(g_lib, "app_indicator_new");
    auto pThemePath = (PFN_app_indicator_set_icon_theme_path)dlsym(g_lib, "app_indicator_set_icon_theme_path");
    auto pIconFull  = (PFN_app_indicator_set_icon_full)dlsym(g_lib, "app_indicator_set_icon_full");
    auto pStatus    = (PFN_app_indicator_set_status)dlsym(g_lib, "app_indicator_set_status");
    auto pMenu      = (PFN_app_indicator_set_menu)dlsym(g_lib, "app_indicator_set_menu");
    auto pTitle     = (PFN_app_indicator_set_title)dlsym(g_lib, "app_indicator_set_title");
    if (!pNew || !pStatus || !pMenu) return false;

    // APP_INDICATOR_CATEGORY_APPLICATION_STATUS = 0, APP_INDICATOR_STATUS_ACTIVE = 1
    g_indicator = pNew("yuzidpi-tray", "yuzidpi", 0);
    if (!g_indicator) return false;

    if (pThemePath && !iconDir.empty()) pThemePath(g_indicator, iconDir.c_str());
    if (pIconFull) pIconFull(g_indicator, "yuzidpi", "YuziDPI");
    if (pTitle) pTitle(g_indicator, "YuziDPI");

    g_trayMenu = gtk_menu_new();
    g_itemOpen   = gtk_menu_item_new_with_label("Open Window");
    g_itemToggle = gtk_menu_item_new_with_label("Start");
    GtkWidget* sep = gtk_separator_menu_item_new();
    g_itemExit   = gtk_menu_item_new_with_label("Exit");

    g_signal_connect(g_itemOpen,   "activate", onOpen,   nullptr);
    g_signal_connect(g_itemToggle, "activate", onToggle, nullptr);
    g_signal_connect(g_itemExit,   "activate", onExit,   nullptr);

    gtk_menu_shell_append(GTK_MENU_SHELL(g_trayMenu), g_itemOpen);
    gtk_menu_shell_append(GTK_MENU_SHELL(g_trayMenu), g_itemToggle);
    gtk_menu_shell_append(GTK_MENU_SHELL(g_trayMenu), sep);
    gtk_menu_shell_append(GTK_MENU_SHELL(g_trayMenu), g_itemExit);
    gtk_widget_show_all(g_trayMenu);

    pMenu(g_indicator, GTK_MENU(g_trayMenu));
    pStatus(g_indicator, 1);
    return true;
}

static bool IsActive() { return g_indicator != nullptr; }

static void UpdateLabels(const UiStrings& loc, bool running) {
    if (!g_indicator) return;
    if (g_itemOpen)   gtk_menu_item_set_label(GTK_MENU_ITEM(g_itemOpen), loc.trayOpen);
    if (g_itemToggle) gtk_menu_item_set_label(GTK_MENU_ITEM(g_itemToggle), running ? loc.trayStop : loc.trayStart);
    if (g_itemExit)   gtk_menu_item_set_label(GTK_MENU_ITEM(g_itemExit), loc.trayExit);
}

static void Destroy() {
    if (g_indicator && g_lib) {
        auto pStatus = (PFN_app_indicator_set_status)dlsym(g_lib, "app_indicator_set_status");
        if (pStatus) pStatus(g_indicator, 0); // PASSIVE
        g_object_unref(g_indicator);
        g_indicator = nullptr;
    }
}

} // namespace TrayHelper

// ---------- Single-Instance Lock + Unix IPC Socket ----------
static int g_lockFd = -1;
static int g_ipcListenFd = -1;
static std::string g_ipcSockPath;
static int g_sigPipe[2] = { -1, -1 };

static std::string GetRuntimeBaseDir() {
    const char* xdg = getenv("XDG_RUNTIME_DIR");
    if (xdg && xdg[0]) return std::string(xdg);
    return "/tmp";
}

static bool AcquireSingleInstance(bool wantShowExisting) {
    std::string base = GetRuntimeBaseDir();
    char lockPath[256], sockPath[256];
    snprintf(lockPath, sizeof(lockPath), "%s/yuzidpi-%u.lock", base.c_str(), (unsigned)getuid());
    snprintf(sockPath, sizeof(sockPath), "%s/yuzidpi-%u.sock", base.c_str(), (unsigned)getuid());
    g_ipcSockPath = sockPath;

    g_lockFd = open(lockPath, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (g_lockFd < 0) return true; // fallback allow

    if (flock(g_lockFd, LOCK_EX | LOCK_NB) != 0) {
        close(g_lockFd);
        g_lockFd = -1;
        if (wantShowExisting) {
            int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
            if (s >= 0) {
                struct sockaddr_un addr{};
                addr.sun_family = AF_UNIX;
                snprintf(addr.sun_path, sizeof(addr.sun_path), "%.*s", (int)(sizeof(addr.sun_path) - 1), sockPath);
                if (connect(s, (struct sockaddr*)&addr, sizeof(addr)) == 0) {
                    const char* cmd = "SHOW\n";
                    ssize_t ign = write(s, cmd, strlen(cmd));
                    (void)ign;
                }
                close(s);
            }
        }
        return false;
    }

    unlink(sockPath);
    g_ipcListenFd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (g_ipcListenFd >= 0) {
        struct sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        snprintf(addr.sun_path, sizeof(addr.sun_path), "%.*s", (int)(sizeof(addr.sun_path) - 1), sockPath);
        if (bind(g_ipcListenFd, (struct sockaddr*)&addr, sizeof(addr)) != 0 ||
            listen(g_ipcListenFd, 8) != 0) {
            close(g_ipcListenFd);
            g_ipcListenFd = -1;
        }
    }
    return true;
}

static void ReleaseSingleInstance() {
    if (g_ipcListenFd >= 0) {
        close(g_ipcListenFd);
        g_ipcListenFd = -1;
    }
    if (!g_ipcSockPath.empty()) {
        unlink(g_ipcSockPath.c_str());
    }
    if (g_lockFd >= 0) {
        flock(g_lockFd, LOCK_UN);
        close(g_lockFd);
        g_lockFd = -1;
    }
}

static void PosixSignalHandler(int sig) {
    if (g_sigPipe[1] >= 0) {
        char b = (char)(sig & 0xFF);
        ssize_t ign = write(g_sigPipe[1], &b, 1);
        (void)ign;
    }
}

// ---------- Global App State ----------
static ZeroDpiEngine g_engine;
static std::string   g_iniPath;
static AppLangId     g_lang = LANG_ID_TR;
static bool          g_chkAutoConn = true;
static bool          g_chkSysStart = false;
static bool          g_chkMinStart = true;
static bool          g_chkUpdCheck = true;
static bool          g_chkUpdAuto  = true;
static bool          g_syncingUi   = false;
static bool          g_otaExiting  = false;
static guint         g_upToDateTimerId = 0;

struct VisibleRowInfo {
    int engineIndex;
    TunnelItemType type;
    std::string displayName;
    std::string pathOrDomain;
};
static std::vector<VisibleRowInfo> g_visibleRows;

// GTK Widgets
static GtkWidget* g_window = nullptr;
static GtkWidget* g_btnUpdate = nullptr;
static GtkWidget* g_btnLang = nullptr;
static GtkWidget* g_lblStatusPill = nullptr;

static GtkWidget* g_lblSecScope = nullptr;
static GtkWidget* g_btnScope[3] = { nullptr, nullptr, nullptr };
static GtkWidget* g_lblScopeTitle[3] = { nullptr, nullptr, nullptr };
static GtkWidget* g_lblScopeSub[3] = { nullptr, nullptr, nullptr };

static GtkWidget* g_lblSecStage = nullptr;
static GtkWidget* g_lblStageHint = nullptr;
static GtkWidget* g_btnStage[6] = { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };
static GtkWidget* g_lblStageSub[6] = { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };

static GtkWidget* g_lblTargetsTitle = nullptr;
static GtkWidget* g_lblTargetsBadge = nullptr;
static GtkWidget* g_boxListMode = nullptr;
static GtkWidget* g_boxFullMode = nullptr;
static GtkWidget* g_lblFullTitle = nullptr;
static GtkWidget* g_lblFullSub = nullptr;

static GtkWidget* g_entryDomain = nullptr;
static GtkWidget* g_btnAddDomain = nullptr;
static GtkWidget* g_stackList = nullptr;
static GtkWidget* g_listBox = nullptr;
static GtkWidget* g_lblEmptyTitle = nullptr;
static GtkWidget* g_lblEmptySub = nullptr;
static GtkWidget* g_btnAddApp = nullptr;
static GtkWidget* g_btnAddFolder = nullptr;
static GtkWidget* g_btnRemoveSel = nullptr;

static GtkWidget* g_swAutoConn = nullptr;
static GtkWidget* g_swSysStart = nullptr;
static GtkWidget* g_swMinStart = nullptr;
static GtkWidget* g_swUpdCheck = nullptr;
static GtkWidget* g_swUpdAuto  = nullptr;
static GtkWidget* g_lblAutoConn = nullptr;
static GtkWidget* g_lblSysStart = nullptr;
static GtkWidget* g_lblMinStart = nullptr;
static GtkWidget* g_lblUpdCheck = nullptr;
static GtkWidget* g_lblUpdAuto  = nullptr;
static GtkWidget* g_btnStartStop = nullptr;

static const UiStrings& L() { return g_locales[(int)g_lang]; }

static void SetCssClass(GtkWidget* w, const char* cls, bool enabled) {
    if (!w) return;
    GtkStyleContext* ctx = gtk_widget_get_style_context(w);
    if (enabled) gtk_style_context_add_class(ctx, cls);
    else gtk_style_context_remove_class(ctx, cls);
}

static void SaveCurrentSettings() {
    g_engine.SetUseSystemPac(true);
    g_engine.SaveConfig(g_iniPath, g_chkAutoConn, g_chkMinStart, g_chkUpdCheck, g_chkUpdAuto, L().code);
}

static void UpdateOtaBadgeUi() {
    if (!g_btnUpdate) return;
    OtaUiState st = (OtaUiState)g_ota.state.load();
    SetCssClass(g_btnUpdate, "upd-available", st == OTA_UI_AVAILABLE || st == OTA_UI_INSTALLING);
    SetCssClass(g_btnUpdate, "upd-ok", st == OTA_UI_UP_TO_DATE);

    char buf[96];
    if (st == OTA_UI_AVAILABLE) {
        std::string tag;
        {
            std::lock_guard<std::mutex> lk(g_ota.mtx);
            tag = g_ota.availableTag;
        }
        snprintf(buf, sizeof(buf), "↑ %s", tag.empty() ? "Update" : tag.c_str());
    } else if (st == OTA_UI_INSTALLING) {
        snprintf(buf, sizeof(buf), "%s", L().updInstalling);
    } else if (st == OTA_UI_UP_TO_DATE) {
        snprintf(buf, sizeof(buf), "%s", L().updUpToDate);
    } else if (st == OTA_UI_CHECKING) {
        snprintf(buf, sizeof(buf), "%s", L().updChecking);
    } else {
        snprintf(buf, sizeof(buf), "%s  ↻", YUZIDPI_VERSION_TAG);
    }
    gtk_button_set_label(GTK_BUTTON(g_btnUpdate), buf);
}

static void UpdateStatusUi() {
    bool running = g_engine.IsRunning();
    BypassStage st = g_engine.GetActiveStage();

    char pill[128];
    if (running) {
        snprintf(pill, sizeof(pill), L().statusActiveFmt, (int)st);
    } else {
        snprintf(pill, sizeof(pill), L().statusReadyFmt, ZeroDpiEngine::GetCurrentRamMb());
    }

    if (g_lblStatusPill) {
        gtk_label_set_text(GTK_LABEL(g_lblStatusPill), pill);
        SetCssClass(g_lblStatusPill, "status-active", running);
        SetCssClass(g_lblStatusPill, "status-ready", !running);
    }
    if (g_btnStartStop) {
        gtk_button_set_label(GTK_BUTTON(g_btnStartStop), running ? L().btnStop : L().btnStart);
        SetCssClass(g_btnStartStop, "btn-stop", running);
        SetCssClass(g_btnStartStop, "btn-start", !running);
    }

    int curScope = (int)g_engine.GetScopeMode();
    for (int i = 0; i < 3; ++i) SetCssClass(g_btnScope[i], "selected", i == curScope);

    int curStage = g_engine.GetSelectedMode();
    for (int i = 0; i < 6; ++i) SetCssClass(g_btnStage[i], "selected", (i + 1) == curStage);

    TrayHelper::UpdateLabels(L(), running);
}

static void RefreshTargetsListUi();

static void OnRowDeleteClicked(GtkButton* btn, gpointer) {
    int engIdx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "eng-idx"));
    g_engine.RemoveTunnelItem(engIdx);
    RefreshTargetsListUi();
    SaveCurrentSettings();
}

static void RefreshTargetsListUi() {
    if (!g_listBox) return;
    TunnelScopeMode scope = g_engine.GetScopeMode();

    GList* children = gtk_container_get_children(GTK_CONTAINER(g_listBox));
    for (GList* l = children; l != nullptr; l = l->next) {
        gtk_widget_destroy(GTK_WIDGET(l->data));
    }
    g_list_free(children);
    g_visibleRows.clear();

    bool isFull = (scope == SCOPE_FULL_SYSTEM);
    bool wantExcluded = (scope == SCOPE_ALL_EXCEPT_EXCLUDED);

    if (!isFull) {
        std::vector<TunnelTargetItem> items = g_engine.GetTunnelItems();
        for (int i = 0; i < (int)items.size(); ++i) {
            if (items[i].isExcluded != wantExcluded) continue;
            g_visibleRows.push_back(VisibleRowInfo{ i, items[i].type, items[i].displayName, items[i].pathOrDomain });
        }
    }

    char titleBuf[128];
    if (scope == SCOPE_ALL_EXCEPT_EXCLUDED) {
        snprintf(titleBuf, sizeof(titleBuf), L().targetsExcludedFmt, (int)g_visibleRows.size());
        gtk_label_set_text(GTK_LABEL(g_lblTargetsBadge), L().badgeExcluded);
        SetCssClass(g_lblTargetsBadge, "badge-mauve", false);
        SetCssClass(g_lblTargetsBadge, "badge-red", true);
        SetCssClass(g_lblTargetsBadge, "badge-green", false);
        gtk_button_set_label(GTK_BUTTON(g_btnAddDomain), L().btnAddExcl);
        gtk_entry_set_placeholder_text(GTK_ENTRY(g_entryDomain), L().cueExclDomain);
    } else if (scope == SCOPE_FULL_SYSTEM) {
        snprintf(titleBuf, sizeof(titleBuf), "%s", L().targetsFullTitle);
        gtk_label_set_text(GTK_LABEL(g_lblTargetsBadge), L().badgeFullActive);
        SetCssClass(g_lblTargetsBadge, "badge-mauve", false);
        SetCssClass(g_lblTargetsBadge, "badge-red", false);
        SetCssClass(g_lblTargetsBadge, "badge-green", true);
    } else {
        snprintf(titleBuf, sizeof(titleBuf), L().targetsTunneledFmt, (int)g_visibleRows.size());
        gtk_label_set_text(GTK_LABEL(g_lblTargetsBadge), L().badgeOnlyListed);
        SetCssClass(g_lblTargetsBadge, "badge-mauve", true);
        SetCssClass(g_lblTargetsBadge, "badge-red", false);
        SetCssClass(g_lblTargetsBadge, "badge-green", false);
        gtk_button_set_label(GTK_BUTTON(g_btnAddDomain), L().btnAddSite);
        gtk_entry_set_placeholder_text(GTK_ENTRY(g_entryDomain), L().cueAddDomain);
    }
    gtk_label_set_text(GTK_LABEL(g_lblTargetsTitle), titleBuf);

    gtk_widget_set_visible(g_boxListMode, !isFull);
    gtk_widget_set_visible(g_boxFullMode, isFull);

    if (isFull) return;

    if (g_visibleRows.empty()) {
        gtk_label_set_text(GTK_LABEL(g_lblEmptyTitle), wantExcluded ? L().emptyExcludedTitle : L().emptyTunneledTitle);
        gtk_label_set_text(GTK_LABEL(g_lblEmptySub), wantExcluded ? L().emptyExcludedSub : L().emptyTunneledSub);
        gtk_stack_set_visible_child_name(GTK_STACK(g_stackList), "empty");
        return;
    }

    for (const auto& item : g_visibleRows) {
        GtkWidget* row = gtk_list_box_row_new();
        gtk_style_context_add_class(gtk_widget_get_style_context(row), "target-row");
        g_object_set_data(G_OBJECT(row), "eng-idx", GINT_TO_POINTER(item.engineIndex));

        GtkWidget* hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_margin_start(hbox, 6);
        gtk_widget_set_margin_end(hbox, 4);
        gtk_widget_set_margin_top(hbox, 3);
        gtk_widget_set_margin_bottom(hbox, 3);

        const char* tagTxt = L().tagSite;
        const char* tagCls = "tag-site";
        if (item.type == ITEM_APP_EXE) { tagTxt = L().tagExe; tagCls = "tag-app"; }
        else if (item.type == ITEM_FOLDER) { tagTxt = L().tagFolder; tagCls = "tag-folder"; }

        GtkWidget* lblTag = gtk_label_new(tagTxt);
        gtk_widget_set_size_request(lblTag, 56, 20);
        gtk_style_context_add_class(gtk_widget_get_style_context(lblTag), "tag-pill");
        gtk_style_context_add_class(gtk_widget_get_style_context(lblTag), tagCls);

        GtkWidget* lblName = gtk_label_new(item.displayName.c_str());
        gtk_label_set_xalign(GTK_LABEL(lblName), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(lblName), PANGO_ELLIPSIZE_END);
        gtk_widget_set_size_request(lblName, 175, -1);
        gtk_style_context_add_class(gtk_widget_get_style_context(lblName), "row-name");

        GtkWidget* lblPath = gtk_label_new(item.pathOrDomain.c_str());
        gtk_label_set_xalign(GTK_LABEL(lblPath), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(lblPath), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_hexpand(lblPath, TRUE);
        gtk_style_context_add_class(gtk_widget_get_style_context(lblPath), "row-path");

        GtkWidget* btnDel = gtk_button_new_with_label("×");
        gtk_style_context_add_class(gtk_widget_get_style_context(btnDel), "row-del");
        g_object_set_data(G_OBJECT(btnDel), "eng-idx", GINT_TO_POINTER(item.engineIndex));
        g_signal_connect(btnDel, "clicked", G_CALLBACK(OnRowDeleteClicked), nullptr);

        gtk_box_pack_start(GTK_BOX(hbox), lblTag, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(hbox), lblName, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(hbox), lblPath, TRUE, TRUE, 0);
        gtk_box_pack_end(GTK_BOX(hbox), btnDel, FALSE, FALSE, 0);

        gtk_container_add(GTK_CONTAINER(row), hbox);
        gtk_container_add(GTK_CONTAINER(g_listBox), row);
    }

    gtk_widget_show_all(g_listBox);
    gtk_stack_set_visible_child_name(GTK_STACK(g_stackList), "list");
}

static void ApplyLanguageToUi() {
    char langBtn[24];
    snprintf(langBtn, sizeof(langBtn), "%s ▾", L().shortCode);
    gtk_button_set_label(GTK_BUTTON(g_btnLang), langBtn);

    gtk_label_set_text(GTK_LABEL(g_lblSecScope), L().secScope);
    const char* scTitles[3] = { L().scope0Title, L().scope1Title, L().scope2Title };
    const char* scSubs[3]   = { L().scope0Sub,   L().scope1Sub,   L().scope2Sub };
    for (int i = 0; i < 3; ++i) {
        gtk_label_set_text(GTK_LABEL(g_lblScopeTitle[i]), scTitles[i]);
        gtk_label_set_text(GTK_LABEL(g_lblScopeSub[i]),   scSubs[i]);
    }

    gtk_label_set_text(GTK_LABEL(g_lblSecStage), L().secStage);
    gtk_label_set_text(GTK_LABEL(g_lblStageHint), L().stageHint);
    for (int i = 0; i < 6; ++i) {
        gtk_label_set_text(GTK_LABEL(g_lblStageSub[i]), L().stageLabels[i]);
    }

    gtk_label_set_text(GTK_LABEL(g_lblFullTitle), L().fullSystemTitle);
    gtk_label_set_text(GTK_LABEL(g_lblFullSub),   L().fullSystemSub);

    gtk_button_set_label(GTK_BUTTON(g_btnAddApp),    L().btnAddExe);
    gtk_button_set_label(GTK_BUTTON(g_btnAddFolder), L().btnAddFolder);
    gtk_button_set_label(GTK_BUTTON(g_btnRemoveSel), L().btnRemoveSel);

    gtk_label_set_text(GTK_LABEL(g_lblAutoConn), L().chkAutoConn);
    gtk_label_set_text(GTK_LABEL(g_lblSysStart), L().chkWinStart);
    gtk_label_set_text(GTK_LABEL(g_lblMinStart), L().chkMinStart);
    gtk_label_set_text(GTK_LABEL(g_lblUpdCheck), L().chkUpdCheck);
    gtk_label_set_text(GTK_LABEL(g_lblUpdAuto),  L().chkUpdAuto);

    UpdateOtaBadgeUi();
    RefreshTargetsListUi();
    UpdateStatusUi();
}

// ---------- Cross-thread GLib Idle Dispatchers ----------
static gboolean IdleUpdateStatus(gpointer) {
    UpdateStatusUi();
    return G_SOURCE_REMOVE;
}

static void OnEngineStateCb(BypassStage, bool, int) {
    g_idle_add(IdleUpdateStatus, nullptr);
}

static gboolean TimerResetUpToDate(gpointer) {
    g_upToDateTimerId = 0;
    if (g_ota.state.load() == OTA_UI_UP_TO_DATE) {
        g_ota.state.store(OTA_UI_IDLE);
        UpdateOtaBadgeUi();
    }
    return G_SOURCE_REMOVE;
}

static gboolean IdleOtaStatus(gpointer data) {
    OtaUiState st = (OtaUiState)GPOINTER_TO_INT(data);
    if (st == OTA_UI_UP_TO_DATE) {
        if (g_upToDateTimerId) g_source_remove(g_upToDateTimerId);
        g_upToDateTimerId = g_timeout_add(3500, TimerResetUpToDate, nullptr);
    }
    UpdateOtaBadgeUi();
    return G_SOURCE_REMOVE;
}

static void OnOtaStatusCb(OtaUiState st) {
    g_idle_add(IdleOtaStatus, GINT_TO_POINTER((int)st));
}

static gboolean IdleOtaRestart(gpointer) {
    bool wasHidden = (g_window && !gtk_widget_get_visible(g_window));
    std::string exePath = ZeroDpiEngine::GetSelfExePath();

    g_otaExiting = true;
    g_engine.SetCallbacks(nullptr, nullptr);
    if (g_engine.IsRunning()) g_engine.Stop();
    TrayHelper::Destroy();
    ReleaseSingleInstance();

    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        if (wasHidden) execl(exePath.c_str(), exePath.c_str(), "--minimized", (char*)nullptr);
        else execl(exePath.c_str(), exePath.c_str(), (char*)nullptr);
        _exit(127);
    }
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

static void OnOtaRestartCb() {
    g_idle_add(IdleOtaRestart, nullptr);
}

// ---------- UI Event Handlers ----------
static void PresentMainWindow() {
    if (!g_window) return;
    gtk_widget_show(g_window);
    gtk_window_deiconify(GTK_WINDOW(g_window));
    gtk_window_present(GTK_WINDOW(g_window));
}

static void ToggleStartStop() {
    SaveCurrentSettings();
    if (g_engine.IsRunning()) {
        g_engine.Stop();
    } else {
        g_engine.Start(3131, 1080, true);
    }
    UpdateStatusUi();
}

static void CleanQuitApp() {
    g_engine.SetCallbacks(nullptr, nullptr);
    if (!g_otaExiting) {
        if (g_engine.IsRunning()) g_engine.Stop();
        else if (g_engine.OwnsSystemProxy()) g_engine.EnableSystemSmartPac(false);
    }
    TrayHelper::Destroy();
    ReleaseSingleInstance();
    gtk_main_quit();
}

static void OnTrayOpen(GtkMenuItem*, gpointer)   { PresentMainWindow(); }
static void OnTrayToggle(GtkMenuItem*, gpointer) { ToggleStartStop(); }
static void OnTrayExit(GtkMenuItem*, gpointer)   { CleanQuitApp(); }

static gboolean OnWindowDeleteEvent(GtkWidget* w, GdkEvent*, gpointer) {
    if (g_engine.IsRunning() && TrayHelper::IsActive()) {
        gtk_widget_hide(w);
        return TRUE;
    }
    CleanQuitApp();
    return TRUE;
}

static void OnScopeClicked(GtkButton*, gpointer data) {
    int idx = GPOINTER_TO_INT(data);
    g_engine.SetScopeMode((TunnelScopeMode)idx);
    SaveCurrentSettings();
    RefreshTargetsListUi();
    UpdateStatusUi();
}

static void OnStageClicked(GtkButton*, gpointer data) {
    int st = GPOINTER_TO_INT(data);
    g_engine.SetSelectedMode(st);
    SaveCurrentSettings();
    UpdateStatusUi();
}

static void OnAddDomainActivated(GtkWidget*, gpointer) {
    const char* txt = gtk_entry_get_text(GTK_ENTRY(g_entryDomain));
    if (txt && strlen(txt) > 2) {
        bool isExcl = (g_engine.GetScopeMode() == SCOPE_ALL_EXCEPT_EXCLUDED);
        g_engine.AddTunnelItem(ITEM_DOMAIN, txt, isExcl);
        gtk_entry_set_text(GTK_ENTRY(g_entryDomain), "");
        RefreshTargetsListUi();
        SaveCurrentSettings();
    }
}

static void OnAddAppClicked(GtkButton*, gpointer) {
    bool isExcl = (g_engine.GetScopeMode() == SCOPE_ALL_EXCEPT_EXCLUDED);
    GtkWidget* dlg = gtk_file_chooser_dialog_new(
        isExcl ? L().dlgPickExeExcl : L().dlgPickExeTunnel,
        GTK_WINDOW(g_window), GTK_FILE_CHOOSER_ACTION_OPEN,
        "_Cancel", GTK_RESPONSE_CANCEL, "_Open", GTK_RESPONSE_ACCEPT, nullptr);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        char* fn = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (fn && fn[0]) {
            g_engine.AddTunnelItem(ITEM_APP_EXE, fn, isExcl);
            RefreshTargetsListUi();
            SaveCurrentSettings();
        }
        g_free(fn);
    }
    gtk_widget_destroy(dlg);
}

static void OnAddFolderClicked(GtkButton*, gpointer) {
    bool isExcl = (g_engine.GetScopeMode() == SCOPE_ALL_EXCEPT_EXCLUDED);
    GtkWidget* dlg = gtk_file_chooser_dialog_new(
        isExcl ? L().dlgPickFolderExcl : L().dlgPickFolderTunnel,
        GTK_WINDOW(g_window), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
        "_Cancel", GTK_RESPONSE_CANCEL, "_Select", GTK_RESPONSE_ACCEPT, nullptr);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        char* fn = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (fn && fn[0]) {
            g_engine.AddTunnelItem(ITEM_FOLDER, fn, isExcl);
            RefreshTargetsListUi();
            SaveCurrentSettings();
        }
        g_free(fn);
    }
    gtk_widget_destroy(dlg);
}

static void OnRemoveSelectedClicked(GtkButton*, gpointer) {
    GtkListBoxRow* row = gtk_list_box_get_selected_row(GTK_LIST_BOX(g_listBox));
    if (!row) return;
    int engIdx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "eng-idx"));
    g_engine.RemoveTunnelItem(engIdx);
    RefreshTargetsListUi();
    SaveCurrentSettings();
}

static gboolean OnKeyPressEvent(GtkWidget*, GdkEventKey* ev, gpointer) {
    if (ev->keyval == GDK_KEY_Delete && !gtk_widget_has_focus(g_entryDomain)) {
        OnRemoveSelectedClicked(nullptr, nullptr);
        return TRUE;
    }
    return FALSE;
}

static void OnLangItemActivate(GtkMenuItem*, gpointer data) {
    g_lang = (AppLangId)GPOINTER_TO_INT(data);
    SaveCurrentSettings();
    ApplyLanguageToUi();
}

static void OnLangButtonClicked(GtkButton* btn, gpointer) {
    GtkWidget* menu = gtk_menu_new();
    for (int i = 0; i < LANG_ID_COUNT; ++i) {
        GtkWidget* item = gtk_check_menu_item_new_with_label(g_locales[i].menuLabel);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item), i == (int)g_lang);
        g_signal_connect(item, "activate", G_CALLBACK(OnLangItemActivate), GINT_TO_POINTER(i));
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(btn), GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, nullptr);
}

static void OnUpdateButtonClicked(GtkButton*, gpointer) {
    OtaUiState st = (OtaUiState)g_ota.state.load();
    if (st == OTA_UI_AVAILABLE) {
        if (!IsSelfBinaryWritableLinux()) {
            gtk_show_uri_on_window(GTK_WINDOW(g_window),
                                   "https://github.com/HolyZephyros/YuziDPI/releases/latest",
                                   GDK_CURRENT_TIME, nullptr);
            return;
        }
        StartOtaJobLinux(true, true, true);
    } else if (!g_ota.busy.load()) {
        StartOtaJobLinux(g_chkUpdCheck && g_chkUpdAuto, true, false);
    }
}

static gboolean OnSwitchStateSet(GtkSwitch*, gboolean state, gpointer data) {
    if (g_syncingUi) return FALSE;
    int id = GPOINTER_TO_INT(data);
    bool val = (state != FALSE);
    if (id == 1) {
        g_chkAutoConn = val;
    } else if (id == 2) {
        g_chkSysStart = val;
        ZeroDpiEngine::SetLinuxAutostart(g_chkSysStart, g_chkMinStart);
    } else if (id == 3) {
        g_chkMinStart = val;
        if (g_chkSysStart) ZeroDpiEngine::SetLinuxAutostart(true, g_chkMinStart);
    } else if (id == 4) {
        g_chkUpdCheck = val;
        gtk_widget_set_sensitive(g_swUpdAuto, g_chkUpdCheck ? TRUE : FALSE);
        SetCssClass(g_lblUpdAuto, "muted-text", !g_chkUpdCheck);
    } else if (id == 5) {
        g_chkUpdAuto = val;
    }
    SaveCurrentSettings();
    return FALSE;
}

static gboolean OnIpcSocketReadable(GIOChannel*, GIOCondition, gpointer) {
    while (true) {
        int cfd = accept4(g_ipcListenFd, nullptr, nullptr, SOCK_CLOEXEC);
        if (cfd < 0) break;
        char buf[64] = {0};
        ssize_t n = read(cfd, buf, sizeof(buf) - 1);
        close(cfd);
        if (n > 0 && strncmp(buf, "SHOW", 4) == 0) {
            PresentMainWindow();
        }
    }
    return TRUE;
}

static gboolean OnSignalPipeReadable(GIOChannel*, GIOCondition, gpointer) {
    char buf[16];
    ssize_t ign = read(g_sigPipe[0], buf, sizeof(buf));
    (void)ign;
    CleanQuitApp();
    return FALSE;
}

static gboolean TimerStartupHealthCheck(gpointer) {
    CleanupOldOtaFilesLinux();
    if (g_engine.IsRunning() && !g_engine.IsCurrentSystemProxyMatching()) {
        g_engine.EnableSystemSmartPac(true);
    }
    UpdateStatusUi();
    return G_SOURCE_REMOVE;
}

// ---------- Catppuccin Mocha Flat CSS (Zero Gradients, 1px Borders, Embedded Inter) ----------
static const char* YUZI_CSS_BODY = R"CSS(
* {
    font-size: 13px;
    background-image: none;
    box-shadow: none;
    text-shadow: none;
    -gtk-icon-shadow: none;
}

window, .main-window {
    background-color: #181825;
    color: #CDD6F4;
}

.app-title {
    font-size: 20px;
    font-weight: 600;
    color: #CDD6F4;
}

.card {
    background-color: #1E1E2E;
    border: 1px solid #313244;
    border-radius: 8px;
    padding: 12px 14px;
}

.sec-label {
    font-size: 11px;
    font-weight: 600;
    color: #6C7086;
    letter-spacing: 0.4px;
}

.hint-label {
    font-size: 11px;
    color: #6C7086;
}

.card2-title {
    font-size: 11px;
    font-weight: 600;
    color: #A6ADC8;
}

button.top-pill {
    background-color: #1E1E2E;
    border: 1px solid #313244;
    border-radius: 5px;
    color: #A6ADC8;
    font-size: 11px;
    font-weight: 600;
    padding: 2px 10px;
    min-height: 22px;
}
button.top-pill:hover {
    background-color: #262638;
    border-color: #45475A;
}
button.top-pill.upd-available {
    background-color: #2B2540;
    border-color: #CBA6F7;
    color: #CBA6F7;
}
button.top-pill.upd-ok {
    background-color: #182622;
    border-color: #2E4E42;
    color: #A6E3A1;
}

.status-pill {
    border-radius: 5px;
    font-size: 11px;
    padding: 3px 12px;
    min-height: 20px;
}
.status-active {
    background-color: #182622;
    border: 1px solid #2E4E42;
    color: #A6E3A1;
    font-weight: 600;
}
.status-ready {
    background-color: #1E1E2E;
    border: 1px solid #313244;
    color: #6C7086;
}

button.scope-btn {
    background-color: #242436;
    border: 1px solid #313244;
    border-radius: 6px;
    padding: 7px 11px;
}
button.scope-btn:hover {
    background-color: #2A2A40;
    border-color: #45475A;
}
button.scope-btn.selected {
    background-color: #2B2540;
    border-color: #CBA6F7;
}
.scope-title {
    font-size: 13px;
    font-weight: 600;
    color: #CDD6F4;
}
button.scope-btn.selected .scope-title {
    color: #CBA6F7;
}
.scope-sub {
    font-size: 11px;
    color: #6C7086;
}
button.scope-btn.selected .scope-sub {
    color: #A6ADC8;
}

button.stage-btn {
    background-color: #242436;
    border: 1px solid #313244;
    border-radius: 6px;
    padding: 6px 4px;
    min-height: 44px;
}
button.stage-btn:hover {
    background-color: #2A2A40;
    border-color: #45475A;
}
button.stage-btn.selected {
    background-color: #2B2540;
    border-color: #CBA6F7;
}
.stage-num {
    font-size: 19px;
    font-weight: 600;
    color: #CDD6F4;
}
button.stage-btn.selected .stage-num {
    color: #CBA6F7;
}
.stage-sub {
    font-size: 11px;
    color: #6C7086;
}
button.stage-btn.selected .stage-sub {
    color: #A6ADC8;
    font-weight: 600;
}

.badge-pill {
    border-radius: 4px;
    font-size: 11px;
    padding: 2px 10px;
}
.badge-mauve {
    background-color: #2B2540;
    border: 1px solid #45475A;
    color: #CBA6F7;
}
.badge-red {
    background-color: #36212E;
    border: 1px solid #583042;
    color: #F38BA8;
}
.badge-green {
    background-color: #182622;
    border: 1px solid #2E4E42;
    color: #A6E3A1;
}

entry.domain-entry {
    background-color: #11111B;
    border: 1px solid #313244;
    border-radius: 6px;
    color: #CDD6F4;
    caret-color: #CBA6F7;
    padding: 6px 12px;
    min-height: 28px;
}
entry.domain-entry:focus {
    border-color: #CBA6F7;
}
entry.domain-entry placeholder {
    color: #6C7086;
}

button.btn-mauve {
    background-color: #2B2540;
    border: 1px solid #CBA6F7;
    border-radius: 6px;
    color: #CBA6F7;
    font-weight: 600;
    padding: 6px 14px;
}
button.btn-mauve:hover {
    background-color: #352D50;
}

button.btn-neutral {
    background-color: #242436;
    border: 1px solid #313244;
    border-radius: 6px;
    color: #CDD6F4;
    padding: 6px 10px;
    min-height: 24px;
}
button.btn-neutral:hover {
    background-color: #2C2C42;
    border-color: #45475A;
}

button.btn-danger {
    background-color: #36212E;
    border: 1px solid #313244;
    border-radius: 6px;
    color: #F38BA8;
    padding: 6px 10px;
    min-height: 24px;
}
button.btn-danger:hover {
    border-color: #F38BA8;
}

.list-well {
    background-color: #11111B;
    border: 1px solid #313244;
    border-radius: 6px;
    padding: 4px;
}

list, list row {
    background-color: transparent;
    color: #CDD6F4;
}
list row.target-row {
    border-radius: 5px;
    border: 1px solid transparent;
    margin: 1px 2px;
    padding: 1px 2px;
}
list row.target-row:hover {
    background-color: #1A1A28;
    border-color: #262736;
}
list row.target-row:selected {
    background-color: #242436;
    border-color: #45475A;
}

.tag-pill {
    border-radius: 4px;
    font-size: 11px;
    padding: 1px 6px;
}
.tag-site {
    background-color: #192030;
    border: 1px solid #2A3854;
    color: #89B4FA;
}
.tag-app {
    background-color: #182622;
    border: 1px solid #2A443A;
    color: #A6E3A1;
}
.tag-folder {
    background-color: #281F1D;
    border: 1px solid #48342C;
    color: #FAB387;
}

.row-name {
    color: #CDD6F4;
    font-weight: 500;
}
.row-path {
    color: #6C7086;
    font-size: 11px;
}

button.row-del {
    background-color: transparent;
    border: 1px solid transparent;
    border-radius: 4px;
    color: #6C7086;
    padding: 0 6px;
    min-width: 22px;
    min-height: 22px;
}
button.row-del:hover {
    background-color: #36212E;
    border-color: #F38BA8;
    color: #F38BA8;
}

.empty-title {
    font-size: 14px;
    font-weight: 600;
    color: #A6ADC8;
}
.empty-sub {
    font-size: 12px;
    color: #6C7086;
}

scrollbar {
    background-color: transparent;
    border: none;
}
scrollbar slider {
    min-width: 5px;
    min-height: 26px;
    border-radius: 4px;
    background-color: #45475A;
    margin: 2px;
}
scrollbar slider:hover {
    background-color: #6C7086;
}
scrollbar slider:active {
    background-color: #CBA6F7;
}

switch {
    background-color: #11111B;
    border: 1px solid #313244;
    border-radius: 12px;
    min-width: 36px;
    min-height: 18px;
    color: transparent;
}
switch:checked {
    background-color: #2B2540;
    border-color: #CBA6F7;
}
switch slider {
    background-color: #6C7086;
    border-radius: 50%;
    min-width: 12px;
    min-height: 12px;
    margin: 2px;
}
switch:checked slider {
    background-color: #CBA6F7;
}
switch:disabled {
    opacity: 0.45;
}

.sw-label {
    font-size: 12px;
    color: #CDD6F4;
}
.muted-text {
    color: #6C7086;
}

separator.card-div {
    background-color: #313244;
    min-height: 1px;
}

button.btn-start {
    background-color: #2B2540;
    border: 1px solid #CBA6F7;
    border-radius: 6px;
    color: #CBA6F7;
    font-size: 14px;
    font-weight: 600;
    min-width: 136px;
    min-height: 46px;
}
button.btn-start:hover {
    background-color: #352D50;
}
button.btn-stop {
    background-color: #36212E;
    border: 1px solid #F38BA8;
    border-radius: 6px;
    color: #F38BA8;
    font-size: 14px;
    font-weight: 600;
    min-width: 136px;
    min-height: 46px;
}
button.btn-stop:hover {
    background-color: #442838;
}

menu {
    background-color: #1E1E2E;
    border: 1px solid #313244;
    color: #CDD6F4;
    padding: 4px 0;
}
menuitem:hover {
    background-color: #2B2540;
    color: #CBA6F7;
}
)CSS";

static GtkWidget* BuildSwitchItem(GtkWidget** outSw, GtkWidget** outLbl, const char* txt, int id) {
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    *outSw = gtk_switch_new();
    gtk_widget_set_valign(*outSw, GTK_ALIGN_CENTER);
    g_signal_connect(*outSw, "state-set", G_CALLBACK(OnSwitchStateSet), GINT_TO_POINTER(id));

    *outLbl = gtk_label_new(txt);
    gtk_label_set_xalign(GTK_LABEL(*outLbl), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(*outLbl), "sw-label");

    gtk_box_pack_start(GTK_BOX(box), *outSw, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), *outLbl, FALSE, FALSE, 0);
    return box;
}

static void BuildMainWindow(bool hasInter, GdkPixbuf* iconPix) {
    GtkSettings* settings = gtk_settings_get_default();
    if (settings) {
        g_object_set(settings, "gtk-application-prefer-dark-theme", TRUE, nullptr);
    }

    std::string fullCss = std::string("* { font-family: \"") +
        (hasInter ? "Inter" : "Sans") +
        "\", \"Inter\", \"Cantarell\", \"Noto Sans\", sans-serif; }\n" +
        YUZI_CSS_BODY;
    GtkCssProvider* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, fullCss.c_str(), (gssize)fullCss.size(), nullptr);
    gtk_style_context_add_provider_for_screen(
        gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);

    g_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(g_window), "YuziDPI");
    gtk_window_set_default_size(GTK_WINDOW(g_window), 640, 760);
    gtk_window_set_position(GTK_WINDOW(g_window), GTK_WIN_POS_CENTER);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_window), "main-window");
    if (iconPix) gtk_window_set_icon(GTK_WINDOW(g_window), iconPix);

    g_signal_connect(g_window, "delete-event", G_CALLBACK(OnWindowDeleteEvent), nullptr);
    g_signal_connect(g_window, "key-press-event", G_CALLBACK(OnKeyPressEvent), nullptr);

    GtkWidget* root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(root, 18);
    gtk_widget_set_margin_end(root, 18);
    gtk_widget_set_margin_top(root, 12);
    gtk_widget_set_margin_bottom(root, 14);
    gtk_container_add(GTK_CONTAINER(g_window), root);

    // ----- Header Bar -----
    GtkWidget* header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* lblTitle = gtk_label_new("YuziDPI");
    gtk_style_context_add_class(gtk_widget_get_style_context(lblTitle), "app-title");

    g_btnUpdate = gtk_button_new_with_label(YUZIDPI_VERSION_TAG "  ↻");
    gtk_style_context_add_class(gtk_widget_get_style_context(g_btnUpdate), "top-pill");
    gtk_widget_set_valign(g_btnUpdate, GTK_ALIGN_CENTER);
    g_signal_connect(g_btnUpdate, "clicked", G_CALLBACK(OnUpdateButtonClicked), nullptr);

    GtkWidget* spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);

    g_btnLang = gtk_button_new_with_label("TR ▾");
    gtk_style_context_add_class(gtk_widget_get_style_context(g_btnLang), "top-pill");
    gtk_widget_set_valign(g_btnLang, GTK_ALIGN_CENTER);
    g_signal_connect(g_btnLang, "clicked", G_CALLBACK(OnLangButtonClicked), nullptr);

    g_lblStatusPill = gtk_label_new("○  Hazır");
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblStatusPill), "status-pill");
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblStatusPill), "status-ready");
    gtk_widget_set_valign(g_lblStatusPill, GTK_ALIGN_CENTER);

    gtk_box_pack_start(GTK_BOX(header), lblTitle, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), g_btnUpdate, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(header), spacer, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(header), g_btnLang, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), g_lblStatusPill, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), header, FALSE, FALSE, 0);

    // ----- CARD 1: Scope & DPI Stage -----
    GtkWidget* card1 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_style_context_add_class(gtk_widget_get_style_context(card1), "card");

    g_lblSecScope = gtk_label_new(L().secScope);
    gtk_label_set_xalign(GTK_LABEL(g_lblSecScope), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblSecScope), "sec-label");
    gtk_box_pack_start(GTK_BOX(card1), g_lblSecScope, FALSE, FALSE, 0);

    GtkWidget* scopeGrid = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
    gtk_box_set_homogeneous(GTK_BOX(scopeGrid), TRUE);
    for (int i = 0; i < 3; ++i) {
        g_btnScope[i] = gtk_button_new();
        gtk_style_context_add_class(gtk_widget_get_style_context(g_btnScope[i]), "scope-btn");
        GtkWidget* vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        g_lblScopeTitle[i] = gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(g_lblScopeTitle[i]), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(g_lblScopeTitle[i]), PANGO_ELLIPSIZE_END);
        gtk_style_context_add_class(gtk_widget_get_style_context(g_lblScopeTitle[i]), "scope-title");
        g_lblScopeSub[i] = gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(g_lblScopeSub[i]), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(g_lblScopeSub[i]), PANGO_ELLIPSIZE_END);
        gtk_style_context_add_class(gtk_widget_get_style_context(g_lblScopeSub[i]), "scope-sub");
        gtk_box_pack_start(GTK_BOX(vb), g_lblScopeTitle[i], FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), g_lblScopeSub[i], FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(g_btnScope[i]), vb);
        g_signal_connect(g_btnScope[i], "clicked", G_CALLBACK(OnScopeClicked), GINT_TO_POINTER(i));
        gtk_box_pack_start(GTK_BOX(scopeGrid), g_btnScope[i], TRUE, TRUE, 0);
    }
    gtk_box_pack_start(GTK_BOX(card1), scopeGrid, FALSE, FALSE, 0);

    GtkWidget* stageHdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(stageHdr, 4);
    g_lblSecStage = gtk_label_new(L().secStage);
    gtk_label_set_xalign(GTK_LABEL(g_lblSecStage), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblSecStage), "sec-label");
    g_lblStageHint = gtk_label_new(L().stageHint);
    gtk_label_set_xalign(GTK_LABEL(g_lblStageHint), 1.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblStageHint), "hint-label");
    gtk_box_pack_start(GTK_BOX(stageHdr), g_lblSecStage, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(stageHdr), g_lblStageHint, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card1), stageHdr, FALSE, FALSE, 0);

    GtkWidget* stageGrid = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    gtk_box_set_homogeneous(GTK_BOX(stageGrid), TRUE);
    for (int i = 0; i < 6; ++i) {
        g_btnStage[i] = gtk_button_new();
        gtk_style_context_add_class(gtk_widget_get_style_context(g_btnStage[i]), "stage-btn");
        GtkWidget* vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        char num[8];
        snprintf(num, sizeof(num), "%d", i + 1);
        GtkWidget* lblN = gtk_label_new(num);
        gtk_style_context_add_class(gtk_widget_get_style_context(lblN), "stage-num");
        g_lblStageSub[i] = gtk_label_new("");
        gtk_label_set_ellipsize(GTK_LABEL(g_lblStageSub[i]), PANGO_ELLIPSIZE_END);
        gtk_style_context_add_class(gtk_widget_get_style_context(g_lblStageSub[i]), "stage-sub");
        gtk_box_pack_start(GTK_BOX(vb), lblN, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), g_lblStageSub[i], FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(g_btnStage[i]), vb);
        g_signal_connect(g_btnStage[i], "clicked", G_CALLBACK(OnStageClicked), GINT_TO_POINTER(i + 1));
        gtk_box_pack_start(GTK_BOX(stageGrid), g_btnStage[i], TRUE, TRUE, 0);
    }
    gtk_box_pack_start(GTK_BOX(card1), stageGrid, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), card1, FALSE, FALSE, 0);

    // ----- CARD 2: Targets Panel -----
    GtkWidget* card2 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_style_context_add_class(gtk_widget_get_style_context(card2), "card");
    gtk_widget_set_vexpand(card2, TRUE);

    GtkWidget* c2Hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g_lblTargetsTitle = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(g_lblTargetsTitle), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblTargetsTitle), "card2-title");
    g_lblTargetsBadge = gtk_label_new("");
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblTargetsBadge), "badge-pill");
    gtk_box_pack_start(GTK_BOX(c2Hdr), g_lblTargetsTitle, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(c2Hdr), g_lblTargetsBadge, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card2), c2Hdr, FALSE, FALSE, 0);

    // Mode A: List + Controls
    g_boxListMode = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_vexpand(g_boxListMode, TRUE);

    GtkWidget* inputRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g_entryDomain = gtk_entry_new();
    gtk_style_context_add_class(gtk_widget_get_style_context(g_entryDomain), "domain-entry");
    gtk_widget_set_hexpand(g_entryDomain, TRUE);
    g_signal_connect(g_entryDomain, "activate", G_CALLBACK(OnAddDomainActivated), nullptr);

    g_btnAddDomain = gtk_button_new_with_label(L().btnAddSite);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_btnAddDomain), "btn-mauve");
    gtk_widget_set_size_request(g_btnAddDomain, 118, -1);
    g_signal_connect(g_btnAddDomain, "clicked", G_CALLBACK(OnAddDomainActivated), nullptr);

    gtk_box_pack_start(GTK_BOX(inputRow), g_entryDomain, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(inputRow), g_btnAddDomain, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(g_boxListMode), inputRow, FALSE, FALSE, 0);

    GtkWidget* wellBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(wellBox), "list-well");
    gtk_widget_set_vexpand(wellBox, TRUE);

    g_stackList = gtk_stack_new();
    gtk_widget_set_vexpand(g_stackList, TRUE);

    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    g_listBox = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(g_listBox), GTK_SELECTION_SINGLE);
    gtk_container_add(GTK_CONTAINER(scroll), g_listBox);
    gtk_stack_add_named(GTK_STACK(g_stackList), scroll, "list");

    GtkWidget* emptyBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_valign(emptyBox, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(emptyBox, GTK_ALIGN_CENTER);
    g_lblEmptyTitle = gtk_label_new("");
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblEmptyTitle), "empty-title");
    g_lblEmptySub = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(g_lblEmptySub), TRUE);
    gtk_label_set_justify(GTK_LABEL(g_lblEmptySub), GTK_JUSTIFY_CENTER);
    gtk_label_set_max_width_chars(GTK_LABEL(g_lblEmptySub), 56);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblEmptySub), "empty-sub");
    gtk_box_pack_start(GTK_BOX(emptyBox), g_lblEmptyTitle, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(emptyBox), g_lblEmptySub, FALSE, FALSE, 0);
    gtk_stack_add_named(GTK_STACK(g_stackList), emptyBox, "empty");

    gtk_box_pack_start(GTK_BOX(wellBox), g_stackList, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(g_boxListMode), wellBox, TRUE, TRUE, 0);

    GtkWidget* actionRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
    gtk_box_set_homogeneous(GTK_BOX(actionRow), TRUE);
    g_btnAddApp = gtk_button_new_with_label(L().btnAddExe);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_btnAddApp), "btn-neutral");
    g_signal_connect(g_btnAddApp, "clicked", G_CALLBACK(OnAddAppClicked), nullptr);

    g_btnAddFolder = gtk_button_new_with_label(L().btnAddFolder);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_btnAddFolder), "btn-neutral");
    g_signal_connect(g_btnAddFolder, "clicked", G_CALLBACK(OnAddFolderClicked), nullptr);

    g_btnRemoveSel = gtk_button_new_with_label(L().btnRemoveSel);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_btnRemoveSel), "btn-danger");
    g_signal_connect(g_btnRemoveSel, "clicked", G_CALLBACK(OnRemoveSelectedClicked), nullptr);

    gtk_box_pack_start(GTK_BOX(actionRow), g_btnAddApp, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(actionRow), g_btnAddFolder, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(actionRow), g_btnRemoveSel, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(g_boxListMode), actionRow, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(card2), g_boxListMode, TRUE, TRUE, 0);

    // Mode B: Full System Info Well
    g_boxFullMode = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_boxFullMode), "list-well");
    gtk_widget_set_vexpand(g_boxFullMode, TRUE);
    GtkWidget* fullCenter = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_valign(fullCenter, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(fullCenter, GTK_ALIGN_CENTER);
    gtk_widget_set_vexpand(fullCenter, TRUE);
    g_lblFullTitle = gtk_label_new(L().fullSystemTitle);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblFullTitle), "empty-title");
    g_lblFullSub = gtk_label_new(L().fullSystemSub);
    gtk_label_set_line_wrap(GTK_LABEL(g_lblFullSub), TRUE);
    gtk_label_set_justify(GTK_LABEL(g_lblFullSub), GTK_JUSTIFY_CENTER);
    gtk_label_set_max_width_chars(GTK_LABEL(g_lblFullSub), 56);
    gtk_style_context_add_class(gtk_widget_get_style_context(g_lblFullSub), "empty-sub");
    gtk_box_pack_start(GTK_BOX(fullCenter), g_lblFullTitle, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(fullCenter), g_lblFullSub, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(g_boxFullMode), fullCenter, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(card2), g_boxFullMode, TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(root), card2, TRUE, TRUE, 0);

    // ----- CARD 3: Bottom Switches & Start/Stop -----
    GtkWidget* card3 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_style_context_add_class(gtk_widget_get_style_context(card3), "card");

    GtkWidget* leftSwitches = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_hexpand(leftSwitches, TRUE);

    GtkWidget* row1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_box_pack_start(GTK_BOX(row1), BuildSwitchItem(&g_swAutoConn, &g_lblAutoConn, L().chkAutoConn, 1), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row1), BuildSwitchItem(&g_swSysStart, &g_lblSysStart, L().chkWinStart, 2), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row1), BuildSwitchItem(&g_swMinStart, &g_lblMinStart, L().chkMinStart, 3), FALSE, FALSE, 0);

    GtkWidget* div = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_style_context_add_class(gtk_widget_get_style_context(div), "card-div");

    GtkWidget* row2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_box_pack_start(GTK_BOX(row2), BuildSwitchItem(&g_swUpdCheck, &g_lblUpdCheck, L().chkUpdCheck, 4), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row2), BuildSwitchItem(&g_swUpdAuto,  &g_lblUpdAuto,  L().chkUpdAuto,  5), FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(leftSwitches), row1, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(leftSwitches), div, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(leftSwitches), row2, FALSE, FALSE, 0);

    g_btnStartStop = gtk_button_new_with_label(L().btnStart);
    gtk_widget_set_valign(g_btnStartStop, GTK_ALIGN_CENTER);
    g_signal_connect(g_btnStartStop, "clicked", G_CALLBACK(+[](GtkButton*, gpointer) { ToggleStartStop(); }), nullptr);

    gtk_box_pack_start(GTK_BOX(card3), leftSwitches, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(card3), g_btnStartStop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), card3, FALSE, FALSE, 0);

    g_syncingUi = true;
    gtk_switch_set_active(GTK_SWITCH(g_swAutoConn), g_chkAutoConn ? TRUE : FALSE);
    gtk_switch_set_active(GTK_SWITCH(g_swSysStart), g_chkSysStart ? TRUE : FALSE);
    gtk_switch_set_active(GTK_SWITCH(g_swMinStart), g_chkMinStart ? TRUE : FALSE);
    gtk_switch_set_active(GTK_SWITCH(g_swUpdCheck), g_chkUpdCheck ? TRUE : FALSE);
    gtk_switch_set_active(GTK_SWITCH(g_swUpdAuto),  g_chkUpdAuto  ? TRUE : FALSE);
    gtk_widget_set_sensitive(g_swUpdAuto, g_chkUpdCheck ? TRUE : FALSE);
    SetCssClass(g_lblUpdAuto, "muted-text", !g_chkUpdCheck);
    g_syncingUi = false;

    ApplyLanguageToUi();
    gtk_widget_show_all(g_window);
    RefreshTargetsListUi();
}

// ---------- Headless CLI Modes (zero X11/Wayland needed) ----------
static std::atomic<bool> g_headlessStop{false};
static void HeadlessSigHandler(int) { g_headlessStop.store(true); }

static void PrintHelp(const char* argv0) {
    printf("YuziDPI %s (Native Linux Edition)\n"
           "Usage: %s [options]\n\n"
           "Options:\n"
           "  --headless            Run in CLI/daemon mode without GTK GUI\n"
           "  --minimized           Start minimized to system tray\n"
           "  --stage <1-6>         Set DPI optimization stage (default: 2)\n"
           "  --scope <0-2>         0=Listed Only, 1=All Except Listed, 2=Full System\n"
           "  --port <port>         HTTP/PAC listen port (default: 3131)\n"
           "  --socks-port <port>   SOCKS5 listen port (default: 1080)\n"
           "  --no-sys-proxy        Do not modify GNOME/KDE system proxy settings\n"
           "  --verify-test         Run non-destructive live TLS probe and exit\n"
           "  --self-test-proxy     Run temporary local proxy on 3199/1099 for 6s and exit\n"
           "  -h, --help            Show this help message\n",
           YUZIDPI_VERSION_TAG, argv0);
}

int main(int argc, char** argv) {
    bool isVerifyTest = false;
    bool isSelfTestProxy = false;
    bool isHeadless = false;
    bool startMinimized = false;
    bool noSysProxy = false;
    int cliStage = -1;
    int cliScope = -1;
    uint16_t httpPort = 3131;
    uint16_t socksPort = 1080;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-h" || a == "--help") { PrintHelp(argv[0]); return 0; }
        else if (a == "--verify-test") isVerifyTest = true;
        else if (a == "--self-test-proxy") isSelfTestProxy = true;
        else if (a == "--headless" || a == "--daemon") isHeadless = true;
        else if (a == "--minimized") startMinimized = true;
        else if (a == "--no-sys-proxy") noSysProxy = true;
        else if (a == "--stage" && i + 1 < argc) cliStage = atoi(argv[++i]);
        else if (a == "--scope" && i + 1 < argc) cliScope = atoi(argv[++i]);
        else if (a == "--port" && i + 1 < argc) httpPort = (uint16_t)atoi(argv[++i]);
        else if (a == "--socks-port" && i + 1 < argc) socksPort = (uint16_t)atoi(argv[++i]);
    }

    if (isVerifyTest) {
        if (cliStage >= 1 && cliStage <= 6) g_engine.SetSelectedMode(cliStage);
        int lat = 0;
        BypassStage st = g_engine.RunAutoDiscovery(lat);
        printf("Discovered Stage: %d, Latency: %d ms\n", (int)st, lat);
        fflush(stdout);
        return (st >= STAGE_1_FAST_TLS_REC && st <= STAGE_6_UPSTREAM_TUNNEL && lat > 0) ? 0 : 1;
    }

    if (isSelfTestProxy) {
        if (cliStage >= 1 && cliStage <= 6) g_engine.SetSelectedMode(cliStage);
        if (!g_engine.Start(3199, 1099, false)) {
            printf("SELF_TEST_BIND_FAIL\n");
            return 2;
        }
        printf("SELF_TEST_READY 3199 1099\n");
        fflush(stdout);
        sleep(6);
        g_engine.Stop();
        return 0;
    }

    if (!AcquireSingleInstance(!startMinimized && !isHeadless)) {
        return 0;
    }

    g_iniPath = ZeroDpiEngine::GetConfigIniPath();
    std::string savedLang;
    g_engine.LoadConfig(g_iniPath, g_chkAutoConn, g_chkMinStart, g_chkUpdCheck, g_chkUpdAuto, savedLang);
    if (cliStage >= 1 && cliStage <= 6) g_engine.SetSelectedMode(cliStage);
    if (cliScope >= 0 && cliScope <= 2) g_engine.SetScopeMode((TunnelScopeMode)cliScope);
    g_lang = ParseLangCode(savedLang.c_str());
    g_chkSysStart = ZeroDpiEngine::IsLinuxAutostartEnabled();

    // Pure Headless / Daemon Mode (also auto-fallback if no DISPLAY/WAYLAND_DISPLAY exists)
    bool hasDisplay = (getenv("DISPLAY") && getenv("DISPLAY")[0]) ||
                      (getenv("WAYLAND_DISPLAY") && getenv("WAYLAND_DISPLAY")[0]);
    if (isHeadless || !hasDisplay) {
        signal(SIGINT, HeadlessSigHandler);
        signal(SIGTERM, HeadlessSigHandler);
        signal(SIGHUP, HeadlessSigHandler);

        g_engine.SetCallbacks(+[](const char* msg) { printf("%s\n", msg); fflush(stdout); }, nullptr);
        if (!g_engine.Start(httpPort, socksPort, !noSysProxy)) {
            ReleaseSingleInstance();
            return 1;
        }
        printf("[*] YuziDPI %s headless active (HTTP/PAC 127.0.0.1:%u, SOCKS5 127.0.0.1:%u, Stage %d, Scope %d)\n",
               YUZIDPI_VERSION_TAG, (unsigned)g_engine.GetHttpPort(), (unsigned)g_engine.GetSocksPort(),
               g_engine.GetSelectedMode(), (int)g_engine.GetScopeMode());
        fflush(stdout);

        while (!g_headlessStop.load()) {
            usleep(200000);
        }
        g_engine.Stop();
        ReleaseSingleInstance();
        return 0;
    }

    // Early tunnel start (~10ms) before GTK init when AutoConnect is enabled
    if (g_chkAutoConn) {
        g_engine.Start(httpPort, socksPort, !noSysProxy);
    } else if (!noSysProxy && ZeroDpiEngine::HasStaleYuziSystemProxy()) {
        g_engine.EnableSystemSmartPac(false);
    }

    // Load embedded Inter v20 fonts into Fontconfig BEFORE gtk_init()
    bool hasInter = false;
    std::string iconDir, iconPath;
    YuziAssets::InitEmbeddedFontsAndIcon(hasInter, iconDir, iconPath);

    gtk_init(&argc, &argv);
    g_set_prgname("yuzidpi");
    g_set_application_name("YuziDPI");

    if (pipe2(g_sigPipe, O_NONBLOCK | O_CLOEXEC) == 0) {
        signal(SIGINT, PosixSignalHandler);
        signal(SIGTERM, PosixSignalHandler);
        signal(SIGHUP, PosixSignalHandler);
        GIOChannel* sigCh = g_io_channel_unix_new(g_sigPipe[0]);
        g_io_add_watch(sigCh, G_IO_IN, OnSignalPipeReadable, nullptr);
        g_io_channel_unref(sigCh);
    }

    if (g_ipcListenFd >= 0) {
        GIOChannel* ipcCh = g_io_channel_unix_new(g_ipcListenFd);
        g_io_add_watch(ipcCh, G_IO_IN, OnIpcSocketReadable, nullptr);
        g_io_channel_unref(ipcCh);
    }

    GdkPixbuf* iconPix = YuziAssets::LoadEmbeddedLogoPixbuf();
    TrayHelper::Init(iconDir, G_CALLBACK(OnTrayOpen), G_CALLBACK(OnTrayToggle), G_CALLBACK(OnTrayExit));

    BuildMainWindow(hasInter, iconPix);
    if (iconPix) g_object_unref(iconPix);

    g_engine.SetCallbacks(nullptr, OnEngineStateCb);
    g_ota.statusCb.store(OnOtaStatusCb);
    g_ota.restartCb.store(OnOtaRestartCb);

    if (startMinimized && TrayHelper::IsActive()) {
        gtk_widget_hide(g_window);
    } else if (startMinimized) {
        gtk_window_iconify(GTK_WINDOW(g_window));
    }

    if (g_chkUpdCheck) {
        StartOtaJobLinux(g_chkUpdAuto, false, false);
    }

    g_timeout_add(800, TimerStartupHealthCheck, nullptr);

    gtk_main();

    if (g_sigPipe[0] >= 0) close(g_sigPipe[0]);
    if (g_sigPipe[1] >= 0) close(g_sigPipe[1]);
    return 0;
}
