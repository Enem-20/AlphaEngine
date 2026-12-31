#include <Alpha/Engine/Win98.hpp>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#if !defined(__i586__) || defined(__MMX__) || defined(__SSE__) || defined(__SSE2__)
#error Expected a Pentium target without MMX or SSE
#endif

namespace Alpha::Engine::Win98 {
void Canvas::fill(int x, int y, int w, int h, unsigned color) noexcept {
    if (w <= 0 || h <= 0 || x >= width || y >= height || x <= -w || y <= -h) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (w > width - x) w = width - x;
    if (h > height - y) h = height - y;
    auto* row = pixels_ + y * width + x;
    if (w == width) {
        __builtin_memset(row, color & 15, unsigned(h * width));
    } else {
        for (int i = 0; i < h; ++i) __builtin_memset(row + i * width, color & 15, unsigned(w));
    }
}

namespace {
// The top-down 8-bit DIB uses the sixteen VGA palette entries.
struct Bitmap {
    BITMAPINFOHEADER header;
    RGBQUAD colors[16];
};
constexpr Bitmap bitmap{
    {sizeof(BITMAPINFOHEADER), Canvas::width, -Canvas::height, 1, 8, BI_RGB, 0, 0, 0, 16, 16},
    {{0,0,0,0}, {170,0,0,0}, {0,170,0,0}, {170,170,0,0},
     {0,0,170,0}, {170,0,170,0}, {0,85,170,0}, {170,170,170,0},
     {85,85,85,0}, {255,85,85,0}, {85,255,85,0}, {255,255,85,0},
     {85,85,255,0}, {255,85,255,0}, {85,255,255,0}, {255,255,255,0}}
};

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM key, LPARAM data) {
    if (message == WM_DESTROY) { PostQuitMessage(0); return 0; }
    if (message == WM_KEYDOWN && key == VK_ESCAPE) { DestroyWindow(window); return 0; }
    return DefWindowProcA(window, message, key, data);
}

unsigned input(HWND window) {
    if (GetActiveWindow() != window) return 0;
    constexpr int keys[]{VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, VK_SPACE};
    unsigned result{};
    for (unsigned i = 0; i < 5; ++i)
        if (GetKeyState(keys[i]) & 0x8000) result |= 1u << i;
    return result;
}

int loop(HWND window, void* state, detail::Frame frame, unsigned limit) {
    Canvas canvas;
    DWORD next = GetTickCount();
    unsigned frames{};
    for (;;) {
        MSG message;
        while (PeekMessageA(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) return int(message.wParam);
            DispatchMessageA(&message);
        }
        const auto now = GetTickCount();
        if (LONG(now - next) < 0) { Sleep(1); continue; }
        if (now - next > 100) next = now;
        next += frames % 3 ? 17 : 16;
        frame(state, canvas, input(window));
        if (!IsIconic(window)) {
            RECT area;
            if (!GetClientRect(window, &area)) return 2;
            auto dc = GetDC(window);
            if (!dc) return 2;
            const int lines = StretchDIBits(dc, 0, 0, area.right, area.bottom, 0, 0, Canvas::width, Canvas::height,
                canvas.pixels(), reinterpret_cast<const BITMAPINFO*>(&bitmap), DIB_RGB_COLORS, SRCCOPY);
            ReleaseDC(window, dc);
            if (!lines || lines == int(GDI_ERROR)) return 3;
        }
        if (++frames == limit && limit) { DestroyWindow(window); }
    }
}
}

int detail::run(const char* title, void* state, Frame frame, unsigned limit) noexcept {
    WNDCLASSA type{};
    type.lpfnWndProc = windowProc;
    type.hInstance = GetModuleHandleA(nullptr);
    type.hCursor = LoadCursorA(nullptr, MAKEINTRESOURCEA(32512));
    type.lpszClassName = "AlphaWin98";
    if (!RegisterClassA(&type)) return 1;
    constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    const int scale = GetSystemMetrics(SM_CXSCREEN) > 640 ? 2 : 1;
    RECT size{0, 0, Canvas::width * scale, Canvas::height * scale};
    AdjustWindowRect(&size, style, FALSE);
    HWND window = CreateWindowExA(0, type.lpszClassName, title, style | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, size.right - size.left, size.bottom - size.top,
        nullptr, nullptr, type.hInstance, nullptr);
    const auto result = window ? loop(window, state, frame, limit) : 1;
    if (window && IsWindow(window)) DestroyWindow(window);
    UnregisterClassA(type.lpszClassName, type.hInstance);
    return result;
}
}
