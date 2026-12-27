#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../Audio/AudioEngine.h"
#include "Icons.h"

// チューナー。セッション画面の上に重ねて表示する
// 見た目は、最近のチューナーアプリでよくある「左右のゲージ」: 中央が合っている位置で、
// 低ければ左、高ければ右に目盛りが点く。音名を大きく出す
// 合っているかは、色だけでなく、目盛りの位置・中央の枠・「OK」の文字でも示す (設計書 v0.7 4.7)
// アニメーションは VBlankAttachment で画面の書き換えに合わせる (60 Hz でも 144 Hz でもなめらか)
class TunerPanel final : public juce::Component
{
public:
    explicit TunerPanel (AudioEngine& engine);
    ~TunerPanel() override;

    std::function<void()> onClose;

    void paint (juce::Graphics& g) override;
    void resized() override;

    static constexpr int preferredWidth = 480, preferredHeight = 256;   // 下の「閉じる」をやめた分だけ低く。2026-12-27: 余白をデザイン仕様にそろえて +6

   #if JUCE_DEBUG
    // 開発用 (DevSnapshots): ギターを鳴らさずに、音が入ったときの表示を確かめる
    void setTestFrequency (double hz);
   #endif

private:
    void onFrame (double timestampSec);
    void analyse();

    static constexpr int analysisSize = 4096;

    AudioEngine& engine;
    std::vector<float> history = std::vector<float> ((size_t) analysisSize, 0.0f);
    std::vector<float> incoming = std::vector<float> ((size_t) analysisSize, 0.0f);
    double frequency = 0.0;
    int silentFrames = 0;
    double lastAnalyseMs = 0.0;   // 前回 analyse() を呼んだ時刻 (経過時間で ~15 Hz に抑える)

    // 表示する位置は、目標の値へ少しずつ近づける (数字がちらつかないように)。経過時間で動かす (144 Hz でも速くならない)
    double targetCents = 0.0, shownCents = 0.0;
    double lastFrameMs = 0.0;
    double paintedFrequency = -1.0, paintedCents = 0.0;   // 最後に描いたときの値 (変わったときだけ描き直す)

    std::unique_ptr<juce::VBlankAttachment> vblank;

    BackButton closeButton;   // 左上の戻る矢印 (作者の指示。Esc でも閉じる: SessionScreen::keyPressed)
};
