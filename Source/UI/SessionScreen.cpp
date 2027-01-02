#include "SessionScreen.h"
#include "../Platform/NetworkMonitor.h"
#include "../Library/FreePlayStore.h"
#include "../TimingLog.h"
#include "AppDialog.h"
#include "../Platform/MouseState.h"
#include "../Model/TonePresets.h"
#include <numeric>
#include "../Model/YouTubeUrl.h"
#include "../Audio/PluginLocator.h"
#include "../Library/SessionRisk.h"
#include "../Audio/BuiltInTones.h"
#include "../Platform/WindowOwner.h"
#include "../AppLog.h"
#include "../Text.h"

namespace
{
    void setUpSlider (juce::Slider& slider, double min, double max, double interval, double value)
    {
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 42, 24);
        slider.setRange (min, max, interval);
        slider.setValue (value, juce::dontSendNotification);
        slider.setScrollWheelEnabled (true);  // ホイールで値を増減 (設計書 4.3)
    }

    // 値を「100%」の形で出す (作者のレイアウト)。scale: 値に掛けて % にする数 (ミキサーは 1.0 = 100%)
    void showAsPercent (juce::Slider& slider, double scale)
    {
        slider.textFromValueFunction = [scale] (double value) { return juce::String (juce::roundToInt (value * scale)) + "%"; };
        slider.valueFromTextFunction = [scale] (const juce::String& text) { return text.retainCharacters ("0123456789.").getDoubleValue() / scale; };
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 50, 24);
        slider.updateText();
    }

    const char* const scoreFilePatterns = "*.gp;*.pdf;*.gpx;*.gp5;*.gp4;*.gp3;*.musicxml;*.xml";   // .pdf も (作者の指示)
    const char* const audioFilePatterns = "*.mp3;*.wav;*.flac;*.ogg;*.aif;*.aiff";
}

SessionScreen::SessionScreen (AudioEngine& e, SessionStore& s, ThemeManager& t, AppSettings& appSettings,
                              YouTubePlayer& yt, ScoreViewer& sv, Session sessionToOpen,
                              SessionOpenContext context, PlaybackSettingsResolver resolver)
    : engine (e), store (s), theme (t), youtube (yt), scoreViewer (sv), settings (appSettings),
      session (std::move (sessionToOpen)), openContext (std::move (context)), settingsResolver (std::move (resolver)),
      tapButton (t)
{
    // 音源の音量は 100% まで (作者の指示。YouTube はプレイヤーの音量が 100 までなので、全部の音源で揃える)。
    // 前に 100% より大きく保存したセッションは、ここで 100% にする (開いただけで「未保存」にならないよう、控えを取る前に)
    session.mixSource = juce::jlimit (0.0, 1.0, session.mixSource);

    markSaved();
    savedBpm = session.bpm;
    savedTempoOrigin = session.tempoOrigin;

    //==== 上部 ====
    saveButton.setTooltip ("保存 (Ctrl+S)"_jp);
    saveButton.setIconScale (0.5f);
    settingsButton.setTooltip ("設定"_jp);
    settingsButton.setIconScale (0.5f);
    backButton.onClick = [this] { perform (Command::backToList); };
    saveButton.onClick = [this] { perform (Command::save); };
    settingsButton.onClick = [this] { if (onOpenSettings != nullptr) onOpenSettings(); };

    // 曲名: ダブルクリックで変更できる (Enter で確定、Esc で取り消し)
    titleLabel.setText (session.title.isEmpty() ? "(無題)"_jp : session.title, juce::dontSendNotification);
    titleLabel.setFont (juce::FontOptions (DesignTokens::FontSize::title, juce::Font::bold));
    titleLabel.setEditable (false, true, false);
    titleLabel.setTooltip ("ダブルクリックで曲名を変更できます"_jp);
    titleLabel.onTextChange = [this] { renameSession (titleLabel.getText()); };
    titleLabel.onEditorHide = [this] { grabKeyboardFocus(); };
    statusLabel.setJustificationType (juce::Justification::centredRight);
    // 右上の「?」(画面の説明。準備中だった) は消した (作者の指示 2026-12-21)

    // タブ譜の上の左: タブ譜のタブ (作者の指示 2026-12-25。ブラウザのタブのように最大 5 つ。Shift+Tab で順に切り替え)
    trackTabs.onSelect = [this] (int index) { selectTab (index, true); };
    trackTabs.onAdd = [this] { addScoreTab(); };
    trackTabs.onRightClick = [this] (int index) { showTabMenu (index); };
    trackTabs.onMove = [this] (int from, int to) { moveScoreTab (from, to); };
    addAndMakeVisible (trackTabs);

    // 音色のプリセット 1・2・3
    presetLabel.setText ("プリセット"_jp, juce::dontSendNotification);
    presetLabel.setFont (juce::FontOptions (DesignTokens::FontSize::caption));
    presetLabel.setJustificationType (juce::Justification::centredRight);
    for (size_t i = 0; i < presetButtons.size(); ++i)
    {
        const auto slot = (int) i + 1;
        presetButtons[i].setButtonText (juce::String (slot));   // 名前は updatePresetButtons で「1：プリセット名」にする
        presetButtons[i].getProperties().set ("fontHeight", DesignTokens::FontSize::label);
        presetButtons[i].onClick = [this, slot] { pressPreset (slot); };
        presetButtons[i].onRightClick = [this, slot] { showPresetMenu (slot); };
    }

    // 音源もタブ譜も無いとき (新規作成で曲名だけ決めたとき) に、タブ譜の枠の真ん中に出すボタン
    emptyScoreButton.setButtonText ("タブ譜を選択"_jp);
    emptyScoreButton.setFrameless (false);   // ほかの 2 つと同じ枠のボタン。文字の左に + のアイコン
    emptyScoreButton.setIconSize (16.0f);
    emptyFileButton.setButtonText ("音源ファイルを選ぶ"_jp);
    emptyUrlButton.setButtonText ("YouTube の URL を貼り付け"_jp);
    emptyScoreButton.onClick = [this] { chooseScoreFile(); };
    emptyFileButton.onClick = [this] { chooseSourceFile(); };
    emptyUrlButton.onClick = [this] { pasteYouTubeUrl(); };
    for (auto* b : std::initializer_list<juce::TextButton*> { &emptyScoreButton, &emptyFileButton, &emptyUrlButton })
    {
        b->setMouseClickGrabsKeyboardFocus (false);
        b->setWantsKeyboardFocus (false);
        addChildComponent (b);
    }

    // 曲名の右に「—」とアーティスト名 (アーティストが空なら出さない)。
    // 「—」の左右の間隔をそろえるため、「—」は別のラベルにし、文字の形 (インク) の端で位置を決める (resized)
    artistDashLabel.setText (session.artist.isEmpty() ? juce::String() : juce::String ("—"_jp), juce::dontSendNotification);
    artistLabel.setText (session.artist, juce::dontSendNotification);
    for (auto* label : { &artistDashLabel, &artistLabel })
    {
        label->setFont (juce::FontOptions (DesignTokens::FontSize::title));
        label->setBorderSize ({});
        label->setInterceptsMouseClicks (false, false);
    }

    //==== 左: タブ譜 ====
    positionLabel.setFont (juce::FontOptions (DesignTokens::FontSize::body, juce::Font::bold));
    positionLabel.setJustificationType (juce::Justification::centredRight);
    // 「タブ譜を外す」は、リード・バッキングの右クリックのメニューに入れた (作者の指示 2026-12-25。前はタブ譜の上のボタン)
    // 入れ替えと「タブ譜を選択」は、右の音源のカードの見出しの隣のアイコン (作者の指示 2026-12-16)
    scoreChooseButton.setTooltip ("タブ譜を選択 (Guitar Pro、PDF、MusicXML)"_jp);
    scoreChooseButton.onClick = [this] { chooseScoreFile(); };
    swapButton.setTooltip ("タブ譜と動画の場所を入れ替えます (タブ譜つきの動画で練習するとき)"_jp);
    swapButton.onClick = [this] { toggleSwap(); };
    for (auto* b : { &scoreChooseButton, &swapButton })
    {
        b->setIconSize (16.0f);
        b->setMouseClickGrabsKeyboardFocus (false);
        b->setWantsKeyboardFocus (false);
    }

    // 小節を同じ幅で並べる (アプリ全体の好みとして保存する)。|↔| のアイコン (作者の画像 2026-12-25)。オンでアクセントの色
    equalBarsButton.setIconSize (20.0f);
    equalBarsButton.setTooltip ("小節を同じ幅に: タブ譜の小節を、音符の数に関係なく同じ幅で並べます (右クリックで 1 段の小節の数を選べます)"_jp);
    equalBarsButton.setToggleState (settings.getScoreEqualBars(), juce::dontSendNotification);
    equalBarsButton.onClick = [this] { setEqualBars (! settings.getScoreEqualBars(), settings.getScoreBarsPerRow()); };
    // 右クリック: ボタンの下に小さいメニューを出し、1 段に並べる小節の数 (2〜6) を選ぶ (作者の指示)。
    // 数を選んだら「小節を同じ幅に」もオンにする
    equalBarsButton.onRightClick = [this]
    {
        const auto current = settings.getScoreBarsPerRow();
        juce::PopupMenu menu;
        menu.addItem (1, "自動 (枠の幅に合わせる)"_jp, true, current == 0);
        menu.addSeparator();
        for (int bars = 2; bars <= 6; ++bars)
            menu.addItem (bars, juce::String (bars) + " 小節"_jp, true, current == bars);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&equalBarsButton),
                            [safe = juce::Component::SafePointer (this)] (int result)
        {
            if (safe != nullptr && result != 0)
                safe->setEqualBars (true, result == 1 ? 0 : result);
        });
    };
    scoreViewer.setEqualBarWidths (settings.getScoreEqualBars(), settings.getScoreBarsPerRow());

    // タブ譜の小節をクリックしたら、その小節の頭から再生する
    scoreViewer.onBarClicked = [this] (double barStartBeats) { seekToBar (barStartBeats); };
    scoreViewer.onKey = [this] (const juce::String& key) { handlePageKey (key); };
    // タブ譜の編集 (作者の指示。.gp だけ): 変えた音を覚えておき、保存で .gp に書き込む
    scoreViewer.onNoteEdited = [this] (const GpScoreEdit::NoteEdit& edit)
    {
        GpScoreEdit::addEdit (scoreEdits, edit);
        setStatus (scoreEdits.empty() ? "タブ譜の編集を、すべて元に戻しました"_jp
                                      : "タブ譜を変えました。保存すると、タブ譜のファイル (.gp) に書き込みます"_jp);
    };
    scoreViewer.onEditModeChanged = [this] (bool editing)
    {
        if (editing)
            setStatus ("タブ譜の編集: 数字キーでフレット (音が無ければ足す)、Delete で消す、Ctrl+Z で戻す、矢印で移動、Esc で終わる"_jp);
        else
            grabKeyboardFocus();   // 編集を終えたら、キー操作 (Space など) を練習画面に戻す
    };
    // 拍・小節の挿入 (作者の指示: 編集中の右クリックのメニューで、拍か小節かを選び、後ろに入れる)
    scoreViewer.onEditContext = [this] (const GpScoreEdit::NoteEdit& place) { showInsertMenu (place); };
    scoreViewer.onUndoInsert = [this] { undoInsert(); };
    scoreViewer.onPreviewLoaded = [this]
    {
        updateLoop();          // 小節が増えたので、A・B の小節の番号を出し直す
        updateSkipButtons();
    };
    scoreViewer.onPdfContext = [this] (double position, int repeat) { showPdfRepeatMenu (position, repeat); };
    // PDF だけのとき: 止まっている間に PDF をスクロールしたら、そこを今の位置にする (再生はそこから。作者の指示 2026-12-20)
    scoreViewer.onPdfSeek = [this] (double seconds)
    {
        if (isPdfOnly() && ! isTransportPlaying() && std::isfinite (seconds))
            seekTo (seconds);
    };
    youtube.onKey = [this] (const juce::String& key) { handlePageKey (key); };
    // 動画表示 (入れ替え中) で、動画を押すと再生・停止 (作者の指示)。再生ボタンと同じ (1回目はカウントダウン)
    youtube.onClicked = [this] { if (isSwapped()) perform (Command::togglePlay); grabKeyboardFocus(); };
    youtube.onShowPanel = [this] { if (! sidePanelVisible) toggleSidePanel(); grabKeyboardFocus(); };
    applyVideoBackground();   // テーマに合わせた動画のまわりの色 (テーマを変えたときは lookAndFeelChanged でも)
    scoreView.onClicked = [this] { if (isSwapped()) perform (Command::togglePlay); };
    timeline.onSeek = [this] (double seconds) { if (sourceReady) seekTo (seconds); };
    timeline.onRightClick = [this] (double seconds) { showToneChangeMenu (seconds); };
    updateToneMarks();
    updateBpmMarks();

    //==== 境目 (引っ張ると右のパネルの幅が変わる) と、隠す・出すタブ ====
    splitter.onDragStart = [this] (int) { sidePanelWidthAtDragStart = settings.getSidePanelWidth(); };
    splitter.onDrag = [this] (int deltaX)
    {
        settings.setSidePanelWidth (sidePanelWidthAtDragStart - deltaX);
        resized();
    };
    sidePanelButton.setTooltip ("右のパネルを隠す・出す"_jp);
    sidePanelVisible = settings.getSidePanelVisible();   // どのセッションでも同じ (アプリの設定に覚える)
    sidePanelButton.onClick = [this] { toggleSidePanel(); };

    //==== 右: 音源 ====
    sourceInfoLabel.setFont (juce::FontOptions (DesignTokens::FontSize::caption));
    sourceInfoLabel.onTextChange = [this] { changeYouTubeUrl (sourceInfoLabel.getText()); };
    sourceRemoveButton.setTooltip ("音源を外す (ファイルか YouTube を選び直す)"_jp);
    sourceRemoveButton.onClick = [this] { requestRemoveSource(); };
    chooseFileButton.setButtonText ("ファイルを選ぶ…"_jp);
    pasteUrlButton.setButtonText ("YouTube の URL を貼り付け"_jp);
    chooseFileButton.onClick = [this] { chooseSourceFile(); };

    // 音源のカードをたたむボタン (右上)。たたんだかはアプリの設定に覚える
    videoCardCollapsed = settings.getVideoCardCollapsed();
    videoFold.setTarget (! videoCardCollapsed, false);
    videoFold.onChange = [this] { resized(); repaint(); };
    videoCollapseButton.setButtonText (videoCardCollapsed ? juce::String::fromUTF8 ("▼") : juce::String::fromUTF8 ("▲"));
    videoCollapseButton.setTooltip (videoCardCollapsed ? "音源のカードを広げる"_jp : "音源のカードをたたむ"_jp);
    videoCollapseButton.setMouseClickGrabsKeyboardFocus (false);
    videoCollapseButton.setWantsKeyboardFocus (false);
    videoCollapseButton.onClick = [this] { toggleVideoCard(); };
    // 押せる範囲は 40×30 (resized)。枠なし (作者の指示 2026-12-16。下の帯の ▶ と同じく、マウスを乗せるとアクセントの色)
    videoCollapseButton.getProperties().set ("frameless", true);
    videoCollapseButton.getProperties().set ("fontHeight", DesignTokens::FontSize::label);
    videoCollapseButton.onStateChange = [this]
    {
        if (videoCollapseButton.isOver() || videoCollapseButton.isDown())
            videoCollapseButton.setColour (juce::TextButton::textColourOffId, findColour (ThemeColourIds::accent));
        else
            videoCollapseButton.removeColour (juce::TextButton::textColourOffId);
    };
    addAndMakeVisible (videoCollapseButton);

    // 下の帯をたたむ ▶ (帯の右上) と、出す ◀ (たたんだあと右下)。たたんだかはアプリの設定に覚える
    bottomBarCollapsed = settings.getBottomBarCollapsed();
    bottomFold.setTarget (! bottomBarCollapsed, false);
    bottomFold.onChange = [this]
    {
        if (! bottomFold.isAnimating())
        {
            resized();
            repaint();
            return;
        }
        // 動いている間は帯の中をずらすだけ。帯の場所 (右端まで) だけ描き直す
        applyBottomBarShift();
        repaint (bottomBarRestArea.withRight (getWidth()).expanded (2));
    };
    // たたみ終わったら、帯の分の高さを動画・タブ譜に回す (着いたコマの onChange で全体を並べ直す)
    bottomCollapseButton.setButtonText (juce::String::fromUTF8 ("▶"));
    bottomCollapseButton.setTooltip ("下の帯を右へたたみます (動画・タブ譜が縦に広がります)"_jp);
    bottomExpandButton.setButtonText (juce::String::fromUTF8 ("◀"));   // 文字は付けない (作者の指示)。説明はツールチップ
    bottomExpandButton.setTooltip ("下の帯 (再生・速度・ループ・メトロノーム) を出します"_jp);
    bottomCollapseButton.onClick = [this] { toggleBottomBar(); };
    bottomExpandButton.onClick = [this] { toggleBottomBar(); };
    bottomCollapseButton.getProperties().set ("fontHeight", DesignTokens::FontSize::caption);
    bottomExpandButton.getProperties().set ("fontHeight", DesignTokens::FontSize::caption);
    for (auto* b : { &bottomCollapseButton, &bottomExpandButton })
    {
        b->setMouseClickGrabsKeyboardFocus (false);
        b->setWantsKeyboardFocus (false);
        addChildComponent (b);
    }
    // ▶ は枠なし。ふだんは隠し、帯の上にマウスを乗せるとフェードイン (updateBottomCollapseFade)。ボタンに乗せるとアクセントの色
    bottomCollapseButton.getProperties().set ("frameless", true);
    bottomCollapseButton.setAlpha (0.0f);
    bottomCollapseButton.onStateChange = [this]
    {
        if (bottomCollapseButton.isOver() || bottomCollapseButton.isDown())
            bottomCollapseButton.setColour (juce::TextButton::textColourOffId, findColour (ThemeColourIds::accent));
        else
            bottomCollapseButton.removeColour (juce::TextButton::textColourOffId);
    };

    // 読み込み中の画面 (いちばん手前。準備ができたら消す)
    loadingStartedMs = juce::Time::getMillisecondCounterHiRes();
    addAndMakeVisible (loadingOverlay);
    pasteUrlButton.onClick = [this] { pasteYouTubeUrl(); };

    //==== 右: 音色 (簡易な音色 3 つ、TONE3000 プラグイン、NAM) ====
    const auto& presets = getTonePresets();
    for (size_t i = 0; i < toneButtons.size(); ++i)
    {
        auto& button = toneButtons[i];
        // TONE3000 は同梱できないので、ボタンは VST プラグインにする (作者の指示。TONE3000 は選べるものの1つ)。
        // 「VSTプラグイン」はボタンの幅に入らないので「VST」(NAM と同じく短く)
        button.setButtonText (i == pluginToneIndex ? juce::String ("VST")
                              : i == namToneIndex  ? juce::String ("NAM")
                                                   : juce::String::fromUTF8 (presets[i].name));
        button.setClickingTogglesState (true);
        button.setRadioGroupId (1);
        // ラジオボタンは、ほかのボタンを押したときに「オフになった」通知でも onClick が呼ばれる。
        // そのとき selectTone を呼ぶと、オフにされたボタンをまたオンに戻してしまい、2つ選ばれた状態になる。
        // オンになったときだけ処理する
        button.onClick = [this, i] { if (toneButtons[i].getToggleState()) selectTone ((int) i, true); };
    }
    toneButtons[1].setTooltip ("アプリに入っているアンプのモデル (NAM) で歪ませます"_jp);
    for (auto& b : toneButtons)   // 作者のレイアウト: 大きなボタンに太い文字
    {
        b.getProperties().set ("fontHeight", DesignTokens::FontSize::body);   // 少し小さく (作者の指示 2026-12-16。前は subtitle)
        b.getProperties().set ("fontBold", true);
    }
    toneButtons[namToneIndex].setTooltip ("NAM のアンプのモデル (.nam) とキャビネットの IR (.wav) で鳴らします"_jp);
    toneButtons[pluginToneIndex].setTooltip ("VST3 プラグイン (TONE3000、Neural DSP など) で鳴らします。プラグインの画面は別のウィンドウで開きます"_jp);

    //==== 右: TONE3000 プラグインのカード ====
    pluginCard.onChooseFile = [this] { choosePluginFile(); };
    pluginCard.onStatus = [this] (const juce::String& text) { setStatus (text); };
    // プラグインの画面を左の大きな枠に出す・消す (作者の指示): タブ譜・動画のページを隠す・出す
    pluginCard.onPlaceChanged = [this]
    {
        // フリー演奏: 「プラグインを開く」で左の大きな枠に出したら、大きなメトロノームはカードに戻す
        if (isFreePlay() && pluginCard.isMainOpen() && freeBigMetronome)
        {
            freeBigMetronome = false;
            settings.setFreePlayBigMetronome (false);
            freeMetronomeSwapButton.setToggleState (false, juce::dontSendNotification);
        }
        if (isFreePlay())
            repaint();
        resized();
        placeWebViews();
    };
    pluginCard.onRescan = [this]
    {
        // 前に選んだファイルが無くなっていたら、標準の置き場所から探し直す
        if (session.pluginPath.isNotEmpty() && ! SessionRisk::isNetworkPath (session.pluginPath)
            && ! juce::File (session.pluginPath).exists())
            session.pluginPath = {};
        loadPluginTone();
    };
    // カードの大きさが変わったら並べ直す。並べ直しの中でカードがまた知らせることがあるので、
    // その場ではなく次のメッセージで、まとめて1回だけ並べ直す
    pluginCard.onSizeChanged = [this]
    {
        if (relayoutPending)
            return;
        relayoutPending = true;
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
        {
            if (safe == nullptr)
                return;
            safe->relayoutPending = false;
            safe->resized();
        });
    };

    // エンジンからの知らせを受け取り、プラグインの編集画面を出す。
    // 画面を切り替えるときは「新しい画面を作る → 古い画面を消す」の順なので、ここですぐに登録すると、
    // 古い画面のデストラクタが登録を消してしまう。古い画面の編集画面もまだ残っている。
    // そこで、古い画面が消えた後 (次のメッセージ) に登録し、編集画面を作る
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
    {
        if (safe == nullptr)
            return;

        // エンジンがプラグインを差し替える前に、編集画面を消す (編集画面はプラグインより先に消す決まり)
        safe->engine.onPluginToneAboutToReplace = [safe] { if (safe != nullptr) safe->pluginCard.deleteEditor(); };
        safe->engine.onPluginToneChanged = [safe]
        {
            if (safe == nullptr)
                return;
            safe->pluginCard.refreshEditor();
            safe->pluginScrollPending = true;   // 出てきた編集画面の全体が見えるところまでスクロールする
            safe->resized();
        };

        // すでにプラグインが読み込まれていれば (前の画面から、または読み込みが先に終わった)、編集画面を出す
        if (safe->engine.getPluginTone() != nullptr)
        {
            safe->pluginCard.refreshEditor();
            safe->pluginScrollPending = true;
            safe->resized();
        }
    });

    toneSummaryLabel.setFont (juce::FontOptions (DesignTokens::FontSize::caption));
    toneDetailButton.setIconScale (0.65f);   // 音色の見出しの右の歯車 (作者のレイアウト・作者のアイコン)
    toneDetailButton.setTooltip ("音色の設定: NAM のモデル・IR・入力の大きさ・メーター・オーディオデバイスの状態"_jp);
    toneDetailButton.onClick = [this] { toggleTonePanel(); };

    //==== 右: ミキサー ====
    sourceGainLabel.setText ("音源"_jp, juce::dontSendNotification);
    guitarGainLabel.setText ("ギター"_jp, juce::dontSendNotification);
    metronomeGainLabel.setText ("メトロノーム"_jp, juce::dontSendNotification);

    setUpSlider (sourceGainSlider, 0.0, 1.0, 0.01, session.mixSource);   // 音源は 100% まで (作者の指示)
    setUpSlider (guitarGainSlider, 0.0, 1.5, 0.01, session.mixGuitar);
    setUpSlider (metronomeGainSlider, 0.0, 1.5, 0.01, session.mixMetronome);
    for (auto* slider : { &sourceGainSlider, &guitarGainSlider, &metronomeGainSlider })
        showAsPercent (*slider, 100.0);

    sourceGainSlider.onValueChange = [this]
    {
        session.mixSource = sourceGainSlider.getValue();
        applySourceGain();
    };

    // 音源だけのミュート。タブ譜のカーソルとメトロノームは動いたまま、音源の音だけを消す
    sourceMuteButton.setClickingTogglesState (false);
    sourceMuteButton.setTooltip ("音源の音だけを消します (タブ譜とメトロノームはそのまま動きます)"_jp);
    sourceMuteButton.onClick = [this] { toggleSourceMute(); };

    // ギターのミュート (作者の指示。メトロノームには付けない)
    guitarMuteButton.setClickingTogglesState (false);
    guitarMuteButton.setTooltip ("ギターの音を消します"_jp);
    guitarMuteButton.onClick = [this] { toggleGuitarMute(); };

    // メトロノームのミュート (作者の画像 2026-12-27。前は付けていなかった)
    metronomeMuteButton.setClickingTogglesState (false);
    metronomeMuteButton.setTooltip ("メトロノームの音を消します (ドットは動きます)"_jp);
    metronomeMuteButton.onClick = [this] { toggleMetronomeMute(); };

    // タブ譜の音 (MIDI): 今のファイルの .gp のタブのトラック (最大 5 行。名前はタブの名前)。
    // 音はタブ譜のページ (WebView) から出る (YouTube と同じく、アプリのミキサーは通らない)
    for (int i = 0; i < Session::maxTabs; ++i)
    {
        auto& slider = tabMidiSliders[(size_t) i];
        setUpSlider (slider, 0.0, 1.5, 0.01, 1.0);
        showAsPercent (slider, 100.0);
        slider.onValueChange = [this, i]
        {
            if (juce::isPositiveAndBelow (i, (int) midiRowTabs.size()))
            {
                session.tabs[(size_t) midiRowTabs[(size_t) i]].midiVolume = tabMidiSliders[(size_t) i].getValue();
                sendTabTracks();
            }
        };
        auto& mute = tabMidiMuteButtons[(size_t) i];
        mute.setClickingTogglesState (false);
        mute.onClick = [this, i]
        {
            if (juce::isPositiveAndBelow (i, (int) midiRowTabs.size()))
            {
                auto& t = session.tabs[(size_t) midiRowTabs[(size_t) i]];
                t.midiMuted = ! t.midiMuted;
                tabMidiMuteButtons[(size_t) i].setToggleState (t.midiMuted, juce::dontSendNotification);
                sendTabTracks();
            }
        };
        slider.setDoubleClickReturnValue (true, 1.0);
        slider.setTooltip ("ダブルクリックで 100% に戻す"_jp);
    }
    guitarGainSlider.onValueChange = [this]
    {
        session.mixGuitar = guitarGainSlider.getValue();
        applyGuitarGain();
    };
    metronomeGainSlider.onValueChange = [this]
    {
        session.mixMetronome = metronomeGainSlider.getValue();
        applyMetronomeGain();
    };

    // ダブルクリックで 100% に戻す (作者の指示。前は保存されている音量に戻していた)
    for (auto* slider : { &sourceGainSlider, &guitarGainSlider, &metronomeGainSlider })
    {
        slider->setDoubleClickReturnValue (true, 1.0);
        slider->setTooltip ("ダブルクリックで 100% に戻す"_jp);
    }

    // 保存されているミュートの状態をボタンに出す (音への反映は applySessionToEngine と sendTabTracks で行う)
    sourceMuteButton.setToggleState (session.muteSource, juce::dontSendNotification);
    guitarMuteButton.setToggleState (session.muteGuitar, juce::dontSendNotification);
    metronomeMuteButton.setToggleState (session.muteMetronome, juce::dontSendNotification);

    //==== 右: テンポ (BPM) とずらし ====
    bpmLabel.setText ("BPM", juce::dontSendNotification);
    scoreOffsetLabel.setText ("タブ譜だけ"_jp, juce::dontSendNotification);
    scoreOffsetLabel.setTooltip ("タブ譜のカーソルだけをずらします (メトロノームと音源は合っているのに、タブ譜がずれるとき)"_jp);
    offsetLabel.setText ("拍の位置"_jp, juce::dontSendNotification);
    // PDF のタブ譜: 流れる速さ (%)。作者の指示: 小節の数より % のほうが想像しやすい
    pdfSpeedLabel.setText ("タブ譜が流れる速度"_jp, juce::dontSendNotification);
    pdfSpeedLabel.setJustificationType (juce::Justification::centredRight);
    pdfSpeedLabel.setMinimumHorizontalScale (0.7f);   // 幅が足りないときは、文字を少し細くして収める
    pdfSpeedLabel.setBorderSize ({ 0, 0, 0, 4 });     // 数字との間を詰める (作者の指示)
    pdfSpeedLabel.setTooltip ("PDF のタブ譜が流れる速さ。100% は BPM に合わせた標準の速さ (画面1つ分を 12 小節) です。速すぎたら下げ、遅すぎたら上げます。PDF の上の右クリックで繰り返しを置けます"_jp);
    // ミキサーと同じ形のスライダー (作者の指示)。範囲は 10〜400%、5% ずつ。ホイールでも 5% ずつ
    setUpSlider (pdfSpeedSlider, (double) Session::minPdfSpeedPercent, (double) Session::maxPdfSpeedPercent, 5.0, session.pdfSpeedPercent);
    showAsPercent (pdfSpeedSlider, 1.0);
    pdfSpeedSlider.wheelStep = 5.0;
    pdfSpeedSlider.setDoubleClickReturnValue (true, 100.0);
    pdfSpeedSlider.setTooltip (pdfSpeedLabel.getTooltip());
    pdfSpeedSlider.setMouseClickGrabsKeyboardFocus (false);
    pdfSpeedSlider.onValueChange = [this]
    {
        session.pdfSpeedPercent = juce::roundToInt (pdfSpeedSlider.getValue());
        scoreViewer.setPdfSpeedPercent (session.pdfSpeedPercent);
    };
    addChildComponent (pdfSpeedLabel);
    addChildComponent (pdfSpeedSlider);

    // ここからタブ譜を流す: ピンのアイコン (作者の画像 2026-12-25)。決めてあるときはアクセントの色 (updateScoreStartButton)
    scoreStartButton.setIconSize (18.0f);   // 色は lookAndFeelChanged (補助の文字の色。白だと目立つ。作者の指示 2026-12-25)
    scoreStartButton.onClick = [this] { setScoreStartHere(); };
    scoreStartButton.onRightClick = [this]
    {
        if (session.scoreStartMs <= 0)
            return;   // 音源の開始位置に合わせているだけのときは、音源の「開始位置」のほうで解除する

        juce::PopupMenu menu;
        menu.addItem (1, "開始位置を解除 (音源の頭から流す)"_jp);
        menu.addItem (2, "開始位置へ移動"_jp);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&scoreStartButton),
                            [safe = juce::Component::SafePointer (this)] (int result)
        {
            if (safe == nullptr)
                return;
            if (result == 1)
                safe->clearScoreStart();
            if (result == 2 && safe->sourceReady)
                safe->seekTo (safe->getScoreStartMs() / 1000.0);
        });
    };
    offsetLabel.setTooltip ("メトロノームとタブ譜を、音源に対してずらします"_jp);
    tapButton.setFixedText (FixedTextId::Tap, "TAP");
    // 作者の画像 (2026-12-25): 小さな TAP。見た目は 34×20、押せる所は行の高さのまま
    tapButton.getProperties().set ("visualWidth", 32);
    tapButton.getProperties().set ("visualHeight", 20);
    tapButton.getProperties().set ("fontHeight", DesignTokens::FontSize::caption);
    tapButton.setTooltip ("曲に合わせて数回押すと、BPM になります (Enter キーでも押せます)"_jp);
    tapButton.onClick = [this] { perform (Command::tapTempo); };

    //==== 右: ずらし (左右のボタン) ====
    // ボタンは押し続けると連続で変わる。値をクリックすると数値を入力できる (OffsetControl)
    offsetControl.onChange = [this] (int ms) { setSyncOffset (ms); };
    offsetControl.setTooltips ("メトロノームとタブ譜を早める"_jp, "メトロノームとタブ譜を遅らせる"_jp);
    scoreOffsetControl.onChange = [this] (int ms) { setScoreOffset (ms); };
    scoreOffsetControl.setTooltips ("タブ譜のカーソルを早める"_jp, "タブ譜のカーソルを遅らせる"_jp);
    for (auto* control : { &offsetControl, &scoreOffsetControl })
        control->onEditFinished = [this] { grabKeyboardFocus(); };

    //==== 下部 ====
    playButton.setIconScale (0.5f);
    playButton.setTooltip ("再生・停止 (Space キー)。続けて2回押すと、待たずにすぐ始めます"_jp);
    // メトロノームの 2 つのボタン: 文字でなくアイコン。枠のある普通のボタンの形 (ループのボタンと同じ)
    for (auto* button : { &metronomeButton, &metronomeSoloButton })
    {
        button->setFrameless (false);
        button->setIconSize (22.0f);
        button->setIconZoom (1.3f);   // SVG の絵が枠の 6 割ほどしかないので、ループのアイコンと見た目の大きさをそろえる
    }
    metronomeButton.setTooltip ("曲のテンポに合わせる (オンにすると、再生中に曲の拍に合わせて鳴ります)"_jp);
    metronomeSoloButton.setTooltip ("メトロノームだけ (曲を再生せずに鳴らします。再生を始めると止まります)"_jp);
    loopStartButton.setButtonText ("A");
    loopEndButton.setButtonText ("B");
    loopStartButton.setTooltip ("今の位置にいちばん近い小節の頭を、くり返しの始まり (A) にします"_jp);
    loopEndButton.setTooltip ("今弾いている小節を、くり返しの最後 (B) にします。その小節の終わりまで弾いてから A に戻ります"_jp);
    // 繰り返す: ループのアイコン (作者の画像 2026-12-25)。A・B と同じ枠のあるボタン
    loopButton.setFrameless (false);
    loopButton.setIconSize (22.0f);
    tunerButton.setTooltip ("チューナー"_jp);
    tunerButton.setIconScale (0.5f);

    // 下の帯の再生のボタンは枠を残す (作者の指示。ほかのアイコンのボタンは枠なし)
    for (auto* b : { &toStartButton, &rewindButton, &playButton, &forwardButton, &toEndButton })
        b->setFrameless (false);
    toStartButton.setIconScale (0.45f);
    forwardButton.setIconAfterText (true);   // 「1小節 ▶▶」(作者のレイアウト)
    toStartButton.setTooltip ("曲の頭に戻る (Home キー)"_jp);
    toStartButton.onClick = [this] { perform (Command::goToStart); };
    toEndButton.setIconScale (0.45f);
    toEndButton.setTooltip ("音源の最後へ (終了位置を決めていれば、そこへ)"_jp);
    toEndButton.onClick = [this] { perform (Command::goToEnd); };
    rewindButton.onClick = [this] { perform (Command::rewind); };
    playButton.onClick = [this] { perform (Command::togglePlay); };
    // 下の帯をたたんだときの再生のボタン (右のパネルのいちばん下。帯のボタンと同じ見た目・働き)
    for (auto* b : collapsedTransportButtons())
    {
        b->setFrameless (false);
        b->setMouseClickGrabsKeyboardFocus (false);
        b->setWantsKeyboardFocus (false);
        addChildComponent (b);
    }
    collapsedToStartButton.setIconScale (0.45f);
    collapsedPlayButton.setIconScale (0.5f);
    collapsedToEndButton.setIconScale (0.45f);
    collapsedForwardButton.setIconAfterText (true);
    collapsedToStartButton.setTooltip (toStartButton.getTooltip());
    collapsedPlayButton.setTooltip (playButton.getTooltip());
    collapsedToEndButton.setTooltip (toEndButton.getTooltip());
    collapsedToStartButton.onClick = [this] { perform (Command::goToStart); };
    collapsedRewindButton.onClick = [this] { perform (Command::rewind); };
    collapsedPlayButton.onClick = [this] { perform (Command::togglePlay); };
    collapsedForwardButton.onClick = [this] { perform (Command::fastForward); };
    collapsedToEndButton.onClick = [this] { perform (Command::goToEnd); };
    forwardButton.onClick = [this] { perform (Command::fastForward); };
    metronomeButton.onClick = [this] { perform (Command::toggleMetronome); };
    metronomeSoloButton.onClick = [this] { toggleMetronomeSolo(); };
    metronomeDots.onClick = [this] { toggleBigMetronome(); };
    metronomeDots.onRightClick = [this] { showMeterMenu(); };

    // 音源の開始・終了位置: 押すと今の位置。右クリックで解除・そこへ移動 (メトロノームの「ここから開始」と同じ)
    for (auto* b : { &sourceStartButton, &sourceEndButton })
    {
        const bool start = b == &sourceStartButton;
        b->setMouseClickGrabsKeyboardFocus (false);
        b->onClick = [this, start] { setSourceRangeHere (start); };
        b->onRightClick = [this, b, start]
        {
            if ((start ? session.sourceStartMs : session.sourceEndMs) <= 0)
                return;

            juce::PopupMenu menu;
            menu.addItem (1, start ? "開始位置を解除"_jp : "終了位置を解除"_jp);
            menu.addItem (2, start ? "開始位置へ移動"_jp : "終了位置へ移動"_jp);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (b),
                                [safe = juce::Component::SafePointer (this), start] (int result)
            {
                if (safe == nullptr)
                    return;
                if (result == 1)
                    safe->clearSourceRange (start);
                if (result == 2 && safe->sourceReady)
                    safe->seekTo ((start ? safe->session.sourceStartMs : safe->session.sourceEndMs) / 1000.0);
            });
        };
        addChildComponent (b);
    }
    updateSourceRangeButtons();

    metronomeStartButton.onClick = [this] { setMetronomeStartHere(); };
    metronomeStartButton.onRightClick = [this]
    {
        if (session.metronomeStartMs <= 0)
            return;

        juce::PopupMenu menu;
        menu.addItem (1, "開始位置を解除"_jp);
        menu.addItem (2, "開始位置へ移動"_jp);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&metronomeStartButton),
                            [safe = juce::Component::SafePointer (this)] (int result)
        {
            if (safe == nullptr)
                return;
            if (result == 1)
                safe->clearMetronomeStart();
            if (result == 2 && safe->sourceReady)
                safe->seekTo (safe->session.metronomeStartMs / 1000.0);
        });
    };
    metronomeDots.setTooltip ("クリックすると、画面の真ん中に大きく出します"_jp);
    metronomeDots.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    loopStartButton.onClick = [this] { perform (Command::setLoopStart); };
    loopEndButton.onClick = [this] { perform (Command::setLoopEnd); };
    loopButton.onClick = [this] { perform (Command::toggleLoop); };
    tunerButton.onClick = [this] { perform (Command::toggleTuner); };
    recordButton.onStopped = [this] { if (isTransportPlaying()) pauseTransport(); };   // 保存の画面で試聴できるように止める

    setUpSlider (speedSlider, 50.0, 200.0, 1.0, session.speedPercent);
    setUpSlider (bpmSlider, Session::minBpm, Session::maxBpm, 1.0, session.bpm);   // 最大 400 (作者の指示 2027-01-02)
    showAsPercent (speedSlider, 1.0);   // 「100%」の形で出す (作者のレイアウト)
    bpmSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 24);
    // 作者の画像 (2026-12-25): BPM の数字は太く (大きさは本文と同じ。18 では大きすぎた。作者の指示 2026-12-25)
    bpmSlider.getProperties().set ("valueFontHeight", DesignTokens::FontSize::body);
    bpmSlider.getProperties().set ("valueBold", true);

    // 速度をダブルクリックすると、原速 (100%) に戻す
    speedSlider.setDoubleClickReturnValue (true, 100.0);
    speedSlider.setTooltip ("ダブルクリックで 100% に戻す"_jp);

    // BPM をダブルクリックすると、この曲に保存されている値に戻す
    bpmSlider.setDoubleClickReturnValue (true, savedBpm);
    bpmSlider.setTooltip ("ダブルクリックで、保存されている BPM に戻す"_jp);

    speedSlider.onValueChange = [this]
    {
        session.speedPercent = (int) speedSlider.getValue();
        engine.setSpeed (session.speedPercent / 100.0);
        scoreClock.setRate (practiceRate(), juce::Time::getMillisecondCounterHiRes());   // タブ譜だけのとき

        if (isYouTube())
        {
            requestedRate = session.speedPercent / 100.0;
            rateRequestedAtMs = juce::Time::getMillisecondCounterHiRes();
            youtube.setRate (requestedRate);   // YouTube が対応する倍率に丸められる (handleYouTubeState で表示を合わせる)
        }
    };
    // BPM のつまみ: 再生の針がいる区間の BPM を変える (作者の指示 2026-12-21。曲の最初の区間なら、今までどおり曲の BPM)
    bpmSlider.onValueChange = [this]
    {
        if (! syncingBpmSlider)
            setSectionBpm (bpmSlider.getValue());
    };

    for (auto* c : std::initializer_list<juce::Component*> {
             &backButton, &saveButton, &settingsButton, &titleLabel, &artistDashLabel, &artistLabel, &statusLabel,
             &positionLabel, &scoreChooseButton, &swapButton, &scoreView, &timeline,
             &splitter, &sidePanelButton,
             &sourceHeading, &toneHeading, &mixerHeading, &offsetHeading,
             &videoView, &sourceInfoLabel, &sourceRemoveButton, &chooseFileButton, &pasteUrlButton,
             &toneButtons[0], &toneButtons[1], &toneButtons[2], &toneButtons[3],
             &toneSummaryLabel, &toneDetailButton, &presetLabel, &presetButtons[0], &presetButtons[1], &presetButtons[2],
             &sourceGainLabel, &guitarGainLabel, &metronomeGainLabel,
             &sourceGainSlider, &guitarGainSlider, &metronomeGainSlider, &sourceMuteButton, &guitarMuteButton,
             &bpmLabel, &bpmSlider, &tapButton, &scoreOffsetLabel, &scoreOffsetControl, &offsetLabel, &offsetControl,
             &scoreStartButton,
             &sideScroll, &tunerButton, &recordButton,
             &playHeading, &speedHeading, &metronomeHeading, &loopHeading,
             &toStartButton, &rewindButton, &playButton, &forwardButton, &toEndButton, &speedSlider, &equalBarsButton,
             &metronomeButton, &metronomeSoloButton, &metronomeDots, &metronomeStartButton,
             &loopStartButton, &loopEndButton, &loopButton })
    {
        addAndMakeVisible (c);

        // スペースキーや Enter キーを、押したボタンではなくこの画面で受け取るため
        c->setMouseClickGrabsKeyboardFocus (false);
        c->setWantsKeyboardFocus (false);
    }

    setWantsKeyboardFocus (true);

    // 右のパネルの、音源のカードより下の部品は、スクロールする入れ物 (sideContent) に移す。
    // 音色のボタンは、同じ入れ物の中にそろって入るので、ラジオボタン (1つだけ選ぶ) はそのまま働く
    for (auto* c : std::initializer_list<juce::Component*> {
             &toneHeading, &toneButtons[0], &toneButtons[1], &toneButtons[2], &toneButtons[3],
             &toneSummaryLabel, &toneDetailButton, &presetLabel, &presetButtons[0], &presetButtons[1], &presetButtons[2],
             &mixerHeading, &sourceGainLabel, &guitarGainLabel, &metronomeGainLabel,
             &sourceGainSlider, &guitarGainSlider, &metronomeGainSlider, &sourceMuteButton, &guitarMuteButton, &metronomeMuteButton,
             &offsetHeading, &bpmLabel, &bpmSlider, &tapButton, &scoreOffsetLabel, &scoreOffsetControl, &offsetLabel, &offsetControl })
        sideContent.addAndMakeVisible (c);

    for (int i = 0; i < Session::maxTabs; ++i)
        for (auto* c : std::initializer_list<juce::Component*> { &tabMidiLabels[(size_t) i], &tabMidiSliders[(size_t) i],
                                                                 &tabMidiMuteButtons[(size_t) i] })
        {
            c->setMouseClickGrabsKeyboardFocus (false);
            c->setWantsKeyboardFocus (false);
            sideContent.addChildComponent (c);
        }
    trackTabs.setMouseClickGrabsKeyboardFocus (false);
    trackTabs.setWantsKeyboardFocus (false);

    sideContent.addChildComponent (pluginCard);
    addChildComponent (pluginCard.getMainView());   // プラグインの画面を左の大きな枠に出すときの部品 (作者の指示)
    sideScroll.setViewedComponent (&sideContent, false);
    sideScroll.setScrollBarsShown (true, false);   // 縦だけ (必要なときだけ出る)
    sideScroll.onScrolled = [this] { updatePluginEditorVisibility(); };

    // URL の欄は、ダブルクリックで文字を入力できるようにする (上でキーボードを受け取らない設定にしたため戻す)
    sourceInfoLabel.setWantsKeyboardFocus (true);

    // チューナーの後ろを暗くする幕 (チューナーを開いたときだけ表示)。クリックするとチューナーを閉じる
    dimOverlay.onClick = [this]
    {
        if (tunerPanel != nullptr) perform (Command::toggleTuner);
        if (tonePanel != nullptr)  toggleTonePanel();
    };
    addChildComponent (dimOverlay);

    // セットリストから開いたときは、速度とループはこの曲順の中だけの設定 (setlist-mode.md 3.6)
    if (settingsResolver.usesOverrides())
    {
        speedHeading.setText ("速度・セトリ専用"_jp, juce::dontSendNotification);
        loopHeading.setText ("ループ・セトリ専用"_jp, juce::dontSendNotification);
        loopHeading.setTooltip ("このループは、このセットリストの中だけで使います (単体のセッションとは別)"_jp);
        speedSlider.setTooltip ("この速度は、このセットリストの中だけで使います。ダブルクリックで 100% に戻す"_jp);
    }

    countdown.onFinished = [this] { startPlayback(); };
    addChildComponent (countdownOverlay);

    setlistBar.onPrevious = [this] { if (onSetlistPrevious != nullptr) onSetlistPrevious(); };
    setlistBar.onNext = [this] { if (onSetlistNext != nullptr) onSetlistNext(); };
    setlistBar.onAutoAdvanceToggled = [this] (bool resume) { if (onSetlistAutoAdvanceToggled != nullptr) onSetlistAutoAdvanceToggled (resume); };
    addChildComponent (setlistBar);
    setlistBar.setVisible (openContext.isSetlist());

    applyAppSettings();
    settings.addChangeListener (this);
    if (auto* network = NetworkMonitor::getInstance())
        network->addChangeListener (this);   // つながったら YouTube を読み込む (オフラインモード)
    lookAndFeelChanged();

    setTransportEnabled (false);  // 音源の読み込みが終わってから有効にする

    // VST は、練習画面が出てから作る (releasePluginCreation)。それまでは、読み込みを頼むだけで作らない
    engine.holdPluginCreation (true);
    juce::Timer::callAfterDelay (pluginCreationMaxHoldMs, [safe = juce::Component::SafePointer (this)]
    {
        if (safe != nullptr)
            safe->releasePluginCreation();
    });

    applySessionToEngine();
    loadDriveTone();   // 「歪み」の音色 (同梱)。一度読み込めば、ほかの曲を開いても読み込み直さない
    updateTrackTabs();
    updatePresetButtons();
    updateSourceUi();
    loadSource();
    setUpYouTube();
    loadScore();
    if (isFreePlay())
        setUpFreePlay();
    startTimerHz (30);
    updateLoading();   // 音源もタブ譜も無いときなどは、すぐに消す

    // 画面の書き換えのタイミング (VBlank) で針・ローディング・フェードを更新する。
    // Timer は画面と同期しないため、144 Hz など高リフレッシュレートの画面では針がカクつく。
    // VBlankAttachment は毎フレーム呼ばれるので、どのリフレッシュレートでもなめらかになる。
    frameVBlank = std::make_unique<juce::VBlankAttachment> (this, [this] (double /*ts*/)
    {
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        // 再生バーの針 (毎フレーム最新の位置で描き直す)
        const auto pos = getPosition(), len = getLength();
        timeline.setState (pos, len,
                           session.loopStartMs / 1000.0, session.loopEndMs / 1000.0, session.loopEnabled);
        timeline.setRange (session.sourceStartMs > 0 ? session.sourceStartMs / 1000.0 : -1.0,
                           session.sourceEndMs   > 0 ? session.sourceEndMs   / 1000.0 : -1.0);
        // ローディングの回る弧
        if (loading)
            loadingOverlay.repaint();
        // 下の帯の ▶ フェード
        updateBottomCollapseFade (nowMs);
    });

    // ラジアルメニュー: マウスの左右を同時に (または真ん中のボタンを) 0.2 秒押し続けると、カーソルのところに出る
    radialMenu = std::make_unique<RadialMenu> (*this, [this] { return makeRadialItems(); });
    radialMenu->onOpenChanged = [this] (bool open) { scoreViewer.setFrozen (open); };   // 出している間、タブ譜を止める
}

SessionScreen::~SessionScreen()
{
    // フリー演奏: 最後の変更を保存し、鳴らしていたメトロノームを止める (タブを切り替えた・アプリを閉じた)
    if (isFreePlay())
    {
        saveFreePlayIfChanged();
        engine.setMetronomeSolo (false);
    }

    settings.removeChangeListener (this);
    if (auto* network = NetworkMonitor::getInstance())
        network->removeChangeListener (this);
    engine.holdPluginCreation (false);   // 出る前に閉じたときも、待たせたままにしない

    if (isYouTube())
    {
        // プレイヤーは MainComponent のもの。止めて隠し、次の画面のために返す
        youtube.onStateChanged = nullptr;
        youtube.onError = nullptr;
        youtube.onVideoUnavailable = nullptr;
        youtube.unload();
        engine.clearExternalClock();
    }
    youtube.hide();

    // カウントダウンの表示と、タブ譜の音 (MIDI) は WebView のページの中にあるので、次の画面のために消す・止める
    scoreViewer.setMidiTracks ({});
    youtube.showCountdown (0);
    scoreViewer.showCountdown (0);

    // プラグインはエンジンのもの (次の画面でも使える)。この画面の編集画面だけを消し、知らせの受け取りをやめる
    engine.onPluginToneAboutToReplace = nullptr;
    engine.onPluginToneChanged = nullptr;
    pluginCard.deleteEditor();

    youtube.onKey = nullptr;
    youtube.onClicked = nullptr;
    youtube.onShowPanel = nullptr;
    youtube.setPanelButtonShown (false);
    scoreViewer.onLoaded = nullptr;
    scoreViewer.onError = nullptr;
    scoreViewer.onBarClicked = nullptr;
    scoreViewer.onKey = nullptr;
    scoreViewer.onPdfContext = nullptr;
    scoreViewer.onPdfSeek = nullptr;
    scoreViewer.onNoteEdited = nullptr;
    scoreViewer.onEditModeChanged = nullptr;
    scoreViewer.onEditContext = nullptr;
    scoreViewer.onUndoInsert = nullptr;
    scoreViewer.onPreviewLoaded = nullptr;
    scoreViewer.setCursorHidden (false);   // ほかの画面でもページを使うので、カーソルを戻しておく
    youtube.setCursorHidden (false);
    scoreViewer.endEditing();
    scoreViewer.hide();

    engine.setPlaying (false);
    engine.setMetronomeEnabled (false);
    engine.setMetronomeSolo (false);
    engine.clearSource();
}

//==============================================================================
void SessionScreen::applySessionToEngine()
{
    selectTone (session.tonePresetId == namTonePresetId    ? namToneIndex
              : session.tonePresetId == pluginTonePresetId ? pluginToneIndex
                                                           : findTonePresetIndex (session.tonePresetId), false);
    engine.setInputGainDb ((float) session.inputGainDb);
    engine.setNoiseGateDb ((float) session.noiseGateDb);
    loadNamTone();

    // VST を使うセッションなら、プラグインを読み込み、保存した状態 (選んだ音色・つまみ) に戻す。
    // プリセット 1・2・3 の VST も、すべて読み込んでおく (押したときに、すぐ切り替わるように)
    setUpPluginSlots();
    applySourceGain();
    applyGuitarGain();
    applyMetronomeGain();
    engine.setSpeed (session.speedPercent / 100.0);
    engine.setBpm (session.bpm);
    engine.setMetronomeEnabled (false);
    setSyncOffset (session.syncOffsetMs);
    setScoreOffset (session.scoreOffsetMs);
    updateScoreStartButton();   // 「ここから流す」の文字 (以後はタイマーで合わせる)
    updateLoop();
    updateSwapUi();
}

void SessionScreen::setTransportEnabled (bool enabled)
{
    for (auto* button : std::initializer_list<juce::Button*> { &toStartButton, &rewindButton, &playButton, &forwardButton, &toEndButton })
        button->setEnabled (enabled);
    for (auto* button : collapsedTransportButtons())
        button->setEnabled (enabled);

    // PDF のタブ譜だけのときは、下の帯のループ (A・B・繰り返す) は使えない (作者の指示 2026-12-20)。
    // PDF には小節が無く、A・B の位置がページのどこか分からないため。繰り返しは、PDF を右クリックして置く
    const auto pdfOnly = isPdfOnly();
    for (auto* button : std::initializer_list<juce::Button*> { &loopStartButton, &loopEndButton, &loopButton })
        button->setEnabled (enabled && ! pdfOnly);

    if (pdfOnly)
    {
        const auto hint = "PDF のタブ譜だけのときは、タブ譜を右クリックして「ここから繰り返し」「ここまで繰り返し」で繰り返しを置きます"_jp;
        for (auto* button : std::initializer_list<juce::Button*> { &loopStartButton, &loopEndButton, &loopButton })
            button->setTooltip (hint);
    }
    else
    {
        loopStartButton.setTooltip ("今の位置にいちばん近い小節の頭を、くり返しの始まり (A) にします"_jp);
        loopEndButton.setTooltip ("今弾いている小節を、くり返しの最後 (B) にします。その小節の終わりまで弾いてから A に戻ります"_jp);
        loopButton.setTooltip ({});
        updateLoop();   // 決めてあれば「○〜○ 小節目をくり返します」
    }
}

bool SessionScreen::isPdfOnly() const
{
    return session.isPdfScore() && isScoreOnly();
}

//==============================================================================
// 音源: ローカルのファイル
void SessionScreen::loadSource()
{
    if (! isLocalSource())
        return;

    const juce::File file (session.sourcePath);
    if (! file.existsAsFile())
    {
        handleSourceFailed ("音源ファイルが見つかりません: "_jp + session.sourcePath);
        return;
    }

    setStatus ("音源を読み込み中…"_jp);

    // 再生を始める位置 (音源の開始位置) のところから展開し、そこができたらすぐ再生できるようにする (残りは展開しながら)
    engine.loadSourceAsync (file, getPlayStart(), [safe = juce::Component::SafePointer (this)] (bool succeeded, const juce::String& error)
    {
        if (safe == nullptr || ! safe->isLocalSource())
            return;

        if (! succeeded)
        {
            safe->handleSourceFailed (error);
            return;
        }

        safe->sourceReady = true;
        safe->setStatus ({});
        safe->setTransportEnabled (true);
        safe->recordLength (safe->engine.getSourceLengthSeconds());
        safe->handleSourceReady();
    });
}

//==============================================================================
// 音源: YouTube (設計書 v0.7 3.2、5.2)
void SessionScreen::setUpYouTube()
{
    if (! isYouTube())
        return;

    const auto videoId = YouTubeUrl::extractVideoId (session.youtubeUrl);
    if (videoId.isEmpty())
    {
        setStatus ("YouTube の URL から動画を特定できません"_jp);
        videoView.setText ("YouTube の URL から動画を特定できません\n"_jp + session.youtubeUrl);
        return;
    }

    youtube.onStateChanged = [this] { handleYouTubeState(); };
    youtube.onError = [this] (const juce::String& message)
    {
        if (sourceReady)
            setStatus (message);
        else
            handleSourceFailed (message);
    };

    // 選んでいた動画が消された・非公開になった (作者の指示): 音源を「なし」にして、選び直せるようにする。
    // ページからの知らせの途中でプレイヤーを片付けないよう、次のメッセージで外す
    youtube.onVideoUnavailable = [this] (const juce::String& message)
    {
        handleSourceFailed (message);   // セットリストの自動送り・カウントダウンを止める
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this), message]
        {
            if (safe == nullptr || ! safe->isYouTube())
                return;
            safe->removeSource();
            safe->setStatus (message + "。音源を選び直してください"_jp);
        });
    };

    // オフラインモード (作者の指示 2026-12-26): つながっていなければ読み込まず、動画の場所に案内を出して待つ。
    // つながったら changeListenerCallback がここをもう一度呼ぶ
    youtubeWaitingForNetwork = ! NetworkMonitor::isOnline();
    if (youtubeWaitingForNetwork)
    {
        youtube.unload();   // 前の曲の動画が残っていれば止める (プレイヤーは 1 つを使い回すため)
        const auto message = "インターネットにつながっていません\nつながると、自動で読み込みます"_jp;
        youtube.showMessage (message);
        videoView.setText (message);
        setStatus ("インターネットにつながっていません。つながると YouTube を読み込みます"_jp);
        placeWebViews();
        return;
    }
    youtube.showMessage ({});

    setStatus ("YouTube を読み込み中…"_jp);
    requestedRate = session.speedPercent / 100.0;
    applySourceGain();
    youtube.load (videoId, YouTubeUrl::extractStartSeconds (session.youtubeUrl));
    placeWebViews();
}

void SessionScreen::handleYouTubeState()
{
    const auto& state = youtube.getState();

    // メトロノームを YouTube の時計に合わせる
    engine.setExternalClock (state.time, state.rate, youtube.isPlaying());

    if (state.videoReady && ! sourceReady)
    {
        sourceReady = true;
        setStatus ({});
        setTransportEnabled (true);

        // 動画の準備ができる前に送った設定は捨てられるので、ここでもう一度送る
        rateRequestedAtMs = juce::Time::getMillisecondCounterHiRes();
        youtube.setRate (requestedRate);
        applySourceGain();
        updateLoop();
        recordLength (state.duration);
        handleSourceReady();

        if (onVideoReady != nullptr)
            onVideoReady();
    }

    // YouTube 側 (プレイヤーの歯車) で速度を変えたら、アプリの表示も合わせる。
    // アプリから頼んだ直後は、まだ古い速度が届くことがあるので、少し待ってから比べる
    const auto sinceRequest = juce::Time::getMillisecondCounterHiRes() - rateRequestedAtMs;
    if (sourceReady && state.rate > 0.0 && std::abs (state.rate - requestedRate) > 0.001 && sinceRequest > 600.0)
    {
        requestedRate = state.rate;
        session.speedPercent = juce::roundToInt (state.rate * 100.0);
        speedSlider.setValue (session.speedPercent, juce::dontSendNotification);
    }
}

void SessionScreen::changeYouTubeUrl (const juce::String& newUrl)
{
    const auto url = newUrl.trim();

    if (url == session.youtubeUrl)
        return;

    if (YouTubeUrl::extractVideoId (url).isEmpty())
    {
        setStatus ("YouTube の URL ではありません。元の URL に戻しました"_jp);
        sourceInfoLabel.setText (session.youtubeUrl, juce::dontSendNotification);
        return;
    }

    // 新しい動画を読み込み直す。保存するまで、セッションには「未保存の変更」として残る
    session.youtubeUrl = url;
    sourceReady = false;
    setTransportEnabled (false);
    engine.clearExternalClock();
    setUpYouTube();
    grabKeyboardFocus();   // Space などのキー操作を、練習画面に戻す
}

//==============================================================================
// 音源を外す・選び直す
void SessionScreen::requestRemoveSource()
{
    const auto what = isYouTube() ? "YouTube のリンク"_jp : "音源ファイル"_jp;

    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::NoIcon)
                       .withTitle ("音源を外す"_jp)
                       .withMessage (what + "を外しますか？\n外したあと、ファイルか YouTube の URL を選び直せます。\n(保存するまで、セッションのファイルは変わりません)"_jp)
                       .withButton ("外す"_jp)
                       .withButton ("キャンセル"_jp)
                       .withAssociatedComponent (this);

    AppDialog::showAsync (options, [safe = juce::Component::SafePointer (this)] (int result)
    {
        if (safe != nullptr && result == 1)
            safe->removeSource();
    });
}

void SessionScreen::removeSource()
{
    if (isYouTube())
    {
        youtube.onStateChanged = nullptr;
        youtube.onError = nullptr;
        youtube.onVideoUnavailable = nullptr;
        youtube.unload();
        youtube.hide();
        engine.clearExternalClock();
    }

    engine.setPlaying (false);
    engine.clearSource();

    session.sourceType = SourceType::none;
    session.sourcePath = {};
    session.youtubeUrl = {};
    sourceReady = false;
    setTransportEnabled (false);

    updateSourceUi();
    setStatus ("音源を選んでください (ファイルか YouTube の URL)"_jp);
}

void SessionScreen::chooseSourceFile()
{
    fileChooser = std::make_unique<juce::FileChooser> ("音源ファイルを選ぶ"_jp, juce::File(), audioFilePatterns);
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe = juce::Component::SafePointer (this)] (const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (safe == nullptr || file == juce::File())
            return;

        if (safe->isYouTube())
            safe->removeSource();

        safe->session.sourceType = SourceType::local;
        safe->session.sourcePath = file.getFullPathName();
        safe->session.youtubeUrl = {};
        safe->sourceReady = false;
        safe->updateSourceUi();
        safe->loadSource();
    });
}

void SessionScreen::pasteYouTubeUrl()
{
    // クリップボードは、このボタンを押したときだけ読む (設計書 4.1 の 2)
    const auto text = juce::SystemClipboard::getTextFromClipboard().trim();

    if (YouTubeUrl::extractVideoId (text).isEmpty())
    {
        AppDialog::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon,
                                                "YouTube の URL ではありません"_jp,
                                                "YouTube の動画ページの URL をコピーしてから、もう一度押してください。"_jp);
        return;
    }

    engine.setPlaying (false);
    engine.clearSource();

    session.sourceType = SourceType::youtube;
    session.youtubeUrl = text;
    session.sourcePath = {};
    sourceReady = false;
    updateSourceUi();
    setUpYouTube();
}

void SessionScreen::updateSourceUi()
{
    // 音源の種類によって、動画の枠・その下の欄・選び直しのボタンを切り替える
    sourceInfoLabel.setEditable (false, isYouTube(), false);

    if (isYouTube())
    {
        videoView.setText ("YouTube を準備しています…"_jp);
        sourceInfoLabel.setText (session.youtubeUrl, juce::dontSendNotification);
        sourceInfoLabel.setTooltip ("ダブルクリックで URL を変更。Enter で読み込み直します"_jp);
    }
    else if (isLocalSource())
    {
        videoView.setText ("ローカル音源\n"_jp + juce::File (session.sourcePath).getFileName());
        sourceInfoLabel.setText (juce::File (session.sourcePath).getFileName(), juce::dontSendNotification);
        sourceInfoLabel.setTooltip (session.sourcePath);
    }
    else
    {
        videoView.setText ("音源がありません\nファイルか YouTube の URL を選んでください"_jp);
        sourceInfoLabel.setText ({}, juce::dontSendNotification);
        sourceInfoLabel.setTooltip ({});
    }

    updateSwapUi();
    updateEmptyPrompt();
    resized();
}

//==============================================================================
// タブ譜 (設計書 #5、PoC-3)
void SessionScreen::loadScore()
{
    scoreViewer.onLoaded = [this] (double tempo)
    {
        setStatus ({});
        juce::ignoreUnused (tempo);
        updateLoop();          // タブ譜の拍子が分かったので、A・B の小節の番号を出し直す
        updateSkipButtons();   // 小節が分かったので、戻る・進むを小節単位にする
        setUpTabTrack();       // トラックが分かったので、今のタブのトラックを決める
        sentCursorTempos = { TempoMap::Change { -1.0, 0.0 } };   // 読み込んだページに、カーソルのテンポを送り直す
    };
    scoreViewer.onError = [this] (const juce::String& message) { setStatus ("タブ譜: "_jp + message); };

    scoreViewer.setColours (theme.getPalette());
    applyVideoBackground();
    scoreEdits.clear();   // タブ譜を読み直すと、ページの編集は消える
    loadedScorePath = session.scorePath();
    scoreViewer.load (currentScoreFile(), juce::jmax (0, session.tab().track));
    updateScoreUi();
}

void SessionScreen::chooseScoreFile()
{
    fileChooser = std::make_unique<juce::FileChooser> ("タブ譜ファイルを選ぶ"_jp, juce::File(), scoreFilePatterns);
    // PDF はいくつか選べる (名前の順で、1 つ目を今のタブ、2 つ目からを新しいタブに)
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectMultipleItems,
                              [safe = juce::Component::SafePointer (this)] (const juce::FileChooser& chooser)
    {
        const auto files = chooser.getResults();
        if (safe != nullptr && ! files.isEmpty())
            safe->useScoreFiles (files);
    });
}

// 選んだタブ譜のファイルを、今のタブに入れる (Guitar Pro・MusicXML は1つ。PDF をいくつか選んだら、2 つ目からは新しいタブ)
void SessionScreen::useScoreFiles (const juce::Array<juce::File>& files)
{
    auto safe = juce::Component::SafePointer (this);
    {
        // ほかのタブにタブ譜があれば、同じ曲の別のパートとみなす: ループ・BPM はそのまま (作者の指示 2026-12-25)。
        // 初めてのタブ譜なら、前のループ (A・B) は使えないので 0 に戻し、BPM はタブ譜のテンポにする (設計書 #11)
        bool otherTabsHaveScore = false;
        for (int i = 0; i < (int) safe->session.tabs.size(); ++i)
            otherTabsHaveScore = otherTabsHaveScore || (i != safe->session.activeTab && safe->session.tabs[(size_t) i].hasFile());

        const auto added = safe->session.setScoreFiles (files);
        safe->pdfPendingRepeatStart = -1.0;

        if (! otherTabsHaveScore)
        {
            safe->session.loopStartMs = safe->session.loopEndMs = 0;
            safe->session.loopEnabled = false;
            safe->updateLoop();
        }

        safe->loadScore();
        safe->resized();   // タブの数・見出しが変わる

        if (added > 0)
            safe->setStatus ("PDF を "_jp + juce::String (added + 1) + " つ入れました (タブ "_jp + juce::String (added + 1) + " つ)"_jp);

        if (otherTabsHaveScore)
            return;   // テンポ・曲の詳細は、最初のタブ譜のまま

        // 新しく選んだタブ譜のテンポを、BPM にする (設計書 #11: BPM はタブ譜を優先)
        safe->scoreViewer.onLoaded = [safe] (double tempo)
        {
            if (safe == nullptr)
                return;

            safe->updateLoop();
            safe->updateSkipButtons();
            safe->setUpTabTrack();

            // 曲の詳細も、タブ譜に書かれていれば入れる (一覧に出る)。
            // チューニングはタブ譜ごとに違うので上書きし、アーティストは空のときだけ入れる
            if (safe->scoreViewer.getScoreTuning().isNotEmpty())
                safe->session.tuning = safe->scoreViewer.getScoreTuning();
            if (safe->session.artist.isEmpty())
                safe->session.artist = safe->scoreViewer.getScoreArtist();

            if (tempo <= 0.0)
                return;

            safe->setBaseBpm (tempo);
            safe->session.tempoOrigin = TempoOrigin::score;
            safe->setStatus ("タブ譜のテンポ (BPM "_jp + juce::String (juce::roundToInt (tempo)) + ") にしました"_jp);
        };
    }
}

// タブ譜の拍・小節の挿入 (作者の指示: 編集中に右クリック → 拍か小節かを選び、選んでいる場所の後ろに入れる)。
// 挿入は、ページの楽譜をその場で組み替えるのではなく、編集 (scoreEdits) に足し、ファイルの楽譜に当てたものを
// ページに読み直させる (alphaTab が楽譜を一から組み立てるので、小節の番号・拍の長さ・タブ譜の音が必ずそろう)
void SessionScreen::showInsertMenu (const GpScoreEdit::NoteEdit& place)
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("後ろに挿入"_jp);
    menu.addItem (1, "拍を挿入 (同じ長さ。選んでいる弦に 0 フレット)"_jp);
    menu.addItem (2, "小節を挿入 (同じ拍子の空の小節。すべてのトラック)"_jp);

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                        [safe = juce::Component::SafePointer (this), place, file = currentScoreFile()] (int result)
    {
        if (safe == nullptr || result == 0 || safe->currentScoreFile() != file)
            return;
        safe->insertIntoScore (place, result == 2);
    });
}

void SessionScreen::insertIntoScore (const GpScoreEdit::NoteEdit& place, bool bar)
{
    auto select = place;   // 読み直したあとに選ぶ場所
    select.tuning.clear();

    if (bar)
    {
        GpScoreEdit::NoteEdit insert;
        insert.kind = GpScoreEdit::Kind::insertBar;
        insert.slot = place.slot;
        insert.masterBar = place.masterBar;
        GpScoreEdit::addEdit (scoreEdits, insert);

        select.masterBar = place.masterBar + 1;   // 入れた小節の最初の拍
        select.voice = 0;
        select.beat = 0;
        setStatus ("小節を挿入しました ("_jp + juce::String (place.masterBar + 2) + " 小節目)。保存すると .gp に書き込みます。Ctrl+Z で戻せます"_jp);
    }
    else
    {
        auto insert = place;
        insert.kind = GpScoreEdit::Kind::insertBeat;
        insert.tuning.clear();
        GpScoreEdit::addEdit (scoreEdits, insert);

        // 入れた拍の、選んでいる弦に 0 フレットの音 (数字キーで、すぐに変えられる)
        auto add = place;
        add.kind = GpScoreEdit::Kind::add;
        add.beat = place.beat + 1;
        add.fret = 0;
        GpScoreEdit::addEdit (scoreEdits, add);

        select.beat = place.beat + 1;
        setStatus ("拍を挿入しました。数字キーでフレットを変えられます。保存すると .gp に書き込みます。Ctrl+Z で戻せます"_jp);
    }

    scoreViewer.reloadWithEdits (scoreEdits, juce::jmax (0, session.tab().track), select);
}

void SessionScreen::undoInsert()
{
    // ページで戻せる編集が無いときの Ctrl+Z: 最後の挿入と、そのあとの編集を外して、読み直す
    // (挿入の前の編集は、読み直したときにページの「元に戻す」から消えているので、ここでは戻さない)
    const auto last = std::find_if (scoreEdits.rbegin(), scoreEdits.rend(),
                                    [] (const GpScoreEdit::NoteEdit& e) { return GpScoreEdit::isInsert (e.kind); });
    if (last == scoreEdits.rend())
    {
        setStatus ("これ以上は元に戻せません"_jp);
        return;
    }

    auto select = *last;
    select.tuning.clear();
    if (select.kind == GpScoreEdit::Kind::insertBar)
    {
        select.voice = 0;
        select.beat = 0;
    }
    scoreEdits.erase (std::prev (last.base()), scoreEdits.end());

    setStatus (select.kind == GpScoreEdit::Kind::insertBar ? "小節の挿入を元に戻しました"_jp : "拍の挿入を元に戻しました"_jp);
    scoreViewer.reloadWithEdits (scoreEdits, juce::jmax (0, session.tab().track), select);
}

// PDF の繰り返し (作者の指示: 繰り返し記号を手で置き、決めた回数だけ戻って流す)。
// PDF の上で右クリック → 「ここから繰り返し」を置き、終わりで右クリック → 「ここまで繰り返し」で回数を選ぶ
void SessionScreen::sendPdfRepeats()
{
    juce::Array<juce::var> list;
    for (const auto& r : session.tab().pdfRepeats)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("start", r.start);
        object->setProperty ("end", r.end);
        object->setProperty ("count", r.count);
        list.add (juce::var (object));
    }
    scoreViewer.setPdfRepeats (list, pdfPendingRepeatStart);
}

void SessionScreen::showPdfRepeatMenu (double position, int repeat)
{
    if (! session.isPdfScore())
        return;

    auto& repeats = session.tab().pdfRepeats;
    const auto onRepeat = juce::isPositiveAndBelow (repeat, (int) repeats.size());
    enum { startId = 1, cancelStartId = 2, removeId = 3, removeAllId = 4, endBase = 100, countBase = 200 };

    juce::PopupMenu menu;
    menu.addItem (startId, "ここから繰り返し"_jp);

    juce::PopupMenu endMenu;
    for (int n = 2; n <= Session::maxPdfRepeatCount; ++n)
        endMenu.addItem (endBase + n, juce::String (n) + " 回弾く"_jp);
    const auto canEnd = pdfPendingRepeatStart >= 0.0 && position > pdfPendingRepeatStart;
    menu.addSubMenu (canEnd ? "ここまで繰り返し"_jp : "ここまで繰り返し (先に「ここから繰り返し」)"_jp, endMenu, canEnd);

    if (pdfPendingRepeatStart >= 0.0)
        menu.addItem (cancelStartId, "置きかけの「ここから」を消す"_jp);

    if (onRepeat)
    {
        menu.addSeparator();
        juce::PopupMenu countMenu;
        for (int n = 2; n <= Session::maxPdfRepeatCount; ++n)
            countMenu.addItem (countBase + n, juce::String (n) + " 回弾く"_jp, true, repeats[(size_t) repeat].count == n);
        menu.addSubMenu ("この繰り返しの回数"_jp, countMenu);
        menu.addItem (removeId, "この繰り返しを消す"_jp);
    }

    menu.addSeparator();
    menu.addItem (removeAllId, "繰り返しをすべて消す"_jp, ! repeats.empty() || pdfPendingRepeatStart >= 0.0);

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                        [safe = juce::Component::SafePointer (this), position, repeat,
                         file = session.scorePath()] (int result)
    {
        // メニューを出している間に、表示する PDF が変わっていたら何もしない
        if (safe == nullptr || result == 0 || safe->session.scorePath() != file)
            return;

        auto& list = safe->session.tab().pdfRepeats;
        if (result == startId)
        {
            safe->pdfPendingRepeatStart = position;
            safe->setStatus ("繰り返しの始めを置きました。終わりの場所で右クリックし「ここまで繰り返し」を選んでください"_jp);
        }
        else if (result == cancelStartId)
        {
            safe->pdfPendingRepeatStart = -1.0;
        }
        else if (result > endBase && result <= endBase + Session::maxPdfRepeatCount)
        {
            if (Session::addPdfRepeat (list, { safe->pdfPendingRepeatStart, position, result - endBase }))
                safe->setStatus ("繰り返しを置きました ("_jp + juce::String (result - endBase) + " 回弾く)"_jp);
            safe->pdfPendingRepeatStart = -1.0;
        }
        else if (result > countBase && result <= countBase + Session::maxPdfRepeatCount)
        {
            if (juce::isPositiveAndBelow (repeat, (int) list.size()))
                list[(size_t) repeat].count = result - countBase;
        }
        else if (result == removeId)
        {
            if (juce::isPositiveAndBelow (repeat, (int) list.size()))
                list.erase (list.begin() + repeat);
        }
        else if (result == removeAllId)
        {
            list.clear();
            safe->pdfPendingRepeatStart = -1.0;
        }

        safe->sendPdfRepeats();
    });
}

// 名前を入れてもらう (アプリの中の入力画面。maxLength 字まで。空にすると、元の名前に戻る)
void SessionScreen::askName (const juce::String& title, const juce::String& initial, int maxLength,
                             std::function<void (const juce::String&)> onOk)
{
    auto* dialog = new AppDialog (title, juce::String (maxLength) + " 字まで。空にすると、元の名前に戻ります"_jp,
                                  juce::MessageBoxIconType::NoIcon, this);
    dialog->addTextEditor ("name", initial);
    if (auto* editor = dialog->getTextEditor ("name"))
        editor->setInputRestrictions (maxLength);
    dialog->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    dialog->addButton ("キャンセル"_jp, 0, juce::KeyPress (juce::KeyPress::escapeKey));
    dialog->enterModalState (true, juce::ModalCallbackFunction::create ([dialog, onOk] (int result)
    {
        if (result == 1 && onOk != nullptr)
            onOk (dialog->getTextEditorContents ("name").trim().substring (0, 64));
    }), true);
}

// 今のタブのタブ譜を外す (タブは残し、「＋ タブ譜を選択」にする)
void SessionScreen::removeScore()
{
    session.tab().setFile ({});
    pdfPendingRepeatStart = -1.0;
    loadScore();
    updateLoop();   // 4/4 の小節に戻るので、小節の番号を出し直す
    updateSkipButtons();
    updateTrackTabs();
}

void SessionScreen::updateScoreUi()
{
    const juce::File file (session.scorePath());
    updatePdfUi();

    if (session.scorePath().isNotEmpty() && ! file.existsAsFile())
        setStatus ("タブ譜のファイルが見つかりません: "_jp + session.scorePath());

    updateSwapUi();
    updateEmptyPrompt();
    placeWebViews();
}

// PDF のタブ譜のとき: 「小節を同じ幅に」は使えない (小節の情報が無い)。
// タブの右に「速さ ○ %」(流れる速さ) を出す。小節の操作 (ループ・戻る・進む) は、小節が無いので自動で秒単位になる
void SessionScreen::updatePdfUi()
{
    const auto pdf = session.isPdfScore();
    const auto hasScore = session.scorePath().isNotEmpty();
    const auto layoutChanged = pdf != pdfSpeedSlider.isVisible() || hasScore != scoreStartButton.isVisible();
    pdfSpeedLabel.setVisible (pdf);
    pdfSpeedSlider.setVisible (pdf);
    // PDF のときは「小節を同じ幅に」を隠す (使えないうえに、「速さ」の欄のぶん幅が足りず、「ここから流す」が見えなくなるため)
    equalBarsButton.setVisible (hasScore && ! pdf);
    // タブ譜が無いときは、タブ譜のためのボタンを出さない (作者の指示: 今のセッションと関係ないボタンは隠す)。
    // タブ譜を読み込んだら出す
    scoreStartButton.setVisible (hasScore);

    if (pdf)
    {
        scoreViewer.setPdfSpeedPercent (session.pdfSpeedPercent);
        sendPdfRepeats();
    }

    updateTrackTabs();
    if (layoutChanged)
        resized();   // 見出しの並びが変わる
}

void SessionScreen::updateEmptyPrompt()
{
    const auto empty = ! hasSource() && session.scorePath().isEmpty();
    scoreView.setEmptySession (empty);

    // 音源はあるがタブ譜が無く、左の大きな枠がタブ譜のとき: 真ん中に「＋ タブ譜を選択」だけ (作者の指示 2026-12-16)
    const auto noScore = hasSource() && session.scorePath().isEmpty() && ! isSwapped();
    scoreView.setNoScore (noScore);

    for (auto* b : { &emptyFileButton, &emptyUrlButton })
        b->setVisible (empty);
    emptyScoreButton.setVisible (empty || noScore);

    if (noScore)
    {
        emptyScoreButton.setBounds (scoreView.getBounds().withSizeKeepingCentre (juce::jmin (scoreView.getWidth() - 40, 200), 48));
        emptyScoreButton.toFront (false);
        return;
    }

    if (! empty)
        return;

    // 真ん中に横に3つ並べる (案内の文の下)
    auto row = scoreView.getBounds().withSizeKeepingCentre (juce::jmin (scoreView.getWidth() - 40, 3 * 200 + 2 * 12), 48)
                                    .translated (0, 30);
    const auto width = (row.getWidth() - 2 * 12) / 3;
    emptyScoreButton.setBounds (row.removeFromLeft (width));
    row.removeFromLeft (12);
    emptyFileButton.setBounds (row.removeFromLeft (width));
    row.removeFromLeft (12);
    emptyUrlButton.setBounds (row);

    for (auto* b : std::initializer_list<juce::TextButton*> { &emptyScoreButton, &emptyFileButton, &emptyUrlButton })
        b->toFront (false);
}

//==============================================================================
double SessionScreen::getPosition() const
{
    if (isScoreOnly())
        return scoreClock.getPosition (juce::Time::getMillisecondCounterHiRes());
    return isYouTube() ? youtube.getEstimatedTime() : engine.getPositionSeconds();
}

double SessionScreen::getLength() const
{
    if (isScoreOnly())
        return getScoreLengthSeconds();
    return isYouTube() ? youtube.getState().duration : engine.getSourceLengthSeconds();
}

bool SessionScreen::isTransportPlaying() const
{
    if (isScoreOnly())
        return scoreClock.isPlaying();
    return isYouTube() ? youtube.isPlaying() : (isLocalSource() && engine.isPlaying());
}

void SessionScreen::seekTo (double seconds)
{
    if (isScoreOnly())
        scoreClock.seek (clampToLength (seconds), juce::Time::getMillisecondCounterHiRes());
    else if (isYouTube())
        youtube.seek (seconds);
    else
        engine.seekSeconds (seconds);
}

void SessionScreen::pauseTransport()
{
    if (isScoreOnly())
        scoreClock.pause (juce::Time::getMillisecondCounterHiRes());
    else if (isYouTube())
        youtube.pause();
    else
        engine.setPlaying (false);
}

//==============================================================================
// タブ譜だけで再生する (音源が無いとき)
bool SessionScreen::isScoreOnly() const
{
    if (hasSource() || session.scorePath().isEmpty())
        return false;

    // PDF: 小節の情報は無いが、BPM に合わせて流せるので、タブ譜の時計で再生する (作者の指示)。
    // 曲の長さは分からないので、再生バーは進まず、最後で止まることもない (止めるまで流れる)。
    // 読み込みが終わったかではなくファイルがあるかで決める (リード・バッキングを切り替えて読み直す間に、時計が 0 に戻らないように)
    if (session.isPdfScore())
        return currentScoreFileExists();

    return ! scoreViewer.getBarStartBeats().empty();
}

bool SessionScreen::currentScoreFileExists() const
{
    const auto path = session.scorePath();
    const auto nowMs = juce::Time::getMillisecondCounterHiRes();
    if (path != scoreExistsPath || nowMs - scoreExistsCheckedMs >= 1000.0)
    {
        scoreExistsPath = path;
        scoreExistsCheckedMs = nowMs;
        scoreExists = path.isNotEmpty() && juce::File (path).existsAsFile();
    }
    return scoreExists;
}

// 下の帯の「速度」は音源の速度 (作者の指示)。音源が無い PDF のセッションでは使えない
// (PDF の流れる速さは、見出しの「タブ譜が流れる速度」で決める)。
// .gp だけのセッションは、タブ譜の音 (MIDI) が音源の代わりなので、今までどおり使える
bool SessionScreen::usesPracticeSpeed() const
{
    return hasSource() || ! session.isPdfScore();
}

double SessionScreen::practiceRate() const
{
    return usesPracticeSpeed() ? session.speedPercent / 100.0 : 1.0;
}

void SessionScreen::updateSpeedEnabled (double nowMs)
{
    const auto usable = usesPracticeSpeed();
    if (speedSlider.isEnabled() == usable)
        return;

    speedSlider.setEnabled (usable);   // 使えないときは薄くなる (値はそのまま残し、音源を入れたらまた効く)
    speedHeading.setAlpha (usable ? 1.0f : 0.5f);
    scoreClock.setRate (practiceRate(), nowMs);
}

double SessionScreen::clampToLength (double seconds) const
{
    // 長さが分からない (PDF だけ) ときは、0 より前に行かないようにだけする
    const auto length = getLength();
    return length > 0.0 ? juce::jlimit (0.0, length, seconds) : juce::jmax (0.0, seconds);
}

double SessionScreen::clampToPlayRange (double seconds) const
{
    seconds = clampToLength (seconds);
    const auto length = getLength();

    if (session.loopEnabled && session.loopEndMs > session.loopStartMs)
        return juce::jlimit (session.loopStartMs / 1000.0, session.loopEndMs / 1000.0, seconds);

    const auto start = getPlayStart();
    const auto end = getPlayEnd (length);
    if (end > start)
        return juce::jlimit (start, end, seconds);
    return juce::jmax (start, seconds);
}

double SessionScreen::getScoreLengthSeconds() const
{
    const auto& bars = scoreViewer.getBarStartBeats();
    const auto& signatures = scoreViewer.getBarSignatures();
    if (bars.empty() || session.bpm <= 0.0)
        return 0.0;

    // 曲の終わりの拍 (ページが、繰り返しを展開して数えたもの)。無ければ、最後の小節の始まり + その小節の長さ (拍子から)
    auto endBeats = scoreViewer.getScoreEndBeats();
    if (endBeats <= bars.back())
    {
        const auto last = signatures.empty() ? MusicInfo::TimeSignature {} : signatures.back();
        endBeats = bars.back() + (last.denominator > 0 ? last.numerator * 4.0 / last.denominator : 4.0);
    }
    return getScoreOffsetSeconds() + beatsToSeconds (endBeats);   // テンポの変化に合わせる
}

// テンポの変化 (作者の指示: .gp の曲の途中のテンポの変化に合わせる)。タブ譜の小節を使うときだけ (それ以外は BPM で一定)
const TempoMap& SessionScreen::activeTempoMap() const
{
    static const TempoMap constant;
    if (! usesScoreBars())
        return constant;
    // タブ譜モードで再生バーに BPM の変化を置いてあれば、タブ譜のテンポの変化と合わせたもの (作者の指示 2026-12-21)
    return isBarMode() && usesBpmChanges() ? bpmTempoMap : scoreViewer.getTempoMap();
}

double SessionScreen::beatsToSeconds (double beats) const { return activeTempoMap().secondsAt (beats, session.bpm); }
double SessionScreen::secondsToBeats (double seconds) const { return activeTempoMap().beatsAt (seconds, session.bpm); }

void SessionScreen::updateEngineTempoMap()
{
    // メトロノームがタブ譜の小節に合わせて鳴るとき (タブ譜モード) は、タブ譜のテンポの変化を渡す。
    // 再生バーに BPM の変化を置いてあれば、それを渡す (動画モード: 2026-12-20。タブ譜モードでも: 2026-12-21。
    // タブ譜モードでは、タブ譜のテンポの変化と合わせたもの)
    rebuildBpmTempoMap();
    const bool bar = isBarMode();
    const bool manual = usesBpmChanges();
    // 番号: タブ譜は偶数、BPM の変化は奇数 (どちらの何番目を送ったか、1つの数で覚える)
    const auto version = manual ? bpmTempoMapVersion * 2 + 1 : bar ? scoreViewer.getTempoMapVersion() * 2 : -1;
    if (version != sentTempoMapVersion)
    {
        sentTempoMapVersion = version;
        engine.setTempoMap (manual ? bpmTempoMap : bar ? scoreViewer.getTempoMap() : TempoMap {});
    }

    // タブ譜のページ (カーソル) にも、合わせたテンポを渡す。無ければタブ譜のテンポに戻す。
    //   タブ譜モード: メトロノームと同じもの
    //   動画モード (タブ譜は右の音源のカード): 再生バーの BPM の変化を、タブ譜のテンポの変化と合わせたもの。
    //   前は動画モードでは送らず、BPM の変化のところでカーソルの速さが変わらなかった (作者の指摘 2026-12-25)
    std::vector<TempoMap::Change> cursorTempos;
    if (bar && manual)
    {
        cursorTempos = bpmTempoMap.changes;
    }
    else if (! bar && usesScoreBars() && ! session.bpmChanges.empty() && session.bpm > 0.0)
    {
        std::vector<std::pair<double, double>> timed;
        for (const auto& c : session.bpmChanges)
            timed.push_back ({ c.ms / 1000.0, c.bpm });
        // 起点はタブ譜の起点 (ページが秒を拍に直すときと同じ)
        cursorTempos = TempoMap::mergeTimedChanges (scoreViewer.getTempoMap(), session.bpm, getScoreOffsetSeconds(), timed).changes;
    }

    const auto same = cursorTempos.size() == sentCursorTempos.size()
                   && std::equal (cursorTempos.begin(), cursorTempos.end(), sentCursorTempos.begin(), [] (const auto& a, const auto& b)
                                  { return juce::exactlyEqual (a.beat, b.beat) && juce::exactlyEqual (a.bpm, b.bpm); });
    if (! same)
    {
        sentCursorTempos = cursorTempos;
        scoreViewer.setTempoOverride (cursorTempos);
    }
}

bool SessionScreen::usesBpmChanges() const
{
    return ! session.bpmChanges.empty() || (isBarMode() && ! session.tab().tempoEdits.empty());
}

// BPM の変化 (音源の時刻) を、メトロノームの拍の位置に直す。
// メトロノームは「起点 (拍の位置のずらし + 開始位置) からの時間」で拍を数えるので、変化の位置もそこから数えた拍にする。
// 最初のテンポは BPM のつまみ (TempoMap は「最初のテンポ = つまみ」として、ほかのテンポを割合で変えるので、最初はつまみの値にしておく)
void SessionScreen::rebuildBpmTempoMap()
{
    const auto origin = getMetronomeOffsetSeconds();
    const bool bar = isBarMode();
    auto key = (bar ? "bar" + juce::String (scoreViewer.getTempoMapVersion()) : juce::String ("video"))
             + "/" + juce::String (session.bpm) + "/" + juce::String (origin);
    for (const auto& c : session.bpmChanges)
        key << "/" << c.ms << ":" << c.bpm;
    if (bar)
        for (const auto& e : session.tab().tempoEdits)
            key << "/s" << e.beat << ":" << e.bpm;
    if (key == bpmTempoMapKey)
        return;
    bpmTempoMapKey = key;
    ++bpmTempoMapVersion;

    std::vector<std::pair<double, double>> changes;
    for (const auto& c : session.bpmChanges)
        changes.push_back ({ c.ms / 1000.0, c.bpm });
    if (! bar)
    {
        bpmTempoMap = TempoMap::fromTimedChanges (session.bpm, origin, changes);
        return;
    }

    // タブ譜の区間ごとに直した BPM を入れる。合わせるときにつまみの割合 (つまみ ÷ タブ譜の最初のテンポ) を掛けるので、
    // 先にその割合で割っておく (掛けると、直した BPM そのものになる)
    auto score = scoreViewer.getTempoMap();
    if (! score.isConstant() && session.bpm > 0.0)
    {
        const auto scale = session.bpm / score.firstBpm();
        for (size_t i = 1; i < score.changes.size(); ++i)
            for (const auto& e : session.tab().tempoEdits)
                if (std::abs (e.beat - score.changes[i].beat) < 1.0e-3)
                    score.changes[i].bpm = e.bpm / scale;
    }
    bpmTempoMap = TempoMap::mergeTimedChanges (score, session.bpm, origin, changes);
}

// その位置のテンポ。タブ譜モードはタブ譜のテンポの変化 (と再生バーの BPM の変化)、動画モードは再生バーの BPM の変化
double SessionScreen::tempoAt (double seconds) const
{
    if (isBarMode())
    {
        const auto& map = activeTempoMap();
        return map.bpmAt (map.beatsAt (seconds - getMetronomeOffsetSeconds(), session.bpm), session.bpm);
    }
    return session.bpmAt (juce::roundToInt (seconds * 1000.0));
}

// 再生の針がいる区間。いちばん後ろで始まった変化 (再生バーの変化とタブ譜の変化が同じ時刻なら、再生バーの変化。
// TempoMap::mergeTimedChanges と同じ決め方)
SessionScreen::TempoSection SessionScreen::tempoSectionAt (double seconds) const
{
    TempoSection section;
    auto startSeconds = -1.0e9;

    const auto ms = juce::roundToInt (seconds * 1000.0);
    for (int i = 0; i < (int) session.bpmChanges.size(); ++i)
        if (session.bpmChanges[(size_t) i].ms <= ms)
        {
            section = { TempoSection::Kind::timed, i, 0.0 };
            startSeconds = session.bpmChanges[(size_t) i].ms / 1000.0;
        }

    if (isBarMode())
    {
        const auto& score = scoreViewer.getTempoMap();
        const auto& map = activeTempoMap();
        const auto origin = getMetronomeOffsetSeconds();
        const auto beat = map.beatsAt (seconds - origin, session.bpm);
        for (size_t i = 1; ! score.isConstant() && i < score.changes.size(); ++i)
        {
            const auto& c = score.changes[i];
            if (c.beat > beat + 1.0e-6)
                break;
            const auto at = origin + map.secondsAt (c.beat, session.bpm);
            if (at > startSeconds + 1.0e-6)
            {
                section = { TempoSection::Kind::score, (int) i, c.beat };
                startSeconds = at;
            }
        }
    }
    return section;
}

void SessionScreen::setBaseBpm (double bpm)
{
    session.bpm = juce::jlimit (Session::minBpm, Session::maxBpm, bpm);
    session.tempoOrigin = juce::exactlyEqual (session.bpm, savedBpm) ? savedTempoOrigin : TempoOrigin::manual;
    engine.setBpm (session.bpm);
    syncBpmSlider (getPosition());
}

void SessionScreen::setSectionBpm (double bpm)
{
    bpm = juce::jlimit (Session::minBpm, Session::maxBpm, bpm);
    const auto section = tempoSectionAt (getPosition());
    switch (section.kind)
    {
        case TempoSection::Kind::base:
            setBaseBpm (bpm);
            return;
        case TempoSection::Kind::timed:
            session.bpmChanges[(size_t) section.index].bpm = bpm;
            updateBpmMarks();
            break;
        case TempoSection::Kind::score:
            Session::setScoreTempoEdit (session.tab().tempoEdits, { section.beat, bpm });
            break;
    }
    updateEngineTempoMap();   // メトロノーム・タブ譜のカーソルに、すぐ反映する
}

// BPM のつまみの表示を、針がいる区間の BPM にする (作者の指示 2026-12-21)。
// 針を別の区間へ動かしたとき・再生で区間が変わったときに変わる。つまみを触っている間は変えない
void SessionScreen::syncBpmSlider (double position)
{
    if (bpmSlider.isMouseButtonDown())
        return;
    const auto now = std::round (tempoAt (position));
    if (now <= 0.0 || juce::exactlyEqual (now, bpmSlider.getValue()))
        return;
    const juce::ScopedValueSetter<bool> syncing (syncingBpmSlider, true);
    bpmSlider.setValue (now, juce::sendNotificationSync);
}

void SessionScreen::updateBpmMarks()
{
    std::vector<TimelineView::BpmMark> marks;
    for (const auto& c : session.bpmChanges)
        marks.push_back ({ c.ms / 1000.0, c.bpm });
    timeline.setBpmMarks (std::move (marks));
}

void SessionScreen::askBpmChange (double position)
{
    const auto initial = tempoAt (position);
    auto* dialog = new AppDialog ("BPM を変える"_jp,
                                  formatTime (position) + " から、メトロノームをこの BPM にします ("_jp
                                      + juce::String (juce::roundToInt (Session::minBpm)) + "〜"_jp + juce::String (juce::roundToInt (Session::maxBpm)) + ")",
                                  juce::MessageBoxIconType::NoIcon, this);
    dialog->addTextEditor ("bpm", juce::String (juce::roundToInt (initial)));
    if (auto* editor = dialog->getTextEditor ("bpm"))
        editor->setInputRestrictions (6, "0123456789.");
    dialog->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    dialog->addButton ("キャンセル"_jp, 0, juce::KeyPress (juce::KeyPress::escapeKey));
    dialog->enterModalState (true, juce::ModalCallbackFunction::create (
        [dialog, safe = juce::Component::SafePointer (this), position] (int result)
    {
        if (safe == nullptr || result != 1)
            return;
        const auto bpm = dialog->getTextEditorContents ("bpm").trim().getDoubleValue();
        if (! (bpm >= Session::minBpm && bpm <= Session::maxBpm))
        {
            safe->setStatus ("BPM は "_jp + juce::String (juce::roundToInt (Session::minBpm)) + "〜"_jp
                             + juce::String (juce::roundToInt (Session::maxBpm)) + " で入れてください"_jp);
            return;
        }
        Session::addBpmChange (safe->session.bpmChanges, { juce::roundToInt (position * 1000.0), bpm });
        safe->setStatus (formatTime (position) + " から、BPM を "_jp + juce::String (bpm, 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".")
                         + " にします"_jp);
        safe->updateBpmMarks();
    }), true);
}

void SessionScreen::updateScoreOnly (double nowMs)
{
    const auto scoreOnly = isScoreOnly();
    updateSpeedEnabled (nowMs);

    // タブ譜だけになった (タブ譜を読み込んだ・音源を外した) / 音源が入った
    if (scoreOnly != scoreOnlyActive)
    {
        scoreOnlyActive = scoreOnly;
        scoreClock.pause (nowMs);
        scoreClock.seek (0.0, nowMs);
        scoreClock.setRate (practiceRate(), nowMs);
        // 音源が入ったときは、音源の読み込みの側が準備の状態を決める (読み込みが先に終わることもあるので、ここでは触らない)
        if (scoreOnly || ! hasSource())
        {
            sourceReady = scoreOnly;
            setTransportEnabled (scoreOnly);
        }

        if (scoreOnly)
            setStatus (session.isPdfScore() ? "音源がないので、タブ譜だけを流します (再生バーは進みません)"_jp
                                            : "音源がないので、タブ譜の音で再生します"_jp);
        else if (! isYouTube())
            engine.clearExternalClock();
    }

    if (! scoreOnly)
        return;

    const auto length = getScoreLengthSeconds();
    auto position = scoreClock.getPosition (nowMs);

    // A-B ループ: B まで来たら A に戻る (PDF だけのときは使わない。PDF の繰り返しはページの中で戻る)
    if (scoreClock.isPlaying() && ! session.isPdfScore() && session.loopEnabled && session.loopEndMs > session.loopStartMs
        && position >= session.loopEndMs / 1000.0)
    {
        scoreClock.seek (session.loopStartMs / 1000.0, nowMs);
        position = session.loopStartMs / 1000.0;
    }

    // 曲の終わり: 止める (セットリストの自動送りは、止まったことで曲の終わりと分かる)
    if (scoreClock.isPlaying() && length > 0.0 && position >= length)
    {
        scoreClock.pause (nowMs);
        scoreClock.seek (length, nowMs);
        position = length;
    }

    // メトロノームは、YouTube と同じく「外の時計」として、この位置で鳴らす
    engine.setExternalClock (position, scoreClock.getRate(), scoreClock.isPlaying());
}

// プラグインの状態を空にしたセッションの JSON。状態は数 MB になることがあるので、比べる文字に入れない
juce::String SessionScreen::snapshotWithoutPluginStates() const
{
    auto s = session;   // juce::String は中身を共有するので、コピーしても状態の文字は複製されない
    s.lastOpened = {};   // 最後に練習した日時は、自分で変えるものではない (30 秒で記録しても「未保存」にしない)
    s.pluginState = {};
    for (auto& slot : s.toneSlots)
        slot.pluginState = {};
    return juce::JSON::toString (s.toVar());
}

void SessionScreen::markSaved()
{
    savedSnapshot = snapshotWithoutPluginStates();
    savedPluginStates[0] = session.pluginState;
    for (size_t i = 0; i < session.toneSlots.size(); ++i)
        savedPluginStates[i + 1] = session.toneSlots[i].pluginState;
    knownDifferentStates.fill ({});
    dirtyCheckCountdown = 0;   // 右上の未保存の印を、次のタイマーですぐ消す
}

void SessionScreen::recordPracticeIfLongEnough()
{
    if (practiceRecorded || openContext.isSetlist() || isFreePlay()   // フリー演奏はセッションの一覧に無い
        || juce::Time::getMillisecondCounterHiRes() - openedAtMs < practiceRecordAfterMs)
        return;

    practiceRecorded = true;
    // ファイルの last_opened だけを書き換える (一覧の並びの更新日時は変えない。未保存の変更はファイルに入らない)。
    // ファイル名が曲名に合わせて変わることがあるので、新しい名前 (ID) を使う
    const auto wasDirty = isDirty();
    const auto newId = store.markOpened (session.id);
    session.lastOpened = juce::Time::getCurrentTime();   // あとで保存しても、記録した日時のままにする
    if (newId != session.id)
    {
        session.id = newId;
        if (! wasDirty)
            markSaved();   // 名前が変わっただけで「未保存」にしない
    }
}

bool SessionScreen::isDirty() const
{
    // プラグインのつまみの変更は、セッションの値には表れないので別に見る (timerCallback で1秒ごとに確かめる)
    if (pluginStateChanged || ! scoreEdits.empty() || snapshotWithoutPluginStates() != savedSnapshot)
        return true;

    // プラグインの状態: まず「同じ文字の入れ物か」を見る (一瞬で済む)。入れ物が違うときだけ中身を比べ、
    // 同じ中身なら控えを今の入れ物に差し替えて、次からは一瞬で済むようにする
    // 違うと分かった入れ物も覚えておく (違う状態どうしは、先頭のほうが同じで、比べるのに時間がかかることがあるため)
    const auto stateChanged = [this] (const juce::String& now, size_t index)
    {
        auto& saved = savedPluginStates[index];
        const auto* address = now.getCharPointer().getAddress();
        if (address == saved.getCharPointer().getAddress())
            return false;
        if (address == knownDifferentStates[index].getCharPointer().getAddress())
            return true;
        if (now != saved)
        {
            knownDifferentStates[index] = now;
            return true;
        }
        saved = now;
        return false;
    };

    if (stateChanged (session.pluginState, 0))
        return true;
    for (size_t i = 0; i < session.toneSlots.size(); ++i)
        if (stateChanged (session.toneSlots[i].pluginState, i + 1))
            return true;
    return false;
}

Session SessionScreen::sessionForDisk() const
{
    auto s = session;
    if (toneBeforeAuto.has_value())
    {
        // 音色とプリセットの選び方だけを、自動で切り替える前のものにする (プリセットの中身・ほかの設定は今のまま)
        const auto& manual = *toneBeforeAuto;
        s.tonePresetId = manual.tonePresetId;
        s.namModelPath = manual.namModelPath;
        s.irPath = manual.irPath;
        s.inputGainDb = manual.inputGainDb;
        s.noiseGateDb = manual.noiseGateDb;
        s.pluginPath = manual.pluginPath;
        s.pluginState = manual.pluginState;
        for (size_t i = 0; i < s.tabs.size() && i < manual.tabs.size(); ++i)
            s.tabs[i].preset = manual.tabs[i].preset;
    }
    return s;
}

bool SessionScreen::writeToDisk()
{
    // フリー演奏は一覧に出さない。アプリの設定のフォルダの free-play.json に入れる
    if (isFreePlay())
        return FreePlayStore::save (sessionForDisk());

    auto split = settingsResolver.split (sessionForDisk());

    // セットリストで弾いているときは、ファイルの更新日時を変えない (作者の指示: セットリストの曲が、
    // 一覧の並び (最後の練習日。開いたことが無いセッションは更新日時で代える) を変えないように)
    const auto fileOf = [this] (const juce::String& id) { return store.getDirectory().getChildFile (id + SessionStore::fileExtension); };
    const auto keepModified = openContext.isSetlist() && split.session.id.isNotEmpty() && fileOf (split.session.id).existsAsFile();
    const auto modified = keepModified ? fileOf (split.session.id).getLastModificationTime() : juce::Time();

    if (! store.save (split.session))
        return false;

    if (keepModified)
        fileOf (split.session.id).setLastModificationTime (modified);   // 曲名を変えて名前が変わっていても、新しいファイルに

    session.id = split.session.id;   // 初めて保存したときに採番される
    session.sessionId = split.session.sessionId;

    if (split.overrides.has_value() && onSaveOverrides != nullptr)
        return onSaveOverrides (*split.overrides);

    return true;
}

bool SessionScreen::save()
{
    capturePluginState();   // TONE3000 で選んだ音色・つまみも保存する

    // タブ譜の編集を .gp のファイルに書き込む (初めてのときは、元のファイルを「.gp.bak」に残す)
    if (! scoreEdits.empty())
    {
        const auto result = GpScoreEdit::applyToGpFile (currentScoreFile(), scoreEdits);
        if (result.failed())
        {
            setStatus ("タブ譜を保存できませんでした: "_jp + result.getErrorMessage());
            return false;
        }
        scoreEdits.clear();
        scoreViewer.clearPreviewEdits();   // ファイルが編集どおりになったので、ページに渡すときに当て直さない
    }

    if (! writeToDisk())
    {
        setStatus ("保存できませんでした"_jp);
        return false;
    }

    markSaved();
    savedBpm = session.bpm;
    savedTempoOrigin = session.tempoOrigin;
    bpmSlider.setDoubleClickReturnValue (true, savedBpm);
    setStatus ("保存しました"_jp);
    return true;
}

void SessionScreen::recordLength (double seconds)
{
    if (seconds <= 0.0 || std::abs (seconds - session.lengthSeconds) < 0.5)
        return;

    // 長さだけが変わったときは、そのまま保存する (「未保存」にして、戻るときの確認を出さないため)。
    // ほかに未保存の変更があれば、次の保存で一緒に保存される
    const auto wasDirty = isDirty();
    session.lengthSeconds = seconds;

    if (! wasDirty && session.id.isNotEmpty() && writeToDisk())
        markSaved();
}

void SessionScreen::requestBackToList()
{
    if (! isDirty())
    {
        if (onBackToList != nullptr)
            onBackToList();
        return;
    }

    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::NoIcon)
                       .withTitle ("変更が保存されていません"_jp)
                       .withMessage ("一覧に戻る前に保存しますか？"_jp)
                       .withButton ("保存して戻る"_jp)
                       .withButton ("保存せずに戻る"_jp)
                       .withButton ("キャンセル"_jp)
                       .withAssociatedComponent (this);

    // 3ボタンの戻り値: 1番目 = 1、2番目 = 2、3番目 = 0
    AppDialog::showAsync (options, [safe = juce::Component::SafePointer (this)] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        if (result == 1 && ! safe->save())
            return;

        if (safe->onBackToList != nullptr)
            safe->onBackToList();
    });
}

void SessionScreen::setStatus (const juce::String& text)
{
    statusLabel.setText (text, juce::dontSendNotification);
    statusShownAtMs = juce::Time::getMillisecondCounterHiRes();
}

// 右上の状態の文字 (操作の反応) は、3 秒たったら消す (作者の指示 2026-12-21)。タイマーから
void SessionScreen::clearOldStatus (double nowMs)
{
    if (statusLabel.getText().isNotEmpty() && nowMs - statusShownAtMs >= statusShowMs)
        statusLabel.setText ({}, juce::dontSendNotification);
}

//==============================================================================
void SessionScreen::perform (Command command)
{
    switch (command)
    {
        case Command::togglePlay:      togglePlay(); break;
        case Command::goToStart:       if (sourceReady) seekTo (getPlayStart()); break;   // 開始位置があれば、そこへ
        // PDF だけのとき: 曲の長さが分からないので、PDF の最後のページの終わりへ (その時刻は onPdfSeek で届く)
        case Command::goToEnd:         if (sourceReady) { if (isPdfOnly()) scoreViewer.scrollPdfToEnd(); else seekTo (getPlayEnd (getLength())); } break;
        // タブ譜モードでは小節単位、動画モード (とタブ譜がないとき) は秒単位
        case Command::rewind:          if (isBarMode()) skipBars (-1); else skip (-settings.getSkipSeconds()); break;
        case Command::fastForward:     if (isBarMode()) skipBars (1);  else skip (settings.getSkipSeconds()); break;
        case Command::tapTempo:        tap(); break;
        case Command::setLoopStart:    setLoopPoint (true); break;
        case Command::setLoopEnd:      setLoopPoint (false); break;
        case Command::toggleLoop:      toggleLoop(); break;
        case Command::toggleMetronome: toggleMetronome(); break;
        case Command::toggleTuner:     toggleTuner(); break;
        case Command::save:            save(); break;
        case Command::backToList:      requestBackToList(); break;
    }
}

bool SessionScreen::keyPressed (const juce::KeyPress& key)
{
    // フリー演奏 (一覧の中): 再生・一覧へ戻るなどのキーは無い。Esc はチューナーを閉じるだけ、Enter は TAP。
    // ほかのキー (Ctrl+Tab で一覧のタブの切り替えなど) は、親の一覧へ回す (false を返すと JUCE が親に渡す)
    if (isFreePlay())
    {
        if (key == juce::KeyPress::escapeKey && tunerPanel != nullptr) { perform (Command::toggleTuner); return true; }
        if (key == juce::KeyPress::returnKey) { perform (Command::tapTempo); return true; }
        return false;
    }

    if (key == juce::KeyPress::escapeKey) { handleEscape(); return true; }
    if (key == juce::KeyPress::spaceKey)  { perform (Command::togglePlay); return true; }
    if (key == juce::KeyPress::returnKey) { perform (Command::tapTempo); return true; }
    if (key == juce::KeyPress::leftKey)   { perform (Command::rewind); return true; }
    if (key == juce::KeyPress::homeKey)   { perform (Command::goToStart); return true; }
    if (key == juce::KeyPress::rightKey)  { perform (Command::fastForward); return true; }
    if (key == juce::KeyPress ('s', juce::ModifierKeys::ctrlModifier, 0)) { perform (Command::save); return true; }
    // Shift+Tab: タブ譜のタブを順に切り替える (作者の指示 2026-12-25。最後の次は最初)
    if (key == juce::KeyPress (juce::KeyPress::tabKey, juce::ModifierKeys::shiftModifier, 0)) { stepTab (1); return true; }
    // タブ譜の編集の、元に戻す・やり直す (.gp のとき。ページがキーを持っているときは、ページが自分で受け取る)
    if (key == juce::KeyPress ('z', juce::ModifierKeys::ctrlModifier, 0)) { scoreViewer.undoEdit(); return true; }
    if (key == juce::KeyPress ('y', juce::ModifierKeys::ctrlModifier, 0)
        || key == juce::KeyPress ('z', juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::shiftModifier, 0)) { scoreViewer.redoEdit(); return true; }
    return false;
}

void SessionScreen::handleEscape()
{
    // チューナーを開いているときは閉じるだけ (作者の指示)
    if (tunerPanel != nullptr)
    {
        lastEscapeMs = -1.0e9;
        perform (Command::toggleTuner);
        return;
    }

    const auto now = juce::Time::getMillisecondCounterHiRes();
    if (now - lastEscapeMs <= escapeTwiceMs)
    {
        lastEscapeMs = -1.0e9;
        perform (Command::backToList);   // 未保存なら、いつもどおり保存するか聞く
        return;
    }

    lastEscapeMs = now;
    setStatus ("もう一度 Esc で一覧に戻ります"_jp);
}

void SessionScreen::togglePlay()
{
    // 1回押すとカウントダウン、続けてもう1回押すとすぐに始める。カウントダウン中に間をあけて押すと中止 (PlayButtonPresses)
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto counting = countdown.isCountingDown() || waitingForSource;

    switch (playPresses.press (now, counting, isTransportPlaying()))
    {
        case PlayButtonPresses::Action::cancel:
            countdown.cancel();
            waitingForSource = false;
            break;

        case PlayButtonPresses::Action::startNow:
            if (countdown.isCountingDown())
                countdown.skip();
            else if (! waitingForSource && sourceReady)
                startPlayback();
            break;

        case PlayButtonPresses::Action::pause:
            pauseTransport();
            break;

        case PlayButtonPresses::Action::startCountdown:
            // 再生開始前の待ち時間 (ギターに手を戻す時間)。0 秒ならすぐに startPlayback() が呼ばれる。
            // 音源とタブ譜は、待ち時間のあとに同じ時計で同時に始まる (ずらしの計算には入れない)
            if (sourceReady)
                countdown.start (settings.getPreStartDelaySeconds(), now);
            break;

        case PlayButtonPresses::Action::none:
            break;
    }

    updatePlayButton();
    updateCountdownDisplay();
}

void SessionScreen::startCountdownForSnapshot()
{
    countdown.start (3.0, juce::Time::getMillisecondCounterHiRes());
    updatePlayButton();
    updateCountdownDisplay();
}

void SessionScreen::updateCountdownDisplay()
{
    const auto number = countdown.isCountingDown() ? countdown.getDisplayNumber (juce::Time::getMillisecondCounterHiRes()) : 0;
    countdownOverlay.setBounds (scoreView.getBounds());   // ウィンドウの大きさが変わっても合わせる

    // 数字の下は曲名。カウントダウンが終わっても音源の準備がまだなら、数字なしで「読み込み中…」(setlist-mode.md 6.5)
    const auto caption = waitingForSource ? "読み込み中…"_jp : number > 0 ? session.title : juce::String();

    // メインの枠 (左の大きな枠) に今あるものの上に出す。
    // ファイルがあるかはディスクに聞くので、出すものがあるときだけ調べる (ふだんは 1秒に30回呼ばれるため)
    const auto target = number == 0 && caption.isEmpty() ? CountdownTarget::none
                      : isSwapped()  ? (isYouTube() ? CountdownTarget::video : CountdownTarget::native)
                      : session.scorePath().isNotEmpty() && currentScoreFile().existsAsFile() ? CountdownTarget::score
                                                                                            : CountdownTarget::native;

    // WebView への命令は、表示が変わったときだけ送る
    if (number == shownCountdownNumber && target == shownCountdownTarget && caption == shownCountdownCaption)
        return;

    if (target == CountdownTarget::score || shownCountdownTarget == CountdownTarget::score)
        scoreViewer.showCountdown (target == CountdownTarget::score ? number : 0, caption);
    if (target == CountdownTarget::video || shownCountdownTarget == CountdownTarget::video)
        youtube.showCountdown (target == CountdownTarget::video ? number : 0, caption);

    countdownOverlay.setCountdown (number, caption);
    countdownOverlay.setVisible (target == CountdownTarget::native);
    if (target == CountdownTarget::native)
        countdownOverlay.toFront (false);

    shownCountdownNumber = number;
    shownCountdownTarget = target;
    shownCountdownCaption = caption;
}

void SessionScreen::startPlayback()
{
    if (! sourceReady)
    {
        // セットリストで自動で始めるとき: 準備ができしだい始める
        if (! sourceFailed && hasSource())
            waitingForSource = true;
        else
            handleSourceFailed ("この曲には再生できる音源がありません"_jp);

        updateCountdownDisplay();
        return;
    }

    waitingForSource = false;
    songEndNotified = false;
    updateCountdownDisplay();

    // タブ譜だけ: タブ譜の時計を進める (最後まで来ていたら頭から)
    if (isScoreOnly())
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto length = getScoreLengthSeconds();   // PDF は 0 (長さが分からない): 頭に戻さず、そのまま続ける
        if (length > 0.0 && scoreClock.getPosition (now) >= length - 0.05)
            scoreClock.seek (0.0, now);
        scoreClock.play (now);
        return;
    }

    // 音源の開始・終了位置 (作者の指示): 開始位置より前・終了位置より後ろからは、開始位置から始める
    if (hasSourceRange())
    {
        const auto position = getPosition();
        if (position < getPlayStart() - 0.05 || position >= getPlayEnd (getLength()) - 0.05)
            seekTo (getPlayStart());
    }

    if (isYouTube())
    {
        youtube.play();   // 最後まで再生していたら、YouTube が頭から再生する
        return;
    }

    // 最後まで再生していたら、頭から
    if (engine.getPositionSeconds() >= engine.getSourceLengthSeconds() - 0.05)
        engine.seekSeconds (getPlayStart());

    engine.setPlaying (true);
}

void SessionScreen::handleSourceReady()
{
    if (waitingForSource)
        startPlayback();
}

void SessionScreen::handleSourceFailed (const juce::String& message)
{
    sourceFailed = true;
    setStatus (message);

    // セットリストの自動送りは止める (通常どおりエラーを出し、次の曲へは進まない。setlist-mode.md 6.5)
    const auto wasWaiting = waitingForSource || countdown.isCountingDown();
    waitingForSource = false;
    countdown.cancel();
    updateCountdownDisplay();

    if (wasWaiting && openContext.isSetlist() && onSetlistAutoAdvanceToggled != nullptr)
        onSetlistAutoAdvanceToggled (false);
}

//==============================================================================
// セットリスト
void SessionScreen::setSetlistInfo (const SetlistBar::Info& info)
{
    setlistBar.setInfo (info);
}

void SessionScreen::startAutomatically (double delaySeconds)
{
    countdown.start (delaySeconds, juce::Time::getMillisecondCounterHiRes());
    updatePlayButton();
    updateCountdownDisplay();
}

void SessionScreen::stopForSetlist()
{
    countdown.cancel();
    waitingForSource = false;

    if (isTransportPlaying())
        pauseTransport();

    updatePlayButton();
    updateCountdownDisplay();
}

void SessionScreen::showSetlistEnd()
{
    // 【フェーズ6で「セットリスト終了」の画面に置き換える】
    setStatus ("セットリストの最後の曲が終わりました"_jp);
}

void SessionScreen::saveChangesQuietly()
{
    if (isDirty())
        save();
}

// 曲の終わり (setlist-mode.md 7.3): 再生していたものが、音源の終わりで止まった。
// タブ譜と長さが違っても、音源の終わりで決める。ループ中は終わらない
void SessionScreen::checkSongEnd (bool playing, double position, double length)
{
    if (! openContext.isSetlist() || songEndNotified || playing || ! wasPlaying)
        return;

    // YouTube は「終了」の状態 (0) でも終わりとみなす。位置の報告は間をあけて届くので、
    // 最後に届いた位置が、動画の長さより少し手前のことがある
    // 終了位置を決めていれば、そこが曲の終わり
    const auto end = getPlayEnd (length);
    const bool reachedEnd = (end > 0.0 && position >= end - 0.25)
                            || (isYouTube() && youtube.getState().playerState == 0);

    if (session.loopEnabled || ! reachedEnd)
        return;   // 途中で止めた

    songEndNotified = true;
    if (onSongFinished != nullptr)
        onSongFinished();
}

void SessionScreen::updatePlayButton()
{
    // カウントダウンの秒数はボタンには出さない (作者の指示。数字はタブ譜・動画の上に大きく出ている)。
    // カウントダウン中は、もう始まったものとして一時停止のアイコンにする (押すと中止)
    const auto running = isTransportPlaying() || countdown.isCountingDown();
    for (auto* b : { &playButton, &collapsedPlayButton })
    {
        b->setIcon (running ? Icons::pause : Icons::play);
        b->setButtonText ({});
    }
}

void SessionScreen::skip (double seconds)
{
    if (sourceReady)
        seekTo (clampToPlayRange (getPosition() + seconds));
}

// タブ譜モード: タブ譜を左の大きな枠に表示していて、タブ譜の小節が分かるとき
// (動画と入れ替えているとき、タブ譜がないときは、動画モードとして秒単位で動かす)
bool SessionScreen::isBarMode() const
{
    return usesScoreBars() && ! isSwapped();
}

void SessionScreen::skipBars (int direction)
{
    if (! sourceReady)
        return;

    const auto position = getPosition();
    const auto current = barIndexAt (position);
    auto target = current + direction;

    // 戻るとき、小節の途中 (頭から 0.5 秒より後) にいたら、まずその小節の頭へ戻る (音楽プレイヤーの「前へ」と同じ)
    if (direction < 0 && position - barStartSeconds (current) > 0.5)
        target = current;

    seekTo (clampToPlayRange (barStartSeconds (juce::jmax (0, target))));
}

// 戻る・進むのボタンの文字を、今のモード (小節単位／秒単位) に合わせる
void SessionScreen::updateSkipButtons()
{
    if (isBarMode())
    {
        rewindButton.setButtonText ("1小節"_jp);
        forwardButton.setButtonText ("1小節"_jp);
        rewindButton.setTooltip ("前の小節の頭へ (←キー)。小節の途中なら、その小節の頭へ"_jp);
        forwardButton.setTooltip ("次の小節の頭へ (→キー)"_jp);
        playHeading.setText ("再生"_jp, juce::dontSendNotification);
    }
    else
    {
        const auto seconds = juce::String (settings.getSkipSeconds());
        rewindButton.setButtonText (seconds + "秒"_jp);
        forwardButton.setButtonText (seconds + "秒"_jp);
        rewindButton.setTooltip (seconds + " 秒戻る (←キー)。秒数は設定で変えられます"_jp);
        forwardButton.setTooltip (seconds + " 秒進む (→キー)。秒数は設定で変えられます"_jp);
        playHeading.setText ("再生"_jp, juce::dontSendNotification);
    }

    // たたんだときの右のパネルの戻る・進むも同じ文字に
    collapsedRewindButton.setButtonText (rewindButton.getButtonText());
    collapsedForwardButton.setButtonText (forwardButton.getButtonText());
    collapsedRewindButton.setTooltip (rewindButton.getTooltip());
    collapsedForwardButton.setTooltip (forwardButton.getTooltip());
}

void SessionScreen::tap()
{
    if (const auto bpm = tapTempo.tap (juce::Time::getMillisecondCounterHiRes()))
    {
        setSectionBpm (std::round (*bpm));   // 針がいる区間の BPM (曲の最初なら曲の BPM)
        if (tempoSectionAt (getPosition()).kind == TempoSection::Kind::base)
            session.tempoOrigin = TempoOrigin::tap;
    }
}

void SessionScreen::setLoopPoint (bool isStart)
{
    if (! sourceReady)
        return;

    if (isPdfOnly())   // キーで押したとき (ボタンは使えなくしてある)
    {
        setStatus ("PDF のタブ譜だけのときは、タブ譜を右クリックして繰り返しを置きます"_jp);
        return;
    }

    // A・B は小節の区切りに合わせる。押したタイミングのまま (ミリ秒単位) だと、
    // くり返しのつなぎ目に中途半端な間ができて、リズムを保ちにくいため
    //   A: 押した位置にいちばん近い小節の頭 (少し早めに押しても、次の小節の頭になる)
    //   B: 押した位置を含む小節の「終わり」(= 次の小節の頭)。4小節目の途中で押すと、4小節目の最後まで弾いてから A に戻る
    const auto position = getPosition();

    // 動画をメインに表示しているときは、小節に合わせず押した位置にする (作者の指示)。
    // 動画を見ながら弾いているときは小節が見えず、戻る・進むも秒単位のため
    if (isSwapped())
    {
        const auto ms = juce::roundToInt (position * 1000.0);
        if (isStart)
            session.loopStartMs = ms;
        else
            session.loopEndMs = ms;

        if (session.loopEndMs <= session.loopStartMs)
            session.loopEnabled = false;

        updateLoop();
        return;
    }

    auto index = isStart ? barIndexNear (position) : barIndexAt (position) + 1;

    // B が A と同じか前になったら、A の小節の終わりにする (最低1小節はくり返す)
    const auto loopStartSeconds = session.loopStartMs / 1000.0;
    if (! isStart && barStartSeconds (index) <= loopStartSeconds + 0.001)
        index = barIndexNear (loopStartSeconds) + 1;

    const auto positionMs = juce::roundToInt (barStartSeconds (index) * 1000.0);

    if (isStart)
        session.loopStartMs = positionMs;
    else
        session.loopEndMs = positionMs;

    if (session.loopEndMs <= session.loopStartMs)
        session.loopEnabled = false;

    updateLoop();
}

bool SessionScreen::usesScoreBars() const
{
    return session.scorePath().isNotEmpty() && ! scoreViewer.getBarStartBeats().empty();
}

// メトロノームのビジュアライザー
//   メトロノームが拍を数えている時計 (オーディオスレッドが書く) から、今が小節の何拍目かを求める。
//   拍子はタブ譜から (なければ 4/4)。止まっているときは、今の位置の小節の拍子だけを出して、ドットは点けない
void SessionScreen::updateMetronomeDots (double positionBeats)
{
    static const std::vector<double> noBars;
    static const std::vector<MusicInfo::TimeSignature> noSignatures;

    const bool scoreBars = usesScoreBars();
    const auto& bars = scoreBars ? scoreViewer.getBarStartBeats() : noBars;
    const auto& signatures = scoreBars ? scoreViewer.getBarSignatures() : noSignatures;

    // メトロノームがオフのときは動かさない (作者の指示)。「曲に合わせる」か「単体で鳴らす」がオンのときだけ
    const bool metronomeActive = metronomeOn || engine.isMetronomeSolo();
    const auto clock = engine.getBeatClock();
    const bool running = metronomeActive && clock.running && clock.seconds >= 0.0;
    const auto beats = running ? (isBarMode() ? secondsToBeats (clock.seconds)
                                  : usesBpmChanges() ? bpmTempoMap.beatsAt (clock.seconds, session.bpm)   // 再生バーの BPM の変化
                                                     : clock.seconds * session.bpm / 60.0)
                               : positionBeats;

    auto where = MusicInfo::locateBeat (beats, bars, signatures);
    if (! scoreBars)
    {
        // .gp が無いとき: 手で決めた拍子 (作者の指示)。1小節は分子の数の拍
        const auto meter = getManualMeter();
        where.signature = meter;
        where.beatInBar = beats >= 0.0 ? (int) std::floor (beats) % juce::jmax (1, meter.numerator) : 0;
    }
    engine.setMetronomeBeatsPerBar (scoreBars ? 4 : session.meterNumerator);   // 1拍目を強く鳴らす間隔
    const auto active = running ? where.beatInBar : -1;
    metronomeDots.setState (where.signature.numerator, where.signature.denominator, active);

    if (isFreePlay())
        freeBigDots.setState (where.signature.numerator, where.signature.denominator, active);

    if (bigMetronome != nullptr)
    {
        bigMetronome->getDots().setState (where.signature.numerator, where.signature.denominator, active);
        placeBigMetronome();   // アプリのウィンドウを動かしたときも、真ん中に付いていく
    }
}

void SessionScreen::toggleBigMetronome()
{
    if (bigMetronome != nullptr)
    {
        bigMetronome = nullptr;
        return;
    }

    bigMetronome = std::make_unique<MetronomeBigWindow>();
    bigMetronome->onClose = [safe = juce::Component::SafePointer (this)]
    {
        // このウィンドウのクリックの処理の途中で消さないよう、次のメッセージで消す
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->bigMetronome = nullptr; });
    };

    // 枠のないウィンドウ。アプリのウィンドウを持ち主にして、その手前に出す (タブ譜・動画の WebView より手前)
    bigMetronome->addToDesktop (0);
    if (auto* top = getTopLevelComponent(); top != nullptr && top->isOnDesktop())
        WindowOwner::setOwner (bigMetronome->getWindowHandle(), top->getWindowHandle());

    placeBigMetronome();
    bigMetronome->setVisible (true);
}

void SessionScreen::placeBigMetronome()
{
    if (bigMetronome == nullptr)
        return;

    // 画面 (練習画面) の真ん中。幅は画面の 7 割まで、ドットが多いときは広げる
    const auto screen = getScreenBounds();
    const auto count = juce::jlimit (1, 32, metronomeDots.getCount());
    const auto width = juce::jmin (juce::roundToInt (screen.getWidth() * 0.7), 260 + count * 110);
    const auto bounds = juce::Rectangle<int> (width, 300).withCentre (screen.getCentre());   // 拍の光が上下で切れない高さ (前は 220)

    if (bigMetronome->getBounds() != bounds)
        bigMetronome->setBounds (bounds);
}

// 小節の頭の位置 (秒) = 小節の頭の拍 × 60 ÷ BPM + ずらし
//   タブ譜の小節: タブ譜のカーソルと同じずらし (拍の位置 + タブ譜だけ) を使う。画面のタブ譜と合うように
//   4/4 とみなすとき: メトロノームと同じずらし (拍の位置) を使う
double SessionScreen::barStartSeconds (int index) const
{
    index = juce::jmax (0, index);
    const auto& bars = scoreViewer.getBarStartBeats();

    double beats = index * 4.0;
    double offset = getMetronomeOffsetSeconds();   // 4/4 とみなすときは、メトロノームと同じ起点

    if (usesScoreBars())
    {
        // タブ譜の最後の小節より後は、4拍ずつ足す
        const auto last = (int) bars.size() - 1;
        beats = index <= last ? bars[(size_t) index] : bars.back() + (index - last) * 4.0;
        offset = getScoreOffsetSeconds();
        return juce::jmax (0.0, beatsToSeconds (beats) + offset);   // テンポの変化に合わせる
    }

    return juce::jmax (0.0, beats * 60.0 / juce::jmax (1.0, session.bpm) + offset);
}

int SessionScreen::barIndexNear (double seconds) const
{
    // 前後の小節の頭のうち、近いほう。小節の頭は単調に増えるので、順に見ていけばよい
    int index = 0;
    while (barStartSeconds (index + 1) <= seconds && index < 100000)
        ++index;

    if (seconds - barStartSeconds (index) > barStartSeconds (index + 1) - seconds)
        ++index;

    return index;
}

int SessionScreen::barIndexAt (double seconds) const
{
    // 小節の頭がその位置以前にある、最後の小節 (わずかな誤差で前の小節にならないよう 1ms の余裕)
    int index = 0;
    while (barStartSeconds (index + 1) <= seconds + 0.001 && index < 100000)
        ++index;

    return index;
}

void SessionScreen::toggleLoop()
{
    if (isPdfOnly())
    {
        setStatus ("PDF のタブ譜だけのときは、タブ譜を右クリックして繰り返しを置きます"_jp);
        return;
    }

    if (session.loopEndMs <= session.loopStartMs)
    {
        setStatus ("先に A と B を設定してください"_jp);
        return;
    }

    session.loopEnabled = ! session.loopEnabled;
    updateLoop();

    // ループ範囲の外にいたら A へ
    const auto position = getPosition() * 1000.0;
    if (session.loopEnabled && (position < session.loopStartMs || position > session.loopEndMs))
        seekTo (session.loopStartMs / 1000.0);
}

void SessionScreen::updateLoop()
{
    engine.setLoop (session.loopStartMs / 1000.0, session.loopEndMs / 1000.0, session.loopEnabled);

    if (isYouTube())   // YouTube ではページの中でループする (50ms ごとに確認するので、数十 ms の誤差がある)
        youtube.setLoop (session.loopStartMs / 1000.0, session.loopEndMs / 1000.0, session.loopEnabled);

    loopButton.setToggleState (session.loopEnabled, juce::dontSendNotification);
    // 小節の番号で表示する (まだ決めていなければ「A」「B」だけ)。
    //   A: 始まりの小節 (A の位置から始まる小節)
    //   B: 最後まで弾く小節 (保存している B の位置は、その小節の終わり = 次の小節の頭なので、1つ前の小節)
    const bool unset = session.loopStartMs == 0 && session.loopEndMs == 0;

    // 動画をメインに表示しているときは、時刻で表示する (A・B を押した位置で決めるため)
    if (isSwapped())
    {
        const auto a = formatTime (session.loopStartMs / 1000.0), b = formatTime (session.loopEndMs / 1000.0);
        loopStartButton.setButtonText (unset ? juce::String ("A") : "A:" + a);
        loopEndButton.setButtonText (unset ? juce::String ("B") : "B:" + b);
        if (! unset && session.loopEndMs > session.loopStartMs)
            loopButton.setTooltip (a + "〜"_jp + b + " をくり返します"_jp);
        return;
    }

    // 番号は楽譜の小節の番号 (繰り返しのある曲では、演奏する順の何番目かとは違う)
    const auto numberOf = [this] (int index) { return usesScoreBars() ? scoreViewer.getBarNumber (index) : index + 1; };
    const auto firstBar = numberOf (barIndexNear (session.loopStartMs / 1000.0));
    const auto lastBar = numberOf (juce::jmax (0, barIndexNear (session.loopEndMs / 1000.0) - 1));

    loopStartButton.setButtonText (unset ? juce::String ("A") : "A:" + juce::String (firstBar) + "小節"_jp);
    loopEndButton.setButtonText (unset ? juce::String ("B") : "B:" + juce::String (lastBar) + "小節"_jp);

    if (! unset && session.loopEndMs > session.loopStartMs)
        loopButton.setTooltip (juce::String (firstBar) + "〜"_jp + juce::String (lastBar) + " 小節目をくり返します"_jp);
}

//==============================================================================
// ずらし
//   拍の位置 (syncOffsetMs): メトロノームとタブ譜を、音源に対してずらす (エンジンにも送る)
//   タブ譜だけ (scoreOffsetMs): タブ譜のカーソルだけを、さらにずらす (エンジンには送らない)
// タブ譜のカーソルは「再生位置 − (拍の位置 + タブ譜だけ)」で動く (timerCallback)
void SessionScreen::setSyncOffset (int ms)
{
    session.syncOffsetMs = juce::jlimit (OffsetControl::minMs, OffsetControl::maxMs, ms);
    offsetControl.setValue (session.syncOffsetMs);
    updateMetronomeStart();   // エンジンには「拍の位置 + 開始位置」を送る
}

//==============================================================================
// メトロノームの開始位置 (動画モード)
//   動画モードでは、メトロノームの拍を「開始位置 + 拍の位置」から数える。それより前は鳴らない
//   (エンジンは、拍の起点より前 (時計がマイナス) では鳴らさない)。
//   タブ譜モードでは、タブ譜の小節に合わせたいので使わない
bool SessionScreen::isMetronomeStartActive() const
{
    return session.metronomeStartMs > 0 && ! isBarMode();
}

double SessionScreen::getMetronomeOffsetSeconds() const
{
    // 動画モード: メトロノームの開始位置から数える。タブ譜モード: タブ譜の開始位置から数える (タブ譜の小節と合うように)
    const auto start = isMetronomeStartActive() ? session.metronomeStartMs
                                                : (isBarMode() ? getScoreStartMs() : 0);
    return (session.syncOffsetMs + start) / 1000.0;
}

void SessionScreen::setMetronomeStartHere (double seconds)
{
    if (! sourceReady)
        return;

    session.metronomeStartMs = juce::jmax (1, juce::roundToInt ((seconds >= 0.0 ? seconds : getPosition()) * 1000.0));   // 0 は「指定なし」なので 1ms 以上
    setStatus ("メトロノームを "_jp + formatTime (session.metronomeStartMs / 1000.0) + " から始めます"_jp);
    updateMetronomeStart();
}

//==============================================================================
// メトロノームの拍子 (作者の指示: .gp が無いときに手で決める。例: 8/9 にすると、8拍ごとに1拍目を強く鳴らす)
void SessionScreen::showMeterMenu()
{
    juce::PopupMenu menu;
    if (usesScoreBars())
    {
        menu.addItem (0, "タブ譜 (.gp) の拍子を使っています"_jp, false);
    }
    else
    {
        menu.addSectionHeader ("メトロノームの拍子"_jp);
        static const int common[][2] = { { 2, 4 }, { 3, 4 }, { 4, 4 }, { 5, 4 }, { 6, 8 }, { 7, 8 }, { 9, 8 }, { 12, 8 } };
        int id = 1;
        for (const auto& m : common)
            menu.addItem (id++, juce::String (m[0]) + "/" + juce::String (m[1]), true,
                          session.meterNumerator == m[0] && session.meterDenominator == m[1]);
        menu.addSeparator();
        menu.addItem (100, "ほかの拍子を入力…"_jp);
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&metronomeDots),
                        [safe = juce::Component::SafePointer (this)] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;

        static const int common[][2] = { { 2, 4 }, { 3, 4 }, { 4, 4 }, { 5, 4 }, { 6, 8 }, { 7, 8 }, { 9, 8 }, { 12, 8 } };
        if (result <= (int) std::size (common))
        {
            safe->setMeter (common[result - 1][0], common[result - 1][1]);
            return;
        }

        // ほかの拍子: 「8/9」のように入れる
        auto* window = new AppDialog ("メトロノームの拍子"_jp, "「8/9」のように、分子/分母 を入れてください (分子が1小節の拍の数)"_jp,
                                              juce::MessageBoxIconType::NoIcon, safe.getComponent());
        window->addTextEditor ("meter", juce::String (safe->session.meterNumerator) + "/" + juce::String (safe->session.meterDenominator));
        window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        window->addButton ("キャンセル"_jp, 0, juce::KeyPress (juce::KeyPress::escapeKey));
        window->enterModalState (true, juce::ModalCallbackFunction::create ([safe, window] (int ok)
        {
            if (safe == nullptr || ok != 1)
                return;
            const auto text = window->getTextEditorContents ("meter").trim();
            const auto n = text.upToFirstOccurrenceOf ("/", false, false).trim().getIntValue();
            const auto d = text.containsChar ('/') ? text.fromFirstOccurrenceOf ("/", false, false).trim().getIntValue() : 4;
            if (n < 1 || n > Session::maxMeterNumerator || d < 1 || d > Session::maxMeterDenominator)
            {
                safe->setStatus ("拍子は 1/1 から "_jp + juce::String (Session::maxMeterNumerator) + "/" + juce::String (Session::maxMeterDenominator)
                                 + " の間で入れてください"_jp);
                return;
            }
            safe->setMeter (n, d);
        }), true);
    });
}

void SessionScreen::setMeter (int numerator, int denominator)
{
    session.meterNumerator = juce::jlimit (1, Session::maxMeterNumerator, numerator);
    session.meterDenominator = juce::jlimit (1, Session::maxMeterDenominator, denominator);
    setStatus ("メトロノームの拍子を "_jp + juce::String (session.meterNumerator) + "/" + juce::String (session.meterDenominator)
               + " にしました"_jp);
}

//==============================================================================
// 音源の開始・終了位置 (作者の指示)
double SessionScreen::getPlayStart() const
{
    return session.sourceStartMs / 1000.0;
}

double SessionScreen::getPlayEnd (double length) const
{
    return session.sourceEndMs > 0 ? session.sourceEndMs / 1000.0 : length;
}

void SessionScreen::setSourceRangeHere (bool start, double seconds)
{
    if (! sourceReady)
        return;

    const auto ms = juce::jmax (1, juce::roundToInt ((seconds >= 0.0 ? seconds : getPosition()) * 1000.0));   // 0 は「指定なし」なので 1ms 以上
    // 開始は終了より前、終了は開始より後ろでないといけない。逆になったら、もう片方を外す
    if (start)
    {
        session.sourceStartMs = ms;
        if (session.sourceEndMs > 0 && session.sourceEndMs <= ms)
            session.sourceEndMs = 0;

        // タブ譜もこの位置から流す (作者の指示: 音源の開始位置を手で決めても、タブ譜の流れるタイミングをそれに合わせる)。
        // 前に「ここから流す」で決めた位置は、新しい開始位置に置き換える
        session.scoreStartMs = 0;
    }
    else
    {
        session.sourceEndMs = ms;
        if (session.sourceStartMs > 0 && session.sourceStartMs >= ms)
            session.sourceStartMs = 0;
    }

    setStatus ((start ? "音源の開始位置を "_jp : "音源の終了位置を "_jp) + formatTime (ms / 1000.0) + " にしました"_jp
               + (start && ! scoreViewer.getBarStartBeats().empty() ? "。タブ譜もここから流します"_jp : juce::String()));
    updateSourceRangeButtons();
    if (start)
    {
        updateScoreStartButton();
        updateMetronomeStart();   // タブ譜モードでは、メトロノームの起点も変わる
    }
}

void SessionScreen::clearSourceRange (bool start)
{
    (start ? session.sourceStartMs : session.sourceEndMs) = 0;
    setStatus (start ? "音源の開始位置を解除しました"_jp : "音源の終了位置を解除しました"_jp);
    updateSourceRangeButtons();
    if (start)
    {
        updateScoreStartButton();   // タブ譜も、音源の頭 (か「ここから流す」の位置) から流す
        updateMetronomeStart();
    }
}

//==============================================================================
// 音色の自動切り替え (作者の指示)
void SessionScreen::showToneChangeMenu (double clickedSeconds)
{
    const auto position = getPosition();
    const auto near = timeline.toneMarkNear (clickedSeconds);
    enum { presetBase = 100, removeId = 1, removeAllId = 2,
           metronomeStartId = 10, metronomeClearId = 11, sourceStartId = 12, sourceEndId = 13, sourceStartClearId = 14, sourceEndClearId = 15,
           bpmAddId = 20, bpmRemoveId = 21, bpmRemoveAllId = 22, bpmResetScoreId = 23 };

    juce::PopupMenu presets;
    bool anyPreset = false;
    for (int p = 1; p <= Session::numToneSlots; ++p)
    {
        const auto& s = session.toneSlots[(size_t) p - 1];
        anyPreset = anyPreset || ! s.isEmpty();
        // 中身を一緒に出す (VST ならプラグインの名前も。どのプリセットの VST かが分かるように)
        presets.addItem (presetBase + p, juce::String (p) + ": " + (s.isEmpty() ? "(空き)"_jp : describeToneSlot (s)), ! s.isEmpty());
    }

    // 再生バーの右クリックのメニュー (作者の指示: メトロノームの開始位置と、音源の開始・終了位置も、下の帯・音源のカードではなくここで)
    juce::PopupMenu menu;
    const auto here = formatTime (position);
    menu.addSectionHeader ("メトロノーム"_jp);
    menu.addItem (metronomeStartId, "現在位置 ("_jp + here + ") をメトロノームの開始位置にする"_jp, sourceReady && ! isBarMode());
    if (isBarMode())
        menu.addItem (0, "タブ譜モードでは、タブ譜の小節に合わせて鳴ります"_jp, false);
    if (session.metronomeStartMs > 0)
        menu.addItem (metronomeClearId, "メトロノームの開始位置 ("_jp + formatTime (session.metronomeStartMs / 1000.0) + ") を解除"_jp);

    menu.addSectionHeader ("音源の開始・終了位置"_jp);
    menu.addItem (sourceStartId, "現在位置 ("_jp + here + ") を開始位置にする"_jp, sourceReady);
    menu.addItem (sourceEndId, "現在位置 ("_jp + here + ") を終了位置にする"_jp, sourceReady);
    if (session.sourceStartMs > 0)
        menu.addItem (sourceStartClearId, "開始位置 ("_jp + formatTime (session.sourceStartMs / 1000.0) + ") を解除"_jp);
    if (session.sourceEndMs > 0)
        menu.addItem (sourceEndClearId, "終了位置 ("_jp + formatTime (session.sourceEndMs / 1000.0) + ") を解除"_jp);

    // 音色の自動切り替えは、タブごとに別々 (作者の指示 2026-12-20)。タブがいくつかあれば、今のタブの名前を出す
    menu.addSectionHeader (session.tabs.size() > 1 ? "音色の自動切り替え ("_jp + tabName (session.activeTab) + ")"
                                                   : "音色の自動切り替え"_jp);
    menu.addSubMenu ("現在位置 ("_jp + formatTime (position) + ") から音色を変える"_jp, presets, sourceReady && anyPreset);
    if (! anyPreset)
        menu.addItem (0, "先に音色のプリセット 1・2・3 を作ってください"_jp, false);
    if (near >= 0)
        menu.addItem (removeId, "この切り替え ("_jp + formatTime (session.currentToneChanges()[(size_t) near].ms / 1000.0) + " → プリセット "_jp
                                    + juce::String (session.currentToneChanges()[(size_t) near].preset) + ") を消す"_jp);
    menu.addItem (removeAllId, "音色の切り替えをすべて消す"_jp, ! session.currentToneChanges().empty());

    // BPM の変化 (作者の指示 2026-12-20。タブ譜モードでも使える: 2026-12-21)。
    // タブ譜モードでは、タブ譜のテンポの変化と合わせる (どちらも次の変化まで続く)
    const auto nearBpm = timeline.bpmMarkNear (clickedSeconds);
    menu.addSectionHeader ("BPM の変化"_jp);
    menu.addItem (bpmAddId, "現在位置 ("_jp + here + ") から BPM を変える…"_jp, sourceReady);
    if (nearBpm >= 0)
        menu.addItem (bpmRemoveId, "この BPM の変化 ("_jp + formatTime (session.bpmChanges[(size_t) nearBpm].ms / 1000.0) + " → "
                                       + juce::String (juce::roundToInt (session.bpmChanges[(size_t) nearBpm].bpm)) + ") を消す"_jp);
    menu.addItem (bpmRemoveAllId, "BPM の変化をすべて消す"_jp, ! session.bpmChanges.empty());
    if (! session.tab().tempoEdits.empty())
        menu.addItem (bpmResetScoreId, "タブ譜のテンポの区間で変えた BPM を元に戻す"_jp);

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                        [safe = juce::Component::SafePointer (this), position, near, nearBpm, tabIndex = session.activeTab] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        switch (result)
        {
            case bpmAddId:           safe->askBpmChange (position); return;
            case bpmRemoveId:
                if (juce::isPositiveAndBelow (nearBpm, (int) safe->session.bpmChanges.size()))
                    safe->session.bpmChanges.erase (safe->session.bpmChanges.begin() + nearBpm);
                safe->updateBpmMarks();
                return;
            case bpmRemoveAllId:     safe->session.bpmChanges.clear(); safe->updateBpmMarks(); return;
            case bpmResetScoreId:    safe->session.tab().tempoEdits.clear(); safe->updateEngineTempoMap(); return;
            case metronomeStartId:   safe->setMetronomeStartHere (position); return;
            case metronomeClearId:   safe->clearMetronomeStart(); return;
            case sourceStartId:      safe->setSourceRangeHere (true, position); return;
            case sourceEndId:        safe->setSourceRangeHere (false, position); return;
            case sourceStartClearId: safe->clearSourceRange (true); return;
            case sourceEndClearId:   safe->clearSourceRange (false); return;
            default: break;
        }

        // メニューを出したときのタブの切り替え (出している間にタブを変えても、そちらに足さない)
        if (! juce::isPositiveAndBelow (tabIndex, (int) safe->session.tabs.size()))
            return;
        auto& changes = safe->session.tabs[(size_t) tabIndex].toneChanges;
        if (result > presetBase)
        {
            const auto preset = result - presetBase;
            Session::addToneChange (changes, { juce::roundToInt (position * 1000.0), preset });
            safe->setStatus (formatTime (position) + " から、音色をプリセット "_jp + juce::String (preset) + " にします"_jp);
        }
        else if (result == removeId && juce::isPositiveAndBelow (near, (int) changes.size()))
        {
            changes.erase (changes.begin() + near);
        }
        else if (result == removeAllId)
        {
            changes.clear();
        }

        safe->lastToneChangeIndex = -2;   // 次のタイマーで、今の位置で効いているものを当て直す (再生中なら)
        safe->updateToneMarks();
    });
}

void SessionScreen::updateToneMarks()
{
    std::vector<TimelineView::ToneMark> marks;
    for (const auto& c : session.currentToneChanges())
        marks.push_back ({ c.ms / 1000.0, c.preset });
    timeline.setToneMarks (std::move (marks));
}

void SessionScreen::applyToneChanges (double position, bool playing)
{
    // 再生中だけ切り替える。止まっている間に動かした分は、再生を始めたときに当てる
    if (session.currentToneChanges().empty() || ! playing)
        return;

    const auto index = Session::toneChangeAt (session.currentToneChanges(), juce::roundToInt (position * 1000.0));
    if (index == lastToneChangeIndex)
        return;   // 同じ区間 (途中で手でプリセットを押したら、次の切り替えまではそのまま)

    lastToneChangeIndex = index;
    if (index < 0)
        return;   // 最初の切り替えより前

    const auto preset = session.currentToneChanges()[(size_t) index].preset;
    if (preset == currentPartPresetValue() || session.toneSlots[(size_t) preset - 1].isEmpty())
        return;

    // 自動で切り替える前の、自分で選んだ音色を覚えておく (保存のときは、こちらを書く。作者の指示)。
    // VST なら、つまみを動かした分も残すため、今の設定を読んでおく
    if (! toneBeforeAuto.has_value())
    {
        toneBeforeAuto = session;
        if (isPluginToneSelected())
            if (auto* tone = engine.getPluginTone())
            {
                toneBeforeAuto->pluginPath = tone->getFile().getFullPathName();
                toneBeforeAuto->pluginState = tone->getState().toBase64Encoding();
            }
    }

    // 自動の切り替えは、セッションの変更として扱わない (保存しますか？と聞かれないように。selectTab と同じ)
    const auto wasDirty = isDirty();
    applyPreset (preset);
    currentPartPreset() = preset;
    updatePresetButtons();
    if (! wasDirty)
        markSaved();
    // 右上の文字には出さない (作者の指示。再生中に毎回出てうるさいため。切り替えはプリセットのボタンの色で分かる)
}

void SessionScreen::updateSourceRangeButtons()
{
    sourceStartButton.setEnabled (sourceReady);
    sourceEndButton.setEnabled (sourceReady);
    sourceStartButton.setButtonText (session.sourceStartMs > 0 ? "開始 "_jp + formatTime (session.sourceStartMs / 1000.0) : "開始位置"_jp);
    sourceEndButton.setButtonText (session.sourceEndMs > 0 ? "終了 "_jp + formatTime (session.sourceEndMs / 1000.0) : "終了位置"_jp);
    sourceStartButton.setTooltip ("今の位置を、音源の開始位置にします (頭へ・再生はここから)。右クリックで解除"_jp);
    sourceEndButton.setTooltip ("今の位置を、音源の終了位置にします (ここで曲の終わりとして止まる)。右クリックで解除"_jp);
}

void SessionScreen::clearMetronomeStart()
{
    session.metronomeStartMs = 0;
    setStatus ("メトロノームの開始位置を解除しました"_jp);
    updateMetronomeStart();
}

void SessionScreen::updateMetronomeStart()
{
    // エンジンへ (変わったときだけ)。タブ譜の読み込みや動画との入れ替えで、モードが変わることもある
    const auto offset = getMetronomeOffsetSeconds();
    if (! juce::approximatelyEqual (offset, sentMetronomeOffset))
    {
        sentMetronomeOffset = offset;
        engine.setSyncOffsetSeconds (offset);
    }

    const bool videoMode = ! isBarMode();
    metronomeStartButton.setEnabled (videoMode && sourceReady);
    metronomeStartButton.setButtonText (session.metronomeStartMs > 0 ? "開始 "_jp + formatTime (session.metronomeStartMs / 1000.0)
                                                                     : "ここから開始"_jp);
    metronomeStartButton.setTooltip (videoMode
        ? "今の位置から、メトロノームを始めます (それより前は鳴りません)。右クリックで解除"_jp
        : "動画モード (タブ譜がないとき・動画と入れ替えたとき) で使えます。タブ譜モードでは、タブ譜の小節に合わせて鳴ります"_jp);

    // 再生バーに開始位置の印 (緑の三角) を出す。下の帯のボタンをやめ、再生バーの右クリックで決めるようにしたので、
    // どこにあるかを再生バーで分かるようにする (動画モードのときだけ。タブ譜モードでは使わないので出さない)
    timeline.setMarker (isMetronomeStartActive() ? session.metronomeStartMs / 1000.0 : -1.0);
}

//==============================================================================
// タブ譜の開始位置 (「ここから流す」)
//   再生バーで、タブ譜の1小節目が始まる位置 (前奏の後など) を選んでボタンを押すと、そこにタブ譜の頭を合わせる。
//   タブ譜のカーソル・タブ譜の音・小節のクリック・ループは、getScoreOffsetSeconds() を通して付いてくる。
//   それより前は、カーソルは1小節目で待ち、タブ譜の音は鳴らない。音源が無い (タブ譜だけ) ときは使わない
void SessionScreen::setScoreStartHere()
{
    if (! sourceReady || ! hasSource())
        return;

    // 0 は「指定なし (音源の頭)」と同じ意味なので、そのまま 0 を入れてよい
    session.scoreStartMs = juce::jmax (0, juce::roundToInt (getPosition() * 1000.0));
    setStatus ("タブ譜を "_jp + formatTime (session.scoreStartMs / 1000.0) + " から流します"_jp);
    updateScoreStartButton();
    updateMetronomeStart();   // タブ譜モードでは、メトロノームの起点も変わる
}

void SessionScreen::setEqualBars (bool equal, int barsPerRow)
{
    settings.setScoreEqualBars (equal);
    settings.setScoreBarsPerRow (barsPerRow);
    equalBarsButton.setToggleState (equal, juce::dontSendNotification);
    scoreViewer.setEqualBarWidths (equal, settings.getScoreBarsPerRow());
}

void SessionScreen::clearScoreStart()
{
    session.scoreStartMs = 0;
    setStatus (session.sourceStartMs > 0 ? "タブ譜の開始位置を解除しました (音源の開始位置から流します)"_jp
                                         : "タブ譜の開始位置を解除しました (音源の頭から流します)"_jp);
    updateScoreStartButton();
    updateMetronomeStart();
}

void SessionScreen::updateScoreStartButton()
{
    // PDF は小節が無いが、同じ仕組みで「スクロールを始める位置」になる (作者の指示: PDF では名前を変える)
    const bool pdf = session.isPdfScore();
    const bool hasScore = pdf || ! scoreViewer.getBarStartBeats().empty();
    scoreStartButton.setEnabled (hasSource() && sourceReady && hasScore);
    // ピンのアイコン (作者の画像 2026-12-25)。決めてあるときはアクセントの色にし、時刻は説明 (ツールチップ) に出す。
    // 音源の開始位置に合わせているときも、その時刻を出す (タブ譜がどこから流れるか分かるように)
    const auto startMs = getScoreStartMs();
    scoreStartButton.setToggleState (startMs > 0, juce::dontSendNotification);
    const auto name = pdf ? "スクロール開始位置"_jp : "ここからタブ譜を流す"_jp;
    const auto now = startMs > 0 ? " (今: "_jp + formatTime (startMs / 1000.0) + " から)"_jp : juce::String();
    scoreStartButton.setTooltip (! hasSource() ? name + ": 音源があるときに使えます"_jp
        : pdf ? name + now + ": 再生バーで、PDF のスクロールを始める位置を選んでから押すと、そこから PDF が流れます。右クリックで解除・移動"_jp
              : name + now + ": 再生バーで、タブ譜の1小節目が始まる位置を選んでから押すと、そこからタブ譜が流れます。右クリックで解除・移動"_jp);
}

void SessionScreen::setScoreOffset (int ms)
{
    session.scoreOffsetMs = juce::jlimit (OffsetControl::minMs, OffsetControl::maxMs, ms);
    scoreOffsetControl.setValue (session.scoreOffsetMs);
}

// タブ譜の小節をクリックしたとき: その小節の頭から再生する
void SessionScreen::seekToBar (double barStartBeats)
{
    if (! sourceReady || session.bpm <= 0.0)
        return;

    // カーソルの式 (拍 = (位置 − ずらし) × BPM ÷ 60) を逆にして、小節の頭の位置 (秒) を求める
    const auto seconds = beatsToSeconds (barStartBeats) + getScoreOffsetSeconds();   // テンポの変化に合わせる
    seekTo (clampToLength (seconds));
    grabKeyboardFocus();   // タブ譜 (WebView) に移ったキー操作を、練習画面に戻す
}

// WebView (タブ譜・動画のページ) の上で押されたキー。練習画面で押したのと同じにする
void SessionScreen::handlePageKey (const juce::String& key)
{
    if (key == "Space")           perform (Command::togglePlay);
    else if (key == "ArrowLeft")  perform (Command::rewind);
    else if (key == "Home")       perform (Command::goToStart);
    else if (key == "ArrowRight") perform (Command::fastForward);
    else if (key == "Enter")      perform (Command::tapTempo);
    else if (key == "Escape")     handleEscape();
    else if (key == "ShiftTab")   stepTab (1);
    else if (key == "CtrlW")
    {
        // Ctrl+W: アプリを閉じる (ウィンドウの × と同じ。MainWindow::keyPressed)
        AppLog::write ("Ctrl+W が押された (ページの上)"_jp);
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
        return;
    }

    // タブ譜の編集中は、キーをページに残す (数字キーで続けて編集できるように)
    if (! scoreViewer.isEditing())
        grabKeyboardFocus();
}

//==============================================================================
// タブ譜と動画 (音源) の入れ替え。YouTube とローカル音源 (作者の指示で、ローカル音源でもできるようにした)
// ローカル音源には映像が無いので、左の大きな枠には、今の時刻と音源の名前を大きく出す (ScoreView の音源の表示)
void SessionScreen::toggleSwap()
{
    if (! hasSource())
        return;

    session.videoInMainArea = ! session.videoInMainArea;
    updateSourceUi();
}

void SessionScreen::updateSwapUi()
{
    swapButton.setEnabled (hasSource());
    // 入れ替えは「オン・オフ」ではなく「切り替え」なので、押したあともアクセントの色にしない (作者の指示)
    swapButton.setTooltip (isYouTube()       ? "タブ譜と動画の場所を入れ替えます (タブ譜つきの動画で練習するとき)"_jp
                           : isLocalSource() ? "タブ譜と音源の場所を入れ替えます。ループ・戻る・進むが秒単位になります"_jp
                                             : "音源があるときに使えます"_jp);
    // ローカル音源を入れ替えたとき: 左の大きな枠に、今の時刻と音源の名前を出す (クリックで再生・停止)
    scoreView.setAudioMode (isSwapped() && isLocalSource(), juce::File (session.sourcePath).getFileName());
    sourceHeading.setText (isSwapped() ? "タブ譜"_jp : "音源"_jp, juce::dontSendNotification);   // 「(動画と入れ替え中)」は出さない (作者の指示)
    updateSkipButtons();
    updateLoop();   // ループの A・B の表示 (小節 ⇔ 時刻) を合わせる

    if (isSwapped())
        videoView.setText (session.scorePath().isEmpty() ? "タブ譜がありません"_jp : juce::String());
}

//==============================================================================
void SessionScreen::renameSession (const juce::String& newTitle)
{
    const auto title = newTitle.trim();

    if (title.isEmpty())
    {
        // 空の名前にはしない。元に戻す
        titleLabel.setText (session.title.isEmpty() ? "(無題)"_jp : session.title, juce::dontSendNotification);
        return;
    }

    session.title = title;   // 保存するまでは「未保存の変更」
    titleLabel.setText (title, juce::dontSendNotification);
    resized();   // 曲名の幅が変わるので、アーティスト名の位置を合わせる
}

void SessionScreen::toggleSourceMute()
{
    session.muteSource = ! session.muteSource;
    sourceMuteButton.setToggleState (session.muteSource, juce::dontSendNotification);
    applySourceGain();
    setStatus (session.muteSource ? "音源をミュートしました (タブ譜とメトロノームはそのまま動きます)"_jp : juce::String());
}

void SessionScreen::toggleGuitarMute()
{
    session.muteGuitar = ! session.muteGuitar;
    guitarMuteButton.setToggleState (session.muteGuitar, juce::dontSendNotification);
    applyGuitarGain();
    setStatus (session.muteGuitar ? "ギターをミュートしました"_jp : juce::String());
}

void SessionScreen::toggleMetronomeMute()
{
    session.muteMetronome = ! session.muteMetronome;
    metronomeMuteButton.setToggleState (session.muteMetronome, juce::dontSendNotification);
    applyMetronomeGain();
}

void SessionScreen::applyMetronomeGain()
{
    // ギターのミュートと同じく、スライダーの値 (session.mixMetronome) は変えない
    engine.setMetronomeGain (session.muteMetronome ? 0.0f : (float) session.mixMetronome);
    metronomeGainSlider.setAlpha (session.muteMetronome ? 0.5f : 1.0f);
}

void SessionScreen::applyGuitarGain()
{
    // 音源のミュートと同じく、スライダーの値 (session.mixGuitar) は変えない。解除すると元の音量に戻る
    engine.setGuitarGain (session.muteGuitar ? 0.0f : (float) session.mixGuitar);
    guitarGainSlider.setAlpha (session.muteGuitar ? 0.5f : 1.0f);
}

//==============================================================================
// タブ譜のタブ (作者の指示 2026-12-25。前のリード・バッキング)
//   ブラウザのタブのように最大 5 つ。タブごとに別のタブ譜のファイル (Guitar Pro のトラック・PDF・MusicXML) を持てる。
//   タブごとに、名前・音色のプリセット・音色の自動切り替え・PDF の繰り返し・区間の BPM・タブ譜の音 (MIDI) の音量を持つ。
//   ループ (A・B) と BPM のつまみは、セッションで 1 つ (タブを切り替えても同じ)
juce::String SessionScreen::tabName (int index) const
{
    if (! juce::isPositiveAndBelow (index, (int) session.tabs.size()))
        return {};

    const auto& t = session.tabs[(size_t) index];
    if (t.name.isNotEmpty())
        return t.name;

    // Guitar Pro なら、トラックの名前。今読み込んでいるファイルでなくても、前に読み込んだときの名前を使う
    // (前は今のファイルのときだけで、空のタブ・別のファイルのタブにすると、ほかのタブがファイル名になっていた。作者の指摘 2026-12-25)
    if (t.hasFile() && ! t.isPdf())
        if (const auto it = scoreTrackNames.find (t.path); it != scoreTrackNames.end())
            if (juce::isPositiveAndBelow (t.track, it->second.size()) && it->second[t.track].isNotEmpty())
                return it->second[t.track];

    if (t.hasFile())
        return juce::File (t.path).getFileNameWithoutExtension();
    return Session::defaultTabName (index);
}

void SessionScreen::setUpTabTrack()
{
    auto& t = session.tab();
    if (! t.hasFile() || t.isPdf())
    {
        updateTrackTabs();
        return;
    }

    const auto& tracks = scoreViewer.getTracks();
    const auto wasDirty = isDirty();
    bool askNow = false;

    auto& names = scoreTrackNames[t.path];
    names.clear();
    for (const auto& track : tracks)
        names.add (track.name);

    if (! juce::isPositiveAndBelow (t.track, (int) tracks.size()))
        t.track = -1;

    // まだ決めていない (新しく選んだファイル) なら、ギターのトラックから仮に決める。ギターが 2 つ以上なら、選ぶ画面を出す。
    // セットリストの通し再生では、カウントダウンを止めないよう、聞かずに仮のまま使う
    if (t.track < 0 && ! tracks.empty())
    {
        t.track = unusedTrackFor (session.activeTab);
        askNow = ScoreParts::guitarTracks (tracks).size() >= 2 && ! openContext.isSetlist();
        partsChoiceWasClean = ! wasDirty;
    }

    if (t.track >= 0)
        scoreViewer.showTrack (t.track);

    // 自動で決めただけなら「未保存」にしない (次に保存したときに一緒に保存される)
    if (! wasDirty)
        markSaved();

    updateTrackTabs();

    if (askNow)
        chooseTabTrack (true);
}

int SessionScreen::unusedTrackFor (int tabIndex) const
{
    const auto& tracks = scoreViewer.getTracks();
    if (! juce::isPositiveAndBelow (tabIndex, (int) session.tabs.size()) || tracks.empty())
        return -1;

    const auto& path = session.tabs[(size_t) tabIndex].path;
    std::vector<int> used;
    for (int i = 0; i < (int) session.tabs.size(); ++i)
        if (i != tabIndex && session.tabs[(size_t) i].path == path)
            used.push_back (session.tabs[(size_t) i].track);
    const auto isUnused = [&] (int track) { return std::find (used.begin(), used.end(), track) == used.end(); };

    // ギターのトラックを先に。ギターがみな使われていれば、ほかのトラック (ベース・ドラムなど)
    const auto guitars = ScoreParts::guitarTracks (tracks);
    for (auto c : guitars)
        if (isUnused (c))
            return c;
    for (int i = 0; i < (int) tracks.size(); ++i)
        if (isUnused (i))
            return i;
    return guitars.empty() ? 0 : guitars.front();
}

void SessionScreen::chooseTabTrack (bool justLoaded)
{
    const auto& tracks = scoreViewer.getTracks();
    if (tracks.empty() || session.isPdfScore() || session.scorePath() != loadedScorePath)
    {
        setStatus ("Guitar Pro のタブ譜を選ぶと、トラックを選べます"_jp);
        return;
    }

    // 選べるのはギターのトラック。ギターと見分けられるトラックが 1 つ以下なら、すべてのトラック
    // (同じ曲の別のパートを弾くためのタブなので、ギターが 1 つでも、ほかのトラックを選べるように)
    auto candidates = ScoreParts::guitarTracks (tracks);
    if (candidates.size() < 2)
    {
        candidates.clear();
        for (int i = 0; i < (int) tracks.size(); ++i)
            candidates.push_back (i);
    }

    juce::StringArray names;
    for (auto track : candidates)
        names.add (ScoreParts::displayName (tracks, track));

    const auto message = (justLoaded ? "タブ譜を読み込みました。"_jp : juce::String())
                       + "このタブ (「"_jp + tabName (session.activeTab) + "」) で出すトラックを選んでください。"_jp;
    partsWindow = std::make_unique<AppDialog> ("トラックを選ぶ"_jp, message, juce::MessageBoxIconType::NoIcon, this);
    partsWindow->addComboBox ("track", names, "トラック"_jp);
    const auto it = std::find (candidates.begin(), candidates.end(), session.tab().track);
    partsWindow->getComboBoxComponent ("track")->setSelectedItemIndex (it == candidates.end() ? 0 : (int) std::distance (candidates.begin(), it));
    partsWindow->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    partsWindow->addButton ("キャンセル"_jp, 0, juce::KeyPress (juce::KeyPress::escapeKey));

    partsWindow->enterModalState (true, juce::ModalCallbackFunction::create (
        [safe = juce::Component::SafePointer (this), candidates, justLoaded, tabIndex = session.activeTab] (int result)
        {
            if (safe == nullptr || safe->partsWindow == nullptr)
                return;

            if (result == 1 && tabIndex == safe->session.activeTab)
            {
                const auto chosen = safe->partsWindow->getComboBoxComponent ("track")->getSelectedItemIndex();
                if (juce::isPositiveAndBelow (chosen, (int) candidates.size()))
                {
                    safe->session.tab().track = candidates[(size_t) chosen];
                    safe->scoreViewer.showTrack (safe->session.tab().track);
                    safe->updateTrackTabs();
                }
            }

            // 開いたときに聞いたのなら、選んだ結果をそのまま保存する (保存しないと、次に開いたときにまた聞くため)。
            // ほかに未保存の変更があるときは、いつもの保存に任せる
            if (justLoaded && safe->partsChoiceWasClean && safe->writeToDisk())
                safe->markSaved();

            safe->partsWindow = nullptr;
            safe->grabKeyboardFocus();
        }), false);
}

void SessionScreen::selectTab (int index, bool fromUser)
{
    if (! juce::isPositiveAndBelow (index, (int) session.tabs.size()))
        return;

    const auto& next = session.tabs[(size_t) index];

    // 編集した .gp を保存しないまま、別のファイルのタブにすると、編集が消えるので止める
    if (! scoreEdits.empty() && next.path != loadedScorePath)
    {
        setStatus ("タブ譜の編集を保存 (Ctrl+S) してから、別のファイルのタブに切り替えてください"_jp);
        updateTrackTabs();
        return;
    }

    if (fromUser)
        toneBeforeAuto.reset();   // 自分でタブを切り替えた (そのタブのプリセットの音色になる): これを保存する

    // タブの切り替え (と、それに合わせたプリセットの音色) は、セッションの変更として扱わない (作者の指示)。
    // 切り替えるだけで「保存しますか？」と聞かれないよう、ほかに変更が無ければ「保存済み」のままにする
    const auto wasDirty = isDirty();
    session.activeTab = index;
    const auto& t = session.tab();

    if (t.path != loadedScorePath)
    {
        pdfPendingRepeatStart = -1.0;
        loadScore();   // 別のファイル (か、空のタブ) なら読み直す
    }
    else
    {
        if (t.isPdf())
            sendPdfRepeats();
        else if (t.track >= 0)
            scoreViewer.showTrack (t.track);
        updateScoreUi();
    }

    if (fromUser)
    {
        // そのタブに割り当てたプリセットの音色にする
        const auto slot = currentPartPreset();
        if (slot > 0 && ! session.toneSlots[(size_t) slot - 1].isEmpty())
            applyPreset (slot);
        // 右上に「○○のタブにしました」は出さない (作者の指示 2026-12-27。タブの塗りで分かる)
    }

    // 最後に選んだタブを覚える (次に開いたとき、そのタブから始める)。
    // ほかに未保存の変更が無ければ、そのまま保存する (変更として「保存 *」にはしない)
    if (fromUser && ! wasDirty && writeToDisk())
        markSaved();

    // 音色の自動切り替え・区間の BPM はタブごと: 次のタイマーで当て直す・テンポを作り直す
    lastToneChangeIndex = -2;
    updateEngineTempoMap();

    updateTrackTabs();
    updatePresetButtons();
}

void SessionScreen::stepTab (int direction)
{
    const auto n = (int) session.tabs.size();
    if (n < 2)
        return;
    selectTab ((session.activeTab + direction + n) % n, true);
}

void SessionScreen::addScoreTab()
{
    if (! scoreEdits.empty())
    {
        setStatus ("タブ譜の編集を保存 (Ctrl+S) してから、新しいタブを作ってください"_jp);
        return;
    }

    // 今のタブに .gp を読み込んでいるか (同じ曲の別のトラックのタブを作れる)
    const auto current = session.tab();
    const auto sameFile = current.hasFile() && ! current.isPdf() && current.path == loadedScorePath
                       && ! scoreViewer.getTracks().empty();

    const auto index = session.addTab();
    if (index < 0)
    {
        setStatus ("タブは "_jp + juce::String (Session::maxTabs) + " つまでです"_jp);
        return;
    }

    // タブは、同じ曲の別のパート (トラック) を弾くためのもの (作者の指示 2026-12-25):
    //   .gp を読み込んでいれば、同じファイルで、ほかのタブが使っていないトラックにして、トラックを選ぶ画面を出す
    //   読み込んでいなければ (空・PDF)、ファイルを選ぶ画面を出す。キャンセルしたら空のタブ (「＋ タブ譜を選択」で待つ)
    if (sameFile)
    {
        auto& t = session.tabs[(size_t) index];
        t.setFile (current.path);
        t.tempoEdits = current.tempoEdits;   // 区間で直した BPM は録音に合わせたものなので、同じファイルなら引き継ぐ
        t.track = unusedTrackFor (index);
    }

    selectTab (index, true);
    resized();

    if (sameFile)
        chooseTabTrack (false);
    else
        chooseScoreFile();
}

void SessionScreen::showTabMenu (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) session.tabs.size()))
        return;

    // 右クリックしたタブにしてから、メニューを出す (トラック・ファイルの操作は今のタブにするため)
    if (index != session.activeTab)
    {
        selectTab (index, true);
        if (session.activeTab != index)
            return;   // 切り替えられなかった (編集が未保存)
    }

    const auto& t = session.tab();
    enum { renameId = 1, trackId, fileId, removeScoreId, closeId };
    juce::PopupMenu menu;
    menu.addItem (renameId, "名前を変更"_jp);
    if (t.hasFile() && ! t.isPdf())
        menu.addItem (trackId, "トラックを選ぶ"_jp, scoreViewer.getTracks().size() > 1);
    menu.addItem (fileId, t.hasFile() ? "タブ譜を選び直す… (Guitar Pro・PDF)"_jp : "タブ譜を選ぶ… (Guitar Pro・PDF)"_jp);
    menu.addSeparator();
    menu.addItem (removeScoreId, "タブ譜を外す (タブは残す)"_jp, t.hasFile());
    menu.addItem (closeId, "このタブを消す"_jp);

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                        [safe = juce::Component::SafePointer (this), index] (int result)
    {
        if (safe == nullptr || result == 0 || safe->session.activeTab != index)
            return;

        if (result == renameId)       safe->renameTab (index);
        if (result == trackId)        safe->chooseTabTrack (false);
        if (result == fileId)         safe->chooseScoreFile();
        if (result == removeScoreId)  safe->removeScore();
        if (result == closeId)        safe->removeScoreTab (index);
    });
}

void SessionScreen::removeScoreTab (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) session.tabs.size()))
        return;

    const auto remove = [safe = juce::Component::SafePointer (this), index]
    {
        if (safe == nullptr || ! juce::isPositiveAndBelow (index, (int) safe->session.tabs.size()))
            return;

        const auto name = safe->tabName (index);
        safe->session.removeTab (index);
        safe->selectTab (safe->session.activeTab, false);   // 残ったタブ (のファイル) を出す
        safe->setStatus ("「"_jp + name + "」のタブを消しました"_jp);
        safe->resized();
    };

    // ファイルや音色の切り替えのあるタブは、消す前に聞く
    const auto& t = session.tabs[(size_t) index];
    if (! t.hasFile() && t.toneChanges.empty())
    {
        remove();
        return;
    }

    auto* dialog = new AppDialog ("タブを消す"_jp,
                                  "「"_jp + tabName (index) + "」のタブを消しますか？ このタブの音色の自動切り替え・PDF の繰り返しも消えます (タブ譜のファイルは消えません)"_jp,
                                  juce::MessageBoxIconType::QuestionIcon, this);
    dialog->addButton ("消す"_jp, 1, juce::KeyPress (juce::KeyPress::returnKey));
    dialog->addButton ("キャンセル"_jp, 0, juce::KeyPress (juce::KeyPress::escapeKey));
    dialog->enterModalState (true, juce::ModalCallbackFunction::create ([remove] (int result)
    {
        if (result == 1)
            remove();
    }), true);
}

void SessionScreen::moveScoreTab (int from, int to)
{
    session.moveTab (from, to);
    updateTrackTabs();
}

void SessionScreen::renameTab (int index)
{
    askName ("タブの名前"_jp, session.tabs[(size_t) index].name, Session::maxPartNameLength,
             [safe = juce::Component::SafePointer (this), index] (const juce::String& name)
    {
        if (safe == nullptr || ! juce::isPositiveAndBelow (index, (int) safe->session.tabs.size()))
            return;
        safe->session.tabs[(size_t) index].name = name;
        safe->updateTrackTabs();
    });
}

void SessionScreen::sendTabTracks()
{
    // 鳴らすのは、今のファイルの .gp のタブのトラックだけ (ほかのトラックは鳴らさない)。音は再生中だけ出る (ScoreViewer::setPosition)
    std::vector<ScoreViewer::MidiTrack> tracks;
    for (int i = 0; i < (int) midiRowTabs.size(); ++i)
    {
        const auto& t = session.tabs[(size_t) midiRowTabs[(size_t) i]];
        tracks.push_back ({ t.track, t.midiVolume, t.midiMuted });
        tabMidiSliders[(size_t) i].setAlpha (t.midiMuted ? 0.5f : 1.0f);
    }
    scoreViewer.setMidiTracks (tracks);
}

void SessionScreen::updateTrackTabs()
{
    // タブ
    std::vector<TrackTabBar::Item> items;
    const auto& tracks = scoreViewer.getTracks();
    for (int i = 0; i < (int) session.tabs.size(); ++i)
    {
        const auto& t = session.tabs[(size_t) i];
        juce::String tip;
        if (! t.hasFile())
            tip = "タブ譜がまだありません。右クリックで選べます"_jp;
        else if (! t.isPdf() && t.path == loadedScorePath && t.track >= 0)
            tip = juce::File (t.path).getFileName() + " / " + ScoreParts::displayName (tracks, t.track);
        else
            tip = juce::File (t.path).getFileName();
        items.push_back ({ tabName (i), tip + "\n"_jp + "右クリック: 名前・トラック・ファイル・消す。ドラッグで順を変える"_jp, ! t.hasFile() });
    }
    trackTabs.setItems (std::move (items), session.activeTab, (int) session.tabs.size() < Session::maxTabs);

    // ミキサーのタブ譜の音の行: 今読み込んでいる .gp を使うタブ (トラックの決まっているもの)
    std::vector<int> rows;
    for (int i = 0; i < (int) session.tabs.size(); ++i)
    {
        const auto& t = session.tabs[(size_t) i];
        if (t.hasFile() && ! t.isPdf() && t.path == loadedScorePath && t.track >= 0)
            rows.push_back (i);
    }
    midiRowTabs = rows;
    for (int i = 0; i < (int) midiRowTabs.size(); ++i)
    {
        const auto& t = session.tabs[(size_t) midiRowTabs[(size_t) i]];
        const auto name = tabName (midiRowTabs[(size_t) i]);
        tabMidiLabels[(size_t) i].setText (name, juce::dontSendNotification);
        tabMidiLabels[(size_t) i].setTooltip ("タブ譜の「"_jp + name + "」のトラックの音 (MIDI)"_jp);
        tabMidiSliders[(size_t) i].setValue (t.midiVolume, juce::dontSendNotification);
        tabMidiMuteButtons[(size_t) i].setToggleState (t.midiMuted, juce::dontSendNotification);
        tabMidiMuteButtons[(size_t) i].setTooltip ("タブ譜の「"_jp + name + "」の音を消します"_jp);
    }
    sendTabTracks();
    updateToneMarks();   // 再生バーの音色の切り替えの印は、今のタブのもの

    if ((int) midiRowTabs.size() != tabRowsShown)
        resized();
}

//==============================================================================
// 音色のプリセット 1・2・3
juce::String SessionScreen::describeToneSlot (const ToneSlot& slot) const
{
    if (slot.tonePresetId == namTonePresetId)
        return "NAM: "_jp + (slot.namModelPath.isEmpty() ? "なし"_jp : juce::File (slot.namModelPath).getFileNameWithoutExtension());
    if (slot.tonePresetId == pluginTonePresetId)
        return "VST: "_jp + (slot.pluginPath.isEmpty() ? "なし"_jp : juce::File (slot.pluginPath).getFileNameWithoutExtension());
    return juce::String::fromUTF8 (getTonePresets()[(size_t) findTonePresetIndex (slot.tonePresetId)].name);
}

juce::String SessionScreen::shortToneSlotName (const ToneSlot& slot) const
{
    // 「VST: 」「NAM: 」は付けない (ボタンの幅が狭いため。中身の詳しい説明はツールチップ)
    if (slot.tonePresetId == namTonePresetId)
        return slot.namModelPath.isEmpty() ? juce::String ("NAM") : juce::File (slot.namModelPath).getFileNameWithoutExtension();
    if (slot.tonePresetId == pluginTonePresetId)
        return slot.pluginPath.isEmpty() ? juce::String ("VST") : juce::File (slot.pluginPath).getFileNameWithoutExtension();
    return describeToneSlot (slot);
}

void SessionScreen::pressPreset (int slot)
{
    if (! juce::isPositiveAndBelow (slot - 1, Session::numToneSlots))
        return;

    toneBeforeAuto.reset();   // 自分で選んだ: これを保存する

    const auto part = "「"_jp + tabName (session.activeTab) + "」のタブ"_jp;

    // VST を選んでいるときの、空のプリセット 2・3: VST を選んでもらう (作者の指示。1 は最初に選んだ VST になる)
    if (session.toneSlots[(size_t) slot - 1].isEmpty() && isPluginToneSelected() && slot >= 2)
    {
        chooseVstForPreset (slot);
        return;
    }

    if (session.toneSlots[(size_t) slot - 1].isEmpty())
    {
        savePreset (slot);
        setStatus ("今の音色をプリセット "_jp + juce::String (slot) + " に保存し、"_jp + part + "に割り当てました"_jp);
    }
    else
    {
        applyPreset (slot);
        setStatus ("プリセット "_jp + juce::String (slot) + " (" + describeToneSlot (session.toneSlots[(size_t) slot - 1])
                   + ") を"_jp + part + "に割り当てました"_jp);
    }

    currentPartPreset() = slot;
    updatePresetButtons();
}

void SessionScreen::stepPreset (int direction)
{
    // 中身のあるプリセットだけを、順に回す (1 → 2 → 3 → 1 …)
    std::vector<int> filled;
    for (int slot = 1; slot <= Session::numToneSlots; ++slot)
        if (! session.toneSlots[(size_t) slot - 1].isEmpty())
            filled.push_back (slot);

    if (filled.empty())
    {
        setStatus ("音色のプリセットがありません。音色の欄の 1・2・3 を押すと、今の音色を保存できます"_jp);
        return;
    }

    const auto n = (int) filled.size();
    const auto it = std::find (filled.begin(), filled.end(), currentPartPreset());
    const auto index = it == filled.end() ? (direction > 0 ? 0 : n - 1)
                                          : ((int) std::distance (filled.begin(), it) + direction + n) % n;
    pressPreset (filled[(size_t) index]);
}

//==============================================================================
// ラジアルメニューに並べる操作 (上から時計回り。作者の画像のとおり)
std::vector<RadialMenu::Item> SessionScreen::makeRadialItems()
{
    const bool hasLoop = session.loopEndMs > session.loopStartMs;
    const bool hasTwoParts = session.tabs.size() > 1;
    bool hasPresets = false;
    for (const auto& slot : session.toneSlots)
        hasPresets = hasPresets || ! slot.isEmpty();

    return {
        { "再生・停止"_jp,               [this] { perform (Command::togglePlay); } },
        { session.loopEnabled ? "ループ解除"_jp : "ループ"_jp,
                                         [this] { perform (Command::toggleLoop); }, hasLoop },
        { "右の音色プリセット"_jp,       [this] { stepPreset (1); }, hasPresets },
        { session.muteGuitar ? "ギターミュート解除"_jp : "ギターミュート"_jp,
                                         [this] { toggleGuitarMute(); } },
        { "メトロノームオン・オフ"_jp,   [this] { perform (Command::toggleMetronome); } },
        { session.muteSource ? "音源ミュート解除"_jp : "音源ミュート"_jp,
                                         [this] { toggleSourceMute(); } },
        { "左の音色プリセット"_jp,       [this] { stepPreset (-1); }, hasPresets },
        { "トラック切り替え"_jp,         [this] { stepTab (1); }, hasTwoParts },
    };
}

void SessionScreen::savePreset (int slot)
{
    auto& s = session.toneSlots[(size_t) slot - 1];
    s.tonePresetId = session.tonePresetId;
    s.namModelPath = session.namModelPath;
    s.irPath = session.irPath;
    s.inputGainDb = session.inputGainDb;
    s.noiseGateDb = session.noiseGateDb;
    s.pluginPath = session.pluginPath;
    s.pluginState = session.pluginState;

    // プラグインのつまみは、今の状態を保存する (セッションの保存を待たずに)
    if (session.tonePresetId == pluginTonePresetId)
        if (auto* tone = engine.getPluginTone())
        {
            s.pluginState = tone->getState().toBase64Encoding();
            if (pluginSlotForPreset (slot) == engine.getActivePluginSlot())
                pluginSlotOwner[(size_t) engine.getActivePluginSlot()] = slot;   // 今鳴らしているものが、このプリセット
        }

    updatePresetButtons();
}

void SessionScreen::applyPreset (int slot)
{
    const auto& s = session.toneSlots[(size_t) slot - 1];
    if (s.isEmpty())
        return;

    session.tonePresetId = s.tonePresetId;
    session.namModelPath = s.namModelPath;
    session.irPath = s.irPath;
    session.inputGainDb = s.inputGainDb;
    session.noiseGateDb = s.noiseGateDb;

    // 音色を開いたときと同じ順で、エンジンに渡す (applySessionToEngine)
    selectTone (session.tonePresetId == namTonePresetId    ? namToneIndex
              : session.tonePresetId == pluginTonePresetId ? pluginToneIndex
                                                           : findTonePresetIndex (session.tonePresetId), false);
    engine.setInputGainDb ((float) session.inputGainDb);
    engine.setNoiseGateDb ((float) session.noiseGateDb);
    loadNamTone();

    if (session.tonePresetId == pluginTonePresetId && s.pluginPath.isNotEmpty())
    {
        session.pluginPath = s.pluginPath;
        session.pluginState = s.pluginState;
        activatePresetPlugin (slot);   // 読み込んであれば、鳴らすスロットを切り替えるだけ
    }

    updateToneSummary();
}

//==============================================================================
// VST の複数プリセット
int SessionScreen::pluginSlotForPreset (int preset) const
{
    const auto& s = session.toneSlots[(size_t) preset - 1];
    const juce::File file (s.pluginPath);

    // 同時に2つ作れないプラグイン: すでにあるスロット、または前のプリセットと同じスロットを使い回す
    if (PluginLocator::isSingleInstance (file))
    {
        for (int slot = 0; slot < AudioEngine::numPluginSlots; ++slot)
            if (auto* tone = engine.getPluginTone (slot); tone != nullptr && tone->getFile() == file)
                return slot;

        for (int q = 1; q < preset; ++q)
        {
            const auto& other = session.toneSlots[(size_t) q - 1];
            if (other.tonePresetId == pluginTonePresetId && juce::File (other.pluginPath) == file)
                return pluginSlotForPreset (q);
        }
    }
    return preset - 1;
}

int SessionScreen::directPluginSlot() const
{
    // 今のパートのプリセットがこの VST なら、そのスロット。そうでなければ、VST のプリセットが使っていないスロット
    const auto current = currentPartPresetValue();
    if (current > 0)
    {
        const auto& s = session.toneSlots[(size_t) current - 1];
        if (s.tonePresetId == pluginTonePresetId && s.pluginPath == session.pluginPath)
            return pluginSlotForPreset (current);
    }

    for (int slot = 0; slot < AudioEngine::numPluginSlots; ++slot)
        if (session.toneSlots[(size_t) slot].tonePresetId != pluginTonePresetId || session.toneSlots[(size_t) slot].pluginPath.isEmpty())
            return slot;
    return 0;
}

void SessionScreen::setUpPluginSlots()
{
    const bool usesPlugin = session.tonePresetId == pluginTonePresetId || session.pluginPath.isNotEmpty();

    // 鳴らすスロットを先に決める (今の VST の読み込み・編集画面は、このスロットのもの)
    if (usesPlugin)
    {
        const auto slot = directPluginSlot();
        engine.setActivePluginSlot (slot);
        const auto current = currentPartPresetValue();
        pluginSlotOwner[(size_t) slot] = current > 0 && pluginSlotForPreset (current) == slot ? current : 0;
        loadPluginTone();
    }

    // プリセットの VST を、それぞれのスロットに読み込む (保存した設定で)。今鳴らしているスロットは上で読み込んだ
    for (int preset = 1; preset <= Session::numToneSlots; ++preset)
    {
        const auto& s = session.toneSlots[(size_t) preset - 1];
        // ネットワークの場所のプラグインは読み込まない。あるかも見に行かない (セキュリティ。SessionRisk.h)
        if (s.tonePresetId != pluginTonePresetId || s.pluginPath.isEmpty() || SessionRisk::isNetworkPath (s.pluginPath)
            || ! juce::File (s.pluginPath).exists())
            continue;

        const auto slot = pluginSlotForPreset (preset);
        if (slot != preset - 1)
            continue;   // 使い回し (同時に2つ作れないプラグイン): 設定は、そのプリセットを押したときに入れる
        if (usesPlugin && slot == engine.getActivePluginSlot())
            continue;

        juce::MemoryBlock state;
        if (s.pluginState.isNotEmpty())
            state.fromBase64Encoding (s.pluginState);
        pluginSlotOwner[(size_t) slot] = preset;
        engine.loadPluginToneAsync (slot, juce::File (s.pluginPath), state, nullptr);
    }
}

void SessionScreen::activatePresetPlugin (int preset)
{
    const auto slot = pluginSlotForPreset (preset);
    const juce::File file (session.toneSlots[(size_t) preset - 1].pluginPath);
    const auto openPlace = pluginCard.getPlace();   // 開いていた場所 (左の大きな枠・別のウィンドウ)
    auto* tone = engine.getPluginTone (slot);

    if (tone != nullptr && tone->getFile() == file && pluginSlotOwner[(size_t) slot] == preset)
    {
        // 読み込んであり、このプリセットの設定のまま: 鳴らすスロットを切り替えるだけ
        engine.setActivePluginSlot (slot);
        pluginBaselineState = tone->getParameterFingerprint();
        pluginCard.setState (PluginToneCard::State::ready);
    }
    else
    {
        // 使い回しのスロットで、ほかのプリセットの設定が入っている: その設定 (つまみを動かした分も) を
        // 元のプリセットに残してから、このプリセットの設定を入れる
        const auto owner = pluginSlotOwner[(size_t) slot];
        if (tone != nullptr && owner > 0 && owner != preset
            && juce::File (session.toneSlots[(size_t) owner - 1].pluginPath) == tone->getFile())
            session.toneSlots[(size_t) owner - 1].pluginState = tone->getState().toBase64Encoding();

        engine.setActivePluginSlot (slot);
        pluginSlotOwner[(size_t) slot] = preset;
        loadPluginTone();   // 同じプラグインなら設定だけ入れる。違えば作る (今のスロットに)
    }

    if (openPlace != PluginToneCard::Place::none)
        pluginCard.requestOpen (openPlace);   // 開いていたら、新しいプリセットのプラグインの画面を同じ場所に開く
}

void SessionScreen::chooseVstForPreset (int preset)
{
    const auto folders = PluginLocator::getVst3Folders();
    fileChooser = std::make_unique<juce::FileChooser> ("プリセット "_jp + juce::String (preset) + " の VST3 プラグインを選ぶ"_jp,
                                                       folders.getFirst(), "*.vst3");
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectDirectories,
                              [safe = juce::Component::SafePointer (this), preset] (const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (safe == nullptr || file == juce::File())
            return;

        // 今の音色の設定 (入力の大きさなど) で、選んだ VST のプリセットを作る。プラグインの設定は、保存のときに入る
        auto& s = safe->session.toneSlots[(size_t) preset - 1];
        s = {};
        s.tonePresetId = pluginTonePresetId;
        s.pluginPath = file.getFullPathName();
        s.inputGainDb = safe->session.inputGainDb;
        s.noiseGateDb = safe->session.noiseGateDb;

        safe->toneBeforeAuto.reset();   // 自分で選んだ: これを保存する
        safe->currentPartPreset() = preset;
        safe->applyPreset (preset);
        safe->updatePresetButtons();
        safe->setStatus ("プリセット "_jp + juce::String (preset) + " に "_jp + file.getFileNameWithoutExtension()
                         + " を入れました。プリセットを押すと、すぐに切り替わります"_jp);
    });
}

void SessionScreen::clearPreset (int slot)
{
    session.toneSlots[(size_t) slot - 1] = {};
    for (auto& t : session.tabs)
        if (t.preset == slot)
            t.preset = 0;
    updatePresetButtons();
}

void SessionScreen::showPresetMenu (int slot)
{
    const auto empty = session.toneSlots[(size_t) slot - 1].isEmpty();

    // 作者の指示: 「名前を変更」と「空にする」
    juce::PopupMenu menu;
    menu.addItem (1, "名前を変更"_jp, ! empty);
    menu.addItem (2, "空にする"_jp, ! empty);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetButtons[(size_t) slot - 1]),
                        [safe = juce::Component::SafePointer (this), slot] (int result)
    {
        if (safe == nullptr)
            return;

        if (result == 1)
        {
            auto& s = safe->session.toneSlots[(size_t) slot - 1];
            safe->askName ("プリセット "_jp + juce::String (slot) + " の名前"_jp, s.name, ToneSlot::maxNameLength,
                           [safe, slot] (const juce::String& name)
            {
                if (safe == nullptr)
                    return;
                safe->session.toneSlots[(size_t) slot - 1].name = name;
                safe->updatePresetButtons();
            });
        }
        else if (result == 2)
        {
            safe->clearPreset (slot);
            safe->setStatus ("プリセット "_jp + juce::String (slot) + " を空にしました"_jp);
        }
    });
}

void SessionScreen::updatePresetButtons()
{
    const auto current = currentPartPreset();
    const auto part = "「"_jp + tabName (session.activeTab) + "」のタブ"_jp;

    for (int i = 0; i < Session::numToneSlots; ++i)
    {
        const auto slot = i + 1;
        const auto& s = session.toneSlots[(size_t) i];
        auto& button = presetButtons[(size_t) i];

        button.setToggleState (slot == current, juce::dontSendNotification);
        button.setAlpha (s.isEmpty() ? 0.6f : 1.0f);   // 空きは薄く
        // 作者のレイアウト: 「1：プリセット名」(VST はプラグインの名前、NAM はモデルの名前)
        button.setButtonText (juce::String (slot) + "："_jp + (s.isEmpty() ? "空き"_jp : s.name.isNotEmpty() ? s.name : shortToneSlotName (s)));
        button.setTooltip (s.isEmpty()
            ? "プリセット "_jp + juce::String (slot) + " (空き)。押すと今の音色を保存して、"_jp + part + "に割り当てます"_jp
            : "プリセット "_jp + juce::String (slot) + ": "_jp + describeToneSlot (s) + "。押すと"_jp + part
                  + "に割り当てます。右クリックで保存し直す・空にする"_jp);
    }
}

//==============================================================================
// 読み込み中の画面
void SessionScreen::updateLoading()
{
    if (! loading)
        return;

    // タブ譜: 描き終えた (ファイルが無い・タブ譜が無いなら待たない)
    const auto scoreFile = currentScoreFile();
    const bool scoreReady = session.scorePath().isEmpty() || ! scoreFile.existsAsFile() || scoreViewer.isRendered();

    // 音源: 再生できる・読めなかった (音源が無いなら待たない)
    // YouTube をつながるまで待っているときも待たない (オフラインモード)
    const bool sourceDone = ! hasSource() || sourceReady || sourceFailed || youtubeWaitingForNetwork;

    const bool timedOut = juce::Time::getMillisecondCounterHiRes() - loadingStartedMs > maxLoadingMs;

    if ((scoreReady && sourceDone) || timedOut)
    {
        loading = false;
        loadingOverlay.setVisible (false);
        placeWebViews();   // 隠していたタブ譜・動画を出す
        releasePluginsAfterPaint = true;   // 画面を描いたら VST を作り始める (paint)
        repaint();
        return;
    }

    loadingOverlay.toFront (false);
    // repaint は frameVBlank が毎フレーム呼ぶ (144 Hz でもなめらかな回る弧)
}

void SessionScreen::toggleBottomBar()
{
    bottomBarCollapsed = ! bottomBarCollapsed;
    settings.setBottomBarCollapsed (bottomBarCollapsed);
    // たたむ: 帯が右へすべって消えてから (着いたコマ)、帯の分の高さを動画・タブ譜に回す。並びは動き終わるまで変わらない。
    // 出す: 先に帯の分の高さを空けてから、帯が右からすべって入る (動画・タブ譜の窓の上に帯が重ならないように)
    bottomFold.setTarget (! bottomBarCollapsed);
    if (! bottomBarCollapsed || ! bottomFold.isAnimating())
    {
        resized();
        repaint();
    }
}

void SessionScreen::toggleVideoCard()
{
    videoCardCollapsed = ! videoCardCollapsed;
    settings.setVideoCardCollapsed (videoCardCollapsed);
    videoCollapseButton.setButtonText (videoCardCollapsed ? juce::String::fromUTF8 ("▼") : juce::String::fromUTF8 ("▲"));
    videoCollapseButton.setTooltip (videoCardCollapsed ? "音源のカードを広げる"_jp : "音源のカードをたたむ"_jp);
    videoFold.setTarget (! videoCardCollapsed);   // 上へたたむ・下へ広げる (動いている間、毎回 resized を呼ぶ)
    resized();
}

void SessionScreen::applySourceGain()
{
    // ミュートしても、スライダーの値 (session.mixSource) は変えない。解除すると元の音量に戻る
    const auto gain = session.muteSource ? 0.0 : session.mixSource;
    engine.setSourceGain ((float) gain);

    if (isYouTube())   // YouTube の音はアプリのミキサーを通らないので、プレイヤーの音量で合わせる
        youtube.setVolume (gain);

    sourceGainSlider.setAlpha (session.muteSource ? 0.5f : 1.0f);
}

// 動作ログに、メトロノームの今の状態を書く (鳴らないときに、どこで止まっているかを見分けるため)
void SessionScreen::logMetronomeState (const juce::String& event)
{
    AppLog::write ("メトロノーム: "_jp + event
                   + " / 曲に合わせる="_jp + (metronomeOn ? "オン"_jp : "オフ"_jp)
                   + " (エンジン="_jp + (engine.isMetronomeEnabled() ? "オン"_jp : "オフ"_jp) + ")"
                   + " 単体="_jp + (engine.isMetronomeSolo() ? "オン"_jp : "オフ"_jp)
                   + " モード="_jp + (isBarMode() ? "タブ譜"_jp : "動画"_jp)
                   + " 位置="_jp + juce::String (getPosition(), 2)
                   + " 拍の起点="_jp + juce::String (engine.getSyncOffsetSeconds(), 3)
                   + " (開始位置="_jp + juce::String (session.metronomeStartMs) + "ms)"
                   + " BPM=" + juce::String (engine.getBpm(), 1)
                   + " 音量="_jp + juce::String (session.mixMetronome, 2)
                   + " クリック="_jp + juce::String (engine.getClickCount()) + "回"_jp);
}

void SessionScreen::toggleMetronome()
{
    metronomeOn = ! metronomeOn;
    engine.setMetronomeEnabled (metronomeOn);
    metronomeButton.setToggleState (metronomeOn, juce::dontSendNotification);
    logMetronomeState (metronomeOn ? "曲に合わせるをオン"_jp : "曲に合わせるをオフ"_jp);

    // 基本は、再生中に曲の拍に合わせて鳴る。止まっているときは「単体」で鳴らせる
    if (metronomeOn && ! isTransportPlaying())
        setStatus ("メトロノーム: 再生すると曲に合わせて鳴ります。「単体」でメトロノームだけ鳴らせます"_jp);
}

SetlistCarryOver SessionScreen::getSetlistCarryOver() const
{
    return { metronomeOn, sidePanelVisible };
}

void SessionScreen::applySetlistCarryOver (const SetlistCarryOver& carry)
{
    // メトロノームの「曲に合わせる」: 前の曲と同じにする (案内の文は出さない)
    if (metronomeOn != carry.metronomeOn)
    {
        metronomeOn = carry.metronomeOn;
        engine.setMetronomeEnabled (metronomeOn);
        metronomeButton.setToggleState (metronomeOn, juce::dontSendNotification);
        logMetronomeState ("セットリストの前の曲から引き継ぎ"_jp);
    }

    // 右のパネル: 前の曲で隠していたら、隠したまま開く
    if (sidePanelVisible != carry.sidePanelVisible)
        toggleSidePanel();
}

void SessionScreen::toggleMetronomeSolo()
{
    // 「曲に合わせる」とは独立 (作者の指示)。単体で鳴らしても「曲に合わせる」はオンにしない
    const auto solo = ! engine.isMetronomeSolo();

    engine.setMetronomeSolo (solo);
    metronomeSoloButton.setToggleState (solo, juce::dontSendNotification);
    logMetronomeState (solo ? "単体をオン"_jp : "単体をオフ"_jp);
    setStatus (solo ? "メトロノームだけを鳴らしています。再生を始めると止まります"_jp : juce::String());
}

// 今の音色の種類 (セッションの音色から。チューナーを閉じたときに戻すのに使う)
ToneType SessionScreen::currentToneType() const
{
    if (session.tonePresetId == namTonePresetId)    return ToneType::nam;
    if (session.tonePresetId == pluginTonePresetId) return ToneType::plugin;
    return getTonePresets()[(size_t) findTonePresetIndex (session.tonePresetId)].type;
}

void SessionScreen::toggleTuner()
{
    if (tunerPanel != nullptr)
    {
        tunerPanel = nullptr;
        engine.setTone (currentToneType());   // チューナーの前の音色に戻す (作者の指示)
        showOverlay (nullptr);
        tunerButton.setToggleState (false, juce::dontSendNotification);
        resized();   // 隠していた動画とタブ譜を戻す
        if (onTunerOpenChanged != nullptr)
            onTunerOpenChanged (false);
        return;
    }

    if (tonePanel != nullptr)
        toggleTonePanel();   // 重ねるパネルは1つだけ

    tunerPanel = std::make_unique<TunerPanel> (engine);
    engine.setTone (ToneType::clean);   // チューナーの間はクリーンの音にする (作者の指示: 歪みで音程が分かりにくくならないように)。セッションの音色は変えない
    tunerPanel->onClose = [this]
    {
        // 自分のボタンの onClick の中で破棄しないよう、後で閉じる
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
        {
            if (safe != nullptr && safe->tunerPanel != nullptr)
                safe->toggleTuner();
        });
    };
    showOverlay (tunerPanel.get());
    tunerButton.setToggleState (true, juce::dontSendNotification);
    resized();
    grabKeyboardFocus();   // Esc で閉じられるように (タブ譜のページがキーを持っていることがある)
    if (onTunerOpenChanged != nullptr)
        onTunerOpenChanged (true);
}

// 後ろの画面を少し暗くして、目が重ねたパネルに行くようにする。panel が nullptr なら幕を外す
void SessionScreen::showOverlay (juce::Component* panel)
{
    dimOverlay.setBounds (getLocalBounds());
    dimOverlay.setVisible (panel != nullptr);

    if (panel != nullptr)
    {
        dimOverlay.toFront (false);
        addAndMakeVisible (*panel);
        panel->toFront (false);
    }
}

//==============================================================================
// 音色
void SessionScreen::selectTone (int index, bool fromUser)
{
    if (fromUser)
        toneBeforeAuto.reset();   // 自分で音色を選んだ: これを保存する

    index = juce::jlimit (0, (int) toneButtons.size() - 1, index);
    toneButtons[(size_t) index].setToggleState (true, juce::dontSendNotification);

    if (index == pluginToneIndex)
    {
        session.tonePresetId = pluginTonePresetId;
        engine.setTone (ToneType::plugin);

        // まだ読み込んでいなければ読み込む (見つからなければ、カードにダウンロードの案内が出る)
        if (fromUser && engine.getPluginTone() == nullptr && ! engine.isPluginToneLoading())
            loadPluginTone();

        // 前のセッションから残っているプラグインを、そのまま使い始めたとき: このセッションのものとして記録する
        if (fromUser && pluginBaselineState.isEmpty())
            if (auto* tone = engine.getPluginTone())
            {
                session.pluginPath = tone->getFile().getFullPathName();
                pluginBaselineState = tone->getParameterFingerprint();
            }

        // 音色とミキサーの間に出たカードの全体が見えるところまで、スクロールする (resized の最後で行う)。
        // プラグインのウィンドウは開かない (作者の指示: 音色を切り替えるだけにする)。
        // ウィンドウは、カードの「ウィンドウを開く」ボタンで開く
        if (fromUser)
            pluginScrollPending = true;

        // フリー演奏: VST の画面を左の大きな枠に出す (作者の画像 2026-12-27)
        if (fromUser && isFreePlay())
            openFreePluginView();

        // 選んだ VST を、プリセット 1 にする (作者の指示)。まだ読み込み中なら、読み込めたときに
        if (fromUser)
        {
            if (engine.getPluginTone() != nullptr && ! engine.isPluginToneLoading())
                adoptVstAsPreset1();
            else
                adoptAsPreset1Pending = true;
        }

        resized();
    }
    else if (index == namToneIndex)
    {
        session.tonePresetId = namTonePresetId;
        engine.setTone (ToneType::nam);

        // 押しても音色の設定は開かない (作者の指示: 切り替えるだけ)。モデルが無ければ、歯車から選べることを伝える
        if (fromUser && session.namModelPath.isEmpty() && session.irPath.isEmpty())
            setStatus ("NAM のモデルと IR は、音色の歯車から選べます"_jp);
    }
    else
    {
        const auto& preset = getTonePresets()[(size_t) index];
        session.tonePresetId = preset.id;
        engine.setTone (preset.type);
    }

    updateToneSummary();

    // TONE3000 のカードを出す・しまう
    if (pluginCard.isVisible() != isPluginToneSelected())
        resized();
}

//==============================================================================
// TONE3000 (VST3 プラグイン)
bool SessionScreen::isPluginToneSelected() const noexcept
{
    return session.tonePresetId == pluginTonePresetId;
}

void SessionScreen::loadPluginTone()
{
    // ネットワークの場所のプラグインは読み込まない。あるかも見に行かない (見に行くだけで、ログインの情報が送られるため。SessionRisk.h)
    if (SessionRisk::isNetworkPath (session.pluginPath))
    {
        pluginCard.setState (PluginToneCard::State::error,
                             "ネットワークの場所にあるプラグインは、安全のため読み込みません: "_jp + session.pluginPath
                                 + "\n「VST3 を選ぶ…」で、このパソコンに入れた .vst3 を選んでください。"_jp);
        return;
    }

    // セッションで選んであるファイル。なければ、標準の置き場所から TONE3000 を探す
    auto file = session.pluginPath.isNotEmpty() ? juce::File (session.pluginPath) : PluginLocator::findTone3000();

    if (! file.exists())
    {
        pluginCard.setState (PluginToneCard::State::notFound,
                             session.pluginPath.isNotEmpty()
                                 ? "プラグインが見つかりません: "_jp + session.pluginPath
                                       + "\n移動・削除していないか確かめるか、「VST3 を選ぶ…」で選び直してください。"_jp
                                 : juce::String());
        return;
    }

    // 保存した状態 (選んだ音色・つまみ)。別のプラグインに切り替えたときは使わない
    juce::MemoryBlock state;
    if (session.pluginState.isNotEmpty() && file.getFullPathName() == session.pluginPath)
        state.fromBase64Encoding (session.pluginState);

    pluginCard.setState (PluginToneCard::State::loading);

    engine.loadPluginToneAsync (file, state, [safe = juce::Component::SafePointer (this), file] (bool succeeded, const juce::String& error)
    {
        if (safe == nullptr)
            return;

        if (! succeeded)
        {
            safe->adoptAsPreset1Pending = false;
            safe->pluginCard.setState (PluginToneCard::State::error, error);
            return;
        }

        safe->session.pluginPath = file.getFullPathName();

        // 読み込んだ直後の状態を「保存されている状態」とする (つまみを動かしたら、未保存の変更になる)
        if (auto* tone = safe->engine.getPluginTone())
            safe->pluginBaselineState = tone->getParameterFingerprint();
        safe->pluginStateChanged = false;

        if (safe->adoptAsPreset1Pending)
            safe->adoptVstAsPreset1();
    });
}

// 選んだ VST を、プリセット 1 にして選ぶ (作者の指示: 選んだ VST がそのままプリセット 1 になり、1 が選ばれる)。
// プリセット 1 にほかの音色 (クリーン・NAM など) が入っているとき、プリセット 2・3 の VST を鳴らしているときは変えない
void SessionScreen::adoptVstAsPreset1()
{
    adoptAsPreset1Pending = false;
    if (! isPluginToneSelected() || engine.getPluginTone() == nullptr)
        return;

    const auto current = currentPartPresetValue();
    const auto& first = session.toneSlots[0];
    const bool firstIsThisSlot = first.tonePresetId == pluginTonePresetId && pluginSlotForPreset (1) == engine.getActivePluginSlot();
    if ((current != 0 && current != 1) || ! (first.isEmpty() || firstIsThisSlot))
        return;

    savePreset (1);   // 今の VST とその設定を入れる (鳴らしているスロットが、プリセット 1 のものになる)
    currentPartPreset() = 1;
    updatePresetButtons();
    setStatus ("選んだ VST ("_jp + engine.getPluginTone()->getFile().getFileNameWithoutExtension()
               + ") をプリセット 1 にしました"_jp);
}

void SessionScreen::choosePluginFile()
{
    const auto folders = PluginLocator::getVst3Folders();
    fileChooser = std::make_unique<juce::FileChooser> ("VST3 プラグインを選ぶ"_jp, folders.getFirst(), "*.vst3");

    // .vst3 はフォルダのこともあるので、フォルダも選べるようにする
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectDirectories,
                              [safe = juce::Component::SafePointer (this)] (const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (safe == nullptr || file == juce::File())
            return;

        safe->session.pluginPath = file.getFullPathName();
        safe->session.pluginState = {};   // 別のプラグインなので、前の状態は使わない
        safe->pluginSlotOwner[(size_t) safe->engine.getActivePluginSlot()] = 0;   // プリセットの VST ではなくなる
        safe->adoptAsPreset1Pending = true;   // 読み込めたら、プリセット 1 にする (作者の指示)
        safe->toneBeforeAuto.reset();          // 自分で選んだ: これを保存する
        safe->loadPluginTone();
    });
}

void SessionScreen::capturePluginState()
{
    // TONE3000 を使っていないセッションには書かない (前のセッションのプラグインがエンジンに残っていることがあるため)
    if (! isPluginToneSelected() && session.pluginPath.isEmpty())
        return;

    if (auto* tone = engine.getPluginTone())
    {
        const auto state = tone->getState().toBase64Encoding();
        session.pluginPath = tone->getFile().getFullPathName();
        session.pluginState = state;
        pluginBaselineState = tone->getParameterFingerprint();
        pluginStateChanged = false;
    }

    // VST のプリセット: 読み込んであるものは、今の設定 (つまみを動かした分も) をプリセットに残す
    for (int slot = 0; slot < AudioEngine::numPluginSlots; ++slot)
    {
        const auto owner = pluginSlotOwner[(size_t) slot];
        auto* tone = engine.getPluginTone (slot);
        if (owner <= 0 || tone == nullptr)
            continue;
        auto& s = session.toneSlots[(size_t) owner - 1];
        if (s.tonePresetId == pluginTonePresetId && juce::File (s.pluginPath) == tone->getFile())
            s.pluginState = tone->getState().toBase64Encoding();
    }
}

void SessionScreen::updatePluginEditorVisibility()
{
    // 左の大きな枠に出したプラグインの画面は Windows の別の窓として描かれ、ほかの部品の上に出る。
    // チューナー・音色の設定・暗くする幕を重ねているとき、読み込み中は隠す (WebView と同じ)
    const bool allowed = pluginCard.isMainOpen() && tunerPanel == nullptr && tonePanel == nullptr
                      && ! dimOverlay.isVisible() && ! loading && AppOverlay::getNumOpen() == 0;
    auto& mainView = pluginCard.getMainView();
    if (mainView.isVisible() != allowed)
        mainView.setVisible (allowed);
}

void SessionScreen::loadNamTone()
{
    const auto toFile = [] (const juce::String& path) { return path.isEmpty() ? juce::File() : juce::File (path); };
    const auto amp = toFile (session.namModelPath);
    const auto cabinet = toFile (session.irPath);

    for (const auto& file : { amp, cabinet })
        if (file != juce::File() && ! file.existsAsFile())
            setStatus ("音色のファイルが見つかりません: "_jp + file.getFullPathName());

    engine.loadNamToneAsync (amp.existsAsFile() ? amp : juce::File(),
                             cabinet.existsAsFile() ? cabinet : juce::File(),
                             [safe = juce::Component::SafePointer (this)] (bool succeeded, const juce::String& error)
    {
        if (safe == nullptr)
            return;

        if (! succeeded)
            safe->setStatus (error);

        safe->updateToneSummary();
    });

    updateToneSummary();
}

// 「歪み」の音色: 同梱の NAM のモデルと IR を読み込む (作者の指示)。
// 「NAM」のボタンの音色とは別に持つので、セッションには保存しない。一度読み込めば、ほかの曲でもそのまま使う
void SessionScreen::loadDriveTone()
{
    const auto files = BuiltInTones::getDriveTone();
    if (! files.amp.existsAsFile())
    {
        AppLog::write ("歪みの音色のファイルを書き出せませんでした"_jp);
        return;
    }

    engine.loadDriveToneAsync (files.amp, files.cabinet,
                               [safe = juce::Component::SafePointer (this)] (bool succeeded, const juce::String& error)
    {
        if (safe != nullptr && ! succeeded)
            safe->setStatus ("歪みの音色を読み込めませんでした: "_jp + error);
    });
}

void SessionScreen::updateToneSummary()
{
    const auto name = [] (const juce::String& path)
    {
        return path.isEmpty() ? "なし"_jp : juce::File (path).getFileNameWithoutExtension();
    };

    const auto text = "NAM: "_jp + name (session.namModelPath) + "  /  IR: " + name (session.irPath);
    toneSummaryLabel.setText (text, juce::dontSendNotification);
    toneSummaryLabel.setTooltip (text);

    // NAM を選んでいるときだけ、はっきり表示する
    toneSummaryLabel.setAlpha (session.tonePresetId == namTonePresetId ? 1.0f : 0.5f);

    if (isFreePlay())
        repaint (freeMainArea);   // 左の大きな枠の音色の名前
}

void SessionScreen::toggleTonePanel()
{
    if (tonePanel != nullptr)
    {
        tonePanel = nullptr;
        showOverlay (nullptr);
        toneDetailButton.setToggleState (false, juce::dontSendNotification);
        resized();
        grabKeyboardFocus();
        return;
    }

    if (tunerPanel != nullptr)
        toggleTuner();   // 重ねるパネルは1つだけ

    tonePanel = std::make_unique<ToneDetailPanel> (engine, session);
    tonePanel->onToneFilesChanged = [this]
    {
        // モデルや IR を選んだら、NAM の音色に切り替えて読み込む
        selectTone (namToneIndex, false);
        loadNamTone();
    };
    tonePanel->onOpenAudioSettings = [this] { if (onOpenSettings != nullptr) onOpenSettings(); };
    tonePanel->onClose = [this]
    {
        // 自分のボタンの onClick の中で破棄しないよう、後で閉じる
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
        {
            if (safe != nullptr && safe->tonePanel != nullptr)
                safe->toggleTonePanel();
        });
    };

    showOverlay (tonePanel.get());
    toneDetailButton.setToggleState (true, juce::dontSendNotification);
    resized();
}

//==============================================================================
namespace
{
    // その場所のいちばん上の窓が、この画面の窓か (メニュー・ポップアップが重なっていない)
    bool isTopWindowAt (juce::Component& self, juce::Point<float> screen)
    {
        auto* under = juce::Desktop::getInstance().findComponentAt (screen.roundToInt());
        return under != nullptr && under->getTopLevelComponent() == self.getTopLevelComponent();
    }
}

void SessionScreen::updateCursorHiding()
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto mouse = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition();
    if (mouse != lastMousePosition)
    {
        lastMousePosition = mouse;
        lastMouseMoveMs = now;
    }

    // 大きな枠 (タブ譜・入れ替えた動画・ローカル音源の時刻) の上にあり、3 秒動いていない。
    // メニュー・ポップアップを出しているとき、マウスのボタンを押しているときは隠さない
    const auto overMain = isShowing() && scoreView.isShowing()
                       && scoreView.getScreenBounds().toFloat().contains (mouse)
                       && juce::ModalComponentManager::getInstance()->getNumModalComponents() == 0
                       && isTopWindowAt (*this, mouse)
                       && ! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown();
    const bool hide = overMain && now - lastMouseMoveMs >= 3000.0;

    // 隠している間は、Windows にもカーソル無しを頼み続ける (ページ (WebView) の上では CSS だけでは消えない。
    // ページが何かのはずみでカーソルを戻しても、すぐ消す)。マウスを動かすと、上の lastMouseMoveMs で hide が false になる
    if (hide)
        MouseState::hideCursorUntilMoved();

    if (hide == mainCursorHidden)
        return;

    mainCursorHidden = hide;
    scoreView.setMouseCursor (hide ? juce::MouseCursor::NoCursor : juce::MouseCursor::NormalCursor);
    scoreViewer.setCursorHidden (hide);
    youtube.setCursorHidden (hide);
    juce::Desktop::getInstance().getMainMouseSource().forceMouseCursorUpdate();
}

void SessionScreen::updateBottomCollapseFade (double nowMs)
{
    // 帯が出ていて、マウスが帯の上 (または ▶ を押している途中) なら出す。約 0.15 秒で出し入れする。
    // 経過時間ベース (144 Hz でも速くならない。フレーム数で動かすと速くなりすぎる)
    const bool show = (! bottomBarCollapsed && bottomBarArea.contains (getMouseXYRelative()))
                      || bottomCollapseButton.isDown();

    if (show != bottomFadePreviousShow)
    {
        bottomFadePreviousShow = show;
        bottomFadeStartMs = nowMs;
    }

    constexpr double fadeDurationMs = 150.0;
    const float t = (float) juce::jlimit (0.0, 1.0, (nowMs - bottomFadeStartMs) / fadeDurationMs);
    const float alpha = show ? t : 1.0f - t;
    bottomCollapseButton.setAlpha (alpha);
}

void SessionScreen::timerCallback()
{
    updateCursorHiding();
    // updateBottomCollapseFade は frameVBlank に移動 (144 Hz でもなめらか)
    if (loading)
        updateLoading();
    updateScoreOnly (juce::Time::getMillisecondCounterHiRes());
    clearOldStatus (juce::Time::getMillisecondCounterHiRes());
    const auto position = getPosition();
    const auto length = getLength();
    const auto playing = isTransportPlaying();

    countdown.update (juce::Time::getMillisecondCounterHiRes());
    updatePlayButton();
    updateCountdownDisplay();

    // 再生を始めたら「単体」は止める (曲に合わせて鳴らすかは「曲に合わせる」で決める)
    if (playing && ! wasPlaying && engine.isMetronomeSolo())
        toggleMetronomeSolo();

    // 再生の開始・停止を、メトロノームの状態と一緒に記録する (停止のときのクリックの回数で、鳴っていたかが分かる)
    if (playing != wasPlaying)
        logMetronomeState (playing ? "再生を開始"_jp : "再生を停止"_jp);

    // 終了位置に来たら止める (ループ中は止めない)。止めたあと、checkSongEnd が曲の終わりとして扱う
    if (playing && session.sourceEndMs > 0 && ! session.loopEnabled && ! isScoreOnly() && position >= session.sourceEndMs / 1000.0)
        pauseTransport();

    checkSongEnd (playing, position, length);
    wasPlaying = playing;

    if (openContext.isSetlist())
    {
        const auto& info = setlistBar.getInfo();
        const auto rangeStart = getPlayStart(), rangeEnd = getPlayEnd (length);
        const auto fraction = rangeEnd > rangeStart ? (position - rangeStart) / (rangeEnd - rangeStart) : 0.0;
        // 最後の曲になったら 100% にする (作者の指示)
        if (info.count > 0)
            setlistBar.setProgress (info.position >= info.count ? 1.0
                                                                : (info.position - 1 + juce::jlimit (0.0, 1.0, fraction)) / info.count);
        setlistBar.setNotice (session.loopEnabled ? "ループ中のため自動で次に進みません"_jp : juce::String());
    }

    updateMetronomeStart();
    updateScoreStartButton();
    updateSourceRangeButtons();
    applyToneChanges (position, playing);

    // 小節・拍 (一定テンポ + ずらし。設計書 3.1)。動画モードでメトロノームの開始位置があれば、そこが 1小節目
    updateEngineTempoMap();
    syncBpmSlider (position);
    const auto beats = isBarMode() ? secondsToBeats (position - getMetronomeOffsetSeconds())   // テンポの変化に合わせる
                     : usesBpmChanges() ? bpmTempoMap.beatsAt (position - getMetronomeOffsetSeconds(), session.bpm)   // 再生バーの BPM の変化
                                        : (position - getMetronomeOffsetSeconds()) * session.bpm / 60.0;
    const auto beatsPerBar = usesScoreBars() ? 4 : juce::jmax (1, session.meterNumerator);   // 手で決めた拍子 (.gp が無いとき)
    const auto bar = beats >= 0.0 ? (int) std::floor (beats / beatsPerBar) + 1 : 0;
    const auto beat = beats >= 0.0 ? (int) std::floor (beats) % beatsPerBar + 1 : 0;
    positionLabel.setText ("小節 "_jp + juce::String (bar) + "   拍 "_jp + juce::String (beat), juce::dontSendNotification);
    scoreView.setBarAndBeat (bar, beat);
    scoreView.setTimeText (formatTime (position) + " / " + formatTime (length));   // ローカル音源を入れ替えたときに出す
    updateMetronomeDots (beats);

    // タブ譜は「拍の位置」+「タブ譜だけ」。針はページの中で、速度と経過時間からなめらかに進める
    const auto rate = isYouTube() ? youtube.getState().rate : practiceRate();
    scoreViewer.setPosition (position, session.bpm, getScoreOffsetSeconds(), rate, playing);

    // YouTube: カウントダウン中に、音を消して一瞬だけ再生し、読み込みを済ませておく (作者の指示)。
    // 動画は再生を始めるまで読み込まれないので、カウントダウンのあとに読み込みの待ちが出るのを防ぐ
    if (isYouTube() && sourceReady && countdown.isCountingDown() && ! videoWarmedUp)
    {
        videoWarmedUp = true;
        youtube.warmUp();
    }

    // timeline.setState / setRange は frameVBlank に移動 (毎フレーム更新でなめらかな針の動き)

    // プラグインのつまみを動かしたか (1秒ごと。状態を取り出すのは軽くないため)
    if (--pluginStateCheckCountdown <= 0)
    {
        pluginStateCheckCountdown = 30;
        if (auto* tone = engine.getPluginTone(); tone != nullptr && pluginBaselineState.isNotEmpty())
            pluginStateChanged = tone->getParameterFingerprint() != pluginBaselineState;
    }

    recordPracticeIfLongEnough();

    // フリー演奏: 変えた設定を 1 秒ごとに保存する (保存のボタンは無い)。使わない部品が出てきたら隠す
    if (isFreePlay())
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        if (now - freeSaveCheckedAtMs >= 1000.0)
        {
            freeSaveCheckedAtMs = now;
            saveFreePlayIfChanged (true);
            hidePracticeOnlyComponents();
        }
    }

    // 未保存の変更があると、右上に印。isDirty はセッションを毎回 JSON の文字にして比べるので、
    // 30 Hz ごとでなく 4 回に 1 回 (約 0.13 秒ごと) にする。保存したときはすぐ見直す (markSaved)
    if (--dirtyCheckCountdown <= 0)
    {
        dirtyCheckCountdown = 4;
        const auto dirty = isDirty();
        if (dirty != shownDirty)
        {
            shownDirty = dirty;
            saveButton.setMarked (dirty);
            saveButton.setTooltip (dirty ? "保存 (Ctrl+S)。保存していない変更があります"_jp : "保存 (Ctrl+S)"_jp);
        }
    }

    // キー操作 (Space・←→) を受け取れるようにしておく。
    // ダイアログを閉じたあとなどで、アプリのウィンドウにはフォーカスがあるのに、どの部品も持っていないときに取り戻す。
    // (WebView や入力欄がキーを持っているときは、ウィンドウ自体のフォーカスではないので、取り上げない)
    if (juce::Component::getCurrentlyFocusedComponent() == nullptr && isShowing())
        if (auto* peer = getPeer(); peer != nullptr && peer->isFocused())
            grabKeyboardFocus();
}

void SessionScreen::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (source == NetworkMonitor::getInstance())
    {
        // つながった: 待っていた YouTube を読み込む (練習画面は開き直さない。作者の指示 2026-12-26)
        if (NetworkMonitor::isOnline() && youtubeWaitingForNetwork && isYouTube())
        {
            youtube.retryApi();   // 起動したときにつながっていなければ、API から読み込み直す
            setUpYouTube();
        }
        return;
    }
    applyAppSettings();
}

// 設定画面の値 (戻る・進むの秒数、ホイール1目盛りの量) を反映する
void SessionScreen::applyAppSettings()
{
    updateSkipButtons();
    engine.setGuitarMasterGain ((float) settings.getGuitarMasterPercent() / 100.0f);   // ギターの総音量 (設定画面)

    const auto& steps = settings.getWheelSteps();
    speedSlider.wheelStep = steps.speedPercent;
    bpmSlider.wheelStep = 1.0;   // BPM はいつも 1 ずつ (作者の指示。設定では変えられない)
    for (auto* slider : { &sourceGainSlider, &guitarGainSlider, &metronomeGainSlider })
        slider->wheelStep = steps.volumePercent / 100.0;

    offsetControl.setStep (steps.offsetMs);
    scoreOffsetControl.setStep (steps.offsetMs);

    // たたむボタンは「▶」(作者の指示 2026-12-25。下の帯をたたむ ▶ と同じ形)。出すボタンは「◀」(作者の指示 2026-12-25。前は「<」)
    sidePanelButton.setButtonText (sidePanelVisible ? juce::String ("▶"_jp) : juce::String ("◀"_jp));
}

void SessionScreen::lookAndFeelChanged()
{
    // テーマが変わったら、補助の文字の色を取り直し、タブ譜の色も合わせる
    for (auto* label : { &statusLabel, &sourceInfoLabel, &artistDashLabel, &artistLabel })
        label->setColour (juce::Label::textColourId, findColour (ThemeColourIds::textMuted));
    // 「ここから流す」のピン: ダークで白いと目立つので、補助の文字の色 (グレー)。位置を決めているとき (オン) はアクセント
    scoreStartButton.setColour (juce::TextButton::textColourOffId, findColour (ThemeColourIds::textMuted));

    scoreViewer.setColours (theme.getPalette());
    applyVideoBackground();
    if (isShowing())
        placeWebViews();   // 動画の角の外の色 (カードの色) も、新しいテーマに合わせる
    repaint();
}

// YouTube の動画のまわり (16:9 の枠の外) の色: どのテーマでも真っ黒 (作者の指示 2026-12-20。前はライトだけ薄いグレー)。
// 案内の文字 (読み込めないときなど) は、黒の上で読める明るいグレー
void SessionScreen::applyVideoBackground()
{
    youtube.setBackground (juce::Colours::black, juce::Colour (0xff9a9fa6));   // design-ok: 動画のまわりはどのテーマでも黒 (作者の指示)。文字は黒の上で読めるグレー
}

void SessionScreen::toggleSidePanel()
{
    sidePanelVisible = ! sidePanelVisible;
    settings.setSidePanelVisible (sidePanelVisible);
    sidePanelButton.setButtonText (sidePanelVisible ? juce::String ("▶"_jp) : juce::String ("◀"_jp));
    resized();
}

//==============================================================================
void SessionScreen::releasePluginCreation()
{
    if (std::exchange (pluginCreationReleased, true))
        return;

    TimingLog::mark ("VST: 練習画面が出るまで待った"_jp, loadingStartedMs);
    engine.holdPluginCreation (false);
}

void SessionScreen::paint (juce::Graphics& g)
{
    g.fillAll (findColour (juce::ResizableWindow::backgroundColourId));
    if (isFreePlay())
        paintFreeMain (g);

    // 「読み込み中…」を消した練習画面を描いた: 次のメッセージで VST を作り始める
    // (描いている途中で作り始めると、作り終えるまで画面に出ないため、描き終えてから)
    if (std::exchange (releasePluginsAfterPaint, false))
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
        {
            if (safe != nullptr)
                safe->releasePluginCreation();
        });

    // 右のパネルの区切りごとに面を描く (影は使わない)
    for (const auto& card : sideCards)
    {
        g.setColour (findColour (ThemeColourIds::panel));
        g.fillRoundedRectangle (card.toFloat(), (float) DesignTokens::Radius::md);
        g.setColour (findColour (ThemeColourIds::cardBorder));   // ふだんは透明 (枠なし。面の色の違いで区切る。2026-12-27)
        g.drawRoundedRectangle (card.toFloat().reduced (0.5f), (float) DesignTokens::Radius::md, 1.0f);
    }

    // 再生バーの面 (タブ譜の下の帯)
    g.setColour (findColour (ThemeColourIds::panel));
    g.fillRoundedRectangle (timelinePanel.toFloat(), (float) DesignTokens::Radius::md);
    g.setColour (findColour (ThemeColourIds::cardBorder));
    g.drawRoundedRectangle (timelinePanel.toFloat().reduced (0.5f), (float) DesignTokens::Radius::md, 1.0f);

    // 下の再生操作の帯と、グループの区切り線
    const auto bottom = bottomBarArea.toFloat();
    g.setColour (findColour (ThemeColourIds::panel));
    g.fillRoundedRectangle (bottom, 10.0f);
    g.setColour (findColour (ThemeColourIds::cardBorder));
    g.drawRoundedRectangle (bottom.reduced (0.5f), (float) DesignTokens::Radius::md, 1.0f);

    g.setColour (findColour (ThemeColourIds::border));
    for (const auto& line : bottomDividers)   // グループの区切り (縦) と、2段のときの段の間 (横)
        g.fillRect (line);
}

void SessionScreen::placeWebViews()
{
    // WebView (動画・タブ譜) は、ほかの部品より手前に描かれる。
    // チューナーを開いている間と、右のパネルを隠しているとき (動画) は隠す
    // 入れ替え中は、動画を左の大きな枠に、タブ譜を右のパネルの枠に重ねる
    // アプリの中に重ねた画面 (確認・入力・設定。AppOverlay) が開いている間も隠す (重ねた画面が、この窓の後ろに隠れないように)
    const bool canShow = tunerPanel == nullptr && tonePanel == nullptr && ! loading && AppOverlay::getNumOpen() == 0
                      && getParentComponent() != nullptr && ! getBounds().isEmpty();
    const bool swapped = isSwapped();
    auto& videoTarget = swapped ? static_cast<juce::Component&> (scoreView) : static_cast<juce::Component&> (videoView);
    auto& scoreTarget = swapped ? static_cast<juce::Component&> (videoView) : static_cast<juce::Component&> (scoreView);
    // 音源のカードをたたんでいるときは、そこに重ねるもの (ふだんは動画、入れ替え中はタブ譜) を出さない
    // たたむ・広げる動きの間も出さない (ページを毎回動かすと、ガタついて見えるため)。着いたら出す
    const bool cardOpen = ! videoCardCollapsed && ! videoFold.isAnimating();
    // 左の大きな枠にプラグインの画面を出しているときは、そこに重ねるもの (ふだんはタブ譜、入れ替え中は動画) を出さない
    const bool mainFree = ! pluginCard.isMainOpen();
    const bool videoTargetVisible = swapped ? mainFree : (sidePanelVisible && cardOpen);
    const bool scoreTargetVisible = ! swapped ? mainFree : (sidePanelVisible && cardOpen);

    if (isYouTube() && canShow && videoTargetVisible)
        youtube.placeOver (videoTarget, videoFillsWidth());   // 右のパネルを隠しているときは、ウィンドウの左右いっぱい
    else if (isYouTube() && getParentComponent() != nullptr)
        youtube.park();   // 隠しても再生できるよう、ウィンドウの外に置く (hide だと、一度も見えていないと再生しない)
    else
        youtube.hide();
    youtube.setPanelButtonShown (videoFillsWidth());
    // 右のパネルの音源のカードに出すときは、角をほかの枠と同じに丸くする (PlaceholderView と同じ 8px・同じ色の線)
    if (swapped)
        youtube.setCorners (0.0f, {}, {});
    else
        youtube.setCorners (8.0f, findColour (ThemeColourIds::panel), findColour (ThemeColourIds::border));

    if (session.scorePath().isNotEmpty() && currentScoreFile().existsAsFile() && canShow && scoreTargetVisible)
        scoreViewer.placeOver (scoreTarget);
    else
        scoreViewer.hide();

    // プラグインの画面も、WebView と同じく別の窓なので、同じときに隠す
    updatePluginEditorVisibility();
}

std::vector<juce::Component*> SessionScreen::bottomBarComponents()
{
    return { &speedHeading, &loopHeading, &metronomeHeading, &playHeading, &speedSlider,
             &loopStartButton, &loopEndButton, &loopButton, &metronomeButton, &metronomeSoloButton, &metronomeDots,
             &toStartButton, &rewindButton, &playButton, &forwardButton, &toEndButton, &bottomCollapseButton };
}

// 帯の中のものを、開き具合の分だけ右へずらす (画面の外へ出たものは見えない)。ずらす前の場所は resized で覚えたもの
void SessionScreen::applyBottomBarShift()
{
    // たたみ終わっても、部品は画面の外 (右) へずらしたままにする (隠すのではなく、外に置いて見えなくする)
    const auto shift = juce::roundToInt ((1.0 - bottomFold.getValue()) * (bottomBarRestArea.getRight() + 24 - bottomBarRestArea.getX()));
    const auto components = bottomBarComponents();
    for (size_t i = 0; i < components.size() && i < bottomBarRestBounds.size(); ++i)
        components[i]->setBounds (bottomBarRestBounds[i].translated (shift, 0));

    bottomDividers = bottomRestDividers;
    for (auto& line : bottomDividers)
        line.translate (shift, 0);
    bottomBarArea = bottomBarRestArea.translated (shift, 0);

    if (isBottomBarHidden())
    {
        bottomBarArea = {};
        bottomDividers.clear();
    }
}

void SessionScreen::resized()
{
    // フリー演奏は一覧の中 (一覧が余白を取ってある) に置くので、まわりの余白は取らない
    auto area = getLocalBounds().reduced (isFreePlay() ? 0 : 12);

    // フリー演奏には上の帯 (曲名・保存など) は無い
    if (! isFreePlay())
    {
        //==== 上部 (作者のレイアウト): 「<」、曲名 — アーティスト名、(状態)、チューナー、保存、設定 ====
        auto top = area.removeFromTop (44);
        backButton.setBounds (top.removeFromLeft (48));
        top.removeFromLeft (16);
        settingsButton.setBounds (top.removeFromRight (44));   // 正方形 (上の帯の高さ)
        top.removeFromRight (8);
        saveButton.setBounds (top.removeFromRight (44));    // 正方形のアイコン (設定と同じ。作者の指示)
        top.removeFromRight (8);
        tunerButton.setBounds (top.removeFromRight (44));
        top.removeFromRight (8);
        recordButton.setBounds (top.removeFromRight (44));   // 音叉の左に録音 (作者の指示 2027-01-02)
        top.removeFromRight (12);

        // 曲名は文字の幅だけ取り、その右にアーティスト名。残りに状態 (「保存しました」など) を右寄せで出す
        {
            const auto textWidth = [] (juce::Label& label)
            {
                // 描くときと同じ Font で測る (文字の大きさの倍率・今のテーマの書体が入る)
                juce::GlyphArrangement glyphs;
                glyphs.addLineOfText (label.getLookAndFeel().getLabelFont (label), label.getText(), 0.0f, 0.0f);
                return (int) std::ceil (glyphs.getBoundingBox (0, -1, true).getWidth()) + 12;   // ラベルの左右の余白
            };
            // 文字の形 (インク) の左右の端。ラベルの左端からの位置 (左の余白を含む)
            const auto inkRange = [] (juce::Label& label)
            {
                juce::GlyphArrangement glyphs;
                glyphs.addLineOfText (label.getLookAndFeel().getLabelFont (label), label.getText(), 0.0f, 0.0f);
                const auto box = glyphs.getBoundingBox (0, -1, false);
                const auto left = (float) label.getBorderSize().getLeft();
                return juce::Range<float> (left + box.getX(), left + box.getRight());
            };
            const auto half = top.getWidth() / 2;
            titleLabel.setBounds (top.removeFromLeft (juce::jmin (half, textWidth (titleLabel))));

            // 「—」の左右の間隔を同じにする (作者の指示): 曲名の文字の右端 → 間隔 → 「—」→ 間隔 → アーティスト名
            if (artistLabel.getText().isNotEmpty())
            {
                constexpr float gap = 10.0f;
                const auto titleRight = (float) titleLabel.getX()
                                      + juce::jmin ((float) titleLabel.getWidth(), inkRange (titleLabel).getEnd());
                const auto dash = inkRange (artistDashLabel);
                const auto dashX = juce::roundToInt (titleRight + gap - dash.getStart());
                artistDashLabel.setBounds (dashX, top.getY(), (int) std::ceil (dash.getEnd()) + 2, top.getHeight());

                const auto artistX = juce::roundToInt ((float) dashX + dash.getEnd() + gap - inkRange (artistLabel).getStart());
                top.removeFromLeft (juce::jmax (0, artistX - top.getX()));
                artistLabel.setBounds (top.removeFromLeft (juce::jmin (top.getWidth() / 2, textWidth (artistLabel))));
            }
            else
            {
                artistDashLabel.setBounds ({});
                artistLabel.setBounds ({});
            }
            top.removeFromLeft (12);
            statusLabel.setBounds (top);
        }

        area.removeFromTop (12);

    }

    // 右のパネルを隠しているとき (動画を左右いっぱいにしているときを除く): 左の大きな枠・再生バー・下の帯の左右を
    // 同じ余白 (hiddenPanelMargin) にそろえる。右の余白には「<」を置く (下の「右のパネルと境目」)。
    // 12 はウィンドウのまわりの余白 (getLocalBounds().reduced (12)) で、もう引いてある
    if (! sidePanelVisible && ! videoFillsWidth() && ! isFreePlay())
    {
        area.removeFromLeft (hiddenPanelMargin - 12);
        area.removeFromRight (hiddenPanelMargin - 12);
    }

    // 右のパネルを出しているとき: 右のパネルのスクロールバーの列 (scrollReserve) は、ウィンドウの右の余白の中に置く。
    // そのぶん左も同じだけあけ、左の大きな枠の左端・右のパネルのカードの右端・下の帯の左右を、
    // ウィンドウの端から同じ間隔にそろえる (作者の指示 2026-12-25)
    const int scrollReserve = sideScroll.getScrollBarThickness() + 2;
    if (sidePanelVisible && ! isFreePlay())
        area.reduce (scrollReserve, 0);

    // たたみ終わっていれば帯の高さは取らない。フリー演奏には下の帯は無い
    const bool barHidden = isFreePlay() || isBottomBarHidden();
    if (isFreePlay())
    {
        bottomBarArea = {};
        bottomDividers.clear();
        bottomBarRestArea = {};
        bottomRestDividers.clear();
    }
    else
    {
        //==== 下部: 「再生／速度／メトロノーム／ループ」のグループ。それぞれ上に見出し、間に区切り線 ====
        // 作者のレイアウト: 左から「速度 | ループ | メトロノーム | 再生」。
        // 1段に入らない狭いウィンドウでは2段にする (作者の指示): 上「速度 | ループ」、下「メトロノーム | 再生」。
        // 2段のときは、ボタンを低くし、どのボタンも同じ幅にする
        constexpr int gap = 6, groupGap = 28;
        constexpr int playWidth = 84 * 5 + gap * 4;   // 頭へ・戻る・再生・進む・最後へ
        constexpr int dotsWidth = 116;   // 拍子 ("4/4") とドット。拍子の数が多いときは、ドットを小さくして収める
        constexpr int metronomeWidth = 120 + 84 + dotsWidth + gap * 2;
        constexpr int loopWidth = 96 + 96 + 96 + gap * 2;
        constexpr int minSpeedWidth = 160;
        bottomTwoRows = area.getWidth() - 28 < minSpeedWidth + loopWidth + metronomeWidth + playWidth + groupGap * 3;
        constexpr int rowGap = 10;
        bottomBarHeight = bottomTwoRows ? 2 * (20 + 2 + 36) + rowGap + 16 : 84;

        // たたみ終わっていれば帯の高さは取らない (動画・タブ譜が下まで伸びる)。たたんでいる途中は、帯の場所に置いたまま右へずらす
        if (barHidden)
        {
            bottomBarArea = area.withTop (area.getBottom() - bottomBarHeight);
        }
        else
        {
            bottomBarArea = area.removeFromBottom (bottomBarHeight);
            area.removeFromBottom (12);
        }
        auto bottom = bottomBarArea.reduced (DesignTokens::Space::md, DesignTokens::Space::sm);   // カードの内側の余白 (デザイン仕様 2 章)
        bottomDividers.clear();

        const auto place = [] (juce::Rectangle<int>& row, juce::Component& c, int width)
        {
            c.setBounds (row.removeFromLeft (width));
            row.removeFromLeft (gap);
        };

        // 見出し (20px) と、その下に部品の行 (残り)。divider: 後ろにグループの間 (区切り線) を取る
        const auto group = [this] (juce::Rectangle<int>& row, SectionHeading& heading, int width, int sectionGap, bool divider)
        {
            auto g = row.removeFromLeft (width);
            heading.setBounds (g.removeFromTop (20));
            g.removeFromTop (DesignTokens::Space::xxs);

            if (divider)
            {
                bottomDividers.push_back ({ row.getX() + sectionGap / 2, row.getY() + 4, 1, row.getHeight() - 8 });
                row.removeFromLeft (sectionGap);
            }
            return g;
        };

        if (! bottomTwoRows)
        {
            const auto speedWidth = juce::jlimit (minSpeedWidth, 360, bottom.getWidth() - playWidth - metronomeWidth - loopWidth - groupGap * 3);

            // 大きな画面では、速度の幅が上限になっても余白が残る。残りを、帯の左右の端とグループの間 (3か所) に分ける。
            // 作者の指示で、端を多め (1か所あたり、間の2倍) にする: 端2か所 × 2 + 間3か所 × 1 = 7 つ分に割る
            const auto spare = juce::jmax (0, bottom.getWidth() - (speedWidth + loopWidth + metronomeWidth + playWidth + groupGap * 3));
            const auto spareUnit = spare / 7;
            const auto sectionGap = groupGap + spareUnit;
            bottom.reduce ((spare - spareUnit * 3) / 2, 0);   // 端の分 (割り切れない端数も、ここで左右に分ける)

            auto speed = group (bottom, speedHeading, speedWidth, sectionGap, true);
            speedSlider.setBounds (speed);

            auto loop = group (bottom, loopHeading, loopWidth, sectionGap, true);
            place (loop, loopStartButton, 96);
            place (loop, loopEndButton, 96);
            place (loop, loopButton, 96);

            auto metronome = group (bottom, metronomeHeading, metronomeWidth, sectionGap, true);
            place (metronome, metronomeButton, 120);
            place (metronome, metronomeSoloButton, 84);
            place (metronome, metronomeDots, dotsWidth);

            auto play = group (bottom, playHeading, playWidth, sectionGap, false);
            for (auto* b : std::initializer_list<juce::Component*> { &toStartButton, &rewindButton, &playButton, &forwardButton, &toEndButton })
                place (play, *b, 84);
        }
        else
        {
            // ボタンの幅 (どれも同じ): 下の段 (メトロノーム3つ + 再生5つ) が入る幅
            auto row1 = bottom.removeFromTop ((bottom.getHeight() - rowGap) / 2);
            bottom.removeFromTop (rowGap);
            auto row2 = bottom;
            const auto unit = juce::jlimit (60, 110, (row2.getWidth() - groupGap - gap * 6) / 8);
            const auto metronomeW = unit * 3 + gap * 2, playW = unit * 5 + gap * 4;
            const auto total = metronomeW + groupGap + playW;
            const auto inset = juce::jmax (0, (row2.getWidth() - total) / 2);   // 2つの段を、同じ幅で真ん中に
            row1 = row1.withTrimmedLeft (inset).withWidth (total);
            row2 = row2.withTrimmedLeft (inset).withWidth (total);

            // 段の間の線
            bottomDividers.push_back ({ row1.getX(), row1.getBottom() + rowGap / 2, total, 1 });

            const auto loopW = unit * 3 + gap * 2;
            auto speed = group (row1, speedHeading, total - loopW - groupGap, groupGap, true);
            speedSlider.setBounds (speed);
            auto loop = group (row1, loopHeading, loopW, groupGap, false);
            for (auto* b : std::initializer_list<juce::Component*> { &loopStartButton, &loopEndButton, &loopButton })
                place (loop, *b, unit);

            auto metronome = group (row2, metronomeHeading, metronomeW, groupGap, true);
            place (metronome, metronomeButton, unit);
            place (metronome, metronomeSoloButton, unit);
            place (metronome, metronomeDots, unit);

            auto play = group (row2, playHeading, playW, groupGap, false);
            for (auto* b : std::initializer_list<juce::Component*> { &toStartButton, &rewindButton, &playButton, &forwardButton, &toEndButton })
                place (play, *b, unit);
        }

        // 「ここから開始」は下の帯に出さない (作者の指示: 再生バーの右クリックで決める)
        metronomeStartButton.setVisible (false);

        // 帯の右上の ▶ (たたむ)。見出しの行の右端 (どのグループの見出しの文字にも重ならない)
        // 枠の無いボタンなので、押せる範囲を 40×32 に広げても見た目は同じ (▶ の場所も前と同じ)
        bottomCollapseButton.setBounds (bottomBarArea.getRight() - 1 - 40, bottomBarArea.getY() - 1, 40, 32);

        // 見出しの欄 (文字は左寄せ、欄はグループの幅いっぱい) が ▶ に重なると、見出しがクリックを取ってしまう
        // (画面の幅によって、ボタンの左側だけ押せなくなる)。重なる見出しは ▶ の手前で切る
        for (auto* heading : { &speedHeading, &loopHeading, &metronomeHeading, &playHeading })
            if (heading->getBounds().intersects (bottomCollapseButton.getBounds()))
                heading->setBounds (heading->getBounds().withRight (bottomCollapseButton.getX() - 4));

        // 右へたたむ動き: ずらす前の場所を覚えてから、開き具合の分だけ右へずらす (applyBottomBarShift)
        bottomCollapseButton.setVisible (! barHidden);
        bottomBarRestArea = bottomBarArea;
        bottomRestDividers = bottomDividers;
        bottomBarRestBounds.clear();
        for (auto* c : bottomBarComponents())
            bottomBarRestBounds.push_back (c->getBounds());
        applyBottomBarShift();

    }

    //==== 右のパネルと境目 ====
    sideCards.clear();
    auto panelWidth = juce::jmin (settings.getSidePanelWidth(), area.getWidth() / 2);

    // VST のカード (プラグインの名前とボタン) は音色の枠の中。プラグインの画面は左の大きな枠か、別のウィンドウに出す
    const bool showPlugin = isPluginToneSelected();

    // スクロールする部分 (sideScroll) の中の部品は、sideScroll ごと隠せばよい
    for (auto* c : std::initializer_list<juce::Component*> {
             &sourceHeading, &videoCollapseButton, &splitter, &videoView, &sourceInfoLabel, &sourceRemoveButton,
             &chooseFileButton, &pasteUrlButton, &sideScroll, &swapButton, &scoreChooseButton })
        c->setVisible (sidePanelVisible);

    // たたんだ下の帯を出すボタン (作者の指示): 右のパネルのいちばん下に、パネルと同じ幅の細いボタン。
    // 右のパネルを隠しているときは、パネルと一緒に隠す (作者の指示)
    // 1行目に再生のボタン (頭へ・戻る・再生・進む・最後へ)、2行目に「◀」(作者の指示 2026-12-21)。
    // どちらも左右の端を右のパネルのカードにそろえる (下の、カードを並べたあとで幅を決める)
    constexpr int expandButtonHeight = 28, collapsedTransportHeight = 36, collapsedRowGap = 6;
    const bool showExpandButton = barHidden && sidePanelVisible;
    bottomExpandButton.setVisible (showExpandButton);
    for (auto* b : collapsedTransportButtons())
        b->setVisible (showExpandButton);
    juce::Rectangle<int> collapsedTransportRow;

    if (sidePanelVisible)
    {
        auto right = area.removeFromRight (panelWidth);
        if (showExpandButton)
        {
            bottomExpandButton.setBounds (right.removeFromBottom (expandButtonHeight));
            right.removeFromBottom (collapsedRowGap);
            collapsedTransportRow = right.removeFromBottom (collapsedTransportHeight);
            right.removeFromBottom (8);
        }
        auto bar = area.removeFromRight (24);   // 「>」が読める幅 (ボタンの左右の余白を引いても文字が入る)
        sidePanelButton.setVisible (true);
        splitter.setBounds (bar);
        // 見た目は 14×64 (細く: 左の枠・右のカードにくっつかない。作者の指示 2026-12-25)。押せる範囲は境目の幅いっぱい (24) × 64
        sidePanelButton.setBounds (bar.withSizeKeepingCentre (bar.getWidth(), 64));
        sidePanelButton.getProperties().set ("visualWidth", 14);   // design-ok: 作者の指示の大きさ (境目の 24 に収まる細さ)
        sidePanelButton.getProperties().set ("fontHeight", 12.0f);   // ▶ の印は 10 の 120% (作者の指示 2026-12-27。文字ではなく印なので、文字の段の外)
        // 境目の線は、ボタンの上下 12px をあけて描く (作者の指示 2026-12-25)
        constexpr int buttonGapY = 12;
        const auto buttonY = sidePanelButton.getY() - bar.getY();
        splitter.setGap ({ buttonY - buttonGapY, buttonY + sidePanelButton.getHeight() + buttonGapY });

        // スクロールバーの列 (scrollReserve) は、出ていないときも、カードの右 (ウィンドウの右の余白の中) に取ってある
        // (作者の指示 2026-12-25)。前は、スクロールバーが出たときだけ下のカードが狭くなり、上の音源のカードと右端がずれていた。
        // 音源のカード・スクロールするカード・下の再生のボタンは、どれも right の幅

        // height は中身の高さ。カードの内側の余白 (上下 8 ずつ) を足して切り取る
        const auto card = [this, &right] (int height)
        {
            auto c = right.removeFromTop (height + 16);
            sideCards.push_back (c);
            right.removeFromTop (8);
            return c.reduced (12, 8);
        };

        // 中身の高さ (動画以外)
        constexpr int headingHeight = 24, rowHeight = 32;
        // 音色 (作者のレイアウト): 見出し、音色のボタン、区切り線、名前 (NAM のモデル。VST はカードの中)、プリセット
        constexpr int toneButtonHeight = 44, toneDividerHeight = 17, toneNameHeight = 26, presetRowHeight = 34;
        const int toneHeight = 20 + DesignTokens::Space::sm + toneButtonHeight + toneDividerHeight + (showPlugin ? 0 : toneNameHeight) + 8 + presetRowHeight;
        const int tabRows = (int) midiRowTabs.size();   // タブ譜の音 (MIDI) の行
        const int mixerHeight = headingHeight + (isFreePlay() ? 2 : 3 + tabRows) * rowHeight;   // フリー演奏はギターとメトロノームだけ
        tabRowsShown = tabRows;
        constexpr int tempoHeight = headingHeight + 3 * rowHeight + 2 * 4;   // BPM・タブ譜だけ・拍の位置
        const int sourceExtra = headingHeight + DesignTokens::Size::controlMedium + (hasSource() ? 0 : 40);   // 開始・終了位置は再生バーの右クリックで決める (作者の指示)
        constexpr int cardChrome = 16 + 8;   // カードの内側の余白と、カードの間
        constexpr int labelWidth = 100;      // 行の名前の列 (字下げを含む)。狭くして、スライダーを長くする
        constexpr int labelIndent = 16;      // 行の名前を見出しより右へ (作者の画像 2026-12-25)
        constexpr int muteWidth = 36;        // ミュートのアイコンの列

        // 音源のカード (フリー演奏には無い)
        if (! isFreePlay())
        {
            // 動画はパネルの横幅いっぱいの 16:9 (作者の指示: 縦が短すぎて小さかった)。その下のカードはスクロールするので、
            // 下に最低 160px (カード1枚ぶんほど) を残すときだけ小さくする
            constexpr int minVideoHeight = 90, minScrollHeight = 160;
            const auto videoFor16by9 = juce::roundToInt ((float) (panelWidth - 24) * 9.0f / 16.0f);
            auto videoHeight = juce::jlimit (minVideoHeight, juce::jmax (minVideoHeight, videoFor16by9),
                                             right.getHeight() - (sourceExtra + cardChrome) - minScrollHeight);

            // 音源: 見出し (右上にたたむボタン)、動画 (16:9)、その下に URL かファイル名と、外すボタン。
            // たたんでいるときは見出しだけ
            // たたむ・広げるときは、開き具合 (videoFold) の分だけの高さにして、カードを上へたたむ (作者の指示)。
            // 中身はカードの外にはみ出さないよう、カードの高さで切る (動いている間は動画・タブ譜のページを出さない: placeWebViews)
            const auto openHeight = videoHeight + sourceExtra;
            const auto fold = videoFold.getValue();
            const auto shownHeight = 20 + juce::roundToInt ((openHeight - 20) * fold);
            auto source = card (shownHeight);
            const auto sourceClip = source.expanded (12, 8);
            const auto sourceOpen = fold > 0.0;
            auto sourceHeadingRow = source.removeFromTop (20);
            // 押せる範囲は 40×28 (見た目は 32×22。visualWidth / visualHeight)。右端と高さの真ん中は前と同じ
            videoCollapseButton.setBounds (sourceHeadingRow.removeFromRight (32).withSizeKeepingCentre (40, 28));
            // 見出し (「音源」か「タブ譜」) は文字の幅だけ。そのすぐ右に、入れ替えと「タブ譜を選択」のアイコン (作者の指示)。
            // アイコンの押せる範囲は 28×28 (見出しの行より少し高い)
            const auto headingWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (sourceHeading.getFont(), sourceHeading.getText())
                                                        * AppLookAndFeel::textScale) + 6;
            sourceHeading.setBounds (sourceHeadingRow.removeFromLeft (juce::jmin (headingWidth, sourceHeadingRow.getWidth())));
            swapButton.setBounds (sourceHeadingRow.removeFromLeft (28).withSizeKeepingCentre (28, 28));
            scoreChooseButton.setVisible (isSwapped());   // + はカードがタブ譜を出しているときだけ
            scoreChooseButton.setBounds (sourceHeadingRow.removeFromLeft (28).withSizeKeepingCentre (28, 28));
            source.removeFromTop (4);
            source.setHeight (openHeight - 24);   // 中身は開いたときの並びのまま (はみ出す分は下で隠す)
            videoView.setBounds (source.removeFromTop (videoHeight));
            videoView.setVisible (sourceOpen);

            chooseFileButton.setVisible (! hasSource() && sourceOpen);
            pasteUrlButton.setVisible (! hasSource() && sourceOpen);
            sourceInfoLabel.setVisible (hasSource() && sourceOpen);
            sourceRemoveButton.setVisible (hasSource() && sourceOpen);
            sourceStartButton.setVisible (false);   // 再生バーの右クリックで決める (作者の指示)
            sourceEndButton.setVisible (false);

            if (hasSource())
            {
                auto row = source.removeFromTop (DesignTokens::Size::controlMedium).withTrimmedTop (DesignTokens::Space::xs);
                sourceRemoveButton.setBounds (row.removeFromRight (DesignTokens::Size::controlSmall));
                sourceInfoLabel.setBounds (row);
            }
            else
            {
                // 音源が無いとき: 動画の下に「ファイルを選ぶ…」「YouTube の URL を貼り付け」
                // (前は else が下の for の中の if に付いてしまい、ボタンの場所が決まっていなかった)
                source.removeFromTop (DesignTokens::Space::sm);
                auto row = source.removeFromTop (DesignTokens::Size::controlMedium);
                chooseFileButton.setBounds (row.removeFromLeft ((row.getWidth() - 8) / 2));
                row.removeFromLeft (8);
                pasteUrlButton.setBounds (row);
            }

            // たたんでいる途中: カードの外に出た部品を隠す
            for (auto* c : std::initializer_list<juce::Component*> { &videoView, &sourceInfoLabel, &sourceRemoveButton, &sourceStartButton,
                                                                     &sourceEndButton, &chooseFileButton, &pasteUrlButton })
                if (c->isVisible() && ! sourceClip.contains (c->getBounds()))
                    c->setVisible (false);

        }

        //==== ここから下はスクロールする部分: 音色、(TONE3000)、ミキサー、テンポ ====
        sideScroll.setBounds (right.withTrimmedRight (-scrollReserve));   // スクロールバーは右の余白の中の列に出す
        pluginCard.setVisible (showPlugin);

        // 幅 width で並べ、全体の高さを返す (sideContent の中の座標)
        const auto layoutColumn = [&] (int width)
        {
            sideContent.cards.clear();
            auto column = juce::Rectangle<int> (0, 0, width, 100000);

            const auto contentCard = [&] (int height)
            {
                auto c = column.removeFromTop (height + 16);
                sideContent.cards.push_back (c);
                column.removeFromTop (8);
                return c.reduced (12, 8);
            };

            // 音色 (作者のレイアウト: 見出しの右に歯車、ボタン、その下に NAM のモデル名・プラグインの名前。
            // VST を選んでいるときは、プラグインのカードもこの枠の中に続けて置く)
            // 音色 (作者のレイアウト, 2026年11月の画像):
            //   見出し「音色」と右に歯車
            //   クリーン・歪み・NAM・VST の大きなボタン (同じ幅)
            //   真ん中に区切り線
            //   VST のとき: プラグインの名前と「プラグインを開く」「VSTを選択」「別ウィンドウで開く」(プラグインのカード)
            //   ほかのとき: NAM のモデル・IR の名前
            //   「1：プリセット名」「2：…」「3：…」(同じ幅)
            sideContent.lines.clear();
            const auto pluginHeight = showPlugin ? pluginCard.getPreferredHeight() : 0;
            auto tone = contentCard (toneHeight + pluginHeight);
            auto toneHeadingRow = tone.removeFromTop (20);
            toneDetailButton.setBounds (toneHeadingRow.removeFromRight (40).withSizeKeepingCentre (40, 28));   // 歯車が「…」にならない幅
            toneHeading.setBounds (toneHeadingRow);
            tone.removeFromTop (DesignTokens::Space::sm);

            auto toneRow = tone.removeFromTop (toneButtonHeight);
            constexpr int toneGap = 8;
            const auto toneWidth = (toneRow.getWidth() - toneGap * (int) (toneButtons.size() - 1)) / (int) toneButtons.size();
            for (auto index : { 0, 1, namToneIndex, pluginToneIndex })   // 作者のレイアウトの順: クリーン・歪み・NAM・VST
            {
                toneButtons[(size_t) index].setBounds (index == pluginToneIndex ? toneRow : toneRow.removeFromLeft (toneWidth));
                toneRow.removeFromLeft (toneGap);
            }

            // 区切り線 (真ん中に、幅の 6 割)
            auto dividerRow = tone.removeFromTop (toneDividerHeight);
            sideContent.lines.push_back (dividerRow.withSizeKeepingCentre (juce::roundToInt (dividerRow.getWidth() * 0.6f), 1));

            toneSummaryLabel.setVisible (! showPlugin);
            if (showPlugin)
                pluginCard.setBounds (tone.removeFromTop (pluginCard.getPreferredHeight()));
            else
                toneSummaryLabel.setBounds (tone.removeFromTop (toneNameHeight));

            // プリセット 1・2・3 (同じ幅で横いっぱい)
            tone.removeFromTop (8);
            auto presetRow = tone.removeFromTop (presetRowHeight);
            presetLabel.setVisible (false);   // 「プリセット」の文字は、ボタンの「1：…」で分かるので出さない
            const auto presetWidth = (presetRow.getWidth() - toneGap * (int) (presetButtons.size() - 1)) / (int) presetButtons.size();
            for (size_t i = 0; i < presetButtons.size(); ++i)
            {
                presetButtons[i].setBounds (i + 1 == presetButtons.size() ? presetRow : presetRow.removeFromLeft (presetWidth));
                presetRow.removeFromLeft (toneGap);
            }

            // ミキサー。「音源」の行の右端にミュート (ほかの行も同じ幅を空けて、スライダーの長さを揃える)
            auto mixer = contentCard (mixerHeight);
            mixerHeading.setBounds (mixer.removeFromTop (20));
            mixer.removeFromTop (4);
            for (auto [label, slider] : { std::pair<juce::Label*, juce::Slider*> { &sourceGainLabel, &sourceGainSlider },
                                          { &guitarGainLabel, &guitarGainSlider },
                                          { &metronomeGainLabel, &metronomeGainSlider } })
            {
                if (isFreePlay() && slider == &sourceGainSlider)
                    continue;   // フリー演奏には音源が無い
                auto row = mixer.removeFromTop (rowHeight);
                label->setBounds (row.removeFromLeft (labelWidth).withTrimmedLeft (labelIndent));
                // ミュートはスピーカーのアイコン (作者の画像 2026-12-25)。押せる所は 32×行の高さ
                auto muteArea = row.removeFromRight (muteWidth);
                if (slider == &sourceGainSlider)
                    sourceMuteButton.setBounds (muteArea.withTrimmedLeft (4));
                if (slider == &guitarGainSlider)
                    guitarMuteButton.setBounds (muteArea.withTrimmedLeft (4));
                if (slider == &metronomeGainSlider)
                    metronomeMuteButton.setBounds (muteArea.withTrimmedLeft (4));
                slider->setBounds (row);
            }

            // タブ譜の音 (MIDI): 今のファイルの .gp のタブのトラック (midiRowTabs)
            for (int i = 0; i < Session::maxTabs; ++i)
            {
                const auto shown = i < (int) midiRowTabs.size();
                auto& label = tabMidiLabels[(size_t) i];
                auto& slider = tabMidiSliders[(size_t) i];
                auto& mute = tabMidiMuteButtons[(size_t) i];
                label.setVisible (shown);
                slider.setVisible (shown);
                mute.setVisible (shown);
                if (! shown)
                    continue;

                auto row = mixer.removeFromTop (rowHeight);
                label.setBounds (row.removeFromLeft (labelWidth).withTrimmedLeft (labelIndent));
                mute.setBounds (row.removeFromRight (muteWidth).withTrimmedLeft (4));
                slider.setBounds (row);
            }

            // フリー演奏: テンポのカードの代わりにメトロノームのカード (ON・拍子・ドット・入れ替え、BPM と TAP。作者の画像 2026-12-27)
            if (isFreePlay())
            {
                constexpr int freeMetronomeHeight = headingHeight + 56 + 8 + rowHeight;
                layoutFreeMetronomeCard (contentCard (freeMetronomeHeight), labelWidth, labelIndent, rowHeight);
            }
            else
            {
                // テンポ: BPM と TAP、タブ譜だけのずらし、拍の位置のずらし
                auto tempo = contentCard (tempoHeight);
                offsetHeading.setBounds (tempo.removeFromTop (20));
                tempo.removeFromTop (4);

                auto bpmRow = tempo.removeFromTop (rowHeight);
                bpmLabel.setBounds (bpmRow.removeFromLeft (labelWidth).withTrimmedLeft (labelIndent));
                tapButton.setBounds (bpmRow.removeFromRight (48).withTrimmedLeft (DesignTokens::Space::sm));   // 見た目は 32×20 (visualWidth/Height)
                bpmSlider.setBounds (bpmRow);

                for (auto [label, control] : { std::pair<juce::Label*, OffsetControl*> { &scoreOffsetLabel, &scoreOffsetControl },
                                               { &offsetLabel, &offsetControl } })
                {
                    tempo.removeFromTop (4);
                    auto row = tempo.removeFromTop (rowHeight);
                    label->setBounds (row.removeFromLeft (labelWidth).withTrimmedLeft (labelIndent));
                    control->setBounds (row.withSizeKeepingCentre (row.getWidth(), 24));   // 作者の画像: 低めの枠
                }
            }

            return column.getY() - 8;   // 最後のカードの下の間は数えない
        };

        // スクロールバーの列 (scrollReserve) は right の外 (右) にあるので、中身は right の幅で並べる
        const auto contentWidth = right.getWidth();
        const auto contentHeight = layoutColumn (contentWidth);

        // 「◀」(下の帯を出す) の右端をカードにそろえる (スクロールバーの列にはみ出さない。作者の指示)
        if (showExpandButton)
        {
            bottomExpandButton.setBounds (bottomExpandButton.getBounds().withWidth (contentWidth));

            // 再生のボタンの行も、カードと同じ幅に。戻る・進む (「5秒」「1小節」の文字がある) を広めに
            auto row = collapsedTransportRow.withWidth (contentWidth);
            constexpr int buttonGap = 6;
            const float weights[] { 1.0f, 1.6f, 1.2f, 1.6f, 1.0f };
            const auto usable = (float) (row.getWidth() - buttonGap * 4);
            const auto totalWeight = std::accumulate (std::begin (weights), std::end (weights), 0.0f);
            auto x = (float) row.getX();
            int i = 0;
            for (auto* b : collapsedTransportButtons())
            {
                const auto w = usable * weights[i] / totalWeight;
                const auto left = juce::roundToInt (x), rightEdge = juce::roundToInt (x + w);
                b->setBounds (left, row.getY(), rightEdge - left, row.getHeight());
                x += w + (float) buttonGap;
                ++i;
            }
            // スクロールバーの列はいつも取っておくので、幅はいつも同じ。◀ は文字の右の余白なしで描く
            bottomExpandButton.getProperties().set ("textRightInset", 0);
            bottomExpandButton.repaint();
        }

        sideContent.setSize (contentWidth, contentHeight);
        sideContent.repaint();

        // TONE3000 を選んだとき・画面が出てきたとき: カードの全体が見えるところまでスクロールする
        if (pluginScrollPending && showPlugin)
        {
            pluginScrollPending = false;
            const auto view = sideScroll.getViewArea();
            const auto cardArea = pluginCard.getBounds().expanded (0, 8);
            if (cardArea.getY() < view.getY() || cardArea.getBottom() > view.getBottom())
                sideScroll.setViewPosition (0, juce::jmax (0, juce::jmin (cardArea.getY(), cardArea.getBottom() - view.getHeight())));
        }
    }
    else if (videoFillsWidth())
    {
        // 動画を右端まで広げる。「<」は動画のページの中に出す (placeWebViews)
        sidePanelButton.setVisible (false);
    }
    else
    {
        // 左右の余白は上でそろえてある (hiddenPanelMargin)。「<」は右の余白の真ん中。
        // フリー演奏は一覧の中なので、左の大きな枠の右に「◀」の列を取る
        sidePanelButton.setVisible (true);
        const juce::Rectangle<int> rightMargin = isFreePlay() ? area.removeFromRight (32).withTrimmedLeft (8)
                                                              : juce::Rectangle<int> (getWidth() - hiddenPanelMargin, area.getY(), hiddenPanelMargin, area.getHeight());
        sidePanelButton.setBounds (rightMargin.withSizeKeepingCentre (24, 64));
        sidePanelButton.getProperties().remove ("visualWidth");   // 右の余白では見た目も 24 のまま
        sidePanelButton.getProperties().remove ("fontHeight");
    }

    if (isFreePlay())
    {
        // フリー演奏: 左の大きな枠には、VST の画面か大きなメトロノーム。どちらも無ければ音色の名前と案内 (paintFreeMain)
        freeMainArea = area;
        {
            // 横長の帯にする (拍子とドットを 1 列に。縦に長いと、ドットが縦に並んでしまう)
            const auto inner = area.reduced (DesignTokens::Space::xxl);
            // 高さは拍の光が上下で切れない分 (作者の指示 2026-12-27: 前の幅の 1/5 では光が切れた)
            freeBigDots.setBounds (inner.withSizeKeepingCentre (inner.getWidth(), juce::jmin (inner.getHeight(), inner.getWidth() / 3)));
        }
        freeBigDots.setVisible (freeBigMetronome);
        if (freeMeterInput.isOpen())
            freeMeterInput.close();   // 並びが変わったら、拍子の入力のカードは閉じる (下に出した拍子の場所が動くため)
        hidePracticeOnlyComponents();
    }
    else
    {
        //==== 左: タブ譜のタブ、タブ譜、再生位置バー ====
        // 作者の画像 (2026-12-25): 左にタブ譜のタブ (ブラウザのタブのように、下のタブ譜の枠につなげる)。
        // 右寄せで「ここから流す」(ピン)・「小節を同じ幅に」(|↔|) のアイコン。PDF のときは、タブの右に「流れる速さ」。
        // 動画を左の大きな枠に出していて、どのタブにもタブ譜が無いときは、タブの行を取らず、左の大きな枠の上端を
        // 右のパネルの上端にそろえる (作者の指示 2026-12-16)
        const bool showTabRow = ! isSwapped() || session.hasAnyScore();
        trackTabs.setVisible (showTabRow);
        auto scoreHeader = area.removeFromTop (showTabRow ? 32 : 0);
        if (showTabRow)
        {
            const bool pdf = session.isPdfScore();

            // 右から並べる。隠しているボタンは詰める
            const auto placeRight = [&scoreHeader] (juce::Component& c, int width)
            {
                if (! c.isVisible())
                    return;
                c.setBounds (scoreHeader.removeFromRight (width).withSizeKeepingCentre (width, DesignTokens::Size::controlMedium));
                scoreHeader.removeFromRight (DesignTokens::Space::xs);
            };
            // 「タブ譜を選択」「動画と入れ替え」は、右の音源のカードの見出しの隣のアイコンに移した (作者の指示 2026-12-16)
            placeRight (equalBarsButton, 34);
            placeRight (scoreStartButton, 34);   // 「ここから流す」(PDF は「スクロール開始位置」)
            scoreHeader.removeFromRight (8);

            // タブ: 欲しい幅 (タブの文字の幅) まで。PDF の「流れる速さ」の分は残す
            const auto pdfWidth = pdf ? 300 : 0;
            const auto tabsWidth = juce::jmin (trackTabs.getPreferredWidth(), juce::jmax (120, scoreHeader.getWidth() - pdfWidth));
            trackTabs.setBounds (scoreHeader.removeFromLeft (tabsWidth));

            // PDF のときは、タブの右に「タブ譜が流れる速度」とスライダー (ミキサーと同じ形)。
            // 名前は文字の幅、スライダーは残りの幅 (広いときは 220 まで)
            if (pdf)
            {
                scoreHeader.removeFromLeft (12);
                const auto labelWidth = juce::GlyphArrangement::getStringWidthInt (pdfSpeedLabel.getFont(), pdfSpeedLabel.getText()) + 10;
                pdfSpeedLabel.setBounds (scoreHeader.removeFromLeft (juce::jmin (labelWidth, scoreHeader.getWidth())));
                pdfSpeedSlider.setBounds (scoreHeader.removeFromLeft (juce::jmin (220, scoreHeader.getWidth())).reduced (0, 4));
            }
        }
        positionLabel.setVisible (false);   // 「小節 ○ 拍 ○」は、作者のレイアウトに無いので出さない (タブ譜のカーソルと再生バーで分かる)
        // タブ譜のファイル名は出さない (作者の指示)。タブは下の枠に、すきまなくつなげる

        // セットリスト用メニュー (Setlist で開いたときだけ)。右のパネルの高さを減らさないよう、左の列の下に置く
        if (openContext.isSetlist())
        {
            setlistBar.setBounds (area.removeFromBottom (SetlistBar::preferredHeight));
            area.removeFromBottom (8);
        }

        // 再生バーは面 (帯) の中に置く
        timelinePanel = area.removeFromBottom (56);
        timeline.setBounds (timelinePanel.reduced (DesignTokens::Space::md, DesignTokens::Space::xs));
        area.removeFromBottom (8);
        scoreView.setBounds (area);
        updateEmptyPrompt();
    }

    // プラグインの画面 (左の大きな枠に出しているとき) は、タブ譜の枠と同じ場所に重ねる
    {
        auto& mainView = pluginCard.getMainView();
        mainView.setBounds (area);
        if (pluginCard.isMainOpen())
            mainView.toFront (false);
    }

    dimOverlay.setBounds (getLocalBounds());
    loadingOverlay.setBounds (getLocalBounds());
    if (tunerPanel != nullptr)
        tunerPanel->setBounds (getLocalBounds().withSizeKeepingCentre (TunerPanel::preferredWidth, TunerPanel::preferredHeight));
    if (tonePanel != nullptr)
        tonePanel->setBounds (getLocalBounds().withSizeKeepingCentre (ToneDetailPanel::preferredWidth, ToneDetailPanel::preferredHeight));

    placeWebViews();
    repaint();
}

//==============================================================================
// フリー演奏 (一覧の「フリー演奏」のタブ。作者の指示 2026-12-27)
//   音源・タブ譜は無く、ギターの音とメトロノームだけ。左の大きな枠に VST の画面 (無ければ音色の名前) か大きなメトロノーム、
//   右のパネルに音色・ミキサー (ギターとメトロノーム)・メトロノーム (ON・拍子・ドット・BPM と TAP)。
//   設定は変えたらすぐ free-play.json に保存する (FreePlayStore)
void SessionScreen::setUpFreePlay()
{
    // メトロノームの「単体」ボタンとドットは、下の帯ではなく右のパネルのメトロノームのカードに置く
    for (auto* c : std::initializer_list<juce::Component*> { &metronomeSoloButton, &metronomeDots, &freeMetronomeHeading, &freeMetronomeSwapButton })
    {
        c->setMouseClickGrabsKeyboardFocus (false);
        c->setWantsKeyboardFocus (false);
        sideContent.addAndMakeVisible (c);
    }
    metronomeSoloButton.setIcon (nullptr);   // フリー演奏では「ON」の文字のボタン
    metronomeSoloButton.setButtonText ("ON");
    metronomeSoloButton.setTooltip ("メトロノームを鳴らす・止める"_jp);

    // 入れ替え: 大きなメトロノームを左の大きな枠に出す (作者の指示 2026-12-27)
    freeBigMetronome = settings.getFreePlayBigMetronome();
    freeMetronomeSwapButton.setTooltip ("大きなメトロノームを左の大きな枠に出す・戻す"_jp);
    freeMetronomeSwapButton.setToggleState (freeBigMetronome, juce::dontSendNotification);
    freeMetronomeSwapButton.onClick = [this] { toggleFreeBigMetronome(); };

    freeBigDots.setLarge (true);
    addChildComponent (freeBigDots);

    // 拍子・ドットを押したら、大きなメトロノームの窓ではなく、拍子の下に入力のカードを出す (作者の指示 2026-12-27)。
    // 右のパネルのカードでも、左の枠の大きなメトロノームでも同じ
    metronomeDots.onClick = [this] { showFreeMeterInput (metronomeDots); };
    metronomeDots.setTooltip ("押して拍子を入力 (右クリックでよく使う拍子)"_jp);
    freeBigDots.onClick = [this] { showFreeMeterInput (freeBigDots); };
    freeBigDots.onRightClick = [this] { showMeterMenu(); };
    freeBigDots.setTooltip ("押して拍子を入力 (右クリックでよく使う拍子)"_jp);
    freeBigDots.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    freeMeterInput.onCommit = [this] (int numerator, int denominator)
    {
        setMeter (numerator, denominator);   // ドットはタイマーが描き直す。自動保存も、タイマーが変わったことに気づいて行う
    };
    addChildComponent (freeMeterInput);   // 右のパネルの中に入れると、カードの外 (パネルの端) で切れるので、画面に直に置く

    // VST の画面は開かずに始める (作者の指示 2026-12-27: 開くとタブを切り替えたときに画面が一瞬止まる)。
    // 開くのは、音色のカードの「プラグインを開く」か、VST を選び直したとき
    resized();
}

// メトロノームのカード: 見出し (右に入れ替え)、ON・拍子とドット、BPM と TAP
void SessionScreen::layoutFreeMetronomeCard (juce::Rectangle<int> card, int labelWidth, int labelIndent, int rowHeight)
{
    auto headingRow = card.removeFromTop (20);
    freeMetronomeSwapButton.setBounds (headingRow.removeFromRight (28).withSizeKeepingCentre (28, 28));
    freeMetronomeHeading.setBounds (headingRow);
    card.removeFromTop (DesignTokens::Space::sm);

    auto row = card.removeFromTop (48).withTrimmedLeft (labelIndent);
    metronomeSoloButton.setBounds (row.removeFromLeft (64).withSizeKeepingCentre (64, 40));
    row.removeFromLeft (DesignTokens::Space::lg);
    metronomeDots.setBounds (row.removeFromLeft (juce::jmin (row.getWidth(), 200)));

    card.removeFromTop (DesignTokens::Space::sm);
    auto bpmRow = card.removeFromTop (rowHeight);
    bpmLabel.setBounds (bpmRow.removeFromLeft (labelWidth).withTrimmedLeft (labelIndent));
    tapButton.setBounds (bpmRow.removeFromRight (48).withTrimmedLeft (DesignTokens::Space::sm));
    bpmSlider.setBounds (bpmRow);
}

// フリー演奏で使わない部品 (上の帯・音源・タブ譜・再生バー・下の帯・テンポのずらしなど) を隠す。
// 使う部品の一覧に無いものを隠す (重ねるパネル・幕・読み込み中は、ここでは触らない)
void SessionScreen::hidePracticeOnlyComponents()
{
    const std::initializer_list<const juce::Component*> keep {
        &sideScroll, &sidePanelButton, &splitter, &pluginCard.getMainView(), &freeBigDots, &freeMeterInput,
        &loadingOverlay, &dimOverlay, tunerPanel.get(), tonePanel.get() };
    for (auto* child : getChildren())
        if (child->isVisible() && std::find (keep.begin(), keep.end(), child) == keep.end())
            child->setVisible (false);

    const std::initializer_list<const juce::Component*> keepInPanel {
        &toneHeading, &toneButtons[0], &toneButtons[1], &toneButtons[2], &toneButtons[3], &toneSummaryLabel, &toneDetailButton,
        &presetButtons[0], &presetButtons[1], &presetButtons[2], &pluginCard,
        &mixerHeading, &guitarGainLabel, &guitarGainSlider, &guitarMuteButton,
        &metronomeGainLabel, &metronomeGainSlider, &metronomeMuteButton,
        &freeMetronomeHeading, &freeMetronomeSwapButton, &metronomeSoloButton, &metronomeDots,
        &bpmLabel, &bpmSlider, &tapButton };
    for (auto* child : sideContent.getChildren())
        if (child->isVisible() && std::find (keepInPanel.begin(), keepInPanel.end(), child) == keepInPanel.end())
            child->setVisible (false);
}

void SessionScreen::showFreeMeterInput (MetronomeDots& from)
{
    if (usesScoreBars())   // フリー演奏ではタブ譜が無いので来ないが、念のため
        return;
    // 拍子の文字 ("4/4") の下に出す。場所はこの画面の座標に直す (右のパネルはスクロールするので、開くときに測る)
    freeMeterInput.open (session.meterNumerator, session.meterDenominator, getLocalArea (&from, from.getLabelBounds()));
}

void SessionScreen::toggleFreeBigMetronome()
{
    freeBigMetronome = ! freeBigMetronome;
    settings.setFreePlayBigMetronome (freeBigMetronome);
    freeMetronomeSwapButton.setToggleState (freeBigMetronome, juce::dontSendNotification);

    // VST の画面は Windows の別の窓で、ほかの部品の上に出るので、大きなメトロノームを出す間は閉じる
    // (戻したときは開き直さない。開くのは「プラグインを開く」で)
    if (freeBigMetronome && pluginCard.isMainOpen())
        pluginCard.closeEditor();

    resized();
    repaint();
}

void SessionScreen::openFreePluginView()
{
    if (isFreePlay() && isPluginToneSelected() && ! freeBigMetronome && pluginCard.getPlace() == PluginToneCard::Place::none)
        pluginCard.requestOpen (PluginToneCard::Place::main);   // まだ読み込み中なら、できたときに開く
}

void SessionScreen::saveFreePlayIfChanged (bool waitUntilSettled)
{
    if (! isFreePlay())
        return;

    // スライダーや VST のつまみを動かしている間は書かない。1 秒前に見たときと同じ (動かし終えた) なら保存する。
    // 前は動かしている間も 1 秒ごとに、VST の状態を取り出して (重いプラグインでは数十 ms) ファイルに書いていた
    if (waitUntilSettled)
    {
        auto now = snapshotWithoutPluginStates();
        if (auto* tone = engine.getPluginTone())
            now << tone->getParameterFingerprint();
        if (now != freeLastSeenSettings)
        {
            freeLastSeenSettings = now;
            return;
        }
    }

    if (! isDirty())
        return;

    capturePluginState();   // VST の音色・つまみも残す
    if (writeToDisk())
        markSaved();
}

// 左の大きな枠: VST の画面も大きなメトロノームも出していないときは、今の音色の名前と案内
void SessionScreen::paintFreeMain (juce::Graphics& g)
{
    if (freeMainArea.isEmpty())
        return;

    const auto box = freeMainArea.toFloat().reduced (0.5f);
    g.setColour (findColour (ThemeColourIds::panel));
    g.fillRoundedRectangle (box, (float) DesignTokens::Radius::md);
    g.setColour (findColour (ThemeColourIds::cardBorder));
    g.drawRoundedRectangle (box, (float) DesignTokens::Radius::md, 1.0f);

    if (freeBigMetronome || pluginCard.isMainOpen())
        return;

    juce::String name, hint;
    if (session.tonePresetId == pluginTonePresetId)
    {
        name = "VST";
        hint = "音色のカードの「プラグインを開く」で、ここにプラグインの画面が出ます"_jp;
    }
    else if (session.tonePresetId == namTonePresetId)
    {
        name = session.namModelPath.isEmpty() ? juce::String ("NAM") : juce::File (session.namModelPath).getFileNameWithoutExtension();
        hint = "VST を選ぶと、ここにプラグインの画面が出ます"_jp;
    }
    else
    {
        name = toneButtons[(size_t) juce::jlimit (0, 1, findTonePresetIndex (session.tonePresetId))].getButtonText();
        hint = "VST を選ぶと、ここにプラグインの画面が出ます"_jp;
    }

    auto text = freeMainArea.reduced (DesignTokens::Space::xl).withSizeKeepingCentre (freeMainArea.getWidth() - 48, 80);
    g.setColour (findColour (juce::Label::textColourId));
    g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::heading, juce::Font::bold)));
    g.drawFittedText (name, text.removeFromTop (44), juce::Justification::centred, 1);
    g.setColour (findColour (ThemeColourIds::textMuted));
    g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label)));
    g.drawFittedText (hint, text, juce::Justification::centred, 2);
}
