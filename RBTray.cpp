// ****************************************************************************
//
// RBTray
// Copyright (C) 1998-2010  Nikolay Redko, J.D. Purcell
// Copyright (C) 2015 Benbuck Nason
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
//
// ****************************************************************************

#include <windows.h>
#include <memory>
#include <string>
#include <vector>
#include "RBTray.h"
#include "resource.h"

#define MAXTRAYITEMS 64

static constexpr UINT WM_WATCHLAUNCH = WM_APP + 1;
static constexpr UINT_PTR LAUNCH_TIMER = 1;
static constexpr DWORD LAUNCH_TIMEOUT_MS = 30000;

struct PendingLaunch {
    DWORD pid;
    HANDLE process;
    ULONGLONG deadline;
};

struct LaunchWindow {
    DWORD pid;
    HWND hwnd;
};

static std::vector<PendingLaunch> _pendingLaunches;
static UINT WM_TASKBAR_CREATED;

static HINSTANCE _hInstance;
static HWINEVENTHOOK _windowEvents;
static HWND _hwndHook;
static HWND _hwndItems[MAXTRAYITEMS];
static HWND _hwndForMenu;

int FindInTray(HWND hwnd) {
    for (int i = 0; i < MAXTRAYITEMS; i++) {
        if (_hwndItems[i] == hwnd) {
            return i;
        }
    }
    return -1;
}

static void CALLBACK WindowEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd,
                                     LONG objectId, LONG childId, DWORD, DWORD) {
    if (hwnd && objectId == OBJID_WINDOW && childId == 0 && FindInTray(hwnd) != -1) {
        PostMessage(_hwndHook, WM_REFRTRAY, event, reinterpret_cast<LPARAM>(hwnd));
    }
}

HICON GetWindowIcon(HWND hwnd) {
    HICON icon;
    if (icon = (HICON)SendMessage(hwnd, WM_GETICON, ICON_SMALL, 0)) {
        return icon;
    }
    if (icon = (HICON)SendMessage(hwnd, WM_GETICON, ICON_BIG, 0)) {
        return icon;
    }
    if (icon = (HICON)GetClassLongPtr(hwnd, GCLP_HICONSM)) {
        return icon;
    }
    if (icon = (HICON)GetClassLongPtr(hwnd, GCLP_HICON)) {
        return icon;
    }
    return LoadIcon(NULL, IDI_WINLOGO);
}

static bool AddToTray(int i) {
    NOTIFYICONDATA nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize           = NOTIFYICONDATA_V2_SIZE;
    nid.hWnd             = _hwndHook;
    nid.uID              = (UINT)i;
    nid.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYCMD;
    nid.hIcon            = GetWindowIcon(_hwndItems[i]);
    GetWindowText(_hwndItems[i], nid.szTip, sizeof(nid.szTip) / sizeof(nid.szTip[0]));
    nid.uVersion         = NOTIFYICON_VERSION;
    if (!Shell_NotifyIcon(NIM_ADD, &nid)) {
        return false;
    }
    if (!Shell_NotifyIcon(NIM_SETVERSION, &nid)) {
        Shell_NotifyIcon(NIM_DELETE, &nid);
        return false;
    }
    return true;
}

static bool AddWindowToTray(HWND hwnd) {
    int i = FindInTray(NULL);
    if (i == -1) {
        return false;
    }
    _hwndItems[i] = hwnd;
    if (!AddToTray(i)) {
        _hwndItems[i] = NULL;
        return false;
    }
    return true;
}

static void MinimizeWindowToTray(HWND hwnd) {
    if (!IsWindow(hwnd)) {
        return;
    }

    // Don't minimize MDI child windows
    if ((UINT)GetWindowLongPtr(hwnd, GWL_EXSTYLE) & WS_EX_MDICHILD) {
        return;
    }

    // If hwnd is a child window, find parent window (e.g. minimize button in
    // Office 2007 (ribbon interface) is in a child window)
    if ((UINT)GetWindowLongPtr(hwnd, GWL_STYLE) & WS_CHILD) {
        hwnd = GetAncestor(hwnd, GA_ROOT);
    }

    // Hide window before AddWindowToTray call because sometimes RefreshWindowInTray
    // can be called from inside ShowWindow before program window is actually hidden
    // and as a result RemoveWindowFromTray is called which immediately removes just
    // added tray icon.
    ShowWindow(hwnd, SW_MINIMIZE);
    ShowWindow(hwnd, SW_HIDE);

    // Add icon to tray if it's not already there
    if (FindInTray(hwnd) == -1) {
        if (!AddWindowToTray(hwnd)) {
          // If there is something wrong with tray icon restore program window.
          ShowWindow(hwnd, SW_RESTORE);
          ShowWindow(hwnd, SW_SHOW);
          SetForegroundWindow(hwnd);
          return;
        }
    }
}

static BOOL CALLBACK FindLaunchedWindow(HWND hwnd, LPARAM data) {
    auto &window = *reinterpret_cast<LaunchWindow *>(data);
    DWORD pid;
    if (!GetWindowThreadProcessId(hwnd, &pid) || pid != window.pid || !IsWindowVisible(hwnd)) {
        return TRUE;
    }

    LONG_PTR style = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    if (!(style & WS_EX_APPWINDOW) && ((style & WS_EX_TOOLWINDOW) || GetWindow(hwnd, GW_OWNER))) {
        return TRUE;
    }

    window.hwnd = hwnd;
    return FALSE;
}

static bool WatchLaunch(DWORD pid) {
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!process) {
        return false;
    }
    if (_pendingLaunches.empty() && !SetTimer(_hwndHook, LAUNCH_TIMER, 100, NULL)) {
        CloseHandle(process);
        return false;
    }

    _pendingLaunches.push_back({pid, process, GetTickCount64() + LAUNCH_TIMEOUT_MS});
    return true;
}

static void CheckPendingLaunches() {
    const ULONGLONG now = GetTickCount64();
    std::vector<LaunchWindow> windows;
    for (auto it = _pendingLaunches.begin(); it != _pendingLaunches.end();) {
        LaunchWindow window = {it->pid, NULL};
        const bool expired = now >= it->deadline ||
                             WaitForSingleObject(it->process, 0) != WAIT_TIMEOUT;
        if (!expired) {
            EnumWindows(FindLaunchedWindow, reinterpret_cast<LPARAM>(&window));
        }
        if (expired || window.hwnd) {
            if (window.hwnd) {
                windows.push_back(window);
            }
            CloseHandle(it->process);
            it = _pendingLaunches.erase(it);
        } else {
            ++it;
        }
    }
    if (_pendingLaunches.empty()) {
        KillTimer(_hwndHook, LAUNCH_TIMER);
    }

    // Tray operations can dispatch sent messages. Finish iterating the queue
    // before calling them, since another launcher can add to it in the meantime.
    for (const auto &window : windows) {
        DWORD pid;
        if (GetWindowThreadProcessId(window.hwnd, &pid) && pid == window.pid) {
            MinimizeWindowToTray(window.hwnd);
        }
    }
}

static bool RemoveFromTray(int i) {
    NOTIFYICONDATA nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = NOTIFYICONDATA_V2_SIZE;
    nid.hWnd   = _hwndHook;
    nid.uID    = (UINT)i;
    if (!Shell_NotifyIcon(NIM_DELETE, &nid)) {
        return false;
    }
    return true;
}

static bool RemoveWindowFromTray(HWND hwnd) {
    int i = FindInTray(hwnd);
    if (i == -1) {
        return false;
    }
    if (!RemoveFromTray(i)) {
        return false;
    }
    _hwndItems[i] = NULL;
    return true;
}

static void RestoreWindowFromTray(HWND hwnd) {
    ShowWindow(hwnd, SW_RESTORE);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    RemoveWindowFromTray(hwnd);
}

static void CloseWindowFromTray(HWND hwnd) {
    // Use PostMessage to avoid blocking if the program brings up a dialog on exit.
    // Also, Explorer windows ignore WM_CLOSE messages from SendMessage.
    PostMessage(hwnd, WM_CLOSE, 0, 0);

    Sleep(50);
    if (IsWindow(hwnd)) {
        Sleep(50);
    }

    if (!IsWindow(hwnd)) {
        // Closed successfully
        RemoveWindowFromTray(hwnd);
    }
}

void RefreshWindowInTray(HWND hwnd) {
    int i = FindInTray(hwnd);
    if (i == -1) {
        return;
    }
    if (!IsWindow(hwnd) || IsWindowVisible(hwnd)) {
        RemoveWindowFromTray(hwnd);
    } else {
        NOTIFYICONDATA nid;
        ZeroMemory(&nid, sizeof(nid));
        nid.cbSize = NOTIFYICONDATA_V2_SIZE;
        nid.hWnd   = _hwndHook;
        nid.uID    = (UINT)i;
        nid.uFlags = NIF_TIP;
        GetWindowText(hwnd, nid.szTip, sizeof(nid.szTip) / sizeof(nid.szTip[0]));
        Shell_NotifyIcon(NIM_MODIFY, &nid);
    }
}

void ExecuteMenu() {
    HMENU hMenu;
    POINT point;

    hMenu = CreatePopupMenu();
    if (!hMenu) {
        MessageBox(NULL, L"Error creating menu.", L"RBTray", MB_OK | MB_ICONERROR);
        return;
    }
    AppendMenu(hMenu, MF_STRING, IDM_ABOUT,   L"About RBTray");
    AppendMenu(hMenu, MF_STRING, IDM_EXIT,    L"Exit RBTray");
    AppendMenu(hMenu, MF_SEPARATOR, 0, NULL); //--------------
    AppendMenu(hMenu, MF_STRING, IDM_CLOSE,   L"Close Window");
    AppendMenu(hMenu, MF_STRING, IDM_RESTORE, L"Restore Window");

    GetCursorPos(&point);
    SetForegroundWindow(_hwndHook);

    TrackPopupMenu(hMenu, TPM_LEFTBUTTON | TPM_RIGHTBUTTON | TPM_RIGHTALIGN | TPM_BOTTOMALIGN, point.x, point.y, 0, _hwndHook, NULL);

    PostMessage(_hwndHook, WM_USER, 0, 0);
    DestroyMenu(hMenu);
}

BOOL CALLBACK AboutDlgProc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam) {
    switch (Msg) {
        case WM_CLOSE:
            PostMessage(hWnd, WM_COMMAND, IDCANCEL, 0);
            break;
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case IDOK:
                    EndDialog(hWnd, TRUE);
                    break;
                case IDCANCEL:
                    EndDialog(hWnd, FALSE);
                    break;
            }
            break;
        default:
            return FALSE;
    }
    return TRUE;
}

LRESULT CALLBACK HookWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case IDM_RESTORE:
                    RestoreWindowFromTray(_hwndForMenu);
                    break;
                case IDM_CLOSE:
                    CloseWindowFromTray(_hwndForMenu);
                    break;
                case IDM_ABOUT:
                    DialogBox(_hInstance, MAKEINTRESOURCE(IDD_ABOUT), _hwndHook, (DLGPROC)AboutDlgProc);
                    break;
                case IDM_EXIT:
                    SendMessage(_hwndHook, WM_DESTROY, 0, 0);
                    break;
            }
            break;
        case WM_ADDTRAY:
            MinimizeWindowToTray((HWND)lParam);
            break;
        case WM_WATCHLAUNCH:
            return WatchLaunch(static_cast<DWORD>(wParam));
        case WM_TIMER:
            if (wParam == LAUNCH_TIMER) {
                CheckPendingLaunches();
            }
            break;
        case WM_REMTRAY:
            RestoreWindowFromTray((HWND)lParam);
            break;
        case WM_REFRTRAY:
            if (wParam == EVENT_OBJECT_DESTROY) {
                RemoveWindowFromTray((HWND)lParam);
            } else {
                RefreshWindowInTray((HWND)lParam);
            }
            break;
        case WM_MOUSEHOOKFAILED:
            MessageBox(hwnd, L"Could not set the mouse hook. Mouse shortcuts are unavailable.",
                       L"RBTray", MB_OK | MB_ICONWARNING);
            break;
        case WM_TRAYCMD:
            switch ((UINT)lParam) {
                case NIN_SELECT:
                    RestoreWindowFromTray(_hwndItems[wParam]);
                    break;
                case WM_CONTEXTMENU:
                    _hwndForMenu = _hwndItems[wParam];
                    ExecuteMenu();
                    break;
                case WM_MOUSEMOVE:
                    RefreshWindowInTray(_hwndItems[wParam]);
                    break;
            }
            break;
        case WM_HOTKEY:
        {
            HWND fgWnd = GetForegroundWindow();
            if (!fgWnd)
                break;

            LONG style = GetWindowLong(fgWnd, GWL_STYLE);
            if (!(style & WS_MINIMIZEBOX)) {
                // skip, no minimize box
                break;
            }

            MinimizeWindowToTray(fgWnd);

            break;
        }
        case WM_DESTROY:
            KillTimer(hwnd, LAUNCH_TIMER);
            for (const auto &launch : _pendingLaunches) {
                CloseHandle(launch.process);
            }
            _pendingLaunches.clear();
            StopMouseHook();
            if (_windowEvents) {
                UnhookWinEvent(_windowEvents);
            }
            for (int i = 0; i < MAXTRAYITEMS; i++) {
                if (_hwndItems[i]) {
                    RestoreWindowFromTray(_hwndItems[i]);
                }
            }
            PostQuitMessage(0);
            break;
        default:
            if (msg == WM_TASKBAR_CREATED) {
                for (int i = 0; i < MAXTRAYITEMS; i++) {
                    if (_hwndItems[i]) {
                        AddToTray(i);
                    }
                }
            }
            break;
    }

    return DefWindowProc(hwnd, msg, wParam, lParam);
}

static bool IsArgumentSeparator(wchar_t c) {
    return c == L' ' || c == L'\t';
}

static const wchar_t *SkipArgumentSeparators(const wchar_t *position) {
    while (IsArgumentSeparator(*position)) {
        ++position;
    }
    return position;
}

// Find the switch in the raw command line so the child receives the untouched
// executable and argument text, including quotes and escapes for its own parser.
static const wchar_t *FindLaunchSwitch(const wchar_t *commandLine, const wchar_t *&childCommand) {
    const wchar_t *position = commandLine;
    if (*position == L'"') {
        do {
            ++position;
        } while (*position && *position != L'"');
        if (*position) {
            ++position;
        }
    } else {
        while (*position && !IsArgumentSeparator(*position)) {
            ++position;
        }
    }

    while (*(position = SkipArgumentSeparators(position))) {
        const wchar_t *start = position;
        bool quoted = false;
        bool escaped = false;
        do {
            if (*position == L'"' && !escaped) {
                quoted = !quoted;
            }
            escaped = *position == L'\\' && !escaped;
            ++position;
        } while (*position && (quoted || !IsArgumentSeparator(*position)));

        if ((position - start == 8 && wcsncmp(start, L"--launch", 8) == 0) ||
            (position - start == 10 && wcsncmp(start, L"\"--launch\"", 10) == 0)) {
            childCommand = SkipArgumentSeparators(position);
            return start;
        }
    }
    return nullptr;
}

static HANDLE StartMinimizedProcess(const wchar_t *childCommand, DWORD &pid) {
    std::wstring command(childCommand);
    STARTUPINFO startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_SHOWMINNOACTIVE;
    PROCESS_INFORMATION process;
    if (!CreateProcess(NULL, &command[0], NULL, NULL, FALSE, 0,
                       NULL, NULL, &startup, &process)) {
        const DWORD error = GetLastError();
        std::wstring message = L"Could not launch the executable (Windows error " +
                               std::to_wstring(error) + L").";
        MessageBox(NULL, message.c_str(), L"RBTray", MB_OK | MB_ICONERROR);
        return NULL;
    }

    CloseHandle(process.hThread);
    pid = process.dwProcessId;
    return process.hProcess;
}

static bool TrackLaunchedProcess(DWORD pid, bool existingInstance) {
    if (existingInstance) {
        DWORD_PTR result = 0;
        return SendMessageTimeout(_hwndHook, WM_WATCHLAUNCH, pid, 0,
                                  SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT,
                                  2000, &result) && result;
    }
    return WatchLaunch(pid);
}

static HWND FindOrCreateHookWindow(HINSTANCE hInstance, bool &existingInstance) {
    // Serialize the lookup and creation even when x86 and x64 are started
    // together, for example by multiple shortcuts in the Startup folder.
    HANDLE mutex = CreateMutexEx(NULL, L"Local\\RBTray.Startup", 0,
                                 SYNCHRONIZE | MUTEX_MODIFY_STATE);
    if (!mutex) {
        return NULL;
    }
    const DWORD wait = WaitForSingleObject(mutex, 5000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        CloseHandle(mutex);
        return NULL;
    }

    HWND window = FindWindow(NAME, NAME);
    existingInstance = window != NULL;
    if (!window) {
        WNDCLASS wc = {};
        wc.lpfnWndProc   = HookWndProc;
        wc.hInstance     = hInstance;
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = NAME;
        if (RegisterClass(&wc)) {
            window = CreateWindow(NAME, NAME, WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL, hInstance, NULL);
        }
    }
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return window;
}

int WINAPI WinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE /*hPrevInstance*/, _In_ LPSTR /*szCmdLine*/, _In_ int /*iCmdShow*/) {
    _hInstance = hInstance;

    const wchar_t *commandLine = GetCommandLineW();
    const wchar_t *childCommand = nullptr;
    const wchar_t *launchSwitch = FindLaunchSwitch(commandLine, childCommand);
    std::wstring options;
    if (launchSwitch) {
        options.assign(commandLine, launchSwitch);
        commandLine = options.c_str();
    }

    int argc;
    LPWSTR *argv = CommandLineToArgvW(commandLine, &argc);
    if (!argv) {
        return 1;
    }
    bool shouldExit = false;
    bool useHook = true;
    for (int a = 1; a < argc; ++a) {
        if (!wcscmp(argv[a], L"--exit")) {
            shouldExit = true;
        }
        if (!wcscmp(argv[a], L"--no-hook")) {
            useHook = false;
        }
    }
    LocalFree(argv);
    if (childCommand && (!*childCommand || shouldExit)) {
        MessageBox(NULL, L"Usage: RBTray.exe [--no-hook] --launch <executable> [arguments]",
                   L"RBTray", MB_OK | MB_ICONERROR);
        return 1;
    }

    DWORD childPid = 0;
    // Keep the process handle alive until the resident opens its own handle.
    std::unique_ptr<void, decltype(&CloseHandle)> childProcess(nullptr, CloseHandle);
    if (childCommand) {
        childProcess.reset(StartMinimizedProcess(childCommand, childPid));
        if (!childProcess) {
            return 1;
        }
    }

    bool existingInstance = false;
    _hwndHook = FindOrCreateHookWindow(hInstance, existingInstance);
    if (!_hwndHook) {
        MessageBox(NULL, childProcess
                   ? L"The program started, but RBTray could not open its tray window."
                   : L"Error opening the RBTray window.", L"RBTray", MB_OK | MB_ICONERROR);
        return 1;
    }

    if (childProcess) {
        const bool watching = TrackLaunchedProcess(childPid, existingInstance);
        childProcess.reset();
        if (!watching) {
            if (!existingInstance) {
                DestroyWindow(_hwndHook);
            }
            MessageBox(NULL, L"The program started, but RBTray could not watch for its window.",
                       L"RBTray", MB_OK | MB_ICONWARNING);
            return 1;
        }
        if (existingInstance) {
            return 0;
        }
    } else if (existingInstance) {
        if (shouldExit) {
            SendMessage(_hwndHook, WM_CLOSE, 0, 0);
        } else {
            MessageBox(NULL, L"RBTray is already running.", L"RBTray", MB_OK | MB_ICONINFORMATION);
        }
        return 0;
    }

    WM_TASKBAR_CREATED = RegisterWindowMessage(L"TaskbarCreated");

    BOOL registeredHotKey = RegisterHotKey(_hwndHook, 0, MOD_ALT | MOD_CONTROL, VK_DOWN);
    if (!registeredHotKey) {
        MessageBox(NULL, L"Couldn't register hotkey", L"RBTray", MB_OK | MB_ICONERROR);
    }

    _windowEvents = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_SHOW, NULL,
                                    WindowEventProc, 0, 0,
                                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    if (useHook && !StartMouseHook(_hwndHook)) {
        PostMessage(_hwndHook, WM_MOUSEHOOKFAILED, 0, 0);
    }

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    if (registeredHotKey) {
        UnregisterHotKey(_hwndHook, 0);
    }

    return (int)msg.wParam;
}
