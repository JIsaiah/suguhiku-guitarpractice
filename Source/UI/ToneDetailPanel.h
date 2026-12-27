#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Icons.h"
#include "../Audio/AudioEngine.h"
#include "../Model/Session.h"

// 音色の設定 (NAM)。練習画面の上に重ねて表示する (チューナーと同じ)
//   アンプのモデル (.nam)、キャビネットの IR (.wav)、入力の大きさ、ノイズゲート、入力・出力のメーター、
//   読み込みの状態、オーディオデバイスの情報 (ASIO か、遅延、CPU)
// アニメーションは VBlankAttachment で画面の書き換えに合わせる (60 Hz でも 144 Hz でもなめらか)
class ToneDetailPanel final : public juce::Component
{
public:
    ToneDetailPanel (AudioEngine& engine, Session& session);

    std::function<void()> onClose;
    std::function<void()> onToneFilesChanged;    // モデルや IR を選んだ・外した (練習画面が読み込み直す)
    std::function<void()> onOpenAudioSettings;

    void paint (juce::Graphics& g) override;
    void resized() override;

    static constexpr int preferredWidth = 640, preferredHeight = 520;   // ノイズゲートの行の分、470 から高くした。2026-12-27: 余白をデザイン仕様にそろえて +10

private:
    void onFrame (double nowMs);
    void chooseFile (bool isAmp);
    void clearFile (bool isAmp);
    void updateFileLabels();
    bool isPluginTone() const;    // VST プラグインの音色を選んでいるか
    void updateGateEnabled();     // VST のときは、ノイズゲートのスライダーを使えなくする
    juce::String describeStatus() const;
    juce::String describeDevice() const;

    AudioEngine& engine;
    Session& session;
    std::unique_ptr<juce::FileChooser> fileChooser;

    juce::Label ampLabel, ampName, cabinetLabel, cabinetName, inputLabel, gateLabel, statusLabel, deviceLabel;
    juce::TextButton ampChooseButton, ampClearButton, cabinetChooseButton, cabinetClearButton;
    juce::Slider inputSlider, gateSlider;
    juce::TextButton audioSettingsButton;
    BackButton closeButton;   // 題の左の戻る矢印 (アプリ共通)

    // メーター (dB)。表示は、上がるときはすぐ、下がるときはゆっくり (45 dB/秒で下がる)
    float inputLevelDb = -60.0f, outputLevelDb = -60.0f;
    bool inputClipped = false, outputClipped = false;
    float paintedInputDb = 1.0f, paintedOutputDb = 1.0f;   // 最後に描いたときの値 (変わったときだけ描き直す)
    bool paintedClipped = false;
    double clipStartMs = 0.0;   // 音割れが始まった時刻 (1.5 秒間表示)
    juce::Rectangle<int> inputMeterArea, outputMeterArea;
    double lastFrameMs = 0.0;
    double lastLabelsMs = -1.0e9;   // 状態・デバイスの文字を最後に書き直した時刻 (1秒に4回まで)

    std::unique_ptr<juce::VBlankAttachment> vblank;
};
