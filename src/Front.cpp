#include "Front.h"
#if JUCE_WINDOWS
 #include <windows.h>
#endif

void bringForward (juce::Component& c)
{
   #if JUCE_WINDOWS
    // The mixer's screen is drawn by Edge in its own process, so after a click there Windows can refuse to let this one
    // activate a window. Its place in the stack can always be changed: out of the top layer and back in puts it first.
    if (auto* peer = c.getPeer())
    {
        const auto h = (HWND) peer->getNativeHandle();
        ShowWindow (h, IsIconic (h) ? SW_RESTORE : SW_SHOW);
        SetWindowPos (h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos (h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        if (! SetForegroundWindow (h)) FlashWindow (h, TRUE);
        return;
    }
   #endif
    c.toFront (true);
}
