#include "Front.h"
#if JUCE_WINDOWS
 #include <windows.h>
#endif

void bringForward (juce::Component& c)
{
   #if JUCE_WINDOWS
    // The mixer's screen is drawn by another process (Edge inside our window, or a browser), so after a click there Windows
    // won't let this one raise an ordinary window. Making it top-most is always allowed, and puts it first of those too.
    // (Ten ways tried on Windows, 25/12/2026.) Don't take it out of top-most first: our own window then ended up in front.
    auto raise = [] (juce::Component& w)
    {
        if (auto* peer = w.getPeer())
        {
            const auto h = (HWND) peer->getNativeHandle();
            if (IsIconic (h)) ShowWindow (h, SW_RESTORE);
            SetWindowPos (h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOSENDCHANGING | SWP_SHOWWINDOW);
        }
    };
    raise (c);
    if (auto* peer = c.getPeer()) SetForegroundWindow ((HWND) peer->getNativeHandle());      // so typing goes to it, if Windows agrees
    raise (c);
    juce::Timer::callAfterDelay (150, [safe = juce::Component::SafePointer<juce::Component> (&c), raise] { if (safe != nullptr && safe->isVisible()) raise (*safe); });
   #endif
   #if ! JUCE_WINDOWS
    c.toFront (true);
   #endif
}
