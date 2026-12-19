#pragma once
#include <string.h>
#include <strings.h>
#include <stdlib.h>

enum AppLangId {
    LANG_ID_TR = 0,
    LANG_ID_EN,
    LANG_ID_DE,
    LANG_ID_FR,
    LANG_ID_ES,
    LANG_ID_PT,
    LANG_ID_IT,
    LANG_ID_RU,
    LANG_ID_JA,
    LANG_ID_KO,
    LANG_ID_ZH,
    LANG_ID_AR,
    LANG_ID_NL,
    LANG_ID_PL,
    LANG_ID_HI,
    LANG_ID_ID,
    LANG_ID_TH,
    LANG_ID_VI,
    LANG_ID_UK,
    LANG_ID_COUNT
};

struct UiStrings {
    const char* code;
    const char* menuLabel;
    const char* shortCode;

    // Header
    const char* statusActiveFmt;   // "●  Aktif • Kademe %d"
    const char* statusReadyFmt;    // "○  Hazır • %.1f MB"

    // Card 1: Scope & Stage
    const char* secScope;          // "ÇALIŞMA KAPSAMI"
    const char* scope0Title;       // "Sadece Liste"
    const char* scope0Sub;         // "Seçili hedefleri tünelle"
    const char* scope1Title;       // "Hariç Tutulanlar"
    const char* scope1Sub;         // "Liste dışındakileri aç"
    const char* scope2Title;       // "Tüm Sistem"
    const char* scope2Sub;         // "Her şeyi koşulsuz aç"

    const char* secStage;          // "DPI KADEMESİ"
    const char* stageHint;         // "Kutucuğa bastığın an geçiş yapar"
    const char* stageLabels[6];    // En Hafif .. Maksimum

    // Card 2: Targets
    const char* targetsTunneledFmt;// "TÜNELLENEN HEDEFLER (%d)"
    const char* targetsExcludedFmt;// "HARİÇ TUTULAN HEDEFLER (%d)"
    const char* targetsFullTitle;  // "TAM SİSTEM KAPSAMI"
    const char* badgeOnlyListed;   // "Sadece bu liste açılır"
    const char* badgeExcluded;     // "Bu listeye dokunulmaz"
    const char* badgeFullActive;   // "Tüm trafik aktif"

    const char* cueAddDomain;      // "Tünellenecek alan adı yazın (örn: discord.com)..."
    const char* cueExclDomain;     // "Hariç tutulacak alan adı yazın (örn: banka.com)..."
    const char* btnAddSite;        // "+ Site Ekle"
    const char* btnAddExcl;        // "+ Hariç Tut"

    const char* emptyTunneledTitle;
    const char* emptyTunneledSub;
    const char* emptyExcludedTitle;
    const char* emptyExcludedSub;
    const char* fullSystemTitle;
    const char* fullSystemSub;

    const char* tagSite;
    const char* tagExe;
    const char* tagFolder;

    const char* btnAddExe;         // "+ Uygulama"
    const char* btnAddFolder;      // "+ Klasör Seç"
    const char* btnRemoveSel;      // "Seçiliyi Kaldır"

    // Card 3: Bottom Switches & Start/Stop
    const char* chkAutoConn;       // "Oto Bağlan"
    const char* chkWinStart;       // "Sistem ile Aç"
    const char* chkMinStart;       // "Gizli Başlat"
    const char* chkUpdCheck;       // "Güncelleme Kontrolü"
    const char* chkUpdAuto;        // "Sormadan Otomatik Kur"
    const char* updUpToDate;       // "✓ Güncel"
    const char* updChecking;       // "Kontrol..."
    const char* updInstalling;     // "Yükleniyor..."
    const char* btnStart;          // "▶  Başlat"
    const char* btnStop;           // "■  Durdur"

    // Tray & Dialogs
    const char* trayOpen;
    const char* trayStart;
    const char* trayStop;
    const char* trayExit;
    const char* dlgPickExeTunnel;
    const char* dlgPickExeExcl;
    const char* dlgPickFolderTunnel;
    const char* dlgPickFolderExcl;
};

static const UiStrings g_locales[LANG_ID_COUNT] = {
    // 0: TR — Türkçe
    {
        "tr", "Türkçe (TR)", "TR",
        "●  Aktif • Kademe %d", "○  Hazır • %.1f MB",
        "ÇALIŞMA KAPSAMI",
        "Sadece Liste", "Seçili hedefleri tünelle",
        "Hariç Tutulanlar", "Liste dışındakileri aç",
        "Tüm Sistem", "Her şeyi koşulsuz aç",
        "DPI KADEMESİ", "Kutucuğa bastığın an geçiş yapar",
        { "En Hafif", "Hafif", "Orta", "Güçlü", "Çok Güçlü", "Maksimum" },
        "TÜNELLENEN HEDEFLER (%d)", "HARİÇ TUTULAN HEDEFLER (%d)", "TAM SİSTEM KAPSAMI",
        "Sadece bu liste açılır", "Bu listeye dokunulmaz", "Tüm trafik aktif",
        "Tünellenecek alan adı yazın (örn: discord.com)...",
        "Hariç tutulacak alan adı yazın (örn: banka.com)...",
        "+ Site Ekle", "+ Hariç Tut",
        "Henüz tünellenecek hedef yok",
        "Üstteki kutudan alan adı ekleyebilir veya aşağıdaki butonlarla uygulama ve klasör seçebilirsiniz.",
        "Henüz hariç tutulan hedef yok",
        "Tünel dışı bırakmak istediğiniz siteyi üstten veya uygulamayı alttan ekleyin.",
        "Tüm Sistem Trafiği Tünelleniyor",
        "Bu modda liste filtrelemesi kullanılmaz. Bilgisayarınızdaki tüm uygulamalar ve web siteleri doğrudan seçili DPI kademesi üzerinden açılır.",
        "site", "app", "klasör",
        "+ Uygulama", "+ Klasör Seç", "Seçiliyi Kaldır",
        "Oto Bağlan", "Sistem ile Aç", "Gizli Başlat",
        "Güncelleme Kontrolü", "Sormadan Otomatik Kur",
        "✓ Güncel", "Kontrol...", "Yükleniyor...",
        "▶  Başlat", "■  Durdur",
        "Pencereyi Aç", "Başlat", "Durdur", "Çıkış",
        "Tünellenecek Uygulamayı Seçin", "Hariç Tutulacak Uygulamayı Seçin",
        "Tünellenecek Uygulama Klasörünü Seçin:", "Hariç Tutulacak Uygulama Klasörünü Seçin:"
    },
    // 1: EN — English
    {
        "en", "English (EN)", "EN",
        "●  Active • Stage %d", "○  Ready • %.1f MB",
        "TUNNEL SCOPE",
        "Listed Only", "Tunnel selected targets",
        "All Except Listed", "Tunnel everything else",
        "Full System", "Tunnel all system traffic",
        "DPI STAGE", "Switches instantly on click",
        { "Lightest", "Light", "Medium", "Strong", "Very Strong", "Maximum" },
        "TUNNELED TARGETS (%d)", "EXCLUDED TARGETS (%d)", "FULL SYSTEM SCOPE",
        "Only listed items", "Listed items excluded", "All traffic active",
        "Enter domain to tunnel (e.g. discord.com)...",
        "Enter domain to exclude (e.g. bank.com)...",
        "+ Add Site", "+ Exclude",
        "No tunneled targets yet",
        "Add a domain above or select an application or folder using the buttons below.",
        "No excluded targets yet",
        "Add a domain above or select an application below to exclude it from the tunnel.",
        "All System Traffic is Tunneled",
        "List filtering is disabled in this mode. All applications and websites connect through the selected DPI stage.",
        "site", "app", "folder",
        "+ App", "+ Add Folder", "Remove Selected",
        "Auto Connect", "Start on Login", "Start Minimized",
        "Check for Updates", "Auto-Install Updates",
        "✓ Up to date", "Checking...", "Updating...",
        "▶  Start", "■  Stop",
        "Open Window", "Start", "Stop", "Exit",
        "Select Application to Tunnel", "Select Application to Exclude",
        "Select Application Folder to Tunnel:", "Select Application Folder to Exclude:"
    },
    // 2: DE — Deutsch
    {
        "de", "Deutsch (DE)", "DE",
        "●  Aktiv • Stufe %d", "○  Bereit • %.1f MB",
        "TUNNEL-BEREICH",
        "Nur Liste", "Ausgewählte Ziele tunneln",
        "Ausnahmen", "Alles außer Liste öffnen",
        "Gesamtes System", "Gesamten Verkehr tunneln",
        "DPI-STUFE", "Wechselt sofort beim Klicken",
        { "Minimal", "Leicht", "Mittel", "Stark", "Sehr Stark", "Maximum" },
        "GETUNNELTE ZIELE (%d)", "AUSGENOMMENE ZIELE (%d)", "GESAMTES SYSTEM",
        "Nur diese Liste", "Liste unberührt", "Alle Verbindungen aktiv",
        "Domain zum Tunneln eingeben (z.B. discord.com)...",
        "Domain zum Ausschließen eingeben...",
        "+ Website", "+ Ausnahme",
        "Noch keine getunnelten Ziele",
        "Oben eine Domain eingeben oder unten eine App bzw. einen Ordner auswählen.",
        "Noch keine Ausnahmen",
        "Oben eine Website oder unten eine App hinzufügen, die nicht getunnelt werden soll.",
        "Gesamter Systemverkehr wird getunnelt",
        "In diesem Modus werden alle Anwendungen und Websites über die gewählte DPI-Stufe geleitet.",
        "site", "app", "ordner",
        "+ App", "+ Ordner", "Entfernen",
        "Auto-Verbinden", "Beim Login starten", "Minimiert",
        "Updates prüfen", "Ohne Nachfrage laden",
        "✓ Aktuell", "Prüfe...", "Lädt...",
        "▶  Starten", "■  Stoppen",
        "Fenster öffnen", "Starten", "Stoppen", "Beenden",
        "App zum Tunneln wählen", "App zum Ausschließen wählen",
        "Ordner zum Tunneln wählen:", "Ordner zum Ausschließen wählen:"
    },
    // 3: FR — Français
    {
        "fr", "Français (FR)", "FR",
        "●  Actif • Niveau %d", "○  Prêt • %.1f MB",
        "PORTÉE DU TUNNEL",
        "Liste Seule", "Tunneler la sélection",
        "Exclusions", "Tout sauf la liste",
        "Système Entier", "Tout le trafic système",
        "NIVEAU DPI", "Bascule instantanément au clic",
        { "Très Léger", "Léger", "Moyen", "Fort", "Très Fort", "Maximum" },
        "CIBLES TUNNELÉES (%d)", "CIBLES EXCLUES (%d)", "SYSTÈME ENTIER",
        "Liste uniquement", "Liste ignorée", "Tout le trafic actif",
        "Domaine à tunneler (ex: discord.com)...",
        "Domaine à exclure (ex: banque.com)...",
        "+ Ajouter", "+ Exclure",
        "Aucune cible tunnelée",
        "Ajoutez un domaine ci-dessus ou sélectionnez une application ou un dossier ci-dessous.",
        "Aucune cible exclue",
        "Ajoutez un site ci-dessus ou une application ci-dessous à exclure du tunnel.",
        "Tout le trafic système est tunnelé",
        "Toutes les applications et tous les sites web passent par le niveau DPI sélectionné.",
        "site", "app", "dossier",
        "+ App", "+ Dossier", "Supprimer",
        "Connexion auto", "Ouvrir avec System", "Démarrer réduit",
        "Vérifier les MàJ", "Installer automatiquement",
        "✓ À jour", "Vérif...", "Install...",
        "▶  Démarrer", "■  Arrêter",
        "Ouvrir", "Démarrer", "Arrêter", "Quitter",
        "Choisir l'application", "Choisir l'application à exclure",
        "Choisir le dossier à tunneler :", "Choisir le dossier à exclure :"
    },
    // 4: ES — Español
    {
        "es", "Español (ES)", "ES",
        "●  Activo • Nivel %d", "○  Listo • %.1f MB",
        "ALCANCE DEL TÚNEL",
        "Solo Lista", "Tunelizar seleccionados",
        "Excluidos", "Abrir todo excepto lista",
        "Todo el Sistema", "Todo el tráfico activo",
        "NIVEL DPI", "Cambia al instante al hacer clic",
        { "Mínimo", "Ligero", "Medio", "Fuerte", "Muy Fuerte", "Máximo" },
        "OBJETIVOS EN TÚNEL (%d)", "OBJETIVOS EXCLUIDOS (%d)", "SISTEMA COMPLETO",
        "Solo esta lista", "Lista sin tocar", "Todo el tráfico activo",
        "Dominio para tunelizar (ej: discord.com)...",
        "Dominio para excluir (ej: banco.com)...",
        "+ Añadir", "+ Excluir",
        "Aún no hay objetivos en túnel",
        "Añada un dominio arriba o seleccione una aplicación o carpeta abajo.",
        "Aún no hay objetivos excluidos",
        "Añada un sitio arriba o aplicación abajo para excluir del túnel.",
        "Todo el tráfico del sistema está en túnel",
        "Todas las aplicaciones y sitios web se abren directamente mediante el nivel DPI seleccionado.",
        "sitio", "app", "carpeta",
        "+ App", "+ Carpeta", "Eliminar",
        "Auto Conectar", "Iniciar con el sistema", "Minimizado",
        "Buscar actualizaciones", "Instalar automáticamente",
        "✓ Al día", "Buscando...", "Instalando...",
        "▶  Iniciar", "■  Detener",
        "Abrir ventana", "Iniciar", "Detener", "Salir",
        "Seleccionar aplicación", "Seleccionar aplicación a excluir",
        "Seleccionar carpeta:", "Seleccionar carpeta a excluir:"
    },
    // 5: PT — Português
    {
        "pt", "Português (PT)", "PT",
        "●  Ativo • Nível %d", "○  Pronto • %.1f MB",
        "ESCOPO DO TÚNEL",
        "Apenas Lista", "Tunelar selecionados",
        "Excluídos", "Abrir tudo exceto lista",
        "Sistema Inteiro", "Todo o tráfego ativo",
        "NÍVEL DPI", "Muda instantaneamente ao clicar",
        { "Mínimo", "Leve", "Médio", "Forte", "Muito Forte", "Máximo" },
        "ALVOS TUNELADOS (%d)", "ALVOS EXCLUÍDOS (%d)", "SISTEMA INTEIRO",
        "Apenas esta lista", "Lista ignorada", "Todo o tráfego ativo",
        "Digite o domínio para tunelar (ex: discord.com)...",
        "Digite o domínio para excluir...",
        "+ Adicionar", "+ Excluir",
        "Nenhum alvo tunelado ainda",
        "Adicione um domínio acima ou selecione um aplicativo ou pasta abaixo.",
        "Nenhum alvo excluído ainda",
        "Adicione um site acima ou aplicativo abaixo para manter fora do túnel.",
        "Todo o Tráfego do Sistema Tunelado",
        "Todos os aplicativos e sites são abertos diretamente pelo nível DPI selecionado.",
        "site", "app", "pasta",
        "+ App", "+ Pasta", "Remover",
        "Auto Conectar", "Iniciar com System", "Minimizado",
        "Verificar atualizações", "Instalar automaticamente",
        "✓ Atual", "Buscando...", "Instalando...",
        "▶  Iniciar", "■  Parar",
        "Abrir Janela", "Iniciar", "Parar", "Sair",
        "Selecionar aplicativo", "Selecionar aplicativo para excluir",
        "Selecionar pasta:", "Selecionar pasta para excluir:"
    },
    // 6: IT — Italiano
    {
        "it", "Italiano (IT)", "IT",
        "●  Attivo • Livello %d", "○  Pronto • %.1f MB",
        "AMBITO TUNNEL",
        "Solo Lista", "Tunnel solo selezionati",
        "Esclusi", "Apri tutto tranne lista",
        "Intero Sistema", "Tutto il traffico attivo",
        "LIVELLO DPI", "Cambia istantaneamente al clic",
        { "Minimo", "Leggero", "Medio", "Forte", "Molto Forte", "Massimo" },
        "OBIETTIVI IN TUNNEL (%d)", "OBIETTIVI ESCLUSI (%d)", "INTERO SISTEMA",
        "Solo questa lista", "Lista esclusa", "Tutto il traffico attivo",
        "Dominio da instradare (es. discord.com)...",
        "Dominio da escludere...",
        "+ Aggiungi", "+ Escludi",
        "Nessun obiettivo in tunnel",
        "Aggiungi un dominio sopra o seleziona un'app o cartella qui sotto.",
        "Nessun obiettivo escluso",
        "Aggiungi un sito sopra o un'app sotto per escluderli dal tunnel.",
        "Tutto il Traffico di Sistema è in Tunnel",
        "Tutte le applicazioni e i siti web passano attraverso il livello DPI selezionato.",
        "sito", "app", "cartella",
        "+ App", "+ Cartella", "Rimuovi",
        "Auto Connetti", "Avvia col sistema", "Minimizzato",
        "Cerca aggiornamenti", "Installa automaticamente",
        "✓ Aggiornato", "Verifica...", "Aggiorno...",
        "▶  Avvia", "■  Ferma",
        "Apri finestra", "Avvia", "Ferma", "Esci",
        "Seleziona applicazione", "Seleziona applicazione da escludere",
        "Seleziona cartella:", "Seleziona cartella da escludere:"
    },
    // 7: RU — Русский
    {
        "ru", "Русский (RU)", "RU",
        "●  Активен • Уровень %d", "○  Готов • %.1f МБ",
        "РЕЖИМ ОХВАТА",
        "Только список", "Туннель выбранных целей",
        "Исключения", "Всё, кроме списка",
        "Вся система", "Весь трафик системы",
        "УРОВЕНЬ DPI", "Мгновенное переключение по клику",
        { "Мин.", "Лёгкий", "Средний", "Сильный", "Оч. сильный", "Максимум" },
        "ЦЕЛИ В ТУННЕЛЕ (%d)", "ИСКЛЮЧЁННЫЕ ЦЕЛИ (%d)", "ВСЯ СИСТЕМА",
        "Только этот список", "Список не трогать", "Весь трафик активен",
        "Введите домен для обхода (напр. discord.com)...",
        "Введите домен для исключения...",
        "+ Добавить", "+ Исключить",
        "Нет целей для туннелирования",
        "Добавьте домен выше или выберите приложение или папку кнопками ниже.",
        "Нет исключённых целей",
        "Добавьте сайт выше или приложение ниже для исключения из туннеля.",
        "Весь трафик системы туннелируется",
        "Все приложения и сайты на компьютере открываются через выбранный уровень DPI.",
        "сайт", "app", "папка",
        "+ Прил. ", "+ Папка", "Удалить",
        "Автозапуск", "Вместе с System", "Свёрнуто",
        "Проверять обновления", "Устанавливать сам",
        "✓ Актуально", "Поиск...", "Обновление...",
        "▶  Старт", "■  Стоп",
        "Открыть окно", "Старт", "Стоп", "Выход",
        "Выберите приложение", "Выберите приложение для исключения",
        "Выберите папку:", "Выберите папку для исключения:"
    },
    // 8: JA — 日本語
    {
        "ja", "日本語 (JA)", "JA",
        "●  有効 • レベル %d", "○  待機中 • %.1f MB",
        "トンネル範囲",
        "リストのみ", "選択した対象のみ",
        "除外リスト", "リスト以外をすべて開放",
        "システム全体", "すべての通信を開放",
        "DPI レベル", "クリックで即座に切り替わります",
        { "最軽量", "軽量", "標準", "強力", "超強力", "最大" },
        "トンネル対象 (%d)", "除外対象 (%d)", "システム全体",
        "このリストのみ", "リストを除外", "全トラフィック有効",
        "ドメインを入力 (例: discord.com)...",
        "除外するドメインを入力...",
        "+ サイト追加", "+ 除外追加",
        "トンネル対象がありません",
        "上のボックスからドメインを追加するか、下のボタンでアプリ  やフォルダを選択してください。",
        "除外対象がありません",
        "トンネルから除外するサイトやアプリを追加してください。",
        "システム全体の通信をトンネル中",
        "すべてのアプリとウェブサイトが選択した DPI レベル経由で接続されます。",
        "サイト", "app", "フォルダ",
        "+ アプリ", "+ フォルダ", "選択を削除",
        "自動接続", "System起動時", "最小化起動",
        "更新を確認", "自動インストール",
        "✓ 最新", "確認中...", "更新中...",
        "▶  開始", "■  停止",
        "ウィンドウを開く", "開始", "停止", "終了",
        "アプリ  を選択", "除外するアプリ  を選択",
        "フォルダを選択:", "除外するフォルダを選択:"
    },
    // 9: KO — 한국어
    {
        "ko", "한국어 (KO)", "KO",
        "●  활성 • 단계 %d", "○  대기 • %.1f MB",
        "터널링 범위",
        "목록만 적용", "선택한 대상만 우회",
        "제외 목록", "목록 외 모든 연결 우회",
        "전체 시스템", "모든 시스템 트래픽 우회",
        "DPI 단계", "클릭 즉시 실시간 전환됩니다",
        { "최소", "약함", "보통", "강함", "매우 강함", "최대" },
        "터널링 대상 (%d)", "제외된 대상 (%d)", "전체 시스템 범위",
        "이 목록만 우회", "목록 제외", "모든 트래픽 활성",
        "우회할 도메인 입력 (예: discord.com)...",
        "제외할 도메인 입력...",
        "+ 사이트 추가", "+ 제외 추가",
        "등록된 터널링 대상이 없습니다",
        "위 입력창에 도메인을 추가하거나 아래 버튼으로 앱 또는 폴더를 선택하세요.",
        "등록된 제외 대상이 없습니다",
        "터널에서 제외할 사이트나 앱을 추가하세요.",
        "전체 시스템 트래픽 터널링 중",
        "모든 애플리케이션과 웹사이트가 선택한 DPI 단계를 통해 연결됩니다.",
        "사이트", "app", "폴더",
        "+ 앱", "+ 폴더 선택", "선택 삭제",
        "자동 연결", "System 시작 시", "최소화 시작",
        "업데이트 확인", "자동 설치",
        "✓ 최신", "확인 중...", "설치 중...",
        "▶  시작", "■  중지",
        "창 열기", "시작", "중지", "종료",
        "터널링할 앱 선택", "제외할 앱 선택",
        "폴더 선택:", "제외할 폴더 선택:"
    },
    // 10: ZH — 中文
    {
        "zh", "中文 (ZH)", "ZH",
        "●  运行中 • 等级 %d", "○  就绪 • %.1f MB",
        "代理范围",
        "仅限列表", "仅隧道选定目标",
        "排除列表", "代理列表外所有连接",
        "全局系统", "无条件代理全部流量",
        "DPI 等级", "点击即可实时切换等级",
        { "极轻", "轻度", "中等", "强力", "超强", "极限" },
        "隧道目标 (%d)", "排除目标 (%d)", "全局系统模式",
        "仅打开此列表", "跳过此列表", "全局流量已激活",
        "输入要穿透的域名 (例如: discord.com)...",
        "输入要排除的域名...",
        "+ 添加站点", "+ 添加排除",
        "暂无隧道目标",
        "在上方输入域名，或使用下方按钮选择应用程序  或文件夹。",
        "暂无排除目标",
        "添加要排除在隧道之外的网站或应用程序。",
        "正在代理全部系统流量",
        "此模式下不使用列表过滤，所有应用和网站均通过所选 DPI 等级直接连接。",
        "站点", "程序", "文件夹",
        "+ 应用", "+ 选择文件夹", "移除选中",
        "自动连接", "开机自启", "静默启动",
        "检查更新", "自动安装更新",
        "✓ 最新", "检查中...", "更新中...",
        "▶  启动", "■  停止",
        "打开窗口", "启动", "停止", "退出",
        "选择要代理的应用", "选择要排除的应用",
        "选择文件夹:", "选择要排除的文件夹:"
    },
    // 11: AR — العربية
    {
        "ar", "العربية (AR)", "AR",
        "●  نشط • مستوى %d", "○  جاهز • %.1f MB",
        "نطاق العمل",
        "القائمة فقط", "تمرير الأهداف المحددة",
        "المستثناة", "فتح كل شيء عدا القائمة",
        "كل النظام", "تمرير جميع الاتصالات",
        "مستوى DPI", "التبديل فوري عند النقر",
        { "الأخف", "خفيف", "متوسط", "قوي", "قوي جداً", "الأقصى" },
        "الأهداف الممررة (%d)", "الأهداف المستثناة (%d)", "نطاق النظام الكامل",
        "هذه القائمة فقط", "تجاهل القائمة", "كل الاتصالات نشطة",
        "أدخل النطاق (مثل discord.com)...",
        "أدخل النطاق لاستثنائه...",
        "+ إضافة موقع", "+ استثناء",
        "لا توجد أهداف بعد",
        "أضف نطاقاً في الأعلى أو اختر تطبيقاً  أو مجلداً بالأسفل.",
        "لا توجد استثناءات بعد",
        "أضف موقعاً أو تطبيقاً لإبقائه خارج النفق.",
        "يتم تمرير جميع اتصالات النظام",
        "تعمل جميع التطبيقات والمواقع مباشرة عبر مستوى DPI المحدد.",
        "موقع", "تطبيق", "مجلد",
        "+ تطبيق", "+ مجلد", "إزالة المحدد",
        "اتصال تلقائي", "البدء مع ويندوز", "بدء مصغر",
        "التحقق من التحديثات", "تثبيت تلقائي",
        "✓ محدث", "جارٍ الفحص...", "تحديث...",
        "▶  بدء", "■  إيقاف",
        "فتح النافذة", "بدء", "إيقاف", "خروج",
        "اختر تطبيقاً", "اختر تطبيقاً لاستثنائه",
        "اختر مجلداً:", "اختر مجلداً لاستثنائه:"
    },
    // 12: NL — Nederlands
    {
        "nl", "Nederlands (NL)", "NL",
        "●  Actief • Niveau %d", "○  Gereed • %.1f MB",
        "TUNNELBEREIK",
        "Alleen Lijst", "Geselecteerde doelen",
        "Uitgesloten", "Alles behalve lijst",
        "Hele Systeem", "Al het verkeer actief",
        "DPI-NIVEAU", "Schakelt direct bij klikken",
        { "Lichtst", "Licht", "Middel", "Sterk", "Zeer Sterk", "Maximum" },
        "GETUNNELDE DOELEN (%d)", "UITGESLOTEN DOELEN (%d)", "HELE SYSTEEM",
        "Alleen deze lijst", "Lijst genegeerd", "Al het verkeer actief",
        "Voer domein in (bijv. discord.com)...",
        "Voer uit te sluiten domein in...",
        "+ Toevoegen", "+ Uitsluiten",
        "Nog geen getunnelde doelen",
        "Voeg hierboven een domein toe of kies hieronder een app of map.",
        "Nog geen uitgesloten doelen",
        "Voeg een website of app toe om buiten de tunnel te houden.",
        "Al het systeemverkeer wordt getunneld",
        "Alle applicaties en websites lopen via het geselecteerde DPI-niveau.",
        "site", "app", "map",
        "+ App", "+ Map", "Verwijderen",
        "Auto-verbinden", "Start met System", "Geminimaliseerd",
        "Updates controleren", "Automatisch installeren",
        "✓ Actueel", "Zoeken...", "Updaten...",
        "▶  Starten", "■  Stoppen",
        "Venster openen", "Starten", "Stoppen", "Afsluiten",
        "Selecteer applicatie", "Selecteer uit te sluiten app",
        "Selecteer map:", "Selecteer uit te sluiten map:"
    },
    // 13: PL — Polski
    {
        "pl", "Polski (PL)", "PL",
        "●  Aktywny • Poziom %d", "○  Gotowy • %.1f MB",
        "ZAKRES TUNELU",
        "Tylko Lista", "Tuneluj wybrane cele",
        "Wykluczone", "Wszystko poza listą",
        "Cały System", "Cały ruch systemowy",
        "POZIOM DPI", "Przełącza natychmiast po kliknięciu",
        { "Najlżejszy", "Lekki", "Średni", "Silny", "B. Silny", "Maksimum" },
        "TUNELOWANE CELE (%d)", "WYKLUCZONE CELE (%d)", "CAŁY SYSTEM",
        "Tylko ta lista", "Lista pomijana", "Cały ruch aktywny",
        "Wpisz domenę do tunelowania (np. discord.com)...",
        "Wpisz domenę do wykluczenia...",
        "+ Dodaj", "+ Wyklucz",
        "Brak tunelowanych celów",
        "Dodaj domenę powyżej lub wybierz aplikację albo folder poniżej.",
        "Brak wykluczonych celów",
        "Dodaj stronę lub aplikację, aby pominąć ją w tunelu.",
        "Cały Ruch Systemowy Tunelowany",
        "Wszystkie aplikacje i strony otwierają się przez wybrany poziom DPI.",
        "strona", "app", "folder",
        "+ Aplikacja", "+ Folder", "Usuń wybrany",
        "Auto-łączenie", "Start z System", "Zminimalizowany",
        "Sprawdzaj aktualizacje", "Instaluj automatycznie",
        "✓ Aktualna", "Sprawdzam...", "Instaluję...",
        "▶  Start", "■  Stop",
        "Otwórz okno", "Start", "Stop", "Wyjdź",
        "Wybierz aplikację", "Wybierz aplikację do wykluczenia",
        "Wybierz folder:", "Wybierz folder do wykluczenia:"
    },
    // 14: HI — हिन्दी
    {
        "hi", "हिन्दी (HI)", "HI",
        "●  सक्रिय • स्तर %d", "○  तैयार • %.1f MB",
        "टनल दायरा",
        "केवल सूची", "चयनित लक्ष्यों को खोलें",
        "छोड़े गए", "सूची के अलावा सब खोलें",
        "संपूर्ण सिस्टम", "सभी ट्रैफ़िक सक्रिय",
        "DPI स्तर", "क्लिक करते ही तुरंत बदलता है",
        { "सबसे हल्का", "हल्का", "मध्यम", "मज़बूत", "बहुत मज़बूत", "अधिकतम" },
        "टनल लक्ष्य (%d)", "छोड़े गए लक्ष्य (%d)", "संपूर्ण सिस्टम",
        "केवल यह सूची", "सूची अनदेखी", "सभी ट्रैफ़िक सक्रिय",
        "डोमेन दर्ज करें (जैसे discord.com)...",
        "छोड़ने के लिए डोमेन दर्ज करें...",
        "+ साइट जोड़ें", "+ बाहर रखें",
        "अभी कोई टनल लक्ष्य नहीं है",
        "ऊपर डोमेन जोड़ें या नीचे दिए गए बटन से ऐप  या फ़ोल्डर चुनें।",
        "अभी कोई छोड़ा गया लक्ष्य नहीं है",
        "टनल से बाहर रखने के लिए साइट या ऐप जोड़ें।",
        "संपूर्ण सिस्टम ट्रैफ़िक टनल हो रहा है",
        "सभी ऐप्स और वेबसाइटें चयनित DPI स्तर के माध्यम से खुलती हैं।",
        "साइट", "app", "फ़ोल्डर",
        "+ ऐप", "+ फ़ोल्डर", "चयनित हटाएं",
        "ऑटो कनेक्ट", "System के साथ खुलें", "छोटा कर शुरू करें",
        "अपडेट जांचें", "ऑटो इंस्टॉल अपडेट",
        "✓ नवीनतम", "जाँच रहा...", "अपडेट...",
        "▶  शुरू करें", "■  रोकें",
        "विंडो खोलें", "शुरू करें", "रोकें", "बाहर निकलें",
        "ऐप  चुनें", "बाहर रखने के लिए ऐप  चुनें",
        "फ़ोल्डर चुनें:", "बाहर रखने के लिए फ़ोल्डर चुनें:"
    },
    // 15: ID — Bahasa Indonesia
    {
        "id", "Indonesia (ID)", "ID",
        "●  Aktif • Tahap %d", "○  Siap • %.1f MB",
        "CAKUPAN TUNNEL",
        "Hanya Daftar", "Tunnel target terpilih",
        "Dikecualikan", "Buka semua selain daftar",
        "Seluruh Sistem", "Semua trafik aktif",
        "TAHAP DPI", "Beralih seketika saat diklik",
        { "Paling Ringan", "Ringan", "Sedang", "Kuat", "Sangat Kuat", "Maksimum" },
        "TARGET DITUNNEL (%d)", "TARGET DIKECUALIKAN (%d)", "SELURUH SISTEM",
        "Hanya daftar ini", "Daftar dilewati", "Semua trafik aktif",
        "Masukkan domain (mis. discord.com)...",
        "Masukkan domain yang dikecualikan...",
        "+ Tambah Situs", "+ Kecualikan",
        "Belum ada target tunnel",
        "Tambahkan domain di atas atau pilih aplikasi atau folder di bawah.",
        "Belum ada target dikecualikan",
        "Tambahkan situs di atas atau aplikasi di bawah untuk dikecualikan.",
        "Semua Trafik Sistem Ditunnel",
        "Semua aplikasi dan situs web dibuka langsung melalui tahap DPI yang dipilih.",
        "situs", "app", "folder",
        "+ Aplikasi", "+ Pilih Folder", "Hapus Terpilih",
        "Auto Konek", "Buka saat Startup", "Mulai Minimized",
        "Cek Pembaruan", "Pasang Otomatis",
        "✓ Terbaru", "Mengecek...", "Memasang...",
        "▶  Mulai", "■  Berhenti",
        "Buka Jendela", "Mulai", "Berhenti", "Keluar",
        "Pilih Aplikasi", "Pilih Aplikasi untuk Dikecualikan",
        "Pilih Folder:", "Pilih Folder untuk Dikecualikan:"
    },
    // 16: TH — ไทย
    {
        "th", "ไทย (TH)", "TH",
        "●  ทำงาน • ระดับ %d", "○  พร้อม • %.1f MB",
        "ขอบเขตการทำงาน",
        "เฉพาะรายการ", "ทะลุบล็อกเฉพาะที่เลือก",
        "รายการยกเว้น", "เปิดทั้งหมดเว้นรายการนี้",
        "ทั้งระบบ", "เปิดทุกการเชื่อมต่อ",
        "ระดับ DPI", "สลับทันทีเมื่อคลิก",
        { "เบาที่สุด", "เบา", "ปานกลาง", "แรง", "แรงมาก", "สูงสุด" },
        "เป้าหมายที่ทะลุบล็อก (%d)", "เป้าหมายที่ยกเว้น (%d)", "ครอบคลุมทั้งระบบ",
        "เฉพาะรายการนี้", "ไม่แตะต้องรายการนี้", "ทราฟฟิกทั้งหมดทำงาน",
        "ป้อนโดเมน (เช่น discord.com)...",
        "ป้อนโดเมนที่ต้องการยกเว้น...",
        "+ เพิ่มเว็บ", "+ ยกเว้น",
        "ยังไม่มีเป้าหมาย",
        "เพิ่มโดเมนด้านบน หรือเลือกแอป  และโฟลเดอร์ด้วยปุ่มด้านล่าง",
        "ยังไม่มีรายการยกเว้น",
        "เพิ่มเว็บไซต์หรือแอปที่ไม่ต้องการให้ผ่านอุโมงค์",
        "กำลังทะลุบล็อกทราฟฟิกทั้งระบบ",
        "แอปพลิเคชันและเว็บไซต์ทั้งหมดจะเชื่อมต่อผ่านระดับ DPI ที่เลือกโดยตรง",
        "เว็บ", "app", "โฟลเดอร์",
        "+ แอป", "+ เลือกโฟลเดอร์", "ลบที่เลือก",
        "เชื่อมต่ออัตโนมัติ", "เปิดพร้อม System", "ย่อหน้าต่างเริ่ม",
        "ตรวจสอบอัปเดต", "ติดตั้งอัตโนมัติ",
        "✓ ล่าสุด", "กำลังตรวจ...", "กำลังอัปเดต...",
        "▶  เริ่ม", "■  หยุด",
        "เปิดหน้าต่าง", "เริ่ม", "หยุด", "ออก",
        "เลือกแอปพลิเคชัน", "เลือกแอปพลิเคชัน  ที่ยกเว้น",
        "เลือกโฟลเดอร์:", "เลือกโฟลเดอร์ที่ยกเว้น:"
    },
    // 17: VI — Tiếng Việt
    {
        "vi", "Tiếng Việt (VI)", "VI",
        "●  Đang chạy • Mức %d", "○  Sẵn sàng • %.1f MB",
        "PHẠM VI ĐƯỜNG HẦM",
        "Chỉ Danh Sách", "Mở các mục đã chọn",
        "Loại Trừ", "Mở tất cả trừ danh sách",
        "Toàn Hệ Thống", "Mở toàn bộ lưu lượng",
        "MỨC ĐỘ DPI", "Chuyển đổi ngay khi nhấp chuột",
        { "Rất Nhẹ", "Nhẹ", "Vừa", "Mạnh", "Rất Mạnh", "Tối Đa" },
        "MỤC TIÊU ĐƯỜNG HẦM (%d)", "MỤC TIÊU LOẠI TRỪ (%d)", "TOÀN HỆ THỐNG",
        "Chỉ danh sách này", "Bỏ qua danh sách", "Mọi lưu lượng hoạt động",
        "Nhập tên miền (VD: discord.com)...",
        "Nhập tên miền muốn loại trừ...",
        "+ Thêm Web", "+ Loại Trừ",
        "Chưa có mục tiêu nào",
        "Thêm tên miền ở trên hoặc chọn ứng dụng  / thư mục ở dưới.",
        "Chưa có mục loại trừ",
        "Thêm trang web hoặc ứng dụng muốn bỏ qua đường hầm.",
        "Đang Mở Toàn Bộ Lưu Lượng Hệ Thống",
        "Tất cả ứng dụng và trang web được kết nối trực tiếp qua mức DPI đã chọn.",
        "web", "app", "thư mục",
        "+ Ứng dụng", "+ Thư mục", "Xóa mục chọn",
        "Tự kết nối", "Mở cùng System", "Chạy ẩn",
        "Kiểm tra cập nhật", "Tự động cài đặt",
        "✓ Mới nhất", "Đang kiểm...", "Đang cài...",
        "▶  Bắt đầu", "■  Dừng",
        "Mở cửa sổ", "Bắt đầu", "Dừng", "Thoát",
        "Chọn ứng dụng", "Chọn ứng dụng loại trừ",
        "Chọn thư mục:", "Chọn thư mục loại trừ:"
    },
    // 18: UK — Українська
    {
        "uk", "Українська (UK)", "UK",
        "●  Активний • Рівень %d", "○  Готовий • %.1f МБ",
        "РЕЖИМ ОХОПЛЕННЯ",
        "Лише список", "Тунелювати вибрані цілі",
        "Винятки", "Усе, крім списку",
        "Уся система", "Увесь трафік системи",
        "РІВЕНЬ DPI", "Миттєве перемикання при натисканні",
        { "Мін.", "Легкий", "Середній", "Сильний", "Дуже сильний", "Максимум" },
        "ЦІЛІ В ТУНЕЛІ (%d)", "ВИКЛЮЧЕНІ ЦІЛІ (%d)", "УСЯ СИСТЕМА",
        "Лише цей список", "Список не чіпати", "Увесь трафік активний",
        "Введіть домен для обходу (напр. discord.com)...",
        "Введіть домен для виключення...",
        "+ Додати", "+ Виключити",
        "Немає цілей для тунелювання",
        "Додайте домен вище або виберіть програму чи папку нижче.",
        "Немає виключених цілей",
        "Додайте сайт вище або програму нижче для виключення з тунелю.",
        "Увесь трафік системи тунелюється",
        "Усі програми та сайти відкриваються безпосередньо через вибраний рівень DPI.",
        "сайт", "app", "папка",
        "+ Програма", "+ Папка", "Видалити",
        "Автопідключення", "Автозапуск", "Згорнуто",
        "Перевіряти оновлення", "Встановлювати сам",
        "✓ Актуально", "Пошук...", "Оновлення...",
        "▶  Старт", "■  Стоп",
        "Відкрити вікно", "Старт", "Стоп", "Вихід",
        "Виберіть програму", "Виберіть програму для виключення",
        "Виберіть папку:", "Виберіть папку для виключення:"
    }
};

static inline AppLangId ParseLangCode(const char* code) {
    if (code && code[0]) {
        for (int i = 0; i < LANG_ID_COUNT; ++i) {
            if (strcasecmp(code, g_locales[i].code) == 0) return (AppLangId)i;
        }
    }
    const char* envLang = getenv("LC_ALL");
    if (!envLang || !envLang[0]) envLang = getenv("LC_MESSAGES");
    if (!envLang || !envLang[0]) envLang = getenv("LANG");
    if (envLang && envLang[0]) {
        for (int i = 0; i < LANG_ID_COUNT; ++i) {
            size_t clen = strlen(g_locales[i].code);
            if (strncasecmp(envLang, g_locales[i].code, clen) == 0 &&
                (envLang[clen] == '\0' || envLang[clen] == '_' || envLang[clen] == '-' || envLang[clen] == '.')) {
                return (AppLangId)i;
            }
        }
    }
    return LANG_ID_EN;
}
