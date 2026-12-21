#include "save_redirect.h"
#include "iat_hook.h"
#include "../common/config.h"
#include "../common/logger.h"

#include <algorithm>
#include <atomic>
#include <cwctype>

namespace gotcoop {

namespace {

std::wstring g_save_subdir = L"got-coop-saves";
bool g_installed = false;
std::atomic<int> g_logged_redirects{0};

void LogRedirectedPath(const char* api, const std::wstring& original, const std::wstring& redirected) {
    int n = g_logged_redirects.fetch_add(1);
    if (n < 30) {
        GOT_LOG_INFO("save", "Redirected %s: '%s' -> '%s'",
                     api, WideToUtf8(original).c_str(), WideToUtf8(redirected).c_str());
    }
}

using FnCreateFileW = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using FnCreateDirectoryW = BOOL(WINAPI*)(LPCWSTR, LPSECURITY_ATTRIBUTES);
using FnGetFileAttributesW = DWORD(WINAPI*)(LPCWSTR);
using FnGetFileAttributesExW = BOOL(WINAPI*)(LPCWSTR, GET_FILEEX_INFO_LEVELS, LPVOID);
using FnDeleteFileW = BOOL(WINAPI*)(LPCWSTR);
using FnMoveFileExW = BOOL(WINAPI*)(LPCWSTR, LPCWSTR, DWORD);
using FnFindFirstFileW = HANDLE(WINAPI*)(LPCWSTR, LPWIN32_FIND_DATAW);
using FnFindFirstFileExW = HANDLE(WINAPI*)(LPCWSTR, FINDEX_INFO_LEVELS, LPVOID, FINDEX_SEARCH_OPS, LPVOID, DWORD);
using FnSHCreateDirectoryExW = int(WINAPI*)(HWND, LPCWSTR, const SECURITY_ATTRIBUTES*);
using FnSHCreateDirectory = int(WINAPI*)(HWND, PCWSTR);
using FnPathFileExistsW = BOOL(WINAPI*)(LPCWSTR);
using FnWMkdir = int(__cdecl*)(const wchar_t*);
using FnWRmdir = int(__cdecl*)(const wchar_t*);

FnCreateFileW g_orig_CreateFileW = nullptr;
FnCreateDirectoryW g_orig_CreateDirectoryW = nullptr;
FnGetFileAttributesW g_orig_GetFileAttributesW = nullptr;
FnGetFileAttributesExW g_orig_GetFileAttributesExW = nullptr;
FnDeleteFileW g_orig_DeleteFileW = nullptr;
FnMoveFileExW g_orig_MoveFileExW = nullptr;
FnFindFirstFileW g_orig_FindFirstFileW = nullptr;
FnFindFirstFileExW g_orig_FindFirstFileExW = nullptr;
FnSHCreateDirectoryExW g_orig_SHCreateDirectoryExW = nullptr;
FnSHCreateDirectory g_orig_SHCreateDirectory = nullptr;
FnPathFileExistsW g_orig_PathFileExistsW = nullptr;
FnWMkdir g_orig_wmkdir = nullptr;
FnWRmdir g_orig_wrmdir = nullptr;

std::wstring ToLowerW(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return s;
}

std::wstring StripTrailingSeparators(std::wstring path) {
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
        path.pop_back();
    }
    return path;
}

void EnsureParentDirectories(const std::wstring& path) {
    if (!g_orig_CreateDirectoryW) return;
    std::wstring trimmed = StripTrailingSeparators(path);
    size_t last_sep = trimmed.find_last_of(L"\\/");
    if (last_sep == std::wstring::npos || last_sep <= 2) {
        return;
    }
    std::wstring parent = trimmed.substr(0, last_sep);
    size_t pos = parent.find_first_of(L"\\/", 3);
    while (pos != std::wstring::npos) {
        std::wstring partial = parent.substr(0, pos);
        if (partial.size() > 2 && partial.back() != L':') {
            g_orig_CreateDirectoryW(partial.c_str(), nullptr);
        }
        pos = parent.find_first_of(L"\\/", pos + 1);
    }
    if (parent.size() > 2 && parent.back() != L':') {
        g_orig_CreateDirectoryW(parent.c_str(), nullptr);
    }
}

HANDLE WINAPI HookCreateFileW(
    LPCWSTR name,
    DWORD access,
    DWORD share,
    LPSECURITY_ATTRIBUTES sa,
    DWORD disp,
    DWORD flags,
    HANDLE tmpl) {
    if (name) {
        std::wstring redir = RewriteSavePath(name, g_save_subdir);
        if (!redir.empty()) {
            LogRedirectedPath("CreateFileW", name, redir);
            if (access & (GENERIC_WRITE | FILE_WRITE_DATA | FILE_APPEND_DATA)) {
                EnsureParentDirectories(redir);
            }
            return g_orig_CreateFileW(redir.c_str(), access, share, sa, disp, flags, tmpl);
        }
    }
    return g_orig_CreateFileW(name, access, share, sa, disp, flags, tmpl);
}

BOOL WINAPI HookCreateDirectoryW(LPCWSTR path, LPSECURITY_ATTRIBUTES sa) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            std::wstring clean = StripTrailingSeparators(redir);
            EnsureParentDirectories(clean);
            BOOL ok = g_orig_CreateDirectoryW(clean.c_str(), sa);
            DWORD err = ok ? 0 : GetLastError();
            if (g_logged_redirects.load() < 30) {
                GOT_LOG_INFO("save", "CreateDirectoryW '%s' -> ok=%d err=%lu",
                             WideToUtf8(clean).c_str(), ok ? 1 : 0, err);
                g_logged_redirects.fetch_add(1);
            }
            return ok;
        }
    }
    return g_orig_CreateDirectoryW(path, sa);
}

DWORD WINAPI HookGetFileAttributesW(LPCWSTR path) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            LogRedirectedPath("GetFileAttributesW", path, redir);
            return g_orig_GetFileAttributesW(redir.c_str());
        }
    }
    return g_orig_GetFileAttributesW(path);
}

BOOL WINAPI HookGetFileAttributesExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID info) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            return g_orig_GetFileAttributesExW(redir.c_str(), level, info);
        }
    }
    return g_orig_GetFileAttributesExW(path, level, info);
}

BOOL WINAPI HookDeleteFileW(LPCWSTR path) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            return g_orig_DeleteFileW(redir.c_str());
        }
    }
    return g_orig_DeleteFileW(path);
}

BOOL WINAPI HookMoveFileExW(LPCWSTR existing_file, LPCWSTR new_file, DWORD flags) {
    std::wstring r1 = existing_file ? RewriteSavePath(existing_file, g_save_subdir) : L"";
    std::wstring r2 = new_file ? RewriteSavePath(new_file, g_save_subdir) : L"";
    if (!r2.empty()) {
        EnsureParentDirectories(r2);
    }
    return g_orig_MoveFileExW(
        r1.empty() ? existing_file : r1.c_str(),
        r2.empty() ? new_file : r2.c_str(),
        flags);
}

HANDLE WINAPI HookFindFirstFileW(LPCWSTR path, LPWIN32_FIND_DATAW find_data) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            LogRedirectedPath("FindFirstFileW", path, redir);
            return g_orig_FindFirstFileW(redir.c_str(), find_data);
        }
    }
    return g_orig_FindFirstFileW(path, find_data);
}

HANDLE WINAPI HookFindFirstFileExW(
    LPCWSTR path,
    FINDEX_INFO_LEVELS info_level,
    LPVOID find_data,
    FINDEX_SEARCH_OPS search_op,
    LPVOID search_filter,
    DWORD additional_flags) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            LogRedirectedPath("FindFirstFileExW", path, redir);
            return g_orig_FindFirstFileExW(redir.c_str(), info_level, find_data, search_op, search_filter, additional_flags);
        }
    }
    return g_orig_FindFirstFileExW(path, info_level, find_data, search_op, search_filter, additional_flags);
}

int WINAPI HookSHCreateDirectoryExW(HWND hwnd, LPCWSTR path, const SECURITY_ATTRIBUTES* sa) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            std::wstring clean = StripTrailingSeparators(redir);
            EnsureParentDirectories(clean);
            int rc = g_orig_SHCreateDirectoryExW(hwnd, clean.c_str(), sa);
            if (g_logged_redirects.load() < 30) {
                GOT_LOG_INFO("save", "SHCreateDirectoryExW '%s' -> rc=%d",
                             WideToUtf8(clean).c_str(), rc);
                g_logged_redirects.fetch_add(1);
            }
            return rc;
        }
    }
    return g_orig_SHCreateDirectoryExW(hwnd, path, sa);
}

int WINAPI HookSHCreateDirectory(HWND hwnd, PCWSTR path) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            std::wstring clean = StripTrailingSeparators(redir);
            EnsureParentDirectories(clean);
            int rc = g_orig_SHCreateDirectory(hwnd, clean.c_str());
            if (g_logged_redirects.load() < 30) {
                GOT_LOG_INFO("save", "SHCreateDirectory(ORD#165) '%s' -> rc=%d",
                             WideToUtf8(clean).c_str(), rc);
                g_logged_redirects.fetch_add(1);
            }
            return rc;
        }
    }
    return g_orig_SHCreateDirectory(hwnd, path);
}

BOOL WINAPI HookPathFileExistsW(LPCWSTR path) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            LogRedirectedPath("PathFileExistsW", path, redir);
            return g_orig_PathFileExistsW(redir.c_str());
        }
    }
    return g_orig_PathFileExistsW(path);
}

int __cdecl HookWMkdir(const wchar_t* path) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            std::wstring clean = StripTrailingSeparators(redir);
            EnsureParentDirectories(clean);
            int rc = g_orig_wmkdir(clean.c_str());
            if (g_logged_redirects.load() < 30) {
                GOT_LOG_INFO("save", "_wmkdir '%s' -> rc=%d",
                             WideToUtf8(clean).c_str(), rc);
                g_logged_redirects.fetch_add(1);
            }
            return rc;
        }
    }
    return g_orig_wmkdir(path);
}

int __cdecl HookWRmdir(const wchar_t* path) {
    if (path) {
        std::wstring redir = RewriteSavePath(path, g_save_subdir);
        if (!redir.empty()) {
            std::wstring clean = StripTrailingSeparators(redir);
            LogRedirectedPath("_wrmdir", path, clean);
            return g_orig_wrmdir(clean.c_str());
        }
    }
    return g_orig_wrmdir(path);
}

} // namespace

std::wstring RewriteSavePath(const std::wstring& input, const std::wstring& subdir) {
    if (input.empty() || subdir.empty()) return {};

    std::wstring norm = input;
    std::replace(norm.begin(), norm.end(), L'/', L'\\');
    std::wstring low = ToLowerW(norm);

    // Never redirect files inside Steam's game installation folder
    if (low.find(L"\\steamapps\\common\\") != std::wstring::npos) {
        return {};
    }

    // Match Documents\Ghost of Tsushima DIRECTOR'S CUT\...
    const std::wstring marker = L"\\ghost of tsushima director's cut\\";
    size_t pos = low.find(marker);
    if (pos == std::wstring::npos) {
        return {};
    }

    size_t tail_pos = pos + marker.size();
    std::wstring tail = norm.substr(tail_pos);
    std::wstring low_tail = low.substr(tail_pos);
    std::wstring low_subdir = ToLowerW(subdir);

    // Prevent double redirection
    if (low_tail.rfind(low_subdir + L"\\", 0) == 0 || low_tail == low_subdir) {
        return {};
    }

    // Avoid redirecting empty root or unrelated temp folders if desired — keep full save tree isolated
    if (tail.empty()) {
        return {};
    }

    return norm.substr(0, tail_pos) + subdir + L"\\" + tail;
}

bool InstallSaveRedirectHooks(HMODULE target_module, const std::wstring& save_subdir) {
    if (g_installed) return true;
    if (!target_module || save_subdir.empty()) return false;
    g_save_subdir = save_subdir;

    int k32 = 0;
    k32 += HookModuleImport(target_module, "KERNEL32.dll", "CreateFileW", &HookCreateFileW, reinterpret_cast<void**>(&g_orig_CreateFileW)) ? 1 : 0;
    k32 += HookModuleImport(target_module, "KERNEL32.dll", "CreateDirectoryW", &HookCreateDirectoryW, reinterpret_cast<void**>(&g_orig_CreateDirectoryW)) ? 1 : 0;
    k32 += HookModuleImport(target_module, "KERNEL32.dll", "GetFileAttributesW", &HookGetFileAttributesW, reinterpret_cast<void**>(&g_orig_GetFileAttributesW)) ? 1 : 0;
    k32 += HookModuleImport(target_module, "KERNEL32.dll", "GetFileAttributesExW", &HookGetFileAttributesExW, reinterpret_cast<void**>(&g_orig_GetFileAttributesExW)) ? 1 : 0;
    k32 += HookModuleImport(target_module, "KERNEL32.dll", "DeleteFileW", &HookDeleteFileW, reinterpret_cast<void**>(&g_orig_DeleteFileW)) ? 1 : 0;
    k32 += HookModuleImport(target_module, "KERNEL32.dll", "MoveFileExW", &HookMoveFileExW, reinterpret_cast<void**>(&g_orig_MoveFileExW)) ? 1 : 0;
    k32 += HookModuleImport(target_module, "KERNEL32.dll", "FindFirstFileW", &HookFindFirstFileW, reinterpret_cast<void**>(&g_orig_FindFirstFileW)) ? 1 : 0;
    k32 += HookModuleImport(target_module, "KERNEL32.dll", "FindFirstFileExW", &HookFindFirstFileExW, reinterpret_cast<void**>(&g_orig_FindFirstFileExW)) ? 1 : 0;

    int sh32 = 0;
    sh32 += HookModuleImport(target_module, "SHELL32.dll", "SHCreateDirectoryExW", &HookSHCreateDirectoryExW, reinterpret_cast<void**>(&g_orig_SHCreateDirectoryExW)) ? 1 : 0;
    sh32 += HookModuleImportByOrdinal(target_module, "SHELL32.dll", 165, &HookSHCreateDirectory, reinterpret_cast<void**>(&g_orig_SHCreateDirectory)) ? 1 : 0;

    int shlw = 0;
    shlw += HookModuleImport(target_module, "SHLWAPI.dll", "PathFileExistsW", &HookPathFileExistsW, reinterpret_cast<void**>(&g_orig_PathFileExistsW)) ? 1 : 0;

    int crt = 0;
    crt += HookModuleImport(target_module, "api-ms-win-crt-filesystem-l1-1-0.dll", "_wmkdir", &HookWMkdir, reinterpret_cast<void**>(&g_orig_wmkdir)) ? 1 : 0;
    crt += HookModuleImport(target_module, "api-ms-win-crt-filesystem-l1-1-0.dll", "_wrmdir", &HookWRmdir, reinterpret_cast<void**>(&g_orig_wrmdir)) ? 1 : 0;

    g_installed = (k32 + sh32 + shlw + crt > 0);
    GOT_LOG_INFO("save", "Save redirection hooks installed (KERNEL32=%d, SHELL32=%d, SHLWAPI=%d, CRT=%d) -> subdir '%s'",
                 k32, sh32, shlw, crt, WideToUtf8(g_save_subdir).c_str());
    return g_installed;
}

} // namespace gotcoop
