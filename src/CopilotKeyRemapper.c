// Copilot Key Remapper - turns the Windows Copilot key into any key or shortcut.
// The Copilot key is not a real key: the keyboard sends Left Win + Left Shift + F23.
// A low-level keyboard hook catches that, cancels Win/Shift, and sends the chosen key.
//
// Build: see build.sh or build.bat
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>

#define APPNAME   L"Copilot Key Remapper"
#define WNDCLASS_ L"CopilotKeyRemapperWnd"
#define REGKEY    L"Software\\CopilotKeyRemapper"
#define RUNKEY    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define OUR_TAG   ((ULONG_PTR)0x43504B52)
#define MASK_VK   0xE8   // unassigned key; stops Start opening on a lone Win release

#define WM_TRAY     (WM_APP + 1)
#define WM_DETECTED (WM_APP + 2)
#define WM_RECORDED (WM_APP + 3)

// A target is packed in a DWORD: bits 0-7 vk, 8 extended, 9-12 modifiers. 0 = do nothing.
#define T_EXT   0x100
#define T_CTRL  0x200
#define T_SHIFT 0x400
#define T_ALT   0x800
#define T_WIN   0x1000
#define T_MODS  (T_CTRL | T_SHIFT | T_ALT | T_WIN)

enum { ID_COMBO = 100, ID_RECORD, ID_CTRL, ID_SHIFT, ID_ALT, ID_WIN, ID_ENABLE, ID_AUTO, ID_STATUS,
       ID_L1, ID_L2, ID_HIDE, ID_EXIT, IDM_OPEN = 200, IDM_TOGGLE, IDM_EXIT };

static HINSTANCE g_inst;
static HWND g_wnd;
static HFONT g_font;
static UINT g_taskbarMsg, g_showMsg;
static volatile LONG g_target = VK_RCONTROL | T_EXT, g_enabled = 1, g_recording = 0;
static BOOL g_hintShown, g_hideIcon;

// ---------------------------------------------------------------- hook thread

static BOOL physWin, physShift;       // Win/Shift currently down, as reported by the keyboard
static BOOL eatWinUp, eatShiftUp;     // already released by us, so drop the real release
static BOOL active;                   // Copilot key is held
static DWORD activeTarget;
static BOOL swallowed[256];           // keys captured while recording
static DWORD recMods, recLastMod;

static void addKey(INPUT *in, int *n, BYTE vk, BOOL ext, BOOL up)
{
    INPUT *i = &in[(*n)++];
    ZeroMemory(i, sizeof *i);
    i->type = INPUT_KEYBOARD;
    i->ki.wVk = vk;
    i->ki.wScan = (WORD)(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) & 0xFF);
    i->ki.dwFlags = (ext ? KEYEVENTF_EXTENDEDKEY : 0) | (up ? KEYEVENTF_KEYUP : 0);
    i->ki.dwExtraInfo = OUR_TAG;
}

static void addMods(INPUT *in, int *n, DWORD t, BOOL up)
{
    if (t & T_CTRL)  addKey(in, n, VK_LCONTROL, FALSE, up);
    if (t & T_SHIFT) addKey(in, n, VK_LSHIFT, FALSE, up);
    if (t & T_ALT)   addKey(in, n, VK_LMENU, FALSE, up);
    if (t & T_WIN)   addKey(in, n, VK_LWIN, TRUE, up);
}

static void releaseTarget(void)
{
    INPUT in[8]; int n = 0;
    if (!active) return;
    active = FALSE;
    if (activeTarget & 0xFF) {
        addKey(in, &n, (BYTE)activeTarget, !!(activeTarget & T_EXT), TRUE);
        addMods(in, &n, activeTarget, TRUE);
        SendInput(n, in, sizeof(INPUT));
    }
}

static void copilotDown(void)
{
    INPUT in[16]; int n = 0;
    if (physWin || physShift) {
        addKey(in, &n, MASK_VK, FALSE, FALSE);
        addKey(in, &n, MASK_VK, FALSE, TRUE);
        if (physShift) { addKey(in, &n, VK_LSHIFT, FALSE, TRUE); eatShiftUp = TRUE; }
        if (physWin)   { addKey(in, &n, VK_LWIN, TRUE, TRUE);    eatWinUp = TRUE; }
        physWin = physShift = FALSE;
    }
    if (!active) {
        active = TRUE;
        activeTarget = (DWORD)g_target;
        if (activeTarget & 0xFF) addMods(in, &n, activeTarget, FALSE);
        PostMessageW(g_wnd, WM_DETECTED, activeTarget, 0);
    }
    if (activeTarget & 0xFF) addKey(in, &n, (BYTE)activeTarget, !!(activeTarget & T_EXT), FALSE);
    if (n) SendInput(n, in, sizeof(INPUT));
}

static DWORD modBit(DWORD vk)
{
    switch (vk) {
    case VK_LCONTROL: case VK_RCONTROL: case VK_CONTROL: return T_CTRL;
    case VK_LSHIFT: case VK_RSHIFT: case VK_SHIFT: return T_SHIFT;
    case VK_LMENU: case VK_RMENU: case VK_MENU: return T_ALT;
    case VK_LWIN: case VK_RWIN: return T_WIN;
    }
    return 0;
}

static void finishRecording(DWORD t)
{
    g_recording = 0;
    recMods = recLastMod = 0;
    PostMessageW(g_wnd, WM_RECORDED, t, 0);
}

// Returns TRUE if the event was consumed by "Press a key".
static BOOL recordEvent(const KBDLLHOOKSTRUCT *k, BOOL up)
{
    DWORD vk = k->vkCode & 0xFF, ext = (k->flags & LLKHF_EXTENDED) ? T_EXT : 0, bit = modBit(vk);
    if (vk == VK_SNAPSHOT) ext = T_EXT;   // Alt+PrtSc is reported without the extended flag
    if (up) {
        if (!swallowed[vk]) return FALSE;
        swallowed[vk] = FALSE;
        if (g_recording && bit) {
            recMods &= ~bit;
            // A modifier pressed and released alone is itself the chosen key.
            if (recLastMod == (vk | ext)) finishRecording((vk | ext) | recMods);
        }
        return TRUE;
    }
    if (!g_recording) return swallowed[vk];   // auto-repeat of a key we just captured
    if (vk == VK_PACKET) return FALSE;
    if (swallowed[vk]) return TRUE;
    swallowed[vk] = TRUE;
    if (vk == VK_F23) { recLastMod = 0; return TRUE; }  // the Copilot key itself
    if (bit) {
        // AltGr arrives as a phantom Left Ctrl (scan code 0x21D) followed by Right Alt.
        if (vk == VK_LCONTROL && k->scanCode == 0x21D) return TRUE;
        recMods |= bit;
        recLastMod = vk | ext;
        return TRUE;
    }
    finishRecording(vk | ext | recMods);
    return TRUE;
}

static LRESULT CALLBACK hookProc(int code, WPARAM wp, LPARAM lp)
{
    const KBDLLHOOKSTRUCT *k = (const KBDLLHOOKSTRUCT *)lp;
    if (code == HC_ACTION && k->dwExtraInfo != OUR_TAG) {
        BOOL up = (k->flags & LLKHF_UP) != 0;
        static LONG wasRecording;
        if (g_recording && !wasRecording) recMods = recLastMod = 0;
        wasRecording = g_recording;
        if (recordEvent(k, up)) { wasRecording = g_recording; return 1; }

        if (k->vkCode == VK_LWIN) {
            if (up) {
                physWin = FALSE;
                if (eatWinUp) { eatWinUp = FALSE; return 1; }
            } else { physWin = TRUE; eatWinUp = FALSE; }
        } else if (k->vkCode == VK_LSHIFT) {
            if (up) {
                physShift = FALSE;
                if (eatShiftUp) { eatShiftUp = FALSE; return 1; }
            } else { physShift = TRUE; eatShiftUp = FALSE; }
        } else if (k->vkCode == VK_F23) {
            if (up) {
                if (active) { releaseTarget(); return 1; }
            } else if (active || (g_enabled && physWin && physShift)) {
                copilotDown();
                return 1;
            }
        }
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

static DWORD WINAPI hookThread(LPVOID ready)
{
    MSG m;
    HHOOK h;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    PeekMessageW(&m, NULL, 0, 0, PM_NOREMOVE);
    h = SetWindowsHookExW(WH_KEYBOARD_LL, hookProc, g_inst, 0);
    if (!h) return 1;
    SetEvent((HANDLE)ready);
    while (GetMessageW(&m, NULL, 0, 0) > 0) DispatchMessageW(&m);
    releaseTarget();
    UnhookWindowsHookEx(h);
    return 0;
}

// ---------------------------------------------------------------- key names

static const struct { DWORD t; const wchar_t *name; } KEYS[] = {
    {0, L"Nothing (disable the key)"},
    {VK_RCONTROL | T_EXT, L"Right Ctrl"}, {VK_LCONTROL, L"Left Ctrl"},
    {VK_RMENU | T_EXT, L"Right Alt (AltGr)"}, {VK_LMENU, L"Left Alt"},
    {VK_RSHIFT | T_EXT, L"Right Shift"}, {VK_LSHIFT, L"Left Shift"},
    {VK_LWIN | T_EXT, L"Left Windows"}, {VK_RWIN | T_EXT, L"Right Windows"},
    {VK_APPS | T_EXT, L"Menu (right-click key)"},
    {VK_RETURN, L"Enter"}, {VK_RETURN | T_EXT, L"Numpad Enter"}, {VK_ESCAPE, L"Esc"}, {VK_TAB, L"Tab"},
    {VK_SPACE, L"Space"}, {VK_BACK, L"Backspace"}, {VK_CAPITAL, L"Caps Lock"},
    {VK_DELETE | T_EXT, L"Delete"}, {VK_INSERT | T_EXT, L"Insert"}, {VK_HOME | T_EXT, L"Home"}, {VK_END | T_EXT, L"End"},
    {VK_PRIOR | T_EXT, L"Page Up"}, {VK_NEXT | T_EXT, L"Page Down"},
    {VK_LEFT | T_EXT, L"Left Arrow"}, {VK_RIGHT | T_EXT, L"Right Arrow"}, {VK_UP | T_EXT, L"Up Arrow"}, {VK_DOWN | T_EXT, L"Down Arrow"},
    {VK_SNAPSHOT | T_EXT, L"Print Screen"}, {VK_SCROLL, L"Scroll Lock"}, {VK_PAUSE, L"Pause"}, {VK_NUMLOCK | T_EXT, L"Num Lock"},
    {VK_MEDIA_PLAY_PAUSE | T_EXT, L"Play / Pause"}, {VK_MEDIA_NEXT_TRACK | T_EXT, L"Next Track"},
    {VK_MEDIA_PREV_TRACK | T_EXT, L"Previous Track"}, {VK_MEDIA_STOP | T_EXT, L"Stop Media"},
    {VK_VOLUME_MUTE | T_EXT, L"Mute"}, {VK_VOLUME_UP | T_EXT, L"Volume Up"}, {VK_VOLUME_DOWN | T_EXT, L"Volume Down"},
    {VK_BROWSER_BACK | T_EXT, L"Browser Back"}, {VK_BROWSER_FORWARD | T_EXT, L"Browser Forward"},
    {VK_BROWSER_REFRESH | T_EXT, L"Browser Refresh"}, {VK_BROWSER_HOME | T_EXT, L"Browser Home"},
    {VK_LAUNCH_APP2 | T_EXT, L"Calculator"}, {VK_LAUNCH_MAIL | T_EXT, L"Mail"},
    {VK_MULTIPLY, L"Numpad *"}, {VK_ADD, L"Numpad +"}, {VK_SUBTRACT, L"Numpad -"},
    {VK_DECIMAL, L"Numpad Decimal"}, {VK_DIVIDE | T_EXT, L"Numpad /"},
};

static void keyName(DWORD t, wchar_t *buf, int len)
{
    DWORD vk = t & 0xFF, k = t & (0xFF | T_EXT);
    size_t i;
    UINT ch;
    for (i = 0; i < ARRAYSIZE(KEYS); i++)
        if (KEYS[i].t == k) { lstrcpynW(buf, KEYS[i].name, len); return; }
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) { swprintf(buf, len, L"%c", (int)vk); return; }
    if (vk >= VK_F1 && vk <= VK_F24) { swprintf(buf, len, L"F%d", (int)(vk - VK_F1 + 1)); return; }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) { swprintf(buf, len, L"Numpad %d", (int)(vk - VK_NUMPAD0)); return; }
    ch = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) & 0x7FFFFFFF;
    if (ch > 32 && ch < 0xFFFF) { buf[0] = (wchar_t)ch; buf[1] = 0; return; }
    if (GetKeyNameTextW((LONG)((MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) & 0xFF) << 16 | ((t & T_EXT) ? 1 << 24 : 0)), buf, len) > 0) return;
    swprintf(buf, len, L"Key 0x%02X", (unsigned)vk);
}

static void targetName(DWORD t, wchar_t *buf, int len)
{
    wchar_t k[64];
    keyName(t, k, 64);
    if (!(t & 0xFF)) t = 0;
    buf[0] = 0;
    if (t & T_CTRL)  lstrcatW(buf, L"Ctrl + ");
    if (t & T_SHIFT) lstrcatW(buf, L"Shift + ");
    if (t & T_ALT)   lstrcatW(buf, L"Alt + ");
    if (t & T_WIN)   lstrcatW(buf, L"Win + ");
    lstrcpynW(buf + lstrlenW(buf), k, len - lstrlenW(buf));
}

// ---------------------------------------------------------------- settings

static DWORD regGet(const wchar_t *name, DWORD def)
{
    DWORD v, cb = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, REGKEY, name, RRF_RT_REG_DWORD, NULL, &v, &cb) == ERROR_SUCCESS ? v : def;
}

static BOOL regSet(const wchar_t *name, DWORD v)
{
    return RegSetKeyValueW(HKEY_CURRENT_USER, REGKEY, name, REG_DWORD, &v, sizeof v) == ERROR_SUCCESS;
}

static BOOL autostartOn(void)
{
    return RegGetValueW(HKEY_CURRENT_USER, RUNKEY, L"CopilotKeyRemapper", RRF_RT_REG_SZ, NULL, NULL, NULL) == ERROR_SUCCESS;
}

static BOOL setAutostart(BOOL on)
{
    wchar_t path[1024], cmd[1100];
    if (!on) return RegDeleteKeyValueW(HKEY_CURRENT_USER, RUNKEY, L"CopilotKeyRemapper") == ERROR_SUCCESS;
    GetModuleFileNameW(NULL, path, ARRAYSIZE(path));
    swprintf(cmd, ARRAYSIZE(cmd), L"\"%ls\" --tray", path);
    return RegSetKeyValueW(HKEY_CURRENT_USER, RUNKEY, L"CopilotKeyRemapper", REG_SZ, cmd,
                           (lstrlenW(cmd) + 1) * sizeof(wchar_t)) == ERROR_SUCCESS;
}

// ---------------------------------------------------------------- UI

static void status(const wchar_t *s) { SetDlgItemTextW(g_wnd, ID_STATUS, s); }

static void tray(DWORD msg, const wchar_t *balloon)
{
    NOTIFYICONDATAW n = { sizeof n };
    wchar_t name[128];
    if (g_hideIcon && msg != NIM_DELETE) return;
    n.hWnd = g_wnd;
    n.uID = 1;
    n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    n.uCallbackMessage = WM_TRAY;
    n.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(1));
    targetName(g_target, name, 128);
    if (g_enabled) swprintf(n.szTip, ARRAYSIZE(n.szTip), L"Copilot key \x2192 %ls", name);
    else lstrcpyW(n.szTip, L"Copilot Key Remapper (off)");
    if (balloon) {
        n.uFlags |= NIF_INFO;
        n.dwInfoFlags = NIIF_INFO;
        lstrcpyW(n.szInfoTitle, APPNAME);
        lstrcpynW(n.szInfo, balloon, ARRAYSIZE(n.szInfo));
    }
    Shell_NotifyIconW(msg, &n);
}

static int addItem(DWORD t)
{
    wchar_t s[64];
    HWND c = GetDlgItem(g_wnd, ID_COMBO);
    int i;
    keyName(t, s, 64);
    i = (int)SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(c, CB_SETITEMDATA, i, t);
    return i;
}

static void fillCombo(void)
{
    static const BYTE oem[] = { VK_OEM_1, VK_OEM_2, VK_OEM_3, VK_OEM_4, VK_OEM_5, VK_OEM_6, VK_OEM_7,
                                VK_OEM_8, VK_OEM_102, VK_OEM_PLUS, VK_OEM_COMMA, VK_OEM_MINUS, VK_OEM_PERIOD };
    size_t i;
    DWORD v;
    for (i = 0; i < ARRAYSIZE(KEYS); i++) addItem(KEYS[i].t);
    for (v = VK_F1; v <= VK_F24; v++) if (v != VK_F23) addItem(v);
    for (v = 'A'; v <= 'Z'; v++) addItem(v);
    for (v = '0'; v <= '9'; v++) addItem(v);
    for (v = VK_NUMPAD0; v <= VK_NUMPAD9; v++) addItem(v);
    for (i = 0; i < ARRAYSIZE(oem); i++) if (MapVirtualKeyW(oem[i], MAPVK_VK_TO_CHAR)) addItem(oem[i]);
}

static void showTarget(void)
{
    HWND c = GetDlgItem(g_wnd, ID_COMBO);
    DWORD t = (DWORD)g_target, key = t & (0xFF | T_EXT);
    int i, n = (int)SendMessageW(c, CB_GETCOUNT, 0, 0);
    for (i = 0; i < n; i++) if ((DWORD)SendMessageW(c, CB_GETITEMDATA, i, 0) == key) break;
    if (i == n) i = addItem(key);
    SendMessageW(c, CB_SETCURSEL, i, 0);
    CheckDlgButton(g_wnd, ID_CTRL, !!(t & T_CTRL));
    CheckDlgButton(g_wnd, ID_SHIFT, !!(t & T_SHIFT));
    CheckDlgButton(g_wnd, ID_ALT, !!(t & T_ALT));
    CheckDlgButton(g_wnd, ID_WIN, !!(t & T_WIN));
    for (i = ID_CTRL; i <= ID_WIN; i++) EnableWindow(GetDlgItem(g_wnd, i), (t & 0xFF) != 0);
}

static void applyTarget(DWORD t)
{
    wchar_t name[128], s[256];
    if (!(t & 0xFF)) t = 0;
    InterlockedExchange(&g_target, (LONG)t);
    showTarget();
    tray(NIM_MODIFY, NULL);
    if (!regSet(L"Target", t)) { status(L"Active now, but the setting could not be saved."); return; }
    targetName(t, name, 128);
    if (!t) lstrcpyW(s, L"Saved. The Copilot key now does nothing.");
    else swprintf(s, 256, L"Saved: %ls. Press the Copilot key to test it.", name);
    status(s);
}

static void setEnabled(BOOL on)
{
    InterlockedExchange(&g_enabled, on);
    CheckDlgButton(g_wnd, ID_ENABLE, on);
    regSet(L"Enabled", on);
    tray(NIM_MODIFY, NULL);
    status(on ? L"Remapping is on." : L"Remapping is off. The Copilot key works as normal.");
}

static void stopRecording(void)
{
    InterlockedExchange(&g_recording, 0);
    SetDlgItemTextW(g_wnd, ID_RECORD, L"Press a key\x2026");
}

static void showWindow_(void)
{
    ShowWindow(g_wnd, SW_SHOWNORMAL);
    SetForegroundWindow(g_wnd);
}

static HWND ctl(const wchar_t *cls, const wchar_t *text, DWORD style, int id)
{
    return CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_wnd, (HMENU)(INT_PTR)id, g_inst, NULL);
}

static void layout(UINT dpi)
{
    static const struct { int id, x, y, w, h; } L[] = {
        {ID_L1, 20, 18, 380, 20}, {ID_COMBO, 20, 42, 240, 400}, {ID_RECORD, 270, 41, 130, 27},
        {ID_L2, 20, 86, 95, 20}, {ID_CTRL, 118, 84, 62, 22}, {ID_SHIFT, 184, 84, 66, 22},
        {ID_ALT, 254, 84, 56, 22}, {ID_WIN, 314, 84, 86, 22},
        {ID_ENABLE, 20, 124, 380, 22}, {ID_AUTO, 20, 150, 380, 22}, {ID_HIDE, 20, 176, 380, 22},
        {ID_STATUS, 20, 212, 270, 54}, {ID_EXIT, 310, 212, 90, 27},
    };
    size_t i;
    HFONT old = g_font;
    g_font = CreateFontW(-MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    for (i = 0; i < ARRAYSIZE(L); i++) {
        HWND c = GetDlgItem(g_wnd, L[i].id);
        SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
        MoveWindow(c, MulDiv(L[i].x, dpi, 96), MulDiv(L[i].y, dpi, 96), MulDiv(L[i].w, dpi, 96), MulDiv(L[i].h, dpi, 96), TRUE);
    }
    if (old) DeleteObject(old);
}

static void trayMenu(void)
{
    POINT p;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_OPEN, L"Open");
    AppendMenuW(m, MF_STRING | (g_enabled ? MF_CHECKED : 0), IDM_TOGGLE, L"Remapping on");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_EXIT, L"Exit");
    SetMenuDefaultItem(m, IDM_OPEN, FALSE);
    GetCursorPos(&p);
    SetForegroundWindow(g_wnd);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, p.x, p.y, 0, g_wnd, NULL);
    DestroyMenu(m);
}

static LRESULT CALLBACK wndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g_taskbarMsg && g_taskbarMsg) { tray(NIM_ADD, NULL); return 0; }
    if (msg == g_showMsg && g_showMsg) { showWindow_(); return 0; }
    switch (msg) {
    case WM_CREATE:
        g_wnd = w;
        ctl(L"STATIC", L"When I press the Copilot key, send:", 0, ID_L1);
        ctl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_COMBO);
        ctl(L"BUTTON", L"Press a key\x2026", WS_TABSTOP, ID_RECORD);
        ctl(L"STATIC", L"Together with:", 0, ID_L2);
        ctl(L"BUTTON", L"Ctrl", BS_AUTOCHECKBOX | WS_TABSTOP, ID_CTRL);
        ctl(L"BUTTON", L"Shift", BS_AUTOCHECKBOX | WS_TABSTOP, ID_SHIFT);
        ctl(L"BUTTON", L"Alt", BS_AUTOCHECKBOX | WS_TABSTOP, ID_ALT);
        ctl(L"BUTTON", L"Windows", BS_AUTOCHECKBOX | WS_TABSTOP, ID_WIN);
        ctl(L"BUTTON", L"Remapping on", BS_AUTOCHECKBOX | WS_TABSTOP, ID_ENABLE);
        ctl(L"BUTTON", L"Start with Windows", BS_AUTOCHECKBOX | WS_TABSTOP, ID_AUTO);
        ctl(L"BUTTON", L"Hide tray icon", BS_AUTOCHECKBOX | WS_TABSTOP, ID_HIDE);
        ctl(L"BUTTON", L"Exit", WS_TABSTOP, ID_EXIT);
        ctl(L"STATIC", L"Press the Copilot key to test it.", SS_NOPREFIX, ID_STATUS);
        layout(GetDpiForWindow(w));
        fillCombo();
        showTarget();
        CheckDlgButton(w, ID_ENABLE, g_enabled);
        CheckDlgButton(w, ID_AUTO, autostartOn());
        CheckDlgButton(w, ID_HIDE, g_hideIcon);
        return 0;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        SetWindowPos(w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout(HIWORD(wp));
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && g_recording) { stopRecording(); status(L"Cancelled."); }
        break;
    case WM_DETECTED: {
        wchar_t name[128], s[256];
        targetName((DWORD)wp, name, 128);
        if (wp) swprintf(s, 256, L"Copilot key detected. Sent: %ls", name);
        else lstrcpyW(s, L"Copilot key detected and blocked.");
        status(s);
        return 0;
    }
    case WM_RECORDED:
        stopRecording();
        applyTarget((DWORD)wp);
        return 0;
    case WM_TRAY:
        if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) showWindow_();
        else if (lp == WM_RBUTTONUP) trayMenu();
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_COMBO:
            if (HIWORD(wp) != CBN_SELCHANGE) break;
            // fall through
        case ID_CTRL: case ID_SHIFT: case ID_ALT: case ID_WIN: {
            HWND c = GetDlgItem(w, ID_COMBO);
            DWORD t = (DWORD)SendMessageW(c, CB_GETITEMDATA, SendMessageW(c, CB_GETCURSEL, 0, 0), 0);
            if (IsDlgButtonChecked(w, ID_CTRL))  t |= T_CTRL;
            if (IsDlgButtonChecked(w, ID_SHIFT)) t |= T_SHIFT;
            if (IsDlgButtonChecked(w, ID_ALT))   t |= T_ALT;
            if (IsDlgButtonChecked(w, ID_WIN))   t |= T_WIN;
            applyTarget(t);
            break;
        }
        case ID_RECORD:
            if (g_recording) { stopRecording(); status(L"Cancelled."); break; }
            SetDlgItemTextW(w, ID_RECORD, L"Cancel");
            status(L"Press the key or shortcut you want the Copilot key to send.");
            InterlockedExchange(&g_recording, 1);
            break;
        case ID_ENABLE: setEnabled(IsDlgButtonChecked(w, ID_ENABLE)); break;
        case ID_AUTO: {
            BOOL on = IsDlgButtonChecked(w, ID_AUTO);
            BOOL ok = setAutostart(on);
            CheckDlgButton(w, ID_AUTO, autostartOn());
            status(!ok ? L"Could not change the startup setting."
                       : on ? L"Will start with Windows." : L"Will not start with Windows.");
            break;
        }
        case ID_HIDE:
            g_hideIcon = IsDlgButtonChecked(w, ID_HIDE);
            regSet(L"HideIcon", g_hideIcon);
            tray(g_hideIcon ? NIM_DELETE : NIM_ADD, NULL);
            status(g_hideIcon ? L"Icon hidden. To open this window again, run CopilotKeyRemapper.exe."
                              : L"Tray icon is shown.");
            break;
        case IDM_OPEN: showWindow_(); break;
        case IDM_TOGGLE: setEnabled(!g_enabled); break;
        case ID_EXIT: case IDM_EXIT: DestroyWindow(w); break;
        }
        return 0;
    case WM_CLOSE:
        ShowWindow(w, SW_HIDE);
        if (!g_hintShown && !g_hideIcon) {
            g_hintShown = TRUE;
            regSet(L"HintShown", 1);
            tray(NIM_MODIFY, L"Still running here. Right-click this icon to exit.");
        }
        return 0;
    case WM_DESTROY:
        tray(NIM_DELETE, NULL);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmd, int show)
{
    WNDCLASSEXW wc = { sizeof wc };
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_STANDARD_CLASSES };
    RECT r = { 0, 0, 420, 276 };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, tid;
    HANDLE ready, th, waits[2];
    UINT dpi;
    MSG m;
    (void)prev; (void)show;

    g_inst = inst;
    g_showMsg = RegisterWindowMessageW(L"CopilotKeyRemapperShow");
    CreateMutexW(NULL, FALSE, L"Local\\CopilotKeyRemapperMutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(WNDCLASS_, NULL);
        DWORD pid = 0;
        if (other) {
            GetWindowThreadProcessId(other, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(other, g_showMsg, 0, 0);
        }
        return 0;
    }
    g_taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    InitCommonControlsEx(&icc);

    g_target = (LONG)(regGet(L"Target", VK_RCONTROL | T_EXT) & 0x1FFF);
    g_enabled = regGet(L"Enabled", 1) != 0;
    g_hideIcon = regGet(L"HideIcon", 0) != 0;
    g_hintShown = regGet(L"HintShown", 0) != 0;
    if (autostartOn()) setAutostart(TRUE);   // keep the path right if the exe was moved

    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hIcon = wc.hIconSm = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = WNDCLASS_;
    RegisterClassExW(&wc);

    dpi = GetDpiForSystem();
    r.right = MulDiv(r.right, dpi, 96);
    r.bottom = MulDiv(r.bottom, dpi, 96);
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, dpi);
    if (!CreateWindowExW(0, WNDCLASS_, APPNAME, style, CW_USEDEFAULT, CW_USEDEFAULT,
                         r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL)) return 1;

    ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    th = CreateThread(NULL, 0, hookThread, ready, 0, &tid);
    waits[0] = ready; waits[1] = th;
    if (!th || WaitForMultipleObjects(2, waits, FALSE, 10000) != WAIT_OBJECT_0) {
        MessageBoxW(NULL, L"Windows did not allow the keyboard hook. The key cannot be remapped.", APPNAME, MB_ICONERROR);
        return 1;
    }
    tray(NIM_ADD, NULL);
    if (!wcsstr(cmd, L"--tray")) showWindow_();

    while (GetMessageW(&m, NULL, 0, 0) > 0)
        if (!IsDialogMessageW(g_wnd, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }

    PostThreadMessageW(tid, WM_QUIT, 0, 0);
    WaitForSingleObject(th, 2000);
    return 0;
}
