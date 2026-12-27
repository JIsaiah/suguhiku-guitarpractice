#include "SessionListScreen.h"
#include "AppDialog.h"
#include "../Text.h"
#include "../TimingLog.h"
#include "SessionScreen.h"
#include "TunerPanel.h"
#include "PracticeViews.h"

namespace
{
    constexpr int tabRadioGroup = 0x5e7;
    constexpr int pickerWidth = 380;
}

SessionListScreen::SessionListScreen (SessionLibrary& l, SetlistStore& sl, ThemeManager& t, AppSettings& a)
    : library (l), store (l.getStore()), setlistStore (sl), theme (t), settings (a),
      sessionsTab (t), setlistsTab (t), freeTab (t),
      setlistPanel (l, sl, t, a)
{
    // キーボード操作 (矢印・Enter) をこの画面で受け取る。マウスを押したら枠を消す (SessionListNavigation.cpp)
    setWantsKeyboardFocus (true);
    addMouseListener (&navMouseWatcher, true);
    keepKeyboardFocus();

    // タブ (setlist-mode.md 4.1)。最後に開いていたタブを覚えておく
    sessionsTab.setFixedText (FixedTextId::Sessions, "セッション"_jp);
    setlistsTab.setFixedText (FixedTextId::Setlists, "セットリスト"_jp);
    freeTab.setFixedText (FixedTextId::FreePlay, "フリー演奏"_jp);
    for (auto* tab : { &sessionsTab, &setlistsTab, &freeTab })
    {
        tab->setClickingTogglesState (true);
        tab->setRadioGroupId (tabRadioGroup);
        tab->getProperties().set ("segmentedTab", true);   // 1本の帯にした見た目 (LookAndFeel が描き分ける)
        addAndMakeVisible (tab);
    }
    sessionsTab.onClick = [this] { if (sessionsTab.getToggleState()) showTab (Tab::sessions); };
    setlistsTab.onClick = [this] { if (setlistsTab.getToggleState()) showTab (Tab::setlists); };
    freeTab.onClick = [this] { if (freeTab.getToggleState()) showTab (Tab::free); };

    // 並び替え (最後に選んだものを覚えておく)
    sortKey = SessionSort::fromString (settings.getSessionSortKey());
    sortAscending = settings.getSessionSortAscending();

    listBox.setRowHeight (48);
    listBox.setTooltip ("星をクリックで難易度。右クリックで詳細の編集・フォルダに移動"_jp);
    addAndMakeVisible (listBox);

    // フォルダ (左の列)。最後に選んでいたフォルダを覚えておく
    folderFilter = settings.getSessionFolderFilter();
    folderList.onSelect = [this] (const juce::String& key)
    {
        folderFilter = key;
        settings.setSessionFolderFilter (key);
        applyFolderFilter (false);
    };
    folderList.onNewFolder = [this] { createFolder(); };
    folderList.onRename = [this] (const juce::String& name) { renameFolder (name); };
    folderList.onDelete = [this] (const juce::String& name) { deleteFolder (name); };
    addAndMakeVisible (folderList);

    // フォルダーの枠の幅 (枠の間をドラッグ。離したら設定に覚える)
    folderPanelFraction = juce::jlimit (minFolderFraction, maxFolderFraction, settings.getFolderPanelFraction());
    folderResizer.onDragStart = [this] { folderDragStartWidth = folderList.getWidth(); };
    folderResizer.onDrag = [this] (int deltaX)
    {
        if (folderPanelsWidth <= 0)
            return;
        folderPanelFraction = juce::jlimit (minFolderFraction, maxFolderFraction,
                                            (double) (folderDragStartWidth + deltaX) / (double) folderPanelsWidth);
        resized();
        repaint();
    };
    folderResizer.onDragEnd = [this] { settings.setFolderPanelFraction (folderPanelFraction); };
    addAndMakeVisible (folderResizer);

    newButton.setTooltip ("新しいセッション"_jp);   // 「＋」のアイコン (作者のアイコン)
    settingsButton.setTooltip ("設定"_jp);
    settingsButton.setIconScale (0.5f);
    settingsButton.setFrameless (true);   // 作者のレイアウト: 歯車は枠なし

    newButton.onClick = [this] { if (onNewSession != nullptr) onNewSession(); };
    // 「＋」は一覧の上に重ねる。ふだんは 60% の濃さ、マウスを乗せると 100% (作者の指示)
    newButton.setAlpha (0.6f);
    newButton.onStateChange = [this] { newButton.setAlpha (newButton.isOver() || newButton.isDown() ? 1.0f : 0.6f); };
    settingsButton.onClick = [this] { if (onOpenSettings != nullptr) onOpenSettings(); };

    // チューナー (作者の画像 2026-12-27: 帯の右、歯車の左に音叉)
    tunerButton.setTooltip ("チューナー"_jp);
    tunerButton.setIconScale (0.5f);
    tunerButton.setFrameless (true);
    tunerButton.onClick = [this] { toggleTuner(); };

    for (auto* button : std::initializer_list<juce::Button*> { &newButton, &settingsButton, &tunerButton })
        addAndMakeVisible (button);

    theme.addChangeListener (this);

    // セットリストのタブ
    setlistPanel.onPlay = [this] (const juce::String& setlistId, int index)
    {
        if (onPlaySetlist != nullptr)
            onPlaySetlist (setlistId, index);
    };
    setlistPanel.onOpenSession = [this] (const juce::String& sessionId)
    {
        if (onOpenSessionById != nullptr)
            onOpenSessionById (sessionId);
    };
    setlistPanel.onRequestAdd = [this] (SetlistCard* card) { showPicker (card); };
    addChildComponent (setlistPanel);

    picker.onAdd = [this] (const juce::String& sessionId)
    {
        if (auto* card = setlistPanel.findCard (pickerTargetId))
            card->addSession (sessionId);
    };
    picker.onClose = [this] { showPicker (nullptr); };
    addChildComponent (picker);

    refresh();
    const auto savedTab = settings.getLibraryTab();
    showTab (savedTab == (int) Tab::setlists ? Tab::setlists : savedTab == (int) Tab::free ? Tab::free : Tab::sessions);
}

SessionListScreen::~SessionListScreen()
{
    tunerPanel = nullptr;   // チューナーは入力を読むのをやめる
    freePlay = nullptr;     // フリー演奏の設定は、消すときに保存される
    removeMouseListener (&navMouseWatcher);
    theme.removeChangeListener (this);
}

void SessionListScreen::changeListenerCallback (juce::ChangeBroadcaster*)
{
    updateTabTextColours();   // テーマが変わったら、タブの文字の色を取り直す
    // 設定画面でテーマを変えたときに、見出しや枠の色を描き直す
    repaint();
}

void SessionListScreen::showTab (Tab tab)
{
    currentTab = tab;
    settings.setLibraryTab ((int) tab);

    const auto sessions = tab == Tab::sessions;
    const auto free = tab == Tab::free;
    sessionsTab.setToggleState (sessions, juce::dontSendNotification);
    setlistsTab.setToggleState (tab == Tab::setlists, juce::dontSendNotification);
    freeTab.setToggleState (free, juce::dontSendNotification);

    // 選んだほうの塗りを、なめらかにフェードインする (画面が出ていないとき (起動時など) は、すぐにその状態へ)。
    // 動いている途中で押し直したら、今の値から新しい目標へ向かう
    tabHighlightTarget = (float) tabPosition (tab);
    if (isShowing())
    {
        tabHighlightFrom = tabHighlight;
        tabMoveStartMs = juce::Time::getMillisecondCounterHiRes();
        ensureFrameVBlank();
    }
    else
    {
        tabHighlight = tabHighlightFrom = tabHighlightTarget;
        updateTabTextColours();
    }

    for (auto* c : std::initializer_list<juce::Component*> { &listBox, &folderList, &newButton, &folderResizer })
        c->setVisible (sessions);

    setlistPanel.setVisible (tab == Tab::setlists);
    if (tab != Tab::setlists)
        showPicker (nullptr);

    // フリー演奏: タブを開いたときに作り、離れたら消す (ギターの音もこのタブの間だけ出す)。
    // 一覧で開いていたチューナーは閉じる (フリー演奏のタブでは、フリー演奏の画面がチューナーを開く)
    if (tunerPanel != nullptr)
    {
        tunerPanel = nullptr;
        tunerDim = nullptr;
    }
    if (free && freePlay == nullptr && createFreePlay != nullptr)
    {
        freePlay = createFreePlay();
        if (freePlay != nullptr)
        {
            freePlay->onTunerOpenChanged = [this] (bool) { updateTunerButton(); };
            addAndMakeVisible (*freePlay);
        }
    }
    else if (! free && freePlay != nullptr)
    {
        freePlay = nullptr;
    }
    if (onFreePlayShown != nullptr)
        onFreePlayShown (free && freePlay != nullptr);
    updateTunerButton();

    resized();
    repaint();
}

void SessionListScreen::stepTabHighlight (double nowMs)
{
    // タブの塗り: 押してからの経過時間で決める (はじめ速く、着く前にゆっくり: 3 次のイーズアウト。0.25 秒で着く)。
    // 前は Timer で「60 回/秒、残りの 2 割ずつ」動かしていた。Timer は画面の書き換えと関係なく動くので、
    // 120 Hz などの画面では変わる間隔が 1〜3 コマとばらつき、カタカタして見えていた
    if (juce::exactlyEqual (tabHighlight, tabHighlightTarget))
        return;

    const auto t = (float) juce::jlimit (0.0, 1.0, (nowMs - tabMoveStartMs) / tabMoveDurationMs);
    const auto eased = 1.0f - std::pow (1.0f - t, 3.0f);
    tabHighlight = t >= 1.0f ? tabHighlightTarget : tabHighlightFrom + (tabHighlightTarget - tabHighlightFrom) * eased;

    updateTabTextColours();
    repaint (tabBar.expanded (2));
}

void SessionListScreen::ensureFrameVBlank()
{
    if (frameVBlank == nullptr)
        frameVBlank = std::make_unique<juce::VBlankAttachment> (this, [this] (double timestampSec) { onFrame (timestampSec); });
}

bool SessionListScreen::isAnimating() const
{
    if (! juce::exactlyEqual (tabHighlight, tabHighlightTarget))
        return true;

    const auto now = juce::Time::getMillisecondCounterHiRes();
    return navVisible && (now - navMoveStartMs < navMoveDurationMs || navAlpha < 1.0f);
}

#if JUCE_DEBUG
// 開発用: ログに書く画面の情報 (ガタつきの原因を見分けるため)。モニターの大きさ・倍率・描き方 (GPU か CPU か)
juce::String SessionListScreen::describeScreenForLog() const
{
    juce::String text;
    if (const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
        text << "画面 " << display->logicalBounds.getWidth() << "x" << display->logicalBounds.getHeight()
             << " 倍率 " << juce::String (display->scale, 2);
    if (auto* peer = getPeer())
        text << " / 描き方 " << peer->getAvailableRenderingEngines()[peer->getCurrentRenderingEngine()]
             << " / ウィンドウ " << getTopLevelComponent()->getWidth() << "x" << getTopLevelComponent()->getHeight();
    return text;
}
#endif

void SessionListScreen::onFrame (double timestampSec)
{
    // 合図が渡す時刻 (ミリ秒にすると Time::getMillisecondCounterHiRes() と同じ基準) で、動きを決める
    const auto nowMs = timestampSec * 1000.0;

   #if JUCE_DEBUG
    // 開発用 (後で消す): 合図の間隔 (画面の 1 コマ。抜けると 2 倍以上になる)・届くまでの遅れ・描くのにかかった時間
    {
        auto& s = frameStats;
        const auto animating = isAnimating();
        if (animating && ! s.active)
            s = { true, 0, nowMs, 0.0, 0.0, 0.0, 0.0 };
        else if (animating)
        {
            const auto interval = nowMs - s.lastFrameMs;
            s.frames++;
            s.intervalSum += interval;
            s.intervalMax = juce::jmax (s.intervalMax, interval);
            s.lastFrameMs = nowMs;
        }

        if (s.active)
            s.lagMax = juce::jmax (s.lagMax, juce::Time::getMillisecondCounterHiRes() - nowMs);

        if (! animating && s.active)
        {
            s.active = false;
            if (s.frames > 0)
            {
                const auto average = s.intervalSum / s.frames;
                TimingLog::note ("一覧のアニメーション: コマ数 " + juce::String (s.frames)
                                 + " / 間隔の平均 " + juce::String (average, 1) + " ms (" + juce::String (1000.0 / average, 0) + " Hz)"
                                 + " / 間隔の最大 " + juce::String (s.intervalMax, 1) + " ms"
                                 + " / 届くまでの遅れの最大 " + juce::String (s.lagMax, 1) + " ms"
                                 + " / 描画の最大 " + juce::String (s.paintMax, 1) + " ms"
                                 + " / " + describeScreenForLog());
            }
        }
    }
   #endif

    stepTabHighlight (nowMs);
    stepNavigationRing (nowMs);
}

void SessionListScreen::updateTabTextColours()
{
    // 文字の色: 塗りが重なっていない = ふつうの文字の色、重なっている = 塗りの上の文字の色 (白)
    auto& lf = getLookAndFeel();
    const auto normal = lf.findColour (juce::TextButton::textColourOffId);
    const auto onFill = lf.findColour (juce::TextButton::textColourOnId);

    const auto apply = [&] (juce::TextButton& tab, float coverage)
    {
        const auto colour = normal.interpolatedWith (onFill, juce::jlimit (0.0f, 1.0f, coverage));
        tab.setColour (juce::TextButton::textColourOffId, colour);
        tab.setColour (juce::TextButton::textColourOnId, colour);
    };
    // 帯の左から何番目か (tabPosition) と塗りの位置の近さ: 重なっているほど塗りの上の文字の色
    const auto coverage = [this] (Tab tab) { return 1.0f - std::abs (tabHighlight - (float) tabPosition (tab)); };
    apply (setlistsTab, coverage (Tab::setlists));
    apply (sessionsTab, coverage (Tab::sessions));
    apply (freeTab, coverage (Tab::free));
}

void SessionListScreen::openFirstSetlistForSnapshot()
{
    if (auto* card = setlistPanel.getFirstCard())
    {
        card->setExpanded (true);
        showPicker (card);
    }
}

void SessionListScreen::refresh()
{
    // ファイル名の変更・古いファイルへの ID の付与・曲名の変更を、セットリストの表示にも反映する
    library.rescan();

    allEntries = store.list();
    picker.setSessions (allEntries);
    applyFolderFilter (false);
}

//==============================================================================
// フォルダ分け
juce::StringArray SessionListScreen::getFolderNames() const
{
    return SessionFolders::collectNames (allEntries, settings.getSessionFolders());
}

void SessionListScreen::updateFolderList()
{
    const auto names = getFolderNames();
    settings.setSessionFolders (names);   // セッションが使っている名前も、設定の一覧に入れておく

    // 選んでいたフォルダが無くなっていたら (アプリの外でファイルを消したなど)、「すべて」に戻す
    const auto items = SessionFolders::buildItems (allEntries, names);
    if (std::none_of (items.begin(), items.end(), [this] (const SessionFolders::Item& i) { return i.getKey() == folderFilter; }))
    {
        folderFilter = SessionFolders::allKey;
        settings.setSessionFolderFilter (folderFilter);
    }

    folderList.setItems (items, folderFilter);
}

void SessionListScreen::applyFolderFilter (bool keepSelection)
{
    updateFolderList();

    const auto row = listBox.getSelectedRow();
    const auto selectedId = keepSelection && juce::isPositiveAndBelow (row, (int) entries.size()) ? entries[(size_t) row].id
                                                                                                   : juce::String();

    entries = SessionFolders::filter (allEntries, folderFilter);
    SessionSort::sort (entries, sortKey, sortAscending);
    listBox.updateContent();
    listBox.deselectAllRows();

    int toSelect = entries.empty() ? -1 : 0;
    for (int i = 0; i < (int) entries.size(); ++i)
        if (entries[(size_t) i].id == selectedId)
            toSelect = i;
    if (toSelect >= 0)
        listBox.selectRow (toSelect);

    updateButtons();
    repaint();
}

void SessionListScreen::updateEntry (const Session& updated)
{
    for (auto* list : { &allEntries, &entries })
        for (auto& e : *list)
            if (e.sessionId == updated.sessionId)   // 曲名を変えるとファイル名 (id) も変わるので、session_id で探す
            {
                e.id = updated.id;
                e.title = updated.title;
                e.artist = updated.artist;
                e.tuning = updated.tuning;
                e.bpm = updated.bpm;
                e.difficulty = updated.difficulty;
                e.folder = updated.folder;
            }
}

void SessionListScreen::askFolderName (const juce::String& title, const juce::String& initial,
                                       std::function<void (juce::String)> onOk)
{
    folderNameWindow = std::make_unique<AppDialog> (title, juce::String(), juce::MessageBoxIconType::NoIcon, this);
    folderNameWindow->addTextEditor ("name", initial, "フォルダの名前"_jp);
    folderNameWindow->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    folderNameWindow->addButton ("キャンセル"_jp, 0, juce::KeyPress (juce::KeyPress::escapeKey));

    folderNameWindow->enterModalState (true, juce::ModalCallbackFunction::create (
        [safe = juce::Component::SafePointer (this), onOk = std::move (onOk)] (int result)
    {
        if (safe == nullptr || safe->folderNameWindow == nullptr)
            return;

        const auto name = safe->folderNameWindow->getTextEditorContents ("name").trim();
        safe->folderNameWindow.reset();

        if (result == 1)
            onOk (name);
    }), false);
}

void SessionListScreen::createFolder (std::function<void (juce::String)> then)
{
    askFolderName ("新しいフォルダ"_jp, {}, [this, then] (juce::String name)
    {
        auto names = getFolderNames();
        if (const auto problem = SessionFolders::checkName (name, names); problem.isNotEmpty())
        {
            AppDialog::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "フォルダを作れませんでした"_jp, problem);
            return;
        }

        names.add (name);
        settings.setSessionFolders (names);

        if (then != nullptr)
        {
            then (name);   // 「新しいフォルダを作って移動」: 作ったフォルダにセッションを入れる
            return;
        }

        // 作ったフォルダを開く (空なので、右クリックの「フォルダに移動」で入れてもらう)
        folderFilter = SessionFolders::keyFor (name);
        settings.setSessionFolderFilter (folderFilter);
        applyFolderFilter (false);
    });
}

void SessionListScreen::renameFolder (const juce::String& oldName)
{
    askFolderName ("フォルダの名前の変更"_jp, oldName, [this, oldName] (juce::String newName)
    {
        if (newName == oldName)
            return;

        auto names = getFolderNames();
        names.removeString (oldName);
        if (const auto problem = SessionFolders::checkName (newName, names); problem.isNotEmpty())
        {
            AppDialog::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "名前を変えられませんでした"_jp, problem);
            return;
        }

        // 中のセッションのファイルを書き直す (一覧の並びは変えない)
        for (const auto& e : allEntries)
            if (e.folder == oldName)
                if (auto updated = store.update (e.id, [&newName] (Session& s) { s.folder = newName; }))
                    updateEntry (*updated);

        names.add (newName);
        settings.setSessionFolders (names);

        if (folderFilter == SessionFolders::keyFor (oldName))
        {
            folderFilter = SessionFolders::keyFor (newName);
            settings.setSessionFolderFilter (folderFilter);
        }
        applyFolderFilter (true);
    });
}

void SessionListScreen::deleteFolder (const juce::String& name)
{
    int count = 0;
    for (const auto& e : allEntries)
        if (e.folder == name)
            ++count;

    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::NoIcon)
                       .withTitle ("フォルダの削除"_jp)
                       .withMessage ("フォルダ「"_jp + name + "」を削除しますか？"_jp
                                     + (count > 0 ? "\n中の "_jp + juce::String (count) + " 件のセッションは消さずに、「フォルダなし」に移します。"_jp
                                                  : juce::String()))
                       .withButton ("削除"_jp)
                       .withButton ("キャンセル"_jp)
                       .withAssociatedComponent (this);

    AppDialog::showAsync (options, [safe = juce::Component::SafePointer (this), name] (int result)
    {
        if (safe == nullptr || result != 1)
            return;

        for (const auto& e : safe->allEntries)
            if (e.folder == name)
                if (auto updated = safe->store.update (e.id, [] (Session& s) { s.folder = {}; }))
                    safe->updateEntry (*updated);

        auto names = safe->settings.getSessionFolders();
        names.removeString (name);
        safe->settings.setSessionFolders (names);

        if (safe->folderFilter == SessionFolders::keyFor (name))
        {
            safe->folderFilter = SessionFolders::allKey;
            safe->settings.setSessionFolderFilter (safe->folderFilter);
        }
        safe->applyFolderFilter (false);
    });
}

void SessionListScreen::moveToFolder (const juce::String& sessionFileId, const juce::String& folder)
{
    if (auto updated = store.update (sessionFileId, [&folder] (Session& s) { s.folder = folder; }))
    {
        updateEntry (*updated);
        applyFolderFilter (true);   // 今のフォルダから出たなら、一覧から消える
    }
}

void SessionListScreen::showPicker (SetlistCard* card)
{
    if (auto* previous = setlistPanel.findCard (pickerTargetId))
        previous->setAdding (false);

    pickerTargetId = card != nullptr ? card->getSetlist().setlistId : juce::String();
    picker.setVisible (card != nullptr);

    if (card != nullptr)
    {
        card->setAdding (true);
        picker.setTarget (card->getSetlist().name, [this] (const juce::String& sessionId)
        {
            const auto* target = setlistPanel.findCard (pickerTargetId);
            return target != nullptr ? target->getSetlist().countOf (sessionId) : 0;
        });
    }

    resized();
}

void SessionListScreen::updateButtons()
{
    // 開く・削除のボタンは無くした (行のダブルクリックと右クリックのメニューで行う)。今は変えるものが無い
}

void SessionListScreen::openSelected()
{
    const auto row = listBox.getSelectedRow();
    if (juce::isPositiveAndBelow (row, (int) entries.size()) && onOpenSession != nullptr)
        onOpenSession (entries[(size_t) row].id);
}

void SessionListScreen::deleteSelected()
{
    const auto row = listBox.getSelectedRow();
    if (! juce::isPositiveAndBelow (row, (int) entries.size()))
        return;

    const auto entry = entries[(size_t) row];

    // セットリストで使われていれば、その数を伝える。消したあとの行はリンク切れとして残す (setlist-mode.md 4.6)
    auto message = "「"_jp + entry.title + "」を削除しますか？"_jp;
    const auto usedIn = entry.sessionId.isNotEmpty() ? setlistStore.countSetlistsUsing (entry.sessionId) : 0;
    if (usedIn > 0)
        message << "\n"
                << juce::String (usedIn) << "件のセットリストで使われています。"_jp
                << "\nセットリストの中では「見つかりません」と表示されます。"_jp;

    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::NoIcon)
                       .withTitle ("セッションの削除"_jp)
                       .withMessage (message)
                       .withButton ("削除"_jp)
                       .withButton ("キャンセル"_jp)
                       .withAssociatedComponent (this);

    AppDialog::showAsync (options, [safe = juce::Component::SafePointer (this), entry] (int result)
    {
        if (safe != nullptr && result == 1)
        {
            safe->store.remove (entry.id);
            safe->library.noteRemoved (entry.sessionId);
            safe->refresh();
            safe->setlistPanel.refresh();   // リンク切れの表示と「通しで再生」を直す
        }
    });
}

//==============================================================================
// 一覧の列: 曲名・アーティスト・BPM・難易度 (星)・チューニング・長さ・更新日時
namespace
{
    constexpr int starSize = 22;
    constexpr int headerHeight = 24;

    juce::String formatLength (double seconds)
    {
        if (seconds <= 0.0)
            return "—"_jp;   // 練習画面で一度開くと分かる

        const auto total = juce::roundToInt (seconds);
        return juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2);
    }

    void drawStars (juce::Graphics& g, juce::Rectangle<int> area, int filled, juce::Colour on, juce::Colour off)
    {
        for (int i = 0; i < Session::maxDifficulty; ++i)
        {
            const auto cell = juce::Rectangle<float> ((float) (area.getX() + i * starSize), (float) area.getY(),
                                                      (float) starSize, (float) area.getHeight());
            juce::Path star;
            star.addStar (cell.getCentre(), 5, starSize * 0.2f, starSize * 0.42f);

            if (i < filled)
            {
                g.setColour (on);
                g.fillPath (star);
            }
            else
            {
                g.setColour (off);
                g.strokePath (star, juce::PathStrokeType (1.2f));
            }
        }
    }
}

SessionListScreen::Columns SessionListScreen::layoutColumns (int width, int height)
{
    // 作者の指示: 右に詰めすぎていたので、列の間を空けて左から並べる。
    // 曲名・アーティストは広すぎないように上限を決め、余った幅はいちばん右に残す
    auto area = juce::Rectangle<int> (0, 0, width, height).reduced (16, 0);
    Columns c;

    constexpr int formatWidth = 104, bpmWidth = 48, tuningWidth = 110, lengthWidth = 52, lastWidth = 96;
    constexpr int starsWidth = starSize * Session::maxDifficulty;
    constexpr int fixedWidth = formatWidth + bpmWidth + starsWidth + tuningWidth + lengthWidth + lastWidth;

    // 列の間: 広ければ 36px、狭いときは縮める (曲名・アーティストに最低 340px は残す)
    const auto gap = juce::jlimit (16, 36, (area.getWidth() - fixedWidth - 340) / 7);
    const auto flexible = juce::jmax (160, area.getWidth() - fixedWidth - gap * 7);
    const auto titleWidth = juce::jmin (440, flexible * 6 / 10);
    const auto artistWidth = juce::jmin (280, flexible - titleWidth);

    const auto take = [&area, gap] (int w)
    {
        auto r = area.removeFromLeft (w);
        area.removeFromLeft (gap);
        return r;
    };

    c.title = take (titleWidth);
    c.artist = take (artistWidth);
    c.format = take (formatWidth);   // 形式 (作者の指示: アーティストと BPM の間)
    c.bpm = take (bpmWidth);
    c.difficulty = take (starsWidth);
    c.tuning = take (tuningWidth);
    c.length = take (lengthWidth);
    c.lastPracticed = take (lastWidth);
    return c;
}

int SessionListScreen::starAt (const Columns& columns, int x)
{
    const auto offset = x - columns.difficulty.getX();
    if (offset < 0 || offset >= starSize * Session::maxDifficulty)
        return 0;

    return offset / starSize + 1;
}

void SessionListScreen::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (! juce::isPositiveAndBelow (row, (int) entries.size()))
        return;

    const auto& entry = entries[(size_t) row];
    const auto columns = layoutColumns (width, height);

    // キーボードで操作している間は、その場所の行だけを塗る (ほかの場所にいるときは、選んでいる行も塗らない。作者の指示)
    const bool highlighted = navVisible ? navId == "row:" + entry.id : selected;
    if (highlighted)
        AppLookAndFeel::fillListHighlight (g, { 0, 0, width, height }, listBox.findColour (ThemeColourIds::listSelection));

    const auto textColour = listBox.findColour (juce::ListBox::textColourId);
    const auto muted = textColour.withAlpha (0.6f);

    g.setColour (textColour);
    g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::subtitle)));
    g.drawText (entry.title.isEmpty() ? "(無題)"_jp : entry.title, columns.title, juce::Justification::centredLeft);

    g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label)));
    g.setColour (entry.artist.isEmpty() ? muted : textColour);
    g.drawText (entry.artist.isEmpty() ? "—"_jp : entry.artist, columns.artist, juce::Justification::centredLeft);

    // 形式: タブ譜のファイルの種類 (.gp・.pdf …)、無ければ音源の種類 (URL・ローカルファイル)
    g.setColour (muted);
    g.drawText (entry.format, columns.format, juce::Justification::centredLeft);

    g.setColour (textColour);
    g.drawText (entry.bpm > 0.0 ? juce::String (juce::roundToInt (entry.bpm)) : "—"_jp, columns.bpm,
                juce::Justification::centredRight);

    g.setColour (entry.tuning.isEmpty() ? muted : textColour);
    g.drawText (entry.tuning.isEmpty() ? "—"_jp : entry.tuning, columns.tuning, juce::Justification::centredLeft);

    g.setColour (textColour);
    g.drawText (formatLength (entry.lengthSeconds), columns.length, juce::Justification::centredRight);

    drawStars (g, columns.difficulty, entry.difficulty,
               listBox.findColour (ThemeColourIds::accent), textColour.withAlpha (0.35f));

    g.setColour (textColour.withAlpha (0.5f));
    g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label)));
    g.drawText (SessionSort::lastPracticed (entry).formatted ("%Y/%m/%d"), columns.lastPracticed, juce::Justification::centredRight);
}

void SessionListScreen::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (! juce::isPositiveAndBelow (row, (int) entries.size()))
        return;

    if (e.mods.isPopupMenu())
    {
        listBox.selectRow (row);
        showRowMenu (row);
        return;
    }

    // 星をクリックすると、そこまで塗る。塗ってある一番右の星をもう一度押すと、0 に戻す
    const auto columns = layoutColumns (listBox.getVisibleRowWidth(), listBox.getRowHeight());
    if (const auto star = starAt (columns, e.x); star > 0)
        setDifficulty (row, star == entries[(size_t) row].difficulty ? 0 : star);
}

void SessionListScreen::listBoxItemDoubleClicked (int row, const juce::MouseEvent& e)
{
    // 星を続けて押したときに、セッションが開いてしまわないように
    const auto columns = layoutColumns (listBox.getVisibleRowWidth(), listBox.getRowHeight());
    if (starAt (columns, e.x) > 0)
        return;

    listBox.selectRow (row);
    openSelected();
}

void SessionListScreen::setDifficulty (int row, int stars)
{
    if (auto updated = store.update (entries[(size_t) row].id, [stars] (Session& s) { s.difficulty = stars; }))
    {
        updateEntry (*updated);
        listBox.repaintRow (row);
    }
}

void SessionListScreen::showRowMenu (int row)
{
    // フォルダに移動: 各フォルダ (今のフォルダには印)、フォルダなし、新しいフォルダを作って移動
    constexpr int folderBase = 100, noFolderId = 99, newFolderId = 98;
    const auto names = getFolderNames();
    const auto current = entries[(size_t) row].folder;

    juce::PopupMenu folders;
    for (int i = 0; i < names.size(); ++i)
        folders.addItem (folderBase + i, names[i], names[i] != current, names[i] == current);
    if (! names.isEmpty())
        folders.addSeparator();
    folders.addItem (noFolderId, "フォルダなし"_jp, current.isNotEmpty(), current.isEmpty());
    folders.addItem (newFolderId, "新しいフォルダを作って移動…"_jp);

    juce::PopupMenu menu;
    menu.addItem (1, "詳細を編集…"_jp);
    menu.addItem (2, "開く"_jp);
    menu.addSubMenu ("フォルダに移動"_jp, folders);
    menu.addSeparator();
    menu.addItem (3, "削除"_jp);

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                        [safe = juce::Component::SafePointer (this), row, names] (int result)
    {
        if (safe == nullptr || ! juce::isPositiveAndBelow (row, (int) safe->entries.size()))
            return;

        const auto fileId = safe->entries[(size_t) row].id;

        if (result >= folderBase && result - folderBase < names.size())
        {
            safe->moveToFolder (fileId, names[result - folderBase]);
            return;
        }

        switch (result)
        {
            case 1: safe->editDetails (row); break;
            case 2: safe->openSelected(); break;
            case 3: safe->deleteSelected(); break;
            case noFolderId: safe->moveToFolder (fileId, {}); break;
            case newFolderId:
                safe->createFolder ([safe, fileId] (juce::String name)
                {
                    if (safe != nullptr)
                        safe->moveToFolder (fileId, name);
                });
                break;
            default: break;
        }
    });
}

// 「詳細を編集…」: 曲名・アーティスト・BPM・チューニング
void SessionListScreen::editDetails (int row)
{
    const auto entry = entries[(size_t) row];

    detailsWindow = std::make_unique<AppDialog> ("詳細を編集"_jp, juce::String(), juce::MessageBoxIconType::NoIcon, this);
    detailsWindow->addTextEditor ("title", entry.title, "曲名"_jp);
    detailsWindow->addTextEditor ("artist", entry.artist, "アーティスト"_jp);
    detailsWindow->addTextEditor ("bpm", juce::String (juce::roundToInt (entry.bpm)), "BPM (20〜400)"_jp);
    detailsWindow->addTextEditor ("tuning", entry.tuning, "チューニング"_jp);

    if (auto* bpm = detailsWindow->getTextEditor ("bpm"))
        bpm->setInputRestrictions (3, "0123456789");
    if (auto* tuning = detailsWindow->getTextEditor ("tuning"))
        tuning->setTextToShowWhenEmpty ("例: E Standard、Drop D、D A D G A D"_jp, findColour (ThemeColourIds::textMuted));

    detailsWindow->addButton ("保存"_jp, 1, juce::KeyPress (juce::KeyPress::returnKey));
    detailsWindow->addButton ("キャンセル"_jp, 0, juce::KeyPress (juce::KeyPress::escapeKey));

    detailsWindow->enterModalState (true, juce::ModalCallbackFunction::create (
        [safe = juce::Component::SafePointer (this), id = entry.id] (int result)
    {
        if (safe == nullptr || safe->detailsWindow == nullptr)
            return;

        auto& w = *safe->detailsWindow;
        const auto title = w.getTextEditorContents ("title").trim();
        const auto artist = w.getTextEditorContents ("artist").trim();
        const auto bpmText = w.getTextEditorContents ("bpm").trim();
        const auto tuning = w.getTextEditorContents ("tuning").trim();
        safe->detailsWindow.reset();

        if (result != 1)
            return;

        const auto bpm = bpmText.getDoubleValue();
        if (bpm < 20.0 || bpm > 400.0)
        {
            AppDialog::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "BPM の値"_jp,
                                                    "BPM は 20〜400 の数で入力してください。変更は保存していません。"_jp);
            return;
        }

        const auto updated = safe->store.update (id, [&] (Session& s)
        {
            s.title = title;
            s.artist = artist;
            s.tuning = tuning;
            if (juce::roundToInt (s.bpm) != juce::roundToInt (bpm))
            {
                s.bpm = bpm;
                s.tempoOrigin = TempoOrigin::manual;
            }
        });

        if (! updated.has_value())
        {
            AppDialog::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "保存できませんでした"_jp, {});
            return;
        }

        // 選んでいる行はそのまま、表示だけ直す。曲名はセットリストにも出るので、そちらも直す
        safe->library.noteSaved (*updated);
        safe->updateEntry (*updated);
        safe->listBox.repaint();
        safe->picker.setSessions (safe->allEntries);
        safe->setlistPanel.refresh();
    }), false);
}

void SessionListScreen::paint (juce::Graphics& g)
{
   #if JUCE_DEBUG
    paintStartMs = juce::Time::getMillisecondCounterHiRes();   // 開発用 (後で消す): paintOverChildren までの時間を測る
   #endif

    g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId));

    // タブの帯: 「セットリスト｜セッション｜フリー演奏」を 1 本の角の丸い帯にする。
    // 選んでいるタブは、そのタブの場所をすき間なく塗り (帯と同じ角の丸み)、押すとその塗りが左右にスライドして移る
    // (作者の指示 2026-12-27。ピル形にしたが、形は元に戻し、動きだけ残した)。動きは tabHighlight (0〜2。stepTabHighlight でイーズアウト)
    {
        const auto bar = tabBar.toFloat();
        const auto barRadius = (float) DesignTokens::Radius::md;
        g.setColour (findColour (ThemeColourIds::panel));
        g.fillRoundedRectangle (bar, barRadius);

        const auto third = bar.getWidth() / 3.0f;
        const auto pill = juce::Rectangle<float> (bar.getX() + third * tabHighlight, bar.getY(), third, bar.getHeight());

        // 区切りの線 2 本。ピルが重なる・近づくと消す (ピルの端から 1/4 タブ分で、ふつうの濃さに戻る)
        const auto border = findColour (ThemeColourIds::border);
        for (int i = 1; i < 3; ++i)
        {
            const auto inside = tabHighlight < (float) i && (float) i < tabHighlight + 1.0f;
            const auto distance = juce::jmin (std::abs ((float) i - tabHighlight), std::abs ((float) i - tabHighlight - 1.0f));
            const auto alpha = inside ? 0.0f : juce::jlimit (0.0f, 1.0f, distance * 4.0f);
            if (alpha <= 0.0f)
                continue;
            g.setColour (border.withMultipliedAlpha (alpha));
            g.fillRect (juce::Rectangle<float> (bar.getX() + third * (float) i - 0.5f, bar.getY() + 12.0f, 1.0f, bar.getHeight() - 24.0f));
        }

        g.setColour (sessionsTab.findColour (juce::TextButton::buttonOnColourId));
        g.fillRoundedRectangle (pill, barRadius);

        g.setColour (findColour (ThemeColourIds::cardBorder));   // 帯の枠 (ふだんは描かない。面の色で見せる)
        g.drawRoundedRectangle (bar.reduced (0.5f), barRadius, 1.0f);
    }

    if (currentTab != Tab::sessions)
        return;

    // 一覧の枠 (見出し・一覧・「＋」を囲む面)。フォルダの枠 (SessionFolderList) と同じ見た目
    const auto panel = listPanel.toFloat();
    g.setColour (findColour (ThemeColourIds::panel));
    g.fillRoundedRectangle (panel, (float) DesignTokens::Radius::md);
    g.setColour (findColour (ThemeColourIds::cardBorder));
    g.drawRoundedRectangle (panel.reduced (0.5f), (float) DesignTokens::Radius::md, 1.0f);

    // 列の見出し (行と同じ位置に)。並び替えられる列は「↓↑」、今の並びの列は向き (↓ 新しい・大きい順、↑ 古い・A から) を色で
    const auto columns = layoutColumns (listBox.getVisibleRowWidth(), headerArea.getHeight());
    const auto origin = headerArea.getPosition();
    const auto font = AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::caption, juce::Font::bold));
    const auto muted = findColour (ThemeColourIds::textMuted);
    const auto text = findColour (juce::Label::textColourId);
    g.setFont (font);

    const auto heading = [&] (juce::Rectangle<int> column, const juce::String& title, std::optional<SessionSort::Key> key,
                              bool alignRight)
    {
        column = column + origin;

        // 並び替えのアイコン (作者のアイコン): 選んでいない列は両向き、今の並びの列は向き (昇順・降順) を色付きで
        const char* icon = nullptr;
        if (key.has_value())
            icon = *key != sortKey ? Icons::sort : (sortAscending ? Icons::sortAscending : Icons::sortDescending);
        constexpr int iconSize = 14;

        // 幅は、描くのと同じフォント (g の今のフォント) で測る
        const auto measure = [&g] (const juce::String& t)
        {
            juce::GlyphArrangement glyphs;
            glyphs.addLineOfText (g.getCurrentFont(), t, 0.0f, 0.0f);
            return (int) std::ceil (glyphs.getBoundingBox (0, -1, true).getWidth()) + 2;
        };
        const auto titleWidth = measure (title);
        const auto iconWidth = icon == nullptr ? 0 : iconSize + 3;
        auto area = alignRight ? column.removeFromRight (titleWidth + iconWidth) : column.removeFromLeft (titleWidth + iconWidth);

        g.setColour (key.has_value() && *key == sortKey ? text : muted);
        g.drawText (title, area.removeFromLeft (titleWidth), juce::Justification::centredLeft, false);

        if (icon != nullptr)
            Icons::draw (g, icon, area.withTrimmedLeft (DesignTokens::Space::xs).toFloat().withSizeKeepingCentre ((float) iconSize, (float) iconSize),
                         key.has_value() && *key == sortKey ? findColour (ThemeColourIds::accent) : muted);
    };
    heading (columns.title, "曲名"_jp, SessionSort::Key::title, false);
    heading (columns.artist, "アーティスト"_jp, SessionSort::Key::artist, false);
    heading (columns.format, "形式"_jp, std::nullopt, false);
    heading (columns.bpm, "BPM", std::nullopt, true);
    heading (columns.difficulty, "難易度"_jp, SessionSort::Key::difficulty, false);
    heading (columns.tuning, "チューニング"_jp, SessionSort::Key::tuning, false);
    heading (columns.length, "長さ"_jp, SessionSort::Key::length, true);
    heading (columns.lastPracticed, "最後の練習日"_jp, SessionSort::Key::lastPracticed, true);
}

std::optional<SessionSort::Key> SessionListScreen::sortKeyAt (juce::Point<int> position) const
{
    if (currentTab != Tab::sessions || ! headerArea.contains (position))
        return std::nullopt;

    const auto columns = layoutColumns (listBox.getVisibleRowWidth(), headerArea.getHeight());
    const auto x = position.x - headerArea.getX();
    const auto inside = [x] (juce::Rectangle<int> column) { return x >= column.getX() && x < column.getRight(); };

    if (inside (columns.title))         return SessionSort::Key::title;
    if (inside (columns.artist))        return SessionSort::Key::artist;
    if (inside (columns.difficulty))    return SessionSort::Key::difficulty;
    if (inside (columns.tuning))        return SessionSort::Key::tuning;
    if (inside (columns.length))        return SessionSort::Key::length;
    if (inside (columns.lastPracticed)) return SessionSort::Key::lastPracticed;
    return std::nullopt;   // BPM は並び替えない (作者のレイアウトに矢印が無い)
}

void SessionListScreen::sortBy (SessionSort::Key key)
{
    // 同じ列をもう一度押すと逆の向き。ほかの列は、その列の決まった向きから
    sortAscending = key == sortKey ? ! sortAscending : SessionSort::defaultAscending (key);
    sortKey = key;
    settings.setSessionSort (SessionSort::toString (sortKey), sortAscending);
    applyFolderFilter (true);
}

void SessionListScreen::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || e.mouseWasDraggedSinceMouseDown())
        return;

    if (const auto key = sortKeyAt (e.getPosition()))
        sortBy (*key);
}

void SessionListScreen::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (sortKeyAt (e.getPosition()).has_value() ? juce::MouseCursor::PointingHandCursor
                                                            : juce::MouseCursor::NormalCursor);
}

void SessionListScreen::paintOverChildren (juce::Graphics& g)
{
    paintNavigationRing (g);   // キーボード操作の枠 (いちばん上に描く)

   #if JUCE_DEBUG
    // 開発用 (後で消す): この画面と、中の部品 (一覧の行など) を描くのにかかった時間
    if (frameStats.active)
        frameStats.paintMax = juce::jmax (frameStats.paintMax, juce::Time::getMillisecondCounterHiRes() - paintStartMs);
   #endif

    if (currentTab != Tab::sessions || ! entries.empty())
        return;

    g.setColour (listBox.findColour (juce::ListBox::textColourId).withAlpha (0.6f));
    g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::body)));
    g.drawFittedText (allEntries.empty()
                          ? "セッションがありません。\n右下の「＋」から作成してください。"_jp
                          : "このフォルダにはセッションがありません。\n「すべて」を選び、セッションの右クリック「フォルダに移動」で入れられます。"_jp,
                      listBox.getBounds(), juce::Justification::centred, 2);
}

void SessionListScreen::PanelResizer::paint (juce::Graphics& g)
{
    // ふだんは何も描かない (枠の間の空き)。マウスを乗せた・ドラッグ中は、真ん中に縦の線
    if (! isMouseOverOrDragging())
        return;
    g.setColour (findColour (ThemeColourIds::accent));
    g.fillRoundedRectangle (getLocalBounds().toFloat().withSizeKeepingCentre (4.0f, (float) getHeight() - 16.0f), 2.0f);
}

void SessionListScreen::resized()
{
    // 作者のレイアウト: いちばん上に「セッション」「セットリスト」のタブ、その右に設定 (歯車の正方形のボタン)。
    // その下に左「フォルダー」の枠、右に一覧の枠 (どちらも見出しは枠の中の上、「＋」は枠の中の右下)
    auto area = getLocalBounds().reduced (DesignTokens::Space::xxl, DesignTokens::Space::xl);

    auto tabs = area.removeFromTop (56);
    settingsButton.setBounds (tabs.removeFromRight (56));   // 正方形 (タブと同じ高さ)
    tunerButton.setBounds (tabs.removeFromRight (56));      // 歯車の左に音叉 (作者の画像 2026-12-27)
    tabs.removeFromRight (12);
    tabBar = tabs;   // 1本の帯を 3 つに分ける。左から「セットリスト」「セッション」「フリー演奏」(作者の画像 2026-12-27)
    const auto tabWidth = tabs.getWidth() / 3;
    setlistsTab.setBounds (tabs.removeFromLeft (tabWidth));
    sessionsTab.setBounds (tabs.removeFromLeft (tabWidth));
    freeTab.setBounds (tabs);

    area.removeFromTop (12);

    if (tunerDim != nullptr)
        tunerDim->setBounds (getLocalBounds());
    if (tunerPanel != nullptr)
        tunerPanel->setBounds (getLocalBounds().withSizeKeepingCentre (TunerPanel::preferredWidth, TunerPanel::preferredHeight));

    if (currentTab == Tab::free)
    {
        if (freePlay != nullptr)
            freePlay->setBounds (area);
        return;
    }

    if (currentTab == Tab::setlists)
    {
        if (picker.isVisible())
        {
            picker.setBounds (area.removeFromRight (pickerWidth));
            area.removeFromRight (12);
        }
        setlistPanel.setBounds (area);
        return;
    }

    // 左: フォルダーの枠。幅は枠の間のドラッグで変える (全体の 15%〜50%。一覧の枠は 85% まで。作者の指示)
    folderPanelsWidth = area.getWidth() - 16;
    const auto folderWidth = juce::roundToInt (folderPanelsWidth * folderPanelFraction);
    folderList.setBounds (area.removeFromLeft (folderWidth));
    folderResizer.setBounds (area.removeFromLeft (16));

    // 右: 一覧の枠。上に列の見出し、その下は枠のいちばん下まで一覧 (作者の指示)。
    // 「＋」は一覧の右下に重ねる (一覧より前。スクロールバーにはかからない位置)
    listPanel = area;
    auto inner = area.reduced (8);
    headerArea = inner.removeFromTop (headerHeight + 8).withTrimmedTop (4);
    listBox.setBounds (inner);
    const auto scrollbar = listBox.getVerticalScrollBar().getWidth() > 0 ? listBox.getVerticalScrollBar().getWidth()
                                                                          : getLookAndFeel().getDefaultScrollbarWidth();
    newButton.setBounds (juce::Rectangle<int> (44, 44).withPosition (inner.getRight() - scrollbar - 8 - 44, inner.getBottom() - 8 - 44));
    newButton.toFront (false);
}

// チューナー (帯の右の音叉)。フリー演奏のタブでは、フリー演奏の画面のチューナーを開く (チューナーの間はクリーンの音にするため)。
// ほかのタブでは、一覧の上に重ねて出す (ギターの音は出していないので、音色は変えない)
void SessionListScreen::toggleTuner()
{
    if (currentTab == Tab::free && freePlay != nullptr)
    {
        freePlay->toggleTunerPanel();
        updateTunerButton();
        return;
    }

    if (tunerPanel != nullptr)
    {
        tunerPanel = nullptr;
        tunerDim = nullptr;
        updateTunerButton();
        keepKeyboardFocus();
        return;
    }

    if (createTuner == nullptr)
        return;
    tunerPanel = createTuner();
    if (tunerPanel == nullptr)
        return;

    tunerDim = std::make_unique<DimOverlay>();
    tunerDim->onClick = [this] { juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)] { if (safe != nullptr && safe->tunerPanel != nullptr) safe->toggleTuner(); }); };
    addAndMakeVisible (*tunerDim);
    tunerPanel->onClose = [this]
    {
        // 自分のボタンの onClick の中で消さないよう、後で閉じる
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
        {
            if (safe != nullptr && safe->tunerPanel != nullptr)
                safe->toggleTuner();
        });
    };
    addAndMakeVisible (*tunerPanel);
    resized();
    updateTunerButton();
    grabKeyboardFocus();   // Esc で閉じられるように
}

void SessionListScreen::updateTunerButton()
{
    const auto open = tunerPanel != nullptr || (freePlay != nullptr && freePlay->isTunerOpen());
    tunerButton.setToggleState (open, juce::dontSendNotification);
}

void SessionListScreen::refreshNativeViews()
{
    if (freePlay != nullptr)
        freePlay->refreshNativeViews();
}
