#pragma once

#include <juce_events/juce_events.h>
#include <atomic>
#include "NetworkStatus.h"

// インターネットにつながっているかを、5 秒ごとに調べる (作者の指示 2026-12-26: オフラインモード)。
// 調べるのは裏のスレッド。Windows が覚えている状態を読むだけなので、通信もせず、ほとんど時間がかからない (1 ms 未満)。
// 変わったら sendChangeMessage で知らせる (受け取る側 (ChangeListener) は、メッセージスレッドで呼ばれる)。
// アプリに 1 つだけ (MainComponent が持つ)。ほかの画面からは NetworkMonitor::getInstance() で使う
class NetworkMonitor final : public juce::ChangeBroadcaster, private juce::Thread
{
public:
    static constexpr int intervalMs = 5000;

    NetworkMonitor() : juce::Thread ("NetworkMonitor")
    {
        instance = this;
        startThread (juce::Thread::Priority::low);
    }

    ~NetworkMonitor() override
    {
        stopThread (2000);
        if (instance == this)
            instance = nullptr;
    }

    static NetworkMonitor* getInstance() { return instance; }

    // つながっているか。モニターが無いとき (開発用の画面の書き出しなど) は「つながっている」
    static bool isOnline()
    {
        if (forcedOffline.load())
            return false;
        return instance == nullptr || instance->online.load();
    }

    // 開発用: つながっていないことにする (画面の書き出しで、オフラインの見た目を確かめる)
    static void setForcedOffline (bool offline) { forcedOffline = offline; }

private:
    void run() override
    {
        while (! threadShouldExit())
        {
            const auto now = NetworkStatus::isConnectedToInternet();
            if (now != online.exchange (now))
                sendChangeMessage();
            wait (intervalMs);
        }
    }

    std::atomic<bool> online { true };   // 最初は「つながっている」とみなし、すぐ調べる (起動を待たせない)
    static inline NetworkMonitor* instance = nullptr;
    static inline std::atomic<bool> forcedOffline { false };
};
