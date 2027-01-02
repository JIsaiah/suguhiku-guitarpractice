#include "AudioEngine.h"
#include "PluginLocator.h"
#include "SourceLimits.h"
#include "../AppLog.h"
#include "../Text.h"
#include "../TimingLog.h"

struct AudioEngine::LoadedAudio
{
    juce::AudioBuffer<float> buffer;
    double sampleRate = 44100.0;

    // 少しずつ展開する (作者の依頼: 曲を押してから再生できるまでを短く)。
    // 全部を展開すると mp3 の 4〜6 分の曲で 2〜3 秒 (Debug) かかるが、頭の 3 秒なら 20〜30 ms で済む。
    // 頭から順に展開し、どこまでできたか (decodedSamples) を進めていく。オーディオスレッドは、できたところだけを読み、
    // まだのところに来たら、位置を進めずに待つ。展開は再生の 100 倍以上速いので、頭から再生すれば追いつかれない。
    // 順番を飛ばして先のところを展開しないのは、JUCE の mp3 の読み込みで途中へ移ると、1フレーム (1152 サンプル) ずれた
    // 音になるため (--source-load-test で確かめた)。順に読めば、全部を一度に展開したものと1サンプルも違わない。
    // バッファの大きさは最初に決めるので、展開の途中でメモリの場所は変わらない
    static constexpr int chunkSamples = 1 << 16;   // 1回に展開する長さ (約 1.5 秒)
    std::atomic<int> decodedSamples { 0 };         // 頭からここまで展開した
    std::atomic<bool> cancelled { false };         // もう要らない (展開をやめる)

    bool isReadyAt (int sampleIndex) const noexcept
    {
        return sampleIndex < decodedSamples.load (std::memory_order_acquire);
    }
};

namespace
{
    // 簡易な音色 (ファイルなしで使える)。tanh で大きい値をなめらかに押さえ込む。
    // 「クリーン」は、前の「歪み」の式 (作者の指示: 前のクリーン (そのまま出す) は音が小さすぎ、
    // 前の歪みが、ちょうどよい音量のクリーンの音になっていた)。「歪み」は同梱の NAM で鳴らす (processGuitar)
    float applySimpleTone (float sample, int toneType) noexcept
    {
        switch ((ToneType) toneType)
        {
            case ToneType::clean:  return std::tanh (sample * 20.0f) * 0.4f;
            case ToneType::crunch: return std::tanh (sample * 4.0f) * 0.6f;
            case ToneType::drive:
            case ToneType::nam:
            case ToneType::plugin: break;
        }
        return sample;
    }

    // NAM のモデルに渡す最大のブロックの大きさ。デバイスのバッファより大きければ、分けずに1回で処理できる
    int namBlockSizeFor (int deviceBufferSize)
    {
        return juce::jmax (2048, deviceBufferSize);
    }
}

AudioEngine::AudioEngine()
{
    formatManager.registerBasicFormats();
    juce::addDefaultFormatsToManager (pluginFormats);   // VST3 (JUCE_PLUGINHOST_VST3=1)
    startTimerHz (10);
}

AudioEngine::~AudioEngine()
{
    stopTimer();
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
    stopRecording();   // 録音中に閉じたら、そこまでを書いて閉じる
    recorderThread.stopThread (2000);
    loaderPool.removeAllJobs (true, 5000);
    for (auto* source : { ownedSource.get(), pendingSource.get() })
        if (source != nullptr)
            source->cancelled.store (true);   // 展開の途中なら、次のかたまりでやめる
    sourcePool.removeAllJobs (true, 5000);

    // オーディオが止まったあとで、プラグインを確実にここ (メッセージスレッド) で消す
    for (auto& slot : pluginSlots)
    {
        slot.current.store (nullptr);
        slot.owned.reset();
    }
    sparePlugins.clear();
    retired.clear();
}

//==============================================================================
void AudioEngine::initialise (const juce::XmlElement* savedDeviceState)
{
    // 入力 1 チャンネル (ギター)、出力 2 チャンネル。ASIO も選べる (JUCE_ASIO=1、設計書 #13)
    const auto error = deviceManager.initialise (1, 2, savedDeviceState, true);
    juce::ignoreUnused (error);   // 開けなくても起動は続ける (設定画面で選び直せる)
    DBG ("Audio device: " << (error.isEmpty() ? juce::String ("ok") : error));

    deviceManager.addAudioCallback (this);
}

AudioEngine::DeviceInfo AudioEngine::getDeviceInfo() const
{
    DeviceInfo info;
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
        return info;

    info.typeName = device->getTypeName();
    info.deviceName = device->getName();
    info.sampleRate = device->getCurrentSampleRate();
    info.bufferSize = device->getCurrentBufferSizeSamples();
    info.hasInput = device->getActiveInputChannels().countNumberOfSetBits() > 0;
    info.cpuUsage = deviceManager.getCpuUsage();

    if (info.sampleRate > 0.0)
        info.reportedLatencyMs = (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples())
                                 * 1000.0 / info.sampleRate;
    return info;
}

//==============================================================================
// NAM の音色
void AudioEngine::loadNamToneAsync (const juce::File& ampModel, const juce::File& cabinetIr, LoadCallback onDone)
{
    loadNamSlotAsync (userNam, ampModel, cabinetIr, std::move (onDone));
}

void AudioEngine::loadDriveToneAsync (const juce::File& ampModel, const juce::File& cabinetIr, LoadCallback onDone)
{
    // 同じファイルを読み込み済み・読み込み中なら、そのまま使う (練習画面を開くたびに読み込み直さない)
    if (driveNam.ampFile == ampModel && driveNam.cabinetFile == cabinetIr && (driveNam.owned != nullptr || driveNam.loading))
    {
        if (onDone != nullptr)
            onDone (true, {});
        return;
    }

    loadNamSlotAsync (driveNam, ampModel, cabinetIr, std::move (onDone));
}

void AudioEngine::loadNamSlotAsync (NamSlot& slot, const juce::File& ampModel, const juce::File& cabinetIr, LoadCallback onDone)
{
    slot.ampFile = ampModel;
    slot.cabinetFile = cabinetIr;
    slot.error = {};

    const auto generation = ++slot.generation;

    if (ampModel == juce::File() && cabinetIr == juce::File())
    {
        slot.loading = false;
        installNamTone (slot, nullptr);
        if (onDone != nullptr)
            onDone (true, {});
        return;
    }

    slot.loading = true;

    // 今のデバイスの設定で準備する (違うサンプルレートで準備したモデルは、オーディオスレッドで使わない)
    const auto sampleRate = deviceSampleRate.load();
    const auto blockSize = namBlockSizeFor (deviceBufferSize.load());
    juce::WeakReference<AudioEngine> weakThis (this);
    auto* slotPtr = &slot;   // AudioEngine のメンバー。使う前に weakThis で、エンジンがまだあるか確かめる

    loaderPool.addJob ([weakThis, slotPtr, ampModel, cabinetIr, sampleRate, blockSize, generation, onDone]
    {
        auto result = NamTone::load (ampModel, cabinetIr, sampleRate, blockSize);

        juce::MessageManager::callAsync ([weakThis, slotPtr, result, generation, onDone]
        {
            auto* self = weakThis.get();
            if (self == nullptr || generation != slotPtr->generation)
                return;   // 破棄済み、または後から別のファイルが選ばれた

            slotPtr->loading = false;
            slotPtr->error = result.error;

            if (result.tone != nullptr)
                self->installNamTone (*slotPtr, result.tone);

            if (onDone != nullptr)
                onDone (result.tone != nullptr, result.error);
        });
    });
}

//==============================================================================
// VST3 プラグインの音色
void AudioEngine::loadPluginToneAsync (int slotIndex, const juce::File& vst3File, const juce::MemoryBlock& state, LoadCallback onDone)
{
    if (! juce::isPositiveAndBelow (slotIndex, numPluginSlots))
        return;

    auto& slot = pluginSlots[(size_t) slotIndex];
    const auto generation = ++slot.generation;

    // 前にこのスロットに頼まれて待っていたものは、やめる
    pendingPluginLoads.erase (std::remove_if (pendingPluginLoads.begin(), pendingPluginLoads.end(),
                                              [slotIndex] (const PendingPluginLoad& p) { return p.slot == slotIndex; }),
                              pendingPluginLoads.end());

    if (vst3File == juce::File())
    {
        slot.loading = false;
        installPluginTone (slotIndex, nullptr);
        if (onDone != nullptr)
            onDone (true, {});
        return;
    }

    // 同じプラグインが読み込まれていれば、作り直さない。戻す状態があれば、状態だけ戻す
    if (slot.owned != nullptr && slot.owned->getFile() == vst3File)
    {
        slot.loading = false;
        if (state.getSize() > 0)
            slot.owned->getInstance().setStateInformation (state.getData(), (int) state.getSize());
        if (slotIndex == getActivePluginSlot() && onPluginToneChanged != nullptr)
            onPluginToneChanged();
        if (onDone != nullptr)
            onDone (true, {});
        return;
    }

    // 同時に2つ作ると落ちるプラグイン (PluginLocator::isSingleInstance) が、ほかのスロットにあれば、先にそちらを外す。
    // 外したものが消え終わってから作るので、2つ同時にあることは無い
    if (PluginLocator::isSingleInstance (vst3File))
    {
        for (int other = 0; other < numPluginSlots; ++other)
        {
            if (other == slotIndex)
                continue;
            auto& o = pluginSlots[(size_t) other];
            if (o.owned != nullptr && o.owned->getFile() == vst3File)
            {
                ++o.generation;
                installPluginTone (other, nullptr);
            }
            pendingPluginLoads.erase (std::remove_if (pendingPluginLoads.begin(), pendingPluginLoads.end(),
                                                      [other, &vst3File] (const PendingPluginLoad& p) { return p.slot == other && p.file == vst3File; }),
                                      pendingPluginLoads.end());
        }
    }

    // このスロットの今のプラグインを外し (今のスロットなら編集画面も消してもらう。外したものは予備に回る)、
    // 次のメッセージで読み込みを始める。セッションを開くときは、続けて全部のスロットが頼まれるので、
    // 全部のスロットの古いプラグインが予備に回ってから、どれを使い回せるか決められる
    slot.loading = true;
    installPluginTone (slotIndex, nullptr);
    pendingPluginLoads.push_back ({ slotIndex, vst3File, state, std::move (onDone), generation });
    schedulePendingPluginLoad();
}

void AudioEngine::holdPluginCreation (bool shouldHold)
{
    if (pluginCreationHeld == shouldHold)
        return;

    pluginCreationHeld = shouldHold;
    if (! shouldHold)
        schedulePendingPluginLoad();   // 待っていたものを作り始める
}

void AudioEngine::schedulePendingPluginLoad (int delayMs)
{
    if (pluginLoadScheduled)
        return;

    pluginLoadScheduled = true;
    juce::Timer::callAfterDelay (delayMs, [weakThis = juce::WeakReference<AudioEngine> (this)]
    {
        if (auto* self = weakThis.get())
        {
            self->pluginLoadScheduled = false;
            self->startPendingPluginLoad();
        }
    });
}

PluginTone* AudioEngine::getPluginTone (int slot) const noexcept
{
    return juce::isPositiveAndBelow (slot, numPluginSlots) ? pluginSlots[(size_t) slot].owned.get() : nullptr;
}

bool AudioEngine::isPluginToneLoading (int slot) const noexcept
{
    return juce::isPositiveAndBelow (slot, numPluginSlots) && pluginSlots[(size_t) slot].loading;
}

void AudioEngine::setActivePluginSlot (int slot)
{
    slot = juce::jlimit (0, numPluginSlots - 1, slot);
    if (slot == getActivePluginSlot())
        return;

    // 編集画面は今のスロットのプラグインのもの。先に消してもらい、切り替えてから新しいものを作ってもらう
    if (onPluginToneAboutToReplace != nullptr)
        onPluginToneAboutToReplace();
    activePluginSlot.store (slot);   // オーディオスレッドが、次のブロックから短くつないで切り替える
    if (onPluginToneChanged != nullptr)
        onPluginToneChanged();
}

bool AudioEngine::isRetiringPlugin (const juce::File& vst3File) const
{
    return std::any_of (retired.begin(), retired.end(),
                        [&vst3File] (const RetiredSource& r) { return r.isPlugin && r.pluginFile == vst3File; });
}

void AudioEngine::expireSparePlugins (bool all)
{
    const auto nowMs = juce::Time::getMillisecondCounter();
    for (auto it = sparePlugins.begin(); it != sparePlugins.end();)
    {
        if (all || (int) (nowMs - it->expiresAtMs) >= 0)
        {
            // 消す側に回す (オーディオスレッドが使い終わっていれば、次のタイマーで消える)
            const auto file = it->tone->getFile();
            retired.push_back ({ std::move (it->tone), it->callbackCountAtDetach, 0, true, file });
            it = sparePlugins.erase (it);
        }
        else
        {
            ++it;
        }
    }
}

void AudioEngine::startPendingPluginLoad()
{
    // 1つずつ作る (作っている間は、終わってから次へ)
    while (! pendingPluginLoads.empty() && ! pluginCreating)
    {
        const auto file = pendingPluginLoads.front().file;
        const auto nextSlot = pendingPluginLoads.front().slot;

        // 同時に2つ作ると落ちるプラグイン: ほかのスロットにあれば外す。外したものは予備に回り、すぐ下で使い回す
        // (作る直前に確かめる。頼まれたときには、まだできあがっていないことがあるため)
        if (PluginLocator::isSingleInstance (file))
            for (int other = 0; other < numPluginSlots; ++other)
                if (auto& o = pluginSlots[(size_t) other]; other != nextSlot && o.owned != nullptr && o.owned->getFile() == file)
                    installPluginTone (other, nullptr);

        // 1. 同じプラグインの予備があれば、作らずに使い回す (状態を入れるだけ)
        const auto spare = std::find_if (sparePlugins.begin(), sparePlugins.end(),
                                         [&file] (const SparePlugin& s) { return s.tone->getFile() == file; });
        if (spare != sparePlugins.end())
        {
            // 外した直後は、オーディオスレッドがまだ使っている途中かもしれない。コールバックが2回進むのを少し待つ
            auto* device = deviceManager.getCurrentAudioDevice();
            const bool deviceRunning = device != nullptr && device->isPlaying();
            if (deviceRunning && callbackCount.load() <= spare->callbackCountAtDetach + 1)
            {
                schedulePendingPluginLoad (5);
                return;
            }

            auto reused = std::move (spare->tone);
            sparePlugins.erase (spare);
            auto load = std::move (pendingPluginLoads.front());
            pendingPluginLoads.erase (pendingPluginLoads.begin());

            const auto scanStart = TimingLog::now();
            if (load.state.getSize() > 0)
                reused->getInstance().setStateInformation (load.state.getData(), (int) load.state.getSize());
            TimingLog::mark ("VST: 予備を使い回す (状態を入れる)"_jp, scanStart);
            AppLog::write ("プラグインを使い回す: "_jp + load.file.getFileName() + " (スロット "_jp + juce::String (load.slot + 1) + ")");

            pluginSlots[(size_t) load.slot].loading = false;
            installPluginTone (load.slot, reused);   // サンプルレートなどが違えば、updatePluginPreparation が準備し直す
            if (load.onDone != nullptr)
                load.onDone (true, {});
            continue;
        }

        // 2. 同じプラグインをまだ消している最中なら、消え終わってから作る (timerCallback で、また呼ぶ)。
        //    同じ DLL を、消している途中で作り直さないため。ほかのプラグインは待たずに作る
        if (isRetiringPlugin (file))
            return;

        // 3. 新しく作る。待たせているとき (練習画面が出る前) は、まだ作らない (holdPluginCreation (false) で、また呼ばれる)
        if (pluginCreationHeld)
            return;

        auto load = std::move (pendingPluginLoads.front());
        pendingPluginLoads.erase (pendingPluginLoads.begin());

        const auto slotIndex = load.slot;
        const auto generation = load.generation;
        auto onDone = std::move (load.onDone);
        juce::WeakReference<AudioEngine> weakThis (this);
        AppLog::write ("プラグインを読み込む: "_jp + load.file.getFileName() + " (スロット "_jp + juce::String (slotIndex + 1) + ")");
        pluginCreating = true;

        PluginTone::createAsync (pluginFormats, load.file, load.state,
                                 deviceSampleRate.load(), deviceBufferSize.load(),
                                 [weakThis, slotIndex, generation, onDone] (std::shared_ptr<PluginTone> tone, const juce::String& error)
        {
            auto* self = weakThis.get();
            if (self == nullptr)
                return;

            self->pluginCreating = false;
            auto& slot = self->pluginSlots[(size_t) slotIndex];
            if (generation != slot.generation)
            {
                // 後から別のプラグインが選ばれた。できたものは予備にしておく (ほかのスロットで使い回せるかもしれない)。
                // まだオーディオスレッドに渡していないので、すぐに使ってよい
                if (tone != nullptr)
                    self->sparePlugins.push_back ({ tone, 0, juce::Time::getMillisecondCounter() + sparePluginKeepMs });
                self->schedulePendingPluginLoad();
                return;
            }

            AppLog::write (tone != nullptr ? "プラグインを読み込んだ"_jp : "プラグインを読み込めなかった: "_jp + error);
            slot.loading = false;

            if (tone != nullptr)
                self->installPluginTone (slotIndex, tone);

            if (onDone != nullptr)
                onDone (tone != nullptr, error);

            self->startPendingPluginLoad();   // 待っている次のスロット
        });
        return;
    }
}

void AudioEngine::setTempoMap (const TempoMap& map)
{
    // 古いものは、オーディオスレッドが使い終わってから解放する (音源・音色と同じ)
    if (ownedTempoMap != nullptr)
        retired.push_back ({ ownedTempoMap, callbackCount.load() });

    ownedTempoMap = map.isConstant() ? nullptr : std::make_shared<TempoMap> (map);
    currentTempoMap.store (ownedTempoMap.get());
}

void AudioEngine::clearPluginTone (int slot)
{
    loadPluginToneAsync (slot, {}, {}, nullptr);
}

void AudioEngine::installPluginTone (int slotIndex, std::shared_ptr<PluginTone> newTone)
{
    auto& slot = pluginSlots[(size_t) slotIndex];
    const bool isActive = slotIndex == getActivePluginSlot();

    // 今のスロットなら、プラグインの編集画面を、画面に消してもらう (プラグインより先に消す必要がある)
    if (isActive && slot.owned != nullptr && onPluginToneAboutToReplace != nullptr)
        onPluginToneAboutToReplace();

    // 古いものは、すぐには消さずに予備にしておく (sparePluginKeepMs のあいだ)。同じプラグインがほかのスロットで要れば、
    // 作り直さずに使い回す。要らなければ、時間が過ぎてから消す側 (retired) に回す。
    // (前は 1 秒待って消していた: 編集画面を消したあとに、プラグイン自身の後片付けのメッセージが届くことがあるため。
    //  予備は 5 秒残すので、それより長く待ってから消すことになる)
    if (slot.owned != nullptr)
        sparePlugins.push_back ({ slot.owned, callbackCount.load(), juce::Time::getMillisecondCounter() + sparePluginKeepMs });

    slot.owned = std::move (newTone);
    slot.detachedAtCallback = -1;
    slot.current.store (slot.owned.get());

    if (isActive && onPluginToneChanged != nullptr)
        onPluginToneChanged();
}

void AudioEngine::updatePluginPreparation()
{
    auto* device = deviceManager.getCurrentAudioDevice();
    const bool deviceRunning = device != nullptr && device->isPlaying();
    const auto sampleRate = deviceSampleRate.load();
    const auto blockSize = deviceBufferSize.load();

    for (auto& slot : pluginSlots)
    {
        if (slot.owned == nullptr)
            continue;

        if (slot.detachedAtCallback < 0)
        {
            // デバイスのサンプルレートやバッファが変わったら、準備し直す。
            // プラグインの準備 (prepareToPlay) は、オーディオスレッドが使っている間にはできないので、まず外す
            const bool changed = ! juce::approximatelyEqual (slot.owned->getSampleRate(), sampleRate)
                              || slot.owned->getBlockSize() < blockSize;
            if (! changed)
                continue;

            slot.current.store (nullptr);
            slot.detachedAtCallback = (juce::int64) callbackCount.load();
            if (deviceRunning)
                continue;   // 次のタイマーで、オーディオスレッドが使い終わったのを確かめてから準備する
        }

        // 外してからコールバックが2回進めば (またはデバイスが止まっていれば)、もう使われていない
        if (deviceRunning && (juce::int64) callbackCount.load() <= slot.detachedAtCallback + 1)
            continue;

        slot.owned->prepare (sampleRate, blockSize);
        slot.detachedAtCallback = -1;
        slot.current.store (slot.owned.get());
    }
}

void AudioEngine::installNamTone (NamSlot& slot, std::shared_ptr<NamTone> newTone)
{
    // 音源と同じく、古いものはオーディオスレッドが使い終わってから解放する
    if (slot.owned != nullptr)
        retired.push_back ({ slot.owned, callbackCount.load() });

    slot.owned = std::move (newTone);
    slot.current.store (slot.owned.get());
}

AudioEngine::NamToneInfo AudioEngine::getNamToneInfo() const   { return getNamSlotInfo (userNam); }

AudioEngine::NamToneInfo AudioEngine::getNamSlotInfo (const NamSlot& slot) const
{
    NamToneInfo info;
    info.loading = slot.loading;
    info.error = slot.error;
    info.ampFile = slot.ampFile;
    info.cabinetFile = slot.cabinetFile;

    if (slot.owned != nullptr)
    {
        info.modelSampleRate = slot.owned->getModelSampleRate();
        info.active = juce::approximatelyEqual (slot.owned->getSampleRate(), deviceSampleRate.load());
    }
    return info;
}

std::unique_ptr<juce::XmlElement> AudioEngine::createDeviceState() const
{
    return deviceManager.createStateXml();
}

//==============================================================================
void AudioEngine::loadSourceAsync (const juce::File& file, double startSeconds, LoadCallback onDone)
{
    const auto generation = ++loadGeneration;

    // 前に頼んで、まだ渡していないものは、展開をやめる
    if (pendingSource != nullptr)
        pendingSource->cancelled.store (true);

    auto loaded = std::make_shared<LoadedAudio>();
    pendingSource = loaded;

    sourcePool.addJob ([this, loaded, file, startSeconds, generation, onDone]
    {
        decodeSource (loaded, file, startSeconds, generation, onDone);
    });
}

// sourcePool のスレッドで動く。頭から順に展開し、再生を始める位置まで展開したら、メッセージスレッドに渡して onDone を呼ぶ。
// 残りは続けて展開する
void AudioEngine::decodeSource (std::shared_ptr<LoadedAudio> loaded, juce::File file, double startSeconds, int generation, LoadCallback onDone)
{
    juce::WeakReference<AudioEngine> weakThis (this);
    const auto fail = [weakThis, generation, onDone] (const juce::String& error)
    {
        juce::MessageManager::callAsync ([weakThis, generation, error, onDone]
        {
            auto* self = weakThis.get();
            if (self == nullptr || generation != self->loadGeneration)
                return;
            self->pendingSource = nullptr;
            if (onDone != nullptr)
                onDone (false, error);
        });
    };

    const auto startedMs = TimingLog::now();
    std::unique_ptr<juce::AudioFormatReader> reader { formatManager.createReaderFor (file) };
    if (reader == nullptr)
    {
        fail ("この形式のファイルは読み込めません: "_jp + file.getFileName());
        return;
    }

    // 長さとサンプルレートを確かめる。作り変えたファイル (サンプルレートが何十億) で、
    // 何 GB ものメモリを取ろうとして落ちないように (SourceLimits.h)
    if (! SourceLimits::isLoadable (reader->lengthInSamples, reader->sampleRate))
    {
        fail ("音源の長さが対応範囲外です (30分まで)"_jp);
        return;
    }

    const auto numChannels = (int) juce::jlimit (1u, 2u, reader->numChannels);
    const auto numSamples = (int) reader->lengthInSamples;

    // メモリが足りないとき: 読み込みのスレッドで例外が出ると、アプリごと落ちる。ここで受け止めて「読めない」にする
    try
    {
        loaded->sampleRate = reader->sampleRate;
        loaded->buffer.setSize (numChannels, numSamples);
    }
    catch (const std::bad_alloc&)
    {
        fail ("音源が大きすぎて、メモリに読み込めません"_jp);
        return;
    }

    // 再生を始める位置 (の次のかたまりの頭) まで展開したら、メッセージスレッドに渡す (そこから再生できる)
    const auto startSample = juce::jlimit (0, numSamples - 1, (int) (juce::jmax (0.0, startSeconds) * reader->sampleRate));
    bool announced = false;
    int done = 0;

    while (done < numSamples && ! loaded->cancelled.load())
    {
        const auto count = juce::jmin (LoadedAudio::chunkSamples, numSamples - done);
        reader->read (&loaded->buffer, done, count, done, true, numChannels > 1);
        done += count;
        loaded->decodedSamples.store (done, std::memory_order_release);

        if (! announced && done > startSample)
        {
            announced = true;
            juce::MessageManager::callAsync ([weakThis, generation, loaded, onDone, startedMs]
            {
                auto* self = weakThis.get();
                if (self == nullptr || generation != self->loadGeneration)
                {
                    loaded->cancelled.store (true);   // 破棄済み、または後から別の読み込みが始まった
                    return;
                }

                TimingLog::mark ("音源: 再生できるまで (再生を始める位置まで展開)"_jp, startedMs);
                self->pendingSource = nullptr;
                self->installSource (loaded);
                if (onDone != nullptr)
                    onDone (true, {});
            });
        }
    }

    if (done == numSamples)
        // 記録はメッセージスレッドで (timing.log を2つのスレッドから同時に書かないように)
        juce::MessageManager::callAsync ([startedMs] { TimingLog::mark ("音源: 全部を展開"_jp, startedMs); });
}

void AudioEngine::clearSource()
{
    ++loadGeneration;  // 読み込み中のものがあれば無視させる
    if (pendingSource != nullptr)
        pendingSource->cancelled.store (true);
    pendingSource = nullptr;
    installSource (nullptr);
}

double AudioEngine::getSourceLengthSeconds() const noexcept
{
    if (ownedSource == nullptr)
        return 0.0;

    return ownedSource->buffer.getNumSamples() / ownedSource->sampleRate;
}

void AudioEngine::installSource (std::shared_ptr<LoadedAudio> newSource)
{
    playing.store (false);

    if (ownedSource != nullptr)
    {
        ownedSource->cancelled.store (true);   // まだ展開の途中なら、やめる
        retired.push_back ({ ownedSource, callbackCount.load() });
    }

    ownedSource = std::move (newSource);
    currentSource.store (ownedSource.get());
    pendingSeekSeconds.store (0.0);
    positionSeconds.store (0.0);
}

void AudioEngine::timerCallback()
{
    // コールバックは1つずつ順に呼ばれるため、差し替え後にカウンタが2進めば
    // 古いポインタを読んだコールバックは確実に終わっている
    const auto now = callbackCount.load();
    auto* device = deviceManager.getCurrentAudioDevice();
    const bool deviceRunning = device != nullptr && device->isPlaying();

    expireSparePlugins (false);   // 使い回されなかった予備のプラグインを、消す側に回す

    const auto nowMs = juce::Time::getMillisecondCounter();
    retired.erase (std::remove_if (retired.begin(), retired.end(),
                                   [&] (const RetiredSource& r)
                                   {
                                       return (! deviceRunning || now > r.callbackCountAtRetire + 1)
                                              && (r.keepUntilMs == 0 || (int) (nowMs - r.keepUntilMs) >= 0);
                                   }),
                   retired.end());

    startPendingPluginLoad();   // 古いプラグインが消えたら、待っていた新しいプラグインを作る

    // デバイスのサンプルレートやバッファの大きさが変わったら (設定画面で ASIO に切り替えたときなど)、
    // NAM の音色を今の設定で読み込み直す。それまでは、ギターの音をそのまま (音色なしで) 出す
    if (deviceRunning)
    {
        reloadNamSlotIfDeviceChanged (userNam);
        reloadNamSlotIfDeviceChanged (driveNam);
    }

    updatePluginPreparation();
}

void AudioEngine::reloadNamSlotIfDeviceChanged (NamSlot& slot)
{
    if (slot.owned == nullptr || slot.loading)
        return;

    const bool rateChanged = ! juce::approximatelyEqual (slot.owned->getSampleRate(), deviceSampleRate.load());
    const bool blockTooSmall = slot.owned->getMaxBlockSize() < deviceBufferSize.load();

    if (rateChanged || blockTooSmall)
        loadNamSlotAsync (slot, slot.ampFile, slot.cabinetFile, nullptr);
}

//==============================================================================
void AudioEngine::seekSeconds (double seconds) noexcept
{
    seconds = juce::jmax (0.0, seconds);
    pendingSeekSeconds.store (seconds);
    positionSeconds.store (seconds);  // 表示をすぐ追従させる
}

void AudioEngine::setLoop (double startSeconds, double endSeconds, bool enabled) noexcept
{
    loopStartSeconds.store (startSeconds);
    loopEndSeconds.store (endSeconds);
    loopEnabled.store (enabled);
}

void AudioEngine::setMetronomeEnabled (bool enabled) noexcept
{
    if (enabled && ! metronomeEnabled.load())
        metronomeResetRequested.store (true);

    metronomeEnabled.store (enabled);
}

void AudioEngine::setMetronomeSolo (bool solo) noexcept
{
    if (solo && ! metronomeSolo.load())
        metronomeResetRequested.store (true);   // 1拍目から鳴らし始める

    metronomeSolo.store (solo);
}

int AudioEngine::readTunerInput (float* destination, int maxSamples) noexcept
{
    const auto scope = tunerFifo.read (maxSamples);

    if (scope.blockSize1 > 0)
        std::copy_n (tunerBuffer.data() + scope.startIndex1, scope.blockSize1, destination);

    if (scope.blockSize2 > 0)
        std::copy_n (tunerBuffer.data() + scope.startIndex2, scope.blockSize2, destination + scope.blockSize1);

    return scope.blockSize1 + scope.blockSize2;
}

//==============================================================================
void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    deviceSampleRate.store (device->getCurrentSampleRate());
    deviceBufferSize.store (device->getCurrentBufferSizeSamples());
}

// ギター: 入力の大きさ → 音色 (NAM か、簡易な音色)。結果は guitarBuffer に入る
void AudioEngine::processGuitar (const float* input, int numSamples, int toneType) noexcept
{
    auto* buffer = guitarBuffer.data();
    juce::FloatVectorOperations::copyWithMultiply (buffer, input, inputGain.load(), numSamples);

    // メーター用 (入力の大きさを合わせるときに見る)
    const auto inRange = juce::FloatVectorOperations::findMinAndMax (buffer, numSamples);
    const auto inPeak = juce::jmax (std::abs (inRange.getStart()), std::abs (inRange.getEnd()));
    if (inPeak > inputPeak.load())
        inputPeak.store (inPeak);

    // ノイズゲート: 弾いていないときの雑音を、音色 (アンプ) で大きくなる前に消す。
    // VST プラグインのときは、いつもオフ (作者の指示: プラグインの中のゲートを使う。二重にかけると音の消え際が切れる)。
    // オフで呼ぶと、ゲートの状態が「開いている」に戻るので、ほかの音色に戻したときに音が急に消えない
    const auto gateDb = (ToneType) toneType == ToneType::plugin ? NoiseGate::offDb : noiseGateDb.load();
    noiseGate.process (buffer, numSamples, gateDb, deviceSampleRate.load());

    if ((ToneType) toneType == ToneType::plugin)
    {
        // VST3 プラグイン。準備し直している最中 (外している間) は、音色なしでそのまま出す
        processPlugins (buffer, numSamples);
    }
    else if ((ToneType) toneType == ToneType::nam)
    {
        processNam (userNam, buffer, numSamples);
    }
    else if ((ToneType) toneType == ToneType::drive)
    {
        // 「歪み」: 同梱の NAM のモデル。まだ読み込めていないときは、クリーンの音で出す (音が消えないように)
        if (! processNam (driveNam, buffer, numSamples))
            for (int i = 0; i < numSamples; ++i)
                buffer[i] = applySimpleTone (buffer[i], (int) ToneType::clean);
    }
    else
    {
        for (int i = 0; i < numSamples; ++i)
            buffer[i] = applySimpleTone (buffer[i], toneType);
    }
}

void AudioEngine::processPlugins (float* buffer, int numSamples) noexcept
{
    const auto sampleRate = deviceSampleRate.load();
    const auto usable = [sampleRate] (PluginTone* t)
    {
        return t != nullptr && juce::approximatelyEqual (t->getSampleRate(), sampleRate);
    };
    const auto run = [] (PluginTone* t, float* samples, int count)
    {
        const auto block = t->getBlockSize();
        for (int start = 0; start < count; start += block)
            t->process (samples + start, juce::jmin (block, count - start));
    };

    // スロットが切り替わった: 前のスロットの音から、短くつなぐ (音が途切れたり、ぷつっと鳴ったりしないように)
    const auto active = juce::jlimit (0, numPluginSlots - 1, activePluginSlot.load());
    if (active != audioPluginSlot)
    {
        fadeFromSlot = audioPluginSlot;
        audioPluginSlot = active;
        fadeSamplesLeft = pluginFadeSamples;
    }

    auto* activeTone = pluginSlots[(size_t) active].current.load();
    auto* previous = fadeSamplesLeft > 0 && fadeFromSlot >= 0 ? pluginSlots[(size_t) fadeFromSlot].current.load() : nullptr;
    const bool fading = usable (previous) && numSamples <= (int) pluginFadeBuffer.size();

    if (fading)
        juce::FloatVectorOperations::copy (pluginFadeBuffer.data(), buffer, numSamples);   // 前のスロットに通す分

    if (usable (activeTone))
        run (activeTone, buffer, numSamples);

    if (fading)
    {
        run (previous, pluginFadeBuffer.data(), numSamples);
        for (int i = 0; i < numSamples; ++i)
        {
            const auto left = juce::jmax (0, fadeSamplesLeft - i);
            const auto oldGain = (float) left / (float) pluginFadeSamples;
            buffer[i] = buffer[i] * (1.0f - oldGain) + pluginFadeBuffer[(size_t) i] * oldGain;
        }
    }

    fadeSamplesLeft = juce::jmax (0, fadeSamplesLeft - numSamples);
    if (fadeSamplesLeft == 0)
        fadeFromSlot = -1;
}

bool AudioEngine::processNam (const NamSlot& slot, float* buffer, int numSamples) noexcept
{
    // 今のデバイスと同じサンプルレートで準備したモデルだけを使う。
    // 違うとき (読み込み直している最中) は、何もしない (false を返す)
    auto* namTone = slot.current.load();
    if (namTone == nullptr || ! juce::approximatelyEqual (namTone->getSampleRate(), deviceSampleRate.load()))
        return false;

    const auto block = namTone->getMaxBlockSize();
    for (int start = 0; start < numSamples; start += block)
        namTone->process (buffer + start, juce::jmin (block, numSamples - start));
    return true;
}

void AudioEngine::setExternalClock (double position, double rate, bool isPlaying) noexcept
{
    externalPosition.store (position);
    externalRate.store (juce::jlimit (0.25, 2.0, rate));
    externalPlaying.store (isPlaying);
    externalActive.store (true);
    externalSerial.fetch_add (1);   // 最後に増やす: オーディオスレッドは、これが変わったら新しい値を読む
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                                    float* const* outputs, int numOutputs, int numSamples,
                                                    const juce::AudioIODeviceCallbackContext&)
{
    callbackCount.fetch_add (1);

    for (int ch = 0; ch < numOutputs; ++ch)
        if (outputs[ch] != nullptr)
            juce::FloatVectorOperations::clear (outputs[ch], numSamples);

    const float* guitarIn = numInputs > 0 ? inputs[0] : nullptr;

    if (guitarIn != nullptr && tunerActive.load())
        pushTunerInput (guitarIn, numSamples);

    if (numOutputs == 0 || outputs[0] == nullptr)
        return;

    // ギターは先にブロックごと処理しておく (NAM はブロック単位で計算するため)。
    // バッファより大きなブロックは来ない想定だが、来たらはみ出した分は鳴らさない
    // ギターの音は、練習画面を開いているときだけ出す (一覧などでは鳴らさない。音色の処理もしない)
    const int guitarSamples = guitarIn != nullptr && guitarMonitoring.load() ? juce::jmin (numSamples, maxGuitarBlock) : 0;
    if (guitarSamples > 0)
        processGuitar (guitarIn, guitarSamples, tone.load());

    float* outLeft = outputs[0];
    float* outRight = numOutputs > 1 ? outputs[1] : nullptr;

    // このブロックで使う値を読み出しておく
    const double sampleRate = deviceSampleRate.load();
    auto* source = currentSource.load();
    const auto gainGuitar = guitarGain.load() * guitarMasterGain.load();
    float guitarBlockPeak = 0.0f;
    const auto gainSource = sourceGain.load();
    const auto gainMetronome = metronomeGain.load();
    const bool metronomeOn = metronomeEnabled.load();
    const double bpm = metronomeBpm.load();
    const auto* tempoMap = currentTempoMap.load();   // タブ譜のテンポの変化 (無ければ一定)
    const auto beatsPerBar = (juce::int64) juce::jmax (1, metronomeBeatsPerBar.load());
    const double offset = syncOffsetSeconds.load();

    if (metronomeResetRequested.exchange (false))
    {
        lastBeat = -1;
        soloClockSeconds = 0.0;
    }

    const bool solo = metronomeSolo.load();

    const double seek = pendingSeekSeconds.exchange (-1.0);
    if (source != nullptr && seek >= 0.0)
    {
        readPosition = juce::jlimit (0.0, (double) (source->buffer.getNumSamples() - 1), seek * source->sampleRate);
    }

    bool sourcePlaying = source != nullptr && playing.load();

    // 外部の時計 (YouTube)
    const bool externalRunning = externalActive.load() && externalPlaying.load();
    const double externalStep = externalRate.load() / sampleRate;

    if (const auto serial = externalSerial.load(); serial != lastExternalSerial)
    {
        lastExternalSerial = serial;
        const auto reported = externalPosition.load();
        const auto difference = reported - externalClockSeconds;

        // シークや停止のときは合わせ直し、小さなずれ (通信の遅れなど) は2割ずつ寄せる
        if (! externalRunning || std::abs (difference) > 0.15)
            externalClockSeconds = reported;
        else
            externalClockSeconds += difference * 0.2;
    }

    double step = 0.0, loopStart = 0.0, loopEnd = 0.0, lastIndex = 0.0;
    bool loopOn = false;
    const float* sourceLeft = nullptr;
    const float* sourceRight = nullptr;

    if (source != nullptr)
    {
        step = speed.load() * source->sampleRate / sampleRate;
        loopStart = loopStartSeconds.load() * source->sampleRate;
        loopEnd = loopEndSeconds.load() * source->sampleRate;
        loopOn = loopEnabled.load() && loopEnd > loopStart;
        lastIndex = (double) (source->buffer.getNumSamples() - 1);
        sourceLeft = source->buffer.getReadPointer (0);
        sourceRight = source->buffer.getReadPointer (source->buffer.getNumChannels() > 1 ? 1 : 0);
    }

    const bool recordingNow = recordingActive.load();
    const bool recordClick = recordMetronome.load();
    const int recordSamples = recordingNow ? juce::jmin (numSamples, maxGuitarBlock) : 0;

    double blockBeatClock = 0.0;   // ブロックの最後のサンプルでの、メトロノームの時計 (ビジュアライザーに渡す)
    bool blockClockRunning = false;

    for (int i = 0; i < numSamples; ++i)
    {
        float left = 0.0f, right = 0.0f;

        // ギター (音色をかけたもの)
        if (i < guitarSamples)
        {
            const auto guitar = guitarBuffer[(size_t) i] * gainGuitar;
            guitarBlockPeak = juce::jmax (guitarBlockPeak, std::abs (guitar));
            left += guitar;
            right += guitar;
        }

        // ローカル音源 (線形補間)
        double musicTime = 0.0;

        if (sourcePlaying)
        {
            if (loopOn && readPosition >= loopEnd)
                readPosition = loopStart;

            if (readPosition >= lastIndex)
            {
                sourcePlaying = false;
                playing.store (false);
            }
            else if (const auto index = (int) readPosition; ! source->isReadyAt (index) || ! source->isReadyAt (index + 1))
            {
                // まだ展開していないところ: 位置を進めずに待つ (音は出さない)。
                // 展開は再生の 100 倍以上速いので、待つのは読み込んだ直後に遠くへ移ったときだけ。
                // メトロノームは同じ位置のまま (拍が進まないので鳴らない)
                musicTime = readPosition / source->sampleRate - offset;
            }
            else
            {
                const auto frac = (float) (readPosition - index);
                left  += (sourceLeft[index]  + frac * (sourceLeft[index + 1]  - sourceLeft[index]))  * gainSource;
                right += (sourceRight[index] + frac * (sourceRight[index + 1] - sourceRight[index])) * gainSource;

                musicTime = readPosition / source->sampleRate - offset;
                readPosition += step;
            }
        }

        // メトロノーム: 音源の再生中は音源の時計に、YouTube の再生中はその時計に合わせる (設計書 5.2)。
        // 再生していないときは鳴らさない。ボタンでオンにしただけで鳴らすと、
        // 自前の時計で鳴り始めてしまい、後から再生した音源と拍がずれるため (作者の指定)
        if (externalRunning)
        {
            musicTime = externalClockSeconds - offset;
            externalClockSeconds += externalStep;
        }

        // 音源を再生していないときに「メトロノームだけ」なら、自前の時計で鳴らす
        const bool soloRunning = solo && ! sourcePlaying && ! externalRunning;
        if (soloRunning)
        {
            musicTime = soloClockSeconds;
            soloClockSeconds += 1.0 / sampleRate;
        }

        blockClockRunning = sourcePlaying || externalRunning || soloRunning;
        if (blockClockRunning)
            blockBeatClock = musicTime;

        // 「曲に合わせる」(metronomeOn) は再生中だけ。「単体」は「曲に合わせる」と独立して鳴る (作者の指示)
        if ((metronomeOn && (sourcePlaying || externalRunning)) || soloRunning)
        {
            const auto beat = (juce::int64) std::floor (tempoMap != nullptr ? tempoMap->beatsAt (musicTime, bpm) : musicTime * bpm / 60.0);

            // 1拍進んだときだけ鳴らす (シークやループで飛んだときは鳴らさない)
            if (musicTime >= 0.0 && beat == lastBeat + 1)
                triggerClick (beat % beatsPerBar == 0, sampleRate);

            lastBeat = beat;
        }
        else
        {
            lastBeat = -1;   // 次に再生したとき、曲の頭なら1拍目から鳴らす
        }

        const auto click = renderClick() * gainMetronome;

        // 録音: メトロノームを入れないときは、足す前の音を書く
        if (i < recordSamples)
        {
            recordLeft[(size_t) i]  = juce::jlimit (-1.0f, 1.0f, recordClick ? left + click : left);
            recordRight[(size_t) i] = juce::jlimit (-1.0f, 1.0f, recordClick ? right + click : right);
        }

        left += click;
        right += click;

        // 耳とスピーカーを守るため、出力は ±1 を超えないようにする (NAM のモデルによっては大きな音が出る)
        outLeft[i] = juce::jlimit (-1.0f, 1.0f, left);
        if (outRight != nullptr)
            outRight[i] = juce::jlimit (-1.0f, 1.0f, right);
    }

    if (guitarBlockPeak > guitarPeak.load())
        guitarPeak.store (guitarBlockPeak);

    beatClockSeconds.store (blockBeatClock);
    beatClockRunning.store (blockClockRunning);

    // 録音の試聴 (保存の画面)。録音のあとに足すので、録音には入らない
    {
        const juce::SpinLock::ScopedTryLockType lock (previewLock);
        if (lock.isLocked() && activePreview != nullptr)
        {
            const auto& preview = *activePreview;
            const auto length = preview.getNumSamples();
            if (const auto seekTo = pendingPreviewSeek.exchange (-1.0); seekTo >= 0.0)
                previewReadPosition = seekTo * activePreviewRate;

            if (previewPlaying.load() && length > 1)
            {
                const auto previewStep = activePreviewRate / sampleRate;
                const auto end = juce::jlimit (0.0, (double) (length - 1), previewEnd.load() > 0.0 ? previewEnd.load() * activePreviewRate : (double) (length - 1));
                const auto* pl = preview.getReadPointer (0);
                const auto* pr = preview.getReadPointer (preview.getNumChannels() > 1 ? 1 : 0);
                for (int i = 0; i < numSamples; ++i)
                {
                    if (previewReadPosition >= end)
                    {
                        previewPlaying.store (false);   // トリムの終わりで止まる
                        break;
                    }
                    const auto index = juce::jmax (0, (int) previewReadPosition);
                    const auto frac = (float) (previewReadPosition - index);
                    const auto l = pl[index] + frac * (pl[index + 1] - pl[index]);
                    const auto r = pr[index] + frac * (pr[index + 1] - pr[index]);
                    outLeft[i] = juce::jlimit (-1.0f, 1.0f, outLeft[i] + l);
                    if (outRight != nullptr)
                        outRight[i] = juce::jlimit (-1.0f, 1.0f, outRight[i] + r);
                    previewReadPosition += previewStep;
                }
                previewPositionSeconds.store (previewReadPosition / activePreviewRate);
            }
        }
    }

    if (recordSamples > 0)
    {
        const juce::SpinLock::ScopedTryLockType lock (recorderLock);
        if (lock.isLocked() && activeRecorder != nullptr)
        {
            // YouTube・タブ譜の音 (WebView2 のプロセスから受け取ったもの) を足す
            if (numActiveWebCaptures > 0)
            {
                for (int c = 0; c < numActiveWebCaptures; ++c)
                    activeWebCaptures[(size_t) c]->addTo (recordLeft.data(), recordRight.data(), recordSamples);
                juce::FloatVectorOperations::clip (recordLeft.data(), recordLeft.data(), -1.0f, 1.0f, recordSamples);
                juce::FloatVectorOperations::clip (recordRight.data(), recordRight.data(), -1.0f, 1.0f, recordSamples);
            }

            const float* const channels[] { recordLeft.data(), recordRight.data() };
            activeRecorder->write (channels, recordSamples);   // FIFO に写すだけ (いっぱいなら捨てる)
            recordedSamples.fetch_add (recordSamples);
        }
    }

    if (source != nullptr)
        positionSeconds.store (readPosition / source->sampleRate);
}

bool AudioEngine::startRecording (const juce::File& wavFile, juce::String& error)
{
    stopRecording();

    wavFile.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (wavFile);
    if (! static_cast<juce::FileOutputStream&> (*stream).openedOk())
    {
        error = "録音のファイルを作れませんでした: "_jp + wavFile.getFullPathName();
        return false;
    }

    const auto sampleRate = deviceSampleRate.load();
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                   .withSampleRate (sampleRate)
                                                   .withNumChannels (2)
                                                   .withBitsPerSample (24));
    if (writer == nullptr)
    {
        error = "録音のファイルを作れませんでした (wav)"_jp;
        return false;
    }

    if (! recorderThread.isThreadRunning())
        recorderThread.startThread();

    // FIFO は 1 秒分より多く取っておく (書く係が少し遅れても捨てないように)
    recorder = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (writer.release(), recorderThread,
                                                                          juce::jmax (65536, (int) sampleRate * 2));
    recordingSampleRate.store (sampleRate);
    recordedSamples.store (0);

    // YouTube・タブ譜の音: WebView2 のプロセスごとに受け取りを始める (できなくても、録音はする)
    webAudioError.clear();
    for (const auto pid : ProcessAudioCapture::findWebViewProcesses())
    {
        if ((int) webCaptures.size() >= maxWebCaptures)
            break;
        auto capture = std::make_unique<ProcessAudioCapture> (pid, sampleRate);
        juce::String captureError;
        if (capture->start (captureError))
            webCaptures.push_back (std::move (capture));
        else
            webAudioError = captureError;
    }
    if (webCaptures.empty() && webAudioError.isEmpty())
        webAudioError = "WebView2 のプロセスが見つかりませんでした"_jp;

    {
        const juce::SpinLock::ScopedLockType lock (recorderLock);
        activeRecorder = recorder.get();
        numActiveWebCaptures = (int) webCaptures.size();
        for (int c = 0; c < numActiveWebCaptures; ++c)
            activeWebCaptures[(size_t) c] = webCaptures[(size_t) c].get();
    }
    recordingActive.store (true);
    return true;
}

void AudioEngine::stopRecording()
{
    recordingActive.store (false);
    {
        // オーディオスレッドが書いている最中なら、終わるのを待ってから外す
        const juce::SpinLock::ScopedLockType lock (recorderLock);
        activeRecorder = nullptr;
        numActiveWebCaptures = 0;
    }
    recorder.reset();
    webCaptures.clear();   // 受け取りのスレッドを止める   // 残りを書いて、ファイルを閉じる (wav の頭に長さを書く)
}

void AudioEngine::setPreviewAudio (std::shared_ptr<const juce::AudioBuffer<float>> buffer, double sampleRate)
{
    previewPlaying.store (false);
    {
        const juce::SpinLock::ScopedLockType lock (previewLock);
        activePreview = buffer.get();
        activePreviewRate = juce::jmax (1.0, sampleRate);
        previewReadPosition = 0.0;
    }
    previewOwned = std::move (buffer);   // 前のものは、ロックを外したあと (オーディオスレッドが使っていない) に消える
    previewPositionSeconds.store (0.0);
    pendingPreviewSeek.store (-1.0);
}

double AudioEngine::getRecordedSeconds() const noexcept
{
    return (double) recordedSamples.load() / juce::jmax (1.0, recordingSampleRate.load());
}

void AudioEngine::pushTunerInput (const float* data, int numSamples) noexcept
{
    const auto scope = tunerFifo.write (numSamples);  // 空きが足りない分は捨てる

    if (scope.blockSize1 > 0)
        std::copy_n (data, scope.blockSize1, tunerBuffer.data() + scope.startIndex1);

    if (scope.blockSize2 > 0)
        std::copy_n (data + scope.blockSize1, scope.blockSize2, tunerBuffer.data() + scope.startIndex2);
}

void AudioEngine::triggerClick (bool accent, double sampleRate) noexcept
{
    clickCount.fetch_add (1, std::memory_order_relaxed);
    const double frequency = accent ? 1500.0 : 1000.0;
    clickSamplesRemaining = (int) (0.03 * sampleRate);
    clickPhase = 0.0;
    clickPhaseDelta = juce::MathConstants<double>::twoPi * frequency / sampleRate;
    clickEnvelope = accent ? 1.0f : 0.7f;
    clickDecay = (float) std::exp (-1.0 / (0.008 * sampleRate));
}

float AudioEngine::renderClick() noexcept
{
    if (clickSamplesRemaining <= 0)
        return 0.0f;

    const auto value = (float) std::sin (clickPhase) * clickEnvelope;
    clickPhase += clickPhaseDelta;
    clickEnvelope *= clickDecay;
    --clickSamplesRemaining;
    return value;
}
