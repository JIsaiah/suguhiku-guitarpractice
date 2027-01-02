#include "RecordingSaveDialog.h"
#include "../AppLog.h"
#include "../AppSettings.h"
#include "../Audio/AudioEngine.h"
#include "../Platform/AudioExport.h"
#include "../Text.h"
#include "../Theme/DeathMetalLookAndFeel.h"
#include "DesignTokens.h"

namespace
{
    constexpr int padding = DesignTokens::Space::xl;
    constexpr int titleHeight = 28;
    constexpr int headingHeight = 20;
    constexpr int rowHeight = DesignTokens::Size::controlMedium;
    constexpr int buttonHeight = 36;

    // 「1:05.3」の形
    juce::String formatClock (double seconds)
    {
        seconds = juce::jmax (0.0, seconds);
        const auto minutes = (int) (seconds / 60.0);
        const auto rest = seconds - minutes * 60.0;
        return juce::String (minutes) + ":" + juce::String (rest, 1).paddedLeft ('0', 4);
    }

    juce::File defaultFolderFor (AppSettings& settings)
    {
        const juce::File saved (settings.getRecordFolder());
        if (settings.getRecordFolder().isNotEmpty() && saved.isDirectory())
            return saved;
        return AudioExport::downloadsFolder();
    }
}

//==============================================================================
// 波形・再生位置・トリムのつまみ
class RecordingSaveDialog::Waveform final : public juce::Component
{
public:
    std::function<void (double start, double end)> onTrimChanged;
    std::function<void()> onScrubStart, onScrubEnd;
    std::function<void (double seconds)> onScrub;

    void setAudio (const juce::AudioBuffer<float>& buffer, double rate)
    {
        lengthSeconds = buffer.getNumSamples() / rate;
        // 波形は 1200 本の縦線 (最小・最大) にまとめておき、描くときに幅へ縮める
        constexpr int bins = 1200;
        peaks.assign ((size_t) bins, { 0.0f, 0.0f });
        const auto total = buffer.getNumSamples();
        for (int b = 0; b < bins && total > 0; ++b)
        {
            const auto from = (int) ((juce::int64) total * b / bins);
            const auto to = juce::jmax (from + 1, (int) ((juce::int64) total * (b + 1) / bins));
            float low = 0.0f, high = 0.0f;
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            {
                const auto range = juce::FloatVectorOperations::findMinAndMax (buffer.getReadPointer (ch, from), juce::jmin (to, total) - from);
                low = juce::jmin (low, range.getStart());
                high = juce::jmax (high, range.getEnd());
            }
            peaks[(size_t) b] = { low, high };
        }
        repaint();
    }

    void setState (double position, double start, double end)
    {
        if (position == playhead && start == trimStart && end == trimEnd)
            return;
        playhead = position;
        trimStart = start;
        trimEnd = end;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (findColour (juce::TextButton::buttonColourId));
        g.fillRoundedRectangle (bounds, (float) DesignTokens::Radius::sm);

        const auto wave = waveArea();
        const auto text = findColour (juce::Label::textColourId);
        const auto muted = findColour (ThemeColourIds::textMuted);
        const auto accent = findColour (ThemeColourIds::accent);
        const auto startX = xFor (trimStart), endX = xFor (trimEnd);

        // 波形 (切る範囲の外は薄く)
        const auto midY = wave.getCentreY();
        const auto halfHeight = wave.getHeight() * 0.5f;
        const auto width = juce::jmax (1, (int) wave.getWidth());
        for (int x = 0; x < width && ! peaks.empty(); ++x)
        {
            const auto from = (size_t) ((juce::int64) peaks.size() * x / width);
            const auto to = juce::jmax (from + 1, (size_t) ((juce::int64) peaks.size() * (x + 1) / width));
            float low = 0.0f, high = 0.0f;
            for (auto i = from; i < juce::jmin (to, peaks.size()); ++i)
            {
                low = juce::jmin (low, peaks[i].first);
                high = juce::jmax (high, peaks[i].second);
            }
            const auto px = wave.getX() + (float) x;
            g.setColour (px >= startX && px <= endX ? text.withAlpha (0.8f) : muted.withAlpha (0.35f));
            g.fillRect (px, midY - high * halfHeight, 1.0f, juce::jmax (1.0f, (high - low) * halfHeight));
        }

        // 切る範囲の外を暗く
        g.setColour (findColour (ThemeColourIds::panel).withAlpha (0.45f));
        g.fillRect (juce::Rectangle<float> (wave.getX(), bounds.getY(), startX - wave.getX(), bounds.getHeight()));
        g.fillRect (juce::Rectangle<float> (endX, bounds.getY(), wave.getRight() - endX, bounds.getHeight()));

        // トリムのつまみ (縦線と、上下の小さな取っ手)
        for (const auto x : { startX, endX })
        {
            g.setColour (accent);
            g.fillRect (x - 1.0f, bounds.getY(), 2.0f, bounds.getHeight());
            const auto tab = juce::Rectangle<float> ((float) handleWidth, (float) handleWidth * 1.5f);
            g.fillRoundedRectangle (tab.withCentre ({ x, bounds.getY() + tab.getHeight() * 0.5f }), 2.0f);
            g.fillRoundedRectangle (tab.withCentre ({ x, bounds.getBottom() - tab.getHeight() * 0.5f }), 2.0f);
        }

        // 再生位置
        g.setColour (text);
        g.fillRect (xFor (playhead) - 1.0f, bounds.getY() + 4.0f, 2.0f, bounds.getHeight() - 8.0f);
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        setMouseCursor (handleAt (e.position.x) != Drag::none ? juce::MouseCursor::LeftRightResizeCursor
                                                             : juce::MouseCursor::PointingHandCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = handleAt (e.position.x);
        if (drag == Drag::none)
        {
            drag = Drag::scrub;
            if (onScrubStart != nullptr) onScrubStart();
        }
        mouseDrag (e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto seconds = secondsAt (e.position.x);
        constexpr double minimumLength = 0.2;
        if (drag == Drag::start && onTrimChanged != nullptr)
            onTrimChanged (juce::jlimit (0.0, trimEnd - minimumLength, seconds), trimEnd);
        else if (drag == Drag::end && onTrimChanged != nullptr)
            onTrimChanged (trimStart, juce::jlimit (trimStart + minimumLength, lengthSeconds, seconds));
        else if (drag == Drag::scrub && onScrub != nullptr)
            onScrub (juce::jlimit (trimStart, trimEnd, seconds));
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (drag == Drag::scrub && onScrubEnd != nullptr)
            onScrubEnd();
        drag = Drag::none;
    }

private:
    enum class Drag { none, start, end, scrub };

    // 波形を描く所 (つまみの取っ手がはみ出さないよう、左右を少しあける)
    juce::Rectangle<float> waveArea() const { return getLocalBounds().toFloat().reduced ((float) handleWidth, (float) DesignTokens::Space::md); }
    float xFor (double seconds) const
    {
        const auto wave = waveArea();
        return wave.getX() + (float) (lengthSeconds > 0.0 ? seconds / lengthSeconds : 0.0) * wave.getWidth();
    }
    double secondsAt (float x) const
    {
        const auto wave = waveArea();
        return juce::jlimit (0.0, lengthSeconds, (double) ((x - wave.getX()) / juce::jmax (1.0f, wave.getWidth())) * lengthSeconds);
    }
    Drag handleAt (float x) const
    {
        constexpr float reach = 8.0f;
        const auto toStart = std::abs (x - xFor (trimStart)), toEnd = std::abs (x - xFor (trimEnd));
        if (juce::jmin (toStart, toEnd) > reach)
            return Drag::none;
        return toStart <= toEnd ? Drag::start : Drag::end;
    }

    static constexpr int handleWidth = 8;
    std::vector<std::pair<float, float>> peaks;
    double lengthSeconds = 0.0, playhead = 0.0, trimStart = 0.0, trimEnd = 0.0;
    Drag drag = Drag::none;
};

//==============================================================================
void RecordingSaveDialog::show (AudioEngine& engine, AppSettings& settings, const juce::File& recordedFile)
{
    auto* dialog = new RecordingSaveDialog (engine, settings, recordedFile);
    dialog->showOver (nullptr, nullptr, true);
    dialog->nameEditor.grabKeyboardFocus();
    dialog->nameEditor.selectAll();
}

RecordingSaveDialog::RecordingSaveDialog (AudioEngine& e, AppSettings& s, const juce::File& file)
    : engine (e), settings (s), recorded (file), playButton (Icons::play)
{
    // 録った音を読み込む (試聴・波形・書き出しに使う)
    juce::WavAudioFormat wav;
    if (auto stream = file.createInputStream())
        if (std::unique_ptr<juce::AudioFormatReader> reader { wav.createReaderFor (stream.release(), true) })
        {
            sampleRate = reader->sampleRate;
            audio = std::make_shared<juce::AudioBuffer<float>> (2, (int) reader->lengthInSamples);
            reader->read (audio.get(), 0, (int) reader->lengthInSamples, 0, true, true);
        }
    if (audio == nullptr)
        audio = std::make_shared<juce::AudioBuffer<float>> (2, 1);
    lengthSeconds = audio->getNumSamples() / sampleRate;
    trimEnd = lengthSeconds;
    engine.setPreviewAudio (audio, sampleRate);
    engine.setPreviewRange (trimStart, trimEnd);

    waveform = std::make_unique<Waveform>();
    waveform->setAudio (*audio, sampleRate);
    waveform->onTrimChanged = [this] (double start, double end) { setTrim (start, end); };
    waveform->onScrubStart = [this]
    {
        scrubWasPlaying = engine.isPreviewPlaying();
        engine.setPreviewPlaying (true);   // ドラッグの間は、止めていても鳴らす
    };
    waveform->onScrub = [this] (double seconds) { engine.seekPreview (seconds); timerCallback(); };
    waveform->onScrubEnd = [this] { engine.setPreviewPlaying (scrubWasPlaying); };
    addAndMakeVisible (*waveform);

    playButton.setFrameless (false);
    playButton.setIconScale (0.45f);
    playButton.setTooltip ("試聴 (Space)"_jp);
    playButton.onClick = [this] { togglePreview(); };
    addAndMakeVisible (playButton);

    const auto labelFont = AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label));
    for (auto* label : { &timeLabel, &trimLabel, &nameLabel, &formatLabel, &folderHeading, &folderLabel, &extensionLabel, &errorLabel })
    {
        label->setFont (labelFont);
        addAndMakeVisible (*label);
    }
    trimLabel.setJustificationType (juce::Justification::centredRight);
    nameLabel.setText ("ファイル名"_jp, juce::dontSendNotification);
    formatLabel.setText ("形式"_jp, juce::dontSendNotification);
    folderHeading.setText ("保存先"_jp, juce::dontSendNotification);
    folderLabel.setMinimumHorizontalScale (1.0f);

    nameEditor.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::body)));
    nameEditor.setJustification (juce::Justification::centredLeft);
    nameEditor.setText ("録音 "_jp + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"), false);
    nameEditor.onReturnKey = [this] { save (false); };
    nameEditor.onEscapeKey = [this] { confirmDiscard(); };
    nameEditor.onTextChange = [this] { errorLabel.setText ({}, juce::dontSendNotification); };
    addAndMakeVisible (nameEditor);

    for (auto* b : { &wavButton, &mp3Button })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1);
        addAndMakeVisible (*b);
    }
    wavButton.onClick = [this] { if (wavButton.getToggleState()) updateFormat ("wav"); };
    mp3Button.onClick = [this] { if (mp3Button.getToggleState()) updateFormat ("mp3"); };

    folderButton.setButtonText ("変更…"_jp);
    folderButton.onClick = [this] { chooseFolder(); };
    saveButton.setButtonText ("保存"_jp);
    saveButton.onClick = [this] { save (false); };
    discardButton.setButtonText ("破棄"_jp);
    discardButton.onClick = [this] { confirmDiscard(); };
    for (auto* b : { &folderButton, &saveButton, &discardButton })
        addAndMakeVisible (*b);

    folder = defaultFolderFor (settings);
    updateFormat (settings.getRecordFormat());
    updateTexts();
    startTimerHz (30);
}

RecordingSaveDialog::~RecordingSaveDialog()
{
    stopTimer();
    engine.setPreviewAudio (nullptr, 48000.0);

    // 保存も破棄もせずに消えた (アプリを閉じた): 録音を失くさないよう、ミュージックに wav のまま残す
    if (! finished && recorded.existsAsFile())
    {
        auto music = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        const auto target = music.getNonexistentChildFile (nameEditor.getText().trim().isNotEmpty()
                                                               ? juce::File::createLegalFileName (nameEditor.getText().trim())
                                                               : juce::String ("recording"), ".wav", false);
        const bool moved = recorded.moveFileTo (target) || (recorded.copyFileTo (target) && recorded.deleteFile());
        AppLog::write ((moved ? "録音を自動で保存した (保存の画面のまま閉じた): "_jp : "録音を保存できなかった: "_jp) + target.getFullPathName());
    }
}

//==============================================================================
static int dialogContentHeight()
{
    return padding + titleHeight
         + DesignTokens::Space::md + 112                                   // 波形
         + DesignTokens::Space::sm + rowHeight                             // ▶・時間
         + (DesignTokens::Space::lg + headingHeight + rowHeight) * 3       // ファイル名・形式・保存先
         + 28                                                              // 知らせ
         + buttonHeight + padding;
}

juce::Rectangle<int> RecordingSaveDialog::getBox() const
{
    const auto width = juce::jmin (boxWidth, getWidth() - 40);
    const auto height = juce::jmin (dialogContentHeight(), getHeight() - 40);
    return getLocalBounds().withSizeKeepingCentre (width, height);
}

void RecordingSaveDialog::layoutBox (juce::Rectangle<int> box)
{
    auto area = box.reduced (padding);
    area.removeFromTop (titleHeight);

    area.removeFromTop (DesignTokens::Space::md);
    waveform->setBounds (area.removeFromTop (waveformHeight));

    area.removeFromTop (DesignTokens::Space::sm);
    {
        auto row = area.removeFromTop (rowHeight);
        playButton.setBounds (row.removeFromLeft (rowHeight));
        row.removeFromLeft (DesignTokens::Space::sm);
        timeLabel.setBounds (row.removeFromLeft (160));
        trimLabel.setBounds (row);
    }

    const auto field = [&] (juce::Label& heading)
    {
        area.removeFromTop (DesignTokens::Space::lg);
        heading.setBounds (area.removeFromTop (headingHeight));
        return area.removeFromTop (rowHeight);
    };

    {
        auto row = field (nameLabel);
        extensionLabel.setBounds (row.removeFromRight (48));
        nameEditor.setBounds (row);
    }
    {
        auto row = field (formatLabel);
        wavButton.setBounds (row.removeFromLeft (80));
        row.removeFromLeft (DesignTokens::Space::sm);
        mp3Button.setBounds (row.removeFromLeft (80));
    }
    {
        auto row = field (folderHeading);
        folderButton.setBounds (row.removeFromRight (80));
        row.removeFromRight (DesignTokens::Space::sm);
        folderLabel.setBounds (row);
    }

    errorLabel.setBounds (area.removeFromTop (28));
    auto buttons = area.removeFromBottom (buttonHeight);
    saveButton.setBounds (buttons.removeFromRight (96));
    buttons.removeFromRight (DesignTokens::Space::sm);
    discardButton.setBounds (buttons.removeFromRight (96));
}

void RecordingSaveDialog::paint (juce::Graphics& g)
{
    AppOverlay::paint (g);
    auto area = getShownBox().reduced (padding);
    g.setColour (findColour (juce::Label::textColourId));
    g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::subtitle, juce::Font::bold)));
    g.drawText ("録音を保存"_jp, area.removeFromTop (titleHeight), juce::Justification::centredLeft, true);
}

//==============================================================================
void RecordingSaveDialog::timerCallback()
{
    const bool playing = engine.isPreviewPlaying();
    playButton.setIcon (playing ? Icons::pause : Icons::play);
    waveform->setState (engine.getPreviewPosition(), trimStart, trimEnd);
    timeLabel.setText (formatClock (engine.getPreviewPosition()) + " / " + formatClock (lengthSeconds), juce::dontSendNotification);
}

void RecordingSaveDialog::setStateForSnapshot (double position, double start, double end)
{
    stopTimer();
    finished = true;   // 開発用の写し: 消えるときに自動で保存しない
    setTrim (start, end);
    engine.seekPreview (position);
    waveform->setState (position, trimStart, trimEnd);
    timeLabel.setText (formatClock (position) + " / " + formatClock (lengthSeconds), juce::dontSendNotification);
}

void RecordingSaveDialog::togglePreview()
{
    if (engine.isPreviewPlaying())
    {
        engine.setPreviewPlaying (false);
        return;
    }
    // 最後まで聞いた・範囲の外なら、切る範囲の頭から
    const auto position = engine.getPreviewPosition();
    if (position < trimStart || position >= trimEnd - 0.02)
        engine.seekPreview (trimStart);
    engine.setPreviewPlaying (true);
}

void RecordingSaveDialog::setTrim (double start, double end)
{
    trimStart = juce::jlimit (0.0, lengthSeconds, start);
    trimEnd = juce::jlimit (trimStart, lengthSeconds, end);
    engine.setPreviewRange (trimStart, trimEnd);

    // 再生位置が範囲の外に出たら、範囲の中へ
    const auto position = engine.getPreviewPosition();
    if (position < trimStart || position > trimEnd)
        engine.seekPreview (juce::jlimit (trimStart, trimEnd, position));
    updateTexts();
    timerCallback();
}

void RecordingSaveDialog::updateTexts()
{
    const bool trimmed = trimStart > 0.0 || trimEnd < lengthSeconds;
    trimLabel.setText (trimmed ? formatClock (trimStart) + " – " + formatClock (trimEnd) + "（"_jp + formatClock (trimEnd - trimStart) + "）"_jp
                               : "端のつまみで始まり・終わりを切れます"_jp,
                       juce::dontSendNotification);
    trimLabel.setColour (juce::Label::textColourId, findColour (trimmed ? juce::Label::textColourId : ThemeColourIds::textMuted));
    folderLabel.setText (folder.getFullPathName(), juce::dontSendNotification);
    folderLabel.setTooltip (folder.getFullPathName());
    extensionLabel.setText ("." + format, juce::dontSendNotification);
}

void RecordingSaveDialog::updateFormat (const juce::String& newFormat)
{
    format = newFormat == "mp3" ? "mp3" : "wav";
    wavButton.setToggleState (format == "wav", juce::dontSendNotification);
    mp3Button.setToggleState (format == "mp3", juce::dontSendNotification);
    updateTexts();
}

void RecordingSaveDialog::chooseFolder()
{
    folderChooser = std::make_unique<juce::FileChooser> ("保存先のフォルダー"_jp, folder);
    folderChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                [safe = juce::Component::SafePointer (this)] (const juce::FileChooser& chooser)
    {
        if (safe == nullptr)
            return;
        if (const auto chosen = chooser.getResult(); chosen.isDirectory())
        {
            safe->folder = chosen;
            safe->updateTexts();
        }
        safe->grabKeyboardFocus();
    });
}

juce::File RecordingSaveDialog::targetFile() const
{
    return folder.getChildFile (juce::File::createLegalFileName (nameEditor.getText().trim()) + "." + format);
}

void RecordingSaveDialog::save (bool overwrite)
{
    if (juce::File::createLegalFileName (nameEditor.getText().trim()).isEmpty())
    {
        errorLabel.setText ("ファイル名を入れてください"_jp, juce::dontSendNotification);
        return;
    }
    if (! folder.isDirectory() && ! folder.createDirectory())
    {
        errorLabel.setText ("保存先のフォルダーがありません"_jp, juce::dontSendNotification);
        return;
    }

    const auto target = targetFile();
    if (target.existsAsFile() && ! overwrite)
    {
        AppDialog::showAsync (juce::MessageBoxOptions()
                                  .withTitle ("録音を保存"_jp)
                                  .withMessage ("同じ名前のファイルがあります。置き換えますか？\n"_jp + target.getFileName())
                                  .withButton ("置き換える"_jp)
                                  .withButton ("キャンセル"_jp),
                              [safe = juce::Component::SafePointer (this)] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->save (true);
        });
        return;
    }

    engine.setPreviewPlaying (false);
    const auto start = juce::jlimit (0, audio->getNumSamples(), (int) std::round (trimStart * sampleRate));
    const auto end = juce::jlimit (start, audio->getNumSamples(), (int) std::round (trimEnd * sampleRate));
    juce::String error;
    const bool ok = format == "mp3" ? AudioExport::writeMp3 (*audio, start, end - start, sampleRate, target, error)
                                    : AudioExport::writeWav (*audio, start, end - start, sampleRate, target, error);
    if (! ok)
    {
        errorLabel.setText (error, juce::dontSendNotification);
        AppLog::write ("録音を保存できなかった: "_jp + error);
        return;
    }

    AppLog::write ("録音を保存した: "_jp + target.getFullPathName() + " (" + juce::String (trimEnd - trimStart, 1) + " 秒)"_jp);
    settings.setRecordFolder (folder.getFullPathName());
    settings.setRecordFormat (format);
    recorded.deleteFile();
    finish();
}

void RecordingSaveDialog::confirmDiscard()
{
    AppDialog::showAsync (juce::MessageBoxOptions()
                              .withTitle ("録音を破棄"_jp)
                              .withMessage ("この録音を保存せずに消しますか？"_jp)
                              .withButton ("破棄"_jp)
                              .withButton ("キャンセル"_jp),
                          [safe = juce::Component::SafePointer (this)] (int result)
    {
        if (safe == nullptr || result != 1)
            return;
        safe->recorded.deleteFile();
        AppLog::write ("録音を破棄した"_jp);
        safe->finish();
    });
}

void RecordingSaveDialog::finish()
{
    finished = true;
    engine.setPreviewAudio (nullptr, 48000.0);
    exitModalState (0);   // deleteWhenDismissed なので、このあと消える
}

bool RecordingSaveDialog::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)   { confirmDiscard(); return true; }
    if (key == juce::KeyPress::returnKey)   { save (false); return true; }
    if (key == juce::KeyPress::spaceKey)    { togglePreview(); return true; }
    return true;   // 後ろの画面にキーを渡さない
}
