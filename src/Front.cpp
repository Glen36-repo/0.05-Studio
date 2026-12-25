#include "Front.h"
#if JUCE_WINDOWS
 #include <windows.h>
#endif

void bringForward (juce::Component& c)
{
   #if JUCE_WINDOWS
    // The mixer's screen is drawn by another process (Edge inside our window, or a browser), so after a click there Windows
    // can refuse to let this one put a window in front. Out of the top layer and back in usually does it. If not, a tap
    // of Alt from us counts as the last thing pressed, which is what Windows goes by.
    if (auto* peer = c.getPeer())
    {
        const auto h = (HWND) peer->getNativeHandle();
        ShowWindow (h, IsIconic (h) ? SW_RESTORE : SW_SHOW);
        SetWindowPos (h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos (h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow (h);
        if (GetForegroundWindow() != h)
        {
            INPUT tap[2] {};
            for (auto& k : tap) { k.type = INPUT_KEYBOARD; k.ki.wVk = VK_MENU; }
            tap[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput (2, tap, sizeof (INPUT));
            SetForegroundWindow (h);
            SetWindowPos (h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        }
        return;
    }
   #endif
    c.toFront (true);
}
