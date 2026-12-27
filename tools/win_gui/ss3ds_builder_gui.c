/*
 * Silksong 3DS (ss3ds) — Native Windows GUI RomFS Builder (.exe)
 * License: GNU GPL v3.0
 *
 * Cross-compiles cleanly with MinGW-w64:
 *   x86_64-w64-mingw32-gcc -O2 -mwindows -municode ss3ds_builder_gui.c \
 *       -lcomctl32 -lshell32 -lole32 -o Silksong3DS_RomFS_Builder.exe
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <stdio.h>
#include <wchar.h>

#define ID_EDIT_GAME   101
#define ID_BTN_GAME    102
#define ID_EDIT_OUT    103
#define ID_BTN_OUT     104
#define ID_RAD_HD      105
#define ID_RAD_SD      106
#define ID_BTN_BUILD   107
#define ID_EDIT_LOG    108
#define ID_PROGRESS    109
#define WM_APPEND_LOG  (WM_USER + 1)
#define WM_BUILD_DONE  (WM_USER + 2)

static HWND g_hwnd, g_edGame, g_edOut, g_radHD, g_radSD, g_btnBuild, g_edLog, g_prog;
static volatile BOOL g_running = FALSE;

static void log_post(const wchar_t *msg) {
    size_t len = wcslen(msg) + 1;
    wchar_t *cp = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, len * sizeof(wchar_t));
    if (cp) {
        memcpy(cp, msg, len * sizeof(wchar_t));
        PostMessageW(g_hwnd, WM_APPEND_LOG, 0, (LPARAM)cp);
    }
}

static BOOL browse_folder(HWND owner, wchar_t *outPath, const wchar_t *title) {
    BROWSEINFOW bi = {0};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return FALSE;
    BOOL ok = SHGetPathFromIDListW(pidl, outPath);
    CoTaskMemFree(pidl);
    return ok;
}

typedef struct {
    wchar_t gameDir[MAX_PATH];
    wchar_t outDir[MAX_PATH];
    BOOL isHD;
} BuildArgs;

static DWORD WINAPI build_thread(LPVOID param) {
    BuildArgs *a = (BuildArgs *)param;
    wchar_t exePath[MAX_PATH], scriptPath[MAX_PATH], cmd[2048];
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    wchar_t *slash = wcsrchr(exePath, L'\\');
    if (slash) *slash = 0;

    // Look for tools\ss_build_romfs.py beside the exe or in parent folder
    swprintf(scriptPath, MAX_PATH, L"%ls\\tools\\ss_build_romfs.py", exePath);
    if (GetFileAttributesW(scriptPath) == INVALID_FILE_ATTRIBUTES) {
        swprintf(scriptPath, MAX_PATH, L"%ls\\ss_build_romfs.py", exePath);
    }

    log_post(L"==> Starting Silksong 3DS RomFS Builder...\r\n");
    swprintf(cmd, 2048,
             L"py -3 \"%ls\" --game-dir \"%ls\" --mode %ls --out-dir \"%ls\"",
             scriptPath, a->gameDir, a->isHD ? L"hd" : L"sd", a->outDir);

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE hRead = NULL, hWrite = NULL;
    CreatePipe(&hRead, &hWrite, &sa, 0);
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si = {0};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError  = hWrite;

    PROCESS_INFORMATION pi = {0};
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, exePath, &si, &pi);
    if (!ok) {
        // Fallback to `python` if `py` launcher is unavailable
        swprintf(cmd, 2048,
                 L"python \"%ls\" --game-dir \"%ls\" --mode %ls --out-dir \"%ls\"",
                 scriptPath, a->gameDir, a->isHD ? L"hd" : L"sd", a->outDir);
        ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, exePath, &si, &pi);
    }
    CloseHandle(hWrite);

    DWORD exitCode = 1;
    if (!ok) {
        log_post(L"[ERROR] Python 3 not found. Install Python 3.10+ and run: pip install -r tools\\requirements.txt\r\n");
    } else {
        char buf[512];
        DWORD nread = 0;
        while (ReadFile(hRead, buf, sizeof(buf) - 1, &nread, NULL) && nread > 0) {
            buf[nread] = 0;
            wchar_t wbuf[1024];
            MultiByteToWideChar(CP_UTF8, 0, buf, -1, wbuf, 1024);
            log_post(wbuf);
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(hRead);
    HeapFree(GetProcessHeap(), 0, a);
    PostMessageW(g_hwnd, WM_BUILD_DONE, (WPARAM)exitCode, 0);
    return 0;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        HFONT hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        CreateWindowW(L"STATIC", L"PC Hollow Knight: Silksong Folder:", WS_CHILD | WS_VISIBLE,
                      16, 16, 360, 20, hwnd, NULL, NULL, NULL);
        g_edGame = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT",
                                   L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Hollow Knight Silksong",
                                   WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                   16, 38, 430, 24, hwnd, (HMENU)ID_EDIT_GAME, NULL, NULL);
        CreateWindowW(L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE,
                      454, 38, 86, 24, hwnd, (HMENU)ID_BTN_GAME, NULL, NULL);

        CreateWindowW(L"STATIC", L"Output Folder (or 3DS SD Card \\3ds\\ss3ds):", WS_CHILD | WS_VISIBLE,
                      16, 72, 360, 20, hwnd, NULL, NULL, NULL);
        g_edOut = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L".\\output",
                                  WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                  16, 94, 430, 24, hwnd, (HMENU)ID_EDIT_OUT, NULL, NULL);
        CreateWindowW(L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE,
                      454, 94, 86, 24, hwnd, (HMENU)ID_BTN_OUT, NULL, NULL);

        g_radHD = CreateWindowW(L"BUTTON", L"New 3DS / Citra HD (ss3ds_hd.romfs, 2x HD)",
                                WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | WS_GROUP,
                                16, 130, 270, 22, hwnd, (HMENU)ID_RAD_HD, NULL, NULL);
        g_radSD = CreateWindowW(L"BUTTON", L"Old 3DS / 2DS SD (ss3ds.romfs, 64MB-safe)",
                                WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                                292, 130, 255, 22, hwnd, (HMENU)ID_RAD_SD, NULL, NULL);
        SendMessageW(g_radHD, BM_SETCHECK, BST_CHECKED, 0);

        g_btnBuild = CreateWindowW(L"BUTTON", L"Build 3DS RomFS",
                                   WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                   16, 162, 524, 32, hwnd, (HMENU)ID_BTN_BUILD, NULL, NULL);

        g_prog = CreateWindowExW(0, PROGRESS_CLASSW, NULL, WS_CHILD | WS_VISIBLE | PBS_MARQUEE,
                                 16, 202, 524, 14, hwnd, (HMENU)ID_PROGRESS, NULL, NULL);

        g_edLog = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT",
                                  L"Silksong 3DS RomFS Builder (GPLv3)\r\n"
                                  L"Select your legally owned PC Hollow Knight: Silksong folder and click 'Build 3DS RomFS'.\r\n",
                                  WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL,
                                  16, 224, 524, 172, hwnd, (HMENU)ID_EDIT_LOG, NULL, NULL);

        HWND child = GetWindow(hwnd, GW_CHILD);
        while (child) {
            SendMessageW(child, WM_SETFONT, (WPARAM)hFont, TRUE);
            child = GetWindow(child, GW_HWNDNEXT);
        }
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_BTN_GAME: {
            wchar_t p[MAX_PATH] = {0};
            if (browse_folder(hwnd, p, L"Select Hollow Knight Silksong Install Folder"))
                SetWindowTextW(g_edGame, p);
            return 0;
        }
        case ID_BTN_OUT: {
            wchar_t p[MAX_PATH] = {0};
            if (browse_folder(hwnd, p, L"Select Output Folder"))
                SetWindowTextW(g_edOut, p);
            return 0;
        }
        case ID_BTN_BUILD:
            if (!g_running) {
                BuildArgs *a = (BuildArgs *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(BuildArgs));
                GetWindowTextW(g_edGame, a->gameDir, MAX_PATH);
                GetWindowTextW(g_edOut, a->outDir, MAX_PATH);
                a->isHD = (SendMessageW(g_radHD, BM_GETCHECK, 0, 0) == BST_CHECKED);
                g_running = TRUE;
                EnableWindow(g_btnBuild, FALSE);
                SendMessageW(g_prog, PBM_SETMARQUEE, TRUE, 30);
                CreateThread(NULL, 0, build_thread, a, 0, NULL);
            }
            return 0;
        }
        break;
    case WM_APPEND_LOG: {
        wchar_t *s = (wchar_t *)lp;
        int len = GetWindowTextLengthW(g_edLog);
        SendMessageW(g_edLog, EM_SETSEL, (WPARAM)len, (LPARAM)len);
        SendMessageW(g_edLog, EM_REPLACESEL, FALSE, (LPARAM)s);
        HeapFree(GetProcessHeap(), 0, s);
        return 0;
    }
    case WM_BUILD_DONE:
        g_running = FALSE;
        EnableWindow(g_btnBuild, TRUE);
        SendMessageW(g_prog, PBM_SETMARQUEE, FALSE, 0);
        if (wp == 0) {
            MessageBoxW(hwnd, L"RomFS built successfully!\nCopy it to SD:/3ds/ss3ds/ on your 3DS.",
                        L"Silksong 3DS Builder", MB_OK | MB_ICONINFORMATION);
        } else {
            MessageBoxW(hwnd, L"Build failed. Check the log box for details.",
                        L"Silksong 3DS Builder", MB_OK | MB_ICONERROR);
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR lpCmd, int nShow) {
    (void)hPrev; (void)lpCmd;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_PROGRESS_CLASS };
    InitCommonControlsEx(&icc);

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"Silksong3DSBuilderWnd";
    RegisterClassW(&wc);

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Silksong 3DS — RomFS Builder (GPLv3)",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             CW_USEDEFAULT, CW_USEDEFAULT, 572, 448,
                             NULL, NULL, hInst, NULL);
    ShowWindow(g_hwnd, nShow);
    UpdateWindow(g_hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}
