#pragma once

// 開発用: オーディオまわりの確認 (Debug ビルドのみ)。音は出さず、デバイスも開かない
//   suguhiku.exe --audio-check <出力フォルダ> [--nam <モデル.nam>] [--ir <IR.wav>]
//
// 1. 使えるオーディオデバイスの種類と名前を一覧にする (ASIO が組み込まれ、ドライバが見えているか)
// 2. NAM のモデルを読み込み、48 kHz・256 サンプルのブロックで 10 秒分を処理して、
//    1ブロックにかかる時間が、間に合う時間 (256 / 48000 = 5.33 ms) に収まるかを測る
// AI はギターの音を聞けないので、「音が出る準備ができているか」を数字で確かめるために使う
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#if JUCE_DEBUG
namespace DevAudioCheck
{
    constexpr const char* commandLineFlag = "--audio-check";

    // 結果を <出力フォルダ>/audio-check.txt に書き、同じ内容を返す
    juce::String run (const juce::String& commandLine);

    // プラグインの画面のウィンドウが開くかを確かめる (画面に数秒だけウィンドウが出る。マウスは操作しない)
    //   suguhiku.exe --plugin-window-test <出力フォルダ> --plugin <プラグイン.vst3>
    // 練習画面と同じ部品 (PluginToneCard と、エンジンの非同期の読み込み) を使う。
    // 結果は <出力フォルダ>/plugin-window.txt。終わったら onFinished を呼ぶ (アプリを終える)
    constexpr const char* pluginWindowTestFlag = "--plugin-window-test";

    // メトロノームのクリックが、いつ鳴るかを数える (エンジンの処理を直接動かす。音は出さない)
    //   suguhiku.exe --metronome-check <出力フォルダ>   → metronome-check.txt
    constexpr const char* metronomeCheckFlag = "--metronome-check";
    juce::String runMetronomeCheck (const juce::String& commandLine);
    std::unique_ptr<juce::Timer> startPluginWindowTest (const juce::String& commandLine, std::function<void()> onFinished);

    // VST の複数プリセット: 同じプラグインを3つのスロットに読み込み、編集画面を開いたまま切り替えても落ちないか
    //   suguhiku.exe --plugin-slots-test <出力フォルダ> --plugin <プラグイン.vst3>   -> plugin-slots.txt
    constexpr const char* pluginSlotsTestFlag = "--plugin-slots-test";
    std::unique_ptr<juce::Timer> startPluginSlotsTest (const juce::String& commandLine, std::function<void()> onFinished);

    // ローカル音源を少しずつ展開する読み込み: 再生できるまでの時間と、鳴る音が全部を展開したものと同じか
    //   suguhiku.exe --source-load-test <出力フォルダ> --source <音源>   -> source-load.txt
    constexpr const char* sourceLoadTestFlag = "--source-load-test";

    // 起動から一覧を出すまでの各段の時間 (セッションは一時フォルダに写して使う。作者のファイルは書き換えない)
    //   suguhiku.exe --startup-timing <出力フォルダ>   -> startup-timing.txt
    constexpr const char* startupTimingFlag = "--startup-timing";
    juce::String runStartupTiming (const juce::String& commandLine);
    std::unique_ptr<juce::Timer> startSourceLoadTest (const juce::String& commandLine, std::function<void()> onFinished);

    // 作者のセッションを全部 (一時フォルダの写しで)、本物の練習画面で開いて、再生・ループ・タブ・保存などを動かしてから閉じる。
    // ギターの入力を入れてオーディオの処理も動かし、NaN・止まった長さを記録する。最後にフリー演奏も (作者のファイルには触れない)
    //   suguhiku.exe --open-all-sessions <出力フォルダ>   -> open-all-sessions.txt
    constexpr const char* openAllSessionsFlag = "--open-all-sessions";
    std::unique_ptr<juce::Timer> startOpenAllSessionsTest (const juce::String& commandLine, std::function<void()> onFinished);
}
#endif
