#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <cmath>
#include <atomic>
#include <thread>
#include <algorithm>

static HBITMAP g_snapshot = nullptr;
static HDC g_snapshotDC = nullptr;
static int g_width = 0, g_height = 0;
static ULONGLONG g_started = 0;
static constexpr ULONGLONG DURATION_MS = 8ULL * 60ULL * 1000ULL;
static constexpr UINT_PTR TIMER_ID = 1;
static std::atomic<bool> g_soundRunning{false};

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

static void GlitchSoundLoop() {
    // Short, moderate-volume system tones; no audio files or device changes.
    const DWORD tones[][2] = {
        {880, 75}, {520, 65}, {1040, 90},
        {660, 55}, {440, 80}, {990, 65},
        {740, 70}, {370, 95}, {920, 60}
    };
    unsigned index = 0;
    while (g_soundRunning.load()) {
        const DWORD waitMs = 4200 + (GetTickCount() % 2200);
        for (DWORD elapsed = 0; elapsed < waitMs && g_soundRunning.load(); elapsed += 100)
            Sleep(100);
        if (!g_soundRunning.load()) break;
        const auto& tone = tones[index++ % (sizeof(tones) / sizeof(tones[0]))];
        Beep(tone[0], tone[1]);
        if ((index % 3) == 0 && g_soundRunning.load()) {
            Beep(tones[(index + 2) % (sizeof(tones) / sizeof(tones[0]))][0], 55);
        }
    }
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
    FillRect(target, &area, (HBRUSH)GetStockObject(BLACK_BRUSH));

    if (g_snapshotDC) {
        const ULONGLONG elapsed = GetTickCount64() - g_started;
        const double t = elapsed / 1000.0;
        const int mode = (int)((elapsed / 11000ULL) % 5ULL);
        const int band = (mode == 2) ? 9 : 18;

        for (int y = 0; y < g_height; y += band) {
            const int h = std::min(band, g_height - y);
            int dx = 0;
            int sy = y;

            switch (mode) {
            case 0: // Liquid horizontal waves
                dx = (int)(sin(y * 0.035 + t * 2.4) * 24 +
                           sin(y * 0.012 - t * 1.6) * 12);
                break;
            case 1: // Vertical wobble / rolling screen
                sy = std::clamp(y + (int)(sin(t * 2.0 + y * 0.018) * 16), 0, g_height - h);
                dx = (int)(sin(t * 3.0 + y * 0.025) * 12);
                break;
            case 2: // Fast horizontal tearing
                dx = (int)(sin(t * 7.0 + y * 0.13) * 34);
                if (((y / band) % 7) == 0) dx += (int)(sin(t * 11.0) * 20);
                break;
            case 3: // Wobbling zoom-like bands
                dx = (int)(sin(y * 0.06 + t * 1.2) * 28);
                sy = std::clamp(y + (int)(sin(t * 1.8 + y * 0.01) * 10), 0, g_height - h);
                break;
            default: // Slow wave with occasional jitter
                dx = (int)(sin(y * 0.025 - t * 2.8) * 19);
                if (((y / band) % 11) == 0) dx += (int)(sin(t * 13.0) * 12);
                break;
            }

            BitBlt(target, dx, y, g_width - abs(dx), h, g_snapshotDC,
                   dx < 0 ? -dx : 0, sy, SRCCOPY);
            if (dx > 0) BitBlt(target, 0, y, dx, h, g_snapshotDC, g_width - dx, sy, SRCCOPY);
            if (dx < 0) BitBlt(target, g_width + dx, y, -dx, h, g_snapshotDC, 0, sy, SRCCOPY);
        }

        // Brief color-channel offsets make the picture look digitally glitched.
        if (mode == 2 || mode == 4) {
            const int offset = 3 + (int)(fabs(sin(t * 5.0)) * 7);
            BitBlt(target, offset, 0, g_width - offset, g_height, g_snapshotDC, 0, 0, SRCINVERT);
            BitBlt(target, 0, 0, g_width - offset, g_height, g_snapshotDC, offset, 0, SRCINVERT);
        }
        if (mode == 1 || mode == 3) {
            const int shake = (int)(sin(t * 9.0) * 5);
            if (shake > 0) BitBlt(target, 0, 0, g_width - shake, g_height, target, shake, 0, SRCCOPY);
        }
    }

    SetBkMode(target, TRANSPARENT);
    SetTextColor(target, RGB(255, 255, 255));
    HFONT font = CreateFontW(18, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HFONT old = (HFONT)SelectObject(target, font);
    const wchar_t* hint = L"COLORESES GLITCH PRANK  |  Press ESC to stop";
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
        g_soundRunning = true;
        std::thread(GlitchSoundLoop).detach();
        SetTimer(hwnd, TIMER_ID, 33, nullptr);
        return 0;
    case WM_TIMER:
        if (GetTickCount64() - g_started >= DURATION_MS) {
            KillTimer(hwnd, TIMER_ID);
            g_soundRunning = false;
            DestroyWindow(hwnd);
            return 0;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            KillTimer(hwnd, TIMER_ID);
            g_soundRunning = false;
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
        g_soundRunning = false;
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
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    g_soundRunning = false;
    ReleaseSnapshot();
    if (GetTickCount64() - g_started >= DURATION_MS) ShowPrankNote();
    return 0;
}