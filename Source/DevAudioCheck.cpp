#include "DevAudioCheck.h"

#if JUCE_DEBUG
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "Audio/AudioEngine.h"
#include "AppPaths.h"
#include "Model/SessionStore.h"
#include "Model/SafeJson.h"
#include "Library/SetlistStore.h"
#include "Library/SessionLibrary.h"
#include "Theme/ThemeManager.h"
#include "AppSettings.h"
#include "UI/MainComponent.h"
#include "UI/SessionListScreen.h"
#include "UI/SessionScreen.h"
#include "UI/Commands.h"
#include "Library/FreePlayStore.h"
#include <typeinfo>
#include "UI/Icons.h"
#include "Audio/NamTone.h"
#include "UI/PluginToneCard.h"
#include "Platform/WindowOwner.h"
#include "Platform/ProcessAudioCapture.h"
#include "Platform/AudioExport.h"

namespace
{
    // コマンドラインから、flag の次の引数 (引用符つきのパスにも対応) を取り出す
    juce::String argumentAfter (const juce::String& commandLine, const juce::String& flag)
    {
        auto tokens = juce::StringArray::fromTokens (commandLine, true);
        const auto index = tokens.indexOf (flag);
        if (index < 0)
            return {};   // その指定がない (-1 のまま次を読むと、先頭の引数を取ってしまう)

        return juce::isPositiveAndBelow (index + 1, tokens.size()) ? tokens[index + 1].unquoted() : juce::String();
    }

    void listDevices (juce::String& report)
    {
        report << "== Audio device types ==\n";

        juce::AudioDeviceManager manager;
        for (auto* type : manager.getAvailableDeviceTypes())
        {
            type->scanForDevices();   // 一覧を作るだけで、デバイスは開かない
            report << "[" << type->getTypeName() << "]\n";
            report << "  outputs: " << type->getDeviceNames (false).joinIntoString (" | ") << "\n";
            report << "  inputs:  " << type->getDeviceNames (true).joinIntoString (" | ") << "\n";
        }
        report << "\n";
    }

    void benchmarkNam (const juce::File& model, const juce::File& ir, juce::String& report)
    {
        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 256;
        constexpr double seconds = 10.0;

        report << "== NAM benchmark ==\n"
               << "model: " << model.getFullPathName() << "\n"
               << "ir:    " << (ir == juce::File() ? juce::String ("(none)") : ir.getFullPathName()) << "\n";

        const auto loadStart = juce::Time::getMillisecondCounterHiRes();
        auto result = NamTone::load (model, ir, sampleRate, 2048);
        report << "load: " << juce::String (juce::Time::getMillisecondCounterHiRes() - loadStart, 1) << " ms\n";

        if (result.tone == nullptr)
        {
            report << "ERROR: " << result.error << "\n\n";
            return;
        }

        report << "model sample rate: " << result.tone->getModelSampleRate() << " Hz\n";

        // ギターの音の代わり: 110 Hz (A 弦) を、0.5 秒ごとに弾き直して減衰させる
        std::vector<float> block ((size_t) blockSize);
        const auto totalBlocks = (int) (seconds * sampleRate / blockSize);
        double totalMs = 0.0, worstMs = 0.0, sumSquares = 0.0;
        float peak = 0.0f;
        bool finite = true;
        juce::int64 sampleIndex = 0;

        for (int b = 0; b < totalBlocks; ++b)
        {
            for (auto& s : block)
            {
                const auto t = (double) (sampleIndex % (juce::int64) (sampleRate * 0.5)) / sampleRate;
                s = (float) (0.3 * std::exp (-t * 4.0) * std::sin (juce::MathConstants<double>::twoPi * 110.0 * (double) sampleIndex / sampleRate));
                ++sampleIndex;
            }

            const auto start = juce::Time::getHighResolutionTicks();
            result.tone->process (block.data(), blockSize);
            const auto ms = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - start) * 1000.0;

            // 最初の数ブロックは、キャッシュなどの準備で遅いことがあるので、最悪値からは除く
            if (b >= 4)
                worstMs = juce::jmax (worstMs, ms);
            totalMs += ms;

            for (auto s : block)
            {
                finite = finite && std::isfinite (s);
                peak = juce::jmax (peak, std::abs (s));
                sumSquares += (double) s * s;
            }
        }

        const auto budgetMs = blockSize * 1000.0 / sampleRate;
        const auto averageMs = totalMs / totalBlocks;
        report << "blocks: " << totalBlocks << " x " << blockSize << " samples @ " << sampleRate << " Hz\n"
               << "budget per block: " << juce::String (budgetMs, 3) << " ms\n"
               << "average: " << juce::String (averageMs, 3) << " ms (" << juce::String (averageMs / budgetMs * 100.0, 1) << "% of budget)\n"
               << "worst:   " << juce::String (worstMs, 3) << " ms (" << juce::String (worstMs / budgetMs * 100.0, 1) << "% of budget)\n"
               << "output peak: " << juce::String (juce::Decibels::gainToDecibels (peak), 1) << " dBFS, rms: "
               << juce::String (juce::Decibels::gainToDecibels ((float) std::sqrt (sumSquares / (double) sampleIndex)), 1) << " dBFS\n"
               << "output finite: " << (finite ? "yes" : "NO") << "\n\n";
    }

    // VST3 プラグインを読み込み、チャンネル数・処理時間・編集画面の大きさ・状態の保存と復元を確かめる
    // (練習画面では非同期で作るが、ここはメッセージループが動く前なので同期で作る)
    void checkPlugin (const juce::File& vst3, juce::String& report)
    {
        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 256;

        report << "== VST3 plugin check ==\n" << "file: " << vst3.getFullPathName() << "\n";

        juce::AudioPluginFormatManager formats;
        juce::addDefaultFormatsToManager (formats);

        juce::OwnedArray<juce::PluginDescription> types;
        for (auto* format : formats.getFormats())
            if (format->fileMightContainThisPluginType (vst3.getFullPathName()))
                format->findAllTypesForFile (types, vst3.getFullPathName());

        if (types.isEmpty())
        {
            report << "ERROR: no plugin types found\n\n";
            return;
        }

        report << "name: " << types[0]->name << " / " << types[0]->manufacturerName << " / " << types[0]->version << "\n";

        juce::String error;
        auto plugin = formats.createPluginInstance (*types[0], sampleRate, blockSize, error);
        if (plugin == nullptr)
        {
            report << "ERROR: " << error << "\n\n";
            return;
        }

        plugin->setRateAndBufferSizeDetails (sampleRate, blockSize);
        plugin->prepareToPlay (sampleRate, blockSize);
        report << "inputs: " << plugin->getTotalNumInputChannels() << ", outputs: " << plugin->getTotalNumOutputChannels()
               << ", latency: " << plugin->getLatencySamples() << " samples\n";

        // 処理時間 (5 秒分)
        const auto channels = juce::jmax (2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels());
        juce::AudioBuffer<float> buffer (channels, blockSize);
        juce::MidiBuffer midi;
        const auto totalBlocks = (int) (5.0 * sampleRate / blockSize);
        double totalMs = 0.0, worstMs = 0.0;
        float peak = 0.0f;
        juce::int64 sampleIndex = 0;

        for (int b = 0; b < totalBlocks; ++b)
        {
            for (int i = 0; i < blockSize; ++i, ++sampleIndex)
            {
                const auto t = (double) (sampleIndex % (juce::int64) (sampleRate * 0.5)) / sampleRate;
                const auto s = (float) (0.3 * std::exp (-t * 4.0) * std::sin (juce::MathConstants<double>::twoPi * 110.0 * (double) sampleIndex / sampleRate));
                for (int ch = 0; ch < channels; ++ch)
                    buffer.setSample (ch, i, ch < plugin->getTotalNumInputChannels() ? s : 0.0f);
            }

            const auto start = juce::Time::getHighResolutionTicks();
            plugin->processBlock (buffer, midi);
            const auto ms = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - start) * 1000.0;
            totalMs += ms;
            if (b >= 4)
                worstMs = juce::jmax (worstMs, ms);
            peak = juce::jmax (peak, buffer.getMagnitude (0, 0, blockSize));
        }

        const auto budgetMs = blockSize * 1000.0 / sampleRate;
        report << "process average: " << juce::String (totalMs / totalBlocks, 3) << " ms, worst: " << juce::String (worstMs, 3)
               << " ms (budget " << juce::String (budgetMs, 3) << " ms)\n"
               << "output peak (left): " << juce::String (juce::Decibels::gainToDecibels (peak), 1) << " dBFS\n";

        // 状態の保存と復元
        juce::MemoryBlock state;
        plugin->getStateInformation (state);
        plugin->setStateInformation (state.getData(), (int) state.getSize());
        juce::MemoryBlock again;
        plugin->getStateInformation (again);
        report << "state: " << (int) state.getSize() << " bytes, restored: " << (int) again.getSize() << " bytes, same: "
               << (state == again ? "yes" : "no (plugin rewrites some values)") << "\n";

        // 編集画面の大きさ (画面には出さない)
        if (plugin->hasEditor())
        {
            std::unique_ptr<juce::AudioProcessorEditor> editor (plugin->createEditorAndMakeActive());
            if (editor != nullptr)
            {
                report << "editor size: " << editor->getWidth() << " x " << editor->getHeight()
                       << ", resizable: " << (editor->isResizable() ? "yes" : "no") << "\n";

                // 小さくできるか: 半分の大きさを頼んで、実際にどうなったか
                editor->setSize (editor->getWidth() / 2, editor->getHeight() / 2);
                report << "after asking half size: " << editor->getWidth() << " x " << editor->getHeight() << "\n";

                if (auto* constrainer = editor->getConstrainer())
                    report << "constrainer min: " << constrainer->getMinimumWidth() << " x " << constrainer->getMinimumHeight()
                           << ", fixed aspect: " << constrainer->getFixedAspectRatio() << "\n";
            }
            editor = nullptr;   // プラグインより先に消す
        }
        else
        {
            report << "editor: none (generic editor will be used)\n";
        }

        plugin->releaseResources();
        report << "\n";
    }
}

//==============================================================================
// メトロノームの確認: エンジンの処理を直接動かして、クリックがいつ鳴ったかを数える (音は出さない)
namespace
{
    struct ClickRun
    {
        juce::Array<double> clickTimes;   // クリックが鳴り始めた時刻 (秒。この確認の頭から)
    };

    // seconds 秒分を 256 サンプルずつ処理する。perBlock はブロックの前に呼ぶ (YouTube の時計を進めるなど)
    ClickRun renderClicks (AudioEngine& engine, double seconds, std::function<void (double now)> perBlock = nullptr)
    {
        constexpr double rate = 48000.0;
        constexpr int block = 256;
        juce::AudioBuffer<float> buffer (2, block);
        ClickRun run;
        int silentSamples = 100000;

        for (int done = 0; done < (int) (seconds * rate); done += block)
        {
            if (perBlock != nullptr)
                perBlock (done / rate);

            engine.renderBlockForTest (buffer.getArrayOfWritePointers(), 2, block, rate);

            const auto* data = buffer.getReadPointer (0);
            for (int i = 0; i < block; ++i)
            {
                if (std::abs (data[i]) > 0.01f)
                {
                    if (silentSamples > 2000)
                        run.clickTimes.add ((done + i) / rate);
                    silentSamples = 0;
                }
                else
                {
                    ++silentSamples;
                }
            }
        }
        return run;
    }

    juce::String describe (const ClickRun& run)
    {
        juce::StringArray times;
        for (auto t : run.clickTimes)
            times.add (juce::String (t, 3));
        return juce::String (run.clickTimes.size()) + " clicks: " + times.joinIntoString (", ");
    }
}

juce::String DevAudioCheck::runMetronomeCheck (const juce::String& commandLine)
{
    const juce::File folder (argumentAfter (commandLine, metronomeCheckFlag));
    folder.createDirectory();
    juce::String report;

    AudioEngine engine;   // デバイスは開かない
    engine.setBpm (120.0);
    engine.setMetronomeGain (0.8f);

    // 1. 単体で鳴らす
    engine.setMetronomeEnabled (true);
    engine.setMetronomeSolo (true);
    report << "1. solo, 120 BPM, 3 s: " << describe (renderClicks (engine, 3.0)) << "\n";
    engine.setMetronomeSolo (false);

    // 2. YouTube の時計 (10 秒から再生)。曲に合わせる、開始位置なし (拍の位置 0)
    const auto youtube = [&engine] (double from)
    {
        return [&engine, from] (double now) { engine.setExternalClock (from + now, 1.0, true); };
    };
    engine.setSyncOffsetSeconds (0.0);
    report << "2. YouTube from 10 s, offset 0, 3 s: " << describe (renderClicks (engine, 3.0, youtube (10.0))) << "\n";
    engine.setExternalClock (13.0, 1.0, false);
    renderClicks (engine, 0.1);

    // 3. 開始位置 11.5 秒 (10 秒から再生 → 1.5 秒後から鳴るはず)
    engine.setSyncOffsetSeconds (11.5);
    report << "3. YouTube from 10 s, start 11.5 s, 3 s: " << describe (renderClicks (engine, 3.0, youtube (10.0))) << "\n";
    engine.setExternalClock (13.0, 1.0, false);
    renderClicks (engine, 0.1);

    // 5. 実際の YouTube に近い届き方: 50ms ごとに、少し古い (0〜80ms 遅れた) 位置が届く。BPM 237
    {
        engine.setBpm (237.0);
        engine.setSyncOffsetSeconds (0.0);
        juce::Random random (1);
        double nextReport = 0.0;
        const auto realistic = [&] (double now)
        {
            if (now >= nextReport)
            {
                nextReport += 0.05;
                engine.setExternalClock (20.0 + now - random.nextDouble() * 0.08, 1.0, true);
            }
        };
        report << "5. YouTube (reports every 50 ms, 0-80 ms late), 237 BPM, 3 s: " << describe (renderClicks (engine, 3.0, realistic)) << "\n";
        engine.setExternalClock (23.0, 1.0, false);
        renderClicks (engine, 0.1);
        engine.setBpm (120.0);
    }

    // 6. テンポの変化 (タブ譜の TempoMap): 120 BPM で 4 拍、そこから 60 BPM。0 秒から再生
    //    → 0, 0.5, 1.0, 1.5 秒 (120)、2.0, 3.0 秒 (60) に鳴るはず
    {
        TempoMap map;
        map.changes = { { 0.0, 120.0 }, { 4.0, 60.0 } };
        engine.setTempoMap (map);
        engine.setBpm (120.0);
        engine.setSyncOffsetSeconds (0.0);
        report << "6. tempo map 120 -> 60 at beat 4, from 0 s, 3.5 s: " << describe (renderClicks (engine, 3.5, youtube (0.0))) << "\n";
        engine.setExternalClock (3.5, 1.0, false);
        renderClicks (engine, 0.1);
        engine.setTempoMap ({});
    }

    // 4. メトロノームがオフ
    engine.setMetronomeEnabled (false);
    engine.setSyncOffsetSeconds (0.0);
    report << "4. YouTube, metronome off: " << describe (renderClicks (engine, 2.0, youtube (10.0))) << "\n";

    // 7. 録音: 単体のメトロノームを 1 秒録る。メトロノームを入れる・入れないの 2 通り。
    //    入れたほうは音がある (ピークが 0 より大きい)、入れないほうは無音のはず。長さはどちらも約 1 秒
    {
        engine.clearExternalClock();   // 4. の YouTube の時計が動いたままだと、単体では鳴らない
        engine.setMetronomeSolo (true);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        for (const bool include : { true, false })
        {
            const auto file = folder.getChildFile (include ? "record-with-metronome.wav" : "record-without-metronome.wav");
            juce::String error;
            engine.setRecordMetronome (include);
            if (! engine.startRecording (file, error))
            {
                report << "7. record: ERROR " << error << "\n";
                continue;
            }
            const auto clicks = renderClicks (engine, 1.0).clickTimes.size();
            const auto seconds = engine.getRecordedSeconds();
            engine.stopRecording();

            float peak = 0.0f;
            double fileSeconds = 0.0;
            if (std::unique_ptr<juce::AudioFormatReader> reader { formats.createReaderFor (file) })
            {
                fileSeconds = (double) reader->lengthInSamples / reader->sampleRate;
                juce::AudioBuffer<float> buffer ((int) reader->numChannels, (int) reader->lengthInSamples);
                reader->read (&buffer, 0, (int) reader->lengthInSamples, 0, true, true);
                peak = buffer.getMagnitude (0, buffer.getNumSamples());
            }
            report << "7. record (metronome " << (include ? "included" : "excluded") << "): engine " << juce::String (seconds, 3)
                   << " s, file " << juce::String (fileSeconds, 3) << " s, peak " << juce::String (peak, 3)
                   << " (clicks heard: " << clicks << ")\n";
        }
        engine.setMetronomeSolo (false);
    }

    // 9. 録音の書き出し (保存の画面): 0.25〜0.75 秒に切って wav・mp3 に。96 kHz の mp3 は 48 kHz に変換される
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        for (const double rate : { 48000.0, 96000.0 })
        {
            juce::AudioBuffer<float> tone (2, (int) rate);   // 1 秒の 440 Hz
            for (int i = 0; i < tone.getNumSamples(); ++i)
                tone.setSample (0, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / rate)),
                tone.setSample (1, i, tone.getSample (0, i));
            const auto start = (int) (rate * 0.25), length = (int) (rate * 0.5);
            for (const auto* ext : { "wav", "mp3" })
            {
                const auto file = folder.getChildFile ("export-" + juce::String ((int) rate) + "." + ext);
                juce::String error;
                const bool ok = juce::String (ext) == "wav" ? AudioExport::writeWav (tone, start, length, rate, file, error)
                                                           : AudioExport::writeMp3 (tone, start, length, rate, file, error);
                report << "9. export " << (int) rate << " Hz ." << ext << ": ";
                if (! ok) { report << "ERROR " << error << "\n"; continue; }
                if (std::unique_ptr<juce::AudioFormatReader> reader { formats.createReaderFor (file) })
                {
                    juce::AudioBuffer<float> back ((int) reader->numChannels, (int) reader->lengthInSamples);
                    reader->read (&back, 0, (int) reader->lengthInSamples, 0, true, true);
                    report << juce::String ((double) reader->lengthInSamples / reader->sampleRate, 3) << " s at " << reader->sampleRate
                           << " Hz, peak " << juce::String (back.getMagnitude (0, back.getNumSamples()), 3)
                           << ", " << file.getSize() << " bytes\n";
                }
                else report << "written (" << file.getSize() << " bytes) but could not read back\n";
            }
        }
    }

    // 8. WebView2 の音を受け取る仕組み (Windows のプロセスのループバック) が始められるか。
    //    WebView2 はここでは動いていないので、このアプリ自身を相手にする (音は出ていないので、始められるかだけ)
    {
        ProcessAudioCapture capture (ProcessAudioCapture::currentProcessId(), 48000.0);
        juce::String error;
        const auto started = capture.start (error);
        report << "8. process loopback capture: " << (started ? juce::String ("started") : "ERROR " + error) << "\n";
    }

    folder.getChildFile ("metronome-check.txt").replaceWithText (report);
    return report;
}

juce::String DevAudioCheck::run (const juce::String& commandLine)
{
    const juce::File folder (argumentAfter (commandLine, commandLineFlag));
    folder.createDirectory();

    juce::String report;
    report << "suguhiku audio check  " << juce::Time::getCurrentTime().toString (true, true) << "\n"
           << "JUCE_ASIO=" << JUCE_ASIO << "\n\n";

    listDevices (report);

    const auto model = argumentAfter (commandLine, "--nam");
    const auto ir = argumentAfter (commandLine, "--ir");
    if (model.isNotEmpty())
        benchmarkNam (juce::File (model), ir.isNotEmpty() ? juce::File (ir) : juce::File(), report);

    const auto plugin = argumentAfter (commandLine, "--plugin");
    if (plugin.isNotEmpty())
        checkPlugin (juce::File (plugin), report);

    // --source <音源>: ローカルの音源を開く・頭の数秒を展開する・全部を展開する時間 (AudioEngine の読み込みと同じ読み方)
    if (const auto source = argumentAfter (commandLine, "--source"); source.isNotEmpty())
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        const juce::File file (source);
        report << "\nsource: " << file.getFileName() << " (" << juce::File::descriptionOfSizeInBytes (file.getSize()) << ")\n";

        auto start = juce::Time::getMillisecondCounterHiRes();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        report << "  open: " << juce::String (juce::Time::getMillisecondCounterHiRes() - start, 1) << " ms\n";
        if (reader != nullptr)
        {
            const auto channels = (int) juce::jlimit (1u, 2u, reader->numChannels);
            const auto total = (int) reader->lengthInSamples;
            report << "  " << reader->getFormatName() << ", " << juce::String (total / reader->sampleRate, 1) << " s, "
                   << reader->sampleRate << " Hz\n";

            juce::AudioBuffer<float> buffer (channels, total);
            const auto head = juce::jmin (total, (int) (reader->sampleRate * 3.0));
            start = juce::Time::getMillisecondCounterHiRes();
            reader->read (&buffer, 0, head, 0, true, channels > 1);
            report << "  first 3 s: " << juce::String (juce::Time::getMillisecondCounterHiRes() - start, 1) << " ms\n";

            std::unique_ptr<juce::AudioFormatReader> again (formats.createReaderFor (file));
            start = juce::Time::getMillisecondCounterHiRes();
            again->read (&buffer, 0, total, 0, true, channels > 1);
            report << "  whole file: " << juce::String (juce::Time::getMillisecondCounterHiRes() - start, 1) << " ms\n";
        }
    }

    folder.getChildFile ("audio-check.txt").replaceWithText (report);
    return report;
}

//==============================================================================
namespace
{
    // プラグインの画面のウィンドウのテスト。持ち主役の小さなウィンドウにカードを入れ、
    // エンジンにプラグインを非同期で読み込ませ、カードにウィンドウを開かせる。数秒後に様子を書き出して終わる
    // 持ち主役のウィンドウ。閉じる知らせが来たら記録する (アプリのウィンドウなら、アプリが終わるところ)
    class OwnerWindow final : public juce::DocumentWindow
    {
    public:
        explicit OwnerWindow (std::function<void()> onCloseRequest)
            : DocumentWindow ("plugin-window-test owner", juce::Colours::darkgrey, DocumentWindow::closeButton),
              onClose (std::move (onCloseRequest)) {}

        void closeButtonPressed() override { if (onClose != nullptr) onClose(); }

    private:
        std::function<void()> onClose;
    };

    class PluginWindowTest final : public juce::Timer
    {
    public:
        PluginWindowTest (const juce::File& outputFolder, const juce::File& vst3, bool closeFirst, std::function<void()> finished)
            : folder (outputFolder), vst3File (vst3), closeBeforeReplace (closeFirst), onFinished (std::move (finished))
        {
            unloadFirst = juce::JUCEApplicationBase::getCommandLineParameters().contains ("--unload-first");
            folder.createDirectory();
            log << "plugin: " << vst3.getFullPathName() << "\n";

            card = std::make_unique<PluginToneCard> (engine);
            card->setSize (380, 200);
            owner = std::make_unique<OwnerWindow> ([this]
            {
                // アプリのウィンドウなら、ここでアプリが終わる (プラグインの画面を閉じたときに来たら問題)
                log << elapsed() << " !! the owner window received a close request\n";
                folder.getChildFile ("plugin-window.txt").replaceWithText (log);
            });
            owner->setUsingNativeTitleBar (true);
            owner->setContentNonOwned (card.get(), true);
            owner->setTopLeftPosition (40, 40);
            owner->setVisible (true);

            // 練習画面と同じつなぎ方
            engine.onPluginToneAboutToReplace = [this] { card->deleteEditor(); };
            engine.onPluginToneChanged = [this]
            {
                card->refreshEditor();
                log << elapsed() << " installed, editor created: " << (card->hasEditor() ? "yes" : "no")
                    << ", window showing: " << (card->isWindowShowing() ? "yes" : "no") << "\n";
            };

            card->requestOpenWindow();   // TONE3000 のボタンを押したのと同じ (できたときに開く)
            engine.loadPluginToneAsync (vst3, {}, [this] (bool ok, const juce::String& error)
            {
                log << elapsed() << " load: " << (ok ? juce::String ("ok") : error) << "\n";
            });

            startTimer (10000);   // 重いプラグインは読み込みに数秒かかるので、待ってから調べる
        }

        ~PluginWindowTest() override
        {
            engine.onPluginToneAboutToReplace = nullptr;
            engine.onPluginToneChanged = nullptr;
            card->deleteEditor();   // プラグインより先に、画面とウィンドウを消す
            owner = nullptr;
            card = nullptr;
        }

    private:
        // 手順: 開いたか調べる → 閉じる (閉じるボタンと同じ) → 開き直す → プラグインを差し替える (曲の切り替えと同じ)
        //       → 古いプラグインが消えるまで待つ → 終わり。途中で落ちれば、ログはそこで止まる
        void timerCallback() override
        {
            stopTimer();
            ++step;

            const auto describe = [this]
            {
                log << "  editor: " << (card->hasEditor() ? card->getEditorSize().toString() : juce::String ("none"))
                    << ", window showing: " << (card->isWindowShowing() ? "yes" : "no") << "\n";
            };

            switch (step)
            {
                case 1:
                    log << elapsed() << " check (opened)\n"
                        << "window bounds (JUCE): " << card->getWindowScreenBounds().toString() << "\n"
                        << "window (Windows): " << WindowOwner::describe (card->getWindowNativeHandle()) << "\n";
                    describe();
                    log << elapsed() << " close window\n";
                    WindowOwner::postCloseRequest (card->getWindowNativeHandle());   // ウィンドウの × を押したのと同じ
                    startTimer (1500);
                    break;

                case 2:
                    log << elapsed() << " after close\n";
                    describe();
                    log << elapsed() << " reopen\n";
                    card->requestOpenWindow();
                    startTimer (3000);
                    break;

                case 3:
                    log << elapsed() << " after reopen\n";
                    describe();
                    log << elapsed() << " replace plugin (same file, like moving to the next song)"
                        << (closeBeforeReplace ? ", closing the editor first" : "") << "\n";
                    if (closeBeforeReplace || unloadFirst)
                        card->deleteEditor();
                    if (unloadFirst)
                    {
                        log << elapsed() << " unloading the first instance\n";
                        engine.clearPluginTone();
                    }
                    folder.getChildFile ("plugin-window.txt").replaceWithText (log);

                    juce::Timer::callAfterDelay (unloadFirst ? 5000 : closeBeforeReplace ? 1000 : 0, [this]
                    {
                        log << elapsed() << " creating the second instance (retired: " << engine.getNumRetired() << ")\n";
                        folder.getChildFile ("plugin-window.txt").replaceWithText (log);
                        engine.loadPluginToneAsync (vst3File, {}, [this] (bool ok, const juce::String& error)
                        {
                            log << elapsed() << " second load: " << (ok ? juce::String ("ok") : error) << "\n";
                            folder.getChildFile ("plugin-window.txt").replaceWithText (log);
                        });
                        card->requestOpenWindow();   // 読み込み中なので、できたときに開く
                    });
                    startTimer (1000);   // 読み込み (数秒) + 古いプラグインを消すまでの待ち (3秒)。1秒ごとに記録する
                    break;

                default:
                    if (step < 3 + 16)
                    {
                        log << elapsed() << " tick (retired: " << engine.getNumRetired() << ")\n";
                        folder.getChildFile ("plugin-window.txt").replaceWithText (log);
                        startTimer (1000);
                        return;
                    }

                    log << elapsed() << " after replace (old plugin should be freed)\n";
                    describe();
                    log << "finished without crash\n";
                    folder.getChildFile ("plugin-window.txt").replaceWithText (log);
                    if (onFinished != nullptr)
                        onFinished();
                    return;
            }

            folder.getChildFile ("plugin-window.txt").replaceWithText (log);   // 途中で落ちても、そこまでは残る
        }

        int step = 0;

        juce::String elapsed() const
        {
            return "[" + juce::String ((juce::Time::getMillisecondCounterHiRes() - startMs) / 1000.0, 2) + "s]";
        }

        double startMs = juce::Time::getMillisecondCounterHiRes();
        juce::File folder, vst3File;
        bool closeBeforeReplace = false;   // --close-before-replace: 差し替えの前に編集画面を消す
        bool unloadFirst = false;          // --unload-first: 古いプラグインを消してから、新しいものを作る
        std::function<void()> onFinished;
        AudioEngine engine;   // デバイスは開かない (音は出さない)
        std::unique_ptr<PluginToneCard> card;
        std::unique_ptr<OwnerWindow> owner;
        juce::String log;
    };
}

namespace
{
    // プラグインのスロット (VST の複数プリセット) の確かめ: 同じプラグインを3つのスロットに読み込み、
    // それぞれに音を通し、編集画面のウィンドウを開いたまま、鳴らすスロットを 1 → 2 → 3 → 1 と切り替える。
    // 最後に 2・3 を外して消し終えるまで待つ。途中で落ちれば、ログはそこで止まる (plugin-slots.txt)
    class PluginSlotsTest final : public juce::Timer
    {
    public:
        PluginSlotsTest (const juce::File& outputFolder, const juce::File& vst3, std::function<void()> finished)
            : folder (outputFolder), vst3File (vst3), onFinished (std::move (finished))
        {
            folder.createDirectory();
            write ("plugin: " + vst3.getFullPathName());

            card = std::make_unique<PluginToneCard> (engine);
            card->setSize (380, 200);
            owner = std::make_unique<OwnerWindow> ([this] { write ("!! the owner window received a close request"); });
            owner->setUsingNativeTitleBar (true);
            owner->setContentNonOwned (card.get(), true);
            owner->setTopLeftPosition (40, 40);
            owner->setVisible (true);

            engine.onPluginToneAboutToReplace = [this] { card->deleteEditor(); };
            engine.onPluginToneChanged = [this] { card->refreshEditor(); };

            // --slots N: 読み込むスロットの数。--second <.vst3>: 2つ目以降を別のプラグインにする
            const auto args = juce::JUCEApplicationBase::getCommandLineParameters();
            numSlots = args.contains ("--slots") ? juce::jlimit (1, AudioEngine::numPluginSlots, argumentAfter (args, "--slots").getIntValue())
                                                 : AudioEngine::numPluginSlots;
            const juce::File second (getSecondFile());
            // 練習画面と同じく、まず作るのを待たせて頼む (1 秒後に、まだ作っていないかを見てから、作らせる)
            engine.holdPluginCreation (true);
            for (int slot = 0; slot < numSlots; ++slot)
                engine.loadPluginToneAsync (slot, slot == 0 ? vst3 : second, {}, [this, slot] (bool ok, const juce::String& error)
                {
                    write ("slot " + juce::String (slot + 1) + " load: " + (ok ? juce::String ("ok") : error));
                });

            startTimer (1000);
        }

        ~PluginSlotsTest() override
        {
            engine.onPluginToneAboutToReplace = nullptr;
            engine.onPluginToneChanged = nullptr;
            card->deleteEditor();
            owner = nullptr;
            card = nullptr;
        }

    private:
        void write (const juce::String& line)
        {
            log << "[" << juce::String ((juce::Time::getMillisecondCounterHiRes() - startMs) / 1000.0, 2) << "s] " << line << "\n";
            folder.getChildFile ("plugin-slots.txt").replaceWithText (log);
        }

        // 2つ目以降のスロットのプラグイン (--second が無ければ、1つ目と同じ)
        juce::String getSecondFile() const
        {
            const auto args = juce::JUCEApplicationBase::getCommandLineParameters();
            return args.contains ("--second") ? argumentAfter (args, "--second") : vst3File.getFullPathName();
        }

        // それぞれのスロットのプラグインに、1秒分の音 (440Hz) を通す (オーディオスレッドの代わりにここで呼ぶ)
        void processAll()
        {
            for (int slot = 0; slot < AudioEngine::numPluginSlots; ++slot)
                if (auto* tone = engine.getPluginTone (slot))
                {
                    std::vector<float> samples ((size_t) tone->getBlockSize());
                    const auto rate = tone->getSampleRate();
                    float peak = 0.0f;
                    for (int block = 0; block < (int) (rate / (double) samples.size()); ++block)
                    {
                        for (size_t i = 0; i < samples.size(); ++i)
                        {
                            const auto n = (double) block * (double) samples.size() + (double) i;
                            samples[i] = 0.1f * (float) std::sin (n * 440.0 * juce::MathConstants<double>::twoPi / rate);
                        }
                        tone->process (samples.data(), (int) samples.size());
                        for (auto s : samples)
                            peak = juce::jmax (peak, std::abs (s));
                    }
                    write ("  slot " + juce::String (slot + 1) + " processed, output peak " + juce::String (peak, 3));
                }
        }

        void timerCallback() override
        {
            ++tick;
            if (phase == 0 && tick == 1)
            {
                int created = 0;
                for (int slot = 0; slot < numSlots; ++slot)
                    created += engine.getPluginTone (slot) != nullptr ? 1 : 0;
                write ("while held: instances " + juce::String (created) + " (expect 0). release");
                engine.holdPluginCreation (false);
                return;
            }

            if (phase == 0)
            {
                // 3つとも読み込むまで待つ (最大 60 秒)
                int loaded = 0;
                for (int slot = 0; slot < numSlots; ++slot)
                    loaded += engine.getPluginTone (slot) != nullptr ? 1 : 0;
                if (loaded < numSlots && tick < 60)
                    return;

                write ("instances loaded: " + juce::String (loaded));
                processAll();
                phase = 1;
                card->requestOpenWindow();
                write ("open editor of slot 1");
                startTimer (3000);
                return;
            }

            if (phase >= 1 && phase <= 3)
            {
                const auto next = phase % AudioEngine::numPluginSlots;   // 1 -> 2 -> 3 -> 1
                write ("switch to slot " + juce::String (next + 1) + " (editor: " + (card->hasEditor() ? "yes" : "no")
                       + ", window: " + (card->isWindowShowing() ? "yes" : "no") + ")");
                engine.setActivePluginSlot (next);
                card->requestOpenWindow();
                processAll();
                ++phase;
                return;
            }

            if (phase == 4)
            {
                write ("close editor, clear slots 2 and 3");
                card->deleteEditor();
                engine.clearPluginTone (1);
                engine.clearPluginTone (2);
                phase = 5;
                tick = 0;
                return;
            }

            if (phase == 5)
            {
                // 外したプラグインは予備に残っているはず。同じものをもう一度頼むと、作らずに使い回す (速い)
                write ("spares after clear: " + juce::String (engine.getNumSparePlugins()) + ". reload slots 2 and 3");
                const juce::File second (getSecondFile());
                const auto requestedMs = juce::Time::getMillisecondCounterHiRes();
                for (int slot = 1; slot < numSlots; ++slot)
                    engine.loadPluginToneAsync (slot, second, {}, [this, slot, requestedMs] (bool ok, const juce::String& error)
                    {
                        write ("slot " + juce::String (slot + 1) + " reload: " + (ok ? juce::String ("ok") : error) + " in "
                               + juce::String (juce::Time::getMillisecondCounterHiRes() - requestedMs, 1) + " ms");
                    });
                phase = 6;
                return;
            }

            if (phase == 6)
            {
                write ("spares after reload: " + juce::String (engine.getNumSparePlugins()));
                processAll();
                engine.clearPluginTone (1);
                engine.clearPluginTone (2);
                phase = 7;
                tick = 0;
                return;
            }

            // 予備は 5 秒たつと消す側に回り、オーディオが使い終わっていれば消える
            if ((engine.getNumRetired() > 0 || engine.getNumSparePlugins() > 0) && tick < 20)
            {
                write ("  waiting (spares: " + juce::String (engine.getNumSparePlugins())
                       + ", retired: " + juce::String (engine.getNumRetired()) + ")");
                return;
            }

            write ("finished without crash (spares: " + juce::String (engine.getNumSparePlugins())
                   + ", retired: " + juce::String (engine.getNumRetired()) + ")");
            stopTimer();
            if (onFinished != nullptr)
                onFinished();
        }

        juce::File folder, vst3File;
        std::function<void()> onFinished;
        AudioEngine engine;   // デバイスは開かない (音は出さない)
        std::unique_ptr<PluginToneCard> card;
        std::unique_ptr<OwnerWindow> owner;
        juce::String log;
        double startMs = juce::Time::getMillisecondCounterHiRes();
        int phase = 0, tick = 0, numSlots = AudioEngine::numPluginSlots;
    };
}

std::unique_ptr<juce::Timer> DevAudioCheck::startPluginSlotsTest (const juce::String& commandLine, std::function<void()> onFinished)
{
    return std::make_unique<PluginSlotsTest> (juce::File (argumentAfter (commandLine, pluginSlotsTestFlag)),
                                              juce::File (argumentAfter (commandLine, "--plugin")), std::move (onFinished));
}

std::unique_ptr<juce::Timer> DevAudioCheck::startPluginWindowTest (const juce::String& commandLine, std::function<void()> onFinished)
{
    return std::make_unique<PluginWindowTest> (juce::File (argumentAfter (commandLine, pluginWindowTestFlag)),
                                               juce::File (argumentAfter (commandLine, "--plugin")),
                                               commandLine.contains ("--close-before-replace"),
                                               std::move (onFinished));
}

//==============================================================================
namespace
{
    // ローカル音源を少しずつ展開する読み込みのテスト (コード解説 94章)。
    // エンジンに読み込ませ、再生できるまでの時間を測り、オーディオの処理を直接動かして、
    // 出てくる音が、全部を先に展開したもの (参照) と1サンプルずつ同じかを確かめる。
    // 読み込んですぐ、まだ展開していない遠くへ移ったときに、待ってから正しく鳴るかも確かめる
    class SourceLoadTest final : public juce::Timer
    {
    public:
        SourceLoadTest (const juce::File& outputFolder, const juce::File& sourceFile, std::function<void()> finished)
            : folder (outputFolder), file (sourceFile), onFinished (std::move (finished))
        {
            folder.createDirectory();
            write ("source: " + file.getFullPathName());

            engine.setMetronomeEnabled (false);

            // 参照: 全部を先に展開したもの (前の読み込み方と同じ)。時間を測る前に作っておく
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            if (std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file)); reader != nullptr)
            {
                rate = reader->sampleRate;
                reference.setSize ((int) juce::jlimit (1u, 2u, reader->numChannels), (int) reader->lengthInSamples);
                const auto fullStart = juce::Time::getMillisecondCounterHiRes();
                reader->read (&reference, 0, reference.getNumSamples(), 0, true, reference.getNumChannels() > 1);
                write ("whole file decoded at once (the old way): " + juce::String (juce::Time::getMillisecondCounterHiRes() - fullStart, 1) + " ms");
            }

            requestedMs = juce::Time::getMillisecondCounterHiRes();
            engine.loadSourceAsync (file, 0.0, [this] (bool ok, const juce::String& error)
            {
                readyMs = juce::Time::getMillisecondCounterHiRes();
                write ("ready: " + (ok ? juce::String ("ok") : error) + " in " + juce::String (readyMs - requestedMs, 1) + " ms");
                loaded = ok;
            });
            startTimer (1);
        }

    private:
        void write (const juce::String& line)
        {
            log << line << "\n";
            folder.getChildFile ("source-load.txt").replaceWithText (log);
        }

        void timerCallback() override
        {
            if (readyMs == 0.0)
                return;   // まだ (再生できる知らせを待つ)

            stopTimer();
            if (loaded)
                runChecks();
            write ("finished");
            if (onFinished != nullptr)
                onFinished();
        }

        // 位置 startSeconds から seconds 秒ぶん、512 サンプルずつ鳴らし、参照と比べる
        void play (const juce::String& name, double startSeconds, double seconds)
        {
            // 止めたまま1ブロック処理して、移動を反映させる (まだ展開していなければ、そこを先に展開するよう頼む)
            engine.setPlaying (false);
            engine.seekSeconds (startSeconds);
            {
                juce::AudioBuffer<float> apply (2, 32);
                engine.renderBlockForTest (apply.getArrayOfWritePointers(), 2, 32, rate);
            }
            engine.setPlaying (true);

            constexpr int block = 512;
            juce::AudioBuffer<float> out (2, block);
            const auto target = (juce::int64) (seconds * rate);
            juce::int64 played = 0;
            int compared = 0, mismatches = 0, waits = 0, partial = 0;
            double firstSoundMs = -1.0;
            const auto startMs = juce::Time::getMillisecondCounterHiRes();

            while (played < target && juce::Time::getMillisecondCounterHiRes() - startMs < 10000.0)
            {
                const auto before = juce::roundToInt (engine.getPositionSeconds() * rate);
                out.clear();
                engine.renderBlockForTest (out.getArrayOfWritePointers(), 2, block, rate);
                const auto after = juce::roundToInt (engine.getPositionSeconds() * rate);
                const auto advanced = after - before;

                if (advanced == 0)
                {
                    ++waits;   // 展開を待っている (位置が進まない)
                    juce::Thread::sleep (1);
                    continue;
                }

                if (firstSoundMs < 0.0)
                    firstSoundMs = juce::Time::getMillisecondCounterHiRes() - startMs;

                if (advanced == block)
                {
                    ++compared;
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < block; ++i)
                        {
                            const auto expected = juce::jlimit (-1.0f, 1.0f, reference.getSample (juce::jmin (ch, reference.getNumChannels() - 1), before + i));
                            if (std::abs (out.getSample (ch, i) - expected) > 1.0e-6f)
                            {
                                if (mismatches == 0)
                                {
                                    // 最初に違ったところ: ずれているなら、何サンプルずれているか
                                    int lag = 0;
                                    for (int d = -3000; d <= 3000 && lag == 0; ++d)
                                    {
                                        bool same = before + d >= 0 && before + d + block < reference.getNumSamples();
                                        for (int k = 0; same && k < block; ++k)
                                            same = std::abs (out.getSample (0, k) - juce::jlimit (-1.0f, 1.0f, reference.getSample (0, before + d + k))) <= 1.0e-6f;
                                        if (same)
                                            lag = d == 0 ? 99999 : d;
                                    }
                                    write ("  first mismatch at sample " + juce::String (before + i) + " ch " + juce::String (ch)
                                           + ": got " + juce::String (out.getSample (ch, i), 6) + " expected " + juce::String (expected, 6)
                                           + ", block matches reference shifted by " + juce::String (lag) + " (0 = no shift found)");
                                }
                                ++mismatches;
                            }
                        }
                }
                else
                {
                    ++partial;   // ブロックの途中で待ち始めた・待ち終えた
                }
                played += advanced;
            }

            engine.setPlaying (false);
            write (name + ": played " + juce::String (played / rate, 2) + " s, compared blocks " + juce::String (compared)
                   + ", mismatched samples " + juce::String (mismatches) + ", waiting blocks " + juce::String (waits)
                   + ", partial blocks " + juce::String (partial) + ", first sound after " + juce::String (firstSoundMs, 1) + " ms");
        }

        void runChecks()
        {
            // 1. 読み込んだ直後に、まだ展開していない遠く (曲の 8 割) へ移って鳴らす: 待ってから、正しい音が出るか
            const auto length = reference.getNumSamples() / rate;
            play ("far seek to " + juce::String (std::floor (length * 0.8), 0) + " s right after ready", std::floor (length * 0.8), 3.0);
            // 2. 頭から
            play ("from start", 0.0, 5.0);
            // 3. 途中へ移る
            play ("seek to 10 s", 10.0, 2.0);
        }

        juce::File folder, file;
        std::function<void()> onFinished;
        AudioEngine engine;   // デバイスは開かない (音は出さない)
        juce::AudioBuffer<float> reference;
        juce::String log;
        double rate = 44100.0, requestedMs = 0.0, readyMs = 0.0;
        bool loaded = false;
    };
}

std::unique_ptr<juce::Timer> DevAudioCheck::startSourceLoadTest (const juce::String& commandLine, std::function<void()> onFinished)
{
    return std::make_unique<SourceLoadTest> (juce::File (argumentAfter (commandLine, sourceLoadTestFlag)),
                                             juce::File (argumentAfter (commandLine, "--source")), std::move (onFinished));
}

//==============================================================================
// 起動から一覧を出すまでの各段の時間 (作者の設定とセッションには触れない。セッションは一時フォルダに写して使う)
juce::String DevAudioCheck::runStartupTiming (const juce::String& commandLine)
{
    const juce::File folder (argumentAfter (commandLine, startupTimingFlag));
    folder.createDirectory();
    juce::String report;
    auto lap = [&report, start = juce::Time::getMillisecondCounterHiRes()] (const juce::String& label) mutable
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        report << juce::String (now - start, 1).paddedLeft (' ', 8) << " ms  " << label << "\n";
        start = now;
    };

    // 1. オーディオエンジンとデバイス (作者の保存した設定で開く。読むだけ)
    {
        lap ("(start)");
        AudioEngine engine;
        lap ("AudioEngine constructor");
        const auto settingsFile = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                      .getChildFile ("GuitarPractice").getChildFile ("GuitarPractice.settings");
        juce::PropertiesFile::Options options;
        options.applicationName = "GuitarPractice";
        juce::PropertiesFile properties (settingsFile, options);
        lap ("read settings");
        engine.initialise (properties.getXmlValue ("audioDevice").get());
        lap ("open audio device (" + engine.getDeviceInfo().typeName + " / " + engine.getDeviceInfo().deviceName + ")");
    }
    lap ("close audio device");

    // 2. セッションの一覧 (一時フォルダの写しで)
    const auto copy = folder.getChildFile ("sessions-copy");
    copy.deleteRecursively();
    AppPaths::documentsFolder().getChildFile ("Sessions").copyDirectoryTo (copy);
    lap ("(copy sessions: " + juce::String (copy.getNumberOfChildFiles (juce::File::findFiles)) + " files)");

    SessionStore store (copy, folder.getChildFile ("known-sessions.json"));
    lap ("SessionStore constructor (first run: remember all)");
    for (int round = 1; round <= 2; ++round)
    {
        store.assignMissingSessionIds();
        lap ("  rescan " + juce::String (round) + ": assignMissingSessionIds");
        store.renameToReadableNames();
        lap ("  rescan " + juce::String (round) + ": renameToReadableNames");
        const auto entries = store.list();
        lap ("  rescan " + juce::String (round) + ": list (" + juce::String ((int) entries.size()) + ")");
        store.list();
        lap ("  refresh " + juce::String (round) + ": list again");
    }

    // 速く読む仕組み (SafeJson::parseFile) が、JUCE の JSON::parse と同じ結果になるか (全部のセッションで)
    {
        int same = 0, total = 0;
        for (const auto& f : copy.findChildFiles (juce::File::findFiles, false, juce::String ("*") + SessionStore::fileExtension))
        {
            ++total;
            const auto fast = juce::JSON::toString (SafeJson::parseFile (f), true);
            const auto slow = juce::JSON::toString (juce::JSON::parse (f.loadFileAsString()), true);
            // 書くほうも: SafeJson::toString と JSON::toString が同じ文字か
            const auto parsedFast = SafeJson::parseFile (f);
            const bool writesSame = SafeJson::toString (parsedFast) == juce::JSON::toString (parsedFast);
            if (! writesSame)
                report << "  WRITES DIFFERENT: " << f.getFileName() << "\n";
            if (fast == slow && writesSame)
                ++same;
            else
                report << "  DIFFERENT: " << f.getFileName() << "\n";
        }
        lap ("fast parse == JSON::parse and fast write == JSON::toString: " + juce::String (same) + " / " + juce::String (total));
    }

    // VST の状態の新しい形 (版 4: 最後にまとめる・同じものは 1 回・縮める) で書き直すと、どれだけ小さくなるか。
    // 書き直したものを読むと、VST の状態が 1 文字も違わずに戻るか (全部のセッションで。写しの中だけで、ファイルは書かない)
    {
        juce::int64 before = 0, after = 0;
        int sameStates = 0, total = 0;
        double compressMs = 0, decompressMs = 0;
        for (const auto& f : copy.findChildFiles (juce::File::findFiles, false, juce::String ("*") + SessionStore::fileExtension))
        {
            ++total;
            before += f.getSize();
            const auto original = Session::fromVar (SafeJson::parseFile (f));
            auto t0 = juce::Time::getMillisecondCounterHiRes();
            const auto text = SafeJson::toString (original.toVar());
            compressMs += juce::Time::getMillisecondCounterHiRes() - t0;
            after += (juce::int64) text.getNumBytesAsUTF8();
            const auto utf8 = text.toUTF8();
            PluginStateCodec::forgetRemembered();   // 初めて開くのと同じに
            t0 = juce::Time::getMillisecondCounterHiRes();
            const auto back = Session::fromVar (SafeJson::parseBytes (utf8.getAddress(), utf8.sizeInBytes() - 1));
            decompressMs += juce::Time::getMillisecondCounterHiRes() - t0;
            bool same = back.pluginState == original.pluginState && back.pluginPath == original.pluginPath;
            for (size_t i = 0; i < original.toneSlots.size(); ++i)
                same = same && back.toneSlots[i].pluginState == original.toneSlots[i].pluginState;
            if (same)
                ++sameStates;
            else
                report << "  STATE CHANGED: " << f.getFileName() << "\n";
        }
        lap ("new state format: " + juce::String (before / 1024) + " KB -> " + juce::String (after / 1024) + " KB, states same "
             + juce::String (sameStates) + " / " + juce::String (total) + " (write " + juce::String (compressMs, 0)
             + " ms, read " + juce::String (decompressMs, 0) + " ms, all sessions)");
    }

    // いちばん大きいセッションを開く (読む・中身のハッシュ = 人から受け取ったものかの確かめ)
    {
        juce::File largest;
        for (const auto& f : copy.findChildFiles (juce::File::findFiles, false, juce::String ("*") + SessionStore::fileExtension))
            if (largest == juce::File() || f.getSize() > largest.getSize())
                largest = f;
        if (largest.existsAsFile())
        {
            lap ("(largest session: " + juce::String (largest.getSize() / 1024) + " KB)");
            const auto loaded = store.load (largest.getFileNameWithoutExtension());
            lap ("  open: load (full JSON) " + juce::String (loaded.has_value() ? "ok" : "FAILED"));
            store.isFromThisPc (largest.getFileNameWithoutExtension());
            lap ("  open: isFromThisPc (SHA-256)");
            SafeJson::parseFile (largest);
            lap ("  full parse");
            SafeJson::parseFileForListing (largest);
            lap ("  listing parse");
            if (loaded.has_value())
            {
                const auto value = loaded->toVar();
                lap ("  save: Session::toVar");
                const auto text = SafeJson::toString (value);
                lap ("  save: SafeJson::toString (" + juce::String (text.getNumBytesAsUTF8() / 1024) + " KB)");
                SafeJson::toString (loaded->toVar());
                lap ("  save again (states remembered): toVar + toString");
                const auto utf8 = text.toUTF8();
                PluginStateCodec::forgetRemembered();
                lap ("  (forget remembered states)");
                Session::fromVar (SafeJson::parseBytes (utf8.getAddress(), utf8.sizeInBytes() - 1));
                lap ("  open the new format: parse + fromVar");
                const auto tempFile = folder.getChildFile ("save-test.json");
                tempFile.replaceWithText (text);
                lap ("  save: replaceWithText");
                tempFile.deleteFile();
            }
        }
    }

    SetlistStore setlists;
    lap ("SetlistStore constructor");
    const auto all = setlists.list();
    lap ("setlists list (" + juce::String ((int) all.size()) + ")");

    // 3. 画面 (「1e. ウィンドウを作る」の中身)。ウィンドウには出さない。設定は一時ファイル、セッションは上の写し
    {
        const juce::TemporaryFile tempSettings (".settings");
        juce::PropertiesFile::Options options;
        juce::PropertiesFile properties (tempSettings.getFile(), options);
        // フリー演奏のタブも開くので、作者の free-play.json には触らない (無いファイル = 新しいフリー演奏)
        const juce::TemporaryFile tempFreePlay (".json");
        FreePlayStore::fileOverride() = tempFreePlay.getFile();
        lap ("(temp settings)");
        {
            ThemeManager theme (properties);
            lap ("ThemeManager (LookAndFeel, fonts)");
            AppSettings appSettings (properties);
            SessionLibrary library (store);
            AudioEngine engine;
            lap ("AppSettings, SessionLibrary, AudioEngine");
            // セットリストも写しで (一覧を出すときに書き直すことがあるため、作者のファイルに触らない)
            const auto setlistCopy = folder.getChildFile ("setlists-copy");
            setlistCopy.deleteRecursively();
            AppPaths::documentsFolder().getChildFile ("Setlists").copyDirectoryTo (setlistCopy);
            SetlistStore setlistStore (setlistCopy);
            lap ("(copy setlists)");
            auto main = std::make_unique<MainComponent> (engine, library, setlistStore, theme, appSettings);
            lap ("MainComponent constructor (list screen, WebViews)");
            for (int round = 1; round <= 3; ++round)
            {
                const auto image = main->createComponentSnapshot (main->getLocalBounds());
                lap ("  paint list " + juce::String (round) + " (" + juce::String (image.getWidth()) + "x" + juce::String (image.getHeight()) + ")");
            }
            // 描くのに時間がかかる部品 (タブごと。CPU で描く絵に。子の中も 3 段まで)
            const auto profileChildren = [&report] (juce::Component& root, const juce::String& title)
            {
                std::vector<std::pair<double, juce::String>> times;
                std::function<void (juce::Component&, int)> walk = [&] (juce::Component& parent, int depth)
                {
                    for (auto* child : parent.getChildren())
                    {
                        if (! child->isVisible() || child->getWidth() <= 0 || child->getHeight() <= 0)
                            continue;
                        juce::Image image (juce::Image::ARGB, child->getWidth(), child->getHeight(), true, juce::SoftwareImageType());
                        juce::Graphics g (image);
                        const auto t0 = juce::Time::getMillisecondCounterHiRes();
                        child->paintEntireComponent (g, false);
                        const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
                        times.push_back ({ ms, juce::String::repeatedString ("  ", depth) + typeid (*child).name()
                                                   + " '" + child->getName() + "' " + child->getBounds().toString() });
                        if (depth < 2)
                            walk (*child, depth + 1);
                    }
                };
                walk (root, 0);
                std::sort (times.begin(), times.end(), [] (const auto& x, const auto& y) { return x.first > y.first; });
                report << "  -- slowest parts to paint: " << title << "\n";
                for (size_t i = 0; i < juce::jmin ((size_t) 14, times.size()); ++i)
                    report << juce::String (times[i].first, 1).paddedLeft (' ', 10) << " ms    " << times[i].second << "\n";
            };
            for (auto* child : main->getChildren())
                if (auto* list = dynamic_cast<SessionListScreen*> (child))
                {
                    for (const auto tab : { SessionListScreen::Tab::sessions, SessionListScreen::Tab::setlists, SessionListScreen::Tab::free })
                    {
                        list->showTab (tab);
                        main->createComponentSnapshot (main->getLocalBounds());   // 1 回目 (初めての分) は数えない
                        const auto t0 = juce::Time::getMillisecondCounterHiRes();
                        main->createComponentSnapshot (main->getLocalBounds());
                        lap ("  paint whole tab " + juce::String ((int) tab) + ": " + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 1) + " ms");
                        profileChildren (*main, "tab " + juce::String ((int) tab));
                    }
                    list->showTab (SessionListScreen::Tab::sessions);
                }

            const auto icon = Icons::renderAppIcon (256, juce::Colours::orange);
            lap ("app icon 256");
            const auto icon2 = Icons::renderAppIcon (256, juce::Colours::orange);
            lap ("app icon 256 (again)");
            main.reset();
            lap ("MainComponent destructor");
        }
        folder.getChildFile ("setlists-copy").deleteRecursively();
        FreePlayStore::fileOverride() = juce::File();
        lap ("ThemeManager destructor");
    }

    copy.deleteRecursively();
    folder.getChildFile ("known-sessions.json").deleteFile();
    folder.getChildFile ("startup-timing.txt").replaceWithText (report);
    return report;
}

//==============================================================================
// 作者のセッションを全部 (写しで)、本物の練習画面で開いて動かす (2026-12-27)。
// 開く → 描く → メトロノーム → 再生 → 進む・戻る → ループ → 止める → 最後へ・頭へ → タブ → チューナー → 保存 → 閉じる。
// その間ずっと、ギターの入力 (110 Hz のサイン波) を入れてオーディオの処理を動かし (デバイスは開かない。音は出ない)、
// 出力に NaN・無限大が出ないか、メッセージスレッドが止まった長さ、保存できたかを記録する。最後にフリー演奏も同じように動かす
namespace
{
    class OpenAllSessionsTest final : public juce::Timer
    {
    public:
        OpenAllSessionsTest (juce::File outputFolder, bool resaveInNewFormat, std::function<void()> finished)
            : folder (std::move (outputFolder)), onFinished (std::move (finished)),
              properties (tempSettings.getFile(), juce::PropertiesFile::Options()),
              theme (properties), appSettings (properties)
        {
            folder.createDirectory();
            FreePlayStore::fileOverride() = tempFreePlay.getFile();   // 作者の free-play.json には触らない

            copy = folder.getChildFile ("sessions-copy");
            copy.deleteRecursively();
            AppPaths::documentsFolder().getChildFile ("Sessions").copyDirectoryTo (copy);
            store = std::make_unique<SessionStore> (copy, folder.getChildFile ("known-sessions.json"));
            // --new-format: 写しを今の版の形 (VST の状態を最後にまとめて縮めた形) で書き直してから開く (新しい形の読み方を通す)
            if (resaveInNewFormat)
                for (const auto& f : copy.findChildFiles (juce::File::findFiles, false, juce::String ("*") + SessionStore::fileExtension))
                    f.replaceWithText (SafeJson::toString (Session::fromVar (SafeJson::parseFile (f)).toVar()));
            PluginStateCodec::forgetRemembered();   // 開くときは、覚えた結果を使わずに広げる (作者がアプリを起動して開くのと同じ)
            for (const auto& f : copy.findChildFiles (juce::File::findFiles, false, juce::String ("*") + SessionStore::fileExtension))
                ids.add (f.getFileNameWithoutExtension());
            ids.sort (true);
            ids.add ({});   // 最後はフリー演奏

            engine.setGuitarMonitoring (true);   // 練習画面を出しているときと同じ (MainComponent が入れる)
            log << "sessions: " << (ids.size() - 1) << (resaveInNewFormat ? " (resaved in the new format)" : "") << " (copied to " << copy.getFullPathName() << ")\n";
            lastTickMs = juce::Time::getMillisecondCounterHiRes();
            startTimer (20);
        }

        ~OpenAllSessionsTest() override
        {
            stopTimer();
            screen.reset();
            FreePlayStore::fileOverride() = juce::File();
            copy.deleteRecursively();
            folder.getChildFile ("known-sessions.json").deleteFile();
        }

        void timerCallback() override
        {
            const auto now = juce::Time::getMillisecondCounterHiRes();
            maxGapMs = juce::jmax (maxGapMs, now - lastTickMs);   // メッセージスレッドが止まっていた長さ
            lastTickMs = now;

            if (index >= ids.size())
            {
                finish();
                return;
            }

            if (screen == nullptr)
            {
                open();
                return;
            }

            renderAudio();
            const auto stepStart = juce::Time::getMillisecondCounterHiRes();
            step (++tick);
            if (screen != nullptr)
            {
                const auto ms = juce::Time::getMillisecondCounterHiRes() - stepStart;
                if (ms > slowestStepMs)
                {
                    slowestStepMs = ms;
                    slowestStep = tick;
                }
                // 止まっていた長さのうち、いちばん長かったものが、どの段の後か
                if (maxGapMs > stallAtGapMs)
                {
                    stallAtGapMs = maxGapMs;
                    stallAfterStep = tick - 1;
                }
            }
        }

    private:
        void open()
        {
            const auto& id = ids[index];
            const auto start = juce::Time::getMillisecondCounterHiRes();
            Session session;
            SessionOpenContext context;
            if (id.isEmpty())
            {
                session = FreePlayStore::load();
                context = SessionOpenContext::forFreePlay();
                name = "(free play)";
            }
            else
            {
                auto loaded = store->load (id);
                name = id;
                if (! loaded.has_value())
                {
                    log << "LOAD FAILED: " << id << "\n";
                    ++failures;
                    ++index;
                    return;
                }
                session = std::move (*loaded);
                trusted = store->isFromThisPc (session.id);
            }

            kind = juce::String (session.sourceType == SourceType::youtube ? "youtube" : session.sourceType == SourceType::local ? "local" : "none")
                 + " / " + session.tonePresetId + " / tabs " + juce::String ((int) session.tabs.size());
            screen = std::make_unique<SessionScreen> (engine, *store, theme, appSettings, youtube, scoreViewer, session, context);
            screen->setSize (1280, 800);
            openMs = juce::Time::getMillisecondCounterHiRes() - start;
            tick = 0;
            maxGapMs = 0.0;
            slowestStepMs = stallAtGapMs = 0.0;
            slowestStep = stallAfterStep = 0;
            peak = 0.0f;
            finite = true;
        }

        // 1 回 (20 ms) ぶんのオーディオ: 256 サンプル × 4 (48 kHz)
        void renderAudio()
        {
            constexpr double rate = 48000.0;
            constexpr int block = 256;
            for (int b = 0; b < 4; ++b)
            {
                for (int i = 0; i < block; ++i)
                    input[(size_t) i] = 0.2f * (float) std::sin (phase += juce::MathConstants<double>::twoPi * 110.0 / rate);
                output.clear();
                engine.renderBlockForTest (output.getArrayOfWritePointers(), 2, block, rate, input.data());
                for (int ch = 0; ch < 2; ++ch)
                {
                    const auto* data = output.getReadPointer (ch);
                    for (int i = 0; i < block; ++i)
                    {
                        if (! std::isfinite (data[i]))
                            finite = false;
                        else
                            peak = juce::jmax (peak, std::abs (data[i]));
                    }
                }
            }
        }

        void step (int t)
        {
            auto& s = *screen;
            switch (t)
            {
                case 10: s.createComponentSnapshot (s.getLocalBounds()); break;   // 描く (VST はここで作り始める)
                case 15: s.perform (Command::toggleMetronome); break;
                case 20: s.perform (Command::togglePlay); break;
                case 60: s.perform (Command::fastForward); break;
                case 65: s.perform (Command::rewind); break;
                case 70: s.perform (Command::setLoopStart); break;
                case 80: s.perform (Command::setLoopEnd); break;
                case 85: s.perform (Command::toggleLoop); break;
                case 100: s.perform (Command::togglePlay); break;
                case 105: s.perform (Command::goToEnd); break;
                case 108: s.perform (Command::goToStart); break;
                case 110: s.keyPressed (juce::KeyPress (juce::KeyPress::tabKey, juce::ModifierKeys::shiftModifier, 0)); break;   // 次のタブ
                case 112: s.createComponentSnapshot (s.getLocalBounds()); break;
                case 115: s.perform (Command::toggleTuner); break;
                case 120: s.perform (Command::toggleTuner); break;
                case 125: s.perform (Command::toggleLoop); s.perform (Command::toggleMetronome); break;
                case 130: s.perform (Command::save); break;
                case 140: close(); break;
                default: break;
            }
        }

        void close()
        {
            const auto start = juce::Time::getMillisecondCounterHiRes();
            screen.reset();
            const auto closeMs = juce::Time::getMillisecondCounterHiRes() - start;
            if (! finite)
                ++failures;

            log << (finite ? "ok   " : "NaN! ") << name << "\n"
                << "      " << kind << (ids[index].isNotEmpty() ? (trusted ? " / trusted" : " / NOT trusted") : juce::String())
                << " / open " << juce::String (openMs, 1) << " ms / close " << juce::String (closeMs, 1)
                << " ms / longest stall " << juce::String (maxGapMs, 0) << " ms (after step " << stallAfterStep
                << ") / slowest step " << slowestStep << ": " << juce::String (slowestStepMs, 0)
                << " ms / output peak " << juce::String (peak, 3) << "\n";
            ++index;
        }

        void finish()
        {
            // 使い回し用・消す待ちのプラグインが片付くまで待つ (最大 15 秒)
            if (engine.getNumSparePlugins() + engine.getNumRetired() > 0 && waitTicks++ < 750)
            {
                renderAudio();
                return;
            }
            stopTimer();
            log << "spares left " << engine.getNumSparePlugins() << ", retired left " << engine.getNumRetired() << "\n";
            log << (failures == 0 ? "finished: all sessions opened, played and closed without NaN" : "finished with " + juce::String (failures) + " failure(s)") << "\n";
            folder.getChildFile ("open-all-sessions.txt").replaceWithText (log);
            juce::MessageManager::callAsync (onFinished);
        }

        juce::File folder, copy;
        std::function<void()> onFinished;
        const juce::TemporaryFile tempSettings { ".settings" }, tempFreePlay { ".json" };
        juce::PropertiesFile properties;
        ThemeManager theme;
        AppSettings appSettings;
        AudioEngine engine;   // デバイスは開かない (音は出さない)
        YouTubePlayer youtube;
        ScoreViewer scoreViewer;
        std::unique_ptr<SessionStore> store;
        std::unique_ptr<SessionScreen> screen;
        juce::StringArray ids;
        int index = 0, tick = 0, failures = 0, waitTicks = 0;
        juce::String name, kind, log;
        bool trusted = false, finite = true;
        double openMs = 0.0, maxGapMs = 0.0, lastTickMs = 0.0, phase = 0.0, slowestStepMs = 0.0, stallAtGapMs = 0.0;
        int slowestStep = 0, stallAfterStep = 0;
        float peak = 0.0f;
        std::array<float, 256> input {};
        juce::AudioBuffer<float> output { 2, 256 };
    };
}

std::unique_ptr<juce::Timer> DevAudioCheck::startOpenAllSessionsTest (const juce::String& commandLine, std::function<void()> onFinished)
{
    return std::make_unique<OpenAllSessionsTest> (juce::File (argumentAfter (commandLine, openAllSessionsFlag)),
                                                  commandLine.contains ("--new-format"), std::move (onFinished));
}
#endif
