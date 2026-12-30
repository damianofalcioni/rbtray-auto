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
#include "RBTray.h"

static HANDLE _stopEvent;
static HANDLE _thread;
static HWND _trayWindow;
static HWND _pressedWindow;

using SetDpiContextProc = DPI_AWARENESS_CONTEXT (WINAPI *)(DPI_AWARENESS_CONTEXT);
static SetDpiContextProc _setDpiContext;

static HWND HitTestGesture(POINT point) {
    // MSLLHOOKSTRUCT uses physical coordinates. Windows can invoke the hook
    // with the process default DPI context, so switch here, not at install.
    DPI_AWARENESS_CONTEXT previous = NULL;
    if (_setDpiContext) {
        previous = _setDpiContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (!previous) {
            previous = _setDpiContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE);
        }
    }

    HWND hwnd = WindowFromPoint(point);
    // Windows maps WM_NCHITTEST coordinates from the sender's DPI context to
    // the target's. Pass the original physical coordinates, without scaling twice.
    DWORD_PTR hit;
    bool hitTested = hwnd && SendMessageTimeout(hwnd, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y),
                                               SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT,
                                               30, &hit);
    if (previous) {
        _setDpiContext(previous);
    }

    // If the target didn't answer, leave the click alone.
    if (hitTested && (hit == HTMINBUTTON || (hit == HTCAPTION && (GetAsyncKeyState(VK_SHIFT) & 0x8000)))) {
        return hwnd;
    }
    return NULL;
}

static LRESULT CALLBACK LowLevelMouseProc(int code, WPARAM message, LPARAM data) {
    if (code == HC_ACTION) {
        if (message == WM_RBUTTONDOWN) {
            _pressedWindow = HitTestGesture(reinterpret_cast<const MSLLHOOKSTRUCT *>(data)->pt);
            if (_pressedWindow) {
                return 1;
            }
        } else if (message == WM_RBUTTONUP && _pressedWindow) {
            HWND pressed = _pressedWindow;
            _pressedWindow = NULL;
            if (HitTestGesture(reinterpret_cast<const MSLLHOOKSTRUCT *>(data)->pt) == pressed) {
                PostMessage(_trayWindow, WM_ADDTRAY, 0, reinterpret_cast<LPARAM>(pressed));
            }

            // Consume the matching release even if the pointer moved away and
            // cancelled the gesture. The target never received the press.
            return 1;
        }
    }
    return CallNextHookEx(NULL, code, message, data);
}

static DWORD WINAPI MouseHookThread(LPVOID trayWindow) {
    _trayWindow = static_cast<HWND>(trayWindow);
    _pressedWindow = NULL;

    // Resolve dynamically so that older Windows can still start RBTray.
    _setDpiContext = reinterpret_cast<SetDpiContextProc>(
        GetProcAddress(GetModuleHandle(L"user32.dll"), "SetThreadDpiAwarenessContext"));

    HHOOK hook = SetWindowsHookEx(WH_MOUSE_LL, LowLevelMouseProc, GetModuleHandle(NULL), 0);
    if (!hook) {
        PostMessage(_trayWindow, WM_MOUSEHOOKFAILED, 0, 0);
        return 0;
    }

    // Keep blocking tray operations on the main thread out of the hook path.
    while (MsgWaitForMultipleObjectsEx(1, &_stopEvent, INFINITE, QS_ALLINPUT,
                                       MWMO_INPUTAVAILABLE) == WAIT_OBJECT_0 + 1) {
        MSG msg;
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                break;
            }
            DispatchMessage(&msg);
        }
    }
    UnhookWindowsHookEx(hook);
    return 0;
}

bool StartMouseHook(HWND trayWindow) {
    _stopEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (!_stopEvent) {
        return false;
    }
    _thread = CreateThread(NULL, 0, MouseHookThread, trayWindow, 0, NULL);
    if (!_thread) {
        CloseHandle(_stopEvent);
        _stopEvent = NULL;
        return false;
    }
    return true;
}

void StopMouseHook() {
    if (_thread) {
        SetEvent(_stopEvent);
        WaitForSingleObject(_thread, INFINITE);
        CloseHandle(_thread);
        CloseHandle(_stopEvent);
        _thread = NULL;
        _stopEvent = NULL;
    }
}
