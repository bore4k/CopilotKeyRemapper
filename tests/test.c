// Simulates the Copilot key and checks what CopilotKeyRemapper.exe sends.
// Our hook is installed before the app starts, so it only sees what the app
// lets through or sends itself. Run from the folder with the exe, app closed.
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

enum { COMBO = 100, RECORD, CTRL, HIDE = 111, EXIT = 112, TOGGLE = 201 };  // control ids in the app

// Win and Shift go down, then the app releases them before sending its key.
#define PRE "+5Be +A0 -A0 -5Be "

static char keys[4096];
static int failures;
static HWND app;
static HANDLE process;

static LRESULT CALLBACK hook(int code, WPARAM wp, LPARAM lp)
{
    const KBDLLHOOKSTRUCT *k = (const KBDLLHOOKSTRUCT *)lp;
    size_t n = strlen(keys);
    if (code == HC_ACTION && k->vkCode != 0xE8 && n < sizeof keys - 16)
        sprintf(keys + n, "%c%02X%s ", k->flags & LLKHF_UP ? '-' : '+',
                (unsigned)k->vkCode, k->flags & LLKHF_EXTENDED ? "e" : "");
    return CallNextHookEx(NULL, code, wp, lp);
}

static void pump(DWORD ms)
{
    DWORD start = GetTickCount();
    MSG m;
    while (GetTickCount() - start < ms) {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
        Sleep(5);
    }
}

static void key(BYTE vk, BOOL up)
{
    INPUT i = {0};
    i.type = INPUT_KEYBOARD;
    i.ki.wVk = vk;
    if (up) i.ki.dwFlags |= KEYEVENTF_KEYUP;
    if (vk == VK_LWIN || vk == VK_RCONTROL) i.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    SendInput(1, &i, sizeof i);
    pump(40);
}
static void down(BYTE vk) { key(vk, FALSE); }
static void up(BYTE vk)   { key(vk, TRUE); }
static void tap(BYTE vk)  { down(vk); up(vk); }

static void copilotDown(void) { down(VK_LWIN); down(VK_LSHIFT); down(VK_F23); }
static void copilotUp(void)   { up(VK_F23); up(VK_LSHIFT); up(VK_LWIN); }
static void copilot(void)     { copilotDown(); copilotUp(); }

static void check(const char *name, BOOL ok)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    fflush(stdout);
    if (!ok) failures++;
}

static void expect(const char *name, const char *want)
{
    int vk, stuck = 0;
    BOOL ok;
    pump(150);
    for (vk = 8; vk < 255; vk++) if (GetAsyncKeyState(vk) & 0x8000) stuck = vk;
    ok = !strcmp(keys, want) && !stuck;
    check(name, ok);
    if (!ok) printf("  want %s\n  got  %s\n  stuck key: %02X\n", want, keys, stuck);
    keys[0] = 0;
}

static void command(int id) { SendMessageA(app, WM_COMMAND, id, 0); }

static void setBox(int id, BOOL on) { CheckDlgButton(app, id, on); command(id); }

static BOOL iconShown(void)
{
    NOTIFYICONDATAA n = { sizeof n };
    n.hWnd = app;
    n.uID = 1;
    return Shell_NotifyIconA(NIM_MODIFY, &n);
}

static void run(const char *cmd)
{
    char buf[128];
    STARTUPINFOA s = { sizeof s };
    PROCESS_INFORMATION p = {0};
    strcpy(buf, cmd);
    if (!CreateProcessA(NULL, buf, NULL, NULL, FALSE, 0, NULL, NULL, &s, &p)) return;
    process = p.hProcess;
    pump(3000);
    app = FindWindowA("CopilotKeyRemapperWnd", NULL);
}

int main(void)
{
    HANDLE first;
    HWND combo;

    if (FindWindowA("CopilotKeyRemapperWnd", NULL)) { puts("Close the app first."); return 2; }
    SetWindowsHookExA(WH_KEYBOARD_LL, hook, GetModuleHandleA(NULL), 0);
    RegDeleteTreeA(HKEY_CURRENT_USER, "Software\\CopilotKeyRemapper");
    run("CopilotKeyRemapper.exe");
    if (!app) { puts("CopilotKeyRemapper.exe did not start."); return 2; }
    keys[0] = 0;

    copilot();
    expect("default is Right Ctrl", PRE "+A3e -A3e ");

    copilotDown(); down(VK_F23); copilotUp();
    expect("held key repeats", PRE "+A3e +A3e -A3e ");

    copilotDown(); tap('C'); copilotUp();
    expect("holding it works as Ctrl + C", PRE "+A3e +43 -43 -A3e ");

    copilotDown(); up(VK_LSHIFT); up(VK_LWIN); up(VK_F23);
    expect("Win and Shift released first", PRE "+A3e -A3e ");

    down(VK_LWIN); down(VK_LSHIFT); tap('S'); up(VK_LSHIFT); up(VK_LWIN);
    expect("real Win + Shift + S untouched", "+5Be +A0 +53 -53 -A0 -5Be ");

    command(RECORD); down(VK_LCONTROL); down(VK_LSHIFT); tap('V'); up(VK_LSHIFT); up(VK_LCONTROL);
    expect("recorded keys do not leak", "");
    copilot();
    expect("recorded Ctrl + Shift + V", PRE "+A2 +A0 +56 -56 -A2 -A0 ");

    command(RECORD); tap(VK_RCONTROL); copilot();
    expect("recorded modifier alone", PRE "+A3e -A3e ");

    command(RECORD); copilot(); tap(VK_F5); copilot();
    expect("Copilot key ignored while recording", PRE "+74 -74 ");

    combo = GetDlgItem(app, COMBO);
    SendMessageA(combo, CB_SETCURSEL, 0, 0);
    SendMessageA(app, WM_COMMAND, MAKEWPARAM(COMBO, CBN_SELCHANGE), (LPARAM)combo);
    copilot();
    expect("Nothing disables the key", PRE);

    command(TOGGLE); copilot();
    expect("remapping off", "+5Be +A0 +86 -86 -A0 -5Be ");
    command(TOGGLE);

    check("icon shown at start", iconShown());
    command(RECORD); tap(VK_SNAPSHOT);
    setBox(HIDE, TRUE);
    check("icon hidden", !iconShown());
    SendMessageA(app, RegisterWindowMessageA("TaskbarCreated"), 0, 0);
    check("icon stays hidden after Explorer restarts", !iconShown());
    SendMessageA(app, WM_CLOSE, 0, 0);
    check("window closes", !IsWindowVisible(app));
    keys[0] = 0;
    copilot();
    expect("Print Screen while hidden", PRE "+2Ce -2Ce ");

    first = process;
    run("CopilotKeyRemapper.exe");
    check("running it again reopens the window", IsWindowVisible(app));
    command(EXIT);
    check("Exit quits", WaitForSingleObject(first, 5000) == WAIT_OBJECT_0);

    run("CopilotKeyRemapper.exe --tray");
    check("starts hidden", app && !IsWindowVisible(app) && !iconShown());
    keys[0] = 0;
    copilot();
    expect("setting survives a restart", PRE "+2Ce -2Ce ");
    setBox(HIDE, FALSE);
    check("icon comes back", iconShown());
    command(EXIT);

    printf("%d failed\n", failures);
    return failures != 0;
}
