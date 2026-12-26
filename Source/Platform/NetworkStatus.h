#pragma once

// インターネットにつながっているか (Windows のみ。ほかの OS では、いつも「つながっている」)。
// Windows が覚えている状態 (タスクバーの「インターネットなし」と同じもの。NLM / NCSI) を読むだけで、通信はしない。
// COM を使うので、メッセージスレッドではなく NetworkMonitor のスレッドから呼ぶ。
// windows.h を読むと JUCE の名前と衝突することがあるので、別のファイル (NetworkStatus.cpp) にしている
namespace NetworkStatus
{
    bool isConnectedToInternet();
}
