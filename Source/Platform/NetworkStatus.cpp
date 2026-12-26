#include "NetworkStatus.h"

#if defined (_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <netlistmgr.h>

bool NetworkStatus::isConnectedToInternet()
{
    // このスレッドで COM を使えるようにする (すでに使えるなら何もしない。最後に同じ回数だけ戻す)
    const auto init = CoInitializeEx (nullptr, COINIT_MULTITHREADED);

    bool online = true;   // 調べられなかったときは「つながっている」とみなす (YouTube を読み込まないままにしないため)
    INetworkListManager* manager = nullptr;
    if (SUCCEEDED (CoCreateInstance (__uuidof (NetworkListManager), nullptr, CLSCTX_ALL,
                                     __uuidof (INetworkListManager), reinterpret_cast<void**> (&manager)))
        && manager != nullptr)
    {
        VARIANT_BOOL connected = VARIANT_TRUE;
        if (SUCCEEDED (manager->get_IsConnectedToInternet (&connected)))
            online = connected == VARIANT_TRUE;
        manager->Release();
    }

    if (SUCCEEDED (init))
        CoUninitialize();
    return online;
}

#else

bool NetworkStatus::isConnectedToInternet() { return true; }

#endif
