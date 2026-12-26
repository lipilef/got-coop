#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include "injector.h"
#include "overlay_window.h"
#include "../common/config.h"
#include "../common/ipc.h"
#include "../common/logger.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>

#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

namespace {

enum ControlId : int {
    IDC_EXE_PATH = 101,
    IDC_BTN_BROWSE = 102,

    IDC_ROLE_HOST = 201,
    IDC_ROLE_GUEST = 202,

    IDC_MODE_STEAM = 301,
    IDC_MODE_IP = 302,
    IDC_MODE_HYBRID = 303,

    IDC_LISTEN_PORT = 401,
    IDC_HOST_IP = 402,
    IDC_HOST_PORT = 403,
    IDC_HOST_STEAM_ID = 404,
    IDC_PLAYER_NAME = 405,
    IDC_HINT_LABEL = 406,

    IDC_CHK_NO_FF = 501,
    IDC_CHK_REVIVE = 502,
    IDC_CHK_COOP_DUELS = 503,
    IDC_CHK_PULL_CUTSCENES = 504,
    IDC_CHK_ISOLATE_SAVES = 505,
    IDC_CHK_PSN_BRIDGE = 506,
    IDC_HP_SCALE = 507,
    IDC_CHK_SKIP_INTRO = 508,
    IDC_CHK_CUTSCENE_FF = 509,
    IDC_CUTSCENE_FF_SCALE = 510,

    IDC_BTN_LAUNCH = 601,
    IDC_BTN_SAVE = 602,
    IDC_BTN_RECONNECT = 603,
    IDC_BTN_PING = 604,
    IDC_BTN_INVITE = 605,
    IDC_BTN_COPY_STEAM = 606,
    IDC_BTN_OPEN_DIR = 607,
    IDC_BTN_WARP_HOST = 608,
    IDC_BTN_SYNC_STORY = 609,
    IDC_BTN_PROBE_HOOKS = 610,
    IDC_CHK_OVERLAY = 511,

    IDC_STATUS_LABEL = 701,
    IDC_LOG_BOX = 702,
};

constexpr UINT WM_APP_IPC_LINE = WM_APP + 1;

HWND g_hwnd = nullptr;
HWND g_edit_exe = nullptr;
HWND g_radio_host = nullptr;
HWND g_radio_guest = nullptr;
HWND g_radio_steam = nullptr;
HWND g_radio_ip = nullptr;
HWND g_radio_hybrid = nullptr;
HWND g_edit_listen_port = nullptr;
HWND g_edit_host_ip = nullptr;
HWND g_edit_host_port = nullptr;
HWND g_edit_steam_id = nullptr;
HWND g_edit_player_name = nullptr;
HWND g_lbl_hint = nullptr;

HWND g_chk_no_ff = nullptr;
HWND g_chk_revive = nullptr;
HWND g_chk_duels = nullptr;
HWND g_chk_pull = nullptr;
HWND g_chk_saves = nullptr;
HWND g_chk_psn = nullptr;
HWND g_edit_hp_scale = nullptr;
HWND g_chk_skip_intro = nullptr;
HWND g_chk_cutscene_ff = nullptr;
HWND g_edit_ff_scale = nullptr;
HWND g_chk_overlay = nullptr;

HWND g_btn_copy_steam = nullptr;
HWND g_lbl_status = nullptr;
HWND g_edit_log = nullptr;
gotcoop::OverlayWindow g_overlay_win;

HFONT g_ui_font = nullptr;
HFONT g_mono_font = nullptr;

gotcoop::CoopConfig g_cfg;
std::wstring g_app_dir;
std::wstring g_ini_path;
std::wstring g_log_path;
std::wstring g_dll_path;
std::wstring g_pipe_name;
gotcoop::IpcServer g_ipc;
uint64_t g_local_steam_id = 0;

std::mutex g_log_queue_mutex;
std::deque<std::string> g_log_queue;

std::wstring GetExeDirectory() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring path(buf, n);
    size_t slash = path.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? path.substr(0, slash) : L".";
}

std::wstring GetTextW(HWND h) {
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return {};
    std::wstring s(static_cast<size_t>(len), L'\0');
    GetWindowTextW(h, s.data(), len + 1);
    return s;
}

void AppendLogUi(const std::wstring& line) {
    if (!g_edit_log) return;
    std::wstring entry = line + L"\r\n";
    int len = GetWindowTextLengthW(g_edit_log);
    if (len > 48000) {
        SetWindowTextW(g_edit_log, L"");
        len = 0;
    }
    SendMessageW(g_edit_log, EM_SETSEL, len, len);
    SendMessageW(g_edit_log, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(entry.c_str()));
    SendMessageW(g_edit_log, EM_SCROLLCARET, 0, 0);
}

void EnqueueIpcLine(const std::string& line) {
    {
        std::lock_guard<std::mutex> lock(g_log_queue_mutex);
        g_log_queue.push_back(line);
    }
    if (g_hwnd) {
        PostMessageW(g_hwnd, WM_APP_IPC_LINE, 0, 0);
    }
}

void UpdateFieldStates() {
    const bool is_guest = (SendMessageW(g_radio_guest, BM_GETCHECK, 0, 0) == BST_CHECKED);
    const bool is_host = !is_guest;

    gotcoop::TransportMode mode = gotcoop::TransportMode::Hybrid;
    if (SendMessageW(g_radio_steam, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        mode = gotcoop::TransportMode::SteamP2P;
    } else if (SendMessageW(g_radio_ip, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        mode = gotcoop::TransportMode::DirectIP;
    }

    bool en_listen = false;
    bool en_ip = false;
    bool en_port = false;
    bool en_steam_id = false;
    const wchar_t* hint = L"";

    if (is_host) {
        if (mode == gotcoop::TransportMode::SteamP2P) {
            hint = L"Host (Steam P2P): Launch the game, then click 'Copy My SteamID' and send it to your friend.";
        } else if (mode == gotcoop::TransportMode::DirectIP) {
            en_listen = true;
            hint = L"Host (Direct IP): Share your IP + Listen Port (UDP) with your friend.";
        } else {
            en_listen = true;
            hint = L"Host (Hybrid): Friends can join via your SteamID64 or IP:Port.";
        }
    } else {
        if (mode == gotcoop::TransportMode::SteamP2P) {
            en_steam_id = true;
            hint = L"Guest (Steam P2P): Paste the Host's 17-digit SteamID64 and click Launch.";
        } else if (mode == gotcoop::TransportMode::DirectIP) {
            en_ip = true;
            en_port = true;
            hint = L"Guest (Direct IP): Enter the Host's IP and Port, then click Launch.";
        } else {
            en_steam_id = true;
            en_ip = true;
            en_port = true;
            hint = L"Guest (Hybrid): Enter Host SteamID64 (preferred) and/or Host IP:Port.";
        }
    }

    EnableWindow(g_edit_listen_port, en_listen ? TRUE : FALSE);
    EnableWindow(g_edit_host_ip, en_ip ? TRUE : FALSE);
    EnableWindow(g_edit_host_port, en_port ? TRUE : FALSE);
    EnableWindow(g_edit_steam_id, en_steam_id ? TRUE : FALSE);
    SetWindowTextW(g_lbl_hint, hint);

    // Gameplay rules are owned by Host and synced automatically to Guest
    EnableWindow(g_chk_no_ff, is_host ? TRUE : FALSE);
    EnableWindow(g_chk_revive, is_host ? TRUE : FALSE);
    EnableWindow(g_chk_duels, is_host ? TRUE : FALSE);
    EnableWindow(g_chk_pull, is_host ? TRUE : FALSE);
    EnableWindow(g_edit_hp_scale, is_host ? TRUE : FALSE);
}

void SyncUiFromConfig() {
    SetWindowTextW(g_edit_exe, g_cfg.game_exe_path.c_str());

    SendMessageW(g_radio_host, BM_SETCHECK, g_cfg.role == gotcoop::Role::Host ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_radio_guest, BM_SETCHECK, g_cfg.role == gotcoop::Role::Guest ? BST_CHECKED : BST_UNCHECKED, 0);

    SendMessageW(g_radio_steam, BM_SETCHECK, g_cfg.transport_mode == gotcoop::TransportMode::SteamP2P ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_radio_ip, BM_SETCHECK, g_cfg.transport_mode == gotcoop::TransportMode::DirectIP ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_radio_hybrid, BM_SETCHECK, g_cfg.transport_mode == gotcoop::TransportMode::Hybrid ? BST_CHECKED : BST_UNCHECKED, 0);

    SetWindowTextW(g_edit_listen_port, std::to_wstring(g_cfg.listen_port).c_str());
    SetWindowTextW(g_edit_host_ip, gotcoop::Utf8ToWide(g_cfg.host_ip).c_str());
    SetWindowTextW(g_edit_host_port, std::to_wstring(g_cfg.host_port).c_str());
    SetWindowTextW(g_edit_steam_id, std::to_wstring(g_cfg.host_steam_id).c_str());
    SetWindowTextW(g_edit_player_name, gotcoop::Utf8ToWide(g_cfg.player_name).c_str());

    SendMessageW(g_chk_no_ff, BM_SETCHECK, !g_cfg.friendly_fire ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chk_revive, BM_SETCHECK, g_cfg.legends_revive ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chk_duels, BM_SETCHECK, g_cfg.coop_duels ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chk_pull, BM_SETCHECK, g_cfg.auto_pull_cutscenes ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chk_saves, BM_SETCHECK, g_cfg.isolate_saves ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chk_psn, BM_SETCHECK, g_cfg.psn_local_bridge ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chk_skip_intro, BM_SETCHECK, g_cfg.skip_intro ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chk_cutscene_ff, BM_SETCHECK, g_cfg.cutscene_fast_forward ? BST_CHECKED : BST_UNCHECKED, 0);
    if (g_chk_overlay) {
        SendMessageW(g_chk_overlay, BM_SETCHECK, g_cfg.overlay_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    }

    wchar_t hp_buf[32];
    std::swprintf(hp_buf, 32, L"%.2f", g_cfg.enemy_hp_scale);
    SetWindowTextW(g_edit_hp_scale, hp_buf);

    wchar_t ff_buf[32];
    std::swprintf(ff_buf, 32, L"%.1f", g_cfg.cutscene_ff_scale);
    SetWindowTextW(g_edit_ff_scale, ff_buf);

    UpdateFieldStates();
}

void SyncConfigFromUi() {
    g_cfg.game_exe_path = GetTextW(g_edit_exe);
    g_cfg.role = (SendMessageW(g_radio_guest, BM_GETCHECK, 0, 0) == BST_CHECKED)
                     ? gotcoop::Role::Guest
                     : gotcoop::Role::Host;

    if (SendMessageW(g_radio_steam, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        g_cfg.transport_mode = gotcoop::TransportMode::SteamP2P;
    } else if (SendMessageW(g_radio_ip, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        g_cfg.transport_mode = gotcoop::TransportMode::DirectIP;
    } else {
        g_cfg.transport_mode = gotcoop::TransportMode::Hybrid;
    }

    g_cfg.listen_port = static_cast<uint16_t>(std::wcstoul(GetTextW(g_edit_listen_port).c_str(), nullptr, 10));
    g_cfg.host_ip = gotcoop::WideToUtf8(GetTextW(g_edit_host_ip));
    g_cfg.host_port = static_cast<uint16_t>(std::wcstoul(GetTextW(g_edit_host_port).c_str(), nullptr, 10));
    g_cfg.host_steam_id = std::wcstoull(GetTextW(g_edit_steam_id).c_str(), nullptr, 10);
    std::string pname = gotcoop::WideToUtf8(GetTextW(g_edit_player_name));
    if (!pname.empty()) g_cfg.player_name = pname;

    g_cfg.friendly_fire = (SendMessageW(g_chk_no_ff, BM_GETCHECK, 0, 0) != BST_CHECKED);
    g_cfg.legends_revive = (SendMessageW(g_chk_revive, BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_cfg.coop_duels = (SendMessageW(g_chk_duels, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool pull = (SendMessageW(g_chk_pull, BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_cfg.auto_pull_cutscenes = pull;
    g_cfg.auto_pull_fast_travel = pull;
    g_cfg.isolate_saves = (SendMessageW(g_chk_saves, BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_cfg.psn_local_bridge = (SendMessageW(g_chk_psn, BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_cfg.skip_intro = (SendMessageW(g_chk_skip_intro, BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_cfg.cutscene_fast_forward = (SendMessageW(g_chk_cutscene_ff, BM_GETCHECK, 0, 0) == BST_CHECKED);
    if (g_chk_overlay) {
        g_cfg.overlay_enabled = (SendMessageW(g_chk_overlay, BM_GETCHECK, 0, 0) == BST_CHECKED);
    }
    g_overlay_win.SetEnabled(g_cfg.overlay_enabled);

    double hp = std::wcstod(GetTextW(g_edit_hp_scale).c_str(), nullptr);
    if (hp >= 0.5 && hp <= 5.0) {
        g_cfg.enemy_hp_scale = static_cast<float>(hp);
    }

    double ff = std::wcstod(GetTextW(g_edit_ff_scale).c_str(), nullptr);
    if (ff >= 2.0 && ff <= 20.0) {
        g_cfg.cutscene_ff_scale = static_cast<float>(ff);
    }
}

HWND MakeCtrl(
    const wchar_t* cls,
    const wchar_t* text,
    DWORD style,
    int x, int y, int w, int h,
    int id,
    HFONT font,
    DWORD ex_style = 0) {
    HWND ctrl = CreateWindowExW(
        ex_style, cls, text, WS_CHILD | WS_VISIBLE | style,
        x, y, w, h, g_hwnd,
        id ? reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)) : nullptr,
        GetModuleHandleW(nullptr), nullptr);
    if (font) {
        SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    return ctrl;
}

void BuildUi(HWND hwnd) {
    g_hwnd = hwnd;
    g_ui_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_mono_font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    int y = 12;
    MakeCtrl(L"STATIC", L"GhostOfTsushima.exe (Steam AppID 2215430):", 0, 14, y, 420, 18, 0, g_ui_font);
    y += 20;
    g_edit_exe = MakeCtrl(L"EDIT", L"", ES_AUTOHSCROLL, 14, y, 668, 24, IDC_EXE_PATH, g_ui_font, WS_EX_CLIENTEDGE);
    MakeCtrl(L"BUTTON", L"Browse...", BS_PUSHBUTTON, 690, y - 1, 96, 26, IDC_BTN_BROWSE, g_ui_font);
    y += 34;

    // Group: Session & Connection
    MakeCtrl(L"BUTTON", L"Session && Connection", BS_GROUPBOX, 14, y, 772, 146, 0, g_ui_font);
    int gy = y + 22;
    MakeCtrl(L"STATIC", L"Role:", 0, 28, gy + 2, 48, 18, 0, g_ui_font);
    g_radio_host = MakeCtrl(L"BUTTON", L"Host (Create)", BS_AUTORADIOBUTTON | WS_GROUP, 82, gy, 122, 22, IDC_ROLE_HOST, g_ui_font);
    g_radio_guest = MakeCtrl(L"BUTTON", L"Guest (Join)", BS_AUTORADIOBUTTON, 212, gy, 114, 22, IDC_ROLE_GUEST, g_ui_font);
    MakeCtrl(L"STATIC", L"Player Name:", 0, 390, gy + 2, 92, 18, 0, g_ui_font);
    g_edit_player_name = MakeCtrl(L"EDIT", L"Samurai", ES_AUTOHSCROLL, 486, gy, 284, 22, IDC_PLAYER_NAME, g_ui_font, WS_EX_CLIENTEDGE);

    gy += 28;
    MakeCtrl(L"STATIC", L"Mode:", 0, 28, gy + 2, 48, 18, 0, g_ui_font);
    g_radio_steam = MakeCtrl(L"BUTTON", L"Steam P2P", BS_AUTORADIOBUTTON | WS_GROUP, 82, gy, 108, 22, IDC_MODE_STEAM, g_ui_font);
    g_radio_ip = MakeCtrl(L"BUTTON", L"Direct IP (UDP)", BS_AUTORADIOBUTTON, 200, gy, 130, 22, IDC_MODE_IP, g_ui_font);
    g_radio_hybrid = MakeCtrl(L"BUTTON", L"Hybrid (Steam + IP)", BS_AUTORADIOBUTTON, 340, gy, 160, 22, IDC_MODE_HYBRID, g_ui_font);

    gy += 30;
    MakeCtrl(L"STATIC", L"Host SteamID64:", 0, 28, gy + 3, 108, 18, 0, g_ui_font);
    g_edit_steam_id = MakeCtrl(L"EDIT", L"0", ES_NUMBER | ES_AUTOHSCROLL, 138, gy, 200, 22, IDC_HOST_STEAM_ID, g_ui_font, WS_EX_CLIENTEDGE);
    SendMessageW(g_edit_steam_id, EM_SETLIMITTEXT, 24, 0);

    MakeCtrl(L"STATIC", L"Host IP:", 0, 352, gy + 3, 54, 18, 0, g_ui_font);
    g_edit_host_ip = MakeCtrl(L"EDIT", L"127.0.0.1", ES_AUTOHSCROLL, 408, gy, 134, 22, IDC_HOST_IP, g_ui_font, WS_EX_CLIENTEDGE);

    MakeCtrl(L"STATIC", L"Port:", 0, 552, gy + 3, 36, 18, 0, g_ui_font);
    g_edit_host_port = MakeCtrl(L"EDIT", L"27060", ES_NUMBER | ES_AUTOHSCROLL, 590, gy, 56, 22, IDC_HOST_PORT, g_ui_font, WS_EX_CLIENTEDGE);

    MakeCtrl(L"STATIC", L"Listen:", 0, 656, gy + 3, 46, 18, 0, g_ui_font);
    g_edit_listen_port = MakeCtrl(L"EDIT", L"27060", ES_NUMBER | ES_AUTOHSCROLL, 704, gy, 66, 22, IDC_LISTEN_PORT, g_ui_font, WS_EX_CLIENTEDGE);

    gy += 30;
    g_lbl_hint = MakeCtrl(L"STATIC", L"", 0, 28, gy, 742, 22, IDC_HINT_LABEL, g_ui_font);

    y += 156;
    // Group: Protection, Cutscene Skip & Rules
    MakeCtrl(L"BUTTON", L"Protection, Cutscene Skip && Gameplay Rules (Host syncs rules to Guest)", BS_GROUPBOX, 14, y, 772, 96, 0, g_ui_font);
    int ry = y + 20;
    g_chk_saves = MakeCtrl(L"BUTTON", L"Isolate Saves (got-coop-saves)", BS_AUTOCHECKBOX, 28, ry, 215, 20, IDC_CHK_ISOLATE_SAVES, g_ui_font);
    g_chk_psn = MakeCtrl(L"BUTTON", L"PSN-less Bridge", BS_AUTOCHECKBOX, 256, ry, 140, 20, IDC_CHK_PSN_BRIDGE, g_ui_font);
    g_chk_skip_intro = MakeCtrl(L"BUTTON", L"Skip Intro Video", BS_AUTOCHECKBOX, 412, ry, 142, 20, IDC_CHK_SKIP_INTRO, g_ui_font);

    ry += 24;
    g_chk_cutscene_ff = MakeCtrl(L"BUTTON", L"Cutscene Fast-Forward (Hold F6 / Toggle F7)", BS_AUTOCHECKBOX, 28, ry, 310, 20, IDC_CHK_CUTSCENE_FF, g_ui_font);
    MakeCtrl(L"STATIC", L"Speed (x):", 0, 348, ry + 2, 70, 18, 0, g_ui_font);
    g_edit_ff_scale = MakeCtrl(L"EDIT", L"8.0", ES_AUTOHSCROLL, 420, ry - 1, 52, 22, IDC_CUTSCENE_FF_SCALE, g_ui_font, WS_EX_CLIENTEDGE);
    g_chk_overlay = MakeCtrl(L"BUTTON", L"Direct2D Overlay (F8 HUD)", BS_AUTOCHECKBOX, 500, ry, 250, 20, IDC_CHK_OVERLAY, g_ui_font);

    ry += 26;
    g_chk_no_ff = MakeCtrl(L"BUTTON", L"No Friendly Fire", BS_AUTOCHECKBOX, 28, ry, 134, 20, IDC_CHK_NO_FF, g_ui_font);
    g_chk_revive = MakeCtrl(L"BUTTON", L"Legends Revive", BS_AUTOCHECKBOX, 168, ry, 126, 20, IDC_CHK_REVIVE, g_ui_font);
    g_chk_duels = MakeCtrl(L"BUTTON", L"2v1 Duels", BS_AUTOCHECKBOX, 304, ry, 92, 20, IDC_CHK_COOP_DUELS, g_ui_font);
    g_chk_pull = MakeCtrl(L"BUTTON", L"Pull Cutscenes / Fast Travel", BS_AUTOCHECKBOX, 404, ry, 210, 20, IDC_CHK_PULL_CUTSCENES, g_ui_font);
    MakeCtrl(L"STATIC", L"Enemy HP:", 0, 624, ry + 2, 72, 18, 0, g_ui_font);
    g_edit_hp_scale = MakeCtrl(L"EDIT", L"1.50", ES_AUTOHSCROLL, 698, ry - 1, 72, 22, IDC_HP_SCALE, g_ui_font, WS_EX_CLIENTEDGE);

    y += 106;
    // Action bar (row 1)
    MakeCtrl(L"BUTTON", L"Launch Co-op", BS_DEFPUSHBUTTON, 14, y, 124, 30, IDC_BTN_LAUNCH, g_ui_font);
    MakeCtrl(L"BUTTON", L"Save", BS_PUSHBUTTON, 144, y, 66, 30, IDC_BTN_SAVE, g_ui_font);
    MakeCtrl(L"BUTTON", L"Reconnect", BS_PUSHBUTTON, 216, y, 92, 30, IDC_BTN_RECONNECT, g_ui_font);
    MakeCtrl(L"BUTTON", L"Ping Peer", BS_PUSHBUTTON, 314, y, 88, 30, IDC_BTN_PING, g_ui_font);
    MakeCtrl(L"BUTTON", L"Send Invite", BS_PUSHBUTTON, 408, y, 98, 30, IDC_BTN_INVITE, g_ui_font);
    g_btn_copy_steam = MakeCtrl(L"BUTTON", L"Copy My SteamID", BS_PUSHBUTTON, 512, y, 146, 30, IDC_BTN_COPY_STEAM, g_ui_font);
    MakeCtrl(L"BUTTON", L"Open dist/", BS_PUSHBUTTON, 664, y, 122, 30, IDC_BTN_OPEN_DIR, g_ui_font);

    y += 34;
    // Story Co-op Quick Actions (row 2)
    MakeCtrl(L"BUTTON", L"Warp to Host (F5)", BS_PUSHBUTTON, 14, y, 150, 26, IDC_BTN_WARP_HOST, g_ui_font);
    MakeCtrl(L"BUTTON", L"Sync Story Now", BS_PUSHBUTTON, 172, y, 140, 26, IDC_BTN_SYNC_STORY, g_ui_font);
    MakeCtrl(L"BUTTON", L"Hook Probe (F9)", BS_PUSHBUTTON, 320, y, 140, 26, IDC_BTN_PROBE_HOOKS, g_ui_font);

    y += 32;
    g_lbl_status = MakeCtrl(L"STATIC", L"Status: Waiting for game launch...", 0, 14, y, 772, 20, IDC_STATUS_LABEL, g_ui_font);

    y += 22;
    g_edit_log = MakeCtrl(
        L"EDIT", L"",
        ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL,
        14, y, 772, 194, IDC_LOG_BOX, g_mono_font, WS_EX_CLIENTEDGE);
}

void HandleBrowseExe() {
    wchar_t file_buf[MAX_PATH]{};
    wcsncpy_s(file_buf, g_cfg.game_exe_path.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"Ghost of Tsushima (GhostOfTsushima.exe)\0GhostOfTsushima.exe\0Executables (*.exe)\0*.exe\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        SetWindowTextW(g_edit_exe, file_buf);
    }
}

void HandleSaveConfig(bool silent = false) {
    SyncConfigFromUi();
    if (g_cfg.SaveToFile(g_ini_path)) {
        if (!silent) {
            AppendLogUi(L"[launcher] Saved config to " + g_ini_path);
            g_ipc.SendLine("CMD|reload_cfg");
        }
    } else {
        AppendLogUi(L"[launcher][ERROR] Failed to save config file.");
    }
}

void HandleCopyMySteamId() {
    if (g_local_steam_id == 0) {
        AppendLogUi(L"[launcher] Local SteamID64 not available yet. Launch the game first with Steam running.");
        return;
    }
    std::wstring sid = std::to_wstring(g_local_steam_id);
    if (!OpenClipboard(g_hwnd)) {
        AppendLogUi(L"[launcher][ERROR] Failed to open clipboard.");
        return;
    }
    EmptyClipboard();
    const size_t bytes = (sid.size() + 1) * sizeof(wchar_t);
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hmem) {
        void* ptr = GlobalLock(hmem);
        if (ptr) {
            std::memcpy(ptr, sid.c_str(), bytes);
            GlobalUnlock(hmem);
            SetClipboardData(CF_UNICODETEXT, hmem);
        } else {
            GlobalFree(hmem);
        }
    }
    CloseClipboard();
    AppendLogUi(L"[launcher] Copied Local SteamID64 to clipboard: " + sid);
}

void HandleLaunch() {
    SyncConfigFromUi();

    if (g_cfg.role == gotcoop::Role::Guest && g_cfg.transport_mode == gotcoop::TransportMode::SteamP2P) {
        std::wstring sid_text = GetTextW(g_edit_steam_id);
        size_t digits = 0;
        for (wchar_t c : sid_text) {
            if (c >= L'0' && c <= L'9') ++digits;
        }
        if (g_cfg.host_steam_id == 0) {
            MessageBoxW(
                g_hwnd,
                L"Please enter the Host's 17-digit SteamID64 before launching as a Steam P2P Guest.",
                L"got-coop Launcher",
                MB_ICONERROR | MB_OK);
            return;
        }
        if (digits < 17) {
            std::wstring warn = L"The Host SteamID64 you entered (" + sid_text +
                                L") has only " + std::to_wstring(digits) +
                                L" digits.\nA SteamID64 normally has 17 digits (e.g. 76561198012345678).\n\nLaunch anyway?";
            int choice = MessageBoxW(
                g_hwnd, warn.c_str(), L"got-coop Launcher",
                MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2);
            if (choice != IDYES) {
                return;
            }
        }
    }

    HandleSaveConfig(true);
    AppendLogUi(L"[launcher] Launching GhostOfTsushima.exe (CREATE_SUSPENDED) + early got_coop.dll injection...");
    gotcoop::LaunchOptions opts{};
    opts.exe_path = g_cfg.game_exe_path;
    opts.dll_path = g_dll_path;
    opts.steam_app_id = g_cfg.steam_app_id;
    opts.ini_path = g_ini_path;
    opts.log_path = g_log_path;
    opts.ipc_pipe_name = g_pipe_name;
    auto res = gotcoop::LaunchAndInject(opts);
    if (res.ok) {
        std::wstring msg = L"[launcher] OK! Game started (PID=" + std::to_wstring(res.pid) +
                           L") with got_coop.dll injected before WinMain.";
        AppendLogUi(msg);
        SetWindowTextW(g_lbl_status, (L"Status: Game running (PID=" + std::to_wstring(res.pid) + L") - connecting IPC...").c_str());
        if (g_cfg.overlay_enabled) {
            g_overlay_win.SetEnabled(true);
            g_overlay_win.Start(static_cast<uint32_t>(res.pid));
            AppendLogUi(L"[overlay] Started out-of-process Direct2D overlay (DLSS-G/FSR3 safe).");
        }
    } else {
        std::wstring err = L"[launcher][ERROR] " + gotcoop::Utf8ToWide(res.error);
        AppendLogUi(err);
        MessageBoxW(g_hwnd, gotcoop::Utf8ToWide(res.error).c_str(), L"got-coop Launcher", MB_ICONERROR | MB_OK);
    }
}

void ParseSteamIdFromStatus(const std::string& status_body) {
    size_t pos = status_body.find("steam=");
    if (pos == std::string::npos) return;
    pos += 6;
    uint64_t sid = std::strtoull(status_body.c_str() + pos, nullptr, 10);
    if (sid != 0 && sid != g_local_steam_id) {
        g_local_steam_id = sid;
        AppendLogUi(L"[launcher] Detected Local SteamID64=" + std::to_wstring(g_local_steam_id) +
                    L" (use 'Copy My SteamID' to share)");
    }
}

void ProcessIpcLine(const std::string& line) {
    if (line.rfind("LOG|", 0) == 0) {
        AppendLogUi(gotcoop::Utf8ToWide(line.substr(4)));
    } else if (line.rfind("STATUS|", 0) == 0) {
        std::string body = line.substr(7);
        ParseSteamIdFromStatus(body);
        std::wstring st = L"Status: " + gotcoop::Utf8ToWide(body);
        SetWindowTextW(g_lbl_status, st.c_str());
    } else if (line == "EVENT|ipc_connected") {
        AppendLogUi(L"[ipc] Connected to got_coop.dll inside the game!");
    } else if (line == "EVENT|ipc_disconnected") {
        AppendLogUi(L"[ipc] got_coop.dll disconnected (game closed).");
        SetWindowTextW(g_lbl_status, L"Status: Waiting for game launch...");
    } else {
        AppendLogUi(gotcoop::Utf8ToWide(line));
    }
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_CREATE:
            BuildUi(hwnd);
            SyncUiFromConfig();
            AppendLogUi(L"=== got-coop Launcher v1.0 (Seamless Story Co-op + Adaptive Sync v2 + Direct2D Overlay) ===");
            AppendLogUi(L"[launcher] IPC Pipe: " + g_pipe_name);
            AppendLogUi(L"[launcher] Config: " + g_ini_path);
            AppendLogUi(L"[launcher] Isolated saves: Documents\\Ghost of Tsushima DIRECTOR'S CUT\\" + g_cfg.save_subdir);
            g_ipc.Start([](const std::string& line) {
                EnqueueIpcLine(line);
            }, g_pipe_name);
            return 0;

        case WM_APP_IPC_LINE: {
            std::deque<std::string> batch;
            {
                std::lock_guard<std::mutex> lock(g_log_queue_mutex);
                batch.swap(g_log_queue);
            }
            for (const auto& l : batch) {
                ProcessIpcLine(l);
            }
            return 0;
        }

        case WM_COMMAND:
            switch (LOWORD(wparam)) {
                case IDC_ROLE_HOST:
                case IDC_ROLE_GUEST:
                case IDC_MODE_STEAM:
                case IDC_MODE_IP:
                case IDC_MODE_HYBRID:
                    UpdateFieldStates();
                    break;
                case IDC_BTN_BROWSE:
                    HandleBrowseExe();
                    break;
                case IDC_BTN_SAVE:
                    HandleSaveConfig(false);
                    break;
                case IDC_BTN_LAUNCH:
                    HandleLaunch();
                    break;
                case IDC_BTN_RECONNECT:
                    HandleSaveConfig(true);
                    if (!g_ipc.SendLine("CMD|reconnect")) {
                        AppendLogUi(L"[launcher] Game not connected to IPC yet.");
                    }
                    break;
                case IDC_BTN_PING:
                    if (!g_ipc.SendLine("CMD|ping")) {
                        AppendLogUi(L"[launcher] Game not connected to IPC yet.");
                    }
                    break;
                case IDC_BTN_INVITE:
                    if (!g_ipc.SendLine("CMD|invite")) {
                        AppendLogUi(L"[launcher] Game not connected to IPC yet.");
                    }
                    break;
                case IDC_BTN_WARP_HOST:
                    if (!g_ipc.SendLine("CMD|warp")) {
                        AppendLogUi(L"[launcher] Game not connected to IPC yet.");
                    }
                    break;
                case IDC_BTN_SYNC_STORY:
                    if (!g_ipc.SendLine("CMD|sync_story")) {
                        AppendLogUi(L"[launcher] Game not connected to IPC yet.");
                    }
                    break;
                case IDC_BTN_PROBE_HOOKS:
                    if (!g_ipc.SendLine("CMD|probe_hooks")) {
                        AppendLogUi(L"[launcher] Game not connected to IPC yet.");
                    }
                    break;
                case IDC_CHK_OVERLAY:
                    SyncConfigFromUi();
                    break;
                case IDC_BTN_COPY_STEAM:
                    HandleCopyMySteamId();
                    break;
                case IDC_BTN_OPEN_DIR:
                    ShellExecuteW(hwnd, L"open", g_app_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    break;
            }
            return 0;

        case WM_DESTROY:
            g_overlay_win.Stop();
            g_ipc.Stop();
            if (g_ui_font) DeleteObject(g_ui_font);
            if (g_mono_font) DeleteObject(g_mono_font);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    g_app_dir = GetExeDirectory();
    g_ini_path = g_app_dir + L"\\got_coop.ini";
    g_dll_path = g_app_dir + L"\\got_coop.dll";
    g_pipe_name = L"\\\\.\\pipe\\got_coop_ipc_" + std::to_wstring(GetCurrentProcessId());

    // Optional CLI: got_coop_launcher.exe --config <path_to_ini>
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i + 1 < argc; ++i) {
            if (_wcsicmp(argv[i], L"--config") == 0) {
                std::wstring arg = argv[i + 1];
                if (arg.find(L':') != std::wstring::npos || arg.rfind(L"\\\\", 0) == 0) {
                    g_ini_path = arg;
                } else {
                    g_ini_path = g_app_dir + L"\\" + arg;
                }
            }
        }
        LocalFree(argv);
    }

    size_t dot = g_ini_path.find_last_of(L'.');
    g_log_path = (dot != std::wstring::npos ? g_ini_path.substr(0, dot) : g_ini_path) + L"_mod.log";

    g_cfg = gotcoop::CoopConfig::Defaults();
    if (!g_cfg.LoadFromFile(g_ini_path)) {
        g_cfg.SaveToFile(g_ini_path);
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &MainWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"GotCoopLauncherWnd";
    RegisterClassExW(&wc);

    RECT wr{0, 0, 800, 624};
    AdjustWindowRectEx(&wr, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0);

    std::wstring role_label = g_cfg.role == gotcoop::Role::Host ? L"HOST" : L"GUEST";
    std::wstring win_title = L"Ghost of Tsushima Co-op Launcher [" + role_label + L"] - " +
                             gotcoop::Utf8ToWide(g_cfg.player_name);

    HWND hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        win_title.c_str(),
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hInstance, nullptr);
    if (!hwnd) return 1;

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
