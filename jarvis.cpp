// J.A.R.V.I.S. HUD — один файл (C++ / Win32 / GDI+). Не собрано на Windows: проверьте сборку.
// Сборка: cl /utf-8 /O2 /EHsc jarvis.cpp /link /SUBSYSTEM:WINDOWS. ЛКМ — панели; реактор — перенос окна; ПКМ — меню.
// Ctrl+Alt+J — сквозные клики; Ctrl+Alt+K — показать/скрыть. Настройки: jarvis-hud.ini рядом с EXE.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <winsock2.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cmath>
#include <cwchar>
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "iphlpapi.lib")
using namespace Gdiplus;

enum { HK_CLICK = 1, HK_SHOW, TM_ANIM = 10, TM_METRIC, IDM_TOP = 101, IDM_CLICK, IDM_OPAQUE, IDM_TRANSP, IDM_EXIT };
constexpr int W = 760, H = 440, PW = 220, PH = 112, NP = 6, CX = 380, CY = 200;
constexpr DWORD kLoopback = 24;  // IF_TYPE_SOFTWARE_LOOPBACK
struct Panel { int x, y; wchar_t name[24], big[32], sm[64]; float frac; bool hover; };
static Panel P[NP] = { {20, 20, L"ЦП"}, {20, 150, L"ОЗУ"}, {20, 280, L"ДИСК C:"}, {520, 20, L"СЕТЬ"}, {520, 150, L"ПИТАНИЕ"}, {520, 280, L"СИСТЕМА"} };
static HWND g_hwnd; static HDC g_mem; static Bitmap* g_canvas; static ULONG_PTR g_gdip; static Font *gBig, *gSm, *gTl, *gMini;
static wchar_t g_ini[MAX_PATH];
static int g_alpha = 220, g_top = 1, g_click = 0, g_drag = -1, g_hx = 100, g_hy = 100, g_ac = 255, g_batt = 255;
static POINT g_grab; static float g_ang = 0;
static double g_cpu = -1, g_ram = -1, g_ramU = 0, g_ramT = 0, g_dFree = -1, g_dTot = 0, g_rxs = -1, g_txs = -1;
static ULONGLONG g_idle = 0, g_total = 0, g_tick = 0, g_rx = 0, g_tx = 0, g_up = 0;

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
template <size_t N, typename... A> static void fmt(wchar_t (&b)[N], const wchar_t* f, A... a) { swprintf_s(b, N, f, a...); }
static ULONGLONG ft(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }
static int panelAt(int x, int y) { for (int i = 0; i < NP; i++) if (x >= P[i].x && x < P[i].x + PW && y >= P[i].y && y < P[i].y + PH) return i; return -1; }
static bool onReactor(int x, int y) { int dx = x - CX, dy = y - CY; return dx * dx + dy * dy < 125 * 125; }

// Метрики только из Windows API. Нет данных → «—»; случайных значений нет.
static void sampleMetrics() {
    FILETIME i, k, u; MEMORYSTATUSEX m{ sizeof(m) }; ULARGE_INTEGER fr{}, tot{}; SYSTEM_POWER_STATUS sp{};
    if (GetSystemTimes(&i, &k, &u)) {
        ULONGLONG idle = ft(i), all = ft(k) + ft(u);
        if (g_total && all > g_total) g_cpu = 100.0 * ((all - g_total) - (idle - g_idle)) / (double)(all - g_total);
        g_idle = idle; g_total = all;
    }
    if (GlobalMemoryStatusEx(&m)) { g_ram = m.dwMemoryLoad; g_ramT = m.ullTotalPhys / 1073741824.0; g_ramU = (m.ullTotalPhys - m.ullAvailPhys) / 1073741824.0; }
    if (GetDiskFreeSpaceExW(L"C:\\", &fr, &tot, NULL)) { g_dFree = fr.QuadPart / 1073741824.0; g_dTot = tot.QuadPart / 1073741824.0; }
    ULONGLONG now = GetTickCount64(), rx = 0, tx = 0; PMIB_IF_TABLE2 t = NULL;
    if (GetIfTable2(&t) == NO_ERROR) {
        for (ULONG n = 0; n < t->NumEntries; n++) { const MIB_IF_ROW2& r = t->Table[n]; if (r.OperStatus == IfOperStatusUp && r.Type != kLoopback) { rx += r.InOctets; tx += r.OutOctets; } }
        FreeMibTable(t);
        double dt = (now - g_tick) / 1000.0;
        if (g_tick && dt > 0 && rx >= g_rx && tx >= g_tx) { g_rxs = (rx - g_rx) / dt; g_txs = (tx - g_tx) / dt; }
        g_tick = now; g_rx = rx; g_tx = tx;
    }
    if (GetSystemPowerStatus(&sp)) { g_ac = sp.ACLineStatus; g_batt = sp.BatteryLifePercent; }
    g_up = now / 1000;
}

static void fmtPanels() {
    Panel &c = P[0], &r = P[1], &d = P[2], &n = P[3], &b = P[4], &s = P[5];
    if (g_cpu < 0) { fmt(c.big, L"—"); fmt(c.sm, L"нет данных"); c.frac = -1; }
    else { fmt(c.big, L"%.0f %%", g_cpu); fmt(c.sm, L"загрузка процессора"); c.frac = (float)g_cpu / 100; }
    if (g_ram < 0) { fmt(r.big, L"—"); fmt(r.sm, L"нет данных"); r.frac = -1; }
    else { fmt(r.big, L"%.0f %%", g_ram); fmt(r.sm, L"%.1f из %.1f ГБ", g_ramU, g_ramT); r.frac = (float)g_ram / 100; }
    if (g_dFree < 0) { fmt(d.big, L"—"); fmt(d.sm, L"нет данных"); d.frac = -1; }
    else { fmt(d.big, L"%.0f ГБ", g_dFree); fmt(d.sm, L"свободно из %.0f ГБ", g_dTot); d.frac = (float)(1 - g_dFree / g_dTot); }
    if (g_rxs < 0) { fmt(n.big, L"—"); fmt(n.sm, L"нет данных"); }
    else { fmt(n.big, L"↓ %.2f МБ/с", g_rxs / 1048576); fmt(n.sm, L"↑ %.2f МБ/с", g_txs / 1048576); }
    n.frac = -1;
    if (g_batt != 255) { fmt(b.big, L"%d %%", g_batt); fmt(b.sm, g_ac == 1 ? L"подключено к сети" : L"работа от батареи"); b.frac = g_batt / 100.f; }
    else { fmt(b.big, g_ac == 1 ? L"от сети" : L"—"); fmt(b.sm, g_ac == 1 ? L"батарея не найдена" : L"нет данных"); b.frac = -1; }
    fmt(s.big, L"%llu ч %02llu м", g_up / 3600, g_up % 3600 / 60); fmt(s.sm, L"аптайм Windows"); s.frac = -1;
}

// Оформление: стеклянные панели, неоновые линии и реактор ARC, рисуется в премультиплицированный ARGB.
static void rrect(GraphicsPath& p, float x, float y, float w, float h, float r) {
    p.AddArc(x, y, 2 * r, 2 * r, 180, 90); p.AddArc(x + w - 2 * r, y, 2 * r, 2 * r, 270, 90);
    p.AddArc(x + w - 2 * r, y + h - 2 * r, 2 * r, 2 * r, 0, 90); p.AddArc(x, y + h - 2 * r, 2 * r, 2 * r, 90, 90); p.CloseFigure();
}
static void drawBack(Graphics& g) {
    Pen grid(Color(22, 0, 180, 255), 1.f), br(Color(170, 0, 210, 255), 2.f);
    for (int y = 0; y < H; y += 24) g.DrawLine(&grid, 0.f, (float)y, (float)W, (float)y);
    g.DrawLine(&br, 4.f, 4.f, 40.f, 4.f); g.DrawLine(&br, 4.f, 4.f, 4.f, 40.f);
    g.DrawLine(&br, W - 4.f, H - 4.f, W - 40.f, H - 4.f); g.DrawLine(&br, W - 4.f, H - 4.f, W - 4.f, H - 40.f);
}
static void drawPanel(Graphics& g, const Panel& p) {
    GraphicsPath path; float x = (float)p.x, y = (float)p.y; rrect(path, x, y, PW, PH, 14);
    LinearGradientBrush glass(PointF(x, y), PointF(x, y + PH), Color(p.hover ? 200 : 150, 10, 40, 70), Color(p.hover ? 130 : 90, 4, 16, 34));
    Pen edge(Color(p.hover ? 255 : 140, 0, 200, 255), p.hover ? 2.f : 1.f);
    g.FillPath(&glass, &path); g.DrawPath(&edge, &path);
    SolidBrush acc(Color(255, 0, 210, 255)), txt(Color(255, 210, 245, 255)), dim(Color(255, 130, 180, 210));
    g.DrawString(p.name, -1, gTl, PointF(x + 14, y + 10), &acc);
    g.DrawString(p.big, -1, gBig, PointF(x + 14, y + 28), &txt);
    g.DrawString(p.sm, -1, gSm, PointF(x + 14, y + 70), &dim);
    if (p.frac >= 0) {
        SolidBrush track(Color(80, 0, 120, 160));
        LinearGradientBrush bar(PointF(x + 14, y), PointF(x + PW - 14, y), Color(255, 0, 130, 255), Color(255, 150, 250, 255));
        g.FillRectangle(&track, x + 14, y + PH - 16, PW - 28.f, 5.f);
        g.FillRectangle(&bar, x + 14, y + PH - 16, (PW - 28.f) * (p.frac > 1 ? 1.f : p.frac), 5.f);
    }
}
static void drawReactor(Graphics& g) {
    const float cx = CX, cy = CY, pl = 0.5f + 0.5f * sinf(g_ang * 0.12f);
    for (int k = 0; k < 5; k++) {
        float rr = 66 + 9.f * k;
        SolidBrush glow(Color((BYTE)(34 - 6 * k + 14 * pl), 0, 200, 255));
        g.FillEllipse(&glow, cx - rr, cy - rr, rr * 2, rr * 2);
    }
    Pen ring(Color(170, 0, 200, 255), 2.f), dots(Color(200, 0, 230, 255), 2.f), tick(Color(150, 0, 200, 255), 1.f);
    Pen arc(Color(255, 0, 235, 255), 4.f), arc2(Color(220, 120, 240, 255), 2.f);
    dots.SetDashStyle(DashStyleDot);
    g.DrawEllipse(&ring, cx - 110, cy - 110, 220.f, 220.f);
    g.DrawEllipse(&dots, cx - 122, cy - 122, 244.f, 244.f);
    for (int t = 0; t < 36; t++) {
        double a = t * 3.14159265 / 18, r2 = (t % 3) ? 110.0 : 116.0;
        g.DrawLine(&tick, cx + 100 * (float)cos(a), cy + 100 * (float)sin(a), cx + (float)(r2 * cos(a)), cy + (float)(r2 * sin(a)));
    }
    for (int k = 0; k < 3; k++) g.DrawArc(&arc, cx - 92, cy - 92, 184.f, 184.f, g_ang + 120.f * k, 60.f);
    for (int k = 0; k < 2; k++) g.DrawArc(&arc2, cx - 70, cy - 70, 140.f, 140.f, -1.6f * g_ang + 180.f * k, 90.f);
    const float cr = 20 + 5 * pl;
    SolidBrush halo(Color((BYTE)(50 + 40 * pl), 0, 220, 255)), core(Color(235, 150, 250, 255)), txt(Color(255, 210, 245, 255));
    g.FillEllipse(&halo, cx - cr * 1.8f, cy - cr * 1.8f, cr * 3.6f, cr * 3.6f);
    g.FillEllipse(&core, cx - cr, cy - cr, cr * 2, cr * 2);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t ck[16]; fmt(ck, L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
    StringFormat sf; sf.SetAlignment(StringAlignmentCenter);
    g.DrawString(ck, -1, gBig, RectF(cx - 150, cy + 124, 300, 34), &sf, &txt);
}
static void drawText(Graphics& g) {
    SolidBrush acc(Color(255, 0, 210, 255)), dim(Color(200, 130, 180, 210));
    StringFormat sf; sf.SetAlignment(StringAlignmentCenter);
    g.DrawString(L"J.A.R.V.I.S.", -1, gTl, RectF(230, 22, 300, 24), &sf, &acc);
    g.DrawString(L"GPU · VRAM · FPS · температуры: нет данных", -1, gMini, RectF(0, H - 40.f, W, 16), &sf, &dim);
    g.DrawString(L"Ctrl+Alt+J — сквозные клики · Ctrl+Alt+K — показать/скрыть · ПКМ — меню", -1, gMini, RectF(0, H - 22.f, W, 16), &sf, &dim);
}
static void renderFrame() {
    Graphics g(g_canvas);
    g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    g.Clear(Color(0, 0, 0, 0)); drawBack(g); drawReactor(g);
    for (int i = 0; i < NP; i++) drawPanel(g, P[i]);
    drawText(g);
    POINT src{ 0, 0 }; SIZE sz{ W, H }; BLENDFUNCTION bf{ AC_SRC_OVER, 0, (BYTE)g_alpha, AC_SRC_ALPHA };
    HDC scr = GetDC(NULL);
    UpdateLayeredWindow(g_hwnd, scr, NULL, &sz, g_mem, &src, 0, &bf, ULW_ALPHA);
    ReleaseDC(NULL, scr);
}

// Настройки: jarvis-hud.ini рядом с EXE.
static void setInt(const wchar_t* sec, const wchar_t* key, int v) { wchar_t b[16]; fmt(b, L"%d", v); WritePrivateProfileStringW(sec, key, b, g_ini); }
static void loadCfg() {
    GetModuleFileNameW(NULL, g_ini, MAX_PATH);
    wchar_t* s = wcsrchr(g_ini, L'\\'); lstrcpyW(s ? s + 1 : g_ini, L"jarvis-hud.ini");
    g_hx = GetPrivateProfileIntW(L"hud", L"x", 100, g_ini); g_hy = GetPrivateProfileIntW(L"hud", L"y", 100, g_ini);
    g_alpha = clampi(GetPrivateProfileIntW(L"hud", L"alpha", 220, g_ini), 60, 255);
    g_top = GetPrivateProfileIntW(L"hud", L"topmost", 1, g_ini) ? 1 : 0;
    for (int i = 0; i < NP; i++) {
        wchar_t k[8];
        fmt(k, L"x%d", i); P[i].x = clampi(GetPrivateProfileIntW(L"panels", k, P[i].x, g_ini), 0, W - PW);
        fmt(k, L"y%d", i); P[i].y = clampi(GetPrivateProfileIntW(L"panels", k, P[i].y, g_ini), 0, H - PH);
    }
}
static void saveCfg() {
    RECT r{}; GetWindowRect(g_hwnd, &r);
    setInt(L"hud", L"x", r.left); setInt(L"hud", L"y", r.top); setInt(L"hud", L"alpha", g_alpha); setInt(L"hud", L"topmost", g_top);
    for (int i = 0; i < NP; i++) { wchar_t k[8]; fmt(k, L"x%d", i); setInt(L"panels", k, P[i].x); fmt(k, L"y%d", i); setInt(L"panels", k, P[i].y); }
}

static void applyClick(HWND h) {
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    SetWindowLongW(h, GWL_EXSTYLE, g_click ? (LONG)(ex | WS_EX_TRANSPARENT) : (LONG)(ex & ~WS_EX_TRANSPARENT));
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}
static void applyTop(HWND h) { SetWindowPos(h, g_top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }
static void showMenu(HWND h) {
    POINT pt; GetCursorPos(&pt); HMENU mn = CreatePopupMenu();
    AppendMenuW(mn, MF_STRING | (g_top ? MF_CHECKED : 0), IDM_TOP, L"Поверх окон");
    AppendMenuW(mn, MF_STRING | (g_click ? MF_CHECKED : 0), IDM_CLICK, L"Сквозные клики (Ctrl+Alt+J)");
    AppendMenuW(mn, MF_STRING, IDM_OPAQUE, L"Непрозрачнее"); AppendMenuW(mn, MF_STRING, IDM_TRANSP, L"Прозрачнее");
    AppendMenuW(mn, MF_SEPARATOR, 0, NULL); AppendMenuW(mn, MF_STRING, IDM_EXIT, L"Выход");
    SetForegroundWindow(h);
    int cmd = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL); DestroyMenu(mn);
    if (cmd == IDM_EXIT) { DestroyWindow(h); return; }
    if (cmd == IDM_TOP) { g_top = !g_top; applyTop(h); }
    else if (cmd == IDM_CLICK) { g_click = !g_click; applyClick(h); }
    else if (cmd == IDM_OPAQUE) g_alpha = clampi(g_alpha + 20, 60, 255);
    else if (cmd == IDM_TRANSP) g_alpha = clampi(g_alpha - 20, 60, 255);
    else return;
    saveCfg();
}

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    int mx = GET_X_LPARAM(l), my = GET_Y_LPARAM(l);
    switch (m) {
    case WM_CREATE:
        RegisterHotKey(h, HK_CLICK, MOD_CONTROL | MOD_ALT, 'J'); RegisterHotKey(h, HK_SHOW, MOD_CONTROL | MOD_ALT, 'K');
        SetTimer(h, TM_ANIM, 40, NULL); SetTimer(h, TM_METRIC, 1000, NULL); return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;  // не забирать фокус у игр и окон
    case WM_NCHITTEST: {  // панели — клики; реактор — перенос окна; пустое место — сквозь окно
        POINT pt{ mx, my }; ScreenToClient(h, &pt);
        if (panelAt(pt.x, pt.y) >= 0) return HTCLIENT;
        return onReactor(pt.x, pt.y) ? HTCAPTION : HTTRANSPARENT;
    }
    case WM_LBUTTONDOWN: {
        int i = panelAt(mx, my);
        if (i >= 0) { g_drag = i; g_grab.x = mx - P[i].x; g_grab.y = my - P[i].y; SetCapture(h); }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_drag >= 0) { P[g_drag].x = clampi(mx - g_grab.x, 0, W - PW); P[g_drag].y = clampi(my - g_grab.y, 0, H - PH); renderFrame(); }
        return 0;
    case WM_LBUTTONUP: if (g_drag >= 0) { g_drag = -1; ReleaseCapture(); saveCfg(); } return 0;
    case WM_RBUTTONUP: case WM_NCRBUTTONUP: showMenu(h); return 0;
    case WM_EXITSIZEMOVE: saveCfg(); return 0;
    case WM_HOTKEY:
        if (w == HK_CLICK) { g_click = !g_click; applyClick(h); }
        else if (w == HK_SHOW) ShowWindow(h, IsWindowVisible(h) ? SW_HIDE : SW_SHOWNOACTIVATE);
        return 0;
    case WM_TIMER:
        if (w == TM_METRIC) { sampleMetrics(); fmtPanels(); }
        else if (IsWindowVisible(h)) {
            g_ang += 0.8f; POINT c; GetCursorPos(&c); ScreenToClient(h, &c);
            int hov = panelAt(c.x, c.y); for (int i = 0; i < NP; i++) P[i].hover = (i == hov);
            renderFrame();
        }
        return 0;
    case WM_DESTROY:
        saveCfg(); UnregisterHotKey(h, HK_CLICK); UnregisterHotKey(h, HK_SHOW); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    GdiplusStartupInput gi; GdiplusStartup(&g_gdip, &gi, NULL); loadCfg();
    gBig = new Font(L"Segoe UI", 22, FontStyleBold, UnitPixel); gSm = new Font(L"Segoe UI", 12, FontStyleRegular, UnitPixel);
    gTl = new Font(L"Segoe UI", 12, FontStyleBold, UnitPixel); gMini = new Font(L"Segoe UI", 10, FontStyleRegular, UnitPixel);
    HDC scr = GetDC(NULL); g_mem = CreateCompatibleDC(scr);
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL; SelectObject(g_mem, CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &bits, NULL, 0)); ReleaseDC(NULL, scr);
    g_canvas = new Bitmap(W, H, W * 4, PixelFormat32bppPARGB, (BYTE*)bits);
    WNDCLASSEXW wc{ sizeof(wc) }; wc.lpfnWndProc = wndProc; wc.hInstance = hi; wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.lpszClassName = L"JarvisHUD";
    RegisterClassExW(&wc);
    g_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | (g_top ? WS_EX_TOPMOST : 0), L"JarvisHUD", L"J.A.R.V.I.S.", WS_POPUP, g_hx, g_hy, W, H, NULL, NULL, hi, NULL);
    sampleMetrics(); fmtPanels(); renderFrame(); ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    for (MSG msg; GetMessageW(&msg, NULL, 0, 0) > 0;) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    GdiplusShutdown(g_gdip); return 0;
}