#include "SessionSetupScreen.h"
#include "AppDialog.h"
#include "../Theme/DeathMetalLookAndFeel.h"
#include "../Model/YouTubeUrl.h"
#include "../Text.h"

namespace
{
    bool looksLikeYouTubeUrl (const juce::String& text)
    {
        // 動画 ID を取り出せる URL だけを受け付ける (再生時に ID が必要なため)
        return YouTubeUrl::extractVideoId (text).isNotEmpty();
    }
}

SessionSetupScreen::SessionSetupScreen (ScoreViewer& reader)
    : scoreReader (reader)
{
    // 左の項目には番号を付けない (作者の指示)
    titleLabel.setText ("曲名"_jp, juce::dontSendNotification);
    sourceLabel.setText ("音源"_jp, juce::dontSendNotification);
    scoreLabel.setText ("タブ譜"_jp, juce::dontSendNotification);
    bpmLabel.setText ("BPM", juce::dontSendNotification);
    artistLabel.setText ("アーティスト"_jp, juce::dontSendNotification);
    tuningLabel.setText ("チューニング"_jp, juce::dontSendNotification);
    for (auto* label : { &titleLabel, &artistLabel, &sourceLabel, &scoreLabel, &bpmLabel, &tuningLabel,
                         &sourceValue, &scoreValue, &bpmNote })
        addAndMakeVisible (label);

    // 入力欄の中の案内と補足の文字は、テーマの「補助の文字」の色 (固定のグレーだと、ライトテーマで薄すぎる)
    const auto muted = findColour (ThemeColourIds::textMuted);
    titleEditor.setTextToShowWhenEmpty ("必須。音源やタブ譜を選ぶと自動で入ります"_jp, muted);
    titleEditor.onTextChange = [this] { session.title = titleEditor.getText().trim(); updateState(); };
    artistEditor.setTextToShowWhenEmpty ("タブ譜に書かれていれば自動で入ります"_jp, muted);
    artistEditor.onTextChange = [this] { session.artist = artistEditor.getText().trim(); };
    tuningEditor.setTextToShowWhenEmpty ("例: E Standard、Drop D。タブ譜から自動で入ります"_jp, muted);
    tuningEditor.onTextChange = [this] { session.tuning = tuningEditor.getText().trim(); };
    for (auto* editor : { &titleEditor, &artistEditor, &tuningEditor })
    {
        editor->setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::body)));   // 決めないと JUCE の既定 (小さい) になる
        editor->setJustification (juce::Justification::centredLeft);   // 文字を高さの真ん中に (ほかの入力画面と同じ)
        editor->onEscapeKey = [this] { if (onCancel != nullptr) onCancel(); };   // Esc で閉じる (入力欄がキーを受け取るため)
        editor->onReturnKey = [this] { if (startButton.isEnabled()) startButton.triggerClick(); };   // Enter で始める
        addAndMakeVisible (editor);
    }
    sourceValue.setMinimumHorizontalScale (1.0f);
    scoreValue.setMinimumHorizontalScale (1.0f);

    sourceFileButton.setButtonText ("ファイルを選ぶ…"_jp);
    youtubeButton.setButtonText ("YouTube の URL を貼り付け"_jp);
    scoreFileButton.setButtonText ("ファイルを選ぶ…"_jp);
    scoreClearButton.setButtonText ("なし"_jp);
    sourceFileButton.onClick = [this] { chooseSourceFile(); };
    youtubeButton.onClick = [this] { pasteYouTubeUrl(); };
    scoreFileButton.onClick = [this] { chooseScoreFile(); };
    scoreClearButton.onClick = [this]
    {
        session.tabs = { Session::ScoreTab() };   // タブ譜のタブを、空のタブ 1 つに戻す
        session.activeTab = 0;
        bpmNote.setText ({}, juce::dontSendNotification);
        updateState();
    };
    for (auto* button : { &sourceFileButton, &youtubeButton, &scoreFileButton, &scoreClearButton })
        addAndMakeVisible (button);

    bpmSlider.setRange (Session::minBpm, Session::maxBpm, 1.0);
    bpmSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    bpmSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 32);
    // 数字の欄も、曲名などの入力欄と同じ大きさの字にする (手入力できる所の見た目をそろえる。作者の指示 2027-01-02)
    bpmSlider.getProperties().set ("valueFontHeight", DesignTokens::FontSize::body);
    bpmSlider.onValueChange = [this]
    {
        session.bpm = bpmSlider.getValue();
        session.tempoOrigin = TempoOrigin::manual;
        bpmNote.setText ({}, juce::dontSendNotification);
    };
    bpmNote.setColour (juce::Label::textColourId, muted);
    addAndMakeVisible (bpmSlider);

    tapButton.setButtonText ("TAP");
    tapButton.onClick = [this] { tap(); };
    addAndMakeVisible (tapButton);

    cancelButton.setButtonText ("キャンセル"_jp);
    startButton.setButtonText ("練習を始める"_jp);
    cancelButton.onClick = [this] { if (onCancel != nullptr) onCancel(); };
    startButton.onClick = [this]
    {
        if (onStart == nullptr)
            return;

        // 左の大きな枠は、入れたものに合わせる (作者の指示 2026-12-21): タブ譜があればタブ譜、
        // タブ譜が無く音源 (YouTube の URL・ファイル) だけなら音源 (「＋ タブ譜を選択」ではなく)
        auto created = session;
        created.videoInMainArea = ! created.hasAnyScore() && created.sourceType != SourceType::none;
        onStart (created);
    };
    addAndMakeVisible (cancelButton);
    addAndMakeVisible (startButton);

    bpmSlider.setValue (session.bpm, juce::dontSendNotification);
    updateState();
}

void SessionSetupScreen::chooseSourceFile()
{
    fileChooser = std::make_unique<juce::FileChooser> ("音源ファイルを選ぶ"_jp, juce::File(),
                                                       "*.mp3;*.wav;*.flac;*.ogg;*.aif;*.aiff");

    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& chooser)
                              {
                                  const auto file = chooser.getResult();
                                  if (file == juce::File())
                                      return;

                                  session.sourceType = SourceType::local;
                                  session.sourcePath = file.getFullPathName();
                                  session.youtubeUrl = {};

                                  if (titleEditor.isEmpty())
                                      titleEditor.setText (file.getFileNameWithoutExtension());

                                  updateState();
                              });
}

void SessionSetupScreen::pasteYouTubeUrl()
{
    // クリップボードは、このボタンを押したときだけ読む (設計書 4.1 の 2)
    const auto text = juce::SystemClipboard::getTextFromClipboard().trim();

    if (! looksLikeYouTubeUrl (text))
    {
        AppDialog::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon,
                                                "YouTube の URL ではありません"_jp,
                                                "YouTube の動画ページの URL をコピーしてから、もう一度押してください。"_jp);
        return;
    }

    session.sourceType = SourceType::youtube;
    session.youtubeUrl = text;
    session.sourcePath = {};
    updateState();
}

void SessionSetupScreen::chooseScoreFile()
{
    fileChooser = std::make_unique<juce::FileChooser> ("タブ譜ファイルを選ぶ"_jp, juce::File(),
                                                       "*.gp;*.pdf;*.gpx;*.gp5;*.gp4;*.gp3;*.musicxml;*.xml");   // .pdf も

    // PDF はいくつか選べる (名前の順で 1 つ目がタブ 1、2 つ目からがタブ 2〜5)
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectMultipleItems,
                              [this] (const juce::FileChooser& chooser)
                              {
                                  const auto files = chooser.getResults();
                                  if (files.isEmpty())
                                      return;

                                  session.tabs = { Session::ScoreTab() };   // 選び直したら、タブも作り直す
                                  session.activeTab = 0;
                                  session.setScoreFiles (files);
                                  updateState();
                                  readScoreDetails();
                              });
}

void SessionSetupScreen::readScoreDetails()
{
    bpmNote.setText ("タブ譜を読んでいます…"_jp, juce::dontSendNotification);
    const auto path = session.scorePath();

    // 練習画面に移ると、練習画面が自分の処理に置き換える。この画面が先に消えても落ちないよう SafePointer で見る
    // (この画面のデストラクタでは消さない。新しい画面が作られたあとに古い画面が消えるため、練習画面の処理を消してしまう)
    scoreReader.onLoaded = [safe = juce::Component::SafePointer (this), path] (double tempo)
    {
        if (safe == nullptr || safe->session.scorePath() != path)
            return;

        auto& s = *safe;
        juce::StringArray filled;

        if (tempo > 0.0)
        {
            s.bpmSlider.setValue (std::round (tempo), juce::dontSendNotification);
            s.session.bpm = s.bpmSlider.getValue();
            s.session.tempoOrigin = TempoOrigin::score;
            filled.add ("BPM " + juce::String (juce::roundToInt (tempo)));
        }

        // 入っていない欄だけ埋める (自分で書いたものは消さない)
        const auto fill = [&filled] (juce::TextEditor& editor, const juce::String& value, const juce::String& name)
        {
            if (editor.isEmpty() && value.isNotEmpty())
            {
                editor.setText (value, juce::sendNotification);
                filled.add (name);
            }
        };
        fill (s.titleEditor, s.scoreReader.getScoreTitle(), "曲名"_jp);
        fill (s.artistEditor, s.scoreReader.getScoreArtist(), "アーティスト"_jp);
        fill (s.tuningEditor, s.scoreReader.getScoreTuning(), "チューニング"_jp);

        juce::String note;
        if (! filled.isEmpty())
            note = "タブ譜から入れました: "_jp + filled.joinIntoString ("、"_jp);
        if (tempo <= 0.0)
            note << (note.isEmpty() ? "" : "。") << "タブ譜にテンポが書かれていません。TAP か手入力で決めてください"_jp;
        s.bpmNote.setText (note, juce::dontSendNotification);
    };
    scoreReader.onError = [safe = juce::Component::SafePointer (this)] (const juce::String&)
    {
        if (safe != nullptr)
            safe->bpmNote.setText ("タブ譜を読めませんでした。BPM は TAP か手入力で決めてください"_jp, juce::dontSendNotification);
    };

    scoreReader.load (juce::File (path), 0);
}

void SessionSetupScreen::tap()
{
    if (const auto bpm = tapTempo.tap (juce::Time::getMillisecondCounterHiRes()))
    {
        bpmSlider.setValue (std::round (*bpm), juce::dontSendNotification);
        session.bpm = bpmSlider.getValue();
        session.tempoOrigin = TempoOrigin::tap;
        bpmNote.setText ({}, juce::dontSendNotification);
    }
}

void SessionSetupScreen::updateState()
{
    switch (session.sourceType)
    {
        case SourceType::local:   sourceValue.setText (juce::File (session.sourcePath).getFileName(), juce::dontSendNotification); break;
        case SourceType::youtube: sourceValue.setText ("YouTube: "_jp + session.youtubeUrl, juce::dontSendNotification); break;
        case SourceType::none:    sourceValue.setText ("(なし)"_jp, juce::dontSendNotification); break;
    }

    // ポップアップは幅が狭いので、ファイル名だけ出す (場所はツールチップ)
    sourceValue.setTooltip (session.sourceType == SourceType::local ? session.sourcePath : session.youtubeUrl);
    // タブ譜のファイルの名前 (タブがいくつかなら「、」でつなぐ)
    juce::StringArray scoreNames;
    for (const auto& path : session.scorePaths())
        scoreNames.add (juce::File (path).getFileName());
    scoreValue.setText (scoreNames.isEmpty() ? "(なし)"_jp : scoreNames.joinIntoString ("、"_jp), juce::dontSendNotification);
    scoreValue.setTooltip (session.scorePaths().joinIntoString ("\n"));

    // 必須は曲名だけ (作者の指示)。音源もタブ譜も無いまま作ると、練習画面のタブ譜の枠で選んでもらう
    startButton.setEnabled (session.title.isNotEmpty());
    startButton.setTooltip (session.title.isEmpty() ? "曲名を入れると始められます"_jp : juce::String());

    // 始められるようになったら、アクセント色で塗る (作者の指示: 始められることを伝える)。
    // オンの状態の見た目 (アクセント色・白い文字) を使う。押して切り替わるボタンではないので、状態だけを変える
    startButton.setToggleState (session.title.isNotEmpty(), juce::dontSendNotification);
}

void SessionSetupScreen::resized()
{
    // ポップアップの中 (背景はポップアップの箱が描く)
    auto area = getLocalBounds().reduced (DesignTokens::Space::xl, DesignTokens::Space::lg);

    constexpr int labelWidth = 120;
    constexpr int rowHeight = DesignTokens::Size::controlMedium;
    constexpr int gap = DesignTokens::Space::md;   // 行 + すき間 = 44 (前の 34 + 10 と同じ)
    const int editorWidth = area.getWidth() - labelWidth;

    const auto nextRow = [&] (juce::Label& label)
    {
        auto row = area.removeFromTop (rowHeight);
        label.setBounds (row.removeFromLeft (labelWidth));
        area.removeFromTop (gap);
        return row;
    };

    titleEditor.setBounds (nextRow (titleLabel).removeFromLeft (editorWidth));
    artistEditor.setBounds (nextRow (artistLabel).removeFromLeft (editorWidth));

    auto sourceRow = nextRow (sourceLabel);
    sourceFileButton.setBounds (sourceRow.removeFromLeft (140));
    sourceRow.removeFromLeft (8);
    youtubeButton.setBounds (sourceRow.removeFromLeft (220));
    sourceRow.removeFromLeft (12);
    sourceValue.setBounds (sourceRow);

    auto scoreRow = nextRow (scoreLabel);
    scoreFileButton.setBounds (scoreRow.removeFromLeft (140));
    scoreRow.removeFromLeft (8);
    scoreClearButton.setBounds (scoreRow.removeFromLeft (80));
    scoreRow.removeFromLeft (12);
    scoreValue.setBounds (scoreRow);

    auto bpmRow = nextRow (bpmLabel);
    tapButton.setBounds (bpmRow.removeFromRight (92));
    bpmRow.removeFromRight (8);
    bpmSlider.setBounds (bpmRow);
    // BPM の案内 (タブ譜から入れた・テンポが無い) は、BPM の下の行に小さく
    bpmNote.setBounds (area.removeFromTop (20).withTrimmedLeft (labelWidth).translated (0, -gap + 2));

    tuningEditor.setBounds (nextRow (tuningLabel).removeFromLeft (editorWidth));

    auto buttons = getLocalBounds().reduced (DesignTokens::Space::xl, DesignTokens::Space::lg).removeFromBottom (DesignTokens::Size::controlLarge);
    startButton.setBounds (buttons.removeFromRight (180));
    buttons.removeFromRight (12);
    cancelButton.setBounds (buttons.removeFromRight (132));
}
