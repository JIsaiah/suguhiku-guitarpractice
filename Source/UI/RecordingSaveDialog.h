#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "AppDialog.h"

class AudioEngine;
class AppSettings;

// 録音を止めたときに出す、保存の画面 (作者の指示 2027-01-02)。アプリのウィンドウに重ねる (AppOverlay)。
//  - 波形と再生バー: ▶ で試聴。バーを押す・ドラッグすると、その位置から音が出る (止めていても、ドラッグの間は鳴る)
//  - 波形の左右の端のつまみで、始まり・終わりを切る (トリム)。試聴も書き出しも、その間だけ
//  - ファイル名 (変えられる)・形式 (.wav / .mp3)・保存先 (初めは「ダウンロード」。「変更…」で選ぶ)
//  - 「保存」で書き出す。「破棄」(Esc) は確かめてから消す
// 練習画面を閉じても、ウィンドウに重ねているので残る。アプリを閉じて消えるときは、ミュージックに wav で残す
class RecordingSaveDialog final : public AppOverlay,
                                  private juce::Timer
{
public:
    // recordedFile: 録音した一時ファイル (wav)。保存・破棄したら消す
    static void show (AudioEngine& engine, AppSettings& settings, const juce::File& recordedFile);

    RecordingSaveDialog (AudioEngine& engine, AppSettings& settings, const juce::File& recordedFile);
    ~RecordingSaveDialog() override;

    void paint (juce::Graphics& g) override;
    bool keyPressed (const juce::KeyPress& key) override;

    // 開発用 (DevSnapshots): 試聴の位置とトリムを決めて描く
    void setStateForSnapshot (double position, double trimStart, double trimEnd);

private:
    class Waveform;

    juce::Rectangle<int> getBox() const override;
    void layoutBox (juce::Rectangle<int> box) override;
    void timerCallback() override;

    void togglePreview();
    void setTrim (double start, double end);
    void updateTexts();
    void updateFormat (const juce::String& format);
    void chooseFolder();
    void save (bool overwrite);
    void confirmDiscard();
    void finish();
    juce::File targetFile() const;

    AudioEngine& engine;
    AppSettings& settings;
    juce::File recorded;
    std::shared_ptr<juce::AudioBuffer<float>> audio;
    double sampleRate = 48000.0, lengthSeconds = 0.0;
    double trimStart = 0.0, trimEnd = 0.0;
    bool finished = false;
    bool scrubWasPlaying = false;
    juce::String format = "wav";
    juce::File folder;

    std::unique_ptr<Waveform> waveform;
    IconButton playButton;
    juce::Label timeLabel, trimLabel;
    juce::Label nameLabel, formatLabel, folderHeading, folderLabel, extensionLabel, errorLabel;
    juce::TextEditor nameEditor;
    juce::TextButton wavButton { ".wav" }, mp3Button { ".mp3" }, folderButton, saveButton, discardButton;
    std::unique_ptr<juce::FileChooser> folderChooser;

    static constexpr int boxWidth = 600, waveformHeight = 112;
};
