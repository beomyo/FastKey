/*
 * FastKey - 快捷键启动器
 * 纯 Win32 / C / 无 CRT 依赖。目标：极小体积、极低内存、极低 CPU。
 *
 * 编译: gcc -Os -nostdlib -municode -mwindows -e wWinMainCRTStartup
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <stdint.h>

#define APP_NAME     L"FastKey"
#define CFG_NAME     L"FastKey.ini"
#define WM_TRAY      (WM_APP + 1)
#define WM_APP_ADD   (WM_APP + 3)
#define WM_APP_SHOW  (WM_APP + 4)
#define WM_APP_TRIM  (WM_APP + 5)
#define WM_APP_EXIT  (WM_APP + 6)
#define HOTID_BASE   1
#define MAX_ENTRIES  (0x4000 - HOTID_BASE - 1)   /* WM_HOTKEY 的 id 为 16 位，留出余量 */

#define IDI_APP      1
#define IDC_LIST     101
#define IDC_BTN_ADD  102
#define IDC_BTN_EDIT 103
#define IDC_BTN_DEL  104
#define IDC_BTN_OPEN 106
#define IDC_STATUS   107

enum { EDT_NAME = 1001, EDT_PATH, EDT_ARGS, EDT_DIR, EDT_HK, BTN_BROWSE, IDC_HINT,
       LBL_NAME = 1101, LBL_PATH, LBL_ARGS, LBL_DIR, LBL_HK };

typedef struct {
    UINT mods;              /* MOD_* */
    UINT vk;
    WCHAR *name;
    WCHAR *path;
    WCHAR *args;
    WCHAR *dir;
} Entry;

static struct {
    Entry *items;
    int count;
    int cap;
} g_cfg;

static HINSTANCE g_inst;
static HWND g_hwnd, g_list, g_status;
static HFONT g_font;
static UINT g_msgTaskbarCreated;
static int g_dpi = 96;
static int g_dlgOpen;
static int g_ui;
static HMODULE g_hComctl;
static WCHAR g_iniPath[MAX_PATH];

/* 常驻内存优化：链接器直接导入的 DLL 在进程启动时即全部加载。
 * comdlg32 / advapi32 / comctl32 仅在打开对话框、首次写自启、显示主界面时才用到，
 * 改为首次使用时 LoadLibrary，用完 FreeLibrary 卸载。 */
static void trimWorkingSet(void)
{
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}


/* ======================= 最小 CRT ======================= */

void *memset(void *d, int c, size_t n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, size_t n) { unsigned char *a = d; const unsigned char *b = s; if (a < b) { while (n--) *a++ = *b++; } else { a += n; b += n; while (n--) *--a = *--b; } return d; }

static size_t wlen(const WCHAR *s) { size_t n = 0; while (s[n]) n++; return n; }
static int wcmp(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) { a++; b++; } return (int)(unsigned)*a - (int)(unsigned)*b; }
static int wicmp(const WCHAR *a, const WCHAR *b)
{
    for (;;) {
        WCHAR x = *a++, y = *b++;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y || !x) return (int)x - (int)y;
    }
}
static WCHAR *wdup(const WCHAR *s) { size_t n = wlen(s) + 1; WCHAR *p = HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR)); if (p) memcpy(p, s, n * sizeof(WCHAR)); return p; }
static WCHAR *wdupn(const WCHAR *s, size_t n) { WCHAR *p = HeapAlloc(GetProcessHeap(), 0, (n + 1) * sizeof(WCHAR)); if (p) { memcpy(p, s, n * sizeof(WCHAR)); p[n] = 0; } return p; }
static WCHAR *wcat(WCHAR *d, const WCHAR *s) { while (*d) d++; while ((*d++ = *s++) != 0) {} return d - 1; }
static WCHAR *wcpy(WCHAR *d, const WCHAR *s) { while ((*d++ = *s++) != 0) {} return d - 1; }
static WCHAR *witoa(unsigned v, WCHAR *buf)
{
    WCHAR tmp[12]; int i = 0, j = 0;
    do { tmp[i++] = (WCHAR)('0' + v % 10); v /= 10; } while (v);
    while (i) buf[j++] = tmp[--i];
    buf[j] = 0;
    return buf;
}
static void wfree(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

/* ======================= 快捷键文本 ======================= */

static const WCHAR *const kModNames[4] = { L"Ctrl", L"Alt", L"Shift", L"Win" };
static const UINT kModBits[4] = { MOD_CONTROL, MOD_ALT, MOD_SHIFT, MOD_WIN };

static const WCHAR *vkName(UINT vk, WCHAR *buf)
{
    static const WCHAR *const names[] = {
        0, 0, 0, L"Break", 0, 0, 0, 0, L"Backspace", L"Tab", 0, 0, 0, L"Enter", 0, 0,
        L"Shift", L"Ctrl", L"Alt", L"Pause", L"CapsLock", 0, 0, 0, 0, 0, 0, L"Esc", 0, 0, 0, 0,
        L"Space", L"PgUp", L"PgDn", L"End", L"Home", L"Left", L"Up", L"Right", L"Down", 0, 0, 0, L"PrintScreen", L"Insert", L"Delete", 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, L"Win", L"Win", L"Menu", 0, 0,
        L"Num0", L"Num1", L"Num2", L"Num3", L"Num4", L"Num5", L"Num6", L"Num7", L"Num8", L"Num9",
        L"Num*", L"Num+", L"Num-", L"Num.", L"Num/", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        L"NumLock", L"ScrollLock", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        L"LShift", L"RShift", L"LCtrl", L"RCtrl", L"LAlt", L"RAlt", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, L";", L"=", L",", L"-", L".", L"/", L"`", 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, L"[", L"\\", L"]", L"'", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        L"`", L"Num=", L"Num,", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        L"NumEnter", L"RCtrl"
    };
    if (vk >= '0' && vk <= '9') { buf[0] = (WCHAR)vk; buf[1] = 0; return buf; }
    if (vk >= 'A' && vk <= 'Z') { buf[0] = (WCHAR)vk; buf[1] = 0; return buf; }
    if (vk >= VK_F1 && vk <= VK_F24) { buf[0] = 'F'; witoa(vk - VK_F1 + 1, buf + 1); return buf; }
    if (vk < sizeof(names) / sizeof(names[0]) && names[vk]) return names[vk];
    buf[0] = 'K'; witoa(vk, buf + 1);
    return buf;
}

/* 文本 -> mods/vk，成功返回 1。格式: [Ctrl+][Alt+][Shift+][Win+]Key */
static int parseHotkey(const WCHAR *s, UINT *pmods, UINT *pvk)
{
    UINT mods = 0, vk = 0;
    const WCHAR *p = s;
    WCHAR tok[16];
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        int n = 0;
        while (*p && *p != '+' && *p != ' ' && *p != '\t' && n < 15) tok[n++] = *p++;
        tok[n] = 0;
        if (n == 0) break;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '+') {
            /* 最后一个记号是主键 */
            if (n == 1) {
                WCHAR c = tok[0];
                if (c >= 'a' && c <= 'z') c -= 32;
                if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z')) vk = c;
            } else if (tok[0] == 'F' || tok[0] == 'f') {
                UINT num = 0; int ok = 1, i;
                for (i = 1; i < n; i++) { if (tok[i] < '0' || tok[i] > '9') { ok = 0; break; } num = num * 10 + (UINT)(tok[i] - '0'); }
                if (ok && num >= 1 && num <= 24) vk = VK_F1 + num - 1;
            }
            if (!vk) {
                static const struct { const WCHAR *n; UINT vk; } map[] = {
                    { L"SPACE", VK_SPACE }, { L"TAB", VK_TAB }, { L"ENTER", VK_RETURN }, { L"RETURN", VK_RETURN },
                    { L"ESC", VK_ESCAPE }, { L"ESCAPE", VK_ESCAPE }, { L"BACKSPACE", VK_BACK }, { L"BACK", VK_BACK },
                    { L"INS", VK_INSERT }, { L"INSERT", VK_INSERT }, { L"DEL", VK_DELETE }, { L"DELETE", VK_DELETE },
                    { L"HOME", VK_HOME }, { L"END", VK_END }, { L"PGUP", VK_PRIOR }, { L"PAGEUP", VK_PRIOR },
                    { L"PGDN", VK_NEXT }, { L"PAGEDOWN", VK_NEXT }, { L"UP", VK_UP }, { L"DOWN", VK_DOWN },
                    { L"LEFT", VK_LEFT }, { L"RIGHT", VK_RIGHT }, { L"PAUSE", VK_PAUSE }, { L"PRTSC", VK_SNAPSHOT },
                    { L"PRINTSCREEN", VK_SNAPSHOT }, { L"CAPSLOCK", VK_CAPITAL }, { L"NUMLOCK", VK_NUMLOCK },
                    { L"SCROLLLOCK", VK_SCROLL }, { L"BREAK", VK_CANCEL }, { L"APPS", VK_APPS }, { L"MENU", VK_APPS },
                    { L"NUM0", VK_NUMPAD0 }, { L"NUM1", VK_NUMPAD1 }, { L"NUM2", VK_NUMPAD2 }, { L"NUM3", VK_NUMPAD3 },
                    { L"NUM4", VK_NUMPAD4 }, { L"NUM5", VK_NUMPAD5 }, { L"NUM6", VK_NUMPAD6 }, { L"NUM7", VK_NUMPAD7 },
                    { L"NUM8", VK_NUMPAD8 }, { L"NUM9", VK_NUMPAD9 }, { L"NUM*", VK_MULTIPLY }, { L"NUM+", VK_ADD },
                    { L"NUM-", VK_SUBTRACT }, { L"NUM.", VK_DECIMAL }, { L"NUM/", VK_DIVIDE }, { L"NUMENTER", VK_RETURN },
                    { L"NUM,", 0xC3 }, { L"NUM=", 0xBB }
                };
                UINT i;
                for (i = 0; i < sizeof(map) / sizeof(map[0]); i++) if (!wicmp(tok, map[i].n)) { vk = map[i].vk; break; }
                if (!vk && n >= 2 && (tok[0] == 'K' || tok[0] == 'k')) {
                    UINT num = 0; int ok = 1, i;
                    for (i = 1; i < n; i++) { if (tok[i] < '0' || tok[i] > '9') { ok = 0; break; } num = num * 10 + (UINT)(tok[i] - '0'); }
                    if (ok && num > 0 && num < 256) vk = num;
                }
            }
            if (!vk) return 0;
            break;
        }
        /* 修饰键 */
        UINT bit = 0;
        if (!wicmp(tok, L"CTRL") || !wicmp(tok, L"CONTROL")) bit = MOD_CONTROL;
        else if (!wicmp(tok, L"ALT")) bit = MOD_ALT;
        else if (!wicmp(tok, L"SHIFT")) bit = MOD_SHIFT;
        else if (!wicmp(tok, L"WIN")) bit = MOD_WIN;
        else return 0;
        mods |= bit;
        p++;
    }
    if (!vk) return 0;
    *pmods = mods; *pvk = vk;
    return 1;
}

/* mods/vk -> "Ctrl+Alt+F1" */
static void formatHotkey(WCHAR *out, size_t cap, UINT mods, UINT vk)
{
    WCHAR kb[8];
    const WCHAR *k = vkName(vk, kb);
    size_t len = 0;
    int i, first = 1;
    for (i = 0; i < 4; i++) {
        if (mods & kModBits[i]) {
            const WCHAR *m = kModNames[i];
            size_t ml = wlen(m);
            if (!first) { if (len + 1 < cap) out[len++] = '+'; }
            if (len + ml < cap) { memcpy(out + len, m, ml * sizeof(WCHAR)); len += ml; }
            first = 0;
        }
    }
    if (!first && len + 1 < cap) out[len++] = '+';
    size_t kl = wlen(k);
    if (len + kl < cap) { memcpy(out + len, k, kl * sizeof(WCHAR)); len += kl; }
    out[len] = 0;
}

/* 注册热键。返回 1 成功，2 已被系统/他程序注册，0 失败 */
static int regEntry(int idx, int on)
{
    Entry *e = &g_cfg.items[idx];
    if (on) {
        if (RegisterHotKey(g_hwnd, HOTID_BASE + idx, e->mods | MOD_NOREPEAT, e->vk)) return 1;
        if (GetLastError() == ERROR_HOTKEY_ALREADY_REGISTERED) return 2;
        return 0;
    }
    return UnregisterHotKey(g_hwnd, HOTID_BASE + idx) != 0;
}

static void unregAll(void) { int i; for (i = 0; i < g_cfg.count; i++) UnregisterHotKey(g_hwnd, HOTID_BASE + i); }
static void regAll(void) { int i; for (i = 0; i < g_cfg.count; i++) regEntry(i, 1); }

/* ======================= 配置读写 ======================= */

static void freeEntry(Entry *e)
{
    wfree(e->name); wfree(e->path); wfree(e->args); wfree(e->dir);
    memset(e, 0, sizeof(*e));
}

static void cfgClear(void)
{
    int i;
    for (i = 0; i < g_cfg.count; i++) freeEntry(&g_cfg.items[i]);
    wfree(g_cfg.items);
    memset(&g_cfg, 0, sizeof(g_cfg));
}

static Entry *cfgNewEntry(void)
{
    if (g_cfg.count >= MAX_ENTRIES) return NULL;
    if (g_cfg.count >= g_cfg.cap) {
        int ncap = g_cfg.cap ? g_cfg.cap * 2 : 16;
        Entry *ni = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (size_t)ncap * sizeof(Entry));
        if (!ni) return NULL;
        if (g_cfg.items) { memcpy(ni, g_cfg.items, (size_t)g_cfg.count * sizeof(Entry)); wfree(g_cfg.items); }
        g_cfg.items = ni; g_cfg.cap = ncap;
    }
    Entry *e = &g_cfg.items[g_cfg.count++];
    memset(e, 0, sizeof(*e));
    e->name = wdup(L""); e->path = wdup(L""); e->args = wdup(L""); e->dir = wdup(L"");
    return e;
}

static void setStr(WCHAR **dst, const WCHAR *s) { wfree(*dst); *dst = wdup(s); }

/* 读取 INI:
 *   [1]
 *   Name=名称
 *   Path=路径
 *   Hotkey=Ctrl+Alt+F1
 *   Args=参数(可选)
 *   Dir=起始目录(可选)
 * 每个 [section] 按出现顺序对应一个条目，section 内的数字仅为可读性。
 */
static void cfgLoad(void)
{
    HANDLE f;
    cfgClear();
    if (!g_iniPath[0]) return;
    f = CreateFileW(g_iniPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart <= 0 || sz.QuadPart > (8 << 20)) { CloseHandle(f); return; }
    DWORD bytes = (DWORD)sz.QuadPart;
    char *data = HeapAlloc(GetProcessHeap(), 0, (size_t)bytes + 2);
    if (!data) { CloseHandle(f); return; }
    DWORD got = 0;
    BOOL ok = ReadFile(f, data, bytes, &got, NULL);
    CloseHandle(f);
    if (!ok) { wfree(data); return; }
    data[got] = 0; data[got + 1] = 0;
    int wn = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, (int)got, NULL, 0);
    UINT cp = CP_UTF8; DWORD fl = MB_ERR_INVALID_CHARS;
    if (wn <= 0) { cp = CP_ACP; fl = 0; wn = MultiByteToWideChar(CP_ACP, 0, data, (int)got, NULL, 0); }
    if (wn <= 0) { wfree(data); return; }
    WCHAR *text = HeapAlloc(GetProcessHeap(), 0, (size_t)(wn + 1) * sizeof(WCHAR));
    if (!text) { wfree(data); return; }
    wn = MultiByteToWideChar(cp, fl, data, (int)got, text, wn);
    wfree(data);
    if (wn <= 0) { wfree(text); return; }
    text[wn] = 0;

    WCHAR *p = text;
    if (p[0] == 0xFEFF) p++;
    Entry *cur = NULL;
    WCHAR *line = p;
    for (;;) {
        WCHAR *eol = line;
        while (*eol && *eol != '\r' && *eol != '\n') eol++;
        WCHAR save = *eol;
        *eol = 0;
        WCHAR *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '[') {
            WCHAR *rb = s + 1;
            while (*rb && *rb != ']') rb++;
            *rb = 0;
            WCHAR *nm = s + 1;
            while (*nm == ' ' || *nm == '\t') nm++;
            if (*nm) cur = cfgNewEntry();
            else cur = NULL;
        } else if (*s && *s != ';' && *s != '#' && cur) {
            WCHAR *eq = s;
            while (*eq && *eq != '=') eq++;
            if (*eq == '=') {
                *eq = 0;
                WCHAR *k = s, *kend = eq;
                while (kend > k && (kend[-1] == ' ' || kend[-1] == '\t')) kend--;
                *kend = 0;
                WCHAR *v = eq + 1;
                while (*v == ' ' || *v == '\t') v++;
                WCHAR *vend = v + wlen(v);
                while (vend > v && (vend[-1] == ' ' || vend[-1] == '\t')) vend--;
                *vend = 0;
                if (!wicmp(k, L"NAME")) setStr(&cur->name, v);
                else if (!wicmp(k, L"PATH")) setStr(&cur->path, v);
                else if (!wicmp(k, L"ARGS")) setStr(&cur->args, v);
                else if (!wicmp(k, L"DIR")) setStr(&cur->dir, v);
                else if (!wicmp(k, L"HOTKEY")) {
                    UINT m = 0, vk = 0;
                    if (parseHotkey(v, &m, &vk)) { cur->mods = m; cur->vk = vk; }
                }
            }
        }
        if (!save) break;
        line = eol + 1;
        if (save == '\r' && *line == '\n') line++;
    }
    wfree(text);

    /* 丢弃无效条目（无路径或无热键），并保证指针有效 */
    int i, j = 0;
    for (i = 0; i < g_cfg.count; i++) {
        Entry *e = &g_cfg.items[i];
        if (!e->name) e->name = wdup(L"");
        if (!e->path) e->path = wdup(L"");
        if (!e->args) e->args = wdup(L"");
        if (!e->dir) e->dir = wdup(L"");
        if (!e->path[0] || !e->vk) { freeEntry(e); continue; }
        if (!e->name[0]) {
            const WCHAR *q = e->path + wlen(e->path);
            while (q > e->path && q[-1] != '\\' && q[-1] != '/') q--;
            size_t n = wlen(q); if (n > 60) n = 60;
            setStr(&e->name, wdupn(q, n));
        }
        if (j != i) g_cfg.items[j] = *e;
        j++;
    }
    g_cfg.count = j;
}

/* 写回整份配置：先写 .tmp 再原子替换，避免中途失败损坏原配置 */
static int cfgSave(void)
{
    if (!g_iniPath[0]) return 0;
    WCHAR tmpPath[MAX_PATH + 8];
    size_t n = wlen(g_iniPath);
    if (n + 8 >= MAX_PATH + 8) return 0;
    memcpy(tmpPath, g_iniPath, (n + 1) * sizeof(WCHAR));
    memcpy(tmpPath + n, L".tmp", 10);
    DeleteFileW(tmpPath);
    HANDLE f = CreateFileW(tmpPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    int useTmp = f != INVALID_HANDLE_VALUE;
    if (!useTmp) f = CreateFileW(g_iniPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;

    static const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
    DWORD wr;
    WriteFile(f, bom, 3, &wr, NULL);

    int ok = 1, i;
    for (i = 0; i < g_cfg.count && ok; i++) {
        Entry *e = &g_cfg.items[i];
        size_t cap = 128 + (wlen(e->name) + wlen(e->path) + wlen(e->args) + wlen(e->dir)) * 3 + 256;
        WCHAR *out = HeapAlloc(GetProcessHeap(), 0, cap * sizeof(WCHAR));
        if (!out) { ok = 0; break; }
        size_t len = 0;
        WCHAR *w = out;
        #define PUT(str) do { const WCHAR *_s = (str); size_t _l = wlen(_s); if (len + _l + 1 >= cap) { ok = 0; break; } memcpy(w, _s, _l * sizeof(WCHAR)); w += _l; len += _l; } while (0)
        WCHAR nb[12];
        PUT(L"["); PUT(witoa(HOTID_BASE + i, nb)); PUT(L"]\r\n");
        PUT(L"Name="); PUT(e->name); PUT(L"\r\n");
        PUT(L"Path="); PUT(e->path); PUT(L"\r\n");
        WCHAR hk[128];
        formatHotkey(hk, 128, e->mods, e->vk);
        PUT(L"Hotkey="); PUT(hk); PUT(L"\r\n");
        if (e->args && e->args[0]) { PUT(L"Args="); PUT(e->args); PUT(L"\r\n"); }
        if (e->dir && e->dir[0]) { PUT(L"Dir="); PUT(e->dir); PUT(L"\r\n"); }
        PUT(L"\r\n");
        #undef PUT
        if (ok) {
            int wn = WideCharToMultiByte(CP_UTF8, 0, out, (int)len, NULL, 0, NULL, NULL);
            char *mb = wn > 0 ? HeapAlloc(GetProcessHeap(), 0, (size_t)wn) : NULL;
            if (!mb) ok = 0;
            else {
                WideCharToMultiByte(CP_UTF8, 0, out, (int)len, mb, wn, NULL, NULL);
                if (!WriteFile(f, mb, (DWORD)wn, &wr, NULL) || wr != (DWORD)wn) ok = 0;
                wfree(mb);
            }
        }
        wfree(out);
    }
    CloseHandle(f);
    if (!ok) { if (useTmp) DeleteFileW(tmpPath); return 0; }
    if (useTmp) {
        if (!MoveFileExW(tmpPath, g_iniPath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { DeleteFileW(tmpPath); return 0; }
    }
    return 1;
}

/* ======================= 启动程序 ======================= */

static WCHAR *trimDup(const WCHAR *s)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = wlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    return wdupn(s, n);
}

/* 展开环境变量；相对路径按 exe 所在目录解析 */
static WCHAR *resolvePath(const WCHAR *in)
{
    WCHAR *t = trimDup(in ? in : L"");
    if (!t) return NULL;
    size_t n = wlen(t);
    if (n >= 2 && t[0] == '"' && t[n - 1] == '"') { memmove(t, t + 1, (n - 1) * sizeof(WCHAR)); t[n - 2] = 0; n -= 2; }
    if (n == 0) { wfree(t); return NULL; }
    WCHAR *exp = NULL;
    DWORD need = ExpandEnvironmentStringsW(t, NULL, 0);
    if (need > 0) {
        exp = HeapAlloc(GetProcessHeap(), 0, (size_t)need * sizeof(WCHAR));
        if (exp && !ExpandEnvironmentStringsW(t, exp, need)) { wfree(exp); exp = NULL; }
    }
    if (exp) wfree(t); else exp = t;
    int absolute = 0;
    if (exp[0] == '\\' || exp[0] == '/') absolute = 1;
    else if (((exp[0] >= 'A' && exp[0] <= 'Z') || (exp[0] >= 'a' && exp[0] <= 'z')) && exp[1] == ':') absolute = 1;
    if (!absolute) {
        WCHAR base[MAX_PATH];
        DWORD bl = GetModuleFileNameW(NULL, base, MAX_PATH);
        if (bl > 0 && bl < MAX_PATH) {
            DWORD i = bl;
            while (i > 0 && base[i - 1] != '\\' && base[i - 1] != '/') i--;
            if (i > 0) base[i - 1] = 0;
            size_t blen = wlen(base), elen = wlen(exp);
            WCHAR *full = HeapAlloc(GetProcessHeap(), 0, (blen + 1 + elen + 1) * sizeof(WCHAR));
            if (full) {
                memcpy(full, base, blen * sizeof(WCHAR));
                full[blen] = '\\';
                memcpy(full + blen + 1, exp, (elen + 1) * sizeof(WCHAR));
                wfree(exp);
                exp = full;
            }
        }
    }
    return exp;
}

static void launchEntry(int idx)
{
    if (idx < 0 || idx >= g_cfg.count) return;
    Entry *e = &g_cfg.items[idx];
    WCHAR *path = resolvePath(e->path);
    if (!path) return;
    WCHAR *args = (e->args && e->args[0]) ? trimDup(e->args) : NULL;
    WCHAR *dir = (e->dir && e->dir[0]) ? trimDup(e->dir) : NULL;
    size_t pl = wlen(path);
    int isLnk = pl > 4 && (wicmp(path + pl - 4, L".lnk") == 0 || wicmp(path + pl - 4, L".url") == 0);

    HINSTANCE r = NULL;
    if (!isLnk) {
        r = ShellExecuteW(NULL, NULL, path, (args && args[0]) ? args : NULL, (dir && dir[0]) ? dir : NULL, SW_SHOWNORMAL);
        if ((INT_PTR)r <= 32) r = NULL;
    }
    if (!r) {
        /* 退化处理：把 路径+参数 当作命令行交给 shell */
        size_t al = args ? wlen(args) : 0;
        WCHAR *cmd = HeapAlloc(GetProcessHeap(), 0, (pl + al + 8) * sizeof(WCHAR));
        if (cmd) {
            int needQuote = args && args[0] && path[0] != '"';
            WCHAR *c = cmd;
            if (needQuote) *c++ = '"';
            memcpy(c, path, pl * sizeof(WCHAR)); c += pl;
            if (needQuote) *c++ = '"';
            if (args && args[0]) { *c++ = ' '; memcpy(c, args, al * sizeof(WCHAR)); c += al; }
            *c = 0;
            r = ShellExecuteW(NULL, L"open", cmd, NULL, (dir && dir[0]) ? dir : NULL, SW_SHOWNORMAL);
            if ((INT_PTR)r <= 32) r = NULL;
            wfree(cmd);
        }
    }
    if (!r) {
        WCHAR msg[600];
        WCHAR *m = wcpy(msg, L"无法启动：\n");
        size_t l = wlen(e->path); if (l > 500) l = 500;
        memcpy(m, e->path, l * sizeof(WCHAR)); m[l] = 0;
        MessageBoxW(NULL, msg, APP_NAME, MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    }
    wfree(path); wfree(args); wfree(dir);
}

/* ======================= 托盘图标 ======================= */

static void trayAdd(HWND hwnd)
{
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(IDI_APP));
    wcpy(nid.szTip, APP_NAME L" - 快捷键启动器");
    Shell_NotifyIconW(NIM_ADD, &nid);
}

static void trayRemove(HWND hwnd)
{
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

/* ======================= 主窗口 ======================= */

static void listRefresh(void)
{
    if (!g_list) return;
    ListView_DeleteAllItems(g_list);
    int i;
    for (i = 0; i < g_cfg.count; i++) {
        Entry *e = &g_cfg.items[i];
        WCHAR hk[128];
        formatHotkey(hk, 128, e->mods, e->vk);
        LVITEMW it;
        memset(&it, 0, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = e->name ? e->name : L"";
        ListView_InsertItem(g_list, &it);
        ListView_SetItemText(g_list, i, 1, hk);
        ListView_SetItemText(g_list, i, 2, e->path ? e->path : L"");
        ListView_SetItemText(g_list, i, 3, e->args ? e->args : L"");
    }
    WCHAR buf[160], nb[16];
    wcpy(buf, L"共 ");
    wcat(buf, witoa((unsigned)g_cfg.count, nb));
    wcat(buf, L" 项  ·  双击编辑，右键更多操作  ·  关闭窗口后驻留托盘继续生效");
    SetWindowTextW(g_status, buf);
}

static int selectedIndex(void)
{
    return ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
}

static void msgBox(const WCHAR *text)
{
    MessageBoxW(g_dlgOpen ? GetActiveWindow() : g_hwnd, text, APP_NAME, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
}

/* ======================= 编辑对话框 ======================= */

typedef struct {
    WCHAR *name, *path, *args, *dir;
    UINT mods, vk;
    int selfIdx;    /* -1 新增；>=0 编辑的条目下标 */
} EditData;

static void editDataFree(EditData *d)
{
    wfree(d->name); wfree(d->path); wfree(d->args); wfree(d->dir);
    memset(d, 0, sizeof(*d));
}

static WCHAR *getDlgText(HWND dlg, int id)
{
    HWND h = GetDlgItem(dlg, id);
    int n = GetWindowTextLengthW(h);
    WCHAR *buf = HeapAlloc(GetProcessHeap(), 0, (size_t)(n + 1) * sizeof(WCHAR));
    if (!buf) return wdup(L"");
    GetWindowTextW(h, buf, n + 1);
    return buf;
}

static void hkUpdateLabel(HWND dlg, UINT mods, UINT vk)
{
    WCHAR buf[160];
    if (vk) formatHotkey(buf, 128, mods, vk);
    else wcpy(buf, L"点击此处，然后按下组合键");
    SetDlgItemTextW(dlg, EDT_HK, buf);
}

/* 热键捕获框（只读 EDIT 的子类化过程；用 SetWindowLongPtr 而非 comctl32 的 SetWindowSubclass，
 * 避免静态导入 comctl32.dll） */
static WNDPROC g_hkOldProc;
static UINT g_hkMods, g_hkVk;

static LRESULT CALLBACK hkSubProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) {
        UINT vk = (UINT)w;
        UINT mods = 0;
        if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
        if (GetKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
        if (GetKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
        if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) mods |= MOD_WIN;
        if (mods == 0 && vk == VK_ESCAPE) { PostMessageW(GetParent(h), WM_COMMAND, IDCANCEL, 0); return 0; }
        if (mods == 0 && vk == VK_RETURN) { PostMessageW(GetParent(h), WM_COMMAND, IDOK, 0); return 0; }
        if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) return 0; /* 等待主键 */
        g_hkMods = mods; g_hkVk = vk;
        hkUpdateLabel(GetParent(h), mods, vk);
        return 0;
    }
    if (m == WM_SYSCHAR || m == WM_CHAR) return 0;
    if (m == WM_GETDLGCODE) return DLGC_WANTALLKEYS | DLGC_WANTCHARS | DLGC_WANTARROWS;
    if (m == WM_NCDESTROY) {
        if (g_hkOldProc) { SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)g_hkOldProc); g_hkOldProc = NULL; }
    }
    return CallWindowProcW(g_hkOldProc, h, m, w, l);
}

static void editCommit(HWND dlg, EditData *d)
{
    wfree(d->name); wfree(d->path); wfree(d->args); wfree(d->dir);
    d->name = getDlgText(dlg, EDT_NAME);
    d->path = getDlgText(dlg, EDT_PATH);
    d->args = getDlgText(dlg, EDT_ARGS);
    d->dir = getDlgText(dlg, EDT_DIR);
    d->mods = g_hkMods; d->vk = g_hkVk;
}

static void trimInPlace(WCHAR *s)
{
    WCHAR *a = s;
    while (*a == ' ' || *a == '\t') a++;
    size_t n = wlen(a);
    while (n && (a[n - 1] == ' ' || a[n - 1] == '\t')) n--;
    if (a != s) memmove(s, a, n * sizeof(WCHAR));
    s[n] = 0;
}

static void editNormalize(EditData *d)
{
    trimInPlace(d->name); trimInPlace(d->path); trimInPlace(d->args); trimInPlace(d->dir);
    /* 去掉路径两端引号 */
    size_t n = wlen(d->path);
    if (n >= 2 && d->path[0] == '"' && d->path[n - 1] == '"') { memmove(d->path, d->path + 1, (n - 1) * sizeof(WCHAR)); d->path[n - 2] = 0; }
    /* 名称留空时取文件名 */
    if (!d->name[0] && d->path[0]) {
        const WCHAR *p = d->path + wlen(d->path);
        while (p > d->path && p[-1] != '\\' && p[-1] != '/') p--;
        size_t k = wlen(p); if (k > 60) k = 60;
        wfree(d->name); d->name = wdupn(p, k);
    }
}

static int editValidate(EditData *d)
{
    if (!d->name[0]) { msgBox(L"请输入名称。"); return 0; }
    if (!d->path[0]) { msgBox(L"请输入程序路径。"); return 0; }
    if (wlen(d->name) > 100) { msgBox(L"名称过长（最多 100 个字符）。"); return 0; }
    if (!d->vk) { msgBox(L"请点击热键框并按下组合键。"); return 0; }
    int i;
    for (i = 0; i < g_cfg.count; i++) {
        if (i == d->selfIdx) continue;
        Entry *e = &g_cfg.items[i];
        if (e->vk == d->vk && e->mods == d->mods) {
            WCHAR m[320];
            WCHAR *p = wcpy(m, L"热键已被「");
            p = wcpy(p, e->name);
            wcpy(p, L"」占用，请更换。");
            msgBox(m);
            return 0;
        }
        if (!wcmp(e->name, d->name)) {
            WCHAR m[320];
            WCHAR *p = wcpy(m, L"名称「");
            p = wcpy(p, d->name);
            wcpy(p, L"」已存在，请更换。");
            msgBox(m);
            return 0;
        }
    }
    return 1;
}

static void editBrowse(HWND dlg)
{
    WCHAR file[MAX_PATH * 2];
    file[0] = 0;
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = dlg;
    ofn.lpstrFilter = L"程序 (*.exe;*.lnk;*.bat;*.cmd)\0*.exe;*.lnk;*.bat;*.cmd\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    ofn.lpstrTitle = L"选择要启动的程序";
    typedef BOOL (WINAPI *PFN_Open)(LPOPENFILENAMEW);
    HMODULE m = LoadLibraryW(L"comdlg32.dll");
    PFN_Open pfn = m ? (PFN_Open)(void *)GetProcAddress(m, "GetOpenFileNameW") : NULL;
    BOOL picked = pfn ? pfn(&ofn) : FALSE;
    if (m) FreeLibrary(m);
    if (picked) {
        SetDlgItemTextW(dlg, EDT_PATH, file);
        WCHAR name[256];
        if (!GetDlgItemTextW(dlg, EDT_NAME, name, 256)) {
            const WCHAR *p = file + wlen(file);
            while (p > file && p[-1] != '\\' && p[-1] != '/') p--;
            WCHAR stem[256];
            wcpy(stem, p);
            WCHAR *dot = stem;
            while (*dot && *dot != '.') dot++;
            if (*dot == '.' && dot != stem) *dot = 0;
            SetDlgItemTextW(dlg, EDT_NAME, stem);
        }
    }
}

/* 以像素为单位精确排布对话框控件并居中（对话框单位受系统字体影响，不可靠） */
static void layoutEditDlg(HWND dlg)
{
    #define PX(v) MulDiv((v), g_dpi, 96)
    const int pad = PX(16), lblW = PX(74), edX = PX(90), W = PX(580), rowH = PX(25), gap = PX(9);
    const int edW = W - edX - pad, btnW = PX(80), btnH = PX(27);
    int y = PX(14), i;

    struct { int cid, x, y, w, h; } pos[16];
    int n = 0;
    #define PUT(cid_, px_, py_, pw_, ph_) do { pos[n].cid = (cid_); pos[n].x = (px_); pos[n].y = (py_); pos[n].w = (pw_); pos[n].h = (ph_); n++; } while (0)
    PUT(LBL_NAME, pad, y, lblW, rowH); PUT(EDT_NAME, edX, y, edW, rowH); y += rowH + gap;
    PUT(LBL_PATH, pad, y, lblW, rowH); PUT(EDT_PATH, edX, y, edW - btnW - PX(6), rowH); PUT(BTN_BROWSE, edX + edW - btnW, y, btnW, rowH); y += rowH + gap;
    PUT(LBL_ARGS, pad, y, lblW, rowH); PUT(EDT_ARGS, edX, y, edW, rowH); y += rowH + gap;
    PUT(LBL_DIR, pad, y, lblW, rowH); PUT(EDT_DIR, edX, y, edW, rowH); y += rowH + gap + PX(4);
    PUT(LBL_HK, pad, y, lblW, rowH + PX(10)); PUT(EDT_HK, edX, y, edW, rowH + PX(10)); y += rowH + PX(10) + gap + PX(4);
    PUT(IDC_HINT, pad, y, W - pad * 2, PX(40)); y += PX(46);
    PUT(IDOK, W - pad - btnW * 2 - PX(8), y, btnW, btnH); PUT(IDCANCEL, W - pad - btnW, y, btnW, btnH); y += btnH + PX(16);
    #undef PUT
    for (i = 0; i < n; i++) MoveWindow(GetDlgItem(dlg, pos[i].cid), pos[i].x, pos[i].y, pos[i].w, pos[i].h, FALSE);
    /* 调整对话框大小并相对 owner 居中 */
    RECT rc;
    rc.left = 0; rc.top = 0; rc.right = W; rc.bottom = y;
    DWORD st = (DWORD)GetWindowLongPtrW(dlg, GWL_STYLE), ex = (DWORD)GetWindowLongPtrW(dlg, GWL_EXSTYLE);
    AdjustWindowRectEx(&rc, st, FALSE, ex);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    RECT orc;
    HWND owner = GetWindow(dlg, GW_OWNER);
    if (owner && GetWindowRect(owner, &orc)) {
        int cx = (orc.left + orc.right - ww) / 2, cy = (orc.top + orc.bottom - wh) / 2;
        SetWindowPos(dlg, NULL, cx, cy, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        SetWindowPos(dlg, NULL, 0, 0, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
    }
    #undef PX
}

static INT_PTR CALLBACK editDlgProc(HWND dlg, UINT m, WPARAM w, LPARAM l)
{
    EditData *d = (EditData *)GetWindowLongPtrW(dlg, DWLP_USER);
    switch (m) {
    case WM_INITDIALOG: {
        d = (EditData *)l;
        SetWindowLongPtrW(dlg, DWLP_USER, (LONG_PTR)d);
        if (g_font) {
            HWND ch = GetWindow(dlg, GW_CHILD);
            while (ch) { SendMessageW(ch, WM_SETFONT, (WPARAM)g_font, FALSE); ch = GetWindow(ch, GW_HWNDNEXT); }
        }
        SetDlgItemTextW(dlg, EDT_NAME, d->name ? d->name : L"");
        SetDlgItemTextW(dlg, EDT_PATH, d->path ? d->path : L"");
        SetDlgItemTextW(dlg, EDT_ARGS, d->args ? d->args : L"");
        SetDlgItemTextW(dlg, EDT_DIR, d->dir ? d->dir : L"");
        hkUpdateLabel(dlg, d->mods, d->vk);
        {
            HWND hk = GetDlgItem(dlg, EDT_HK);
            g_hkMods = d->mods; g_hkVk = d->vk;
            g_hkOldProc = (WNDPROC)SetWindowLongPtrW(hk, GWLP_WNDPROC, (LONG_PTR)hkSubProc);
        }
        if (d->selfIdx < 0) SetDlgItemTextW(dlg, IDOK, L"添加");
        layoutEditDlg(dlg);
        SetFocus(GetDlgItem(dlg, d->selfIdx < 0 ? EDT_NAME : EDT_HK));
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK:
            if (!d) return TRUE;
            editCommit(dlg, d);
            editNormalize(d);
            if (editValidate(d)) EndDialog(dlg, 1);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, 0);
            return TRUE;
        case BTN_BROWSE:
            editBrowse(dlg);
            return TRUE;
        }
        break;
    case WM_CTLCOLORSTATIC:
        if (GetDlgCtrlID((HWND)l) == EDT_HK) {
            SetBkColor((HDC)w, GetSysColor(COLOR_WINDOW));
            SetTextColor((HDC)w, GetSysColor(COLOR_WINDOWTEXT));
            return (INT_PTR)GetSysColorBrush(COLOR_WINDOW);
        }
        break;
    case WM_DESTROY:
        g_hkOldProc = NULL;
        break;
    }
    return FALSE;
}

/* 在内存中构造对话框模板（注意: DLGTEMPLATE 为 18 字节、DLGITEMTEMPLATE 为 18 字节，
 * 均小于 C 结构体对齐后的 sizeof，必须逐字段写入） */
typedef struct { BYTE *buf; BYTE *p; size_t cap; int items; } Tpl;

static int tplPut(Tpl *t, const void *src, size_t n)
{
    if ((size_t)(t->p - t->buf) + n > t->cap) return 0;
    memcpy(t->p, src, n);
    t->p += n;
    return 1;
}
static void tplAlign(Tpl *t) { t->p = (BYTE *)(((uintptr_t)t->p + 3) & ~(uintptr_t)3); }

static void tplItem(Tpl *t, int dpi, DWORD style, int px, int py, int pw, int ph, WORD id, WORD cls, const WCHAR *text)
{
    int ux = MulDiv(dpi, 6, 96), uy = MulDiv(dpi, 13, 96);
    if (ux < 1) ux = 1;
    if (uy < 1) uy = 1;
    tplAlign(t);
    /* 逐字段写 DLGITEMTEMPLATE（18 字节） */
    DWORD st = style, ex = 0;
    WORD x = (WORD)(px * 4 / ux), y = (WORD)(py * 8 / uy), cx = (WORD)(pw * 4 / ux), cy = (WORD)(ph * 8 / uy);
    if (!tplPut(t, &st, 4) || !tplPut(t, &ex, 4) || !tplPut(t, &x, 2) || !tplPut(t, &y, 2) || !tplPut(t, &cx, 2) || !tplPut(t, &cy, 2) || !tplPut(t, &id, 2)) return;
    WORD magic = 0xFFFF;
    tplPut(t, &magic, 2); tplPut(t, &cls, 2);
    size_t n = wlen(text) + 1;
    if (!tplPut(t, text, n * sizeof(WCHAR))) return;
    WORD cd = 0;                      /* creation data: 必须显式写入 WORD 0 */
    tplPut(t, &cd, 2);
    t->items++;
}

static DLGTEMPLATE *buildEditTemplate(int isEdit, int dpi)
{
    int ux = MulDiv(dpi, 6, 96), uy = MulDiv(dpi, 13, 96);
    if (ux < 1) ux = 1;
    if (uy < 1) uy = 1;
    const int W = 580, rowH = 24, gap = 9, lblW = 70, edX = 84, edW = W - edX - 16;
    BYTE *buf = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 4096);
    if (!buf) return NULL;
    Tpl t;
    t.buf = t.p = buf; t.cap = 4096; t.items = 0;
    DLGTEMPLATE *dt = (DLGTEMPLATE *)buf;
    dt->style = DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    dt->dwExtendedStyle = 0;
    dt->cdit = 0;
    dt->x = 0; dt->y = 0; dt->cx = (short)(W * 4 / ux); dt->cy = 0;
    t.p = buf + 18;
    { WORD z = 0; tplPut(&t, &z, 2); tplPut(&t, &z, 2); }   /* 无菜单、默认对话框类 */
    const WCHAR *title = isEdit ? L"编辑快捷键" : L"添加快捷键";
    tplPut(&t, title, (wlen(title) + 1) * sizeof(WCHAR));

    const DWORD LBL = WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE | SS_LEFT;
    const DWORD EDT = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON;
    const WORD C_STATIC = 0x0082, C_EDIT = 0x0081, C_BUTTON = 0x0080;
    int y = 14;
    tplItem(&t, dpi, LBL, 16, y, lblW, rowH, LBL_NAME, C_STATIC, L"名称：");
    tplItem(&t, dpi, EDT, edX, y, edW, rowH, EDT_NAME, C_EDIT, L"");
    y += rowH + gap;
    tplItem(&t, dpi, LBL, 16, y, lblW, rowH, LBL_PATH, C_STATIC, L"路径：");
    tplItem(&t, dpi, EDT, edX, y, edW - 86, rowH, EDT_PATH, C_EDIT, L"");
    tplItem(&t, dpi, BTN, edX + edW - 80, y, 80, rowH, BTN_BROWSE, C_BUTTON, L"浏览…");
    y += rowH + gap;
    tplItem(&t, dpi, LBL, 16, y, lblW, rowH, LBL_ARGS, C_STATIC, L"参数：");
    tplItem(&t, dpi, EDT, edX, y, edW, rowH, EDT_ARGS, C_EDIT, L"");
    y += rowH + gap;
    tplItem(&t, dpi, LBL, 16, y, lblW, rowH, LBL_DIR, C_STATIC, L"起始目录：");
    tplItem(&t, dpi, EDT, edX, y, edW, rowH, EDT_DIR, C_EDIT, L"");
    y += rowH + gap + 4;
    tplItem(&t, dpi, LBL, 16, y, lblW, rowH + 10, LBL_HK, C_STATIC, L"热键：");
    tplItem(&t, dpi, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_READONLY | ES_CENTER, edX, y, edW, rowH + 10, EDT_HK, C_EDIT, L"");
    y += rowH + 10 + gap + 4;
    tplItem(&t, dpi, WS_CHILD | WS_VISIBLE | SS_LEFT, 16, y, W - 32, 40, IDC_HINT, C_STATIC,
        L"点击热键框后直接按下组合键（如 Ctrl+Alt+F1）。\r\n路径支持环境变量与相对路径；也可直接填写网址、文件夹或 .lnk 快捷方式。");
    y += 44;
    tplItem(&t, dpi, BTN | BS_DEFPUSHBUTTON, W - 16 - 80 * 2 - 8, y, 80, rowH + 4, IDOK, C_BUTTON, L"确定");
    tplItem(&t, dpi, BTN, W - 16 - 80, y, 80, rowH + 4, IDCANCEL, C_BUTTON, L"取消");
    dt->cdit = (WORD)t.items;
    dt->cy = (short)((y + rowH + 4 + 16) * 8 / uy);
    return dt;
}

static int runEditDialog(HWND owner, EditData *d)
{
    DLGTEMPLATE *tpl = buildEditTemplate(d->selfIdx >= 0, g_dpi);
    if (!tpl) return 0;
    g_dlgOpen++;
    INT_PTR r = DialogBoxIndirectParamW(g_inst, tpl, owner, editDlgProc, (LPARAM)d);
    wfree(tpl);
    g_dlgOpen--;
    trimWorkingSet();
    return r == 1;
}

static void warnConflict(const Entry *e)
{
    WCHAR hk[128], m[220];
    formatHotkey(hk, 128, e->mods, e->vk);
    WCHAR *p = wcpy(m, L"快捷键 ");
    p = wcpy(p, hk);
    wcpy(p, L" 被其他程序占用，已保存但当前无法生效。");
    msgBox(m);
}

static void addFlow(HWND hwnd)
{
    EditData d;
    memset(&d, 0, sizeof(d));
    d.selfIdx = -1;
    if (runEditDialog(hwnd, &d)) {
        Entry *e = cfgNewEntry();
        if (!e) { editDataFree(&d); msgBox(L"条目数量已达上限。"); return; }
        wfree(e->name); wfree(e->path); wfree(e->args); wfree(e->dir);
        e->name = d.name; e->path = d.path; e->args = d.args; e->dir = d.dir;
        e->mods = d.mods; e->vk = d.vk;
        int r = regEntry(g_cfg.count - 1, 1);
        cfgSave();
        listRefresh();
        if (r == 0) warnConflict(e);
    } else {
        editDataFree(&d);
    }
}

static void editFlow(HWND hwnd)
{
    int idx = selectedIndex();
    if (idx < 0 || idx >= g_cfg.count) return;
    Entry *e = &g_cfg.items[idx];
    EditData d;
    memset(&d, 0, sizeof(d));
    d.name = wdup(e->name); d.path = wdup(e->path); d.args = wdup(e->args); d.dir = wdup(e->dir);
    d.mods = e->mods; d.vk = e->vk;
    d.selfIdx = idx;
    if (runEditDialog(hwnd, &d)) {
        regEntry(idx, 0);
        freeEntry(e);
        e->name = d.name; e->path = d.path; e->args = d.args; e->dir = d.dir;
        e->mods = d.mods; e->vk = d.vk;
        int r = regEntry(idx, 1);
        cfgSave();
        listRefresh();
        if (r == 0) warnConflict(e);
    } else {
        editDataFree(&d);
    }
}

static void delFlow(HWND hwnd)
{
    int idx = selectedIndex();
    if (idx < 0 || idx >= g_cfg.count) return;
    Entry *e = &g_cfg.items[idx];
    WCHAR m[320];
    WCHAR *p = wcpy(m, L"确定删除「");
    p = wcpy(p, e->name);
    wcpy(p, L"」吗？");
    if (MessageBoxW(hwnd, m, APP_NAME, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    unregAll();
    freeEntry(e);
    int i;
    for (i = idx; i < g_cfg.count - 1; i++) g_cfg.items[i] = g_cfg.items[i + 1];
    g_cfg.count--;
    memset(&g_cfg.items[g_cfg.count], 0, sizeof(Entry));
    regAll();
    cfgSave();
    listRefresh();
}

static void openConfigFile(void)
{
    if (!g_iniPath[0]) return;
    ShellExecuteW(NULL, L"open", L"notepad.exe", g_iniPath, NULL, SW_SHOWNORMAL);
}

static void layoutMain(HWND hwnd);

static void destroyUI(HWND hwnd)
{
    if (!g_ui) return;
    g_ui = 0;
    HWND ch = GetWindow(hwnd, GW_CHILD);
    while (ch) { HWND nx = GetWindow(ch, GW_HWNDNEXT); DestroyWindow(ch); ch = nx; }
    g_list = NULL; g_status = NULL;
    if (g_font) { DeleteObject(g_font); g_font = NULL; }
    if (g_hComctl) { FreeLibrary(g_hComctl); g_hComctl = NULL; }
}

static void ensureUI(HWND hwnd)
{
    if (g_ui) return;
    g_ui = 1;
    /* 首次显示时才加载 comctl32 并创建控件；常驻托盘时不占用这部分内存 */
    g_hComctl = LoadLibraryW(L"comctl32.dll");
    if (g_hComctl) {
        typedef BOOL (WINAPI *PFN_ICC)(const INITCOMMONCONTROLSEX *);
        PFN_ICC pfn = (PFN_ICC)(void *)GetProcAddress(g_hComctl, "InitCommonControlsEx");
        if (pfn) { INITCOMMONCONTROLSEX icc; icc.dwSize = sizeof(icc); icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES; pfn(&icc); }
    }
    NONCLIENTMETRICSW ncm;
    memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    g_list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
        0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_LIST, g_inst, NULL);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    if (g_font) SendMessageW(g_list, WM_SETFONT, (WPARAM)g_font, FALSE);

    static const struct { const WCHAR *t; int w; } cols[] = {
        { L"名称", 140 }, { L"快捷键", 140 }, { L"路径", 330 }, { L"参数", 140 },
    };
    int i;
    for (i = 0; i < 4; i++) {
        LVCOLUMNW c;
        memset(&c, 0, sizeof(c));
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;
        c.fmt = LVCFMT_LEFT;
        c.cx = MulDiv(cols[i].w, g_dpi, 96);
        c.pszText = (LPWSTR)cols[i].t;
        c.iSubItem = i;
        ListView_InsertColumn(g_list, i, &c);
    }
    static const WCHAR *const btnTxt[4] = { L"添加", L"编辑", L"删除", L"打开配置" };
    static const int btnId[4] = { IDC_BTN_ADD, IDC_BTN_EDIT, IDC_BTN_DEL, IDC_BTN_OPEN };
    static const int widths[4] = { 84, 84, 84, 96 };
    int x = MulDiv(10, g_dpi, 96), gap = MulDiv(8, g_dpi, 96);
    for (i = 0; i < 4; i++) {
        int bw = MulDiv(widths[i], g_dpi, 96);
        HWND b = CreateWindowExW(0, L"BUTTON", btnTxt[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            x, 0, bw, MulDiv(30, g_dpi, 96), hwnd, (HMENU)(INT_PTR)btnId[i], g_inst, NULL);
        if (g_font) SendMessageW(b, WM_SETFONT, (WPARAM)g_font, FALSE);
        x += bw + gap;
    }
    g_status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE | SS_LEFT,
        0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_STATUS, g_inst, NULL);
    if (g_font) SendMessageW(g_status, WM_SETFONT, (WPARAM)g_font, FALSE);
    layoutMain(hwnd);
    listRefresh();
}

static void trimIdle(HWND hwnd)
{
    if (IsWindowVisible(hwnd)) return;
    trimWorkingSet();
}

static void showMain(HWND hwnd)
{
    if (!g_ui) ensureUI(hwnd);
    listRefresh();
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
}

static void layoutMain(HWND hwnd)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
    int pad = MulDiv(10, g_dpi, 96);
    int btnH = MulDiv(30, g_dpi, 96);
    int statH = MulDiv(22, g_dpi, 96);
    int listH = ch - pad * 2 - btnH - statH - MulDiv(8, g_dpi, 96);
    if (listH < 40) listH = 40;
    MoveWindow(g_list, pad, pad, cw - pad * 2, listH, TRUE);
    int y = pad + listH + MulDiv(8, g_dpi, 96);
    static const int ids[4] = { IDC_BTN_ADD, IDC_BTN_EDIT, IDC_BTN_DEL, IDC_BTN_OPEN };
    static const int widths[4] = { 84, 84, 84, 96 };
    int x = pad, gap = MulDiv(8, g_dpi, 96), i;
    for (i = 0; i < 4; i++) {
        int bw = MulDiv(widths[i], g_dpi, 96);
        MoveWindow(GetDlgItem(hwnd, ids[i]), x, y, bw, btnH, TRUE);
        x += bw + gap;
    }
    MoveWindow(g_status, pad, y + btnH + MulDiv(4, g_dpi, 96), cw - pad * 2, statH, TRUE);
}

static LRESULT CALLBACK wndProc(HWND hwnd, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE:
        return 0;
    case WM_SIZE:
        if (g_list) layoutMain(hwnd);
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)l;
        mmi->ptMinTrackSize.x = MulDiv(640, g_dpi, 96);
        mmi->ptMinTrackSize.y = MulDiv(360, g_dpi, 96);
        return 0;
    }
    case WM_HOTKEY: {
        if (g_dlgOpen) return 0;
        launchEntry((int)w - HOTID_BASE);
        PostMessageW(hwnd, WM_APP_TRIM, 0, 0);
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_BTN_ADD: addFlow(hwnd); return 0;
        case IDC_BTN_EDIT: editFlow(hwnd); return 0;
        case IDC_BTN_DEL: delFlow(hwnd); return 0;
        case IDC_BTN_OPEN: openConfigFile(); return 0;
        }
        break;
    case WM_NOTIFY: {
        NMHDR *nh = (NMHDR *)l;
        if (nh->idFrom == IDC_LIST) {
            if (nh->code == NM_DBLCLK) {
                int idx = ((NMITEMACTIVATE *)l)->iItem;
                if (idx >= 0) editFlow(hwnd);
                return 0;
            }
            if (nh->code == NM_RCLICK) {
                int idx = ((NMITEMACTIVATE *)l)->iItem;
                if (idx < 0) return 0;
                ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
                ListView_SetItemState(g_list, idx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                POINT pt;
                GetCursorPos(&pt);
                HMENU menu = CreatePopupMenu();
                AppendMenuW(menu, MF_STRING, 1, L"启动");
                AppendMenuW(menu, MF_STRING, 2, L"编辑…");
                AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
                AppendMenuW(menu, MF_STRING, 3, L"删除");
                SetForegroundWindow(hwnd);
                int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
                DestroyMenu(menu);
                if (cmd == 1) launchEntry(idx);
                else if (cmd == 2) editFlow(hwnd);
                else if (cmd == 3) delFlow(hwnd);
                return 0;
            }
        }
        break;
    }
    case WM_TRAY:
        if (l == WM_LBUTTONDBLCLK) {
            showMain(hwnd);
        } else if (l == WM_RBUTTONUP || l == WM_CONTEXTMENU) {
            POINT pt;
            GetCursorPos(&pt);
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, 1, L"打开主界面");
            AppendMenuW(menu, MF_STRING, 2, L"打开配置文件");
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuW(menu, MF_STRING, 3, L"退出");
            SetForegroundWindow(hwnd);
            int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
            DestroyMenu(menu);
            PostMessageW(hwnd, WM_NULL, 0, 0);
            if (cmd == 1) showMain(hwnd);
            else if (cmd == 2) openConfigFile();
            else if (cmd == 3) PostMessageW(hwnd, WM_APP_EXIT, 0, 0);
        }
        return 0;
    case WM_CLOSE:
        ShowWindow(hwnd, SW_HIDE);   /* 关闭主窗口 = 隐藏到托盘，快捷键继续生效 */
        destroyUI(hwnd);
        trimWorkingSet();
        return 0;
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (w) { unregAll(); cfgSave(); }
        return 0;
    case WM_DESTROY:
        unregAll();
        if (g_iniPath[0]) cfgSave();
        trayRemove(hwnd);
        destroyUI(hwnd);
        PostQuitMessage(0);
        return 0;
    case WM_APP_TRIM:
        trimIdle(hwnd);
        return 0;
    case WM_APP_EXIT:
        DestroyWindow(hwnd);   /* 真正退出（WM_CLOSE 只负责隐藏到托盘） */
        return 0;
    case WM_SHOWWINDOW:
        if (!w) PostMessageW(hwnd, WM_APP_TRIM, 0, 0);
        break;
    default:
        if (g_msgTaskbarCreated && m == g_msgTaskbarCreated) { trayAdd(hwnd); return 0; }
    }
    return DefWindowProcW(hwnd, m, w, l);
}

/* ======================= 入口 ======================= */

static int g_argAdd;

static void initIniPath(void)
{
    WCHAR exeDir[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exeDir, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        DWORD i = n;
        while (i > 0 && exeDir[i - 1] != '\\' && exeDir[i - 1] != '/') i--;
        if (i > 0) {
            exeDir[i] = 0;
            WCHAR p[MAX_PATH];
            size_t dl = wlen(exeDir);
            if (dl + wlen(CFG_NAME) + 2 < MAX_PATH) {
                memcpy(p, exeDir, dl * sizeof(WCHAR));
                memcpy(p + dl, L"\\" CFG_NAME, (wlen(CFG_NAME) + 2) * sizeof(WCHAR));
                if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) lstrcpynW(g_iniPath, p, MAX_PATH);
            }
            if (!g_iniPath[0]) {
                /* exe 目录可写 -> 便携模式；否则 %APPDATA%\FastKey */
                WCHAR probe[MAX_PATH];
                if (dl + 14 < MAX_PATH) {
                    memcpy(probe, exeDir, dl * sizeof(WCHAR));
                    memcpy(probe + dl, L"\\FastKey.tmp", 26);
                    HANDLE h = CreateFileW(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
                    if (h != INVALID_HANDLE_VALUE) {
                        CloseHandle(h);
                        memcpy(g_iniPath, exeDir, dl * sizeof(WCHAR));
                        memcpy(g_iniPath + dl, L"\\" CFG_NAME, (wlen(CFG_NAME) + 2) * sizeof(WCHAR));
                    }
                }
            }
        }
    }
    if (!g_iniPath[0]) {
        WCHAR appdata[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata))) {
            lstrcpynW(g_iniPath, appdata, MAX_PATH);
            wcat(g_iniPath, L"\\FastKey");
            CreateDirectoryW(g_iniPath, NULL);
            wcat(g_iniPath, L"\\" CFG_NAME);
        }
    }
}

static void ensureAutoStart(void)
{
    HMODULE m = LoadLibraryW(L"advapi32.dll");
    if (!m) return;
    typedef LONG (WINAPI *PFN_GetVal)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
    typedef LONG (WINAPI *PFN_SetVal)(HKEY, LPCWSTR, LPCWSTR, DWORD, const void *, DWORD);
    PFN_GetVal pGet = (PFN_GetVal)(void *)GetProcAddress(m, "RegGetValueW");
    PFN_SetVal pSet = (PFN_SetVal)(void *)GetProcAddress(m, "RegSetKeyValueW");
    const WCHAR *run = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    DWORD sz = 0;
    if (pGet && pSet && pGet(HKEY_CURRENT_USER, run, APP_NAME, 0x00000002 /* RRF_RT_REG_SZ */, NULL, NULL, &sz) != ERROR_SUCCESS) {
        WCHAR exe[MAX_PATH], val[MAX_PATH + 4];
        DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            WCHAR *v = val;
            *v++ = '"';
            memcpy(v, exe, n * sizeof(WCHAR)); v += n;
            *v++ = '"'; *v = 0;
            pSet(HKEY_CURRENT_USER, run, APP_NAME, 1 /* REG_SZ */, val, (DWORD)((wlen(val) + 1) * sizeof(WCHAR)));
        }
    }
    FreeLibrary(m);
}

void WINAPI wWinMainCRTStartup(void)
{
    g_inst = GetModuleHandleW(NULL);
    {
        HDC dc = GetDC(NULL);
        if (dc) { g_dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(NULL, dc); }
        if (g_dpi < 96) g_dpi = 96;
    }
    {
        typedef BOOL (WINAPI *PFN_SPDAC)(DPI_AWARENESS_CONTEXT);
        PFN_SPDAC fn = (PFN_SPDAC)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
        if (fn) fn((DPI_AWARENESS_CONTEXT)-4);
    }

    {
        int argc = 0;
        LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            int i;
            for (i = 1; i < argc; i++) {
                if (!wicmp(argv[i], L"/add") || !wicmp(argv[i], L"-add") || !wicmp(argv[i], L"/a")) g_argAdd = 1;
            }
            LocalFree(argv);
        }
    }

    initIniPath();
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    /* 单实例：已有实例则把 /add 请求转交过去后退出 */
    {
        HANDLE mutex = CreateMutexW(NULL, TRUE, L"Local\\FastKey_SingleInstance");
        if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            HWND old = FindWindowW(L"FastKeyMainWnd", NULL);
            if (old) {
                PostMessageW(old, WM_APP_SHOW, 0, 0);
                if (g_argAdd) PostMessageW(old, WM_APP_ADD, 0, 0);
            }
            ExitProcess(0);
        }
    }

    cfgLoad();

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = g_inst;
    wc.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(IDI_APP));
    wc.hIconSm = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    wc.hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"FastKeyMainWnd";
    RegisterClassExW(&wc);

    int ww = MulDiv(820, g_dpi, 96), wh = MulDiv(480, g_dpi, 96);
    int sx = (GetSystemMetrics(SM_CXSCREEN) - ww) / 2, sy = (GetSystemMetrics(SM_CYSCREEN) - wh) / 2;
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, APP_NAME L" - 快捷键启动器",
        WS_OVERLAPPEDWINDOW, sx, sy, ww, wh, NULL, NULL, g_inst, NULL);
    if (!g_hwnd) ExitProcess(0);

    regAll();
    trayAdd(g_hwnd);
    ensureAutoStart();
    /* 已配置过则静默驻留托盘，不创建任何界面控件（内存最低）；
     * 首次运行或 /add 时显示主界面方便配置。双击 exe 也会唤出已运行实例。 */
    if (g_cfg.count > 0 && !g_argAdd) {
        ShowWindow(g_hwnd, SW_HIDE);
    } else {
        showMain(g_hwnd);
        UpdateWindow(g_hwnd);
    }
    trimWorkingSet();
    if (g_argAdd) PostMessageW(g_hwnd, WM_APP_ADD, 0, 0);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_APP_ADD) { if (!g_dlgOpen) addFlow(g_hwnd); continue; }
        if (msg.message == WM_APP_SHOW) { showMain(g_hwnd); continue; }
        if (msg.message == WM_HOTKEY || msg.message == WM_TRAY) { DispatchMessageW(&msg); continue; }
        if (!IsDialogMessageW(g_hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    ExitProcess((UINT)msg.wParam);
}
