#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include "injector.h"
#include "../common/config.h"
#include "../common/ipc.h"
#include "../common/logger.h"

#include <cstdlib>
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

    IDC_MODE_HYBRID = 301,
    IDC_MODE_IP = 302,
    IDC_MODE_STEAM = 303,

    IDC_LISTEN_PORT = 401,
    IDC_HOST_IP = 402,
    IDC_HOST_PORT = 403,
    IDC_HOST_STEAM_ID = 404,
    IDC_PLAYER_NAME = 405,

    IDC_CHK_NO_FF = 501,
    IDC_CHK_REVIVE = 502,
    IDC_CHK_COOP_DUELS = 503,
    IDC_CHK_PULL_CUTSCENES = 504,
    IDC_CHK_ISOLATE_SAVES = 505,
    IDC_CHK_PSN_BRIDGE = 506,
    IDC_HP_SCALE = 507,

    IDC_BTN_SAVE = 601,
    IDC_BTN_LAUNCH = 602,
    IDC_BTN_PING = 603,
    IDC_BTN_SCAN = 604,
    IDC_BTN_OPEN_DIR = 605,

    IDC_STATUS_LABEL = 701,
    IDC_LOG_BOX = 702,
};

constexpr UINT WM_APP_IPC_LINE = WM_APP + 1;

HWND g_hwnd = nullptr;
HWND g_edit_exe = nullptr;
HWND g_radio_host = nullptr;
HWND g_radio_guest = nullptr;
HWND g_radio_hybrid = nullptr;
HWND g_radio_ip = nullptr;
HWND g_radio_steam = nullptr;
HWND g_edit_listen_port = nullptr;
HWND g_edit_host_ip = nullptr;
HWND g_edit_host_port = nullptr;
HWND g_edit_steam_id = nullptr;
HWND g_edit_player_name = nullptr;
HWND g_chk_no_ff = nullptr;
HWND g_chk_revive = nullptr;
HWND g_chk_duels = nullptr;
HWND g_chk_pull = nullptr;
HWND g_chk_saves = nullptr;
HWND g_chk_psn = nullptr;
HWND g_edit_hp_scale = nullptr;
HWND g_lbl_status = nullptr;
HWND g_edit_log = nullptr;

HFONT g_ui_font = nullptr;
HFONT g_mono_font = nullptr;

gotcoop::CoopConfig g_cfg;
std::wstring g_app_dir;
std::wstring g_ini_path;
std::wstring g_log_path;
std::wstring g_dll_path;
std::wstring g_pipe_name;
gotcoop::IpcServer g_ipc;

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

void SyncUiFromConfig() {
    SetWindowTextW(g_edit_exe, g_cfg.game_exe_path.c_str());

    SendMessageW(g_radio_host, BM_SETCHECK, g_cfg.role == gotcoop::Role::Host ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_radio_guest, BM_SETCHECK, g_cfg.role == gotcoop::Role::Guest ? BST_CHECKED : BST_UNCHECKED, 0);

    SendMessageW(g_radio_hybrid, BM_SETCHECK, g_cfg.transport_mode == gotcoop::TransportMode::Hybrid ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_radio_ip, BM_SETCHECK, g_cfg.transport_mode == gotcoop::TransportMode::DirectIP ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_radio_steam, BM_SETCHECK, g_cfg.transport_mode == gotcoop::TransportMode::SteamP2P ? BST_CHECKED : BST_UNCHECKED, 0);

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

    wchar_t hp_buf[32];
    std::swprintf(hp_buf, 32, L"%.2f", g_cfg.enemy_hp_scale);
    SetWindowTextW(g_edit_hp_scale, hp_buf);
}

void SyncConfigFromUi() {
    g_cfg.game_exe_path = GetTextW(g_edit_exe);
    g_cfg.role = (SendMessageW(g_radio_guest, BM_GETCHECK, 0, 0) == BST_CHECKED)
                     ? gotcoop::Role::Guest
                     : gotcoop::Role::Host;

    if (SendMessageW(g_radio_ip, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        g_cfg.transport_mode = gotcoop::TransportMode::DirectIP;
    } else if (SendMessageW(g_radio_steam, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        g_cfg.transport_mode = gotcoop::TransportMode::SteamP2P;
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

    double hp = std::wcstod(GetTextW(g_edit_hp_scale).c_str(), nullptr);
    if (hp >= 0.5 && hp <= 5.0) {
        g_cfg.enemy_hp_scale = static_cast<float>(hp);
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
    MakeCtrl(L"STATIC", L"GhostOfTsushima.exe (Steam AppID 2215430):", 0, 14, y, 400, 18, 0, g_ui_font);
    y += 20;
    g_edit_exe = MakeCtrl(L"EDIT", L"", ES_AUTOHSCROLL, 14, y, 646, 24, IDC_EXE_PATH, g_ui_font, WS_EX_CLIENTEDGE);
    MakeCtrl(L"BUTTON", L"Procurar...", BS_PUSHBUTTON, 668, y - 1, 96, 26, IDC_BTN_BROWSE, g_ui_font);
    y += 34;

    // Group: Sessão & Rede
    MakeCtrl(L"BUTTON", L"Sessão && Transporte (Híbrido: IP Direto UDP + Steam P2P)", BS_GROUPBOX, 14, y, 750, 134, 0, g_ui_font);
    int gy = y + 22;
    MakeCtrl(L"STATIC", L"Função:", 0, 28, gy + 2, 60, 18, 0, g_ui_font);
    g_radio_host = MakeCtrl(L"BUTTON", L"Host (Criar Sessão)", BS_AUTORADIOBUTTON | WS_GROUP, 92, gy, 155, 22, IDC_ROLE_HOST, g_ui_font);
    g_radio_guest = MakeCtrl(L"BUTTON", L"Convidado (Entrar)", BS_AUTORADIOBUTTON, 255, gy, 150, 22, IDC_ROLE_GUEST, g_ui_font);
    MakeCtrl(L"STATIC", L"Nome:", 0, 440, gy + 2, 48, 18, 0, g_ui_font);
    g_edit_player_name = MakeCtrl(L"EDIT", L"Samurai", ES_AUTOHSCROLL, 492, gy, 256, 22, IDC_PLAYER_NAME, g_ui_font, WS_EX_CLIENTEDGE);

    gy += 28;
    MakeCtrl(L"STATIC", L"Rede:", 0, 28, gy + 2, 60, 18, 0, g_ui_font);
    g_radio_hybrid = MakeCtrl(L"BUTTON", L"Híbrido (Steam + IP)", BS_AUTORADIOBUTTON | WS_GROUP, 92, gy, 160, 22, IDC_MODE_HYBRID, g_ui_font);
    g_radio_ip = MakeCtrl(L"BUTTON", L"IP Direto (UDP)", BS_AUTORADIOBUTTON, 260, gy, 130, 22, IDC_MODE_IP, g_ui_font);
    g_radio_steam = MakeCtrl(L"BUTTON", L"Steam P2P (AppID 2215430)", BS_AUTORADIOBUTTON, 398, gy, 210, 22, IDC_MODE_STEAM, g_ui_font);

    gy += 32;
    MakeCtrl(L"STATIC", L"Porta Host:", 0, 28, gy + 3, 74, 18, 0, g_ui_font);
    g_edit_listen_port = MakeCtrl(L"EDIT", L"27060", ES_NUMBER, 106, gy, 74, 22, IDC_LISTEN_PORT, g_ui_font, WS_EX_CLIENTEDGE);

    MakeCtrl(L"STATIC", L"IP do Host:", 0, 196, gy + 3, 72, 18, 0, g_ui_font);
    g_edit_host_ip = MakeCtrl(L"EDIT", L"127.0.0.1", ES_AUTOHSCROLL, 272, gy, 146, 22, IDC_HOST_IP, g_ui_font, WS_EX_CLIENTEDGE);

    MakeCtrl(L"STATIC", L"Porta:", 0, 428, gy + 3, 44, 18, 0, g_ui_font);
    g_edit_host_port = MakeCtrl(L"EDIT", L"27060", ES_NUMBER, 474, gy, 68, 22, IDC_HOST_PORT, g_ui_font, WS_EX_CLIENTEDGE);

    MakeCtrl(L"STATIC", L"SteamID64:", 0, 554, gy + 3, 74, 18, 0, g_ui_font);
    g_edit_steam_id = MakeCtrl(L"EDIT", L"0", ES_NUMBER, 628, gy, 120, 22, IDC_HOST_STEAM_ID, g_ui_font, WS_EX_CLIENTEDGE);

    y += 144;
    // Group: Regras & PSN
    MakeCtrl(L"BUTTON", L"Regras Legends + Seamless && Proteção", BS_GROUPBOX, 14, y, 750, 74, 0, g_ui_font);
    int ry = y + 20;
    g_chk_no_ff = MakeCtrl(L"BUTTON", L"Sem Fogo Amigo", BS_AUTOCHECKBOX, 28, ry, 136, 20, IDC_CHK_NO_FF, g_ui_font);
    g_chk_revive = MakeCtrl(L"BUTTON", L"Revive (Legends)", BS_AUTOCHECKBOX, 174, ry, 136, 20, IDC_CHK_REVIVE, g_ui_font);
    g_chk_duels = MakeCtrl(L"BUTTON", L"Duelos 2v1", BS_AUTOCHECKBOX, 320, ry, 102, 20, IDC_CHK_COOP_DUELS, g_ui_font);
    g_chk_pull = MakeCtrl(L"BUTTON", L"Puxar Cutscenes / Fast Travel", BS_AUTOCHECKBOX, 430, ry, 210, 20, IDC_CHK_PULL_CUTSCENES, g_ui_font);

    ry += 25;
    g_chk_saves = MakeCtrl(L"BUTTON", L"Isolar Saves (got-coop-saves)", BS_AUTOCHECKBOX, 28, ry, 215, 20, IDC_CHK_ISOLATE_SAVES, g_ui_font);
    g_chk_psn = MakeCtrl(L"BUTTON", L"Emular PSN Local (Sem PSN)", BS_AUTOCHECKBOX, 256, ry, 205, 20, IDC_CHK_PSN_BRIDGE, g_ui_font);
    MakeCtrl(L"STATIC", L"Escala HP Inimigos:", 0, 496, ry + 2, 128, 18, 0, g_ui_font);
    g_edit_hp_scale = MakeCtrl(L"EDIT", L"1.50", ES_AUTOHSCROLL, 628, ry, 58, 22, IDC_HP_SCALE, g_ui_font, WS_EX_CLIENTEDGE);

    y += 84;
    // Action buttons
    MakeCtrl(L"BUTTON", L"Iniciar Ghost of Tsushima Co-op", BS_DEFPUSHBUTTON, 14, y, 240, 32, IDC_BTN_LAUNCH, g_ui_font);
    MakeCtrl(L"BUTTON", L"Salvar Config", BS_PUSHBUTTON, 264, y, 112, 32, IDC_BTN_SAVE, g_ui_font);
    MakeCtrl(L"BUTTON", L"Ping Peer", BS_PUSHBUTTON, 386, y, 96, 32, IDC_BTN_PING, g_ui_font);
    MakeCtrl(L"BUTTON", L"Escanear EXE (RE)", BS_PUSHBUTTON, 492, y, 134, 32, IDC_BTN_SCAN, g_ui_font);
    MakeCtrl(L"BUTTON", L"Abrir Pasta dist/", BS_PUSHBUTTON, 636, y, 128, 32, IDC_BTN_OPEN_DIR, g_ui_font);

    y += 40;
    g_lbl_status = MakeCtrl(L"STATIC", L"Status: Aguardando inicialização do jogo...", 0, 14, y, 750, 20, IDC_STATUS_LABEL, g_ui_font);

    y += 22;
    g_edit_log = MakeCtrl(
        L"EDIT", L"",
        ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL,
        14, y, 750, 232, IDC_LOG_BOX, g_mono_font, WS_EX_CLIENTEDGE);
}

void HandleBrowseExe() {
    wchar_t file_buf[MAX_PATH]{};
    wcsncpy_s(file_buf, g_cfg.game_exe_path.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"Ghost of Tsushima (GhostOfTsushima.exe)\0GhostOfTsushima.exe\0Executáveis (*.exe)\0*.exe\0";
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
            AppendLogUi(L"[launcher] Configuração salva em got_coop.ini");
            g_ipc.SendLine("CMD|reload_cfg");
        }
    } else {
        AppendLogUi(L"[launcher][ERRO] Falha ao salvar got_coop.ini");
    }
}

void HandleLaunch() {
    HandleSaveConfig(true);
    AppendLogUi(L"[launcher] Iniciando GhostOfTsushima.exe (CREATE_SUSPENDED) + injeção precoce de got_coop.dll...");
    gotcoop::LaunchOptions opts{};
    opts.exe_path = g_cfg.game_exe_path;
    opts.dll_path = g_dll_path;
    opts.steam_app_id = g_cfg.steam_app_id;
    opts.ini_path = g_ini_path;
    opts.log_path = g_log_path;
    opts.ipc_pipe_name = g_pipe_name;
    auto res = gotcoop::LaunchAndInject(opts);
    if (res.ok) {
        std::wstring msg = L"[launcher] OK! Jogo iniciado (PID=" + std::to_wstring(res.pid) +
                           L") com got_coop.dll injetada antes do WinMain.";
        AppendLogUi(msg);
        SetWindowTextW(g_lbl_status, (L"Status: Jogo rodando (PID=" + std::to_wstring(res.pid) + L") — conectando IPC...").c_str());
    } else {
        std::wstring err = L"[launcher][ERRO] " + gotcoop::Utf8ToWide(res.error);
        AppendLogUi(err);
        MessageBoxW(g_hwnd, gotcoop::Utf8ToWide(res.error).c_str(), L"got-coop Launcher", MB_ICONERROR | MB_OK);
    }
}

void ProcessIpcLine(const std::string& line) {
    if (line.rfind("LOG|", 0) == 0) {
        AppendLogUi(gotcoop::Utf8ToWide(line.substr(4)));
    } else if (line.rfind("STATUS|", 0) == 0) {
        std::wstring st = L"Status: " + gotcoop::Utf8ToWide(line.substr(7));
        SetWindowTextW(g_lbl_status, st.c_str());
    } else if (line == "EVENT|ipc_connected") {
        AppendLogUi(L"[ipc] Conectado à got_coop.dll dentro do jogo!");
    } else if (line == "EVENT|ipc_disconnected") {
        AppendLogUi(L"[ipc] got_coop.dll desconectada (jogo encerrado).");
        SetWindowTextW(g_lbl_status, L"Status: Aguardando inicialização do jogo...");
    } else {
        AppendLogUi(gotcoop::Utf8ToWide(line));
    }
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_CREATE:
            BuildUi(hwnd);
            SyncUiFromConfig();
            AppendLogUi(L"=== got-coop Launcher v0.2 (Suporte Dual-Instance + PSN-less Bridge + Hybrid Netcode) ===");
            AppendLogUi(L"[launcher] IPC Pipe exclusivo: " + g_pipe_name);
            AppendLogUi(L"[launcher] Config ativa: " + g_ini_path);
            AppendLogUi(L"[launcher] Saves isolados em: Documents\\Ghost of Tsushima DIRECTOR'S CUT\\" + g_cfg.save_subdir);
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
                case IDC_BTN_BROWSE:
                    HandleBrowseExe();
                    break;
                case IDC_BTN_SAVE:
                    HandleSaveConfig(false);
                    break;
                case IDC_BTN_LAUNCH:
                    HandleLaunch();
                    break;
                case IDC_BTN_PING:
                    if (!g_ipc.SendLine("CMD|ping")) {
                        AppendLogUi(L"[launcher] Jogo ainda não conectado ao IPC.");
                    }
                    break;
                case IDC_BTN_SCAN:
                    if (!g_ipc.SendLine("CMD|scan")) {
                        AppendLogUi(L"[launcher] Inicie o jogo primeiro para rodar o scanner em tempo de execução.");
                    }
                    break;
                case IDC_BTN_OPEN_DIR:
                    ShellExecuteW(hwnd, L"open", g_app_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    break;
            }
            return 0;

        case WM_DESTROY:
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

    RECT wr{0, 0, 778, 608};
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
