#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Icons.h"

class AudioEngine;
class AppSettings;

// 録音のボタン (作者の指示 2027-01-02)。練習画面の右上、チューナーの音叉の左に置く。
//  - 押すと、ボタンの所で「3・2・1」と数え (設定の「再生前の待ち時間」の秒数)、0 になったら録音を始める
//  - 録音中はアイコンが赤くなり、ゆっくり濃くなったり薄くなったりする
//  - もう一度押すと録音をやめ、保存の画面 (RecordingSaveDialog: 試聴・トリム・名前・形式・保存先) を出す。数えている間に押すと取りやめ
//  - 右クリックで「メトロノームの音も録音する」の入・切 (アプリを開き直しても残る)
//  - 練習画面を閉じる (一覧に戻る・次の曲へ) と、録音も終わって保存の画面が出る (作者の指示 2027-01-02)。
//    アプリを閉じたときは聞けないので、ミュージックのフォルダーに自動で保存する
// 録音そのものは AudioEngine がする (YouTube・タブ譜の音も、WebView2 から受け取って足す)
class RecordButton final : public IconButton,
                           private juce::Timer
{
public:
    RecordButton (AudioEngine& engine, AppSettings& settings);
    ~RecordButton() override;

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void clicked() override;

    bool isCountingDown() const noexcept { return countdownLeft > 0; }
    std::function<void()> onStopped;   // 録音を止めた (保存の画面を出す前)
    void showStateForSnapshot (int countdown, bool recording, float pulse);   // 開発用 (DevSnapshots)

private:
    void timerCallback() override;
    void startRecordingNow();
    void stopAndSave();
    void showMenu();

    AudioEngine& engine;
    AppSettings& settings;
    int countdownLeft = 0;            // 0 なら数えていない
    juce::uint32 nextTickMs = 0;      // 次に数字を 1 つ減らす時刻
    bool wasRecording = false;
    // 開発用 (DevSnapshots): 決まった見た目で描く
    bool snapshot = false, snapshotRecording = false;
    float snapshotPulse = 1.0f;
};
