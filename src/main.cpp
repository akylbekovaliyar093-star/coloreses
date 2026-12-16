#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <cmath>
#include <atomic>
#include <thread>
#include <algorithm>
#include <vector>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <string>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "msimg32.lib")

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

static std::wstring GetExeDirectory() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(path).parent_path().wstring();
}

static DWORD GetWavDurationMs(const std::filesystem::path& path) {
    const auto bytes = std::filesystem::file_size(path);
    // Workflow converts every fragment to 22,050 Hz, mono, 16-bit PCM.
    return static_cast<DWORD>((bytes > 44 ? bytes - 44 : 0) * 1000 / 44100);
}

static void MusicLoop() {
    const std::filesystem::path folder =
        std::filesystem::path(GetExeDirectory()) / L"music";
    std::vector<std::filesystem::path> clips;

    std::error_code ec;
    if (std::filesystem::exists(folder, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
            if (ec) break;
            if (entry.is_regular_file() && entry.path().extension() == L".wav")
                clips.push_back(entry.path());
        }
    }

    // Shuffle once, then play every prepared fragment at most once this run.
    std::mt19937 rng(static_cast<unsigned>(GetTickCount64()));
    std::shuffle(clips.begin(), clips.end(), rng);

    for (const auto& clip : clips) {
        if (!g_soundRunning.load()) break;
        if (!PlaySoundW(clip.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT))
            continue;

        const DWORD duration = GetWavDurationMs(clip);
        for (DWORD elapsed = 0; elapsed < duration && g_soundRunning.load(); elapsed += 40)
            Sleep(40);
        PlaySoundW(nullptr, nullptr, 0);
    }

    PlaySoundW(nullptr, nullptr, 0);
}


static void DrawTint(HDC target, int x, int y, int width, int height,
                     COLORREF color, BYTE alpha) {
    const int left = std::max(0, x);
    const int top = std::max(0, y);
    const int right = std::min(g_width, x + width);
    const int bottom = std::min(g_height, y + height);
    if (right <= left || bottom <= top) return;

    HDC colorDC = CreateCompatibleDC(target);
    HBITMAP pixel = CreateCompatibleBitmap(target, 1, 1);
    if (!colorDC || !pixel) {
        if (pixel) DeleteObject(pixel);
        if (colorDC) DeleteDC(colorDC);
        return;
    }
    HGDIOBJ oldBitmap = SelectObject(colorDC, pixel);
    HBRUSH brush = CreateSolidBrush(color);
    RECT onePixel{0, 0, 1, 1};
    FillRect(colorDC, &onePixel, brush);
    DeleteObject(brush);

    BLENDFUNCTION blend{AC_SRC_OVER, 0, alpha, 0};
    AlphaBlend(target, left, top, right - left, bottom - top,
               colorDC, 0, 0, 1, 1, blend);

    SelectObject(colorDC, oldBitmap);
    DeleteObject(pixel);
    DeleteDC(colorDC);
}

static void DrawColorEchoes(HDC target, ULONGLONG elapsed) {
    if (!g_snapshotDC || g_height <= 0 || g_width <= 0) return;

    const int halfHeight = std::max(1, g_height / 2);
    const int travel = (int)((elapsed / 4ULL) % (ULONGLONG)halfHeight);
    const int topY = -travel;
    const int bottomY = halfHeight - travel;

    // Fast, high-saturation palette cycling like the reference clip.
    const COLORREF colors[] = {
        RGB(255, 0, 175),   // hot pink
        RGB(180, 255, 0),   // acid green
        RGB(0, 75, 255),    // electric blue
        RGB(255, 225, 0),   // vivid yellow
        RGB(0, 245, 235),   // cyan
        RGB(255, 55, 0),    // orange-red
        RGB(155, 0, 255),   // violet
        RGB(20, 255, 80)    // neon green
    };
    const unsigned phase = (unsigned)(elapsed / 280ULL);
    const unsigned pulse = (unsigned)(elapsed / 75ULL);

    // Strong full-screen color cycling, with abrupt changes and pulsing intensity.
    const COLORREF mainColor = colors[(phase / 2U) % 8U];
    DrawTint(target, 0, 0, g_width, g_height, mainColor,
             (BYTE)(105 + (pulse % 4U) * 25U));

    // Multiple wide, independently colored horizontal zones.
    const int bandHeight = std::max(30, g_height / 4);
    for (int i = 0; i < 4; ++i) {
        const int y = (int)((elapsed / (3ULL + (unsigned long long)i) +
                            (unsigned long long)i * (g_height / 4)) %
                            (ULONGLONG)g_height);
        DrawTint(target, 0, y, g_width, bandHeight,
                 colors[(phase / 2U + (unsigned)i * 2U + 1U) % 8U],
                 (BYTE)(95 + ((pulse + (unsigned)i * 17U) % 3U) * 35U));
    }

    // Two screen copies scroll upward; each copy has its own color cycle.
    const int positions[2] = { topY, bottomY };
    for (int i = 0; i < 2; ++i) {
        const int y = positions[i];
        const int sourceY = (i == 0) ? g_height / 4 : 0;
        StretchBlt(target, 0, y, g_width, halfHeight,
                   g_snapshotDC, 0, sourceY, g_width, g_height / 2, SRCCOPY);

        const unsigned copyPhase = phase + (unsigned)(i * 3) +
                                   (unsigned)(elapsed / (i == 0 ? 390ULL : 510ULL));
        DrawTint(target, 0, y, g_width, halfHeight,
                 colors[(copyPhase / 2U) % 8U],
                 (BYTE)(125 + ((pulse + (unsigned)i * 2U) % 3U) * 35U));

        // Bright offset strips give the copies a split-color / RGB-fringe look.
        const int fringe = 4 + (int)((pulse + (unsigned)i * 5U) % 13U);
        DrawTint(target, (i == 0 ? fringe : 0), y + halfHeight / 3,
                 g_width - fringe, std::max(16, halfHeight / 7),
                 colors[(copyPhase / 2U + 3U) % 8U], 165);
    }

    // Rapidly moving neon scan bars, each with a different hue.
    for (int i = 0; i < 3; ++i) {
        const int stripY = (int)((elapsed / (2ULL + (unsigned long long)i) +
                                  (unsigned long long)i * 173ULL) %
                                  (ULONGLONG)g_height);
        DrawTint(target, 0, stripY, g_width, std::max(10, g_height / 16),
                 colors[(phase + (unsigned)i * 3U + 4U) % 8U], 175);
    }

    // Short inversion pulses reproduce the sharp, noisy color flips in the clip.
    if ((pulse % 5U) < 2U) {
        const int x = (int)((elapsed / 7ULL) % (ULONGLONG)std::max(1, g_width / 2));
        const int y = (int)((elapsed / 5ULL) % (ULONGLONG)std::max(1, g_height));
        PatBlt(target, x, y, std::max(40, g_width / 3),
               std::max(24, g_height / 9), DSTINVERT);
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
        const int mode = (int)((elapsed / 11000ULL) % 6ULL);
        const int band = (mode == 2 || mode == 5) ? 9 : 18;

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
            case 4: // Slow wave with occasional jitter
                dx = (int)(sin(y * 0.025 - t * 2.8) * 19);
                if (((y / band) % 11) == 0) dx += (int)(sin(t * 13.0) * 12);
                break;
            default: // New upward-moving color echo mode
                sy = (y + (int)(elapsed / 5ULL)) % g_height;
                dx = (int)(sin(t * 8.0 + y * 0.04) * 18);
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

    // New mode: rapidly changing color parameters and two upward-moving screen echoes.
    if (((GetTickCount64() - g_started) / 11000ULL) % 6ULL == 5ULL) {
        DrawColorEchoes(target, GetTickCount64() - g_started);
    }

    // Random digital artifacts: brief RGB bars, scanline flashes and image tearing.
    {
        const ULONGLONG frame = GetTickCount64() / 33ULL;
        unsigned seed = (unsigned)(frame * 747796405u + 2891336453u);
        auto nextRand = [&seed]() -> unsigned {
            seed = seed * 1664525u + 1013904223u;
            return seed;
        };
        if ((nextRand() % 4u) == 0u) {
            const int bars = 1 + (int)(nextRand() % 5u);
            for (int i = 0; i < bars; ++i) {
                const int y = (int)(nextRand() % (unsigned)g_height);
                const int h = 2 + (int)(nextRand() % 22u);
                const int x = (int)(nextRand() % (unsigned)std::max(1, g_width / 3));
                const int w = std::min(g_width - x, 25 + (int)(nextRand() % (unsigned)std::max(1, g_width / 2)));
                const int palette = (int)(nextRand() % 3u);
                COLORREF color = palette == 0 ? RGB(255, 30, 90) :
                                 palette == 1 ? RGB(0, 220, 255) : RGB(230, 245, 255);
                HBRUSH brush = CreateSolidBrush(color);
                RECT glitchRect{x, y, x + w, std::min(g_height, y + h)};
                FillRect(target, &glitchRect, brush);
                DeleteObject(brush);
            }
        }
        if ((frame % 7ULL) == 0ULL) {
            HPEN pen = CreatePen(PS_SOLID, 1, RGB(185, 220, 255));
            HPEN oldPen = (HPEN)SelectObject(target, pen);
            const int y = (int)(nextRand() % (unsigned)g_height);
            MoveToEx(target, 0, y, nullptr);
            LineTo(target, g_width, y);
            SelectObject(target, oldPen);
            DeleteObject(pen);
        }
    }

    // Large neon geometric overlays inspired by the reference video's visual glitches.
    // These are drawn only inside this prank window; no system windows or settings are changed.
    {
        const ULONGLONG frame = GetTickCount64() / 33ULL;
        unsigned seed = (unsigned)(frame * 2246822519u + 3266489917u);
        auto rnd = [&seed]() -> unsigned {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            return seed;
        };
        const COLORREF palette[] = {
            RGB(255, 0, 190), RGB(0, 245, 255), RGB(190, 0, 255),
            RGB(255, 230, 0), RGB(0, 255, 90), RGB(255, 55, 35)
        };

        // Large cropped blocks appear briefly near the screen edges.
        if ((frame % 3ULL) != 0ULL) {
            const int count = 2 + (int)(rnd() % 5u);
            for (int i = 0; i < count; ++i) {
                int w = 35 + (int)(rnd() % (unsigned)std::max(1, g_width / 4));
                int h = 18 + (int)(rnd() % (unsigned)std::max(1, g_height / 7));
                int x = (int)(rnd() % (unsigned)std::max(1, g_width));
                int y = (int)(rnd() % (unsigned)std::max(1, g_height));
                RECT r{ x, y, std::min(g_width, x + w), std::min(g_height, y + h) };
                HBRUSH b = CreateSolidBrush(palette[rnd() % 6u]);
                FillRect(target, &r, b);
                DeleteObject(b);
            }
        }

        // Angular neon shards and diagonal streaks create the layered, fractured look.
        if ((frame % 5ULL) == 0ULL) {
            for (int i = 0; i < 3; ++i) {
                const int x = (int)(rnd() % (unsigned)std::max(1, g_width));
                const int y = (int)(rnd() % (unsigned)std::max(1, g_height));
                const int len = 50 + (int)(rnd() % (unsigned)std::max(1, g_width / 3));
                const int thickness = 3 + (int)(rnd() % 10u);
                HPEN pen = CreatePen(PS_SOLID, thickness, palette[rnd() % 6u]);
                HPEN oldPen = (HPEN)SelectObject(target, pen);
                MoveToEx(target, x, y, nullptr);
                LineTo(target, std::clamp(x + len, 0, g_width),
                               std::clamp(y + len / 2, 0, g_height));
                SelectObject(target, oldPen);
                DeleteObject(pen);
            }
        }

        // Occasional short color inversion flash, limited to a small rectangle.
        if ((frame % 19ULL) == 0ULL) {
            int x = (int)(rnd() % (unsigned)std::max(1, g_width));
            int y = (int)(rnd() % (unsigned)std::max(1, g_height));
            int w = std::min(g_width - x, std::max(40, g_width / 5));
            int h = std::min(g_height - y, std::max(30, g_height / 6));
            PatBlt(target, x, y, w, h, DSTINVERT);
        }
    }

    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        g_started = GetTickCount64();
        g_soundRunning = true;
        std::thread(MusicLoop).detach();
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
    return 0;
}