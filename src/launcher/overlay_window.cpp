#include "overlay_window.h"
#include "../common/config.h"

#include <d2d1.h>
#include <dwrite.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

namespace gotcoop {

namespace {

constexpr const wchar_t* kOverlayClassName = L"GotCoopOverlayWindowClass";

struct FindWndCtx {
    DWORD pid = 0;
    HWND found = nullptr;
};

BOOL CALLBACK EnumGameWndProc(HWND hwnd, LPARAM lparam) {
    auto* ctx = reinterpret_cast<FindWndCtx*>(lparam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == ctx->pid && IsWindowVisible(hwnd)) {
        RECT r{};
        GetClientRect(hwnd, &r);
        if ((r.right - r.left) >= 640 && (r.bottom - r.top) >= 360) {
            ctx->found = hwnd;
            return FALSE;
        }
    }
    return TRUE;
}

class LayeredD2DRenderer {
public:
    ~LayeredD2DRenderer() { Release(); }

    bool Init(int width, int height) {
        if (width <= 0 || height <= 0) return false;
        if (!d2d_factory_) {
            if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory_))) return false;
        }
        if (!dw_factory_) {
            if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                           reinterpret_cast<IUnknown**>(&dw_factory_)))) return false;
            dw_factory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                          13.0f, L"en-us", &font_title_);
            dw_factory_->CreateTextFormat(L"Consolas", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                          11.0f, L"en-us", &font_mono_);
        }
        if (!rt_) {
            D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            if (FAILED(d2d_factory_->CreateDCRenderTarget(&props, &rt_))) return false;
            rt_->CreateSolidColorBrush(D2D1::ColorF(0.06f, 0.08f, 0.11f, 0.78f), &brush_bg_);
            rt_->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.96f, 0.98f, 0.95f), &brush_text_);
            rt_->CreateSolidColorBrush(D2D1::ColorF(0.65f, 0.72f, 0.80f, 0.88f), &brush_dim_);
            rt_->CreateSolidColorBrush(D2D1::ColorF(0.22f, 0.78f, 0.45f, 0.92f), &brush_hp_);
            rt_->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.62f, 0.15f, 0.95f), &brush_amber_);
            rt_->CreateSolidColorBrush(D2D1::ColorF(0.93f, 0.25f, 0.25f, 0.95f), &brush_red_);
            rt_->CreateSolidColorBrush(D2D1::ColorF(0.32f, 0.65f, 0.98f, 0.92f), &brush_accent_);
            rt_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f), &brush_border_);
        }
        if (width != w_ || height != h_ || !mem_dc_) {
            ReleaseSurface();
            HDC screen = GetDC(nullptr);
            mem_dc_ = CreateCompatibleDC(screen);
            ReleaseDC(nullptr, screen);
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = width;
            bmi.bmiHeader.biHeight = -height; // top-down
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            dib_ = CreateDIBSection(mem_dc_, &bmi, DIB_RGB_COLORS, &bits_, nullptr, 0);
            if (!dib_) return false;
            old_bmp_ = SelectObject(mem_dc_, dib_);
            w_ = width;
            h_ = height;
        }
        return true;
    }

    void RenderAndPresent(HWND overlay_hwnd, int screen_x, int screen_y, const OverlayShmState& st) {
        if (!rt_ || !mem_dc_ || w_ <= 0 || h_ <= 0) return;
        RECT rc{0, 0, w_, h_};
        if (FAILED(rt_->BindDC(mem_dc_, &rc))) return;

        rt_->BeginDraw();
        rt_->Clear(D2D1::ColorF(0, 0, 0, 0));

        // 1. Partner Status Card (top-left safe margin)
        D2D1_ROUNDED_RECT card = D2D1::RoundedRect(D2D1::RectF(20, 20, 276, st.partner_downed ? 116.0f : 96.0f), 8, 8);
        rt_->FillRoundedRectangle(card, brush_bg_);
        rt_->DrawRoundedRectangle(card, st.partner_downed ? brush_red_ : brush_border_, st.partner_downed ? 2.0f : 1.0f);

        std::wstring partner_w = Utf8ToWide(st.partner_name[0] ? st.partner_name : "Partner");
        std::wstring header = partner_w + (st.connected ? L"  •  " : L"  •  Waiting...") +
                              Utf8ToWide(st.encounter_label[0] ? st.encounter_label : "Story");
        rt_->DrawTextW(header.c_str(), static_cast<UINT32>(header.size()), font_title_,
                       D2D1::RectF(32, 27, 266, 48), brush_text_);

        // HP Bar
        const float hp_ratio = std::clamp(st.partner_hp / std::max(1.0f, st.partner_max_hp), 0.0f, 1.0f);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(32, 50, 262, 62), 4, 4), brush_border_);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(32, 50, 32 + 230.0f * hp_ratio, 62), 4, 4),
                                  st.partner_downed ? brush_red_ : brush_hp_);

        // Resolve pips + distance + story sync %
        const int pips = std::clamp(static_cast<int>(st.partner_resolve), 0, 8);
        for (int i = 0; i < 6; ++i) {
            const float px = 32.0f + i * 14.0f;
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px + 4, 74), 4.0f, 4.0f),
                             i < pips ? brush_amber_ : brush_border_);
        }
        wchar_t info_buf[96]{};
        std::swprintf(info_buf, 96, L"%.0fm  |  Act %u  |  Sync %u%%",
                      st.partner_distance_m, st.act_index, st.story_sync_pct);
        rt_->DrawTextW(info_buf, static_cast<UINT32>(wcslen(info_buf)), font_mono_,
                       D2D1::RectF(122, 67, 266, 84), brush_dim_);

        if (st.partner_downed) {
            wchar_t down_buf[64]{};
            std::swprintf(down_buf, 64, L"DOWNED — REVIVE IN %.1fs", st.partner_bleedout_sec);
            rt_->DrawTextW(down_buf, static_cast<UINT32>(wcslen(down_buf)), font_title_,
                           D2D1::RectF(32, 90, 266, 110), brush_red_);
        }

        // 2. 3D-projected Partner Nameplate (or off-screen compass badge)
        if (st.connected && st.partner_distance_m > 0.5f) {
            const float nx = st.partner_on_screen ? std::clamp(st.partner_screen_x, 40.0f, w_ - 80.0f) : w_ * 0.5f;
            const float ny = st.partner_on_screen ? std::clamp(st.partner_screen_y - 30.0f, 30.0f, h_ - 40.0f) : h_ - 54.0f;
            wchar_t tag[64]{};
            std::swprintf(tag, 64, L"%s (%.0fm)", partner_w.c_str(), st.partner_distance_m);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(nx - 48, ny - 10, nx + 64, ny + 12), 5, 5), brush_bg_);
            rt_->DrawTextW(tag, static_cast<UINT32>(wcslen(tag)), font_mono_,
                           D2D1::RectF(nx - 42, ny - 8, nx + 60, ny + 10), brush_accent_);
        }

        // 3. Toggleable [F8] Adaptive Sync Telemetry HUD (top-right)
        if (st.telemetry_visible) {
            const float tx = static_cast<float>(w_ - 284);
            D2D1_ROUNDED_RECT tcard = D2D1::RoundedRect(D2D1::RectF(tx, 20, tx + 264, 152), 8, 8);
            rt_->FillRoundedRectangle(tcard, brush_bg_);
            rt_->DrawRoundedRectangle(tcard, brush_border_, 1.0f);

            std::wstring th = L"Adaptive Sync  •  " + Utf8ToWide(st.backend[0] ? st.backend : "hybrid");
            rt_->DrawTextW(th.c_str(), static_cast<UINT32>(th.size()), font_title_,
                           D2D1::RectF(tx + 12, 26, tx + 254, 46), brush_accent_);

            wchar_t line1[96]{}, line2[96]{}, line3[96]{};
            std::swprintf(line1, 96, L"RTT: %ums   Jitter: %.1fms   Loss: %.1f%%",
                          st.rtt_ms, st.jitter_ms, st.packet_loss_pct);
            std::swprintf(line2, 96, L"Tick: %.0fHz   Interp: %ums   Hooks: %u/%u",
                          st.tick_hz, st.interp_delay_ms, st.active_hooks, st.total_hooks);
            std::swprintf(line3, 96, L"F5 Warp | F6/F7 FF | F8 HUD | F9 Probe");
            rt_->DrawTextW(line1, static_cast<UINT32>(wcslen(line1)), font_mono_,
                           D2D1::RectF(tx + 12, 48, tx + 258, 66), brush_text_);
            rt_->DrawTextW(line2, static_cast<UINT32>(wcslen(line2)), font_mono_,
                           D2D1::RectF(tx + 12, 65, tx + 258, 82), brush_dim_);
            rt_->DrawTextW(line3, static_cast<UINT32>(wcslen(line3)), font_mono_,
                           D2D1::RectF(tx + 12, 128, tx + 258, 146), brush_dim_);

            // RTT sparkline graph
            const float gx = tx + 12, gy = 86, gw = 240, gh = 36;
            rt_->DrawRectangle(D2D1::RectF(gx, gy, gx + gw, gy + gh), brush_border_, 1.0f);
            if (st.history_count >= 2) {
                const uint16_t n = std::min<uint16_t>(st.history_count, static_cast<uint16_t>(kOverlayRttHistorySize));
                const uint16_t start = static_cast<uint16_t>((st.history_head + kOverlayRttHistorySize - n) % kOverlayRttHistorySize);
                D2D1_POINT_2F prev{};
                for (uint16_t i = 0; i < n; ++i) {
                    const uint16_t idx = static_cast<uint16_t>((start + i) % kOverlayRttHistorySize);
                    const float val = std::clamp(st.rtt_history[idx], 0.0f, 180.0f);
                    D2D1_POINT_2F pt = D2D1::Point2F(
                        gx + (gw * i) / static_cast<float>(n - 1),
                        gy + gh - (val / 180.0f) * (gh - 4.0f) - 2.0f);
                    if (i > 0) rt_->DrawLine(prev, pt, brush_hp_, 1.5f);
                    prev = pt;
                }
            }
        }

        rt_->EndDraw();

        POINT pt_dst{screen_x, screen_y};
        POINT pt_src{0, 0};
        SIZE sz{w_, h_};
        BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(overlay_hwnd, nullptr, &pt_dst, &sz, mem_dc_, &pt_src, 0, &bf, ULW_ALPHA);
    }

    void ReleaseSurface() {
        if (mem_dc_ && old_bmp_) {
            SelectObject(mem_dc_, old_bmp_);
            old_bmp_ = nullptr;
        }
        if (dib_) { DeleteObject(dib_); dib_ = nullptr; }
        if (mem_dc_) { DeleteDC(mem_dc_); mem_dc_ = nullptr; }
        bits_ = nullptr;
    }

    void Release() {
        ReleaseSurface();
        auto rel = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
        rel(brush_bg_); rel(brush_text_); rel(brush_dim_); rel(brush_hp_);
        rel(brush_amber_); rel(brush_red_); rel(brush_accent_); rel(brush_border_);
        rel(rt_); rel(font_title_); rel(font_mono_); rel(dw_factory_); rel(d2d_factory_);
    }

private:
    ID2D1Factory* d2d_factory_ = nullptr;
    IDWriteFactory* dw_factory_ = nullptr;
    IDWriteTextFormat* font_title_ = nullptr;
    IDWriteTextFormat* font_mono_ = nullptr;
    ID2D1DCRenderTarget* rt_ = nullptr;
    ID2D1SolidColorBrush* brush_bg_ = nullptr;
    ID2D1SolidColorBrush* brush_text_ = nullptr;
    ID2D1SolidColorBrush* brush_dim_ = nullptr;
    ID2D1SolidColorBrush* brush_hp_ = nullptr;
    ID2D1SolidColorBrush* brush_amber_ = nullptr;
    ID2D1SolidColorBrush* brush_red_ = nullptr;
    ID2D1SolidColorBrush* brush_accent_ = nullptr;
    ID2D1SolidColorBrush* brush_border_ = nullptr;
    HDC mem_dc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ old_bmp_ = nullptr;
    void* bits_ = nullptr;
    int w_ = 0;
    int h_ = 0;
};

} // namespace

OverlayWindow::~OverlayWindow() {
    Stop();
}

void OverlayWindow::Start(uint32_t target_game_pid) {
    Stop();
    target_pid_.store(target_game_pid);
    running_.store(true);
    thread_ = std::thread(&OverlayWindow::ThreadMain, this);
}

void OverlayWindow::Stop() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
}

void OverlayWindow::SetEnabled(bool enabled) {
    enabled_.store(enabled);
}

HWND OverlayWindow::FindGameWindow(uint32_t pid) const {
    if (pid == 0) return nullptr;
    FindWndCtx ctx{pid, nullptr};
    EnumWindows(EnumGameWndProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

void OverlayWindow::ThreadMain() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kOverlayClassName;
    RegisterClassW(&wc);

    HWND overlay = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        kOverlayClassName, L"got-coop Overlay",
        WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    if (!overlay) {
        running_.store(false);
        return;
    }

    LayeredD2DRenderer renderer;
    OverlayShmReader reader;

    while (running_.load()) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        const uint32_t pid = target_pid_.load();
        HWND game_wnd = enabled_.load() ? FindGameWindow(pid) : nullptr;
        if (!game_wnd || IsIconic(game_wnd)) {
            ShowWindow(overlay, SW_HIDE);
            Sleep(120);
            continue;
        }

        RECT cr{};
        GetClientRect(game_wnd, &cr);
        POINT tl{cr.left, cr.top};
        ClientToScreen(game_wnd, &tl);
        const int w = cr.right - cr.left;
        const int h = cr.bottom - cr.top;
        if (w < 320 || h < 200) {
            ShowWindow(overlay, SW_HIDE);
            Sleep(120);
            continue;
        }

        SetWindowPos(overlay, HWND_TOPMOST, tl.x, tl.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        if (reader.Open(pid) && renderer.Init(w, h)) {
            OverlayShmState st{};
            if (reader.Read(st)) {
                renderer.RenderAndPresent(overlay, tl.x, tl.y, st);
            }
        }
        Sleep(33); // ~30 FPS ultra-low-overhead companion overlay
    }

    reader.Close();
    renderer.Release();
    DestroyWindow(overlay);
}

} // namespace gotcoop
