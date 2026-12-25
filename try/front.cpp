// Which ways of bringing a window forward work after a click in another process. Posted messages say which way to try.
#include <windows.h>
#include <string>
static HWND plug[2], mainW;
static void alt() { INPUT t[2]{}; for (auto& k : t) { k.type = INPUT_KEYBOARD; k.ki.wVk = VK_MENU; } t[1].ki.dwFlags = KEYEVENTF_KEYUP; SendInput(2, t, sizeof(INPUT)); }
static void z(HWND h, HWND a, UINT f = 0) { SetWindowPos(h, a, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | f); }
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m >= WM_APP && m < WM_APP + 20) {
        HWND p = plug[w];
        switch (m - WM_APP) {
        case 0: BringWindowToTop(p); break;
        case 1: z(p, HWND_NOTOPMOST, SWP_NOACTIVATE); z(p, HWND_TOPMOST); SetForegroundWindow(p); break;
        case 2: SetForegroundWindow(p); break;
        case 3: alt(); SetForegroundWindow(p); break;
        case 4: { DWORD t = GetWindowThreadProcessId(GetForegroundWindow(), nullptr), me = GetCurrentThreadId(); AttachThreadInput(me, t, TRUE); BringWindowToTop(p); SetForegroundWindow(p); AttachThreadInput(me, t, FALSE); break; }
        case 5: ShowWindow(p, SW_MINIMIZE); ShowWindow(p, SW_RESTORE); break;
        case 6: z(p, HWND_TOPMOST, SWP_NOACTIVATE); break;
        case 7: z(p, HWND_TOP, SWP_NOACTIVATE); break;
        case 8: ShowWindow(p, SW_HIDE); z(p, HWND_TOPMOST, SWP_NOACTIVATE); ShowWindow(p, SW_SHOWNA); break;
        case 9: ShowWindow(p, SW_HIDE); ShowWindow(p, SW_SHOW); break;
        }
        return 0;
    }
    if (m == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(h, m, w, l);
}
int WINAPI wWinMain(HINSTANCE i, HINSTANCE, PWSTR cmd, int) {
    WNDCLASSW c{}; c.lpfnWndProc = proc; c.hInstance = i; c.lpszClassName = L"FrontTry"; c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1); RegisterClassW(&c);
    std::wstring who = cmd;
    auto mk = [&](const wchar_t* t, int x, int y, int w, int h, HWND owner) { return CreateWindowExW(0, L"FrontTry", t, WS_OVERLAPPEDWINDOW, x, y, w, h, owner, nullptr, i, nullptr); };
    if (who == L"other") { ShowWindow(mk(L"OTHER", 0, 0, 1000, 700, nullptr), SW_MAXIMIZE); }
    else {
        mainW = mk(L"MIXER", 0, 0, 1000, 700, nullptr); ShowWindow(mainW, SW_MAXIMIZE);
        for (int k = 0; k < 2; ++k) { plug[k] = mk(k ? L"PLUG1" : L"PLUG0", 150 + 60 * k, 150 + 60 * k, 300, 200, who == L"owned" ? mainW : nullptr); if (who != L"plain") z(plug[k], HWND_TOPMOST, SWP_NOACTIVATE | SWP_NOSENDCHANGING); ShowWindow(plug[k], SW_SHOW); }
    }
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;) { TranslateMessage(&m); DispatchMessageW(&m); }
}
