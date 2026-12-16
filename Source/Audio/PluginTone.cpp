#include "PluginTone.h"
#include <optional>
#include "../Text.h"
#include "../TimingLog.h"

namespace
{
    // .vst3 の中にあるプラグインの種類 (PluginDescription) を覚えておく場所。
    // 種類を調べる (findAllTypesForFile) と、プラグインの DLL を読み込むので、重いプラグインでは 1 秒以上かかる
    // (一覧で曲を押してから練習画面が出るまで、画面が止まっていた)。
    // 一度調べたらファイル (%APPDATA%\GuitarPractice\plugin-descriptions.xml) に保存し、次からは読むだけにする。
    // .vst3 の更新日時が変わっていたら (プラグインを更新した)、調べ直す。メッセージスレッドだけで使う
    class DescriptionCache
    {
    public:
        std::optional<juce::PluginDescription> find (const juce::File& vst3File)
        {
            load();
            if (auto found = list.getTypeForFile (vst3File.getFullPathName()))
                if (found->lastFileModTime == modificationTimeOf (vst3File))
                    return *found;
            return std::nullopt;
        }

        void remember (const juce::File& vst3File, juce::PluginDescription description)
        {
            load();
            if (auto old = list.getTypeForFile (vst3File.getFullPathName()))
                list.removeType (*old);

            description.lastFileModTime = modificationTimeOf (vst3File);   // 調べ直すかどうかを決める印
            list.addType (description);

            if (auto xml = list.createXml())
            {
                getFile().getParentDirectory().createDirectory();
                xml->writeTo (getFile());
            }
        }

    private:
        juce::KnownPluginList list;
        bool loaded = false;

        static juce::File getFile()
        {
            return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                       .getChildFile ("GuitarPractice").getChildFile ("plugin-descriptions.xml");
        }

        // .vst3 はフォルダ (バンドル) のことがある。更新してもフォルダの日時は変わらないことがあるので、中の DLL の日時も見る
        static juce::Time modificationTimeOf (const juce::File& vst3File)
        {
            auto time = vst3File.getLastModificationTime();
            if (vst3File.isDirectory())
                for (const auto& entry : juce::RangedDirectoryIterator (vst3File.getChildFile ("Contents"), true, "*.vst3",
                                                                         juce::File::findFiles))
                    time = juce::jmax (time, entry.getModificationTime());
            return time;
        }

        void load()
        {
            if (loaded)
                return;
            loaded = true;
            if (auto xml = juce::parseXML (getFile()))
                list.recreateFromXml (*xml);
        }
    };

    DescriptionCache& descriptionCache()
    {
        static DescriptionCache cache;
        return cache;
    }
}

PluginTone::~PluginTone()
{
    // 編集画面が残っていたら、プラグインより先に消えている必要がある (呼ぶ側の約束)
    jassert (instance == nullptr || instance->getActiveEditor() == nullptr);

    if (instance != nullptr)
        instance->releaseResources();
}

void PluginTone::createAsync (juce::AudioPluginFormatManager& formats, const juce::File& vst3File,
                              const juce::MemoryBlock& state, double sampleRate, int blockSize,
                              CreateCallback onDone)
{
    // .vst3 の中にあるプラグインの種類を調べる (1つのファイルに複数入っていることもあるので、最初のもの)。
    // 前に調べてあれば、覚えておいたものを使う (DescriptionCache)
    const auto scanStart = TimingLog::now();
    auto description = descriptionCache().find (vst3File);
    if (description.has_value())
    {
        TimingLog::mark ("VST: 種類 (覚えておいたもの)"_jp, scanStart);
    }
    else
    {
        juce::OwnedArray<juce::PluginDescription> types;
        for (auto* format : formats.getFormats())
            if (format->fileMightContainThisPluginType (vst3File.getFullPathName()))
                format->findAllTypesForFile (types, vst3File.getFullPathName());

        if (types.isEmpty())
        {
            onDone (nullptr, "プラグインを読み込めませんでした: "_jp + vst3File.getFileName());
            return;
        }

        description = *types[0];
        descriptionCache().remember (vst3File, *description);
        TimingLog::mark ("VST: 種類を調べる (DLL を読む)"_jp, scanStart);
    }

    formats.createPluginInstanceAsync (*description, sampleRate, blockSize,
        [vst3File, state, sampleRate, blockSize, onDone] (std::unique_ptr<juce::AudioPluginInstance> instance,
                                                          const juce::String& error)
    {
        if (instance == nullptr)
        {
            onDone (nullptr, "プラグインを開けませんでした: "_jp + error);
            return;
        }

        std::shared_ptr<PluginTone> tone (new PluginTone());
        tone->instance = std::move (instance);
        tone->file = vst3File;

        // 前に保存した状態 (選んだ音色など) を戻す
        if (state.getSize() > 0)
            tone->instance->setStateInformation (state.getData(), (int) state.getSize());

        tone->prepare (sampleRate, blockSize);
        onDone (tone, {});
    });
}

void PluginTone::prepare (double newSampleRate, int newBlockSize)
{
    sampleRate = newSampleRate;
    blockSize = juce::jmax (32, newBlockSize);

    instance->releaseResources();
    instance->setRateAndBufferSizeDetails (sampleRate, blockSize);
    instance->prepareToPlay (sampleRate, blockSize);

    // 入力・出力のうち多いほうのチャンネル数で、処理に使う場所を用意する (最低2: ステレオのプラグインも多いため)
    const auto channels = juce::jmax (2, instance->getTotalNumInputChannels(), instance->getTotalNumOutputChannels());
    buffer.setSize (channels, blockSize, false, true, false);
    midi.ensureSize (256);
}

void PluginTone::process (float* samples, int numSamples) noexcept
{
    numSamples = juce::jmin (numSamples, blockSize);

    // 用意してある場所を、このブロックの長さで使う (チャンネルの一覧を指すだけで、メモリは確保しない)
    juce::AudioBuffer<float> block (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), numSamples);

    // ギターは1チャンネル。プラグインの入力が2チャンネルなら、両方に同じ音を入れる
    const auto inputs = juce::jmax (1, instance->getTotalNumInputChannels());
    for (int ch = 0; ch < block.getNumChannels(); ++ch)
    {
        if (ch < inputs)
            block.copyFrom (ch, 0, samples, numSamples);
        else
            block.clear (ch, 0, numSamples);
    }

    midi.clear();
    instance->processBlock (block, midi);

    // 出力は左 (1チャンネル目) を使う。ギターの音はこのあと、ミキサーで左右に同じように出す
    juce::FloatVectorOperations::copy (samples, block.getReadPointer (0), numSamples);
}

juce::MemoryBlock PluginTone::getState() const
{
    juce::MemoryBlock state;
    instance->getStateInformation (state);
    return state;
}

juce::String PluginTone::getParameterFingerprint() const
{
    juce::String text;
    for (auto* parameter : instance->getParameters())
    {
        // メーター (音で動く表示用の値) は比べない
        if (((int) parameter->getCategory() >> 16) == 2)
            continue;
        text << juce::String (parameter->getValue(), 4) << ';';
    }
    return text;
}

juce::String PluginTone::getName() const
{
    return instance->getName();
}
