/* ScreenOff - turns all monitors off and keeps them off until a keyboard key is pressed.
 *
 * It covers the screens with a black window that has keyboard focus, so the key
 * that wakes the screens does not get typed into another program. It uses no
 * keyboard hook, saves nothing and never goes online.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define TICK_ID        1
#define TICK_MS        500
#define KEY_UP_WAIT_MS 1500  /* close anyway if the key release never arrives */
#define FOCUS_TRIES    4     /* close if another window keeps the focus */

/* Windows tells us when the display goes on (1) or off (0). */
static const GUID DISPLAY_STATE =
    {0x6fe69556, 0x704a, 0x47a0, {0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47}};

static BOOL  display_on = TRUE;
static DWORD last_input = 0;
static DWORD key_time   = 0;
static BOOL  key_down   = FALSE;
static int   lost_focus = 0;

static DWORD last_input_tick(void)
{
    LASTINPUTINFO info = { sizeof info, 0 };
    return GetLastInputInfo(&info) ? info.dwTime : 0;
}

static void screens_off(HWND w)
{
    last_input = last_input_tick();
    DefWindowProcW(w, WM_SYSCOMMAND, SC_MONITORPOWER, 2);
}

static void screens_on(HWND w)
{
    SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED);
    DefWindowProcW(w, WM_SYSCOMMAND, SC_MONITORPOWER, -1);
}

static void on_tick(HWND w)
{
    if (key_down) {
        if (GetTickCount() - key_time > KEY_UP_WAIT_MS) DestroyWindow(w);
        return;
    }
    if (GetForegroundWindow() != w) {
        /* Without focus we cannot see key presses, so never stay stuck like that. */
        if (++lost_focus >= FOCUS_TRIES) { screens_on(w); DestroyWindow(w); return; }
        SetForegroundWindow(w);
    } else {
        lost_focus = 0;
    }
    /* The mouse (or anything else) woke the screens: turn them off again. */
    if (display_on || last_input_tick() != last_input) screens_off(w);
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        /* Bit 30 = key was already held, e.g. the Enter that started the app. */
        if (!key_down && !(lp & (1L << 30))) {
            key_down = TRUE;
            key_time = GetTickCount();
            screens_on(w);
        }
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (wp == VK_SNAPSHOT) screens_on(w);  /* Print Screen only sends key-up */
        if (key_down || wp == VK_SNAPSHOT) DestroyWindow(w);
        return 0;
    case WM_TIMER:
        on_tick(w);
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_POWERSETTINGCHANGE && lp) {
            const POWERBROADCAST_SETTING *s = (const POWERBROADCAST_SETTING *)lp;
            if (IsEqualGUID(&s->PowerSetting, &DISPLAY_STATE))
                display_on = s->Data[0] != 0;
        }
        return TRUE;
    case WM_SETCURSOR:
        SetCursor(NULL);
        return TRUE;
    case WM_DESTROY:
        KillTimer(w, TICK_ID);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show)
{
    (void)prev; (void)args; (void)show;

    CreateMutexW(NULL, FALSE, L"ScreenOff_single_instance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    /* Real pixel sizes, so the black window covers scaled monitors fully. */
    typedef BOOL (WINAPI *set_dpi_fn)(HANDLE);
    set_dpi_fn set_dpi = (set_dpi_fn)(void *)GetProcAddress(
        GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
    if (!set_dpi || !set_dpi((HANDLE)-4)) SetProcessDPIAware();

    WNDCLASSW wc = {0};
    wc.lpfnWndProc   = window_proc;
    wc.hInstance     = inst;
    wc.hIcon         = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"ScreenOffWindow";
    if (!RegisterClassW(&wc)) return 1;

    HWND w = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"ScreenOff", WS_POPUP,
        GetSystemMetrics(SM_XVIRTUALSCREEN),  GetSystemMetrics(SM_YVIRTUALSCREEN),
        GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN),
        NULL, NULL, inst, NULL);
    if (!w) return 1;

    ShowWindow(w, SW_SHOW);
    SetForegroundWindow(w);
    SetFocus(w);

    /* Keep the PC itself awake while only the screens are off. */
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    HPOWERNOTIFY note = RegisterPowerSettingNotification(w, &DISPLAY_STATE,
                                                         DEVICE_NOTIFY_WINDOW_HANDLE);
    SetTimer(w, TICK_ID, TICK_MS, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) DispatchMessageW(&msg);

    if (note) UnregisterPowerSettingNotification(note);
    SetThreadExecutionState(ES_CONTINUOUS);
    return 0;
}
