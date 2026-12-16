#include "Foreground.h"

#ifdef _WIN32
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

void Foreground::bringToFront (void* window)
{
   #ifdef _WIN32
    if (window == nullptr)
        return;

    const auto hwnd = static_cast<HWND> (window);
    const auto foreground = GetForegroundWindow();
    if (foreground == hwnd)
        return;

    // 今前にあるウィンドウのスレッドの入力に、このスレッドを一時的につなぐ。つないでいる間は、前に出すことが許される
    const auto thisThread = GetCurrentThreadId();
    const auto foregroundThread = foreground != nullptr ? GetWindowThreadProcessId (foreground, nullptr) : 0;
    const bool attach = foregroundThread != 0 && foregroundThread != thisThread
                        && AttachThreadInput (thisThread, foregroundThread, TRUE) != FALSE;

    BringWindowToTop (hwnd);
    SetForegroundWindow (hwnd);
    SetFocus (hwnd);

    if (attach)
        AttachThreadInput (thisThread, foregroundThread, FALSE);
   #else
    (void) window;
   #endif
}
