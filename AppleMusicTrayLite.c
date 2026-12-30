/*
 * AppleMusicTrayLite - Lightweight native Windows 11 tray companion for Apple Music
 *
 * Behavior:
 *  - Official Apple Music close button (X): untouched (really closes Apple Music).
 *  - Official Apple Music minimize button (_): minimizes to system tray (SW_HIDE).
 *  - Tray icon: extracted directly from official AppleMusic.exe at current DPI.
 *  - No custom hover card (relies on Windows 11 built-in notification/SMTC media card).
 *  - MiniPlayer opened from tray: transparently masks hidden main window, sends Ctrl+Shift+M,
 *    hides main window back to tray, removes MiniPlayer from taskbar, keeps MiniPlayer on top.
 *  - MiniPlayer opened from main window: automatically hides main window to tray, removes
 *    MiniPlayer from taskbar, keeps MiniPlayer on top.
 *  - MiniPlayer minimized or closed: closes MiniPlayer and restores main window from tray.
 */

#define _WIN32_WINNT 0x0A00
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <wchar.h>
#include <string.h>
#include <stdarg.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <appmodel.h>
#include <objbase.h>
#include <tlhelp32.h>
#include <dwmapi.h>

/* GDI+ flat C API declarations (avoids C++-only gdiplus.h) */
typedef int GpStatus;
typedef struct GpGraphics GpGraphics;
typedef struct GpImage GpImage;
typedef struct GpBitmap GpBitmap;
typedef struct GpBrush GpBrush;
typedef struct GpSolidFill GpSolidFill;
typedef struct GpPen GpPen;
typedef struct GpFontFamily GpFontFamily;
typedef struct GpFont GpFont;
typedef struct GpStringFormat GpStringFormat;
typedef struct GpPath GpPath;
typedef float REAL;
typedef struct { REAL X, Y, Width, Height; } RectF;
typedef struct { REAL X, Y; } PointF;
typedef struct {
    UINT32 GdiplusVersion;
    void *DebugEventCallback;
    BOOL SuppressBackgroundThread;
    BOOL SuppressExternalCodecs;
} GdiplusStartupInput;

GpStatus WINAPI GdiplusStartup(ULONG_PTR*, const GdiplusStartupInput*, void*);
void WINAPI GdiplusShutdown(ULONG_PTR);
GpStatus WINAPI GdipCreateFromHDC(HDC, GpGraphics**);
GpStatus WINAPI GdipCreateBitmapFromScan0(int, int, int, int, void*, GpBitmap**);
GpStatus WINAPI GdipGetImageGraphicsContext(GpImage*, GpGraphics**);
GpStatus WINAPI GdipDisposeImage(GpImage*);
GpStatus WINAPI GdipGraphicsClear(GpGraphics*, DWORD);
GpStatus WINAPI GdipDeleteGraphics(GpGraphics*);
GpStatus WINAPI GdipSetSmoothingMode(GpGraphics*, int);
GpStatus WINAPI GdipSetTextRenderingHint(GpGraphics*, int);
GpStatus WINAPI GdipCreateSolidFill(DWORD, GpSolidFill**);
GpStatus WINAPI GdipDeleteBrush(GpBrush*);
GpStatus WINAPI GdipCreatePen1(DWORD, REAL, int, GpPen**);
GpStatus WINAPI GdipDeletePen(GpPen*);
GpStatus WINAPI GdipDrawLine(GpGraphics*, GpPen*, REAL, REAL, REAL, REAL);
GpStatus WINAPI GdipDrawLines(GpGraphics*, GpPen*, const PointF*, int);
GpStatus WINAPI GdipCreatePath(int, GpPath**);
GpStatus WINAPI GdipDeletePath(GpPath*);
GpStatus WINAPI GdipAddPathArc(GpPath*, REAL, REAL, REAL, REAL, REAL, REAL);
GpStatus WINAPI GdipClosePathFigure(GpPath*);
GpStatus WINAPI GdipFillPath(GpGraphics*, GpBrush*, GpPath*);
GpStatus WINAPI GdipCreateFontFamilyFromName(const WCHAR*, void*, GpFontFamily**);
GpStatus WINAPI GdipDeleteFontFamily(GpFontFamily*);
GpStatus WINAPI GdipCreateFont(const GpFontFamily*, REAL, int, int, GpFont**);
GpStatus WINAPI GdipDeleteFont(GpFont*);
GpStatus WINAPI GdipCreateStringFormat(int, LANGID, GpStringFormat**);
GpStatus WINAPI GdipDeleteStringFormat(GpStringFormat*);
GpStatus WINAPI GdipSetStringFormatAlign(GpStringFormat*, int);
GpStatus WINAPI GdipSetStringFormatLineAlign(GpStringFormat*, int);
GpStatus WINAPI GdipDrawString(GpGraphics*, const WCHAR*, int, const GpFont*, const RectF*, const GpStringFormat*, const GpBrush*);
GpStatus WINAPI GdipMeasureString(GpGraphics*, const WCHAR*, int, const GpFont*, const RectF*, const GpStringFormat*, RectF*, int*, int*);

#define APP_TITLE           L"Apple Music Tray Lite"
#define HOST_CLASS          L"AppleMusicTrayLiteHost"
#define MENU_CLASS          L"AppleMusicTrayLiteMenu"
#define TOAST_CLASS         L"AppleMusicTrayLiteToast"
#define MUTEX_NAME          L"Local\\AppleMusicTrayLite-v1"
#define HIDDEN_PROP         L"AppleMusicTrayLite.Hidden.v1"
#define APPLE_FAMILY        L"AppleInc.AppleMusicWin_nzyj5cx40ttqa"
#define APPLE_EXE_NAME      L"AppleMusic.exe"
#define APPLE_AUMID_LAUNCH  L"shell:AppsFolder\\AppleInc.AppleMusicWin_nzyj5cx40ttqa!App"
#define REG_RUN_KEY         L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define REG_RUN_APPROVED    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run"
#define REG_RUN_VALUE       L"AppleMusicTrayLite"

#define WM_TRAYICON         (WM_APP + 1)
#define WM_WAKE_LAUNCH      (WM_APP + 2)

#define TIMER_POLL          1
#define TIMER_MINI_WAIT     2
#define TIMER_TOAST         3

#define IDM_TOGGLE          101
#define IDM_OPEN_MINI       102
#define IDM_STARTUP         103
#define IDM_EXIT_TRAY       104
#define IDM_EXIT_BOTH       105

/* Global state */
static HWND g_host = NULL;
static UINT g_taskbarCreated = 0;
static NOTIFYICONDATAW g_nid;
static HICON g_trayIcon = NULL;
static BOOL g_trayReady = FALSE;
static ULONGLONG g_lastTrayClickTick = 0;

/* Main Apple Music window tracking */
static HWND g_mainHidden = NULL;
static DWORD g_mainHiddenPid = 0;
static HWND g_mainCached = NULL;
static DWORD g_mainCachedPid = 0;
static DWORD g_lastReactivationPid = 0;
static int g_reactPollDivider = 0;
static int g_idlePollTicks = 0;
static int g_restoreCooldown = 0;
static int g_hidePending = 0;
static int g_launchPending = 0;
static BOOL g_pendingMiniAfterLaunch = FALSE;

/* MiniPlayer tracking */
static HWND g_miniWnd = NULL;
static DWORD g_miniPid = 0;
static BOOL g_miniActive = FALSE;
static BOOL g_miniTabHidden = FALSE;
static BOOL g_miniOpenedFromTray = FALSE;
static int g_miniReturnToTrayTicks = 0;
static HWND g_miniClosingWnd = NULL;

/* MiniPlayer launch sequence (triggered from tray) */
static int g_miniWaitTicks = 0;
static BOOL g_miniKeySent = FALSE;
static BOOL g_miniMasked = FALSE;
static BOOL g_miniWasHidden = FALSE;
static BOOL g_miniHideRequested = FALSE;
static HWND g_miniMainWnd = NULL;
static DWORD g_miniMainPid = 0;

/* Exit coordination */
static BOOL g_quittingApple = FALSE;
static HWND g_closingWnd = NULL;
static DWORD g_closingPid = 0;
static int g_closingTicks = 0;
static int g_closingRetries = 0;
static BOOL g_closingFallbackSent = FALSE;

/* On-demand diagnostics (/debug only; zero I/O in normal mode) */
static BOOL g_debugLog = FALSE;
static HANDLE g_logFile = INVALID_HANDLE_VALUE;
static HWND g_lastUnknownAppleWnd = NULL;

/* ---------- Localization (follows Apple Music language) ---------- */

typedef enum {
    LANG_EN = 0,
    LANG_ZH_CN,
    LANG_ZH_TW,
    LANG_JA,
    LANG_KO,
    LANG_DE,
    LANG_FR,
    LANG_ES,
    LANG_IT,
    LANG_PT,
    LANG_RU,
    LANG_NL,
    LANG_PL,
    LANG_TR,
    LANG_VI,
    LANG_TH,
    LANG_UK,
    LANG_COUNT
} UiLangId;

typedef struct {
    LPCWSTR code;
    LPCWSTR fontName;
    LPCWSTR openApp;
    LPCWSTR hideMain;
    LPCWSTR showMain;
    LPCWSTR openMini;
    LPCWSTR showMini;
    LPCWSTR startup;
    LPCWSTR statusEnabled;
    LPCWSTR statusDisabled;
    LPCWSTR exitTray;
    LPCWSTR exitBoth;
    LPCWSTR errLaunch;
    LPCWSTR errNotInstalled;
    LPCWSTR errMini;
    LPCWSTR errStartup;
    LPCWSTR msgAlreadyRunning;
    LPCWSTR msgRunningBg;
} UiStrings;

static const UiStrings g_uiStrings[LANG_COUNT] = {
    /* LANG_EN */
    {
        L"en", L"Segoe UI",
        L"Open Apple Music",
        L"Hide Main Window",
        L"Show Main Window",
        L"Open MiniPlayer",
        L"Show MiniPlayer",
        L"Start Tool at Startup",
        L"Enabled",
        L"Disabled",
        L"Exit Tool",
        L"Quit Apple Music",
        L"Unable to launch Apple Music. Please make sure the official version is installed from the Microsoft Store.",
        L"Apple Music from the Microsoft Store was not found. Please install the official version from the Microsoft Store first.",
        L"Could not open MiniPlayer automatically. Please play a song in Apple Music first or press Ctrl+Shift+M.",
        L"Unable to update the startup setting.",
        L"AppleMusicTrayLite is already running. Please exit the current instance before launching with /debug to generate a diagnostic log.",
        L"AppleMusicTrayLite is running in the background"
    },
    /* LANG_ZH_CN */
    {
        L"zh-CN", L"Microsoft YaHei UI",
        L"打开 Apple Music",
        L"隐藏主窗口",
        L"显示主窗口",
        L"打开迷你播放程序",
        L"显示迷你播放程序",
        L"工具随开机启动",
        L"已启用",
        L"已禁用",
        L"退出工具",
        L"退出 Apple Music",
        L"无法启动 Apple Music，请确认已从 Microsoft Store 安装官方版。",
        L"未检测到 Microsoft Store 版 Apple Music，请先从 Microsoft Store 安装官方版。",
        L"未能自动打开迷你播放程序，请先在 Apple Music 中播放一首歌曲或按 Ctrl+Shift+M。",
        L"无法更新开机启动设置。",
        L"AppleMusicTrayLite 已在运行。请先退出当前实例，再使用 /debug 启动以生成诊断日志。",
        L"AppleMusicTrayLite 已在后台运行"
    },
    /* LANG_ZH_TW */
    {
        L"zh-TW", L"Microsoft JhengHei UI",
        L"開啟 Apple Music",
        L"隱藏主視窗",
        L"顯示主視窗",
        L"開啟迷你播放器",
        L"顯示迷你播放器",
        L"工具隨開機啟動",
        L"已啟用",
        L"已停用",
        L"結束工具",
        L"結束 Apple Music",
        L"無法啟動 Apple Music，請確認已從 Microsoft Store 安裝官方版。",
        L"未偵測到 Microsoft Store 版 Apple Music，請先從 Microsoft Store 安裝官方版。",
        L"無法自動開啟迷你播放器，請先在 Apple Music 中播放一首歌曲或按 Ctrl+Shift+M。",
        L"無法更新開機啟動設定。",
        L"AppleMusicTrayLite 已在執行。請先結束目前的執行個體，再使用 /debug 啟動以產生診斷記錄。",
        L"AppleMusicTrayLite 已在背景執行"
    },
    /* LANG_JA */
    {
        L"ja", L"Yu Gothic UI",
        L"Apple Music を開く",
        L"メインウィンドウを隠す",
        L"メインウィンドウを表示",
        L"ミニプレーヤーを開く",
        L"ミニプレーヤーを表示",
        L"起動時にツールを開始",
        L"有効",
        L"無効",
        L"ツールを終了",
        L"Apple Music を終了",
        L"Apple Music を起動できませんでした。Microsoft Store から公式版がインストールされていることを確認してください。",
        L"Microsoft Store 版 Apple Music が見つかりません。先に Microsoft Store から公式版をインストールしてください。",
        L"ミニプレーヤーを自動で開けませんでした。先に Apple Music で曲を再生するか、Ctrl+Shift+M を押してください。",
        L"スタートアップ設定を更新できませんでした。",
        L"AppleMusicTrayLite はすでに実行中です。診断ログを生成するには、現在のインスタンスを終了してから /debug 付きで起動してください。",
        L"AppleMusicTrayLite はバックグラウンドで実行中です"
    },
    /* LANG_KO */
    {
        L"ko", L"Malgun Gothic",
        L"Apple Music 열기",
        L"메인 창 숨기기",
        L"메인 창 표시",
        L"미니 플레이어 열기",
        L"미니 플레이어 표시",
        L"부팅 시 도구 시작",
        L"사용",
        L"사용 안 함",
        L"도구 종료",
        L"Apple Music 종료",
        L"Apple Music을 실행할 수 없습니다. Microsoft Store에서 공식 앱이 설치되어 있는지 확인하세요.",
        L"Microsoft Store 버전 Apple Music을 찾을 수 없습니다. 먼저 Microsoft Store에서 공식 앱을 설치하세요.",
        L"미니 플레이어를 자동으로 열 수 없습니다. 먼저 Apple Music에서 노래를 재생하거나 Ctrl+Shift+M을 누르세요.",
        L"시작 프로그램 설정을 업데이트할 수 없습니다.",
        L"AppleMusicTrayLite가 이미 실행 중입니다. 진단 로그를 생성하려면 현재 인스턴스를 종료한 후 /debug 옵션으로 다시 실행하세요.",
        L"AppleMusicTrayLite가 백그라운드에서 실행 중입니다"
    },
    /* LANG_DE */
    {
        L"de", L"Segoe UI",
        L"Apple Music öffnen",
        L"Hauptfenster ausblenden",
        L"Hauptfenster anzeigen",
        L"MiniPlayer öffnen",
        L"MiniPlayer anzeigen",
        L"Tool beim Start ausführen",
        L"Aktiviert",
        L"Deaktiviert",
        L"Tool beenden",
        L"Apple Music beenden",
        L"Apple Music konnte nicht gestartet werden. Bitte stelle sicher, dass die offizielle Version aus dem Microsoft Store installiert ist.",
        L"Apple Music aus dem Microsoft Store wurde nicht gefunden. Bitte installiere zuerst die offizielle Version aus dem Microsoft Store.",
        L"Der MiniPlayer konnte nicht automatisch geöffnet werden. Spiele zuerst einen Titel in Apple Music ab oder drücke Strg+Umschalt+M.",
        L"Die Autostart-Einstellung konnte nicht aktualisiert werden.",
        L"AppleMusicTrayLite läuft bereits. Bitte beende die aktuelle Instanz und starte sie dann mit /debug, um ein Diagnoseprotokoll zu erstellen.",
        L"AppleMusicTrayLite läuft im Hintergrund"
    },
    /* LANG_FR */
    {
        L"fr", L"Segoe UI",
        L"Ouvrir Apple Music",
        L"Masquer la fenêtre principale",
        L"Afficher la fenêtre principale",
        L"Ouvrir le mini-lecteur",
        L"Afficher le mini-lecteur",
        L"Lancer l’outil au démarrage",
        L"Activé",
        L"Désactivé",
        L"Quitter l’outil",
        L"Quitter Apple Music",
        L"Impossible de lancer Apple Music. Veuillez vérifier que la version officielle est installée depuis le Microsoft Store.",
        L"Apple Music du Microsoft Store est introuvable. Veuillez d’abord installer la version officielle depuis le Microsoft Store.",
        L"Impossible d’ouvrir automatiquement le mini-lecteur. Lancez d’abord un morceau dans Apple Music ou appuyez sur Ctrl+Maj+M.",
        L"Impossible de mettre à jour le paramètre de démarrage.",
        L"AppleMusicTrayLite est déjà en cours d’exécution. Veuillez quitter l’instance actuelle avant de lancer avec /debug pour générer un journal de diagnostic.",
        L"AppleMusicTrayLite s’exécute en arrière-plan"
    },
    /* LANG_ES */
    {
        L"es", L"Segoe UI",
        L"Abrir Apple Music",
        L"Ocultar ventana principal",
        L"Mostrar ventana principal",
        L"Abrir minirreproductor",
        L"Mostrar minirreproductor",
        L"Iniciar herramienta al arrancar",
        L"Activado",
        L"Desactivado",
        L"Salir de la herramienta",
        L"Salir de Apple Music",
        L"No se pudo abrir Apple Music. Asegúrate de tener instalada la versión oficial desde Microsoft Store.",
        L"No se encontró Apple Music de Microsoft Store. Instala primero la versión oficial desde Microsoft Store.",
        L"No se pudo abrir el minirreproductor automáticamente. Reproduce una canción en Apple Music primero o pulsa Ctrl+Mayús+M.",
        L"No se pudo actualizar la configuración de inicio.",
        L"AppleMusicTrayLite ya se está ejecutando. Cierra la instancia actual antes de iniciar con /debug para generar un registro de diagnóstico.",
        L"AppleMusicTrayLite se está ejecutando en segundo plano"
    },
    /* LANG_IT */
    {
        L"it", L"Segoe UI",
        L"Apri Apple Music",
        L"Nascondi finestra principale",
        L"Mostra finestra principale",
        L"Apri Mini Player",
        L"Mostra Mini Player",
        L"Avvia strumento all’avvio",
        L"Attivato",
        L"Disattivato",
        L"Esci dallo strumento",
        L"Esci da Apple Music",
        L"Impossibile avviare Apple Music. Assicurati che la versione ufficiale sia installata da Microsoft Store.",
        L"Apple Music da Microsoft Store non trovato. Installa prima la versione ufficiale da Microsoft Store.",
        L"Impossibile aprire automaticamente il Mini Player. Riproduci prima un brano in Apple Music o premi Ctrl+Maiusc+M.",
        L"Impossibile aggiornare l’impostazione di avvio automatico.",
        L"AppleMusicTrayLite è già in esecuzione. Chiudi l’istanza corrente prima di avviare con /debug per generare un log di diagnostica.",
        L"AppleMusicTrayLite è in esecuzione in background"
    },
    /* LANG_PT */
    {
        L"pt", L"Segoe UI",
        L"Abrir Apple Music",
        L"Ocultar janela principal",
        L"Mostrar janela principal",
        L"Abrir Minirreprodutor",
        L"Mostrar Minirreprodutor",
        L"Iniciar ferramenta ao ligar",
        L"Ativado",
        L"Desativado",
        L"Sair da ferramenta",
        L"Sair do Apple Music",
        L"Não foi possível iniciar o Apple Music. Verifique se a versão oficial está instalada pela Microsoft Store.",
        L"Apple Music da Microsoft Store não encontrado. Instale primeiro a versão oficial pela Microsoft Store.",
        L"Não foi possível abrir o Minirreprodutor automaticamente. Reproduza uma música no Apple Music primeiro ou pressione Ctrl+Shift+M.",
        L"Não foi possível atualizar a configuração de inicialização.",
        L"O AppleMusicTrayLite já está em execução. Encerre a instância atual antes de iniciar com /debug para gerar o log de diagnóstico.",
        L"AppleMusicTrayLite está em execução em segundo plano"
    },
    /* LANG_RU */
    {
        L"ru", L"Segoe UI",
        L"Открыть Apple Music",
        L"Скрыть главное окно",
        L"Показать главное окно",
        L"Открыть мини-плеер",
        L"Показать мини-плеер",
        L"Запускать утилиту при старте",
        L"Включено",
        L"Отключено",
        L"Выйти из утилиты",
        L"Выйти из Apple Music",
        L"Не удалось запустить Apple Music. Убедитесь, что официальная версия установлена из Microsoft Store.",
        L"Apple Music из Microsoft Store не найден. Сначала установите официальную версию из Microsoft Store.",
        L"Не удалось автоматически открыть мини-плеер. Сначала воспроизведите трек в Apple Music или нажмите Ctrl+Shift+M.",
        L"Не удалось обновить настройку автозапуска.",
        L"AppleMusicTrayLite уже запущен. Сначала закройте текущий экземпляр, затем запустите с параметром /debug для создания журнала диагностики.",
        L"AppleMusicTrayLite работает в фоновом режиме"
    },
    /* LANG_NL */
    {
        L"nl", L"Segoe UI",
        L"Apple Music openen",
        L"Hoofdvenster verbergen",
        L"Hoofdvenster tonen",
        L"Minispeler openen",
        L"Minispeler tonen",
        L"Hulpmiddel starten bij opstarten",
        L"Ingeschakeld",
        L"Uitgeschakeld",
        L"Hulpmiddel afsluiten",
        L"Apple Music afsluiten",
        L"Kan Apple Music niet starten. Controleer of de officiële versie via de Microsoft Store is geïnstalleerd.",
        L"Apple Music uit de Microsoft Store is niet gevonden. Installeer eerst de officiële versie via de Microsoft Store.",
        L"Kan de minispeler niet automatisch openen. Speel eerst een nummer af in Apple Music of druk op Ctrl+Shift+M.",
        L"Kan de opstartinstelling niet bijwerken.",
        L"AppleMusicTrayLite wordt al uitgevoerd. Sluit het huidige exemplaar af voordat je met /debug start om een diagnoselogboek te maken.",
        L"AppleMusicTrayLite wordt op de achtergrond uitgevoerd"
    },
    /* LANG_PL */
    {
        L"pl", L"Segoe UI",
        L"Otwórz Apple Music",
        L"Ukryj główne okno",
        L"Pokaż główne okno",
        L"Otwórz miniodtwarzacz",
        L"Pokaż miniodtwarzacz",
        L"Uruchamiaj narzędzie przy starcie",
        L"Włączone",
        L"Wyłączone",
        L"Zamknij narzędzie",
        L"Zamknij Apple Music",
        L"Nie można uruchomić Apple Music. Upewnij się, że oficjalna wersja jest zainstalowana ze sklepu Microsoft Store.",
        L"Nie znaleziono Apple Music ze sklepu Microsoft Store. Najpierw zainstaluj oficjalną wersję ze sklepu Microsoft Store.",
        L"Nie udało się automatycznie otworzyć miniodtwarzacza. Najpierw odtwórz utwór w Apple Music lub naciśnij Ctrl+Shift+M.",
        L"Nie można zaktualizować ustawienia autostartu.",
        L"AppleMusicTrayLite jest już uruchomiony. Najpierw zamknij bieżącą instancję, a następnie uruchom z parametrem /debug, aby utworzyć dziennik diagnostyczny.",
        L"AppleMusicTrayLite działa w tle"
    },
    /* LANG_TR */
    {
        L"tr", L"Segoe UI",
        L"Apple Music’i Aç",
        L"Ana Pencereyi Gizle",
        L"Ana Pencereyi Göster",
        L"Mini Çalar’ı Aç",
        L"Mini Çalar’ı Göster",
        L"Başlangıçta Aracı Çalıştır",
        L"Etkin",
        L"Devre dışı",
        L"Aracı Kapat",
        L"Apple Music’ten Çık",
        L"Apple Music başlatılamadı. Lütfen resmi sürümün Microsoft Store’dan yüklü olduğundan emin olun.",
        L"Microsoft Store sürümü Apple Music bulunamadı. Lütfen önce Microsoft Store’dan resmi sürümü yükleyin.",
        L"Mini Çalar otomatik olarak açılamadı. Lütfen önce Apple Music’te bir şarkı çalın veya Ctrl+Shift+M tuşlarına basın.",
        L"Başlangıç ayarı güncellenemedi.",
        L"AppleMusicTrayLite zaten çalışıyor. Tanılama günlüğü oluşturmak için önce mevcut örneği kapatın ve /debug ile başlatın.",
        L"AppleMusicTrayLite arka planda çalışıyor"
    },
    /* LANG_VI */
    {
        L"vi", L"Segoe UI",
        L"Mở Apple Music",
        L"Ẩn cửa sổ chính",
        L"Hiện cửa sổ chính",
        L"Mở MiniPlayer",
        L"Hiện MiniPlayer",
        L"Khởi chạy công cụ khi bật máy",
        L"Đã bật",
        L"Đã tắt",
        L"Thoát công cụ",
        L"Thoát Apple Music",
        L"Không thể khởi chạy Apple Music. Vui lòng đảm bảo phiên bản chính thức đã được cài đặt từ Microsoft Store.",
        L"Không tìm thấy Apple Music từ Microsoft Store. Vui lòng cài đặt phiên bản chính thức từ Microsoft Store trước.",
        L"Không thể tự động mở MiniPlayer. Vui lòng phát một bài hát trong Apple Music trước hoặc nhấn Ctrl+Shift+M.",
        L"Không thể cập nhật cài đặt khởi động cùng Windows.",
        L"AppleMusicTrayLite đang chạy. Vui lòng thoát phiên bản hiện tại trước khi chạy với /debug để tạo nhật ký chẩn đoán.",
        L"AppleMusicTrayLite đang chạy trong nền"
    },
    /* LANG_TH */
    {
        L"th", L"Leelawadee UI",
        L"เปิด Apple Music",
        L"ซ่อนหน้าต่างหลัก",
        L"แสดงหน้าต่างหลัก",
        L"เปิดเครื่องเล่นขนาดเล็ก",
        L"แสดงเครื่องเล่นขนาดเล็ก",
        L"เริ่มเครื่องมือเมื่อเปิดเครื่อง",
        L"เปิดใช้งาน",
        L"ปิดใช้งาน",
        L"ออกจากเครื่องมือ",
        L"ออกจาก Apple Music",
        L"ไม่สามารถเปิด Apple Music ได้ โปรดตรวจสอบว่าได้ติดตั้งเวอร์ชันทางการจาก Microsoft Store แล้ว",
        L"ไม่พบ Apple Music จาก Microsoft Store โปรดติดตั้งเวอร์ชันทางการจาก Microsoft Store ก่อน",
        L"ไม่สามารถเปิดเครื่องเล่นขนาดเล็กโดยอัตโนมัติได้ โปรดเล่นเพลงใน Apple Music ก่อนหรือกด Ctrl+Shift+M",
        L"ไม่สามารถอัปเดตการตั้งค่าการเริ่มต้นระบบได้",
        L"AppleMusicTrayLite กำลังทำงานอยู่ โปรดออกจากอินสแตนซ์ปัจจุบันก่อนเริ่มด้วย /debug เพื่อสร้างบันทึกการวินิจฉัย",
        L"AppleMusicTrayLite กำลังทำงานในพื้นหลัง"
    },
    /* LANG_UK */
    {
        L"uk", L"Segoe UI",
        L"Відкрити Apple Music",
        L"Сховати головне вікно",
        L"Показати головне вікно",
        L"Відкрити мініпрогравач",
        L"Показати мініпрогравач",
        L"Запускати утиліту під час запуску",
        L"Увімкнено",
        L"Вимкнено",
        L"Вийти з утиліти",
        L"Вийти з Apple Music",
        L"Не вдалося запустити Apple Music. Переконайтеся, що офіційну версію встановлено з Microsoft Store.",
        L"Apple Music із Microsoft Store не знайдено. Спочатку встановіть офіційну версію з Microsoft Store.",
        L"Не вдалося автоматично відкрити мініпрогравач. Спочатку відтворіть трек в Apple Music або натисніть Ctrl+Shift+M.",
        L"Не вдалося оновити налаштування автозапуску.",
        L"AppleMusicTrayLite уже запущено. Спочатку закрийте поточний екземпляр, а потім запустіть із параметром /debug для створення журналу діагностики.",
        L"AppleMusicTrayLite працює у фоновому режимі"
    }
};

static UiLangId g_uiLang = LANG_EN;
static WCHAR g_uiLangTag[64] = L"en";
static LPCWSTR g_uiLangSrc = L"default";

static BOOL TagHasPrefixI(LPCWSTR tag, LPCWSTR prefix) {
    int n = lstrlenW(prefix);
    if (CompareStringOrdinal(tag, n, prefix, n, TRUE) != CSTR_EQUAL) return FALSE;
    WCHAR next = tag[n];
    return (next == 0 || next == L'-' || next == L'_');
}

static BOOL TagContainsSubtagI(LPCWSTR tag, LPCWSTR sub) {
    int subLen = lstrlenW(sub);
    for (LPCWSTR p = tag; *p; p++) {
        if ((p == tag || p[-1] == L'-' || p[-1] == L'_') &&
            CompareStringOrdinal(p, subLen, sub, subLen, TRUE) == CSTR_EQUAL) {
            WCHAR next = p[subLen];
            if (next == 0 || next == L'-' || next == L'_') return TRUE;
        }
    }
    return FALSE;
}

static BOOL MapLangTagToUiLang(LPCWSTR tag, UiLangId *outId) {
    if (!tag || !tag[0]) return FALSE;
    if (TagHasPrefixI(tag, L"zh")) {
        if (TagContainsSubtagI(tag, L"Hant") ||
            TagContainsSubtagI(tag, L"TW") ||
            TagContainsSubtagI(tag, L"HK") ||
            TagContainsSubtagI(tag, L"MO")) {
            *outId = LANG_ZH_TW;
        } else {
            *outId = LANG_ZH_CN;
        }
        return TRUE;
    }
    if (TagHasPrefixI(tag, L"en")) { *outId = LANG_EN; return TRUE; }
    if (TagHasPrefixI(tag, L"ja")) { *outId = LANG_JA; return TRUE; }
    if (TagHasPrefixI(tag, L"ko")) { *outId = LANG_KO; return TRUE; }
    if (TagHasPrefixI(tag, L"de")) { *outId = LANG_DE; return TRUE; }
    if (TagHasPrefixI(tag, L"fr")) { *outId = LANG_FR; return TRUE; }
    if (TagHasPrefixI(tag, L"es")) { *outId = LANG_ES; return TRUE; }
    if (TagHasPrefixI(tag, L"it")) { *outId = LANG_IT; return TRUE; }
    if (TagHasPrefixI(tag, L"pt")) { *outId = LANG_PT; return TRUE; }
    if (TagHasPrefixI(tag, L"ru")) { *outId = LANG_RU; return TRUE; }
    if (TagHasPrefixI(tag, L"nl")) { *outId = LANG_NL; return TRUE; }
    if (TagHasPrefixI(tag, L"pl")) { *outId = LANG_PL; return TRUE; }
    if (TagHasPrefixI(tag, L"tr")) { *outId = LANG_TR; return TRUE; }
    if (TagHasPrefixI(tag, L"vi")) { *outId = LANG_VI; return TRUE; }
    if (TagHasPrefixI(tag, L"th")) { *outId = LANG_TH; return TRUE; }
    if (TagHasPrefixI(tag, L"uk")) { *outId = LANG_UK; return TRUE; }
    return FALSE;
}

static ULONGLONG ReadBigEndianUInt(const BYTE *p, size_t n) {
    ULONGLONG v = 0;
    for (size_t i = 0; i < n; i++) {
        v = (v << 8) | (ULONGLONG)p[i];
    }
    return v;
}

static BOOL BplistReadCount(const BYTE *buf, size_t len, size_t *pos, BYTE lo, ULONGLONG *outCount) {
    if (lo < 0x0F) {
        *outCount = (ULONGLONG)lo;
        return TRUE;
    }
    if (*pos >= len) return FALSE;
    BYTE m = buf[(*pos)++];
    if ((m & 0xF0) != 0x10) return FALSE;
    size_t nBytes = (size_t)1u << (m & 0x0F);
    if (nBytes > 8 || *pos + nBytes > len) return FALSE;
    *outCount = ReadBigEndianUInt(buf + *pos, nBytes);
    *pos += nBytes;
    return TRUE;
}

static BOOL BplistGetObjectOffset(const BYTE *buf, size_t len, ULONGLONG offTableOff,
                                  ULONGLONG numObjects, size_t offSize, ULONGLONG idx, size_t *outOff) {
    if (idx >= numObjects || offSize == 0 || offSize > 8 || len < 32) return FALSE;
    ULONGLONG entryPos = offTableOff + idx * (ULONGLONG)offSize;
    if (entryPos + offSize > (ULONGLONG)(len - 32)) return FALSE;
    ULONGLONG objOff = ReadBigEndianUInt(buf + (size_t)entryPos, offSize);
    if (objOff >= offTableOff || objOff >= (ULONGLONG)len) return FALSE;
    *outOff = (size_t)objOff;
    return TRUE;
}

static BOOL BplistReadString(const BYTE *buf, size_t len, size_t off, WCHAR *out, int cap) {
    if (off >= len || cap <= 1) return FALSE;
    BYTE marker = buf[off++];
    BYTE hi = marker & 0xF0;
    ULONGLONG cnt = 0;
    if (!BplistReadCount(buf, len, &off, marker & 0x0F, &cnt)) return FALSE;
    if (hi == 0x50) { /* ASCII string */
        if (cnt > (ULONGLONG)(len - off)) return FALSE;
        int n = (cnt < (ULONGLONG)(cap - 1)) ? (int)cnt : (cap - 1);
        for (int i = 0; i < n; i++) out[i] = (WCHAR)buf[off + (size_t)i];
        out[n] = 0;
        return TRUE;
    }
    if (hi == 0x60) { /* UTF-16BE string */
        if (cnt > (ULONGLONG)((len - off) / 2)) return FALSE;
        int n = (cnt < (ULONGLONG)(cap - 1)) ? (int)cnt : (cap - 1);
        for (int i = 0; i < n; i++) {
            out[i] = (WCHAR)(((WORD)buf[off + (size_t)i * 2] << 8) | buf[off + (size_t)i * 2 + 1]);
        }
        out[n] = 0;
        return TRUE;
    }
    return FALSE;
}

static BOOL ParseBplistLanguage(const BYTE *buf, size_t len, UiLangId *outId, WCHAR *outTag, int tagCap) {
    if (len < 40 || memcmp(buf, "bplist00", 8) != 0) return FALSE;
    const BYTE *trailer = buf + len - 32;
    size_t offSize = trailer[6];
    size_t refSize = trailer[7];
    ULONGLONG numObjects = ReadBigEndianUInt(trailer + 8, 8);
    ULONGLONG topObject = ReadBigEndianUInt(trailer + 16, 8);
    ULONGLONG offTableOff = ReadBigEndianUInt(trailer + 24, 8);
    if (offSize == 0 || offSize > 8 || refSize == 0 || refSize > 8) return FALSE;
    if (numObjects == 0 || numObjects > 1024 || offTableOff >= (ULONGLONG)(len - 32)) return FALSE;

    size_t topOff = 0;
    if (!BplistGetObjectOffset(buf, len, offTableOff, numObjects, offSize, topObject, &topOff)) return FALSE;
    if (topOff >= len || (buf[topOff] & 0xF0) != 0xD0) return FALSE; /* Root must be dict */

    size_t pos = topOff + 1;
    ULONGLONG dictCount = 0;
    if (!BplistReadCount(buf, len, &pos, buf[topOff] & 0x0F, &dictCount)) return FALSE;
    if (dictCount == 0 || dictCount > 256) return FALSE;
    if (pos + (size_t)(dictCount * 2 * (ULONGLONG)refSize) > (size_t)offTableOff) return FALSE;

    ULONGLONG langValRef = (ULONGLONG)-1;
    ULONGLONG localeValRef = (ULONGLONG)-1;
    for (ULONGLONG i = 0; i < dictCount; i++) {
        ULONGLONG kRef = ReadBigEndianUInt(buf + pos + (size_t)(i * refSize), refSize);
        ULONGLONG vRef = ReadBigEndianUInt(buf + pos + (size_t)((dictCount + i) * refSize), refSize);
        size_t kOff = 0;
        WCHAR key[64];
        if (BplistGetObjectOffset(buf, len, offTableOff, numObjects, offSize, kRef, &kOff) &&
            BplistReadString(buf, len, kOff, key, ARRAYSIZE(key))) {
            if (lstrcmpW(key, L"AppleLanguages") == 0) langValRef = vRef;
            else if (lstrcmpW(key, L"AppleLocale") == 0) localeValRef = vRef;
        }
    }

    /* Prefer AppleLanguages array (exact priority order used by Apple Music) */
    if (langValRef != (ULONGLONG)-1) {
        size_t arrOff = 0;
        if (BplistGetObjectOffset(buf, len, offTableOff, numObjects, offSize, langValRef, &arrOff) &&
            arrOff < len && (buf[arrOff] & 0xF0) == 0xA0) {
            size_t apos = arrOff + 1;
            ULONGLONG arrCount = 0;
            if (BplistReadCount(buf, len, &apos, buf[arrOff] & 0x0F, &arrCount) &&
                arrCount <= 64 &&
                apos + (size_t)(arrCount * (ULONGLONG)refSize) <= (size_t)offTableOff) {
                for (ULONGLONG i = 0; i < arrCount; i++) {
                    ULONGLONG elemRef = ReadBigEndianUInt(buf + apos + (size_t)(i * refSize), refSize);
                    size_t elemOff = 0;
                    WCHAR tag[64];
                    if (BplistGetObjectOffset(buf, len, offTableOff, numObjects, offSize, elemRef, &elemOff) &&
                        BplistReadString(buf, len, elemOff, tag, ARRAYSIZE(tag))) {
                        UiLangId id;
                        if (MapLangTagToUiLang(tag, &id)) {
                            *outId = id;
                            lstrcpynW(outTag, tag, tagCap);
                            return TRUE;
                        }
                    }
                }
            }
        }
    }

    /* Fallback to AppleLocale string if AppleLanguages absent/unmatched */
    if (localeValRef != (ULONGLONG)-1) {
        size_t locOff = 0;
        WCHAR tag[64];
        if (BplistGetObjectOffset(buf, len, offTableOff, numObjects, offSize, localeValRef, &locOff) &&
            BplistReadString(buf, len, locOff, tag, ARRAYSIZE(tag))) {
            UiLangId id;
            if (MapLangTagToUiLang(tag, &id)) {
                *outId = id;
                lstrcpynW(outTag, tag, tagCap);
                return TRUE;
            }
        }
    }
    return FALSE;
}

static BOOL ParseXmlPlistLanguage(const char *xml, UiLangId *outId, WCHAR *outTag, int tagCap) {
    const char *keys[2] = { "<key>AppleLanguages</key>", "<key>AppleLocale</key>" };
    for (int k = 0; k < 2; k++) {
        const char *p = strstr(xml, keys[k]);
        if (!p) continue;
        p += lstrlenA(keys[k]);
        const char *end = (k == 0) ? strstr(p, "</array>") : NULL;
        while ((p = strstr(p, "<string>")) != NULL) {
            if (end && p > end) break;
            p += 8;
            const char *close = strstr(p, "</string>");
            if (!close || (end && close > end)) break;
            int slen = (int)(close - p);
            if (slen > 0 && slen < 63) {
                WCHAR tag[64];
                int n = MultiByteToWideChar(CP_UTF8, 0, p, slen, tag, ARRAYSIZE(tag) - 1);
                if (n > 0) {
                    tag[n] = 0;
                    UiLangId id;
                    if (MapLangTagToUiLang(tag, &id)) {
                        *outId = id;
                        lstrcpynW(outTag, tag, tagCap);
                        return TRUE;
                    }
                }
            }
            p = close + 9;
            if (k == 1) break;
        }
    }
    return FALSE;
}

static BOOL DetectFromAppleMusicPlist(UiLangId *outId, WCHAR *outTag, int tagCap) {
    WCHAR localApp[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, ARRAYSIZE(localApp));
    if (!n || n >= ARRAYSIZE(localApp)) return FALSE;

    WCHAR plistPath[MAX_PATH + 160];
    wsprintfW(plistPath,
              L"%s\\Packages\\%s\\LocalCache\\Roaming\\Apple Computer\\Preferences\\AppleMusic.exe.plist",
              localApp, APPLE_FAMILY);

    HANDLE hf = CreateFileW(plistPath, GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return FALSE;

    LARGE_INTEGER fsz;
    BOOL ok = FALSE;
    if (GetFileSizeEx(hf, &fsz) && fsz.QuadPart > 0 && fsz.QuadPart <= 65536) {
        DWORD sz = (DWORD)fsz.QuadPart;
        BYTE *buf = (BYTE*)HeapAlloc(GetProcessHeap(), 0, (size_t)sz + 1);
        if (buf) {
            DWORD got = 0;
            if (ReadFile(hf, buf, sz, &got, NULL) && got > 0) {
                buf[got] = 0;
                if (got >= 8 && memcmp(buf, "bplist00", 8) == 0) {
                    ok = ParseBplistLanguage(buf, (size_t)got, outId, outTag, tagCap);
                } else {
                    ok = ParseXmlPlistLanguage((const char*)buf, outId, outTag, tagCap);
                }
            }
            HeapFree(GetProcessHeap(), 0, buf);
        }
    }
    CloseHandle(hf);
    return ok;
}

static BOOL DetectFromWindowsPreferredLanguages(UiLangId *outId, WCHAR *outTag, int tagCap) {
    /* First: exact ordered list in Windows Settings -> Language & region -> Preferred languages */
    HKEY k = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\International\\User Profile", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        WCHAR buf[512];
        DWORD type = 0, cb = sizeof(buf) - sizeof(WCHAR) * 2;
        if (RegQueryValueExW(k, L"Languages", NULL, &type, (LPBYTE)buf, &cb) == ERROR_SUCCESS &&
            type == REG_MULTI_SZ && cb >= sizeof(WCHAR)) {
            buf[cb / sizeof(WCHAR)] = 0;
            buf[cb / sizeof(WCHAR) + 1] = 0;
            for (LPCWSTR p = buf; *p; p += lstrlenW(p) + 1) {
                UiLangId id;
                if (MapLangTagToUiLang(p, &id)) {
                    *outId = id;
                    lstrcpynW(outTag, p, tagCap);
                    RegCloseKey(k);
                    return TRUE;
                }
            }
        }
        RegCloseKey(k);
    }

    /* Second: Windows MUI user preferred UI languages */
    ULONG numLangs = 0, bufChars = 0;
    if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &numLangs, NULL, &bufChars) &&
        bufChars > 0 && bufChars <= 512) {
        WCHAR buf[512];
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &numLangs, buf, &bufChars)) {
            for (LPCWSTR p = buf; *p; p += lstrlenW(p) + 1) {
                UiLangId id;
                if (MapLangTagToUiLang(p, &id)) {
                    *outId = id;
                    lstrcpynW(outTag, p, tagCap);
                    return TRUE;
                }
            }
        }
    }

    /* Third: User default UI language ID */
    WCHAR locName[LOCALE_NAME_MAX_LENGTH] = {0};
    if (LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), locName, ARRAYSIZE(locName), 0) > 0) {
        UiLangId id;
        if (MapLangTagToUiLang(locName, &id)) {
            *outId = id;
            lstrcpynW(outTag, locName, tagCap);
            return TRUE;
        }
    }
    return FALSE;
}

static void RefreshUiLanguage(void) {
    UiLangId id = LANG_EN;
    WCHAR tag[64] = L"en";
    if (DetectFromAppleMusicPlist(&id, tag, ARRAYSIZE(tag))) {
        g_uiLang = id;
        lstrcpynW(g_uiLangTag, tag, ARRAYSIZE(g_uiLangTag));
        g_uiLangSrc = L"plist";
    } else if (DetectFromWindowsPreferredLanguages(&id, tag, ARRAYSIZE(tag))) {
        g_uiLang = id;
        lstrcpynW(g_uiLangTag, tag, ARRAYSIZE(g_uiLangTag));
        g_uiLangSrc = L"win-pref";
    } else {
        g_uiLang = LANG_EN;
        lstrcpynW(g_uiLangTag, L"en", ARRAYSIZE(g_uiLangTag));
        g_uiLangSrc = L"fallback";
    }
}

static const UiStrings *GetUiStrings(void) {
    return &g_uiStrings[g_uiLang];
}

static void DebugLog(LPCWSTR fmt, ...) {
    if (!g_debugLog || g_logFile == INVALID_HANDLE_VALUE) return;

    SYSTEMTIME st;
    GetLocalTime(&st);

    WCHAR body[512];
    va_list args;
    va_start(args, fmt);
    wvsprintfW(body, fmt, args);
    va_end(args);

    WCHAR line[600];
    wsprintfW(line, L"[%02u:%02u:%02u.%03u] %s\r\n",
              st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, body);

    char utf8[1800];
    int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), NULL, NULL);
    if (n > 1) {
        DWORD written = 0;
        WriteFile(g_logFile, utf8, (DWORD)(n - 1), &written, NULL);
    }
}

static void InitDebugLog(void) {
    if (!g_debugLog) return;
    WCHAR tempDir[MAX_PATH], logPath[MAX_PATH];
    DWORD len = GetTempPathW(MAX_PATH, tempDir);
    if (!len || len >= MAX_PATH - 32) return;
    wsprintfW(logPath, L"%sAppleMusicTrayLite.log", tempDir);
    g_logFile = CreateFileW(logPath, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_logFile == INVALID_HANDLE_VALUE) return;

    /* Log sanitized environment summary (no personal paths or media titles) */
    WCHAR build[64] = L"unknown", dispVer[32] = L"unknown";
    DWORD ubr = 0, sz = 0, type = 0;
    HKEY k = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        sz = sizeof(build);
        RegQueryValueExW(k, L"CurrentBuild", NULL, &type, (LPBYTE)build, &sz);
        sz = sizeof(dispVer);
        RegQueryValueExW(k, L"DisplayVersion", NULL, &type, (LPBYTE)dispVer, &sz);
        sz = sizeof(ubr);
        RegQueryValueExW(k, L"UBR", NULL, &type, (LPBYTE)&ubr, &sz);
        RegCloseKey(k);
    }

    DWORD lightTheme = 1, transparency = 1;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        sz = sizeof(lightTheme);
        RegQueryValueExW(k, L"AppsUseLightTheme", NULL, &type, (LPBYTE)&lightTheme, &sz);
        sz = sizeof(transparency);
        RegQueryValueExW(k, L"EnableTransparency", NULL, &type, (LPBYTE)&transparency, &sz);
        RegCloseKey(k);
    }

    UINT32 pkgCount = 0, pkgBuf = 0;
    LONG pkgRc = GetPackagesByPackageFamily(APPLE_FAMILY, &pkgCount, NULL, &pkgBuf, NULL);
    UINT dpi = g_host ? GetDpiForWindow(g_host) : 96;

    DebugLog(L"=== AppleMusicTrayLite Debug Log ===");
    DebugLog(L"OS: Windows Build %s.%u (%s) | UILang=0x%04X | DPI=%u",
             build, (unsigned)ubr, dispVer, (unsigned)GetUserDefaultUILanguage(), (unsigned)dpi);
    DebugLog(L"Theme: AppsUseLightTheme=%u | EnableTransparency=%u",
             (unsigned)lightTheme, (unsigned)transparency);
    DebugLog(L"StorePackage: rc=%ld count=%u", (long)pkgRc, (unsigned)pkgCount);
    DebugLog(L"UiLanguage: resolved=%s (tag=%s, source=%s)",
             g_uiStrings[g_uiLang].code, g_uiLangTag, g_uiLangSrc);
}

static void CloseDebugLog(void) {
    if (g_logFile != INVALID_HANDLE_VALUE) {
        DebugLog(L"=== Exit ===");
        CloseHandle(g_logFile);
        g_logFile = INVALID_HANDLE_VALUE;
    }
}

/* ---------- Helpers ---------- */

static DWORD GetWindowPid(HWND w) {
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    return pid;
}

static BOOL IsAppleMusicWindow(HWND w) {
    if (!w || !IsWindow(w) || GetWindow(w, GW_OWNER) != NULL) return FALSE;
    DWORD pid = GetWindowPid(w);
    if (!pid) return FALSE;

    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return FALSE;

    BOOL ok = FALSE;
    UINT32 famLen = 256;
    WCHAR family[256];
    DWORD pathLen = 1024;
    WCHAR path[1024];

    if (GetPackageFamilyName(proc, &famLen, family) == ERROR_SUCCESS &&
        lstrcmpiW(family, APPLE_FAMILY) == 0 &&
        QueryFullProcessImageNameW(proc, 0, path, &pathLen)) {
        DWORD i = pathLen;
        while (i > 0 && path[i - 1] != L'\\') i--;
        ok = (lstrcmpiW(path + i, APPLE_EXE_NAME) == 0);
    }

    CloseHandle(proc);
    return ok;
}

static BOOL IsMiniPlayerTitle(HWND w) {
    WCHAR text[128] = {0};
    if (!w || !GetWindowTextW(w, text, ARRAYSIZE(text))) return FALSE;
    /* Fast path: main window title is "Apple Music" across localizations */
    if (lstrcmpiW(text, L"Apple Music") == 0) return FALSE;

    /* Normalize non-breaking hyphen/space used in some Apple Music localizations (e.g. ru/ro) */
    for (int i = 0; text[i]; i++) {
        if (text[i] == 0x2010 || text[i] == 0x2011) text[i] = L'-';
        else if (text[i] == 0x00A0) text[i] = L' ';
    }

    static const LPCWSTR kTitles[] = {
        L"MiniPlayer",          /* en-US, de, el, hr, id, sl, vi */
        L"Mini Player",         /* en-GB, en-AU, it */
        L"迷你播放程序",         /* zh-CN */
        L"迷你播放器",           /* zh-TW, zh-HK */
        L"迷你播放程式",         /* zh-Hant fallback */
        L"ミニプレーヤー",       /* ja */
        L"미니 플레이어",        /* ko */
        L"Mini-lecteur",        /* fr, fr-CA */
        L"Minirreproductor",    /* es */
        L"Mini reproductor",    /* es-419 */
        L"Minileitor",          /* pt-PT */
        L"Minirreprodutor",     /* pt-BR */
        L"Мини-плеер",          /* ru */
        L"Мініпрогравач",       /* uk */
        L"Mini Çalar",          /* tr */
        L"เครื่องเล่นขนาดเล็ก", /* th */
        L"Minispelare",         /* sv */
        L"Miniprehrávač",       /* sk */
        L"Mini-player",         /* ro */
        L"Miniodtwarzacz",      /* pl */
        L"Minispeler",          /* nl */
        L"Minispiller",         /* nb-NO */
        L"Pemain Mini",         /* ms */
        L"Mini lejátszó",       /* hu */
        L"मिनी प्लेयर",          /* hi */
        L"נגן מוקטן",           /* he */
        L"Minisoitin",          /* fi */
        L"Miniafspiller",       /* da */
        L"Minipřehrávač",       /* cs */
        L"Minireproductor",     /* ca */
        L"المشغل المصغّر"       /* ar */
    };
    for (size_t i = 0; i < ARRAYSIZE(kTitles); i++) {
        if (lstrcmpiW(text, kTitles[i]) == 0) return TRUE;
    }
    return FALSE;
}

static BOOL IsMiniValid(void) {
    return g_miniWnd &&
           IsWindow(g_miniWnd) &&
           GetWindowPid(g_miniWnd) == g_miniPid &&
           IsAppleMusicWindow(g_miniWnd) &&
           IsMiniPlayerTitle(g_miniWnd);
}

static BOOL IsMiniMainValid(void) {
    return g_miniMainWnd &&
           IsWindow(g_miniMainWnd) &&
           GetWindowPid(g_miniMainWnd) == g_miniMainPid &&
           IsAppleMusicWindow(g_miniMainWnd);
}

/* ---------- Theme & Startup ---------- */

/* Enable Windows 11 native Light/Dark popup menu styling to match Apple Music */
static void EnableSystemMenuTheme(void) {
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    typedef int (WINAPI *SetPreferredAppModeFn)(int);
    typedef void (WINAPI *FlushMenuThemesFn)(void);
    SetPreferredAppModeFn setMode = (SetPreferredAppModeFn)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    FlushMenuThemesFn flush = (FlushMenuThemesFn)GetProcAddress(ux, MAKEINTRESOURCEA(136));
    if (setMode) setMode(1); /* AllowDark: follow Windows system Light/Dark theme */
    if (flush) flush();
    FreeLibrary(ux);
}

static BOOL IsStartupDisabledByWindows(void) {
    HKEY ak = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN_APPROVED, 0, KEY_READ, &ak) != ERROR_SUCCESS) {
        return FALSE;
    }
    BYTE data[32] = {0};
    DWORD type = 0, cb = sizeof(data);
    BOOL blocked = FALSE;
    if (RegQueryValueExW(ak, REG_RUN_VALUE, NULL, &type, data, &cb) == ERROR_SUCCESS &&
        type == REG_BINARY && cb >= 1) {
        /* Windows marks Task Manager / Settings disabled entries with an odd first byte (e.g. 0x03). */
        blocked = ((data[0] & 1) != 0);
    }
    RegCloseKey(ak);
    return blocked;
}

static void ClearStartupApprovedFlag(void) {
    HKEY ak = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN_APPROVED, 0, KEY_SET_VALUE, &ak) == ERROR_SUCCESS) {
        RegDeleteValueW(ak, REG_RUN_VALUE);
        RegCloseKey(ak);
    }
}

/* Startup entry passes /silent so Windows login keeps tray ready without popping Apple Music. */
static int StartupSetting(int setMode) {
    HKEY k = NULL;
    REGSAM access = (setMode < 0) ? KEY_READ : (KEY_READ | KEY_WRITE);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN_KEY, 0, access, &k) != ERROR_SUCCESS) return -1;

    WCHAR exePath[512];
    DWORD len = GetModuleFileNameW(NULL, exePath, 512);
    int result = -1;

    if (len > 0 && len < 500) {
        WCHAR cmd[540];
        wsprintfW(cmd, L"\"%s\" /silent", exePath);

        if (setMode < 0) {
            WCHAR existing[540] = {0};
            DWORD type = 0, cb = sizeof(existing);
            if (RegQueryValueExW(k, REG_RUN_VALUE, NULL, &type, (LPBYTE)existing, &cb) == ERROR_SUCCESS &&
                type == REG_SZ) {
                result = (lstrcmpiW(existing, cmd) == 0 && !IsStartupDisabledByWindows()) ? 1 : 0;
            } else {
                result = 0;
            }
        } else if (setMode > 0) {
            DWORD cb = (DWORD)((lstrlenW(cmd) + 1) * sizeof(WCHAR));
            if (RegSetValueExW(k, REG_RUN_VALUE, 0, REG_SZ, (const BYTE*)cmd, cb) == ERROR_SUCCESS) {
                ClearStartupApprovedFlag();
                result = 1;
            }
        } else {
            LONG rc = RegDeleteValueW(k, REG_RUN_VALUE);
            ClearStartupApprovedFlag();
            result = (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND) ? 0 : -1;
        }
    }

    RegCloseKey(k);
    return result;
}

/* ---------- Official Apple Music Icon Extraction ---------- */

static BOOL GetOfficialAppleMusicExePath(WCHAR *outPath, DWORD cap) {
    outPath[0] = 0;

    UINT32 count = 0, bufLen = 0;
    LONG rc = GetPackagesByPackageFamily(APPLE_FAMILY, &count, NULL, &bufLen, NULL);
    if (rc == ERROR_INSUFFICIENT_BUFFER && count > 0 && bufLen > 0 && count <= 32 && bufLen <= 8192) {
        PWSTR names[32];
        WCHAR buf[8192];
        if (GetPackagesByPackageFamily(APPLE_FAMILY, &count, names, &bufLen, buf) == ERROR_SUCCESS) {
            for (UINT32 i = 0; i < count; i++) {
                UINT32 pathLen = cap;
                WCHAR pkgPath[512];
                if (pathLen > 512) pathLen = 512;
                if (GetPackagePathByFullName(names[i], &pathLen, pkgPath) == ERROR_SUCCESS) {
                    if ((DWORD)(lstrlenW(pkgPath) + 1 + lstrlenW(APPLE_EXE_NAME)) < cap) {
                        wsprintfW(outPath, L"%s\\%s", pkgPath, APPLE_EXE_NAME);
                        if (GetFileAttributesW(outPath) != INVALID_FILE_ATTRIBUTES) return TRUE;
                    }
                }
            }
        }
    }

    /* Fallback: if Apple Music is already running, read its process image path */
    HWND w = g_mainHidden ? g_mainHidden : g_mainCached;
    if (w && IsWindow(w)) {
        DWORD pid = GetWindowPid(w);
        HANDLE proc = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : NULL;
        if (proc) {
            DWORD len = cap;
            BOOL ok = QueryFullProcessImageNameW(proc, 0, outPath, &len);
            CloseHandle(proc);
            if (ok && GetFileAttributesW(outPath) != INVALID_FILE_ATTRIBUTES) return TRUE;
        }
    }

    outPath[0] = 0;
    return FALSE;
}

static HICON LoadAppleMusicTrayIcon(void) {
    UINT dpi = GetDpiForWindow(g_host);
    if (!dpi) dpi = 96;
    int sz = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
    if (sz < 16) sz = 16;

    WCHAR exePath[512];
    if (GetOfficialAppleMusicExePath(exePath, 512)) {
        HICON icon = NULL;
        UINT iconId = 0;
        if (PrivateExtractIconsW(exePath, 0, sz, sz, &icon, &iconId, 1, LR_DEFAULTCOLOR) >= 1 && icon) {
            return icon;
        }
        HICON smallIcon = NULL, largeIcon = NULL;
        if (ExtractIconExW(exePath, 0, &largeIcon, &smallIcon, 1) >= 1) {
            if (smallIcon) {
                if (largeIcon) DestroyIcon(largeIcon);
                return smallIcon;
            }
            if (largeIcon) return largeIcon;
        }
    }

    return CopyIcon(LoadIconW(NULL, IDI_APPLICATION));
}

static void RefreshTrayIcon(void) {
    HICON oldIcon = g_trayIcon;
    g_trayIcon = LoadAppleMusicTrayIcon();

    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_host;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = g_trayIcon;
    lstrcpynW(g_nid.szTip, APP_TITLE, ARRAYSIZE(g_nid.szTip));

    g_trayReady = Shell_NotifyIconW(NIM_ADD, &g_nid);
    if (!g_trayReady) {
        g_trayReady = Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    }
    if (oldIcon) DestroyIcon(oldIcon);
    DebugLog(L"Tray icon added/refreshed: ok=%d", (int)g_trayReady);
}

static void RemoveTrayIcon(void) {
    if (g_trayReady) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_trayReady = FALSE;
        DebugLog(L"Tray icon removed");
    }
    if (g_trayIcon) {
        DestroyIcon(g_trayIcon);
        g_trayIcon = NULL;
    }
}

/* ---------- Window Discovery & Hide / Restore ---------- */

static BOOL CALLBACK ScanMainProc(HWND w, LPARAM lp) {
    (void)lp;
    if ((IsWindowVisible(w) || GetPropW(w, HIDDEN_PROP) != NULL) &&
        IsAppleMusicWindow(w) &&
        !IsMiniPlayerTitle(w)) {
        g_mainCached = w;
        g_mainCachedPid = GetWindowPid(w);
        return FALSE;
    }
    return TRUE;
}

static HWND FindMainWindow(void) {
    if (g_mainHidden &&
        IsWindow(g_mainHidden) &&
        GetWindowPid(g_mainHidden) == g_mainHiddenPid &&
        IsAppleMusicWindow(g_mainHidden)) {
        return g_mainHidden;
    }
    g_mainHidden = NULL;
    g_mainHiddenPid = 0;

    if (g_mainCached &&
        IsWindow(g_mainCached) &&
        GetWindowPid(g_mainCached) == g_mainCachedPid &&
        IsWindowVisible(g_mainCached) &&
        IsAppleMusicWindow(g_mainCached) &&
        !IsMiniPlayerTitle(g_mainCached)) {
        return g_mainCached;
    }
    g_mainCached = NULL;
    g_mainCachedPid = 0;

    HWND fg = GetForegroundWindow();
    if (fg && IsAppleMusicWindow(fg) && !IsMiniPlayerTitle(fg)) {
        g_mainCached = fg;
        g_mainCachedPid = GetWindowPid(fg);
        return fg;
    }

    EnumWindows(ScanMainProc, 0);
    if (g_mainCached && GetPropW(g_mainCached, HIDDEN_PROP) != NULL) {
        g_mainHidden = g_mainCached;
        g_mainHiddenPid = g_mainCachedPid;
    }
    return g_mainCached;
}

static void HideMainWindow(HWND w) {
    if (!w || !IsAppleMusicWindow(w) || IsMiniPlayerTitle(w)) return;
    if (!IsWindowVisible(w)) {
        if (GetPropW(w, HIDDEN_PROP) != NULL) {
            g_mainHidden = w;
            g_mainHiddenPid = GetWindowPid(w);
            if (!g_trayReady) RefreshTrayIcon();
        }
        return;
    }
    if (g_mainHidden && g_mainHidden != w) return;
    if (!g_trayReady) RefreshTrayIcon();
    if (!g_trayReady) return;
    if (!SetPropW(w, HIDDEN_PROP, (HANDLE)1)) return;

    g_mainHidden = w;
    g_mainHiddenPid = GetWindowPid(w);
    g_hidePending = 5;

    if (!ShowWindowAsync(w, SW_HIDE)) {
        RemovePropW(w, HIDDEN_PROP);
        g_mainHidden = NULL;
        g_mainHiddenPid = 0;
        g_hidePending = 0;
        DebugLog(L"HideMainWindow FAILED hwnd=0x%p", (void*)w);
    } else {
        DebugLog(L"HideMainWindow hwnd=0x%p pid=%u", (void*)w, (unsigned)g_mainHiddenPid);
    }
}

static void RestoreMainWindow(void) {
    HWND w = FindMainWindow();
    if (!w) return;

    g_mainHidden = NULL;
    g_mainHiddenPid = 0;
    g_hidePending = 0;
    g_miniReturnToTrayTicks = 0;
    g_restoreCooldown = 12; /* ~1.4s grace so async restore isn't re-hidden immediately */

    int cmd = IsIconic(w) ? SW_RESTORE : SW_SHOW;
    BOOL ok = ShowWindowAsync(w, cmd);
    if (ok) {
        RemovePropW(w, HIDDEN_PROP);
    }
    SetForegroundWindow(w);
    DebugLog(L"RestoreMainWindow hwnd=0x%p cmd=%d ok=%d", (void*)w, cmd, (int)ok);
    if (!g_miniActive && g_miniWaitTicks == 0) {
        RemoveTrayIcon();
    }
}

/*
 * When Apple Music is hidden in the tray, clicking its pinned taskbar icon (or Start Menu)
 * spawns a short-lived secondary AppleMusic.exe (~350ms) to forward activation to the running
 * instance. Detecting that transient PID lets us restore the hidden main window seamlessly.
 */
static BOOL IsAppleMusicPid(DWORD pid) {
    if (!pid) return FALSE;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return FALSE;

    BOOL ok = FALSE;
    UINT32 famLen = 256;
    WCHAR family[256];
    if (GetPackageFamilyName(proc, &famLen, family) == ERROR_SUCCESS &&
        lstrcmpiW(family, APPLE_FAMILY) == 0) {
        ok = TRUE;
    }
    CloseHandle(proc);
    return ok;
}

static DWORD FindReactivationAppleMusicPid(DWORD primaryPid) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    DWORD foundPid = 0;

    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID != primaryPid &&
                pe.th32ProcessID != g_lastReactivationPid &&
                lstrcmpiW(pe.szExeFile, APPLE_EXE_NAME) == 0 &&
                IsAppleMusicPid(pe.th32ProcessID)) {
                foundPid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }

    CloseHandle(snap);
    return foundPid;
}
static BOOL IsAppleMusicStoreInstalled(void) {
    UINT32 count = 0, bufLen = 0;
    LONG rc = GetPackagesByPackageFamily(APPLE_FAMILY, &count, NULL, &bufLen, NULL);
    return ((rc == ERROR_INSUFFICIENT_BUFFER || rc == ERROR_SUCCESS) && count > 0);
}

static void LaunchAppleMusic(void) {
    if (FindMainWindow() || g_launchPending > 0) return;
    if (!IsAppleMusicStoreInstalled()) {
        RefreshUiLanguage();
        MessageBoxW(g_host, GetUiStrings()->errNotInstalled, APP_TITLE, MB_OK | MB_ICONWARNING);
        return;
    }
    HINSTANCE res = ShellExecuteW(g_host, L"open", L"explorer.exe", APPLE_AUMID_LAUNCH, NULL, SW_SHOWNORMAL);
    if ((ULONG_PTR)res > 32) {
        g_launchPending = 100; /* wait up to ~12s */
    } else {
        RefreshUiLanguage();
        MessageBoxW(g_host, GetUiStrings()->errLaunch, APP_TITLE, MB_OK | MB_ICONWARNING);
    }
}

/* ---------- MiniPlayer Management ---------- */

static BOOL SetTaskbarTab(HWND w, BOOL removeTab) {
    if (!w || !IsWindow(w)) return FALSE;
    ITaskbarList *tb = NULL;
    BOOL ok = FALSE;
    HRESULT hr = CoCreateInstance(&CLSID_TaskbarList, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskbarList, (void**)&tb);
    if (SUCCEEDED(hr) && tb) {
        if (SUCCEEDED(tb->lpVtbl->HrInit(tb))) {
            hr = removeTab ? tb->lpVtbl->DeleteTab(tb, w) : tb->lpVtbl->AddTab(tb, w);
            ok = SUCCEEDED(hr);
        }
        tb->lpVtbl->Release(tb);
    }
    return ok;
}

static BOOL CALLBACK ScanMiniProc(HWND w, LPARAM lp) {
    (void)lp;
    if (w == g_miniClosingWnd || w == g_mainHidden || w == g_mainCached || !IsWindowVisible(w)) return TRUE;
    /* Fast path: MiniPlayer shares PID with main AppleMusic.exe, and title check avoids OpenProcess on other apps */
    DWORD knownPid = g_mainHiddenPid ? g_mainHiddenPid : g_mainCachedPid;
    if (knownPid && GetWindowPid(w) != knownPid) return TRUE;
    if (IsMiniPlayerTitle(w) && IsAppleMusicWindow(w)) {
        g_miniWnd = w;
        g_miniPid = GetWindowPid(w);
        return FALSE;
    }
    if (g_debugLog && knownPid && w != g_mainHidden && w != g_mainCached &&
        w != g_lastUnknownAppleWnd && IsAppleMusicWindow(w)) {
        WCHAR t[128] = {0};
        GetWindowTextW(w, t, 128);
        g_lastUnknownAppleWnd = w;
        DebugLog(L"Unrecognized AppleMusic window hwnd=0x%p title=\"%s\"", (void*)w, t);
    }
    return TRUE;
}

static void RestoreMiniTab(void) {
    if (g_miniTabHidden && IsMiniValid()) {
        SetTaskbarTab(g_miniWnd, FALSE);
    }
    g_miniTabHidden = FALSE;
}

static void UnmaskMiniMain(void) {
    if (g_miniMasked && IsMiniMainValid()) {
        SetLayeredWindowAttributes(g_miniMainWnd, 0, 255, LWA_ALPHA);
        LONG_PTR ex = GetWindowLongPtrW(g_miniMainWnd, GWL_EXSTYLE);
        SetWindowLongPtrW(g_miniMainWnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
    }
    g_miniMasked = FALSE;
    g_miniWaitTicks = 0;
    KillTimer(g_host, TIMER_MINI_WAIT);
}

/*
 * Close MiniPlayer and pull main window back from tray.
 * Used when MiniPlayer was opened from the main window or when user explicitly restores main.
 */
static void CloseMiniAndRestoreMain(HWND miniToClose) {
    g_miniActive = FALSE;
    g_miniOpenedFromTray = FALSE;
    g_miniReturnToTrayTicks = 0;
    g_miniClosingWnd = miniToClose;

    RestoreMiniTab();

    g_miniWnd = NULL;
    g_miniPid = 0;

    /* Restore main window BEFORE closing MiniPlayer so Apple Music always stays alive */
    if (!g_quittingApple) {
        RestoreMainWindow();
    }

    if (miniToClose && IsWindow(miniToClose)) {
        PostMessageW(miniToClose, WM_CLOSE, 0, 0);
    }
}

/*
 * Close MiniPlayer and stay quietly in the system tray.
 * Used when MiniPlayer was opened directly from the tray menu while main window was hidden.
 */
static void CloseMiniToTray(HWND miniToClose) {
    g_miniActive = FALSE;
    g_miniOpenedFromTray = FALSE;
    g_miniClosingWnd = miniToClose;
    g_miniReturnToTrayTicks = 12; /* ~1.4s guard in case Apple Music tries to show main window */

    RestoreMiniTab();

    g_miniWnd = NULL;
    g_miniPid = 0;

    if (miniToClose && IsWindow(miniToClose)) {
        PostMessageW(miniToClose, WM_CLOSE, 0, 0);
    }

    HWND mainW = FindMainWindow();
    if (mainW) {
        if (IsWindowVisible(mainW)) {
            HideMainWindow(mainW);
        } else if (!g_trayReady) {
            RefreshTrayIcon();
        }
    }
}

static void MiniTick(void) {
    /* Clear ignored handle once the closing MiniPlayer is fully gone */
    if (g_miniClosingWnd && (!IsWindow(g_miniClosingWnd) || !IsWindowVisible(g_miniClosingWnd))) {
        g_miniClosingWnd = NULL;
    }

    /* Check if previously active MiniPlayer has disappeared (user clicked X on MiniPlayer) */
    if (g_miniActive) {
        if (!IsMiniValid() || !IsWindowVisible(g_miniWnd)) {
            HWND oldMini = g_miniWnd;
            BOOL fromTray = g_miniOpenedFromTray;
            g_miniActive = FALSE;
            g_miniOpenedFromTray = FALSE;
            g_miniWnd = NULL;
            g_miniPid = 0;
            g_miniTabHidden = FALSE;

            DebugLog(L"MiniPlayer closed (hwnd=0x%p fromTray=%d)", (void*)oldMini, (int)fromTray);
            if (!g_quittingApple && !g_closingWnd) {
                if (fromTray) {
                    /* Opened from tray -> return quietly to tray instead of popping main window */
                    g_miniReturnToTrayTicks = 12;
                    HWND mainW = FindMainWindow();
                    if (mainW && IsWindowVisible(mainW)) {
                        HideMainWindow(mainW);
                    } else if (mainW && !g_trayReady) {
                        RefreshTrayIcon();
                    }
                } else {
                    /* Opened from main window -> pull main window back from tray */
                    HWND mainW = FindMainWindow();
                    if (mainW && (mainW == g_mainHidden || !IsWindowVisible(mainW) || IsIconic(mainW))) {
                        RestoreMainWindow();
                    }
                }
                if (oldMini && IsWindow(oldMini)) {
                    g_miniClosingWnd = oldMini;
                    PostMessageW(oldMini, WM_CLOSE, 0, 0);
                }
            }
        } else if (IsIconic(g_miniWnd)) {
            /* User minimized MiniPlayer -> return to where MiniPlayer was opened from */
            if (g_miniOpenedFromTray) {
                DebugLog(L"MiniPlayer minimized (hwnd=0x%p fromTray=1) -> closing to tray", (void*)g_miniWnd);
                CloseMiniToTray(g_miniWnd);
            } else {
                DebugLog(L"MiniPlayer minimized (hwnd=0x%p fromTray=0) -> closing and restoring main", (void*)g_miniWnd);
                CloseMiniAndRestoreMain(g_miniWnd);
            }
            return;
        }
    }

    /* Discover newly opened MiniPlayer */
    if (!g_miniWnd || !IsMiniValid()) {
        g_miniWnd = NULL;
        g_miniPid = 0;
        EnumWindows(ScanMiniProc, 0);
    }

    if (g_miniWnd && IsWindowVisible(g_miniWnd)) {
        BOOL newlyAppeared = !g_miniActive;
        g_miniActive = TRUE;

        if (!g_miniTabHidden) {
            g_miniTabHidden = SetTaskbarTab(g_miniWnd, TRUE);
        }

        if (newlyAppeared) {
            WCHAR title[128] = {0};
            GetWindowTextW(g_miniWnd, title, 128);
            DebugLog(L"MiniPlayer appeared hwnd=0x%p title=\"%s\" tabHidden=%d fromTray=%d",
                     (void*)g_miniWnd, title, (int)g_miniTabHidden, (int)(g_miniWaitTicks > 0));
        }

        /*
         * If MiniPlayer was opened directly from main window (not via tray launch sequence),
         * mark origin as main window and hide the main window straight to tray immediately.
         */
        if (newlyAppeared && g_miniWaitTicks == 0 && !g_quittingApple) {
            g_miniOpenedFromTray = FALSE;
            HWND mainW = FindMainWindow();
            if (mainW && IsWindowVisible(mainW)) {
                HideMainWindow(mainW);
            }
        }
    }

    /* Handle tray-initiated MiniPlayer open sequence */
    if (g_miniWaitTicks == 0) return;

    if (g_miniWnd && IsWindowVisible(g_miniWnd)) {
        if (IsMiniMainValid() && IsWindowVisible(g_miniMainWnd)) {
            if (!g_miniHideRequested) {
                HideMainWindow(g_miniMainWnd);
                g_miniHideRequested = TRUE;
            }
            if (--g_miniWaitTicks > 0) return;
        }
        UnmaskMiniMain();
        return;
    }

    if (!IsMiniMainValid()) {
        g_miniOpenedFromTray = FALSE;
        UnmaskMiniMain();
        return;
    }

    if (!g_miniKeySent && GetForegroundWindow() == g_miniMainWnd) {
        INPUT in[6];
        ZeroMemory(in, sizeof(in));
        WORD keys[6] = { VK_CONTROL, VK_SHIFT, 'M', 'M', VK_SHIFT, VK_CONTROL };
        for (int i = 0; i < 6; i++) {
            in[i].type = INPUT_KEYBOARD;
            in[i].ki.wVk = keys[i];
            in[i].ki.dwFlags = (i >= 3) ? KEYEVENTF_KEYUP : 0;
        }
        g_miniKeySent = TRUE;
        if (SendInput(6, in, sizeof(INPUT)) != 6) {
            g_miniOpenedFromTray = FALSE;
            UnmaskMiniMain();
            return;
        }
    }

    if (--g_miniWaitTicks == 0) {
        g_miniOpenedFromTray = FALSE;
        UnmaskMiniMain();
        RefreshUiLanguage();
        MessageBoxW(g_host, GetUiStrings()->errMini, APP_TITLE, MB_OK | MB_ICONINFORMATION);
    }
}

static void OpenMiniPlayer(void) {
    if (g_miniWaitTicks > 0) return;

    if (!IsMiniValid()) {
        g_miniWnd = NULL;
        EnumWindows(ScanMiniProc, 0);
    }

    /* Already open: bring to front without forcing permanent topmost, keep taskbar tab hidden */
    if (g_miniWnd && IsMiniValid()) {
        g_miniActive = TRUE;
        if (IsIconic(g_miniWnd) || !IsWindowVisible(g_miniWnd)) {
            ShowWindowAsync(g_miniWnd, IsIconic(g_miniWnd) ? SW_RESTORE : SW_SHOW);
        }
        BringWindowToTop(g_miniWnd);
        SetForegroundWindow(g_miniWnd);
        g_miniTabHidden = SetTaskbarTab(g_miniWnd, TRUE);

        HWND mainW = FindMainWindow();
        if (mainW && IsWindowVisible(mainW)) {
            HideMainWindow(mainW);
        }
        return;
    }

    HWND mainW = FindMainWindow();
    if (!mainW) {
        g_pendingMiniAfterLaunch = TRUE;
        LaunchAppleMusic();
        return;
    }

    g_miniMainWnd = mainW;
    g_miniMainPid = GetWindowPid(mainW);
    g_miniWaitTicks = 60; /* up to 3s at 50ms interval */
    g_miniKeySent = FALSE;
    g_miniHideRequested = FALSE;
    g_miniWasHidden = (!IsWindowVisible(mainW) || mainW == g_mainHidden);
    g_miniOpenedFromTray = TRUE;

    /* Transparently mask hidden main window to prevent visual flash */
    if (g_miniWasHidden) {
        LONG_PTR ex = GetWindowLongPtrW(mainW, GWL_EXSTYLE);
        if (!(ex & WS_EX_LAYERED)) {
            SetWindowLongPtrW(mainW, GWL_EXSTYLE, ex | WS_EX_LAYERED);
            if (GetWindowLongPtrW(mainW, GWL_EXSTYLE) & WS_EX_LAYERED) {
                g_miniMasked = TRUE;
                if (!SetLayeredWindowAttributes(mainW, 0, 0, LWA_ALPHA)) {
                    SetWindowLongPtrW(mainW, GWL_EXSTYLE, ex);
                    g_miniMasked = FALSE;
                }
            }
        }
    }

    if (!SetTimer(g_host, TIMER_MINI_WAIT, 50, NULL)) {
        g_miniOpenedFromTray = FALSE;
        UnmaskMiniMain();
        return;
    }

    RestoreMainWindow();
    MiniTick();
}

/* ---------- Toggle & Exit ---------- */

static void ToggleMainWindow(void) {
    HWND w = FindMainWindow();
    if (!w) {
        if (IsMiniValid()) {
            SetForegroundWindow(g_miniWnd);
            return;
        }
        LaunchAppleMusic();
        return;
    }

    if (w == g_mainHidden || !IsWindowVisible(w) || IsIconic(w)) {
        /* If MiniPlayer is currently open, close it and restore main window cleanly */
        if (g_miniActive && IsMiniValid()) {
            CloseMiniAndRestoreMain(g_miniWnd);
        } else {
            RestoreMainWindow();
        }
    } else {
        HideMainWindow(w);
    }
}

static void QuitAppleMusic(void) {
    g_quittingApple = TRUE;
    g_pendingMiniAfterLaunch = FALSE;
    g_miniReturnToTrayTicks = 0;
    UnmaskMiniMain();
    RestoreMiniTab();

    if (g_closingWnd) return;

    HWND mainW = FindMainWindow();
    if (!IsMiniValid()) EnumWindows(ScanMiniProc, 0);
    HWND miniW = IsMiniValid() ? g_miniWnd : NULL;
    HWND target = mainW ? mainW : miniW;

    if (!target) {
        g_quittingApple = FALSE;
        g_closingRetries = 0;
        g_closingFallbackSent = FALSE;
        g_mainHidden = NULL;
        g_mainHiddenPid = 0;
        g_mainCached = NULL;
        g_mainCachedPid = 0;
        g_miniActive = FALSE;
        g_miniOpenedFromTray = FALSE;
        g_miniWnd = NULL;
        g_miniPid = 0;
        g_miniTabHidden = FALSE;
        g_lastReactivationPid = 0;
        RemoveTrayIcon();
        return;
    }

    if (miniW && miniW != target) {
        PostMessageW(miniW, WM_CLOSE, 0, 0);
    }
    if (PostMessageW(target, WM_CLOSE, 0, 0)) {
        if (mainW) RemovePropW(mainW, HIDDEN_PROP);
        g_mainHidden = NULL;
        g_mainHiddenPid = 0;
        g_hidePending = 0;
        g_miniActive = FALSE;
        g_miniOpenedFromTray = FALSE;
        g_closingWnd = target;
        g_closingPid = GetWindowPid(target);
        g_closingTicks = 40;
        g_closingFallbackSent = FALSE;
        DebugLog(L"QuitAppleMusic posted WM_CLOSE hwnd=0x%p pid=%u", (void*)target, (unsigned)g_closingPid);
    } else {
        g_quittingApple = FALSE;
        g_closingRetries = 0;
        DebugLog(L"QuitAppleMusic PostMessageW(WM_CLOSE) failed hwnd=0x%p", (void*)target);
    }
}

/* ---------- Win11 Fluent Context Menu ---------- */

typedef struct {
    UINT id;
    LPCWSTR text;
    LPCWSTR shortcut;
    LPCWSTR iconGlyph;
    BOOL isSep;
    BOOL checked;
    RECT rc;
} MenuItem;

static HWND g_menuWnd = NULL;
static MenuItem g_menuItems[8];
static int g_menuCount = 0;
static int g_menuHot = -1;
static int g_menuW = 0;
static int g_menuH = 0;
static UINT g_menuDpi = 96;
static BOOL g_menuDark = FALSE;
static BOOL g_menuMouseTracking = FALSE;

static BOOL IsSystemDarkMode(void) {
    HKEY k = NULL;
    DWORD val = 1, sz = sizeof(val), type = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"AppsUseLightTheme", NULL, &type, (LPBYTE)&val, &sz);
        RegCloseKey(k);
    }
    return (val == 0);
}

static int ScalePx(int px) {
    return MulDiv(px, (int)g_menuDpi, 96);
}

static void ExecuteMenuCommand(UINT cmd) {
    switch (cmd) {
    case IDM_TOGGLE:
        ToggleMainWindow();
        break;
    case IDM_OPEN_MINI:
        OpenMiniPlayer();
        break;
    case IDM_STARTUP:
        if (StartupSetting(StartupSetting(-1) != 1) < 0) {
            RefreshUiLanguage();
            MessageBoxW(g_host, GetUiStrings()->errStartup, APP_TITLE, MB_OK | MB_ICONWARNING);
        }
        break;
    case IDM_EXIT_TRAY:
        DestroyWindow(g_host);
        break;
    case IDM_EXIT_BOTH:
        g_closingRetries = 0;
        QuitAppleMusic();
        break;
    }
}

static void CloseCustomMenu(void) {
    if (g_menuWnd && IsWindow(g_menuWnd)) {
        DestroyWindow(g_menuWnd);
    }
    g_menuWnd = NULL;
    g_menuHot = -1;
    g_menuMouseTracking = FALSE;
}

static void AddRoundRectPath(GpPath *path, REAL x, REAL y, REAL w, REAL h, REAL r) {
    REAL d = r * 2.0f;
    GdipAddPathArc(path, x, y, d, d, 180.0f, 90.0f);
    GdipAddPathArc(path, x + w - d, y, d, d, 270.0f, 90.0f);
    GdipAddPathArc(path, x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    GdipAddPathArc(path, x, y + h - d, d, d, 90.0f, 90.0f);
    GdipClosePathFigure(path);
}

static void PaintCustomMenu(HWND w, HDC screenDC) {
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = g_menuW;
    bi.bmiHeader.biHeight = -g_menuH; /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    HDC memDC = CreateCompatibleDC(screenDC);
    HBITMAP bmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!memDC || !bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        if (memDC) DeleteDC(memDC);
        return;
    }

    HGDIOBJ oldBmp = SelectObject(memDC, bmp);
    ZeroMemory(bits, (size_t)g_menuW * (size_t)g_menuH * 4);

    GpBitmap *gdipBmp = NULL;
    GpGraphics *g = NULL;
    /* PixelFormat32bppPARGB (0x000E200B) for crisp anti-aliased Win11 Fluent rendering */
    if (GdipCreateBitmapFromScan0(g_menuW, g_menuH, g_menuW * 4, 0x000E200B, bits, &gdipBmp) == 0 &&
        gdipBmp && GdipGetImageGraphicsContext((GpImage*)gdipBmp, &g) == 0 && g) {
        GdipGraphicsClear(g, g_menuDark ? 0xFF242424 : 0xFFF9F9F9);
        GdipSetSmoothingMode(g, 4);      /* SmoothingModeAntiAlias */
        GdipSetTextRenderingHint(g, 3);  /* TextRenderingHintAntiAliasGridFit */

        GpFontFamily *fam = NULL, *iconFam = NULL;
        LPCWSTR uiFont = GetUiStrings()->fontName;
        if (!uiFont || GdipCreateFontFamilyFromName(uiFont, NULL, &fam) != 0 || !fam) {
            GdipCreateFontFamilyFromName(L"Segoe UI", NULL, &fam);
        }
        if (GdipCreateFontFamilyFromName(L"Segoe Fluent Icons", NULL, &iconFam) != 0 || !iconFam) {
            GdipCreateFontFamilyFromName(L"Segoe MDL2 Assets", NULL, &iconFam);
        }

        GpFont *fontMain = NULL, *fontShort = NULL, *fontIcon = NULL;
        if (fam) {
            GdipCreateFont(fam, (REAL)ScalePx(13), 0, 2 /* UnitPixel */, &fontMain);
            GdipCreateFont(fam, (REAL)ScalePx(12), 0, 2 /* UnitPixel */, &fontShort);
        }
        if (iconFam) {
            GdipCreateFont(iconFam, (REAL)ScalePx(14), 0, 2 /* UnitPixel */, &fontIcon);
        }

        GpStringFormat *fmtLeft = NULL, *fmtRight = NULL, *fmtCenter = NULL;
        GdipCreateStringFormat(0, 0, &fmtLeft);
        GdipCreateStringFormat(0, 0, &fmtRight);
        GdipCreateStringFormat(0, 0, &fmtCenter);
        if (fmtLeft)   { GdipSetStringFormatAlign(fmtLeft, 0);   GdipSetStringFormatLineAlign(fmtLeft, 1); }
        if (fmtRight)  { GdipSetStringFormatAlign(fmtRight, 2);  GdipSetStringFormatLineAlign(fmtRight, 1); }
        if (fmtCenter) { GdipSetStringFormatAlign(fmtCenter, 1); GdipSetStringFormatLineAlign(fmtCenter, 1); }

        DWORD textCol  = g_menuDark ? 0xF5F5F5F5 : 0xEB1A1A1A;
        DWORD shortCol = g_menuDark ? 0x98FFFFFF : 0x80000000;
        DWORD hoverCol = g_menuDark ? 0x16FFFFFF : 0x0E000000;
        DWORD sepCol   = g_menuDark ? 0x1FFFFFFF : 0x16000000;

        GpSolidFill *textBrush = NULL, *shortBrush = NULL, *hoverBrush = NULL;
        GpPen *sepPen = NULL, *checkPen = NULL;
        GdipCreateSolidFill(textCol, &textBrush);
        GdipCreateSolidFill(shortCol, &shortBrush);
        GdipCreateSolidFill(hoverCol, &hoverBrush);
        GdipCreatePen1(sepCol, 1.0f, 2, &sepPen);
        GdipCreatePen1(textCol, (REAL)ScalePx(14) / 10.0f, 2, &checkPen);

        int padX = ScalePx(12);
        int iconLeft = ScalePx(10);
        int iconW = ScalePx(20);
        int textLeft = ScalePx(36);

        for (int i = 0; i < g_menuCount; i++) {
            MenuItem *it = &g_menuItems[i];
            if (it->isSep) {
                if (sepPen) {
                    REAL sy = (REAL)(it->rc.top + it->rc.bottom) * 0.5f;
                    GdipDrawLine(g, sepPen, 0.0f, sy, (REAL)g_menuW, sy);
                }
                continue;
            }

            if (i == g_menuHot && hoverBrush) {
                GpPath *hp = NULL;
                if (GdipCreatePath(0, &hp) == 0 && hp) {
                    REAL hx = (REAL)ScalePx(4);
                    REAL hy = (REAL)it->rc.top + (REAL)ScalePx(1);
                    REAL hw = (REAL)(g_menuW - ScalePx(8));
                    REAL hh = (REAL)(it->rc.bottom - it->rc.top - ScalePx(2));
                    AddRoundRectPath(hp, hx, hy, hw, hh, (REAL)ScalePx(4));
                    GdipFillPath(g, (GpBrush*)hoverBrush, hp);
                    GdipDeletePath(hp);
                }
            }

            if (it->checked && checkPen) {
                REAL cy = (REAL)(it->rc.top + it->rc.bottom) * 0.5f;
                PointF pts[3] = {
                    { (REAL)ScalePx(14), cy },
                    { (REAL)ScalePx(18), cy + (REAL)ScalePx(4) },
                    { (REAL)ScalePx(25), cy - (REAL)ScalePx(4) }
                };
                GdipDrawLines(g, checkPen, pts, 3);
            } else if (it->iconGlyph && fontIcon && textBrush && fmtCenter) {
                RectF ir = {
                    (REAL)iconLeft,
                    (REAL)it->rc.top,
                    (REAL)iconW,
                    (REAL)(it->rc.bottom - it->rc.top)
                };
                GdipDrawString(g, it->iconGlyph, -1, fontIcon, &ir, fmtCenter, (GpBrush*)textBrush);
            }

            if (fontMain && textBrush && fmtLeft && it->text) {
                RectF tr = {
                    (REAL)textLeft,
                    (REAL)it->rc.top,
                    (REAL)(g_menuW - textLeft - padX),
                    (REAL)(it->rc.bottom - it->rc.top)
                };
                GdipDrawString(g, it->text, -1, fontMain, &tr, fmtLeft, (GpBrush*)textBrush);
            }

            if (fontShort && shortBrush && fmtRight && it->shortcut) {
                RectF sr = {
                    (REAL)textLeft,
                    (REAL)it->rc.top,
                    (REAL)(g_menuW - textLeft - padX),
                    (REAL)(it->rc.bottom - it->rc.top)
                };
                GdipDrawString(g, it->shortcut, -1, fontShort, &sr, fmtRight, (GpBrush*)shortBrush);
            }
        }

        if (checkPen)   GdipDeletePen(checkPen);
        if (sepPen)     GdipDeletePen(sepPen);
        if (hoverBrush) GdipDeleteBrush((GpBrush*)hoverBrush);
        if (shortBrush) GdipDeleteBrush((GpBrush*)shortBrush);
        if (textBrush)  GdipDeleteBrush((GpBrush*)textBrush);
        if (fmtCenter)  GdipDeleteStringFormat(fmtCenter);
        if (fmtRight)   GdipDeleteStringFormat(fmtRight);
        if (fmtLeft)    GdipDeleteStringFormat(fmtLeft);
        if (fontIcon)   GdipDeleteFont(fontIcon);
        if (fontShort)  GdipDeleteFont(fontShort);
        if (fontMain)   GdipDeleteFont(fontMain);
        if (iconFam)    GdipDeleteFontFamily(iconFam);
        if (fam)        GdipDeleteFontFamily(fam);
        GdipDeleteGraphics(g);
    }
    if (gdipBmp) GdipDisposeImage((GpImage*)gdipBmp);

    BitBlt(screenDC, 0, 0, g_menuW, g_menuH, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    (void)w;
}

static LRESULT CALLBACK MenuWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCCALCSIZE:
        return 0; /* Remove visible titlebar/border while keeping DWM frame for Acrylic */

    case WM_NCHITTEST:
        return HTCLIENT;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        PaintCustomMenu(w, dc);
        EndPaint(w, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        if (!g_menuMouseTracking) {
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, w, 0 };
            TrackMouseEvent(&tme);
            g_menuMouseTracking = TRUE;
        }
        int y = (short)HIWORD(lp);
        int hit = -1;
        for (int i = 0; i < g_menuCount; i++) {
            if (!g_menuItems[i].isSep && y >= g_menuItems[i].rc.top && y < g_menuItems[i].rc.bottom) {
                hit = i;
                break;
            }
        }
        if (hit != g_menuHot) {
            g_menuHot = hit;
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        g_menuMouseTracking = FALSE;
        if (g_menuHot != -1) {
            g_menuHot = -1;
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;

    case WM_LBUTTONUP: {
        int y = (short)HIWORD(lp);
        UINT cmd = 0;
        for (int i = 0; i < g_menuCount; i++) {
            if (!g_menuItems[i].isSep && y >= g_menuItems[i].rc.top && y < g_menuItems[i].rc.bottom) {
                cmd = g_menuItems[i].id;
                break;
            }
        }
        CloseCustomMenu();
        if (cmd) ExecuteMenuCommand(cmd);
        return 0;
    }

    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            CloseCustomMenu();
            return 0;
        }
        if (wp == VK_DOWN || wp == VK_UP) {
            int dir = (wp == VK_DOWN) ? 1 : -1;
            int idx = g_menuHot;
            for (int step = 0; step < g_menuCount; step++) {
                idx = (idx + dir + g_menuCount) % g_menuCount;
                if (!g_menuItems[idx].isSep) {
                    g_menuHot = idx;
                    InvalidateRect(w, NULL, FALSE);
                    break;
                }
            }
            return 0;
        }
        if (wp == VK_RETURN && g_menuHot >= 0 && g_menuHot < g_menuCount && !g_menuItems[g_menuHot].isSep) {
            UINT cmd = g_menuItems[g_menuHot].id;
            CloseCustomMenu();
            if (cmd) ExecuteMenuCommand(cmd);
            return 0;
        }
        break;

    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            CloseCustomMenu();
        }
        return 0;

    case WM_KILLFOCUS:
        CloseCustomMenu();
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static int MeasureMenuWidth(void) {
    int padX = ScalePx(12);
    int textLeft = ScalePx(36);
    int gap = ScalePx(24);
    int minW = ScalePx(220);
    int maxW = ScalePx(440);
    int bestW = ScalePx(260);

    HDC hdc = GetDC(NULL);
    if (!hdc) return ScalePx(284);

    GpGraphics *g = NULL;
    if (GdipCreateFromHDC(hdc, &g) == 0 && g) {
        GdipSetTextRenderingHint(g, 3);
        GpFontFamily *fam = NULL;
        LPCWSTR uiFont = GetUiStrings()->fontName;
        if (!uiFont || GdipCreateFontFamilyFromName(uiFont, NULL, &fam) != 0 || !fam) {
            GdipCreateFontFamilyFromName(L"Segoe UI", NULL, &fam);
        }
        GpFont *fontMain = NULL, *fontShort = NULL;
        if (fam) {
            GdipCreateFont(fam, (REAL)ScalePx(13), 0, 2 /* UnitPixel */, &fontMain);
            GdipCreateFont(fam, (REAL)ScalePx(12), 0, 2 /* UnitPixel */, &fontShort);
        }
        GpStringFormat *fmt = NULL;
        GdipCreateStringFormat(0, 0, &fmt);

        if (fontMain && fmt) {
            RectF layout = { 0.0f, 0.0f, 1000.0f, 100.0f };
            int measuredMax = 0;
            for (int i = 0; i < g_menuCount; i++) {
                MenuItem *it = &g_menuItems[i];
                if (it->isSep || !it->text) continue;
                RectF tb = {0}, sb = {0};
                int rowW = textLeft + padX;
                if (GdipMeasureString(g, it->text, -1, fontMain, &layout, fmt, &tb, NULL, NULL) == 0) {
                    rowW += (int)(tb.Width + 0.99f);
                }
                if (it->shortcut && fontShort &&
                    GdipMeasureString(g, it->shortcut, -1, fontShort, &layout, fmt, &sb, NULL, NULL) == 0) {
                    rowW += gap + (int)(sb.Width + 0.99f);
                }
                if (rowW > measuredMax) measuredMax = rowW;
            }
            if (measuredMax > 0) bestW = measuredMax + ScalePx(8);
        }

        if (fmt)       GdipDeleteStringFormat(fmt);
        if (fontShort) GdipDeleteFont(fontShort);
        if (fontMain)  GdipDeleteFont(fontMain);
        if (fam)       GdipDeleteFontFamily(fam);
        GdipDeleteGraphics(g);
    }

    ReleaseDC(NULL, hdc);
    if (bestW < minW) bestW = minW;
    if (bestW > maxW) bestW = maxW;
    return bestW;
}

static void ShowTrayMenu(void) {
    CloseCustomMenu();
    RefreshUiLanguage();

    POINT pt;
    GetCursorPos(&pt);

    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    RECT monRc = { 0, 0, 1920, 1080 };
    if (GetMonitorInfoW(mon, &mi)) monRc = mi.rcMonitor;

    g_menuDpi = GetDpiForWindow(g_host);
    if (!g_menuDpi) g_menuDpi = 96;
    g_menuDark = IsSystemDarkMode();

    const UiStrings *ui = GetUiStrings();
    HWND mainW = FindMainWindow();
    BOOL mainVisible = (mainW && mainW != g_mainHidden && IsWindowVisible(mainW) && !IsIconic(mainW));
    LPCWSTR toggleLabel = (!mainW && !IsMiniValid()) ? ui->openApp :
                          mainVisible ? ui->hideMain : ui->showMain;

    BOOL miniOpen = (g_miniActive && IsMiniValid());
    BOOL miniTopmost = (miniOpen && (GetWindowLongPtrW(g_miniWnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
    BOOL startupOn = (StartupSetting(-1) == 1);
    ZeroMemory(g_menuItems, sizeof(g_menuItems));
    int n = 0;
    g_menuItems[n++] = (MenuItem){ IDM_TOGGLE,    toggleLabel,   NULL,                                                L"\xE8A7", FALSE, FALSE,     {0} };
    if (!miniTopmost) {
        g_menuItems[n++] = (MenuItem){
            IDM_OPEN_MINI,
            miniOpen ? ui->showMini : ui->openMini,
            NULL,
            L"\xE944", FALSE, FALSE, {0}
        };
    }
    g_menuItems[n++] = (MenuItem){ 0,             NULL,          NULL,                                                NULL,      TRUE,  FALSE,     {0} };
    g_menuItems[n++] = (MenuItem){ IDM_STARTUP,   ui->startup,   startupOn ? ui->statusEnabled : ui->statusDisabled,  L"\xE713", FALSE, startupOn, {0} };
    g_menuItems[n++] = (MenuItem){ 0,             NULL,          NULL,                                                NULL,      TRUE,  FALSE,     {0} };
    g_menuItems[n++] = (MenuItem){ IDM_EXIT_TRAY, ui->exitTray,  NULL,                                                L"\xE711", FALSE, FALSE,     {0} };
    g_menuItems[n++] = (MenuItem){ IDM_EXIT_BOTH, ui->exitBoth,  NULL,                                                L"\xE7E8", FALSE, FALSE,     {0} };
    g_menuCount = n;

    int padY = ScalePx(4);
    int itemH = ScalePx(32);
    int sepH = ScalePx(9);
    g_menuW = MeasureMenuWidth();

    int y = padY;
    for (int i = 0; i < g_menuCount; i++) {
        int h = g_menuItems[i].isSep ? sepH : itemH;
        g_menuItems[i].rc = (RECT){ 0, y, g_menuW, y + h };
        y += h;
    }
    g_menuH = y + padY;

    /* Follow mouse cursor directly; flip only if it would overflow the monitor bounds */
    int x = pt.x;
    int posY = pt.y;
    if (posY + g_menuH > monRc.bottom) posY = pt.y - g_menuH;
    if (posY < monRc.top) posY = monRc.top;
    if (x + g_menuW > monRc.right) x = pt.x - g_menuW;
    if (x < monRc.left) x = monRc.left;

    /*
     * Pure WS_POPUP + Win11 rounded corners + solid Fluent surface with DWMWA_CLOAK
     * atomic reveal for zero flicker and consistent look across Windows 11 builds.
     */
    SetForegroundWindow(g_host);
    g_menuWnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        MENU_CLASS, L"",
        WS_POPUP,
        x, posY, g_menuW, g_menuH,
        g_host, NULL, GetModuleHandleW(NULL), NULL);

    if (!g_menuWnd) return;

    BOOL noTrans = TRUE;
    DwmSetWindowAttribute(g_menuWnd, 3 /* DWMWA_TRANSITIONS_FORCEDISABLED */, &noTrans, sizeof(noTrans));

    BOOL cloak = TRUE;
    DwmSetWindowAttribute(g_menuWnd, 13 /* DWMWA_CLOAK */, &cloak, sizeof(cloak));

    DWORD darkAttr = g_menuDark ? 1 : 0;
    HRESULT hrDark = DwmSetWindowAttribute(g_menuWnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkAttr, sizeof(darkAttr));

    DWORD corner = 2; /* DWMWCP_ROUND */
    HRESULT hrCorner = DwmSetWindowAttribute(g_menuWnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));

    DWORD borderCol = g_menuDark ? 0x003D3D3D : 0x00D6D6D6;
    DwmSetWindowAttribute(g_menuWnd, 34 /* DWMWA_BORDER_COLOR */, &borderCol, sizeof(borderCol));

    MARGINS m = { -1, -1, -1, -1 };
    HRESULT hrFrame = DwmExtendFrameIntoClientArea(g_menuWnd, &m);
    DebugLog(L"ShowTrayMenu lang=%s(%s) dark=%d miniOpen=%d miniTopmost=%d size=(%d,%d) pos=(%d,%d) hrDark=0x%08X hrCorner=0x%08X hrFrame=0x%08X",
             ui->code, g_uiLangSrc, (int)g_menuDark, (int)miniOpen, (int)miniTopmost, g_menuW, g_menuH, x, posY,
             (unsigned)hrDark, (unsigned)hrCorner, (unsigned)hrFrame);

    SetWindowPos(g_menuWnd, HWND_TOPMOST, x, posY, g_menuW, g_menuH, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    SetForegroundWindow(g_menuWnd);
    SetFocus(g_menuWnd);
    InvalidateRect(g_menuWnd, NULL, FALSE);
    UpdateWindow(g_menuWnd);
    DwmFlush();

    cloak = FALSE;
    DwmSetWindowAttribute(g_menuWnd, 13 /* DWMWA_CLOAK */, &cloak, sizeof(cloak));
}

/* ---------- Lightweight Non-Activating Startup Status Toast ---------- */

static HWND g_toastWnd = NULL;
static HICON g_toastIcon = NULL;
static int g_toastW = 0;
static int g_toastH = 0;
static UINT g_toastDpi = 96;
static BOOL g_toastDark = FALSE;
static LPCWSTR g_toastText = NULL;

static int ScaleToastPx(int px) {
    return MulDiv(px, (int)g_toastDpi, 96);
}

static void CloseStatusToast(void) {
    if (g_host) KillTimer(g_host, TIMER_TOAST);
    if (g_toastWnd && IsWindow(g_toastWnd)) {
        DestroyWindow(g_toastWnd);
    }
    g_toastWnd = NULL;
    if (g_toastIcon) {
        DestroyIcon(g_toastIcon);
        g_toastIcon = NULL;
    }
}

static void PaintStatusToast(HWND w, HDC screenDC) {
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = g_toastW;
    bi.bmiHeader.biHeight = -g_toastH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    HDC memDC = CreateCompatibleDC(screenDC);
    HBITMAP bmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!memDC || !bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        if (memDC) DeleteDC(memDC);
        return;
    }

    HGDIOBJ oldBmp = SelectObject(memDC, bmp);
    ZeroMemory(bits, (size_t)g_toastW * (size_t)g_toastH * 4);

    int padX = ScaleToastPx(14);
    int iconSz = ScaleToastPx(18);
    int gap = ScaleToastPx(10);
    int textLeft = padX + iconSz + gap;

    GpBitmap *gdipBmp = NULL;
    GpGraphics *g = NULL;
    if (GdipCreateBitmapFromScan0(g_toastW, g_toastH, g_toastW * 4, 0x000E200B, bits, &gdipBmp) == 0 &&
        gdipBmp && GdipGetImageGraphicsContext((GpImage*)gdipBmp, &g) == 0 && g) {
        GdipGraphicsClear(g, g_toastDark ? 0xFF242424 : 0xFFF9F9F9);
        GdipSetSmoothingMode(g, 4);
        GdipSetTextRenderingHint(g, 3);

        GpFontFamily *fam = NULL;
        LPCWSTR uiFont = GetUiStrings()->fontName;
        if (!uiFont || GdipCreateFontFamilyFromName(uiFont, NULL, &fam) != 0 || !fam) {
            GdipCreateFontFamilyFromName(L"Segoe UI", NULL, &fam);
        }
        GpFont *font = NULL;
        if (fam) {
            GdipCreateFont(fam, (REAL)ScaleToastPx(13), 0, 2 /* UnitPixel */, &font);
        }
        GpStringFormat *fmt = NULL;
        GdipCreateStringFormat(0, 0, &fmt);
        if (fmt) {
            GdipSetStringFormatAlign(fmt, 0);
            GdipSetStringFormatLineAlign(fmt, 1);
        }
        GpSolidFill *brush = NULL;
        GdipCreateSolidFill(g_toastDark ? 0xF5F5F5F5 : 0xEB1A1A1A, &brush);

        if (font && brush && fmt && g_toastText) {
            RectF tr = { (REAL)textLeft, 0.0f, (REAL)(g_toastW - textLeft - padX), (REAL)g_toastH };
            GdipDrawString(g, g_toastText, -1, font, &tr, fmt, (GpBrush*)brush);
        }

        if (brush) GdipDeleteBrush((GpBrush*)brush);
        if (fmt)   GdipDeleteStringFormat(fmt);
        if (font)  GdipDeleteFont(font);
        if (fam)   GdipDeleteFontFamily(fam);
        GdipDeleteGraphics(g);
    }
    if (gdipBmp) GdipDisposeImage((GpImage*)gdipBmp);

    if (g_toastIcon) {
        DrawIconEx(memDC, padX, (g_toastH - iconSz) / 2, g_toastIcon, iconSz, iconSz, 0, NULL, DI_NORMAL);
        /* Ensure opaque alpha across the DIB after GDI DrawIconEx */
        DWORD *px = (DWORD*)bits;
        size_t total = (size_t)g_toastW * (size_t)g_toastH;
        for (size_t i = 0; i < total; i++) px[i] |= 0xFF000000u;
    }

    BitBlt(screenDC, 0, 0, g_toastW, g_toastH, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    (void)w;
}

static LRESULT CALLBACK ToastWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCCALCSIZE:
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        PaintStatusToast(w, dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
        CloseStatusToast();
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static void ShowStatusToast(void) {
    CloseStatusToast();
    RefreshUiLanguage();

    g_toastDpi = GetDpiForWindow(g_host);
    if (!g_toastDpi) g_toastDpi = 96;
    g_toastDark = IsSystemDarkMode();
    g_toastText = GetUiStrings()->msgRunningBg;
    g_toastIcon = LoadAppleMusicTrayIcon();

    int padX = ScaleToastPx(14);
    int iconSz = ScaleToastPx(18);
    int gap = ScaleToastPx(10);
    int textW = ScaleToastPx(210);

    HDC hdc = GetDC(NULL);
    if (hdc) {
        GpGraphics *g = NULL;
        if (GdipCreateFromHDC(hdc, &g) == 0 && g) {
            GdipSetTextRenderingHint(g, 3);
            GpFontFamily *fam = NULL;
            LPCWSTR uiFont = GetUiStrings()->fontName;
            if (!uiFont || GdipCreateFontFamilyFromName(uiFont, NULL, &fam) != 0 || !fam) {
                GdipCreateFontFamilyFromName(L"Segoe UI", NULL, &fam);
            }
            GpFont *font = NULL;
            GpStringFormat *fmt = NULL;
            if (fam) GdipCreateFont(fam, (REAL)ScaleToastPx(13), 0, 2, &font);
            GdipCreateStringFormat(0, 0, &fmt);
            if (font && fmt && g_toastText) {
                RectF layout = { 0.0f, 0.0f, 1000.0f, 100.0f };
                RectF tb = {0};
                if (GdipMeasureString(g, g_toastText, -1, font, &layout, fmt, &tb, NULL, NULL) == 0) {
                    textW = (int)(tb.Width + 0.99f) + ScaleToastPx(6);
                }
            }
            if (fmt)  GdipDeleteStringFormat(fmt);
            if (font) GdipDeleteFont(font);
            if (fam)  GdipDeleteFontFamily(fam);
            GdipDeleteGraphics(g);
        }
        ReleaseDC(NULL, hdc);
    }

    g_toastW = padX + iconSz + gap + textW + padX;
    if (g_toastW < ScaleToastPx(220)) g_toastW = ScaleToastPx(220);
    if (g_toastW > ScaleToastPx(460)) g_toastW = ScaleToastPx(460);
    g_toastH = ScaleToastPx(44);

    POINT zeroPt = { 0, 0 };
    HMONITOR mon = MonitorFromPoint(zeroPt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    RECT monRc = { 0, 0, 1920, 1080 };
    RECT workRc = { 0, 0, 1920, 1040 };
    if (GetMonitorInfoW(mon, &mi)) {
        monRc = mi.rcMonitor;
        workRc = mi.rcWork;
    }

    int margin = ScaleToastPx(12);
    int x = workRc.right - g_toastW - margin;
    int posY = (workRc.top > monRc.top)
        ? (workRc.top + margin)
        : (workRc.bottom - g_toastH - margin);

    g_toastWnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        TOAST_CLASS, L"",
        WS_POPUP,
        x, posY, g_toastW, g_toastH,
        g_host, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_toastWnd) {
        CloseStatusToast();
        return;
    }

    BOOL noTrans = TRUE;
    DwmSetWindowAttribute(g_toastWnd, 3 /* DWMWA_TRANSITIONS_FORCEDISABLED */, &noTrans, sizeof(noTrans));
    BOOL cloak = TRUE;
    DwmSetWindowAttribute(g_toastWnd, 13 /* DWMWA_CLOAK */, &cloak, sizeof(cloak));
    DWORD darkAttr = g_toastDark ? 1 : 0;
    DwmSetWindowAttribute(g_toastWnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkAttr, sizeof(darkAttr));
    DWORD corner = 2; /* DWMWCP_ROUND */
    DwmSetWindowAttribute(g_toastWnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    DWORD borderCol = g_toastDark ? 0x003D3D3D : 0x00D6D6D6;
    DwmSetWindowAttribute(g_toastWnd, 34 /* DWMWA_BORDER_COLOR */, &borderCol, sizeof(borderCol));
    MARGINS m = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(g_toastWnd, &m);

    SetWindowPos(g_toastWnd, HWND_TOPMOST, x, posY, g_toastW, g_toastH,
                 SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE);
    InvalidateRect(g_toastWnd, NULL, FALSE);
    UpdateWindow(g_toastWnd);
    DwmFlush();

    cloak = FALSE;
    DwmSetWindowAttribute(g_toastWnd, 13 /* DWMWA_CLOAK */, &cloak, sizeof(cloak));
    SetTimer(g_host, TIMER_TOAST, 2500, NULL);
}

static LRESULT CALLBACK HostWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_taskbarCreated && msg == g_taskbarCreated) {
        g_miniTabHidden = FALSE;
        if (g_mainHidden != NULL || g_miniActive) {
            RefreshTrayIcon();
        }
        return 0;
    }

    switch (msg) {
    case WM_WAKE_LAUNCH:
        if (g_mainHidden != NULL || IsMiniValid()) {
            ToggleMainWindow();
        } else {
            ShowStatusToast();
        }
        return 0;

    case WM_TRAYICON:
        if (lp == WM_LBUTTONUP) {
            ULONGLONG now = GetTickCount64();
            if (now - g_lastTrayClickTick >= 350) {
                g_lastTrayClickTick = now;
                CloseCustomMenu();
                ToggleMainWindow();
            }
        } else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
            ShowTrayMenu();
        }
        return 0;

    case WM_TIMER:
        if (wp == TIMER_TOAST) {
            CloseStatusToast();
            return 0;
        }
        if (wp == TIMER_MINI_WAIT) {
            MiniTick();
            return 0;
        }
        if (wp == TIMER_POLL) {
            /* Handle Apple Music quit while keeping the tray companion alive in background */
            if (g_closingWnd) {
                if (!IsWindow(g_closingWnd) || GetWindowPid(g_closingWnd) != g_closingPid) {
                    g_closingWnd = NULL;
                    g_closingPid = 0;
                    g_closingTicks = 0;
                    g_closingFallbackSent = FALSE;

                    HWND rem = FindMainWindow();
                    if (!rem) {
                        if (!IsMiniValid()) EnumWindows(ScanMiniProc, 0);
                        rem = IsMiniValid() ? g_miniWnd : NULL;
                    }
                    if (rem && g_closingRetries < 3) {
                        g_closingRetries++;
                        QuitAppleMusic();
                    } else {
                        g_quittingApple = FALSE;
                        g_closingRetries = 0;
                        g_mainCached = NULL;
                        g_mainCachedPid = 0;
                        g_miniWnd = NULL;
                        g_miniPid = 0;
                        g_miniTabHidden = FALSE;
                        g_lastReactivationPid = 0;
                        RemoveTrayIcon();
                        DebugLog(L"QuitAppleMusic complete; tray tool stays active");
                    }
                    return 0;
                }
                if (g_closingTicks > 0 && --g_closingTicks == 0) {
                    g_closingWnd = NULL;
                    g_closingPid = 0;
                    g_quittingApple = FALSE;
                    g_closingRetries = 0;
                    g_closingFallbackSent = FALSE;
                    DebugLog(L"QuitAppleMusic timed out; tray tool stays active");
                } else if (g_closingTicks == 35 && !g_closingFallbackSent) {
                    /* Fallback if a hidden/iconic main window ignored WM_CLOSE */
                    g_closingFallbackSent = TRUE;
                    if (IsWindow(g_closingWnd) && !IsMiniPlayerTitle(g_closingWnd)) {
                        ShowWindowAsync(g_closingWnd, IsIconic(g_closingWnd) ? SW_RESTORE : SW_SHOW);
                        PostMessageW(g_closingWnd, WM_CLOSE, 0, 0);
                        DebugLog(L"QuitAppleMusic fallback restore+WM_CLOSE hwnd=0x%p", (void*)g_closingWnd);
                    }
                }
                return 0;
            }

            /* Handle post-launch wait */
            if (g_launchPending > 0) {
                HWND found = FindMainWindow();
                if (found) {
                    g_launchPending = 0;
                    if (g_pendingMiniAfterLaunch) {
                        g_pendingMiniAfterLaunch = FALSE;
                        OpenMiniPlayer();
                    }
                } else {
                    g_launchPending--;
                    if (g_launchPending == 0) g_pendingMiniAfterLaunch = FALSE;
                }
            }

            if (g_restoreCooldown > 0) g_restoreCooldown--;
            if (g_hidePending > 0) g_hidePending--;
            if (g_miniReturnToTrayTicks > 0) {
                g_miniReturnToTrayTicks--;
                HWND mw = FindMainWindow();
                if (mw && IsWindowVisible(mw)) {
                    HideMainWindow(mw);
                }
            }

            /* Validate hidden main window state */
            if (g_hidePending == 0 && g_mainHidden) {
                if (!IsWindow(g_mainHidden) || GetWindowPid(g_mainHidden) != g_mainHiddenPid) {
                    g_mainHidden = NULL;
                    g_mainHiddenPid = 0;
                } else if (IsWindowVisible(g_mainHidden)) {
                    RemovePropW(g_mainHidden, HIDDEN_PROP);
                    g_mainHidden = NULL;
                    g_mainHiddenPid = 0;
                }
            }

            /* Sync tray icon visibility: show ONLY when minimized to tray or MiniPlayer is active */
            HWND mainW = NULL;
            if (!g_mainHidden && !g_mainCached && !g_miniWnd && g_launchPending == 0) {
                /* When Apple Music is not running, scan lazily every ~600ms (5 ticks) */
                if (++g_idlePollTicks < 5) return 0;
                g_idlePollTicks = 0;
            } else {
                g_idlePollTicks = 0;
            }
            mainW = FindMainWindow();
            BOOL appleAlive = (mainW != NULL || IsMiniValid());
            if (!appleAlive) {
                if (g_trayReady) RemoveTrayIcon();
                g_miniActive = FALSE;
                g_miniOpenedFromTray = FALSE;
                g_miniReturnToTrayTicks = 0;
                g_miniWnd = NULL;
                g_miniPid = 0;
                g_miniTabHidden = FALSE;
                g_lastReactivationPid = 0;
                return 0;
            }

            if (g_mainHidden != NULL || g_miniActive || g_miniWaitTicks > 0) {
                if (!g_trayReady) RefreshTrayIcon();
            } else {
                if (g_trayReady) RemoveTrayIcon();
            }

            /* If hidden in tray, detect pinned taskbar / Start Menu reactivation (~240ms cadence) */
            if (g_mainHidden && g_mainHiddenPid) {
                if ((++g_reactPollDivider & 1) == 0) {
                    DWORD reactPid = FindReactivationAppleMusicPid(g_mainHiddenPid);
                    if (reactPid) {
                        DebugLog(L"Reactivation process detected pid=%u (primary=%u)",
                                 (unsigned)reactPid, (unsigned)g_mainHiddenPid);
                        g_lastReactivationPid = reactPid;
                        if (g_miniActive && IsMiniValid()) {
                            CloseMiniAndRestoreMain(g_miniWnd);
                        } else {
                            RestoreMainWindow();
                        }
                        return 0;
                    }
                }
            } else {
                g_reactPollDivider = 0;
            }

            /* Poll MiniPlayer state when not in fast wait timer */
            if (g_miniWaitTicks == 0) {
                MiniTick();
            }

            /* Minimize main window -> hide directly to tray */
            if (g_restoreCooldown == 0 && g_miniWaitTicks == 0 && !g_quittingApple) {
                mainW = FindMainWindow();
                if (mainW && IsIconic(mainW) && IsWindowVisible(mainW)) {
                    HideMainWindow(mainW);
                }
            }
            return 0;
        }
        break;

    case WM_CLOSE:
        DestroyWindow(w);
        return 0;

    case WM_DESTROY:
        CloseCustomMenu();
        CloseStatusToast();
        UnmaskMiniMain();
        RestoreMiniTab();
        KillTimer(w, TIMER_POLL);
        KillTimer(w, TIMER_MINI_WAIT);
        if (!g_quittingApple && g_mainHidden) {
            RestoreMainWindow();
        }
        RemoveTrayIcon();
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(w, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmdLine, int show) {
    (void)prev;
    (void)show;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    EnableSystemMenuTheme();
    RefreshUiLanguage();

    BOOL silentStart = (cmdLine && wcsstr(cmdLine, L"/silent") != NULL);
    g_debugLog = (cmdLine && wcsstr(cmdLine, L"/debug") != NULL);

    HANDLE mutex = CreateMutexW(NULL, FALSE, MUTEX_NAME);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        if (g_debugLog) {
            MessageBoxW(NULL, GetUiStrings()->msgAlreadyRunning, APP_TITLE, MB_OK | MB_ICONINFORMATION);
        } else if (!silentStart) {
            HWND existing = FindWindowW(HOST_CLASS, APP_TITLE);
            if (existing) PostMessageW(existing, WM_WAKE_LAUNCH, 0, 0);
        }
        return 0;
    }

    HRESULT hrCo = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    ULONG_PTR gdiplusToken = 0;
    GdiplusStartupInput gdiplusIn = { 1, NULL, FALSE, FALSE };
    GdiplusStartup(&gdiplusToken, &gdiplusIn, NULL);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = HostWndProc;
    wc.hInstance = inst;
    wc.lpszClassName = HOST_CLASS;

    WNDCLASSEXW mwc;
    ZeroMemory(&mwc, sizeof(mwc));
    mwc.cbSize = sizeof(mwc);
    mwc.lpfnWndProc = MenuWndProc;
    mwc.hInstance = inst;
    mwc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    mwc.lpszClassName = MENU_CLASS;
    RegisterClassExW(&mwc);

    WNDCLASSEXW twc;
    ZeroMemory(&twc, sizeof(twc));
    twc.cbSize = sizeof(twc);
    twc.lpfnWndProc = ToastWndProc;
    twc.hInstance = inst;
    twc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    twc.lpszClassName = TOAST_CLASS;
    RegisterClassExW(&twc);

    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (!RegisterClassExW(&wc)) {
        if (gdiplusToken) GdiplusShutdown(gdiplusToken);
        if (SUCCEEDED(hrCo)) CoUninitialize();
        CloseHandle(mutex);
        return 1;
    }

    g_host = CreateWindowExW(WS_EX_TOOLWINDOW, HOST_CLASS, APP_TITLE, 0,
                             0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!g_host) {
        if (gdiplusToken) GdiplusShutdown(gdiplusToken);
        if (SUCCEEDED(hrCo)) CoUninitialize();
        CloseHandle(mutex);
        return 2;
    }

    InitDebugLog();
    DebugLog(L"Started silent=%d", (int)silentStart);

    if (!silentStart && !IsAppleMusicStoreInstalled() && !FindMainWindow()) {
        DebugLog(L"Microsoft Store Apple Music not detected; exiting");
        MessageBoxW(NULL, GetUiStrings()->errNotInstalled, APP_TITLE, MB_OK | MB_ICONWARNING);
        DestroyWindow(g_host);
        CloseDebugLog();
        if (gdiplusToken) GdiplusShutdown(gdiplusToken);
        if (SUCCEEDED(hrCo)) CoUninitialize();
        CloseHandle(mutex);
        return 0;
    }

    if (!SetTimer(g_host, TIMER_POLL, 120, NULL)) {
        DestroyWindow(g_host);
        CloseDebugLog();
        if (gdiplusToken) GdiplusShutdown(gdiplusToken);
        if (SUCCEEDED(hrCo)) CoUninitialize();
        CloseHandle(mutex);
        return 4;
    }

    /* Show a brief non-intrusive status toast on manual launch (silent on Windows startup) */
    if (!silentStart) {
        ShowStatusToast();
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CloseDebugLog();
    if (gdiplusToken) GdiplusShutdown(gdiplusToken);
    if (SUCCEEDED(hrCo)) CoUninitialize();
    CloseHandle(mutex);
    return 0;
}
