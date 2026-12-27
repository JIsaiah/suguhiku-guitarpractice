#include "MainComponent.h"
#include "AppDialog.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include "../Text.h"
#include "../Audio/PluginLocator.h"
#include "../Library/SessionRisk.h"
#include "SessionListScreen.h"
#include "SessionScreen.h"
#include "SessionSetupScreen.h"
#include "SettingsPanel.h"
#include "PracticeViews.h"
#include "DebugLogPanel.h"
#include "../Theme/Dev/MetalLogoTuner.h"
#include "../TimingLog.h"
#include "../AppLog.h"
#include "../Library/FreePlayStore.h"
#include "TunerPanel.h"

MainComponent::MainComponent (AudioEngine& e, SessionLibrary& l, SetlistStore& sl, ThemeManager& t, AppSettings& a)
    : engine (e), library (l), store (l.getStore()), setlistStore (sl), theme (t), settings (a)
{
    addChildComponent (youtubePlayer);
    addChildComponent (scoreViewer);
    addChildComponent (offlineToast);
    network.addChangeListener (this);

    youtubePlayer.onApiReady = [this]
    {
        if (listShownAtMs > 0.0)
            TimingLog::mark ("2. 一覧の表示 → WebView (YouTube) の準備完了"_jp, listShownAtMs);
        refocusListAfterStartup();
    };

    // アプリの中に重ねた画面 (確認・入力・設定) を開いた・閉じたら、練習画面のタブ譜・動画・プラグインの画面を隠す・出す
    // (それらは Windows の別の窓として、アプリの部品の上に描かれるため)
    AppOverlay::onOpenCountChanged = [this]
    {
        if (auto* screen = dynamic_cast<SessionScreen*> (currentScreen.get()))
            screen->refreshNativeViews();
        if (auto* list = dynamic_cast<SessionListScreen*> (currentScreen.get()))
            list->refreshNativeViews();   // フリー演奏の VST の画面
    };

    setSize (1280, 800);
    showList();
}

void MainComponent::paintOverChildren (juce::Graphics& g)
{
    // 練習画面以外 (一覧・新規作成・その上の設定など) は、左下に今のアプリのバージョンを小さく出す (作者の指示)。
    // 「読み込み中…」を出している間は出さない (幕の上に浮いて見えるため)
    if (dynamic_cast<SessionScreen*> (currentScreen.get()) == nullptr && loadingPopup == nullptr)
    {
        g.setColour (getLookAndFeel().findColour (ThemeColourIds::textMuted));
        g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::caption)));
        g.drawText ("v" + juce::String (JUCE_APPLICATION_VERSION_STRING),
                    getLocalBounds().removeFromBottom (20).removeFromLeft (120).withTrimmedLeft (8),
                    juce::Justification::centredLeft, false);
    }

    // つながっていない間、ウィンドウのいちばん右上に小さなアイコン (どの画面でも)
    if (! NetworkMonitor::isOnline())
        Icons::draw (g, Icons::offline, offlineIconBounds().toFloat(), getLookAndFeel().findColour (ThemeColourIds::textMuted));

    if (! pendingPaintMark.has_value())
        return;

    const auto mark = *pendingPaintMark;
    pendingPaintMark.reset();
    TimingLog::mark (mark.label, mark.startMs);

    if (mark.isFirstList)
    {
        // 一覧を表示した直後に、裏で WebView を準備する (描画を待たせないよう、次のメッセージで)
        listShownAtMs = TimingLog::now();
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
        {
            if (safe != nullptr)
            {
                safe->youtubePlayer.prepare();
                safe->scoreViewer.prepare();
                // オーディオデバイスを開く (WebView は別のプロセスで準備が進むので、その間に)
                if (safe->onFirstListShown != nullptr)
                    safe->onFirstListShown();
                safe->refocusListAfterStartup();
            }
        });

        // WebView は少し後で (別のプロセスとして) でき上がり、そのときにキー入力を取ることがあるので、少し待ってからも戻す
        for (const auto delayMs : { 500, 1500 })
            juce::Timer::callAfterDelay (delayMs, [safe = juce::Component::SafePointer (this)]
            {
                if (safe != nullptr)
                    safe->refocusListAfterStartup();
            });
    }
}

MainComponent::~MainComponent()
{
    // 画面を先に消す。練習画面のデストラクタは、YouTube のプレイヤーやタブ譜の WebView (このクラスのメンバー) を使って
    // 後片付けをする。メンバーは宣言と逆の順に消えるので、何もしないとプレイヤーが先に消え、
    // アプリを閉じるときに落ちる (クラッシュダンプで確認)
    AppOverlay::onOpenCountChanged = nullptr;
    network.removeChangeListener (this);
    loadingPopup = nullptr;
    currentScreen.reset();
}

void MainComponent::refocusListAfterStartup()
{
    // 一覧を出していて、このアプリが前にあるときだけ (ほかのアプリを使っているときに、キー入力を奪わない)。
    // 重ねた画面 (設定など) を開いているときは、そちらの入力欄などを使っているので触らない
    if (dynamic_cast<SessionListScreen*> (currentScreen.get()) == nullptr || loadingPopup != nullptr
        || AppOverlay::getNumOpen() > 0 || ! juce::Process::isForegroundProcess())
        return;

    if (auto* focused = juce::Component::getCurrentlyFocusedComponent(); focused != nullptr && focused != currentScreen.get())
        return;   // 一覧の中の部品 (入力欄など) や、ほかの部品を使っている

    currentScreen->grabKeyboardFocus();   // WebView にキー入力を取られていれば、ウィンドウごと取り戻す
}

void MainComponent::resized()
{
    if (currentScreen != nullptr)
        currentScreen->setBounds (getLocalBounds());
    if (loadingPopup != nullptr)
        loadingPopup->setBounds (getLocalBounds());
    offlineToast.place (getLocalBounds());
}

// 右上のアイコン: 練習画面の設定の歯車より上の、角の小さな場所 (ほかの部品に重ならない)
juce::Rectangle<int> MainComponent::offlineIconBounds() const
{
    constexpr int size = 14, inset = 5;
    return { getWidth() - inset - size, inset, size, size };
}

// つながった・切れた (NetworkMonitor のスレッドから、メッセージスレッドで呼ばれる)
void MainComponent::changeListenerCallback (juce::ChangeBroadcaster*)
{
    const auto online = NetworkMonitor::isOnline();
    AppLog::write (online ? "ネット: つながった"_jp : "ネット: つながっていない"_jp);
    if (online)
        offlineToast.dismiss();
    else
        offlineToast.show();
    repaint (offlineIconBounds());
}

//==============================================================================
void MainComponent::showList()
{
    auto screen = std::make_unique<SessionListScreen> (library, setlistStore, theme, settings);

    screen->onNewSession = [this] { showSetup(); };   // 一覧の上に重ねるポップアップ (画面は切り替えない)
    screen->onOpenSettings = [this] { openSettings(); };
    // ここでは読むだけ。最後に開いた日時は、確かめて開くと決めてから記録する (openSessionLater)
    screen->onOpenSession = [this] (const juce::String& id)
    {
        openSessionLater ([id] (MainComponent& m) { return m.store.load (id); });
    };
    screen->onOpenSessionById = [this] (const juce::String& sessionId)
    {
        openSessionLater ([sessionId] (MainComponent& m) { return m.library.load (sessionId); });
    };
    screen->onPlaySetlist = [this] (const juce::String& setlistId, int entryIndex)
    {
        // 「通しで再生」「この曲から通しで再生」: 1曲目は開くだけで、再生は自分で始める (作者の指示)。
        // 2曲目からは自動で送る
        setlistAutoAdvance = true;
        setlistCarryOver.reset();   // 1曲目は、そのセッションの開き方のまま
        openSetlistEntryLater (setlistId, entryIndex, -1.0);
    };

    // フリー演奏のタブ (作者の指示 2026-12-27): 音源・タブ譜の無い練習画面を、一覧のタブの中に置く。
    // 設定は free-play.json (FreePlayStore)。ギターの音は、このタブを出している間だけ出す
    screen->createFreePlay = [this]
    {
        return std::make_unique<SessionScreen> (engine, store, theme, settings, youtubePlayer, scoreViewer,
                                                FreePlayStore::load(), SessionOpenContext::forFreePlay());
    };
    screen->onFreePlayShown = [this] (bool shown) { engine.setGuitarMonitoring (shown); };
    // チューナー (練習画面以外でも出す。作者の指示 2026-12-27)
    screen->createTuner = [this] { return std::make_unique<TunerPanel> (engine); };

    auto* listScreen = screen.get();
    setScreen (std::move (screen));
    listScreen->showTab (listScreen->getCurrentTab());   // 最後に開いていたのがフリー演奏なら、ここで作る (上の作り方を渡したあと)

    if (! firstListShown)
    {
        firstListShown = true;
        pendingPaintMark = PendingMark { "1. 起動 → 一覧の表示"_jp, TimingLog::processStart(), true };

        // アプリを起動したら、いちばん上のセッションにキーボード操作の枠を出しておく (作者の指示: すぐ Enter で開けるように)
        listScreen->showNavigationOnFirstSession();
    }
}

void MainComponent::openSessionLater (std::function<std::optional<Session> (MainComponent&)> load)
{
    const auto clickedAt = TimingLog::now();
    navigateWithLoadingPopup ([load = std::move (load), clickedAt] (MainComponent& m)
    {
        auto session = load (m);
        if (! session.has_value())
        {
            m.hideLoadingPopup();
            AppDialog::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon,
                                                    "開けませんでした"_jp,
                                                    "セッションファイルが壊れているか、見つかりません。"_jp);
            return;
        }

        // 人から受け取ったセッションなら、危ないものを確かめてから開く (セキュリティ。SessionRisk.h)
        m.checkBeforeOpening (std::move (*session), [mp = &m, clickedAt] (Session s)
        {
            // 最後に練習した日時は、ここでは記録しない。練習画面を 30 秒以上開いていたら、練習画面が記録する
            // (作者の指示 2026-12-16: 1 秒開いただけで「最後の練習日」が変わらないように。SessionScreen::recordPracticeIfLongEnough)
            mp->showSession (std::move (s));
            mp->pendingPaintMark = PendingMark { "3. 開く → 練習画面の表示"_jp, clickedAt, false };
            mp->sessionOpenedAtMs = clickedAt;
        });
    });
}

// この PC で保存していないセッション (人から受け取った・アプリの外で書き換えた) に、危ないもの (プラグイン・ネットワークの場所・
// プラグインの状態) があれば、開く前に聞く (セキュリティ。SessionTrust.h・SessionRisk.h)。
// この PC のセッションや、危ないものが無いセッションは、聞かずに proceed を呼ぶ。「開かない」なら何もしない (今の画面のまま)
void MainComponent::checkBeforeOpening (Session session, std::function<void (Session)> proceed)
{
    if (session.id.isEmpty() || store.isFromThisPc (session.id))
    {
        proceed (std::move (session));
        return;
    }

    const auto folders = PluginLocator::getVst3Folders();
    const auto risks = SessionRisk::collect (session, folders);
    if (risks.empty())
    {
        proceed (std::move (session));
        return;
    }

    hideLoadingPopup();   // 確かめるダイアログを出すので、読み込み中のポップアップは消す

    const auto title = session.title.isNotEmpty() ? session.title : "(無題)"_jp;
    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::WarningIcon)
                       .withTitle ("人から受け取ったセッションです"_jp)
                       .withMessage ("「"_jp + title + "」は、このパソコンで保存したセッションではありません"
                                     " (人から受け取った、またはアプリの外で書き換えたファイル)。次のものが含まれています。\n\n"_jp
                                     + SessionRisk::describe (risks)
                                     + "\n\n「安全に開く」: これらを外して開きます。外したものは、あとで自分で選び直せます。\n"
                                       "「信頼して開く」: このまま開きます。作った人を信頼できるときだけ選んでください。"_jp)
                       .withButton ("安全に開く"_jp)
                       .withButton ("信頼して開く"_jp)
                       .withButton ("開かない"_jp)
                       .withAssociatedComponent (this);

    // 3ボタンの戻り値: 1番目 = 1、2番目 = 2、3番目 = 0
    AppDialog::showAsync (options, [safe = juce::Component::SafePointer (this), session, folders,
                                            proceed = std::move (proceed)] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        if (result == 1)
        {
            auto cleaned = session;
            SessionRisk::makeSafe (cleaned, folders);   // ファイルは、保存するまで変わらない
            proceed (std::move (cleaned));
            return;
        }

        safe->store.trustSession (session.id);   // 次からは聞かない
        proceed (session);
    });
}

void MainComponent::openSetlistEntryLater (const juce::String& setlistId, int entryIndex, double startDelaySeconds)
{
    // セットリストから開く: 速度・ループはエントリの専用設定、それ以外はセッションの設定 (setlist-mode.md 3.5、3.6)
    const auto clickedAt = TimingLog::now();
    navigateWithLoadingPopup ([setlistId, entryIndex, startDelaySeconds, clickedAt] (MainComponent& m)
    {
        const auto setlist = m.setlistStore.load (setlistId);
        if (setlist.has_value() && juce::isPositiveAndBelow (entryIndex, (int) setlist->entries.size()))
        {
            const auto& entry = setlist->entries[(size_t) entryIndex];
            // セットリストで弾いた曲は「最後の練習日」にしない (作者の指示: 一覧の表示順に影響させない)。
            // そのため、開いた日時を記録する openForPractice ではなく、読むだけの load を使う
            if (auto session = m.library.load (entry.sessionId))
            {
                // 人から受け取ったセッションなら、危ないものを確かめてから開く (セキュリティ。「開かない」なら今の画面のまま)
                m.checkBeforeOpening (std::move (*session),
                                      [mp = &m, setlistId, entry, startDelaySeconds, clickedAt] (Session checked)
                {
                    auto& m2 = *mp;

                    // 通し再生なので、ループ (くり返し) は外して開く (作者の指示)
                    PlaybackSettingsResolver resolver (entry.overrides);
                    auto working = resolver.makeWorkingCopy (checked, true);
                    m2.showSession (std::move (working), SessionOpenContext::forSetlist (setlistId, entry.entryId), std::move (resolver));

                    // 次の曲は、待っている間に読み込む (読み込みが間に合わなければ「読み込み中…」のあとに始まる)
                    if (auto* screen = dynamic_cast<SessionScreen*> (m2.currentScreen.get()))
                    {
                        m2.connectSetlist (*screen, setlistId, entry.entryId);

                        // 前の曲のメトロノーム・右のパネルの状態を引き継ぐ (曲間でも保つ。作者の指示)
                        if (m2.setlistCarryOver.has_value())
                            screen->applySetlistCarryOver (*m2.setlistCarryOver);
                        m2.setlistCarryOver.reset();

                        if (startDelaySeconds >= 0.0)
                            screen->startAutomatically (startDelaySeconds);
                    }

                    m2.pendingPaintMark = PendingMark { "3. 開く → 練習画面の表示"_jp, clickedAt, false };
                    m2.sessionOpenedAtMs = clickedAt;
                });
                return;
            }
        }

        m.hideLoadingPopup();
        AppDialog::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon,
                                                "開けませんでした"_jp,
                                                "セットリストか、その曲のセッションが見つかりません。"_jp);
    });
}

std::optional<SetlistPlayer> MainComponent::makeSetlistPlayer (const juce::String& setlistId, const juce::String& entryId)
{
    // 練習中にセットリストが変わっていてもよいように、毎回ファイルから作る
    auto setlist = setlistStore.load (setlistId);
    if (! setlist.has_value())
        return std::nullopt;

    return SetlistPlayer (std::move (*setlist), [this] (const juce::String& id) { return library.contains (id); }, entryId);
}

void MainComponent::connectSetlist (SessionScreen& screen, const juce::String& setlistId, const juce::String& entryId)
{
    const auto safe = juce::Component::SafePointer<SessionScreen> (&screen);

    const auto refreshInfo = [this, safe, setlistId, entryId]
    {
        auto player = makeSetlistPlayer (setlistId, entryId);
        if (safe == nullptr || ! player.has_value())
            return;

        SetlistBar::Info info;
        info.setlistName = player->getSetlist().name;
        info.position = player->getCurrentIndex() + 1;
        info.count = player->getNumEntries();
        if (const auto* next = player->getNext())
        {
            const auto title = library.getTitle (next->sessionId);
            info.nextTitle = title.isNotEmpty() ? title : "(無題)"_jp;
        }
        info.hasPrevious = player->hasPrevious();
        info.hasNext = player->hasNext();
        info.autoAdvance = setlistAutoAdvance;
        safe->setSetlistInfo (info);
    };
    refreshInfo();

    // 次・前の曲へ。今の曲の変更は保存してから移る
    const auto moveTo = [this, safe, setlistId] (int index, double delaySeconds)
    {
        if (safe != nullptr)
        {
            setlistCarryOver = safe->getSetlistCarryOver();   // 画面を消す前に、引き継ぐ状態を取っておく
            safe->stopForSetlist();
            safe->saveChangesQuietly();
        }
        openSetlistEntryLater (setlistId, index, delaySeconds);
    };

    // 曲が終わった: 曲間の待ち時間のあとに次の曲。最後の曲なら終わり (setlist-mode.md 7.1、7.4)
    screen.onSongFinished = [this, safe, setlistId, entryId, moveTo]
    {
        auto player = makeSetlistPlayer (setlistId, entryId);
        if (safe == nullptr || ! player.has_value() || ! setlistAutoAdvance)
            return;

        const auto next = player->findNext();
        if (next < 0)
            safe->showSetlistEnd();
        else
            moveTo (next, settings.getSongGapSeconds());
    };

    // 手で次・前へ移ったときも、自動送りと同じ待ち時間 (作者の指示でひとつにした)
    screen.onSetlistNext = [this, setlistId, entryId, moveTo]
    {
        if (auto player = makeSetlistPlayer (setlistId, entryId); player.has_value() && player->hasNext())
        {
            setlistAutoAdvance = true;
            moveTo (player->findNext(), settings.getSongGapSeconds());
        }
    };
    screen.onSetlistPrevious = [this, setlistId, entryId, moveTo]
    {
        if (auto player = makeSetlistPlayer (setlistId, entryId); player.has_value() && player->hasPrevious())
        {
            setlistAutoAdvance = true;
            moveTo (player->findPrevious(), settings.getSongGapSeconds());
        }
    };

    // 「通し再生を止める」: 今の曲を止め、曲が終わっても次へ進まない。「再開」で今の曲から始め直す
    screen.onSetlistAutoAdvanceToggled = [this, safe, refreshInfo] (bool resume)
    {
        setlistAutoAdvance = resume;
        if (safe != nullptr)
        {
            if (resume)
                safe->startAutomatically (settings.getSongGapSeconds());
            else
                safe->stopForSetlist();
        }
        refreshInfo();
    };
}

// 新しいセッション: 一覧の上に重ねるポップアップ (作者の指示: 新しい画面にせず、曲の詳細の編集と同じような形)。
// 戻る矢印・キャンセル・Esc・後ろのクリックで閉じる。「練習を始める」で閉じて、練習画面へ
void MainComponent::showSetup()
{
    auto* setup = new SessionSetupScreen (scoreViewer);   // タブ譜のテンポなどを読むのに使う (画面には出さない)
    setup->setSize (SessionSetupScreen::preferredWidth, SessionSetupScreen::preferredHeight);
    auto* overlay = new AppPanelOverlay ("新しいセッション"_jp, setup,
                                         SessionSetupScreen::preferredWidth, SessionSetupScreen::preferredHeight);
    const juce::Component::SafePointer<AppPanelOverlay> safeOverlay (overlay);

    setup->onCancel = [safeOverlay] { if (safeOverlay != nullptr) safeOverlay->close(); };
    setup->onStart = [this, safeOverlay] (Session session)
    {
        if (safeOverlay != nullptr)
            safeOverlay->close();

        navigate ([session] (MainComponent& m) mutable
        {
            // 一覧でフォルダを選んでいたら、そのフォルダに入れる (戻ったときに、作ったセッションが見えるように)
            if (const auto filter = m.settings.getSessionFolderFilter(); filter.startsWith ("folder:"))
                session.folder = filter.fromFirstOccurrenceOf ("folder:", false, false);

            // 作った時点で保存し、一覧に出るようにする。最後に練習した日時は、練習画面を 30 秒開いていたら記録する
            // (まだ無いあいだ、一覧は保存した日時で並べるので、作ったセッションは上に出る)
            if (! m.store.save (session))
                AppDialog::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon,
                                                        "保存できませんでした"_jp,
                                                        m.store.getDirectory().getFullPathName());
            m.showSession (std::move (session));
        });
    };

    overlay->showOver (this);   // 閉じると消える
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<SessionSetupScreen> (setup)]
    {
        if (safe != nullptr)
            safe->focusTitle();
    });
}

void MainComponent::showSession (Session session, SessionOpenContext context, PlaybackSettingsResolver resolver)
{
    // 前の画面を先に消す。練習画面から練習画面へ移るとき (セットリストの次の曲)、
    // 前の画面の後片付け (音源を外す、YouTube の動画を外す) が、新しい画面の読み込みを消してしまうため
    currentScreen.reset();

    auto screen = std::make_unique<SessionScreen> (engine, store, theme, settings, youtubePlayer, scoreViewer, std::move (session),
                                                   context, std::move (resolver));

    // 一覧から開いたときは、準備ができるまで、練習画面の代わりに一覧の写しと「読み込み中…」を出す
    if (listSnapshot.isValid())
        screen->setLoadingBackground (listSnapshot);
    listSnapshot = {};

    if (context.isSetlist())
    {
        // エントリの専用設定 (速度・ループ) をセットリストのファイルに書く。
        // 練習中にセットリストが変わっていてもよいように、毎回読み直してから書く
        screen->onSaveOverrides = [this, context] (const SetlistEntry::Overrides& overrides)
        {
            auto setlist = setlistStore.load (context.setlistId);
            if (! setlist.has_value())
                return false;

            auto* entry = setlist->findEntry (context.entryId);
            if (entry == nullptr)
                return false;

            entry->overrides = overrides;
            return setlistStore.save (*setlist);
        };
    }

    screen->onBackToList = [this] { navigate ([] (MainComponent& m) { m.showList(); }); };
    screen->onOpenSettings = [this] { openSettings(); };
    screen->onVideoReady = [this]
    {
        if (sessionOpenedAtMs > 0.0)
            TimingLog::mark ("3b. 開く → YouTube の動画を再生できる状態"_jp, sessionOpenedAtMs);
        sessionOpenedAtMs = 0.0;
    };

    setScreen (std::move (screen));
}

void MainComponent::openSettings()
{
    // 上: 一般 (テーマ、戻る・進むの秒数、ホイールの量)、下: 詳細設定 (オーディオ)。
    // アプリの中に重ねて出す (作者の指示: 別のウィンドウで開かない。AppPanelOverlay)
    // 設定画面は縦に長いので、スクロールできる枠に入れる
    auto* panel = new SettingsPanel (settings, theme, engine.getDeviceManager());
    panel->onOpenLogoTuner = [this] { openLogoTuner(); };
    panel->onOpenDebugLog = [this] { openDebugLog(); };

    auto* viewport = new juce::Viewport();
    viewport->setViewedComponent (panel, true);
    viewport->setScrollBarsShown (true, false);
    viewport->setSize (panel->getWidth() + viewport->getScrollBarThickness(), juce::jmin (panel->getHeight(), 760));
    auto* overlay = new AppPanelOverlay ("設定"_jp, viewport, viewport->getWidth(), viewport->getHeight());
    overlay->showOver (this);   // 閉じると消える
}

void MainComponent::openDebugLog()
{
    // 設定画面と同じく、アプリの中に重ねて出す (閉じると消える)。設定画面の上に重なる
    auto* panel = new DebugLogPanel();
    auto* overlay = new AppPanelOverlay ("動作ログ・クラッシュの記録"_jp, panel, juce::jmax (700, panel->getWidth()), juce::jmax (500, panel->getHeight()));
    overlay->showOver (this);
}

void MainComponent::openLogoTuner()
{
    if (logoTuner == nullptr)
        logoTuner = std::make_unique<MetalLogoTunerWindow> (theme);

    logoTuner->setVisible (true);
    logoTuner->toFront (true);
}

//==============================================================================
void MainComponent::navigate (std::function<void (MainComponent&)> action)
{
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this), action = std::move (action)]
    {
        if (safe != nullptr)
            action (*safe);
    });
}

void MainComponent::navigateWithLoadingPopup (std::function<void (MainComponent&)> action)
{
    if (dynamic_cast<SessionListScreen*> (currentScreen.get()) == nullptr || ! isShowing())
    {
        navigate (std::move (action));
        return;
    }

    // 一覧の写しを取っておく (練習画面の準備ができるまで、練習画面の代わりに後ろに出す)。画面の倍率で取り、ぼやけないように
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds());
    listSnapshot = currentScreen->createComponentSnapshot (currentScreen->getLocalBounds(), true,
                                                           display != nullptr ? (float) display->scale : 1.0f);

    if (loadingPopup == nullptr)
    {
        loadingPopup = std::make_unique<LoadingOverlay>();
        addAndMakeVisible (*loadingPopup);
    }
    loadingPopup->setBounds (getLocalBounds());
    loadingPopup->toFront (false);
    loadingPopup->grabKeyboardFocus();   // 読み込み中の Enter・矢印を受け取って捨てる (もう一度開かないように)
    loadingPopup->repaint();

    // 描き終えたら (次のメッセージで) 始める。描かれないとき (最小化しているなど) のため、少し待っても始める。どちらか一度だけ
    auto started = std::make_shared<bool> (false);
    auto start = [safe = juce::Component::SafePointer (this), action = std::move (action), started]
    {
        if (std::exchange (*started, true) || safe == nullptr)
            return;
        action (*safe);
    };
    loadingPopup->onPainted = [start] { juce::MessageManager::callAsync (start); };
    juce::Timer::callAfterDelay (300, start);
}

void MainComponent::hideLoadingPopup()
{
    listSnapshot = {};
    if (loadingPopup == nullptr)
        return;

    loadingPopup = nullptr;
    if (currentScreen != nullptr && currentScreen->isShowing())
        currentScreen->grabKeyboardFocus();
}

void MainComponent::setScreen (std::unique_ptr<juce::Component> screen)
{
    // 次の画面が出るので、一覧で出した「読み込み中…」は消す (練習画面は、一覧の写しの上に同じポップアップを自分で出す)
    loadingPopup = nullptr;
    listSnapshot = {};

    currentScreen = std::move (screen);   // 古い画面は、ここで消える

    // ギターの音は、練習画面だけで出す (作者の指示)。古い画面が消えたあとに決める
    // (練習画面のコンストラクタ・デストラクタで切り替えると、新しい画面を作ってから古い画面を消す順番のため、
    //  古い画面のデストラクタが、新しい画面で出した音を止めてしまう)
    // 一覧でも、フリー演奏のタブを出しているときは出す (作者の指示 2026-12-27)
    const auto* list = dynamic_cast<SessionListScreen*> (currentScreen.get());
    engine.setGuitarMonitoring (dynamic_cast<SessionScreen*> (currentScreen.get()) != nullptr
                                || (list != nullptr && list->isFreePlayShown()));

    AppLog::write (dynamic_cast<SessionScreen*> (currentScreen.get()) != nullptr      ? "画面: 練習画面"_jp
                   : dynamic_cast<SessionListScreen*> (currentScreen.get()) != nullptr ? "画面: 一覧"_jp
                                                                                       : "画面: 新規作成"_jp);

    addAndMakeVisible (*currentScreen);
    currentScreen->setBounds (getLocalBounds());
    if (offlineToast.isVisible())
        offlineToast.toFront (false);   // 通知は画面より手前

    if (currentScreen->isShowing())
        currentScreen->grabKeyboardFocus();
}
