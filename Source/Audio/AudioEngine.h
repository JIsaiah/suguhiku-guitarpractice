#pragma once

#include <atomic>
#include <memory>
#include <optional>
#include <vector>
#include <juce_audio_utils/juce_audio_utils.h>
#include "../Model/TonePresets.h"
#include "NamTone.h"
#include "NoiseGate.h"
#include "PluginTone.h"
#include "../Platform/ProcessAudioCapture.h"
#include "../Model/TempoMap.h"

// 音声処理の中心 (設計書 5.1)
//
// スレッドの規約 (設計書 5.3):
//  - audioDeviceIOCallbackWithContext() の中では、メモリ確保・ロック・ファイル操作をしない
//  - UI スレッドとのやり取りは、アトミック変数とロックフリー FIFO (チューナー) だけで行う
//  - ファイルの読み込みは loaderPool のワーカースレッドで行い、完成したバッファをポインタの差し替えで渡す
//    (ローカル音源は sourcePool で少しずつ展開し、再生の位置の部分ができた時点で渡す。残りは展開しながら再生する)
//  - 不要になったバッファは、オーディオスレッドが使い終わったことを確認してから UI スレッドで解放する
class AudioEngine final : private juce::AudioIODeviceCallback,
                          private juce::Timer
{
public:
    AudioEngine();
    ~AudioEngine() override;

    //==== デバイス (メッセージスレッドから呼ぶ) ====
    void initialise (const juce::XmlElement* savedDeviceState);
    std::unique_ptr<juce::XmlElement> createDeviceState() const;
    juce::AudioDeviceManager& getDeviceManager() noexcept { return deviceManager; }
    double getDeviceSampleRate() const noexcept { return deviceSampleRate.load(); }

    //==== ローカル音源 (メッセージスレッドから呼ぶ) ====
    using LoadCallback = std::function<void (bool succeeded, const juce::String& error)>;
    // startSeconds: 最初に再生する位置。ここから先に展開し、その部分ができたら onDone を呼ぶ (全部の展開を待たない)
    void loadSourceAsync (const juce::File& file, double startSeconds, LoadCallback onDone);
    void clearSource();
    bool hasSource() const noexcept { return ownedSource != nullptr; }
    double getSourceLengthSeconds() const noexcept;

    //==== 再生操作 ====
    void setPlaying (bool shouldPlay) noexcept { playing.store (shouldPlay); }
    bool isPlaying() const noexcept { return playing.load(); }
    void seekSeconds (double seconds) noexcept;
    double getPositionSeconds() const noexcept { return positionSeconds.load(); }

    // 仮実装: 再生レートを変えるため音程も変わる。Signalsmith Stretch に置き換える予定
    void setSpeed (double ratio) noexcept { speed.store (juce::jlimit (0.25, 2.0, ratio)); }
    void setLoop (double startSeconds, double endSeconds, bool enabled) noexcept;

    //==== メトロノーム ====
    void setMetronomeEnabled (bool enabled) noexcept;

    // メトロノームだけを鳴らす (音源を再生していないときに、自前の時計で鳴らす)。
    // 基本は音源に同期する。音源や YouTube を再生している間は、そちらの時計が優先される
    void setMetronomeSolo (bool solo) noexcept;
    bool isMetronomeSolo() const noexcept { return metronomeSolo.load(); }
    void setBpm (double bpm) noexcept { metronomeBpm.store (juce::jlimit (20.0, 400.0, bpm)); }
    // 1小節の拍の数 (1拍目を強く鳴らす)。手で決めた拍子 (例: 8/9 → 8)。ふつうは 4
    void setMetronomeBeatsPerBar (int beats) noexcept { metronomeBeatsPerBar.store (juce::jlimit (1, 64, beats)); }
    // タブ譜のテンポの変化 (メッセージスレッドから)。メトロノームの拍を、これに合わせて数える (空なら BPM で一定)
    void setTempoMap (const TempoMap& map);
    void setSyncOffsetSeconds (double seconds) noexcept { syncOffsetSeconds.store (seconds); }

    // メトロノームが拍を数えている時計 (秒。拍の位置のずらしを引いたもの)。ビジュアライザー用。
    // 音源・YouTube・「単体で鳴らす」のどれかが動いているときだけ running が true
    struct BeatClock
    {
        double seconds = 0.0;
        bool running = false;
    };
    BeatClock getBeatClock() const noexcept { return { beatClockSeconds.load(), beatClockRunning.load() }; }

    // 確認用: メトロノームのクリックを鳴らした回数 (起動してから)。動作ログに書いて、鳴っていたかを確かめる
    int getClickCount() const noexcept { return clickCount.load(); }
    bool isMetronomeEnabled() const noexcept { return metronomeEnabled.load(); }
    double getSyncOffsetSeconds() const noexcept { return syncOffsetSeconds.load(); }
    double getBpm() const noexcept { return metronomeBpm.load(); }

    //==== 外部の時計 (YouTube。設計書 5.2) ====
    // YouTube の再生位置が届くたびに、メッセージスレッドから呼ぶ。
    // 再生中はメトロノームがこの時計に合わせる。オーディオスレッドは届いた値の間を自分で進め、
    // 小さなずれは少しずつ寄せる (いきなり飛ばすと、拍が二重に鳴ったり抜けたりするため)
    void setExternalClock (double positionSeconds, double rate, bool isPlaying) noexcept;
    void clearExternalClock() noexcept { externalActive.store (false); }

    //==== ミキサー (3系統) と音色 ====
    void setSourceGain (float gain) noexcept    { sourceGain.store (gain); }
    void setGuitarGain (float gain) noexcept    { guitarGain.store (gain); }
    // ギターの音を出すか。練習画面が開いている間だけ true にする (一覧や新規作成の画面では鳴らさない)
    void setGuitarMonitoring (bool on) noexcept { guitarMonitoring.store (on); }
    // ギターの総音量 (設定画面)。ミキサーの「ギター」に掛ける
    void setGuitarMasterGain (float gain) noexcept { guitarMasterGain.store (gain); }
    void setMetronomeGain (float gain) noexcept { metronomeGain.store (gain); }
    void setTone (ToneType type) noexcept       { tone.store ((int) type); }

    //==== NAM の音色 (メッセージスレッドから呼ぶ) ====
    // アンプのモデル (.nam) とキャビネットの IR (.wav) を、ワーカースレッドで読み込んでから差し替える。
    // どちらかが空でもよい。両方空なら、NAM の音色を外す
    void loadNamToneAsync (const juce::File& ampModel, const juce::File& cabinetIr, LoadCallback onDone);

    // 「歪み」の音色: アプリに同梱した NAM のモデルと IR (作者の指示)。「NAM」のボタンの音色とは別に持つので、
    // 歪みと NAM を切り替えても読み込み直さない。同じファイルを読み込み済み (読み込み中) なら何もしない
    void loadDriveToneAsync (const juce::File& ampModel, const juce::File& cabinetIr, LoadCallback onDone);

    struct NamToneInfo
    {
        bool loading = false;
        bool active = false;              // 読み込めていて、今のデバイスのサンプルレートで動いている
        juce::String error;
        juce::File ampFile, cabinetFile;
        double modelSampleRate = 0.0;     // モデルを作ったときのサンプルレート (分からなければ 0)
    };
    NamToneInfo getNamToneInfo() const;

    //==== VST3 プラグインの音色 (TONE3000 など。メッセージスレッドから呼ぶ) ====
    // プラグインを非同期で作り、準備ができたら差し替える。vst3File が空なら外す。
    // 差し替える前に onAboutToReplace が呼ばれる: 画面は、そこで今のプラグインの編集画面を消すこと
    // (編集画面はプラグインより先に消す必要がある)
    //
    // 作るのは1つずつ (VST3 はメッセージスレッドで作るので、作っている間は画面が止まる)。
    // 同じ .vst3 を、消している最中には作らない (消え終わってから作る)。ほかのプラグインは待たずに作る。
    // Archetype Misha Mansoor X は、2つ目を作ったり、2つ目の画面を開いたりすると、1つ目が残っている間は落ちる
    // (クラッシュダンプと --plugin-window-test で確認。PluginLocator::isSingleInstance)。これは1つだけ作って使い回す。
    // 同じスロットに同じファイルなら、作り直さずに状態だけ戻す (セットリストで同じプラグインの曲が続くとき)。
    // スロットから外したプラグインは、少しのあいだ予備 (sparePlugins) に取っておき、ほかのスロットで同じ .vst3 が
    // 要れば使い回す (セッションを切り替えて、同じプラグインがプリセットの別の番号に移るときなど)
    //
    // 複数のプリセット (作者の指示: 1・2・3 に別々のプラグイン): プラグインの入れ物 (スロット) を3つ持ち、
    // 全部を読み込んでおいて、鳴らすものを切り替える (setActivePluginSlot)。切り替えは、プラグインを作り直さないので速く、
    // 前の音から次の音へ短く (約 10ms) つなぐので、音が途切れない。鳴らすのは今のスロットだけ (つなぐ間だけ2つ)
    static constexpr int numPluginSlots = 3;
    void loadPluginToneAsync (int slot, const juce::File& vst3File, const juce::MemoryBlock& state, LoadCallback onDone);
    void loadPluginToneAsync (const juce::File& vst3File, const juce::MemoryBlock& state, LoadCallback onDone)
    {
        loadPluginToneAsync (getActivePluginSlot(), vst3File, state, std::move (onDone));
    }
    void clearPluginTone (int slot);
    // 新しいプラグインを作るのを待たせる (作者の指示: 練習画面が出てから作る)。VST3 はメッセージスレッドで作るので、
    // 作っている間 (Archetype で 4 秒ほど) は画面が止まり、練習画面も「読み込み中…」も進まなくなるため。
    // 待たせている間も、予備の使い回し・同じスロットの状態の入れ直しは行う (すぐ済むので)。false にすると作り始める
    void holdPluginCreation (bool shouldHold);
    void clearPluginTone() { clearPluginTone (getActivePluginSlot()); }
    // 鳴らすスロットを変える。編集画面は今のスロットのものだけなので、前後に onPluginToneAboutToReplace・onPluginToneChanged を呼ぶ
    void setActivePluginSlot (int slot);
    int getActivePluginSlot() const noexcept { return activePluginSlot.load(); }
    PluginTone* getPluginTone (int slot) const noexcept;
    PluginTone* getPluginTone() const noexcept { return getPluginTone (getActivePluginSlot()); }   // 編集画面を作るため
    bool isPluginToneLoading (int slot) const noexcept;
    bool isPluginToneLoading() const noexcept  { return isPluginToneLoading (getActivePluginSlot()); }
   #if JUCE_DEBUG
    // 開発用 (--metronome-check・--open-all-sessions): オーディオデバイスを開かずに、オーディオの処理を1ブロック分だけ動かす。
    // guitarInput を渡すと、ギターの入力として音色 (NAM・VST) にも通す
    void renderBlockForTest (float* const* outputs, int numOutputs, int numSamples, double sampleRate,
                             const float* guitarInput = nullptr)
    {
        deviceSampleRate.store (sampleRate);
        const float* const inputs[] { guitarInput };
        audioDeviceIOCallbackWithContext (inputs, guitarInput != nullptr ? 1 : 0, outputs, numOutputs, numSamples, {});
    }
   #endif
    int getNumSparePlugins() const noexcept { return (int) sparePlugins.size(); }   // 確認用: 使い回せるように取ってあるプラグイン
    int getNumRetired() const noexcept { return (int) retired.size(); }   // 確認用: まだ消していない古いもの (音源・NAM・プラグイン)
    std::function<void()> onPluginToneAboutToReplace;
    std::function<void()> onPluginToneChanged;   // 差し替えた後 (画面は編集画面を作り直す)

    // ギターの入力の大きさ (dB)。NAM のモデルは、入る音の大きさで歪み方が変わる
    void setInputGainDb (float db) noexcept { inputGain.store (juce::Decibels::decibelsToGain (db)); }
    // ノイズゲートのしきい値 (dB)。NoiseGate::offDb (-90) 以下ならオフ。音色の前にかける
    void setNoiseGateDb (float db) noexcept { noiseGateDb.store (db); }

    // メーター用: 前回読んでから今までの、ギターの入力と出力の最大値 (0〜1)。読むと 0 に戻る
    float takeInputPeak() noexcept  { return inputPeak.exchange (0.0f); }
    float takeOutputPeak() noexcept { return guitarPeak.exchange (0.0f); }

    //==== デバイスの情報 (表示用) ====
    struct DeviceInfo
    {
        juce::String typeName, deviceName;
        double sampleRate = 0.0;
        int bufferSize = 0;
        double reportedLatencyMs = 0.0;   // 入力 + 出力の遅延 (ドライバが報告する値。設計書 1.4)
        double cpuUsage = 0.0;            // 0〜1
        bool hasInput = false;
    };
    DeviceInfo getDeviceInfo() const;

    //==== 録音 (作者の指示 2027-01-02。メッセージスレッドから呼ぶ) ====
    // スピーカーに出している音 (ギター・音色・音源・メトロノーム) を、そのまま wavFile に書く (24 bit のステレオ)。
    // 書くのは別のスレッド (recorderThread)。オーディオスレッドは、書く係のたまり場 (FIFO) に渡すだけ。
    // YouTube・タブ譜の音は WebView2 が直接鳴らしていて、このエンジンを通らない。そこで WebView2 のプロセスの音を
    // Windows から横取りして (ProcessAudioCapture)、録音にだけ足す (スピーカーには WebView2 が出しているので足さない)
    bool startRecording (const juce::File& wavFile, juce::String& error);
    // 録音に YouTube などの音を入れられているか (受け取りを始められなかったときは false。理由は webAudioError)
    bool isRecordingWebAudio() const noexcept { return ! webCaptures.empty(); }
    juce::String getWebAudioError() const { return webAudioError; }
    void stopRecording();   // 書き終えてファイルを閉じる
    bool isRecording() const noexcept { return recordingActive.load(); }
    // メトロノームの音も録音に入れるか (録音中に変えてもよい)。スピーカーからはどちらでも鳴る
    void setRecordMetronome (bool include) noexcept { recordMetronome.store (include); }
    double getRecordedSeconds() const noexcept;

    //==== 録音の試聴 (録音の保存の画面。メッセージスレッドから呼ぶ) ====
    // 録った音をスピーカーに出す (録音には入らない)。buffer が nullptr なら外す。
    // 再生は range の間だけで、終わりに来たら止まる (トリムの終わり)
    void setPreviewAudio (std::shared_ptr<const juce::AudioBuffer<float>> buffer, double sampleRate);
    void setPreviewPlaying (bool shouldPlay) noexcept { previewPlaying.store (shouldPlay); }
    bool isPreviewPlaying() const noexcept { return previewPlaying.load(); }
    void seekPreview (double seconds) noexcept { pendingPreviewSeek.store (juce::jmax (0.0, seconds)); previewPositionSeconds.store (juce::jmax (0.0, seconds)); }
    double getPreviewPosition() const noexcept { return previewPositionSeconds.load(); }
    void setPreviewRange (double startSeconds, double endSeconds) noexcept { previewStart.store (startSeconds); previewEnd.store (endSeconds); }

    //==== チューナー ====
    void setTunerActive (bool active) noexcept { tunerActive.store (active); }
    int readTunerInput (float* destination, int maxSamples) noexcept;  // UI スレッドから呼ぶ

private:
    struct LoadedAudio;

    // 差し替えて使わなくなったもの (音源・音色)。オーディオスレッドが使い終わってから解放する
    struct RetiredSource
    {
        std::shared_ptr<void> object;
        juce::uint64 callbackCountAtRetire;
        juce::uint32 keepUntilMs = 0;   // この時刻 (Time::getMillisecondCounter) までは消さない
        bool isPlugin = false;
        juce::File pluginFile;          // プラグインなら、その .vst3 (同じプラグインを作るときは、消え終わるのを待つ)
    };

    // AudioIODeviceCallback
    void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                           float* const* outputs, int numOutputs, int numSamples,
                                           const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
    void audioDeviceStopped() override {}

    // Timer: 使い終わったバッファの解放
    void timerCallback() override;

    void decodeSource (std::shared_ptr<LoadedAudio> loaded, juce::File file, double startSeconds, int generation, LoadCallback onDone);
    void installSource (std::shared_ptr<LoadedAudio> newSource);
    // NAM の音色の入れ物。「NAM」のボタン用 (userNam) と、「歪み」用 (driveNam) の2つ
    struct NamSlot
    {
        std::shared_ptr<NamTone> owned;            // メッセージスレッドだけが触る
        std::atomic<NamTone*> current { nullptr };  // オーディオスレッドが読む
        juce::File ampFile, cabinetFile;            // 選ばれているファイル (デバイスの設定が変わったら、読み込み直す)
        int generation = 0;
        bool loading = false;
        juce::String error;
    };
    void loadNamSlotAsync (NamSlot& slot, const juce::File& ampModel, const juce::File& cabinetIr, LoadCallback onDone);
    void installNamTone (NamSlot& slot, std::shared_ptr<NamTone> newTone);
    NamToneInfo getNamSlotInfo (const NamSlot& slot) const;
    void reloadNamSlotIfDeviceChanged (NamSlot& slot);
    bool processNam (const NamSlot& slot, float* buffer, int numSamples) noexcept;   // 鳴らせたら true
    void installPluginTone (int slot, std::shared_ptr<PluginTone> newTone);
    void startPendingPluginLoad();    // 待っている読み込みを (1つずつ) 始める。予備にあれば使い回し、無ければ作る
    void schedulePendingPluginLoad (int delayMs = 0);   // startPendingPluginLoad を後で呼ぶ (続けて頼まれた分をまとめてから)
    bool isRetiringPlugin (const juce::File& vst3File) const;   // 同じプラグインを、まだ消している最中か
    void expireSparePlugins (bool all);   // 予備のプラグインのうち、時間が過ぎたもの (all なら全部) を消す側に回す
    void updatePluginPreparation();   // デバイスの設定が変わったら、プラグインを準備し直す
    void processPlugins (float* buffer, int numSamples) noexcept;   // 今のスロットのプラグイン (切り替えの直後は前のものとつなぐ)
    void processGuitar (const float* input, int numSamples, int toneType) noexcept;
    void pushTunerInput (const float* data, int numSamples) noexcept;
    void triggerClick (bool accent, double sampleRate) noexcept;
    float renderClick() noexcept;

    juce::AudioDeviceManager deviceManager;
    juce::AudioFormatManager formatManager;

    // メッセージスレッドだけが触る
    std::shared_ptr<LoadedAudio> ownedSource;
    std::shared_ptr<LoadedAudio> pendingSource;   // 展開を始めたが、まだ渡していないもの (次の読み込みが来たら止める)
    std::vector<RetiredSource> retired;
    int loadGeneration = 0;

    NamSlot userNam, driveNam;

    juce::AudioPluginFormatManager pluginFormats;   // VST3 (メッセージスレッドだけが使う)

    // プラグインの入れ物 (スロット)。owned はメッセージスレッドだけ、current はオーディオスレッドが読む
    struct PluginSlot
    {
        std::shared_ptr<PluginTone> owned;
        std::atomic<PluginTone*> current { nullptr };
        int generation = 0;
        bool loading = false;
        // 準備し直し: オーディオスレッドから外した時点のコールバックの回数。-1 なら準備し直していない
        juce::int64 detachedAtCallback = -1;
    };
    std::array<PluginSlot, numPluginSlots> pluginSlots;
    std::atomic<int> activePluginSlot { 0 };

    // 古いプラグインが消えるのを待っている読み込み (1つずつ作る。プラグインを消している最中に作らないため)
    struct PendingPluginLoad
    {
        int slot = 0;
        juce::File file;
        juce::MemoryBlock state;
        LoadCallback onDone;
        int generation = 0;
    };
    std::vector<PendingPluginLoad> pendingPluginLoads;
    bool pluginCreating = false;   // 今、1つ作っている
    bool pluginLoadScheduled = false;   // startPendingPluginLoad を呼ぶ予定がある (二重に予約しない)
    bool pluginCreationHeld = false;    // holdPluginCreation: 新しく作るのを待たせている

    // 予備のプラグイン: スロットから外したプラグインを、すぐには消さずに少しのあいだ取っておく。
    // 同じ .vst3 がどこかのスロットで要るときは、作り直さず (DLL の読み込み・初期化なしで) 状態だけ入れて使い回す。
    // セッションやセットリストの曲を切り替えて、同じプラグインがプリセットの別の番号に移るときなどに速い。
    // オーディオスレッドからは外してあるが、外した直後はまだ使っている途中かもしれないので、
    // コールバックが2回進んでから使う (retired と同じ考え方)
    struct SparePlugin
    {
        std::shared_ptr<PluginTone> tone;
        juce::uint64 callbackCountAtDetach = 0;
        juce::uint32 expiresAtMs = 0;   // この時刻を過ぎたら消す側 (retired) に回す
    };
    std::vector<SparePlugin> sparePlugins;
    static constexpr juce::uint32 sparePluginKeepMs = 5000;

    // オーディオスレッドだけが使う: 切り替えのつなぎ (前のスロットの音を、だんだん小さくする)
    int audioPluginSlot = 0, fadeFromSlot = -1, fadeSamplesLeft = 0;
    static constexpr int pluginFadeSamples = 480;   // 48kHz で 10ms
    std::vector<float> pluginFadeBuffer = std::vector<float> ((size_t) 16384, 0.0f);

    // スレッド間で共有する値
    std::atomic<LoadedAudio*> currentSource { nullptr };
    std::atomic<int> deviceBufferSize { 512 };
    std::atomic<float> inputGain { 1.0f };
    std::atomic<float> noiseGateDb { NoiseGate::offDb };
    NoiseGate noiseGate;   // オーディオスレッドだけが使う
    std::atomic<float> inputPeak { 0.0f }, guitarPeak { 0.0f };
    std::atomic<juce::uint64> callbackCount { 0 };
    std::atomic<double> deviceSampleRate { 48000.0 };
    std::atomic<bool> playing { false };
    std::atomic<double> pendingSeekSeconds { -1.0 };
    std::atomic<double> positionSeconds { 0.0 };
    std::atomic<double> speed { 1.0 };
    std::atomic<double> loopStartSeconds { 0.0 }, loopEndSeconds { 0.0 };
    std::atomic<bool> loopEnabled { false };
    std::atomic<bool> metronomeEnabled { false }, metronomeResetRequested { false }, metronomeSolo { false };
    std::atomic<double> metronomeBpm { 120.0 };
    std::atomic<int> metronomeBeatsPerBar { 4 };
    std::shared_ptr<TempoMap> ownedTempoMap;                     // メッセージスレッドだけが触る
    std::atomic<const TempoMap*> currentTempoMap { nullptr };    // オーディオスレッドが読む
    std::atomic<double> syncOffsetSeconds { 0.0 };
    std::atomic<double> beatClockSeconds { 0.0 };   // オーディオスレッドが1ブロックごとに書く
    std::atomic<bool> beatClockRunning { false };
    std::atomic<int> clickCount { 0 };   // オーディオスレッドが増やすだけ (確認用)
    std::atomic<float> sourceGain { 1.0f }, guitarGain { 1.0f }, metronomeGain { 0.8f };
    std::atomic<int> tone { (int) ToneType::clean };
    std::atomic<bool> tunerActive { false };
    std::atomic<bool> guitarMonitoring { false };
    std::atomic<float> guitarMasterGain { 1.0f };
    std::atomic<bool> externalActive { false }, externalPlaying { false };
    std::atomic<double> externalPosition { 0.0 }, externalRate { 1.0 };
    std::atomic<juce::uint32> externalSerial { 0 };

    // チューナー用のロックフリー FIFO (オーディオスレッド → UI スレッド)
    static constexpr int tunerFifoSize = 16384;
    juce::AbstractFifo tunerFifo { tunerFifoSize };
    std::vector<float> tunerBuffer = std::vector<float> ((size_t) tunerFifoSize);

    // ギターの音を、まとめて (ブロックごとに) 処理するための場所。NAM はブロック単位で処理するため
    static constexpr int maxGuitarBlock = 16384;
    std::vector<float> guitarBuffer = std::vector<float> ((size_t) maxGuitarBlock, 0.0f);

    // 録音。recorder はメッセージスレッドが作って消す。オーディオスレッドは activeRecorder を
    // recorderLock を「取れたら」使う (取れなければそのブロックは書かない。待たない)
    juce::TimeSliceThread recorderThread { "Recorder" };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> recorder;
    juce::SpinLock recorderLock;
    juce::AudioFormatWriter::ThreadedWriter* activeRecorder = nullptr;
    std::vector<std::unique_ptr<ProcessAudioCapture>> webCaptures;   // メッセージスレッドが作って消す
    static constexpr int maxWebCaptures = 4;
    std::array<ProcessAudioCapture*, maxWebCaptures> activeWebCaptures {};   // recorderLock で守る
    int numActiveWebCaptures = 0;
    juce::String webAudioError;
    std::atomic<bool> recordingActive { false }, recordMetronome { true };
    std::atomic<juce::int64> recordedSamples { 0 };
    std::atomic<double> recordingSampleRate { 48000.0 };
    std::vector<float> recordLeft = std::vector<float> ((size_t) maxGuitarBlock, 0.0f);
    std::vector<float> recordRight = std::vector<float> ((size_t) maxGuitarBlock, 0.0f);

    // 録音の試聴。previewOwned はメッセージスレッドだけ、activePreview は previewLock で守る (オーディオスレッドは取れたら使う)
    std::shared_ptr<const juce::AudioBuffer<float>> previewOwned;
    const juce::AudioBuffer<float>* activePreview = nullptr;
    double activePreviewRate = 48000.0;
    juce::SpinLock previewLock;
    std::atomic<bool> previewPlaying { false };
    std::atomic<double> pendingPreviewSeek { -1.0 }, previewPositionSeconds { 0.0 };
    std::atomic<double> previewStart { 0.0 }, previewEnd { 0.0 };
    double previewReadPosition = 0.0;   // オーディオスレッドだけ (サンプル)

    // オーディオスレッドだけが触る
    double readPosition = 0.0;  // 音源のサンプル位置
    double externalClockSeconds = 0.0;  // 外部の時計 (YouTube) を、届いた値の間で進めたもの
    juce::uint32 lastExternalSerial = 0;
    juce::int64 lastBeat = -1;
    double soloClockSeconds = 0.0;  // メトロノームだけを鳴らすときの時計
    int clickSamplesRemaining = 0;
    double clickPhase = 0.0, clickPhaseDelta = 0.0;
    float clickEnvelope = 0.0f, clickDecay = 0.0f;

    juce::ThreadPool loaderPool { 1 };
    // ローカル音源の展開は別のスレッドで (NAM の読み込みの後ろに並ばないように)。2つ: 前の曲の展開が終わる前に、次の曲を始められる
    juce::ThreadPool sourcePool { 2 };

    JUCE_DECLARE_WEAK_REFERENCEABLE (AudioEngine)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};
