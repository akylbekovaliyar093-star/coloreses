#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <cmath>
#include <string>

static HBITMAP g_snapshot = nullptr;
static HDC g_snapshotDC = nullptr;
static int g_width = 0, g_height = 0;
static ULONGLONG g_started = 0;
static constexpr ULONGLONG DURATION_MS = 8ULL * 60ULL * 1000ULL;
static constexpr UINT_PTR TIMER_ID = 1;

static void CaptureDesktop() {
    g_width = GetSystemMetrics(SM_CXSCREEN);
    g_height = GetSystemMetrics(SM_CYSCREEN);
    HDC screen = GetDC(nullptr);
    g_snapshotDC = CreateCompatibleDC(screen);
    g_snapshot = CreateCompatibleBitmap(screen, g_width, g_height);
    SelectObject(g_snapshotDC, g_snapshot);
    BitBlt(g_snapshotDC, 0, 0, g_width, g_height, screen, 0, 0, SRCCOPY);
    ReleaseDC(nullptr, screen);
}

static void ReleaseSnapshot() {
    if (g_snapshotDC) DeleteDC(g_snapshotDC);
    if (g_snapshot) DeleteObject(g_snapshot);
    g_snapshotDC = nullptr;
    g_snapshot = nullptr;
}

static void ShowPrankNote() {
    ShellExecuteW(nullptr, L"open", L"notepad.exe", nullptr, nullptr, SW_SHOWNORMAL);
    Sleep(900);
    const wchar_t* message = L"this is prank :):):)";
    for (const wchar_t* p = message; *p; ++p) {
        INPUT in[2]{};
        in[0].type = INPUT_KEYBOARD;
        in[0].ki.wScan = *p;
        in[0].ki.dwFlags = KEYEVENTF_UNICODE;
        in[1] = in[0];
        in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
    }
}

static void PaintDistortion(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC target = BeginPaint(hwnd, &ps);
    RECT area{0, 0, g_width, g_height};
    HBRUSH black = (HBRUSH)GetStockObject(BLACK_BRUSH);
    FillRect(target, &area, black);

    if (g_snapshotDC) {
        const ULONGLONG elapsed = GetTickCount64() - g_started;
        const double t = elapsed / 1000.0;
        const int band = 18;
        for (int y = 0; y < g_height; y += band) {
            const int h = min(band, g_height - y);
            const double wave = sin((y * 0.035) + (t * 2.1)) * (10.0 + 16.0 * (0.5 + 0.5 * sin(t * 0.7)));
            const double ripple = sin((y * 0.011) - (t * 1.4)) * 8.0;
            const int dx = (int)(wave + ripple);
            BitBlt(target, dx, y, g_width - dx, h, g_snapshotDC, 0, y, SRCCOPY);
            if (dx > 0) BitBlt(target, 0, y, dx, h, g_snapshotDC, g_width - dx, y, SRCCOPY);
            if (dx < 0) BitBlt(target, 0, y, -dx, h, g_snapshotDC, g_width + dx, y, SRCCOPY);
        }
        const int shake = (int)(sin(t * 8.0) * 3.0);
        if (shake != 0) {
            BitBlt(target, 0, 0, g_width, g_height, target, shake, 0, SRCCOPY);
        }
    }

    SetBkMode(target, TRANSPARENT);
    SetTextColor(target, RGB(255, 255, 255));
    HFONT font = CreateFontW(18, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HFONT old = (HFONT)SelectObject(target, font);
    const wchar_t* hint = L"SCREEN EFFECT PRANK  |  Press ESC to stop";
    RECT hintRect{18, 16, g_width - 18, 48};
    DrawTextW(target, hint, -1, &hintRect, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
    SelectObject(target, old);
    DeleteObject(font);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        g_started = GetTickCount64();
        SetTimer(hwnd, TIMER_ID, 33, nullptr);
        return 0;
    case WM_TIMER:
        if (GetTickCount64() - g_started >= DURATION_MS) {
            KillTimer(hwnd, TIMER_ID);
            DestroyWindow(hwnd);
            return 0;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            KillTimer(hwnd, TIMER_ID);
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_PAINT:
        PaintDistortion(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    CaptureDesktop();
    const wchar_t CLASS_NAME[] = L"ColoresesPrankWindow";
    WNDCLASSW wc{};
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        CLASS_NAME, L"coloreses",
        WS_POPUP | WS_VISIBLE,
        0, 0, g_width, g_height,
        nullptr, nullptr, instance, nullptr
    );

    if (!hwnd) {
        ReleaseSnapshot();
        return 1;
    }

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    ReleaseSnapshot();
    // ESC exits immediately without opening the note; normal timeout shows it.
    if (GetTickCount64() - g_started >= DURATION_MS) ShowPrankNote();
    return 0;
}