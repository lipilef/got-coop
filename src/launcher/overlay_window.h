#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../common/overlay_shm.h"

#include <atomic>
#include <cstdint>
#include <thread>

namespace gotcoop {

// Out-of-Process Transparent Direct2D Companion Overlay.
// Uses WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST + ID2D1DCRenderTarget
// + UpdateLayeredWindow(ULW_ALPHA) so it has 0% conflict with DX12, DLSS-G, FSR3, or Reflex.
class OverlayWindow {
public:
    OverlayWindow() = default;
    ~OverlayWindow();

    void Start(uint32_t target_game_pid);
    void Stop();
    void SetEnabled(bool enabled);
    bool IsRunning() const { return running_.load(); }

private:
    void ThreadMain();
    HWND FindGameWindow(uint32_t pid) const;

    std::atomic<bool> running_{false};
    std::atomic<bool> enabled_{true};
    std::atomic<uint32_t> target_pid_{0};
    std::thread thread_;
};

} // namespace gotcoop
