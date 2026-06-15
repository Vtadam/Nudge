/*
 * Nudge - a tiny Windows app that keeps your PC awake.
 *
 * Every few seconds it nudges the mouse one pixel and instantly back, so
 * Windows (and apps like Teams) see activity: the screen won't sleep and you
 * won't show as "away". The cursor never actually drifts. It also asks Windows
 * directly to stay awake (SetThreadExecutionState) as a belt-and-suspenders.
 *
 * It lives in the system tray (the icons near the clock). Right-click for
 * controls. No window, no console.
 *
 * Read-only by design: it never clicks, types, scrolls, or sends keystrokes.
 *
 * Free and open-source software (MIT License).
 */

#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>

/* ---- resource ids (must match nudge.rc) ---- */
#define IDI_NUDGE         100
#define IDI_NUDGE_PAUSED  101

/* ---- internal ids ---- */
#define WM_TRAY      (WM_APP + 1)
#define ID_TIMER     1
#define TRAY_UID     1

#define IDM_TOGGLE    2001
#define IDM_AUTOSTART 2020
#define IDM_ABOUT     2030
#define IDM_QUIT      2040

/* interval choices shown in the "Wiggle every" submenu */
static const struct { UINT id; UINT secs; const wchar_t *label; } INTERVALS[] = {
    { 2010,   8, L"8 seconds"  },
    { 2011,  30, L"30 seconds" },
    { 2012,  60, L"1 minute"   },
    { 2013, 120, L"2 minutes"  },
    { 2014, 300, L"5 minutes"  },
};
#define N_INTERVALS (sizeof(INTERVALS) / sizeof(INTERVALS[0]))

static const wchar_t *APP_NAME    = L"Nudge";
static const wchar_t *APP_VERSION = L"1.0";
static const wchar_t *WND_CLASS   = L"NudgeHiddenWindow";
static const wchar_t *REG_RUN     = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t *REG_APP     = L"Software\\Nudge";

static HINSTANCE      g_inst;
static HWND           g_hwnd;
static NOTIFYICONDATAW g_nid;
static HICON          g_iconActive, g_iconPaused;
static BOOL           g_active     = TRUE;
static UINT           g_intervalSec = 8;
static UINT           g_taskbarMsg = 0;   /* "TaskbarCreated" broadcast */

/* -------------------------------------------------------------------------- */

static const wchar_t *interval_label(UINT secs)
{
    for (size_t i = 0; i < N_INTERVALS; i++)
        if (INTERVALS[i].secs == secs) return INTERVALS[i].label;
    return L"a few seconds";
}

/* Move the mouse 1px right and immediately back, via the real input stream so
 * the system idle timer and per-app "away" detection both reset. Net drift: 0. */
static void do_nudge(void)
{
    INPUT in[2];
    ZeroMemory(in, sizeof(in));
    in[0].type = INPUT_MOUSE;
    in[0].mi.dx = 1;
    in[0].mi.dwFlags = MOUSEEVENTF_MOVE;
    in[1].type = INPUT_MOUSE;
    in[1].mi.dx = -1;
    in[1].mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(2, in, sizeof(INPUT));
}

/* Ask Windows to stay awake (and keep the display on) while active. */
static void apply_execution_state(BOOL active)
{
    SetThreadExecutionState(active
        ? (ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)
        : ES_CONTINUOUS);
}

/* ---- "Start with Windows" (per-user, no admin needed) -------------------- */

static BOOL autostart_enabled(void)
{
    HKEY k;
    BOOL on = FALSE;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN, 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, APP_NAME, NULL, NULL, NULL, NULL) == ERROR_SUCCESS)
            on = TRUE;
        RegCloseKey(k);
    }
    return on;
}

static void autostart_set(BOOL on)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_RUN, 0, NULL, 0,
                        KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;
    if (on) {
        wchar_t path[MAX_PATH];
        wchar_t quoted[MAX_PATH + 2];
        GetModuleFileNameW(NULL, path, MAX_PATH);
        wsprintfW(quoted, L"\"%s\"", path);
        RegSetValueExW(k, APP_NAME, 0, REG_SZ,
                       (const BYTE *)quoted, (lstrlenW(quoted) + 1) * sizeof(wchar_t));
    } else {
        RegDeleteValueW(k, APP_NAME);
    }
    RegCloseKey(k);
}

/* ---- remember the chosen interval across restarts ------------------------ */

static UINT load_interval(void)
{
    HKEY k;
    DWORD val = 8, sz = sizeof(val), type = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_APP, 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
        DWORD tmp;
        sz = sizeof(tmp);
        if (RegQueryValueExW(k, L"IntervalSec", NULL, &type, (BYTE *)&tmp, &sz) == ERROR_SUCCESS
            && type == REG_DWORD && tmp >= 1 && tmp <= 86400)
            val = tmp;
        RegCloseKey(k);
    }
    return val;
}

static void save_interval(UINT secs)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_APP, 0, NULL, 0,
                        KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = secs;
        RegSetValueExW(k, L"IntervalSec", 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
        RegCloseKey(k);
    }
}

/* ---- system tray --------------------------------------------------------- */

static void tray_refresh(void)
{
    g_nid.hIcon = g_active ? g_iconActive : g_iconPaused;
    if (g_active)
        wsprintfW(g_nid.szTip, L"Nudge - Active (every %s)", interval_label(g_intervalSec));
    else
        lstrcpyW(g_nid.szTip, L"Nudge - Paused");
    g_nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void tray_add(void)
{
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = TRAY_UID;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = g_active ? g_iconActive : g_iconPaused;
    if (g_active)
        wsprintfW(g_nid.szTip, L"Nudge - Active (every %s)", interval_label(g_intervalSec));
    else
        lstrcpyW(g_nid.szTip, L"Nudge - Paused");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static void tray_remove(void)
{
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
}

/* ---- state changes ------------------------------------------------------- */

static void set_active(BOOL on)
{
    g_active = on;
    if (on) {
        apply_execution_state(TRUE);
        do_nudge();
        SetTimer(g_hwnd, ID_TIMER, g_intervalSec * 1000, NULL);
    } else {
        KillTimer(g_hwnd, ID_TIMER);
        apply_execution_state(FALSE);
    }
    tray_refresh();
}

static void set_interval(UINT secs)
{
    g_intervalSec = secs;
    save_interval(secs);
    if (g_active)
        SetTimer(g_hwnd, ID_TIMER, secs * 1000, NULL);
    tray_refresh();
}

/* ---- UI ------------------------------------------------------------------ */

static void show_about(void)
{
    wchar_t msg[700];
    wsprintfW(msg,
        L"Nudge %s\r\n\r\n"
        L"Keeps your PC awake and shows you as active by gently nudging the "
        L"mouse one pixel and instantly back, every few seconds. Your cursor "
        L"never actually moves.\r\n\r\n"
        L"\x2022  Left-click the tray icon to pause or resume.\r\n"
        L"\x2022  Right-click the tray icon for controls.\r\n"
        L"\x2022  Read-only: it never clicks, types, or scrolls.\r\n\r\n"
        L"Free and open-source software (MIT License).",
        APP_VERSION);
    MessageBoxW(g_hwnd, msg, L"About Nudge", MB_OK | MB_ICONINFORMATION);
}

static void show_menu(void)
{
    HMENU sub = CreatePopupMenu();
    for (size_t i = 0; i < N_INTERVALS; i++)
        AppendMenuW(sub, MF_STRING | (INTERVALS[i].secs == g_intervalSec ? MF_CHECKED : 0),
                    INTERVALS[i].id, INTERVALS[i].label);

    HMENU m = CreatePopupMenu();
    wchar_t header[64];
    wsprintfW(header, L"Nudge %s  -  %s", APP_VERSION, g_active ? L"Active" : L"Paused");
    AppendMenuW(m, MF_STRING | MF_DISABLED, 0, header);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_TOGGLE, g_active ? L"Pause" : L"Resume");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sub, L"Wiggle every");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (autostart_enabled() ? MF_CHECKED : 0),
                IDM_AUTOSTART, L"Start with Windows");
    AppendMenuW(m, MF_STRING, IDM_ABOUT, L"About Nudge");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_QUIT, L"Quit Nudge");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);   /* so the menu closes when clicked away */
    UINT cmd = TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                              pt.x, pt.y, 0, g_hwnd, NULL);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);  /* also frees the attached submenu */

    switch (cmd) {
    case IDM_TOGGLE:    set_active(!g_active); break;
    case IDM_AUTOSTART: autostart_set(!autostart_enabled()); break;
    case IDM_ABOUT:     show_about(); break;
    case IDM_QUIT:      DestroyWindow(g_hwnd); break;
    default:
        for (size_t i = 0; i < N_INTERVALS; i++)
            if ((UINT)cmd == INTERVALS[i].id) { set_interval(INTERVALS[i].secs); break; }
    }
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g_taskbarMsg && g_taskbarMsg != 0) {
        /* Explorer restarted - re-add our tray icon. */
        tray_add();
        return 0;
    }
    switch (msg) {
    case WM_TRAY:
        switch (LOWORD(lp)) {
        case WM_LBUTTONUP: set_active(!g_active); break;  /* quick pause/resume */
        case WM_RBUTTONUP: show_menu();           break;  /* full menu */
        }
        return 0;
    case WM_TIMER:
        if (wp == ID_TIMER && g_active) do_nudge();
        return 0;
    case WM_DESTROY:
        KillTimer(g_hwnd, ID_TIMER);
        apply_execution_state(FALSE);
        tray_remove();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    (void)prev; (void)cmdline; (void)show;
    g_inst = inst;

    /* Single instance: if Nudge is already running, point the user to it. */
    HANDLE mutex = CreateMutexW(NULL, FALSE, L"Nudge_SingleInstance_3f5c1a90");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(NULL,
            L"Nudge is already running.\r\n\r\n"
            L"Look for the cursor icon near the clock - you may need to click "
            L"the little ^ arrow to reveal hidden icons.",
            L"Nudge", MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    g_intervalSec = load_interval();
    g_iconActive = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_NUDGE),
                                     IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
    g_iconPaused = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_NUDGE_PAUSED),
                                     IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = WND_CLASS;
    wc.hIcon = g_iconActive;
    RegisterClassExW(&wc);

    /* A normal top-level window we never show (so it still receives the
     * "TaskbarCreated" broadcast), kept off the taskbar with TOOLWINDOW. */
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, WND_CLASS, APP_NAME,
                             WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    g_taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");

    tray_add();
    set_active(TRUE);   /* start awake: timer + execution state + first nudge */

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return (int)m.wParam;
}
