#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../Audio/AudioEngine.h"
#include "AppDialog.h"
#include "../Audio/TapTempo.h"
#include "../AppSettings.h"
#include "../Model/SessionStore.h"
#include "../Session/PlaybackSettingsResolver.h"
#include "../Session/SessionOpenContext.h"
#include "../Setlist/CountdownController.h"
#include "../Theme/MetalLogo/FixedTextButton.h"
#include "../Web/ScoreViewer.h"
#include "../Web/YouTubePlayer.h"
#include "Commands.h"
#include "CountdownOverlay.h"
#include "Icons.h"
#include "../Audio/ScoreClock.h"
#include "SetlistBar.h"
#include "PracticeViews.h"
#include "TrackTabBar.h"
#include "TunerPanel.h"
#include "RecordButton.h"
#include "ToneDetailPanel.h"
#include "PluginToneCard.h"
#include "RadialMenu.h"
#include "FoldAnimation.h"

// 練習画面 (設計書 4.2)
//   左: タブ譜 (alphaTab) と再生位置バー     右: 音源 (動画)・音色・ミキサー・ずらし (隠せる・幅を変えられる)
//   下: 再生操作
class SessionScreen final : public juce::Component,
                            private juce::Timer,
                            private juce::ChangeListener
{
public:
    // アプリの中に重ねた画面 (AppOverlay) を開いた・閉じたとき: タブ譜・動画・プラグインの画面 (別の窓) を隠す・出す
    void refreshNativeViews() { placeWebViews(); }

    // フリー演奏 (一覧の「フリー演奏」のタブの中に置く形。作者の指示 2026-12-27)。
    // 上の帯 (曲名・保存など)・音源・タブ譜・再生バー・下の帯は出さず、左の大きな枠 (プラグインの画面・大きなメトロノーム) と
    // 右のパネル (音色・ミキサー (ギターとメトロノーム)・メトロノーム) だけ。設定は変えたらすぐ保存する (FreePlayStore)
    bool isFreePlay() const noexcept { return openContext.isFreePlay(); }
    void toggleTunerPanel() { toggleTuner(); }   // 一覧の音叉のボタンから (フリー演奏のタブのとき)
    bool isTunerOpen() const noexcept { return tunerPanel != nullptr; }
    void openMeterInputForSnapshot() { showFreeMeterInput (freeBigMetronome ? freeBigDots : metronomeDots); }   // 開発用 (DevSnapshots)
    std::function<void (bool open)> onTunerOpenChanged;   // チューナーを開いた・閉じた (一覧の音叉のボタンの見た目)
    // 準備ができるまでの「読み込み中…」の後ろに、この画像 (一覧の写し) を出す。練習画面は準備ができてから見える
    void setLoadingBackground (const juce::Image& image) { loadingOverlay.background = image; loadingOverlay.repaint(); }
    // session: 画面で使う値 (Setlist で開くときは、resolver.makeWorkingCopy() で速度・ループを専用設定にしたもの)
    SessionScreen (AudioEngine& engine, SessionStore& store, ThemeManager& theme, AppSettings& settings,
                   YouTubePlayer& youtube, ScoreViewer& scoreViewer, Session session,
                   SessionOpenContext context = {}, PlaybackSettingsResolver resolver = {});
    ~SessionScreen() override;

    std::function<void()> onBackToList;
    std::function<void()> onOpenSettings;
    std::function<void()> onVideoReady;   // YouTube の動画を再生できるようになったとき (時間の計測用)

    // Setlist で開いたとき: エントリの専用設定 (速度・ループ) を保存する。失敗したら false
    std::function<bool (const SetlistEntry::Overrides&)> onSaveOverrides;

    void perform (Command command);

    //==== セットリスト (Setlist で開いたとき。setlist-mode.md 5、7) ====
    void setSetlistInfo (const SetlistBar::Info& info);   // 下のメニューに出す内容
    // 待ち時間のあとに自動で再生を始める (曲間・「通しで再生」)。音源の準備がまだなら、できしだい始める
    void startAutomatically (double delaySeconds);
    void stopForSetlist();         // 「通し再生を止める」: 今の曲とカウントダウンを止める
    void showSetlistEnd();         // 最後の曲が終わった
    void saveChangesQuietly();     // 次の曲へ移る前に、未保存の変更を保存する
    SetlistCarryOver getSetlistCarryOver() const;                 // 次の曲へ引き継ぐ状態 (メトロノーム・右のパネル)
    void applySetlistCarryOver (const SetlistCarryOver& carry);   // 前の曲から引き継いだ状態を当てる

    std::function<void()> onSongFinished;                  // 曲が最後まで再生された (ループ中は来ない)
    std::function<void()> onSetlistPrevious, onSetlistNext;
    std::function<void (bool resume)> onSetlistAutoAdvanceToggled;
    void startCountdownForSnapshot();   // 開発用 (DevSnapshots): 音源なしでカウントダウンの表示を出す

    void paint (juce::Graphics& g) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress& key) override;
    void lookAndFeelChanged() override;

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;   // 設定 (AppSettings) が変わったとき

    //==== 音源 ====
    bool isLocalSource() const noexcept { return session.sourceType == SourceType::local; }
    bool isYouTube() const noexcept { return session.sourceType == SourceType::youtube; }
    bool hasSource() const noexcept { return session.sourceType != SourceType::none; }

    // 再生位置などは、音源の種類によって取り出し元が違う (ローカル音源: AudioEngine、YouTube: YouTubePlayer)
    double getPosition() const;
    double getLength() const;
    bool isTransportPlaying() const;
    void seekTo (double seconds);
    void setTransportEnabled (bool enabled);

    void applySessionToEngine();
    void loadSource();
    void setUpYouTube();
    void handleYouTubeState();
    void changeYouTubeUrl (const juce::String& newUrl);
    void requestRemoveSource();
    void removeSource();
    void chooseSourceFile();
    void pasteYouTubeUrl();
    void updateSourceUi();

    //==== タブ譜 ====
    void loadScore();
    void chooseScoreFile();
    void removeScore();
    void updateScoreUi();
    void updateEmptyPrompt();   // 音源もタブ譜も無いとき、タブ譜の枠の真ん中に選ぶボタンを出す (作者の指示)

    //==== 保存・画面 ====
    bool isDirty() const;
    void applyVideoBackground();   // YouTube の動画のまわりの色をテーマに合わせる
    void recordPracticeIfLongEnough();   // 30 秒以上開いていたら「最後の練習日」を記録する (タイマーから)
    void markSaved();   // 今のセッションを「保存済み」の控えにする (未保存の印を消す)
    juce::String snapshotWithoutPluginStates() const;
    bool save();
    bool writeToDisk();   // セッションと、Setlist ならエントリの専用設定に分けて保存する
    void recordLength (double seconds);   // 音源の長さが分かったときに記録する (セットリストの合計時間用)
    void requestBackToList();
    void setStatus (const juce::String& text);
    // Esc: チューナーを閉じる。それ以外は、0.5 秒のうちに 2 回押すと一覧に戻る (作者の指示 2026-12-21)
    void handleEscape();
    double lastEscapeMs = -1.0e9;
    static constexpr double escapeTwiceMs = 500.0;
    void clearOldStatus (double nowMs);   // 状態の文字を、出してから statusShowMs たったら消す (タイマーから)
    double statusShownAtMs = 0.0;
    static constexpr double statusShowMs = 3000.0;
    void applyAppSettings();
    void toggleSidePanel();
    void placeWebViews();

    //==== 操作 ====
    void togglePlay();
    void startPlayback();      // カウントダウンが終わったら呼ぶ
    void updatePlayButton();
    void updateCountdownDisplay();   // 画面中央の大きな数字 (タブ譜・動画のページの中か、CountdownOverlay)
    void handleSourceReady();        // 音源の準備ができた (自動で始める待ちがあれば始める)
    void handleSourceFailed (const juce::String& message);
    void checkSongEnd (bool playing, double position, double length);
    void skip (double seconds);
    void skipBars (int direction);   // -1: 前の小節の頭、+1: 次の小節の頭
    bool isBarMode() const;          // タブ譜モード (タブ譜を大きく表示している) なら、戻る・進むは小節単位
    void updateSkipButtons();
    void tap();
    void setLoopPoint (bool isStart);
    void toggleLoop();
    void toggleMetronome();
    void toggleMetronomeSolo();
    void toggleTuner();
    void selectTone (int index, bool fromUser);   // index: 0〜2 が簡易な音色、3 が NAM
    void loadNamTone();
    void loadDriveTone();   // 「歪み」の音色 (同梱の NAM のモデルと IR) を読み込む                           // セッションの NAM のファイルを、エンジンに読み込ませる
    void loadPluginTone();                        // TONE3000 プラグインを探して、エンジンに読み込ませる
    void choosePluginFile();
    void capturePluginState();                    // プラグインの状態をセッションに入れる (保存の前)
    void updatePluginEditorVisibility();          // 全体が見えているときだけ、プラグインの画面を出す
    bool isPluginToneSelected() const noexcept;
    void updateToneSummary();
    void toggleTonePanel();
    void showOverlay (juce::Component* panel);    // チューナー・音色の設定を開いたとき (後ろを暗くする)
    void updateLoop();

    // 小節の頭 (ループの A・B を合わせる先)。タブ譜があればその拍子で、なければ 4/4 とみなす
    bool usesScoreBars() const;
    void updateMetronomeDots (double positionBeats);
    // テンポの変化 (タブ譜の小節を使うとき)。拍 ⇄ 秒 (起点からの)
    const TempoMap& activeTempoMap() const;
    double beatsToSeconds (double beats) const;
    double secondsToBeats (double seconds) const;
    void updateEngineTempoMap();   // メトロノームに渡す (変わったときだけ。タイマーから)
    int sentTempoMapVersion = -2;
    std::vector<TempoMap::Change> sentCursorTempos;   // タブ譜のページ (カーソル) に送ったテンポ (同じなら送らない)   // positionBeats: 止まっているときに拍子を見る位置 (4分音符の数)
    int barIndexNear (double seconds) const;     // いちばん近い小節の頭の番号 (0 = 1小節目)
    int barIndexAt (double seconds) const;       // その位置を含む小節の番号
    double barStartSeconds (int index) const;   // 小節の頭の位置 (秒)
    void setSyncOffset (int ms);    // 拍の位置 (メトロノームとタブ譜)
    void setScoreOffset (int ms);   // タブ譜だけ
    // タブ譜の拍の起点 = 拍の位置 + タブ譜だけ + タブ譜の開始位置 (「ここから流す」。音源があるときだけ)
    double getScoreOffsetSeconds() const noexcept { return (session.syncOffsetMs + session.scoreOffsetMs + getScoreStartMs()) / 1000.0; }
    // タブ譜の1小節目を合わせる音源の位置。「ここから流す」が無ければ、音源の開始位置に合わせる (作者の指示)
    int getScoreStartMs() const noexcept { return ! hasSource() ? 0 : session.scoreStartMs > 0 ? session.scoreStartMs : session.sourceStartMs; }
    void seekToBar (double barStartBeats);
    void handlePageKey (const juce::String& key);   // WebView (タブ譜・動画) の上で押されたキー
    void toggleSwap();
    bool isSwapped() const noexcept { return session.videoInMainArea && hasSource(); }   // 音源 (動画) を左の大きな枠に出しているか
    // 右のパネルを隠して、YouTube の動画を左の大きな枠に出しているか。このときは動画を右端まで広げ、
    // 右のパネルを出す「<」は、動画のページの中 (右端の余白の上) に重ねて出す (作者の指示 2026-12-21)
    bool videoFillsWidth() const noexcept { return ! sidePanelVisible && isSwapped() && isYouTube() && ! pluginCard.isMainOpen(); }
    void updateSwapUi();
    void renameSession (const juce::String& newTitle);
    void toggleSourceMute();
    void applySourceGain();   // ミキサーの「音源」の値とミュートを、エンジン (と YouTube) に送る
    void toggleGuitarMute();

    //==== タブ譜だけで再生する (音源が無いとき。作者の指示) ====
    // 音源の代わりに ScoreClock を再生位置にする。タブ譜の針・タブ譜の音 (MIDI)・メトロノームが付いてくる
    bool isScoreOnly() const;
    bool isPdfOnly() const;   // 音源が無く、PDF のタブ譜だけ (下の帯のループは使えない。再生は PDF のスクロールの位置から)
    double clampToLength (double seconds) const;   // 0〜曲の長さに収める (長さが分からない PDF だけのときは 0 以上だけ)            // 音源が無く、タブ譜を読み込んである
    // 戻る・進むの行き先を、開始・終了の位置 (決めていれば) の間に収める。ループがオンならループの間 (作者の指示 2027-01-02)
    double clampToPlayRange (double seconds) const;
    double getScoreLengthSeconds() const;   // タブ譜の終わりの位置 (秒。ずらしを含む)
    void updateScoreOnly (double nowMs);   // タイマーから: 始まり・終わり・ループ・メトロノームの時計
    void pauseTransport();               // 再生を止める (音源・YouTube・タブ譜の時計のどれでも)
    ScoreClock scoreClock;
    bool scoreOnlyActive = false;

    //==== 読み込み中の画面 (作者の指示: 枠だけが見える間を出さない) ====
    // タブ譜を描き終え、音源の準備ができるまで (最大 8 秒)、画面全体に「読み込み中…」を出し、WebView も隠しておく
    void updateLoading();
    bool loading = true;
    double loadingStartedMs = 0.0;
    static constexpr double maxLoadingMs = 8000.0;

    // VST は練習画面が出てから作る (作者の指示)。作っている間は画面が止まるので、先に画面を見せる。
    // 「読み込み中…」が消えたあと、画面を描いたら (paint) 作り始める。画面がなかなか出ないときも、3 秒たったら作る
    void releasePluginCreation();
    bool releasePluginsAfterPaint = false;
    bool pluginCreationReleased = false;
    static constexpr int pluginCreationMaxHoldMs = 3000;

    // 音源 (動画) のカードをたたむ (カードの右上のボタン。作者の指示)
    void toggleVideoCard();
    // 大きな枠 (左) の上で、マウスを 3 秒動かさないとカーソルを隠す。動かすとまた出す (作者の指示。タイマーから)
    void updateCursorHiding();
    void useScoreFiles (const juce::Array<juce::File>& files);   // 選んだタブ譜のファイルに入れ替える
    // 帯の ▶ を、帯の上にマウスがあるときだけフェードインする (経過時間ベース。VBlank から呼ぶ)
    void updateBottomCollapseFade (double nowMs);
    juce::Point<float> lastMousePosition;
    double lastMouseMoveMs = 0.0;
    bool mainCursorHidden = false;
    // 下の帯フェード: 経過時間ベース (144 Hz でも速くならない)
    bool bottomFadePreviousShow = false;
    double bottomFadeStartMs = 0.0;
    // 画面の書き換えのタイミング (VBlank) で針・ローディング・フェードを更新 (なめらかな動き)
    std::unique_ptr<juce::VBlankAttachment> frameVBlank;
    bool videoCardCollapsed = false;
    FoldAnimation videoFold { *this };   // 音源のカードを上へたたむ・下へ広げる動き (作者の指示)

    // 下の帯を右へたたむ (作者の指示: 動画・タブ譜の縦の幅を広げる)。たたむと帯は右へすべって消え、
    // 右のパネルのいちばん下に、パネルと同じ幅の細い「◀ 下の帯を出す」が残る
    bool bottomBarCollapsed = false;
    FoldAnimation bottomFold { *this, 220.0 };   // 1 = 帯が出ている、0 = 右へたたんだ
    juce::TextButton bottomCollapseButton, bottomExpandButton;   // 帯の右上の ▶ / たたんだあと右のパネルの下の「◀ 下の帯を出す」
    // たたんだあと右のパネルの下に出す再生のボタン (頭へ・戻る・再生・進む・最後へ)。1行目にボタン、2行目に「◀」
    // (作者の指示 2026-12-21)。帯の同じボタンと同じ働きで、文字・アイコン・押せるかを帯のボタンに合わせる
    IconButton collapsedToStartButton { Icons::toStart }, collapsedRewindButton { Icons::backward }, collapsedPlayButton { Icons::play },
               collapsedForwardButton { Icons::forward }, collapsedToEndButton { Icons::toEnd };
    // ※ std::initializer_list を返してはいけない (中身の配列が関数を出たところで消え、落ちる)。std::array で返す
    std::array<IconButton*, 5> collapsedTransportButtons() noexcept
    {
        return { &collapsedToStartButton, &collapsedRewindButton, &collapsedPlayButton, &collapsedForwardButton, &collapsedToEndButton };
    }
    void toggleBottomBar();
    bool isBottomBarHidden() const noexcept { return bottomBarCollapsed && ! bottomFold.isAnimating(); }
    // 動いている間は画面全体を並べ直さず、帯の中の部品をずらして帯の場所だけ描き直す (1コマを軽くする)
    std::vector<juce::Component*> bottomBarComponents();
    void applyBottomBarShift();
    juce::Rectangle<int> bottomBarRestArea;                     // ずらす前の帯の場所 (resized で決める)
    std::vector<juce::Rectangle<int>> bottomBarRestBounds, bottomRestDividers;

    void sendTabTracks();      // タブ譜の音 (MIDI) で鳴らすトラック・音量・ミュートを、タブ譜のページに送る
    void applyGuitarGain();   // ミキサーの「ギター」の値とミュートを、エンジンに送る

    //==== タブ譜のタブ (作者の指示 2026-12-25。ブラウザのタブのように最大 5 つ。前のリード・バッキング) ====
    TrackTabBar trackTabs;
    juce::String loadedScorePath;              // タブ譜のページに読み込んだファイル (タブを切り替えたとき、同じなら読み直さない)
    bool youtubeWaitingForNetwork = false;     // つながっていないので、YouTube を読み込まずに待っている (オフラインモード)
    void setUpTabTrack();                      // タブ譜を読み込んだあとに、今のタブのトラックを決める
    // 読み込んだ .gp のトラックの名前 (ファイルごと)。別のファイル・空のタブにしても、ほかのタブの名前をトラックの名前のまま出すため
    std::map<juce::String, juce::StringArray> scoreTrackNames;
    int unusedTrackFor (int tabIndex) const;   // 同じファイルのほかのタブで使っていないトラック (ギターを先に)
    void chooseTabTrack (bool justLoaded);     // 今のタブの Guitar Pro のトラックを選ぶ画面
    void selectTab (int index, bool fromUser); // タブを切り替える (fromUser: 自分で押した。そのタブのプリセットの音色にする)
    void stepTab (int direction);              // Shift+Tab: 次のタブへ (最後の次は最初)
    void addScoreTab();                        // 「＋」: 空のタブを足して、そこにする
    void showTabMenu (int index);              // タブの右クリック: 名前・トラック・ファイル・タブ譜を外す・タブを消す
    void removeScoreTab (int index);
    void moveScoreTab (int from, int to);
    juce::String tabName (int index) const;    // タブの文字 (作者が付けた名前。無ければトラックの名前・ファイルの名前)
    void renameTab (int index);
    void updateTrackTabs();                    // タブ・ミキサーのタブ譜の音の行・音色の切り替えの印を、今のタブに合わせる
    std::vector<int> midiRowTabs;              // ミキサーのタブ譜の音の行が、どのタブのものか (今のファイルの .gp のタブ)
    juce::File currentScoreFile() const { return juce::File (session.scorePath()); }   // 今表示するタブ譜
    // 今のタブ譜のファイルがあるか。ディスクに聞くのは1秒に1回まで (再生位置を読むたびに呼ばれるため)。パスが変われば聞き直す
    bool currentScoreFileExists() const;
    mutable juce::String scoreExistsPath;
    mutable bool scoreExists = false;
    mutable double scoreExistsCheckedMs = 0.0;
    void askName (const juce::String& title, const juce::String& initial, int maxLength, std::function<void (const juce::String&)> onOk);
    ToneType currentToneType() const;      // PDF のリード・バッキングのボタンの右クリック
    void sendPdfRepeats();                    // 今の PDF の繰り返しをページに送る
    void showPdfRepeatMenu (double position, int repeat);   // PDF の右クリック: 繰り返しを置く・消す
    void showInsertMenu (const GpScoreEdit::NoteEdit& place);   // タブ譜の編集中の右クリック: 拍・小節を後ろに挿入
    void insertIntoScore (const GpScoreEdit::NoteEdit& place, bool bar);
    void undoInsert();                        // 最後の挿入 (と、そのあとの編集) を元に戻す
    double pdfPendingRepeatStart = -1.0;      // 「ここから繰り返し」だけ置いた始め (-1 = なし。保存しない)
    std::unique_ptr<AppDialog> partsWindow;   // トラックを選ぶ画面
    bool partsChoiceWasClean = false;   // 選ぶ画面を出したとき、ほかに未保存の変更が無かった (選んだらそのまま保存する)

    //==== 音色のプリセット 1・2・3 ====
    // 押す: 空なら今の音色を保存、保存してあればその音色にする。どちらも今のタブに割り当てる
    void pressPreset (int slot);               // slot: 1〜3
    void savePreset (int slot);
    void applyPreset (int slot);
    void clearPreset (int slot);
    void showPresetMenu (int slot);
    void updatePresetButtons();
    int& currentPartPreset() { return session.tab().preset; }
    int currentPartPresetValue() const { return session.tab().preset; }

    // ラジアルメニュー (マウスの左右を同時に、または真ん中のボタンを押し続ける)。並べる操作は開くたびに作る (ミュート中かなどで文字が変わる)
    std::unique_ptr<RadialMenu> radialMenu;
    std::vector<RadialMenu::Item> makeRadialItems();
    void stepPreset (int direction);   // 中身のある音色のプリセットを、右 (+1)・左 (-1) に1つ進める
    juce::String describeToneSlot (const ToneSlot& slot) const;
    juce::String shortToneSlotName (const ToneSlot& slot) const;   // プリセットのボタンに出す短い名前

    AudioEngine& engine;
    SessionStore& store;
    ThemeManager& theme;
    YouTubePlayer& youtube;
    ScoreViewer& scoreViewer;
    AppSettings& settings;
    Session session;
    SessionOpenContext openContext;
    PlaybackSettingsResolver settingsResolver;
    CountdownController countdown;   // 再生開始前の待ち時間
    PlayButtonPresses playPresses;   // 再生ボタンの2回押しで「すぐに始める」
    bool videoWarmedUp = false;      // YouTube: カウントダウン中に一度だけ再生して、読み込みを済ませた
    CountdownOverlay countdownOverlay;
    enum class CountdownTarget { none, score, video, native };
    CountdownTarget shownCountdownTarget = CountdownTarget::none;
    int shownCountdownNumber = 0;
    juce::String shownCountdownCaption;
    bool waitingForSource = false;   // カウントダウンは終わったが、音源の準備がまだ (「読み込み中…」)
    bool sourceFailed = false;
    bool songEndNotified = false;
    SetlistBar setlistBar;
    juce::Rectangle<int> bottomBarArea;
    juce::Rectangle<int> timelinePanel;   // 再生バーの面 (作者のレイアウト: タブ譜の下の帯)
    // 保存したときの控え。プラグインの状態 (TONE3000 は数 MB) は JSON に入れず、別に持つ。
    // 1秒に30回比べるので、大きい文字を毎回作らないため (作者の報告: TONE3000 で応答しなくなった)
    juce::String savedSnapshot;
    // 「最後の練習日」(作者の指示 2026-12-16): 開いてから 30 秒たったら記録する。セットリストで開いたときは記録しない
    static constexpr double practiceRecordAfterMs = 30000.0;
    const double openedAtMs = juce::Time::getMillisecondCounterHiRes();
    bool practiceRecorded = false;
    // [0] = 今の音色、[1..] = プリセット 1・2・3。mutable: isDirty() の中で、同じ中身なら控えを差し替えて次から速く比べる
    mutable std::array<juce::String, 1 + Session::numToneSlots> savedPluginStates;
    // 控えと違うと分かった文字。場所だけでなく文字ごと持つ (持っている間は、その場所が別の文字に使い回されない)
    mutable std::array<juce::String, 1 + Session::numToneSlots> knownDifferentStates;

    TapTempo tapTempo;
    bool sourceReady = false;
    double requestedRate = 1.0, rateRequestedAtMs = 0.0;   // YouTube に頼んだ速度 (YouTube 側での変更を見分けるため)
    bool metronomeOn = false, wasPlaying = false;
    bool sidePanelVisible = true;
    int sidePanelWidthAtDragStart = 0;
    std::unique_ptr<juce::FileChooser> fileChooser;

    // BPM のスライダーをダブルクリックしたときに戻す値 (この曲に保存されている値)
    double savedBpm = 120.0;
    TempoOrigin savedTempoOrigin = TempoOrigin::manual;

    // 上部
    BackButton backButton { "一覧に戻る"_jp };   // 一覧に戻る (アプリ共通の戻る矢印。前の 7 割の大きさ。作者の指示)
    IconButton saveButton { Icons::save };     // 保存 (アイコン。作者の指示。未保存の変更があると右上に印)
    IconButton settingsButton { Icons::settings };   // 設定 (歯車の正方形のボタン。一覧画面と同じ。作者の指示)
    juce::Label titleLabel, statusLabel;
    // 曲名の右に「—」とアーティスト名 (作者のレイアウト)。「—」は別のラベルにして、左右の間隔を同じにする
    juce::Label artistDashLabel, artistLabel;

    // 左: タブ譜と再生位置
    juce::Label positionLabel;
    // 右のパネルの音源のカードの見出しの隣 (作者の指示 2026-12-16)。
    // 入れ替え (switch-arrows) はいつも、タブ譜を選ぶ (+) はカードがタブ譜を出しているとき (入れ替え中) だけ
    IconButton swapButton { Icons::switchArrows };
    IconButton scoreChooseButton { Icons::plus };
    RightClickableIconButton equalBarsButton { Icons::equalBars };   // 小節を同じ幅で並べる (|↔| のアイコン)。右クリックで 1 段の小節の数を選ぶ
    ScoreView scoreView;
    juce::TextButton emptyFileButton, emptyUrlButton;   // 音源もタブ譜も無いときの、真ん中の選ぶボタン
    // 「＋ タブ譜を選択」: 左の大きな枠がタブ譜で、タブ譜が無いときに真ん中に出す (音源も無いときは 3 つ並べる)
    IconButton emptyScoreButton { Icons::plus };
    TimelineView timeline;

    // 境目と、右のパネル
    SplitterBar splitter;
    juce::TextButton sidePanelButton;   // 右のパネルを隠す・出すタブ
    std::vector<juce::Rectangle<int>> sideCards;   // 右のパネルの区切り (paint で面を描く)

    SectionHeading sourceHeading { "音源"_jp }, toneHeading { "音色"_jp }, mixerHeading { "ミキサー"_jp },
                   offsetHeading { "テンポとずらし"_jp };
    PlaceholderView videoView;
    juce::Label sourceInfoLabel;        // 動画の真下: YouTube の URL (ダブルクリックで変更) か、音源のファイル名
    TrashButton sourceRemoveButton;     // 音源を外す
    juce::TextButton videoCollapseButton;   // 音源のカードをたたむ・広げる (▲ / ▼)
    LoadingOverlay loadingOverlay;          // 読み込み中の画面
    juce::TextButton chooseFileButton, pasteUrlButton;   // 音源がないとき
    std::array<juce::TextButton, 4> toneButtons;   // クリーン・歪み・TONE3000 (VST)・NAM (クランチは作者の指示で外した)
    juce::Label toneSummaryLabel;                  // NAM のモデルと IR の名前
    IconButton toneDetailButton { Icons::settings };   // 音色の設定 (NAM) を開く。音色の見出しの右の歯車
    static constexpr int pluginToneIndex = 2, namToneIndex = 3;

    // プリセット 1・2・3 (作者のレイアウト。機能はまだ。押すと「準備中」)
    juce::Label presetLabel;
    std::array<RightClickableButton, 3> presetButtons;   // 右クリックで「保存し直す」「空にする」

    // TONE3000 (VST3 プラグイン) のカード。TONE3000 を選んでいるときだけ、音色とミキサーの間に出す
    PluginToneCard pluginCard { engine };
    bool pluginStateChanged = false;   // プラグインのつまみを動かした (保存されていない)
    // タブ譜の編集 (.gp の音のフレット)。保存するときに .gp のファイルへ書き込む (GpScoreEdit)。タブ譜を読み直したら捨てる
    std::vector<GpScoreEdit::NoteEdit> scoreEdits;
    juce::String pluginBaselineState;  // 読み込んだとき・保存したときのプラグインのつまみの値 (比べる元。getParameterFingerprint)
    bool pluginScrollPending = false;  // 次に並べたとき、TONE3000 のカードの全体が見えるところまでスクロールする
    bool relayoutPending = false;      // 並べ直しを次のメッセージで行う予定がある
    int pluginStateCheckCountdown = 0;
    int dirtyCheckCountdown = 0;          // 未保存の印を見直すまでの回数 (timerCallback)
    std::optional<bool> shownDirty;       // 右上の印に出している「未保存」(まだ出していなければ空)

    // 右のパネルのうち、音源のカードより下 (音色・TONE3000・ミキサー・テンポ) はスクロールする
    // (TONE3000 の画面が入ると、縦に収まらないため。動画 (WebView) はスクロールさせない)
    ScrollArea sideScroll;
    CardColumn sideContent;
    juce::Label sourceGainLabel, guitarGainLabel, metronomeGainLabel;
    WheelSlider sourceGainSlider, guitarGainSlider, metronomeGainSlider;
    // ミュートは、スピーカーのアイコン (作者の画像 2026-12-25。ミュート中は斜線のスピーカー)
    MuteIconButton sourceMuteButton;   // 音源だけのミュート
    MuteIconButton guitarMuteButton;   // ギターのミュート (メトロノームには付けない。作者の指示)

    // タブ譜の音 (MIDI): 今のファイルの .gp のタブのトラックの音量とミュート (タブごと。最大 5 行)
    std::array<juce::Label, Session::maxTabs> tabMidiLabels;
    std::array<WheelSlider, Session::maxTabs> tabMidiSliders;
    std::array<MuteIconButton, Session::maxTabs> tabMidiMuteButtons;
    int tabRowsShown = 0;   // 並べたときのタブ譜の音の行の数 (変わったら並べ直す)
    juce::Label bpmLabel, scoreOffsetLabel, offsetLabel;
    WheelSlider bpmSlider;
    FixedTextButton tapButton;
    OffsetControl scoreOffsetControl, offsetControl;

    // 上部: チューナー
    IconButton tunerButton { Icons::tuner };   // チューナー (音叉のアイコン。作者の指示)
    RecordButton recordButton { engine, settings };   // 音叉の左の録音 (作者の指示 2027-01-02。練習画面だけ。フリー演奏では出さない)

    // PDF のタブ譜のとき、タブの右に出す: タブ譜が流れる速さ (ミキサーと同じ形のスライダー。作者の指示)
    juce::Label pdfSpeedLabel;
    WheelSlider pdfSpeedSlider;
    void updatePdfUi();

    // 下の帯の「速度」は音源の速度。音源が無い PDF のセッションでは使えない (薄くする。作者の指示)
    bool usesPracticeSpeed() const;
    double practiceRate() const;   // 使えないときは 1.0 (原速)
    void updateSpeedEnabled (double nowMs);

    // 下部: 再生操作。「再生／速度／メトロノーム／ループ」のグループに分け、それぞれに見出しを付ける
    SectionHeading playHeading { "再生"_jp }, speedHeading { "速度"_jp },
                   metronomeHeading { "メトロノーム"_jp }, loopHeading { "ループ"_jp };
    std::vector<juce::Rectangle<int>> bottomDividers;   // グループの区切り線・段の間の線 (paint で描く)
    // 右のパネルを隠したときの、ウィンドウの左右の余白 (左の大きな枠・再生バー・下の帯をそろえる)。
    // 右の余白の真ん中に、右のパネルを出す「<」を置く (作者の指示 2026-12-25)
    static constexpr int hiddenPanelMargin = 40;
    int bottomBarHeight = 84;          // 1段なら 84。狭いウィンドウでは2段にして高くする (作者の指示)
    bool bottomTwoRows = false;
    // 再生の操作は、作者が置いたアイコンで描く (Icons)
    IconButton toStartButton { Icons::toStart }, rewindButton { Icons::backward }, playButton { Icons::play }, forwardButton { Icons::forward };
    IconButton toEndButton { Icons::toEnd };   // 音源の最後 (終了位置があればそこ) へ (作者の指示)
    WheelSlider speedSlider;
    // メトロノームの 2 つのボタンはアイコン (作者の指示 2026-12-27): 曲に合わせる = メトロノーム + リンク、単体 = メトロノーム
    IconButton metronomeButton { Icons::metronomeSync };
    IconButton metronomeSoloButton { Icons::metronome };
    MetronomeDots metronomeDots;   // 拍子の数だけのドットで、今の拍を見せる
    std::unique_ptr<MetronomeBigWindow> bigMetronome;

    // メトロノームのミュート (ミキサーの行の右。作者の画像 2026-12-27)
    MuteIconButton metronomeMuteButton;
    void toggleMetronomeMute();
    void applyMetronomeGain();

    //==== フリー演奏 (isFreePlay) ====
    SectionHeading freeMetronomeHeading { "メトロノーム"_jp };
    IconButton freeMetronomeSwapButton { Icons::switchArrows };   // 大きなメトロノームを左の大きな枠に出す・戻す
    MetronomeDots freeBigDots;                                    // 左の大きな枠の大きなメトロノーム
    MeterInput freeMeterInput;                                    // 拍子の入力 (拍子・ドットを押すと、その下に浮かぶカード)
    void showFreeMeterInput (MetronomeDots& from);
    juce::Rectangle<int> freeMainArea;                            // 左の大きな枠
    bool freeBigMetronome = false;
    double freeSaveCheckedAtMs = 0.0;
    juce::String freeLastSeenSettings;                            // 1 秒前に見た設定 (動かしている間は保存しないため)
    void setUpFreePlay();
    void layoutFreeMetronomeCard (juce::Rectangle<int> card, int labelWidth, int labelIndent, int rowHeight);
    void hidePracticeOnlyComponents();                            // フリー演奏で使わない部品を隠す
    void toggleFreeBigMetronome();
    void openFreePluginView();                                    // VST の画面を左の大きな枠に出す
    // 変わっていれば free-play.json に保存する。waitUntilSettled: 1 秒前と同じ (動かし終えた) ときだけ保存する
    void saveFreePlayIfChanged (bool waitUntilSettled = false);
    void paintFreeMain (juce::Graphics& g);                       // 左の大きな枠 (プラグインの画面・大きなメトロノームが無いとき)   // ドットをクリックすると、画面の真ん中に大きく出す

    // メトロノームの開始位置 (動画モード)。「ここから開始」で今の位置にする。右クリックで解除
    RightClickableButton metronomeStartButton;
    bool isMetronomeStartActive() const;          // 開始位置を使うか (指定があり、動画モード)
    double getMetronomeOffsetSeconds() const;     // メトロノームの拍の起点 = 拍の位置 (+ 開始位置)
    void setMetronomeStartHere (double seconds = -1.0);   // seconds: その位置 (マイナスなら今の位置)
    void clearMetronomeStart();
    void updateMetronomeStart();                  // エンジンへの起点・ボタン・再生バーの目印を合わせる (タイマーから)

    // メトロノームの拍子を手で決める (作者の指示: .gp が無いとき。拍子のドットの右クリック)
    void showMeterMenu();
    void setMeter (int numerator, int denominator);
    MusicInfo::TimeSignature getManualMeter() const { return { session.meterNumerator, session.meterDenominator }; }

    // 音源の開始・終了位置 (作者の指示: 音源のカードの、リンクの下の2つのボタン。メトロノームの「ここから開始」と同じ動き)。
    // この間だけ再生する: 頭へ・カウントダウンからの再生は開始位置から、終了位置に来たら曲の終わりとして止まる
    RightClickableButton sourceStartButton, sourceEndButton;
    void setSourceRangeHere (bool start, double seconds = -1.0);   // seconds: その位置 (マイナスなら今の位置)
    void clearSourceRange (bool start);
    void updateSourceRangeButtons();

    // 音色の自動切り替え (作者の指示): 再生バーの右クリックで「現在位置から音色を変える」→ プリセットを選ぶ。
    // 再生中にその位置に来たら (移動したときも、その位置で効いているものに) 切り替える。再生バーに「↓番号」を出す
    void showToneChangeMenu (double clickedSeconds);
    void updateToneMarks();
    // BPM の変化 (作者の指示 2026-12-20)。動画モードで、BPM の変化があるときだけ使う
    bool usesBpmChanges() const;
    void updateBpmMarks();
    void askBpmChange (double position);   // 現在位置から BPM を変える (BPM を入れてもらう)
    void rebuildBpmTempoMap();             // BPM の変化から、メトロノームの拍の数え方 (TempoMap) を作り直す (変わったときだけ)
    TempoMap bpmTempoMap;                  // BPM の変化を拍の位置に直したもの (メトロノームの起点から数える)。
                                           // タブ譜モードでは、タブ譜のテンポの変化と合わせたもの (TempoMap::mergeTimedChanges)
    double tempoAt (double seconds) const; // その位置の今のテンポ (BPM。タブ譜のテンポの変化・再生バーの BPM の変化を入れる)

    // テンポの区間 (作者の指示 2026-12-21): BPM のつまみは、再生の針がいる区間の BPM を出し、動かすとその区間の BPM を変える。
    //   base: 曲の最初 (どの変化より前)。つまみの値そのもの (session.bpm。タブ譜のテンポの変化も同じ割合で変わる)
    //   timed: 再生バーに置いた BPM の変化 (session.bpmChanges[index])
    //   score: タブ譜 (.gp) に書かれたテンポの変化 (タブ譜モードだけ。session.scoreTempoEdits に beat で覚える)
    struct TempoSection { enum class Kind { base, timed, score } kind = Kind::base; int index = -1; double beat = 0.0; };
    TempoSection tempoSectionAt (double seconds) const;
    void setSectionBpm (double bpm);           // 針がいる区間の BPM を変える (BPM のつまみ・TAP から)
    void setBaseBpm (double bpm);              // 曲の最初の BPM (session.bpm) を変える
    void syncBpmSlider (double position);      // つまみの表示を、針がいる区間の BPM にする (触っていないとき)
    bool syncingBpmSlider = false;             // つまみの表示を合わせている最中 (区間の BPM を変えない)
    juce::String bpmTempoMapKey;           // 作ったときの BPM・起点・変化 (変わったか見る)
    int bpmTempoMapVersion = 0;
    void applyToneChanges (double position, bool playing);   // タイマーから
    int lastToneChangeIndex = -1;   // 最後に当てた切り替え (session.toneChanges の番号)
    // 自動の切り替えで変わった音色・プリセットは保存しない (作者の指示)。最初に自動で切り替える前の、
    // 自分で選んだ音色とプリセットを覚えておき、保存のときはこちらを書く。自分で音色・プリセットを選んだら捨てる
    std::optional<Session> toneBeforeAuto;
    Session sessionForDisk() const;   // ファイルに書く中身 (自動で変わった分を、自分で選んだものに戻す)
    double getPlayStart() const;                  // 再生の始まり (開始位置。無ければ 0)

    // VST の複数プリセット (作者の指示): プリセット 1・2・3 にそれぞれ別のプラグインを持たせ、全部読み込んでおいて、
    // 押したときは鳴らすプラグイン (エンジンのスロット) を切り替えるだけにする (作り直さないので速く、音が途切れない)。
    // プリセット p はスロット p-1 を使う。同時に2つ作れないプラグイン (Misha など) は1つを使い回し、設定だけを入れ替える
    std::array<int, AudioEngine::numPluginSlots> pluginSlotOwner { 0, 0, 0 };   // スロットの設定が、どのプリセットのものか (0 = プリセットでない)
    int pluginSlotForPreset (int preset) const;
    int directPluginSlot() const;              // プリセットを使っていないときに、VST を入れるスロット
    void setUpPluginSlots();                   // セッションを開いたとき: プリセットの VST を全部読み込む
    void activatePresetPlugin (int preset);    // そのプリセットの VST を鳴らす
    void chooseVstForPreset (int preset);
    // 選んだ VST を、プリセット 1 にして選ぶ (作者の指示)。読み込み中なら、読み込めたときに行う
    void adoptVstAsPreset1();
    bool adoptAsPreset1Pending = false;      // VST を選んでいるときに空のプリセット 2・3 を押した: VST を選んでもらう
    double getPlayEnd (double length) const;      // 再生の終わり (終了位置。無ければ長さ)
    bool hasSourceRange() const noexcept { return session.sourceStartMs > 0 || session.sourceEndMs > 0; }

    // タブ譜の開始位置 (「ここから流す」。タブ譜の上の「小節を同じ幅に」の左。作者のレイアウト)。
    // 再生バーで選んだ位置に、タブ譜の1小節目を合わせる。右クリックで解除
    RightClickableIconButton scoreStartButton { Icons::scoreStart };   // ピンのアイコン (作者の画像 2026-12-25)
    void setScoreStartHere();
    void clearScoreStart();
    // 「小節を同じ幅に」の入・切と 1 段の小節の数 (0 = 自動) を決め、覚えてタブ譜に送る
    void setEqualBars (bool equal, int barsPerRow);
    void updateScoreStartButton();                // ボタンの文字・押せるか (タイマーから)
    double sentMetronomeOffset = -1.0e9;
    void logMetronomeState (const juce::String& event);   // 動作ログに、メトロノームの状態を書く
    void toggleBigMetronome();
    void placeBigMetronome();
    juce::TextButton loopStartButton, loopEndButton;   // 「A:01:23」のように、決めた時刻も出す (作者の画像 2026-12-25)
    IconButton loopButton { Icons::loop };             // 繰り返す (ループのアイコン。オンでアクセントの色)

    std::unique_ptr<TunerPanel> tunerPanel;
    std::unique_ptr<ToneDetailPanel> tonePanel;
    DimOverlay dimOverlay;   // チューナー・音色の設定の後ろを暗くする
};
