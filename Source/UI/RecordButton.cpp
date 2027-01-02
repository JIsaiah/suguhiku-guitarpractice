#include "RecordButton.h"
#include "../AppLog.h"
#include "../AppSettings.h"
#include "../Audio/AudioEngine.h"
#include "../Theme/Palette.h"

namespace
{
    // 録音中の赤。どのテーマでも「録音中」と分かるよう、テーマの色ではなく決まった赤にする
    constexpr float iconScaleToMatch = 0.5f;   // 練習画面の上の帯のほかのアイコン (setIconScale (0.5f)) と同じ

    const juce::Colour recordingRed (0xffe5484d);   // design-ok: 録音中の印は、テーマに関係なく赤 (作者の指示)

    // 保存の画面は、ボタン (画面) が消えても開いたままにできるよう、ここで持つ
    std::unique_ptr<juce::FileChooser>& saveChooser()
    {
        static std::unique_ptr<juce::FileChooser> chooser;
        return chooser;
    }

    juce::File temporaryRecordingFile()
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getNonexistentChildFile ("suguhiku-recording", ".wav", false);
    }

    juce::File& currentTemporaryFile()
    {
        static juce::File file;   // 今録音している (か保存を待っている) 一時ファイル
        return file;
    }

    juce::String defaultName()
    {
        return "録音 "_jp + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S") + ".wav";
    }

    juce::File defaultFolder()
    {
        auto folder = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        if (! folder.isDirectory())
            folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        return folder;
    }

    // 録音したファイル (一時フォルダ) を、選んでもらった場所に移す。選ばなければ消す
    void askWhereToSave (const juce::File& recorded)
    {
        // アプリを閉じている途中: 画面を出せないので、ミュージックのフォルダーに保存する
        if (juce::MessageManager::getInstance()->hasStopMessageBeenSent())
        {
            const auto target = defaultFolder().getNonexistentChildFile (defaultName().upToLastOccurrenceOf (".", false, false), ".wav", false);
            const bool moved = recorded.moveFileTo (target) || (recorded.copyFileTo (target) && recorded.deleteFile());
            AppLog::write ((moved ? "録音を自動で保存した (アプリを閉じた): "_jp : "録音を保存できなかった: "_jp) + target.getFullPathName());
            return;
        }

        if (saveChooser() != nullptr)
            return;   // もう聞いている (ほとんど起きない)

        const auto name = defaultName();
        const auto folder = defaultFolder();

        saveChooser() = std::make_unique<juce::FileChooser> ("録音を保存"_jp, folder.getChildFile (name), "*.wav");
        saveChooser()->launchAsync (juce::FileBrowserComponent::saveMode
                                        | juce::FileBrowserComponent::canSelectFiles
                                        | juce::FileBrowserComponent::warnAboutOverwriting,
                                    [recorded] (const juce::FileChooser& chooser)
        {
            auto target = chooser.getResult();
            if (target == juce::File())
            {
                recorded.deleteFile();
                AppLog::write ("録音: 保存しなかった (一時ファイルを消した)"_jp);
            }
            else
            {
                if (! target.hasFileExtension ("wav"))
                    target = target.withFileExtension ("wav");
                target.deleteFile();
                const bool moved = recorded.moveFileTo (target) || (recorded.copyFileTo (target) && recorded.deleteFile());
                AppLog::write ((moved ? "録音を保存した: "_jp : "録音を保存できなかった: "_jp) + target.getFullPathName());
                if (! moved)
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "録音"_jp,
                                                            "録音を保存できませんでした。\n録音は次の場所に残っています:\n"_jp
                                                                + recorded.getFullPathName());
            }

            // launchAsync の中で自分を消さないよう、あとで消す
            juce::MessageManager::callAsync ([] { saveChooser().reset(); });
        });
    }
}

RecordButton::RecordButton (AudioEngine& e, AppSettings& s)
    : IconButton (Icons::record), engine (e), settings (s)
{
    setIconScale (iconScaleToMatch);   // 音叉・保存・歯車と同じ大きさ (作者の指示)
    setFrameless (true);
    setTooltip ("録音 (右クリックでメトロノームの音を入れるか選べます)"_jp);
    engine.setRecordMetronome (settings.getRecordMetronome());
    wasRecording = engine.isRecording();
    startTimerHz (4);   // ほかの画面で録音を始めた・やめたのを、見た目に写す
}

RecordButton::~RecordButton()
{
    stopTimer();

    // 練習画面を閉じた: 録音も終える (作者の指示 2027-01-02)
    if (! snapshot && engine.isRecording())
        stopAndSave();
}

void RecordButton::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        showMenu();
        return;   // 右クリックでは押したことにしない
    }
    IconButton::mouseDown (e);
}

void RecordButton::showMenu()
{
    const bool include = settings.getRecordMetronome();
    juce::PopupMenu menu;
    menu.addSectionHeader ("録音"_jp);
    menu.addItem (1, "メトロノームの音も録音する"_jp, true, include);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                        [safe = juce::Component::SafePointer (this)] (int result)
    {
        if (safe == nullptr || result != 1)
            return;
        const bool next = ! safe->settings.getRecordMetronome();
        safe->settings.setRecordMetronome (next);
        safe->engine.setRecordMetronome (next);   // 録音中でも、ここから変わる
    });
}

void RecordButton::clicked()
{
    if (engine.isRecording())
    {
        stopAndSave();
        return;
    }

    if (countdownLeft > 0)
    {
        countdownLeft = 0;   // 数えている間に押すと取りやめ
        startTimerHz (4);
        repaint();
        return;
    }

    if (saveChooser() != nullptr)
        return;   // 前の録音の保存先を選んでいる間は始めない

    const auto seconds = settings.getPreStartDelaySeconds();
    if (seconds <= 0)
    {
        startRecordingNow();
        return;
    }

    countdownLeft = seconds;
    nextTickMs = juce::Time::getMillisecondCounter() + 1000;
    startTimerHz (30);
    repaint();
}

void RecordButton::startRecordingNow()
{
    countdownLeft = 0;
    const auto file = temporaryRecordingFile();
    juce::String error;
    if (! engine.startRecording (file, error))
    {
        AppLog::write ("録音を始められなかった: "_jp + error);
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "録音"_jp, error);
        startTimerHz (4);
        repaint();
        return;
    }
    currentTemporaryFile() = file;
    wasRecording = true;
    AppLog::write ("録音を始めた (メトロノーム: "_jp + (settings.getRecordMetronome() ? "入れる"_jp : "入れない"_jp)
                   + "、YouTube・タブ譜の音: "_jp
                   + (engine.isRecordingWebAudio() ? "入れる"_jp : "入れられない ("_jp + engine.getWebAudioError() + ")") + ")");
    startTimerHz (30);
    repaint();
}

void RecordButton::stopAndSave()
{
    const auto seconds = engine.getRecordedSeconds();
    engine.stopRecording();
    wasRecording = false;
    startTimerHz (4);
    repaint();

    const auto file = currentTemporaryFile();
    currentTemporaryFile() = juce::File();
    AppLog::write ("録音をやめた (" + juce::String (seconds, 1) + " 秒)"_jp);
    if (file.existsAsFile())
        askWhereToSave (file);
}

void RecordButton::timerCallback()
{
    if (countdownLeft > 0)
    {
        if ((juce::int32) (juce::Time::getMillisecondCounter() - nextTickMs) >= 0)
        {
            nextTickMs += 1000;
            if (--countdownLeft == 0)
                startRecordingNow();
            repaint();
        }
        return;
    }

    const bool recording = engine.isRecording();
    if (recording != wasRecording)
    {
        wasRecording = recording;
        startTimerHz (recording ? 30 : 4);
    }
    if (recording)
        repaint();   // 赤の濃さをゆっくり変える
    else if (isTimerRunning() && getTimerInterval() < 100)
        startTimerHz (4);
}

void RecordButton::showStateForSnapshot (int countdown, bool recording, float pulse)
{
    stopTimer();
    snapshot = true;
    countdownLeft = countdown;
    snapshotRecording = recording;
    snapshotPulse = pulse;
    repaint();
}

void RecordButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    const bool recording = snapshot ? snapshotRecording : engine.isRecording();

    if (countdownLeft > 0)
    {
        // 数えている間は、アイコンの代わりに残りの秒数 (アクセントの色)
        auto font = getLookAndFeel().getTextButtonFont (*this, getHeight());
        font = font.withHeight ((float) getHeight() * iconScaleToMatch * 0.9f).boldened();
        g.setFont (font);
        g.setColour (findColour (ThemeColourIds::accent));
        g.drawText (juce::String (countdownLeft), getLocalBounds(), juce::Justification::centred, false);
        return;
    }

    if (! recording)
    {
        IconButton::paintButton (g, highlighted, down);
        return;
    }

    // 録音中: 赤。1.6 秒で濃い → 薄い → 濃い
    float pulse = snapshotPulse;
    if (! snapshot)
    {
        const auto phase = (double) (juce::Time::getMillisecondCounter() % 1600) / 1600.0;
        pulse = (float) (0.5 + 0.5 * std::cos (phase * juce::MathConstants<double>::twoPi));
    }
    const auto alpha = 0.3f + 0.7f * pulse;
    const auto size = (float) getHeight() * iconScaleToMatch;
    const auto area = getLocalBounds().toFloat().withSizeKeepingCentre (size, size);
    Icons::draw (g, Icons::record, area, recordingRed.withAlpha (alpha));
}
