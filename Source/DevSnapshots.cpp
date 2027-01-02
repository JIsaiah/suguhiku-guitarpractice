#include "UI/AppDialog.h"
#include "DevSnapshots.h"

#if JUCE_DEBUG

#include "Library/SessionLibrary.h"
#include "Library/SetlistStore.h"
#include "Theme/ThemeManager.h"
#include "Theme/MetalLogo/FixedTexts.h"
#include "Theme/MetalLogo/MetalLogoGenerator.h"
#include "UI/SessionListScreen.h"
#include "UI/RecordingSaveDialog.h"
#include "Platform/AudioExport.h"
#include "UI/SessionScreen.h"
#include "UI/SessionSetupScreen.h"
#include "UI/SettingsPanel.h"
#include "UI/ColourWheel.h"
#include "UI/RadialMenu.h"
#include "UI/Icons.h"
#include "UI/OfflineNotice.h"
#include "Platform/NetworkMonitor.h"
#include "UI/DebugLogPanel.h"
#include "AppLog.h"
#include "UI/TunerPanel.h"
#include "Library/FreePlayStore.h"
#include "AppSettings.h"

namespace
{
    bool savePng (const juce::Image& image, const juce::File& file)
    {
        file.deleteFile();
        juce::FileOutputStream out (file);
        return out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out);
    }

    // 全部の決まった文言を、左に「延長・トゲなし」、右に「今のパラメータ」で並べた1枚の画像
    juce::Image renderLogoSheet (ThemeManager& theme, juce::String& log)
    {
        const MetalLogoParams params;
        auto plain = params;
        plain.tipExtend = 0.0f;
        plain.spikeProbability = 0.0f;

        constexpr int rowHeight = 110, columnWidth = 760;
        juce::Image sheet (juce::Image::RGB, columnWidth * 2, rowHeight * (int) std::size (allFixedTextIds), true);
        juce::Graphics g (sheet);
        g.fillAll (Palette::deathMetal().background);

        const juce::Font font (juce::FontOptions (theme.getMetalTypeface()));
        int row = 0;

        for (auto id : allFixedTextIds)
        {
            const auto text = getFixedText (id);

            for (int column = 0; column < 2; ++column)
            {
                const auto& p = column == 0 ? plain : params;
                const auto start = juce::Time::getMillisecondCounterHiRes();
                const auto logo = MetalLogoGenerator::generate (text, font, p, MetalLogoGenerator::seedFor (text));
                const auto ms = juce::Time::getMillisecondCounterHiRes() - start;

                if (column == 1)
                    log << text << ": " << juce::String (ms, 2) << " ms\n";

                const auto cell = juce::Rectangle<int> (column * columnWidth, row * rowHeight, columnWidth, rowHeight).reduced (8);
                g.setColour (juce::Colours::white.withAlpha (0.12f));
                g.drawRect (cell);
                g.setColour (Palette::deathMetal().logoText);
                g.fillPath (logo, juce::RectanglePlacement (juce::RectanglePlacement::centred)
                                      .getTransformToFit (MetalLogoGenerator::getLogoArea (logo, p), cell.reduced (4).toFloat()));
            }
            ++row;
        }
        return sheet;
    }
}

juce::String DevSnapshots::renderAll (const juce::File& folder)
{
    folder.createDirectory();
    juce::String log;

    // 作者の設定ファイルには触らない。一時ファイルの設定で ThemeManager を作る
    const juce::TemporaryFile tempSettings (".settings");
    juce::PropertiesFile::Options options;
    juce::PropertiesFile settings (tempSettings.getFile(), options);
    {
        ThemeManager theme (settings);
        AppSettings listSettings (settings);

        // 作者のセッションには触らない。一時フォルダに見本のセッションとセットリストを作る
        const auto sampleFolder = juce::File::createTempFile ("snapshot-samples");
        struct RemoveWhenDone { juce::File folder; ~RemoveWhenDone() { folder.deleteRecursively(); } } removeSamples { sampleFolder };
        SessionStore store (sampleFolder.getChildFile ("Sessions"));
        SessionLibrary library (store);
        SetlistStore setlistStore (sampleFolder.getChildFile ("Setlists"));
        {
            const std::pair<const char*, double> songs[] { { "Hotel California (ソロ)", 391.0 }, { "Crazy Train", 296.0 },
                                                           { "Master of Puppets", 0.0 }, { "Sweet Child O' Mine", 356.0 } };
            // 一覧の列 (アーティスト・BPM・難易度・チューニング) の見本
            const char* const artists[] { "Eagles", "Ozzy Osbourne", "", "Guns N' Roses" };
            const char* const tunings[] { "E Standard", "E Standard", "", "Eb Standard" };
            const double bpms[] { 74.0, 138.0, 212.0, 125.0 };
            const int stars[] { 4, 3, 0, 5 };
            const char* const folders[] { "ライブ", "ライブ", "練習中", "" };   // フォルダ分けの見本
            listSettings.setSessionFolders ({ "あとで"_jp });                  // 中身のないフォルダ

            std::vector<Session> saved;
            int index = 0;
            for (const auto& [title, length] : songs)
            {
                Session s;
                s.title = juce::String::fromUTF8 (title);
                s.artist = artists[index];
                s.tuning = tunings[index];
                s.bpm = bpms[index];
                s.difficulty = stars[index];
                s.folder = juce::String::fromUTF8 (folders[index]);
                ++index;
                s.sourceType = SourceType::local;
                s.lengthSeconds = length;
                store.save (s);
                saved.push_back (s);
            }

            auto empty = setlistStore.createNew();   // 空のセットリスト (先に保存し、見本のほうを一覧の先頭にする)
            empty.name = "10月ライブ"_jp;            // ライブが終わったもの (「過去のセトリ」の下に薄く出る)
            empty.liveDate = "2026-10-12";
            empty.finished = true;
            setlistStore.save (empty);
            juce::Thread::sleep (20);

            auto setlist = setlistStore.createNew();
            setlist.name = "11月ライブ"_jp;
            setlist.liveDate = "2026-11-28";
            setlist.addEntry (saved[1].sessionId).overrides.speed = 0.8;
            setlist.addEntry (saved[0].sessionId);
            setlist.addEntry ("missing-session");   // リンク切れ
            setlist.addEntry (saved[2].sessionId).overrides.loopEnabled = true;
            setlist.addEntry (saved[1].sessionId);   // 同じ曲をもう一度
            setlistStore.save (setlist);
        }

        for (auto mode : { ThemeMode::Normal, ThemeMode::DeathMetal })
        {
            theme.setMode (mode);

            auto screenOwner = std::make_unique<SessionListScreen> (library, setlistStore, theme, listSettings);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
            auto& screen = *screenOwner;

            screen.showTab (SessionListScreen::Tab::sessions);
            screen.setSize (1280, 800);
            screen.setVisible (true);


            const auto file = folder.getChildFile (mode == ThemeMode::Normal ? "list_normal.png" : "list_deathmetal.png");
            if (savePng (screen.createComponentSnapshot (screen.getLocalBounds(), true, 1.0f), file))
                log << "wrote " << file.getFullPathName() << "\n";
        }

        // ポップアップ (確認): 「？」の無い、シンプルな見た目になっているか (ライト・ダーク)
        theme.setMode (ThemeMode::Normal);
        for (auto colour : { ColourTheme::Light, ColourTheme::Dark })
        {
            theme.setColourTheme (colour);
            juce::AlertWindow alert ("フォルダの削除"_jp,
                                     "フォルダ「ライブ」を削除しますか？\n中の 2 件のセッションは消さずに、「フォルダなし」に移します。"_jp,
                                     juce::MessageBoxIconType::NoIcon);
            alert.addButton ("削除"_jp, 1);
            alert.addButton ("キャンセル"_jp, 0);
            alert.setVisible (true);

            const auto file = folder.getChildFile (colour == ColourTheme::Light ? "dialog_light.png" : "dialog_dark.png");
            if (savePng (alert.createComponentSnapshot (alert.getLocalBounds(), true, 1.0f), file))
                log << "wrote " << file.getFullPathName() << "\n";
        }

        // アプリの中に重ねる画面 (AppDialog。前は別のウィンドウだった): 確認と、名前の入力
        for (auto colour : { ColourTheme::Light, ColourTheme::Dark })
        {
            theme.setColourTheme (colour);
            AppDialog confirm ("フォルダの削除"_jp,
                               "フォルダ「ライブ」を削除しますか？中の 2 件のセッションは消さずに、「フォルダなし」に移します。"_jp);
            confirm.addButton ("削除"_jp, 1);
            confirm.addButton ("キャンセル"_jp, 0);
            confirm.setSize (900, 520);
            const auto suffix = colour == ColourTheme::Light ? juce::String ("_light.png") : juce::String ("_dark.png");
            savePng (confirm.createComponentSnapshot (confirm.getLocalBounds(), true, 1.0f), folder.getChildFile ("appdialog" + suffix));

            AppDialog input ("プリセット 2 の名前"_jp, "16 字まで。空にすると、元の名前に戻ります"_jp);
            input.addTextEditor ("name", "ソロ用"_jp);
            input.addButton ("OK", 1);
            input.addButton ("キャンセル"_jp, 0);
            input.validator = [] (int) { return juce::String(); };
            input.setSize (900, 520);
            savePng (input.createComponentSnapshot (input.getLocalBounds(), true, 1.0f), folder.getChildFile ("appdialog_input" + suffix));
        }

        // ライト・ダークで、一覧・練習画面・チューナー・設定画面
        {
            theme.setMode (ThemeMode::Normal);
            AppSettings appSettings (settings);
            AudioEngine engine;   // デバイスは開かない (音は出さない)
            YouTubePlayer youtube;
            ScoreViewer scoreViewer;

            Session session;
            session.title = "Hotel California (ソロ)"_jp;
            session.artist = "Eagles";
            session.sourceType = SourceType::local;
            session.sourcePath = "C:/Music/hotel-california.mp3";
            session.bpm = 74.0;
            session.speedPercent = 80;

            const auto snap = [&] (juce::Component& c, int w, int h, const juce::String& name)
            {
                c.setSize (w, h);
                c.setVisible (true);
                const auto file = folder.getChildFile (name);
                if (savePng (c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f), file))
                    log << "wrote " << file.getFullPathName() << "\n";
            };

            // アプリのアイコン (実行ファイルのアイコンは、これを Resources/AppIcon/app-icon.png に写して使う)。
            // エクスプローラーで見える exe のアイコンは黒 (作者の指示)。ウィンドウのアイコンはテーマのアクセントの色 (Main.cpp)
            if (savePng (Icons::renderAppIcon (512, juce::Colours::black), folder.getChildFile ("app-icon.png")))
                log << "wrote app-icon.png\n";

            // 数字の入力の確かめ (画面ではなく、部品の動きをまねて、結果を log.txt に書く)
            {
                // ずらし: 欄に「25」と入れて Enter → onChange に 25 が来る
                OffsetControl offset;
                int received = 0;
                offset.onChange = [&received] (int ms) { received = ms; };
                offset.setSize (300, 30);
                for (auto* child : offset.getChildren())
                    if (auto* label = dynamic_cast<juce::Label*> (child))
                    {
                        label->showEditor();
                        auto* editor = label->getCurrentTextEditor();
                        log << "  editor=" << (editor != nullptr ? "yes" : "no");
                        if (editor != nullptr)
                        {
                            editor->setText ("25");
                            log << " text=" << editor->getText();
                            // Enter: TextEditor は「Enter が押された」をメッセージで後から知らせる。ここではその知らせを直接渡す
                            // (0x10003002 は JUCE の TextEditor の中の番号 returnKeyMessageId)
                            static_cast<juce::Component*> (editor)->handleCommandMessage (0x10003002);   // TextEditor では private のため、部品として呼ぶ
                        }
                        log << " label=" << label->getText() << " editing=" << (label->isBeingEdited() ? "yes" : "no") << "\n";
                    }
                log << "check offset entry: " << received << (received == 25 ? " OK" : " NG") << "\n";

                // BPM などのスライダー: 数字の欄のダブルクリックでは値を戻さない。スライダーの部分では戻す
                WheelSlider slider;
                slider.setRange (40.0, 300.0, 1.0);
                slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 24);
                slider.setDoubleClickReturnValue (true, 100.0);
                slider.setSize (300, 30);
                slider.setValue (150.0);
                juce::Label* box = nullptr;
                for (auto* child : slider.getChildren())
                    if (auto* label = dynamic_cast<juce::Label*> (child))
                        box = label;

                const auto doubleClickOn = [&slider] (juce::Component* target)
                {
                    const auto now = juce::Time::getCurrentTime();
                    const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), {}, {},
                                              juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f,
                                              target, target, now, {}, now, 2, false);
                    slider.mouseDoubleClick (e);
                };
                doubleClickOn (box);
                const auto afterBox = slider.getValue();
                doubleClickOn (&slider);
                const auto afterSlider = slider.getValue();
                log << "check slider double-click: text box -> " << afterBox << ", slider -> " << afterSlider
                    << ((box != nullptr && juce::exactlyEqual (afterBox, 150.0) && juce::exactlyEqual (afterSlider, 100.0)) ? " OK" : " NG") << "\n";
            }

            // 真っ黒 (OLED・深夜) も同じ画面を撮る (作者の指示で足したテーマ)
            for (auto colour : { ColourTheme::Light, ColourTheme::Dark, ColourTheme::Oled })
            {
                theme.setColourTheme (colour);
                const juce::String suffix = colour == ColourTheme::Light ? "_light.png"
                                          : colour == ColourTheme::Oled  ? "_oled.png" : "_dark.png";

                auto listOwner = std::make_unique<SessionListScreen> (library, setlistStore, theme, listSettings);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                auto& list = *listOwner;
                list.showTab (SessionListScreen::Tab::sessions);
                snap (list, 1280, 800, "list" + suffix);
                snap (list, 1920, 1080, "list_wide" + suffix);   // 大きな画面: 列が左に寄り、右に余白が残るか
                list.setSize (1280, 800);

                // セットリストのタブ: 1つ目を開き、曲の追加パネルを出した状態
                list.showTab (SessionListScreen::Tab::setlists);
                snap (list, 1280, 800, "setlists" + suffix);
                list.openFirstSetlistForSnapshot();
                snap (list, 1280, 800, "setlists_open" + suffix);

                // キーボード操作の枠 (セッションの行を選んでいる状態)
                list.showTab (SessionListScreen::Tab::sessions);
                list.showKeyboardNavigationForSnapshot();
                snap (list, 1280, 800, "list_keyboard" + suffix);

                auto practiceOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, session);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                auto& practice = *practiceOwner;
                snap (practice, 1280, 800, "practice" + suffix);
                snap (practice, 1280, 720, "practice_small" + suffix);   // いちばん小さいウィンドウ: 下の帯が2段になるか

                // 音色の自動切り替えの印 (再生バーの上の「↓番号」)。音源が無いと長さが 0 で描かれないので、再生バーだけを写す
                {
                    TimelineView bar;
                    bar.setState (90.0, 300.0, 0.0, 0.0, false);
                    bar.setToneMarks ({ { 0.0, 1 }, { 60.0, 2 }, { 150.0, 3 } }); bar.setBpmMarks ({ { 90.0, 140.0 }, { 200.0, 96.0 } });   // BPM の変化の印 (バーの下)
                    snap (bar, 820, 56, "timeline_tonemarks" + suffix);
                }
                snap (practice, 1920, 1080, "practice_wide" + suffix);   // 大きな画面: 下の帯の余白がグループの間に分かれるか
                practice.setSize (1280, 800);

                // PDF のタブ譜: リード・バッキング (PDF の1つ目・2つ目) の右に「1ページ ○ 小節」
                {
                    Session pdfSession = session;
                    pdfSession.tab().path = "C:/Tabs/hotel-california.pdf";
                    pdfSession.tabs[(size_t) pdfSession.addTab()].path = "C:/Tabs/hotel-california-backing.pdf";
                    auto pdfScreenOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, pdfSession);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                    auto& pdfScreen = *pdfScreenOwner;
                    snap (pdfScreen, 1280, 800, "practice_pdf" + suffix);
                }

                // ローカル音源をタブ譜と入れ替えたとき: 左の大きな枠に時刻と音源の名前
                {
                    Session swappedSession = session;
                    swappedSession.videoInMainArea = true;
                    auto swappedOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, swappedSession);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                    auto& swapped = *swappedOwner;
                    snap (swapped, 1280, 800, "practice_local_swapped" + suffix);
                }

                // ラジアルメニュー: 何も選んでいない / 「再生・停止」を選んでいる / 画面の左上の端で開いた
                {
                    const auto base = practice.createComponentSnapshot (practice.getLocalBounds(), true, 1.0f);
                    const auto drawMenu = [&] (juce::Point<int> cursor, juce::Point<float> mouse, const juce::String& name)
                    {
                        std::vector<RadialMenu::Item> items {
                            { "再生・停止"_jp, {} }, { "ループ解除"_jp, {} }, { "右の音色プリセット"_jp, {} },
                            { "ギターミュート"_jp, {} }, { "メトロノームオン・オフ"_jp, {} }, { "音源ミュート"_jp, {} },
                            { "左の音色プリセット"_jp, {} }, { "トラック切り替え"_jp, {}, false } };
                        RadialMenu::Window menu (std::move (items));
                        menu.setSize (1280, 800);
                        menu.placeAround (cursor);
                        menu.updateHover (mouse);
                        menu.finishAnimationForTest();

                        auto image = base.createCopy();
                        {
                            juce::Graphics g (image);
                            g.drawImageAt (menu.createComponentSnapshot (menu.getLocalBounds(), true, 1.0f), 0, 0);
                        }
                        if (savePng (image, folder.getChildFile (name + suffix)))
                            log << "wrote " << name << suffix << "\n";
                    };
                    drawMenu ({ 620, 400 }, { 620.0f, 400.0f }, "radial_idle");
                    drawMenu ({ 620, 400 }, { 625.0f, 230.0f }, "radial_hover");
                    drawMenu ({ 60, 50 }, { 60.0f, 50.0f }, "radial_edge");
                }

                // 曲名だけで作ったセッション (音源もタブ譜も無い): タブ譜の枠の真ん中で選んでもらう
                {
                    Session empty;
                    empty.title = "New song";
                    auto emptyScreenOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, empty);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                    auto& emptyScreen = *emptyScreenOwner;
                    snap (emptyScreen, 1280, 800, "practice_empty" + suffix);
                }

                // 開いた直後の「読み込み中…」(YouTube の準備ができるまで。書き出しではネットに出ないので、ずっとこの状態)
                {
                    Session loadingSession;
                    loadingSession.title = "Loading";
                    loadingSession.sourceType = SourceType::youtube;
                    loadingSession.youtubeUrl = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
                    auto loadingScreenOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, loadingSession);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                    auto& loadingScreen = *loadingScreenOwner;
                    snap (loadingScreen, 1280, 800, "practice_loading" + suffix);
                }

                // オフラインモード (作者の指示 2026-12-26): つながっていないときの YouTube のセッション。
                // MainComponent が重ねる右上のアイコンと右下の通知も、同じ場所に描き足す
                {
                    NetworkMonitor::setForcedOffline (true);
                    Session offlineSession;
                    offlineSession.title = "Offline";
                    offlineSession.sourceType = SourceType::youtube;
                    offlineSession.youtubeUrl = "https://www.youtube.com/watch?v=dQw4w9WgXcQ";
                    auto offlineScreenOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, offlineSession);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                    auto& offlineScreen = *offlineScreenOwner;
                    offlineScreen.setSize (1280, 800);
                    offlineScreen.setVisible (true);
                    auto image = offlineScreen.createComponentSnapshot (offlineScreen.getLocalBounds(), true, 1.0f);
                    {
                        juce::Graphics g (image);
                        Icons::draw (g, Icons::offline, juce::Rectangle<float> (1280.0f - 5.0f - 14.0f, 5.0f, 14.0f, 14.0f),
                                     offlineScreen.findColour (ThemeColourIds::textMuted));
                        OfflineToast toast;
                        offlineScreen.addChildComponent (toast);
                        toast.place (offlineScreen.getLocalBounds());
                        toast.setVisible (true);
                        g.drawImageAt (toast.createComponentSnapshot (toast.getLocalBounds(), true, 1.0f), toast.getX(), toast.getY());
                        offlineScreen.removeChildComponent (&toast);
                    }
                    NetworkMonitor::setForcedOffline (false);
                    if (savePng (image, folder.getChildFile ("practice_offline" + suffix)))
                        log << "wrote practice_offline" << suffix << "\n";
                }

                // フリー演奏のタブ (一覧の中の練習画面)。保存先は使い捨てのファイルに向ける (本当の free-play.json を書き換えない)
                {
                    const juce::TemporaryFile freeFile (".json");
                    FreePlayStore::fileOverride() = freeFile.getFile();
                    auto freeListOwner = std::make_unique<SessionListScreen> (library, setlistStore, theme, listSettings);   // 大きいので、スタックに置かない
                    auto& freeList = *freeListOwner;
                    freeList.createFreePlay = [&]
                    {
                        return std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer,
                                                                FreePlayStore::load(), SessionOpenContext::forFreePlay());
                    };
                    freeList.createTuner = [&] { return std::make_unique<TunerPanel> (engine); };
                    freeList.showTab (SessionListScreen::Tab::free);
                    snap (freeList, 1280, 800, "free" + suffix);

                    // 大きなメトロノーム (左の枠に出す)
                    appSettings.setFreePlayBigMetronome (true);
                    freeList.showTab (SessionListScreen::Tab::sessions);
                    freeList.showTab (SessionListScreen::Tab::free);
                    snap (freeList, 1280, 800, "free_bigmetronome" + suffix);
                    appSettings.setFreePlayBigMetronome (false);

                    // 大きなメトロノームの拍の光 (小節の頭・最後の拍)。上下・右で切れていないか
                    for (const int beat : { 0, 3 })
                    {
                        MetronomeDots glowDots;
                        glowDots.setLarge (true);
                        glowDots.setState (4, 4, beat);
                        snap (glowDots, 760, 253, "metronome_glow" + juce::String (beat) + suffix);
                    }

                    // テンポとずらしの枠 (真ん中の「0 ms」は入力欄の見た目)
                    {
                        OffsetControl offset;
                        snap (offset, 280, 32, "offset_control" + suffix);
                    }

                    // 録音のボタン: ふだん・数えている (3)・録音中 (濃い・薄い)
                    {
                        struct State { int countdown; bool recording; float pulse; const char* name; };
                        for (const auto& state : { State { 0, false, 1.0f, "record_idle" }, State { 3, false, 1.0f, "record_countdown" },
                                                   State { 0, true, 1.0f, "record_on" }, State { 0, true, 0.0f, "record_on_dim" } })
                        {
                            RecordButton recordButton (engine, appSettings);
                            recordButton.showStateForSnapshot (state.countdown, state.recording, state.pulse);
                            snap (recordButton, 56, 56, state.name + suffix);
                        }
                    }

                    // 録音の保存の画面 (試聴の位置・トリムを決めて)。録音の代わりに、強弱のある音を一時ファイルに書く
                    {
                        const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("snapshot-recording", ".wav", false);
                        juce::AudioBuffer<float> fake (2, 48000 * 20);
                        for (int i = 0; i < fake.getNumSamples(); ++i)
                        {
                            const auto t = i / 48000.0;
                            const auto envelope = (float) (0.15 + 0.6 * std::abs (std::sin (t * 1.3)) * std::exp (-std::fmod (t, 0.5) * 6.0));
                            fake.setSample (0, i, envelope * (float) std::sin (juce::MathConstants<double>::twoPi * 196.0 * t));
                            fake.setSample (1, i, fake.getSample (0, i));
                        }
                        juce::String error;
                        AudioExport::writeWav (fake, 0, fake.getNumSamples(), 48000.0, temp, error);
                        {
                            RecordingSaveDialog dialog (engine, appSettings, temp);
                            dialog.setSize (1280, 800);
                            dialog.setStateForSnapshot (7.4, 1.5, 17.0);
                            snap (dialog, 1280, 800, "record_save" + suffix);
                        }
                        temp.deleteFile();
                    }

                    // 拍子の入力 (フリー演奏のカードの拍子を押したとき)
                    {
                        MeterInput meterInput;
                        meterInput.setSize (MeterInput::preferredWidth, MeterInput::preferredHeight);
                        meterInput.open (7, 8, {});
                        snap (meterInput, MeterInput::preferredWidth, MeterInput::preferredHeight, "meter_input" + suffix);
                        meterInput.close();
                    }

                    // フリー演奏で拍子を押したところ (右のパネルのカード・左の枠の大きなメトロノーム)
                    for (const bool big : { false, true })
                    {
                        appSettings.setFreePlayBigMetronome (big);
                        auto freeScreen = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer,
                                                                           FreePlayStore::load(), SessionOpenContext::forFreePlay());
                        freeScreen->setSize (1216, 700);
                        freeScreen->openMeterInputForSnapshot();
                        snap (*freeScreen, 1216, 700, (big ? "free_meter_big" : "free_meter") + suffix);
                    }
                    appSettings.setFreePlayBigMetronome (false);

                    // 一覧でチューナーを開いたところ
                    freeList.showTab (SessionListScreen::Tab::sessions);
                    freeList.openTunerForSnapshot();
                    snap (freeList, 1280, 800, "list_tuner" + suffix);
                    freeList.showTab (SessionListScreen::Tab::sessions);   // チューナーを閉じる
                    FreePlayStore::fileOverride() = juce::File();
                }

                // 新しいセッションを作る画面
                {
                    // 新しいセッションのポップアップ (一覧の上に重ねる。作者の指示)
                    auto* setup = new SessionSetupScreen (scoreViewer);
                    setup->setSize (SessionSetupScreen::preferredWidth, SessionSetupScreen::preferredHeight);
                    AppPanelOverlay setupOverlay ("新しいセッション"_jp, setup,
                                                  SessionSetupScreen::preferredWidth, SessionSetupScreen::preferredHeight);
                    snap (setupOverlay, 1280, 800, "setup" + suffix);
                }

                // セットリストから開いたとき (速度・ループに「セトリ専用」)
                {
                    SetlistEntry::Overrides overrides;
                    overrides.speed = 0.9;
                    PlaybackSettingsResolver resolver (overrides);
                    auto working = resolver.makeWorkingCopy (session);
                    SessionScreen fromSetlist (engine, store, theme, appSettings, youtube, scoreViewer, working,
                                               SessionOpenContext::forSetlist ("sample", "entry"), resolver);
                    SetlistBar::Info info;
                    info.setlistName = "11月ライブ"_jp;
                    info.position = 3;
                    info.count = 8;
                    info.nextTitle = "Crazy Train";
                    info.hasPrevious = info.hasNext = true;
                    fromSetlist.setSetlistInfo (info);
                    snap (fromSetlist, 1280, 800, "practice_setlist" + suffix);

                    fromSetlist.startCountdownForSnapshot();   // タブ譜が無いので、画面の部品で数字を出す
                    snap (fromSetlist, 1280, 800, "practice_countdown" + suffix);
                }

                SettingsPanel panel (appSettings, theme, engine.getDeviceManager());
                snap (panel, panel.getWidth(), panel.getHeight(), "settings" + suffix);

                // 設定をアプリの中に重ねたとき (上の帯: 題の左に戻る矢印。作者の指示でアプリ中そろえる)
                {
                    auto* content = new juce::Component();
                    content->setSize (600, 300);
                    AppPanelOverlay overlay ("設定"_jp, content, 600, 300);
                    snap (overlay, 900, 520, "panel_overlay" + suffix);
                }

                TunerPanel tuner (engine);
                tuner.setTestFrequency (112.0);   // A2 (110Hz) より少し高い
                snap (tuner, TunerPanel::preferredWidth, TunerPanel::preferredHeight, "tuner_sharp" + suffix);
                tuner.setTestFrequency (110.2);   // ほぼ合っている
                snap (tuner, TunerPanel::preferredWidth, TunerPanel::preferredHeight, "tuner_ok" + suffix);

                // メトロノームのビジュアライザー: 4/4 の1拍目、6/8 の3拍目、9/8 の4拍目、12/8 の8拍目、止まっているとき (縦に並べる)。
                // 大きさは下の帯の中と同じ (116 x 46)。数が多いと何列かに折り返す
                {
                    juce::Image strip (juce::Image::ARGB, 116, 5 * 50, true);
                    {
                        juce::Graphics g (strip);
                        g.fillAll (theme.getPalette().panel);
                        MetronomeDots dots;
                        dots.setLookAndFeel (&juce::LookAndFeel::getDefaultLookAndFeel());
                        dots.setSize (116, 46);
                        const int states[][3] { { 4, 4, 0 }, { 6, 8, 2 }, { 9, 8, 3 }, { 12, 8, 7 }, { 4, 4, -1 } };
                        for (int i = 0; i < 5; ++i)
                        {
                            dots.setState (states[i][0], states[i][1], states[i][2]);
                            g.drawImageAt (dots.createComponentSnapshot (dots.getLocalBounds(), true, 1.0f), 0, i * 50);
                        }
                        dots.setLookAndFeel (nullptr);
                    }
                    if (savePng (strip, folder.getChildFile ("metronome_dots" + suffix)))
                        log << "wrote metronome_dots" << suffix << "\n";
                }

                // 大きな表示 (ドットをクリックしたとき)。7/8 の3拍目
                {
                    MetronomeBigWindow big;
                    big.getDots().setState (7, 8, 2);
                    snap (big, 260 + 7 * 110, 220, "metronome_big" + suffix);
                }
            }

            // 設定の「文字の大きさ」と「アクセントの色」を変えたとき (ダーク、120%、青)
            {
                theme.setTextScale (1.2f);
                theme.setCustomAccent (ThemeManager::parseHex ("#3B82F6"));

                auto practiceOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, session);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                auto& practice = *practiceOwner;
                snap (practice, 1280, 800, "practice_custom.png");

                // 再生バーの針: ふだん / バーの上 / 針の近く (縦に並べて1枚にする)
                {
                    juce::Image strip (juce::Image::ARGB, 700, 5 * 50, true);
                    {
                        juce::Graphics g (strip);
                        g.fillAll (theme.getPalette().background);
                        TimelineView bar;
                        bar.setSize (700, 44);
                        bar.setState (95.0, 240.0, 60.0, 120.0, true);
                        const std::pair<bool, bool> states[] { { false, false }, { true, false }, { true, true } };
                        for (int i = 0; i < 3; ++i)
                        {
                            bar.setTestHover (states[i].first, states[i].second);
                            g.drawImageAt (bar.createComponentSnapshot (bar.getLocalBounds(), true, 1.0f), 0, i * 50);
                        }

                        // メトロノームの開始位置の目印 / 拡大モード (ダブルクリックして押し続けたとき)
                        bar.setTestHover (false, false);
                        bar.setMarker (93.25);
                        g.drawImageAt (bar.createComponentSnapshot (bar.getLocalBounds(), true, 1.0f), 0, 3 * 50);
                        bar.setTestZoom (93.875);
                        g.drawImageAt (bar.createComponentSnapshot (bar.getLocalBounds(), true, 1.0f), 0, 4 * 50);
                    }
                    if (savePng (strip, folder.getChildFile ("timeline_states.png")))
                        log << "wrote timeline_states.png\n";
                }

                // TONE3000 を選んだとき (このPCにはまだ入っていないので、ダウンロードの案内が出る)
                {
                    Session pluginSession = session;
                    pluginSession.tonePresetId = pluginTonePresetId;
                    // プリセットのボタンの「1：名前」を見るため (ファイルは読まない。名前だけ)
                    pluginSession.toneSlots[0].tonePresetId = pluginTonePresetId;
                    pluginSession.toneSlots[0].pluginPath = "C:\\Program Files\\Common Files\\VST3\\Archetype Gojira X.vst3";
                    pluginSession.toneSlots[1].tonePresetId = namTonePresetId;
                    pluginSession.toneSlots[1].namModelPath = "C:\\NAM\\Plexi Crunch.nam";
                    pluginSession.tab().preset = 1;
                    auto pluginPracticeOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, pluginSession);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                    auto& pluginPractice = *pluginPracticeOwner;
                    snap (pluginPractice, 1280, 1000, "practice_tone3000.png");   // 音色の枠の下 (プリセット) まで見えるよう高く
                }

                // 右クリックのメニュー (作者の指示: 大きく、アプリの見た目に揃える)。LookAndFeel の描き方で、窓を出さずに描く
                {
                    auto& lf = practice.getLookAndFeel();
                    const juce::StringArray items { "開始位置を解除 (音源の頭から流す)"_jp, "開始位置へ移動"_jp, "-", "この切り替えを消す"_jp };
                    int width = 0, height = 0;
                    for (const auto& text : items)
                    {
                        int w = 0, h = 0;
                        lf.getIdealPopupMenuItemSize (text, text == "-", -1, w, h);
                        width = juce::jmax (width, w);
                        height += h;
                    }
                    const auto border = lf.getPopupMenuBorderSize();
                    juce::Image menu (juce::Image::ARGB, width + border * 2 + 40, height + border * 2 + 40, true);
                    {
                        juce::Graphics g (menu);
                        g.fillAll (theme.getPalette().background);
                        g.setOrigin (20, 20);
                        lf.drawPopupMenuBackground (g, width + border * 2, height + border * 2);
                        int y = border;
                        for (int i = 0; i < items.size(); ++i)
                        {
                            const auto& text = items[i];
                            int w = 0, h = 0;
                            lf.getIdealPopupMenuItemSize (text, text == "-", -1, w, h);
                            lf.drawPopupMenuItem (g, { border, y, width, h }, text == "-", i != 3, i == 1, i == 0, false,
                                                  text, {}, nullptr, nullptr);
                            y += h;
                        }
                    }
                    if (savePng (menu, folder.getChildFile ("popup_menu.png")))
                        log << "wrote popup_menu.png\n";
                }

                // 下の帯を右へたたんだとき (作者の指示: 右下に ◀ だけ残り、タブ譜・動画が下まで伸びる)。
                // 設定は一時ファイルなので、作者の設定は変わらない
                {
                    appSettings.setBottomBarCollapsed (true);
                    auto collapsedOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, session);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                    auto& collapsed = *collapsedOwner;
                    snap (collapsed, 1280, 800, "practice_bar_collapsed.png");

                    // 音源のカードもたたんだとき (「◀」の右端がカードとそろうか)
                    appSettings.setVideoCardCollapsed (true);
                    auto bothCollapsedOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, session);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                    auto& bothCollapsed = *bothCollapsedOwner;
                    snap (bothCollapsed, 1280, 800, "practice_bar_and_source_collapsed.png");
                    appSettings.setVideoCardCollapsed (false);
                    appSettings.setBottomBarCollapsed (false);
                }

                // 右のパネルを隠したとき (左の大きな枠の左右の余白がそろうか。作者の指示 2026-12-25)
                {
                    appSettings.setSidePanelVisible (false);
                    auto hiddenPanelOwner = std::make_unique<SessionScreen> (engine, store, theme, appSettings, youtube, scoreViewer, session);   // 大きいので、スタックに置かない (Debug で 1 MB を超えて落ちた)
                    auto& hiddenPanel = *hiddenPanelOwner;
                    snap (hiddenPanel, 1280, 800, "practice_panel_hidden.png");
                    appSettings.setSidePanelVisible (true);
                }

                // 設定の色の輪 (作者の指示: カラーホイール)
                {
                    ColourWheel wheel (theme.getPalette().accent);
                    juce::Image image (juce::Image::ARGB, wheel.getWidth() + 20, wheel.getHeight() + 20, true);
                    {
                        juce::Graphics g (image);
                        g.fillAll (theme.getPalette().panel);
                        g.drawImageAt (wheel.createComponentSnapshot (wheel.getLocalBounds(), true, 1.0f), 10, 10);
                    }
                    if (savePng (image, folder.getChildFile ("colour_wheel.png")))
                        log << "wrote colour_wheel.png\n";
                }

                // チューナーを開いたとき (後ろが暗くなる)
                practice.perform (Command::toggleTuner);
                snap (practice, 1280, 800, "practice_tuner.png");
                practice.perform (Command::toggleTuner);

                // 音色の設定 (NAM)。ファイル名だけ入れる (ファイルは読まない)
                {
                    Session toneSession = session;
                    toneSession.tonePresetId = namTonePresetId;
                    toneSession.namModelPath = "C:/Models/Marsh 800_AgroTS9.nam";
                    toneSession.irPath = "C:/IRs/BD_RH_GatesOfHell.wav";
                    ToneDetailPanel tonePanel (engine, toneSession);
                    snap (tonePanel, ToneDetailPanel::preferredWidth, ToneDetailPanel::preferredHeight, "tone_panel.png");

                    // VST プラグインのとき: ノイズゲートは「オフ (VST)」で使えない
                    Session pluginSession = toneSession;
                    pluginSession.tonePresetId = pluginTonePresetId;
                    pluginSession.noiseGateDb = -50.0;
                    ToneDetailPanel pluginPanel (engine, pluginSession);
                    snap (pluginPanel, ToneDetailPanel::preferredWidth, ToneDetailPanel::preferredHeight, "tone_panel_vst.png");
                }

                SettingsPanel panel (appSettings, theme, engine.getDeviceManager());
                snap (panel, panel.getWidth(), panel.getHeight(), "settings_custom.png");

                // 動作ログの画面: 見本のログ (作者のログは読まない)
                {
                    const auto sampleLog = sampleFolder.getChildFile ("app.log");
                    sampleLog.replaceWithText ("2026-11-05 09:32:51 起動 (0.1.0)\n2026-11-05 09:33:37 画面: 練習画面\n"
                                               "2026-11-05 09:33:40 プラグインを読み込んだ\n"
                                               "2026-11-05 09:40:02 !! 落ちました: 例外 0xc0000005 場所 Archetype Misha Mansoor X.vst3 + 0x5c26ce\n"
                                               "2026-11-05 09:40:02 呼び出しの流れ:\n0: suguhiku: juce::SystemStats::getStackBacktrace + 0x86\n"
                                               "2026-11-05 09:41:10 !! 前回は正しく終了していません (落ちたか、強制終了された)。最後の記録: !! 落ちました: …\n"
                                               "2026-11-05 09:41:10 起動 (0.1.0)\n"_jp);
                    AppLog::fileOverride() = sampleLog;
                    DebugLogPanel debugPanel;
                    snap (debugPanel, DebugLogPanel::preferredWidth, DebugLogPanel::preferredHeight, "debug_log.png");
                    AppLog::fileOverride() = juce::File();
                }

                theme.setTextScale (1.0f);
                theme.setCustomAccent (std::nullopt);
            }
        }

        // 細部の確認用に、いくつかの文言を大きく描く
        {
            const MetalLogoParams params;
            const juce::Font font (juce::FontOptions (theme.getMetalTypeface()));
            const juce::StringArray texts { getFixedText (FixedTextId::DeathMetalMode), getFixedText (FixedTextId::Play),
                                            getFixedText (FixedTextId::Metronome), getFixedText (FixedTextId::NewSession) };
            constexpr int rowHeight = 320, width = 1800;
            juce::Image detail (juce::Image::RGB, width, rowHeight * texts.size(), true);
            {
                // Windows の JUCE 8 では Image は Direct2D の画像で、Graphics を消したときに書き込まれる
                juce::Graphics g (detail);
                g.fillAll (Palette::deathMetal().background);

                for (int i = 0; i < texts.size(); ++i)
                {
                    const auto logo = MetalLogoGenerator::generate (texts[i], font, params, MetalLogoGenerator::seedFor (texts[i]));
                    g.setColour (Palette::deathMetal().logoText);
                    g.fillPath (logo, juce::RectanglePlacement (juce::RectanglePlacement::centred)
                                          .getTransformToFit (MetalLogoGenerator::getLogoArea (logo, params),
                                                              juce::Rectangle<int> (0, i * rowHeight, width, rowHeight).reduced (10).toFloat()));
                }
            }

            const auto detailFile = folder.getChildFile ("logos_detail.png");
            if (savePng (detail, detailFile))
                log << "wrote " << detailFile.getFullPathName() << "\n";
        }

        // 延長 (Step 3) だけの確認用: 元の形を赤、延長後の輪郭を白い線で重ねる
        {
            MetalLogoParams plain, extended;
            plain.tipExtend = 0.0f;
            plain.spikeProbability = 0.0f;
            extended.spikeProbability = 0.0f;
            plain.margin = extended.margin = 0.0f;

            const juce::Font font (juce::FontOptions (theme.getMetalTypeface()));
            const juce::StringArray texts { "新再生"_jp, "セッション"_jp, "デスメタル"_jp };
            constexpr int rowHeight = 360, width = 1500;
            juce::Image overlay (juce::Image::RGB, width, rowHeight * texts.size(), true);
            {
                juce::Graphics g (overlay);
                g.fillAll (juce::Colours::black);

                for (int i = 0; i < texts.size(); ++i)
                {
                    const auto seed = MetalLogoGenerator::seedFor (texts[i]);
                    auto a = MetalLogoGenerator::generate (texts[i], font, plain, seed);
                    auto b = MetalLogoGenerator::generate (texts[i], font, extended, seed);

                    // 延長で外接矩形が広がるので、元の位置を合わせ直す (どちらも左上が原点になっている)
                    const auto cell = juce::Rectangle<int> (0, i * rowHeight, width, rowHeight).reduced (10).toFloat();
                    const auto t = juce::RectanglePlacement (juce::RectanglePlacement::centred).getTransformToFit (b.getBounds(), cell);
                    a.applyTransform (juce::AffineTransform::translation (b.getBounds().getX() - a.getBounds().getX(), 0.0f));

                    g.setColour (juce::Colours::red.withAlpha (0.6f));
                    g.fillPath (a, t);
                    g.setColour (juce::Colours::white);
                    g.strokePath (b, juce::PathStrokeType (1.5f), t);
                }
            }

            const auto overlayFile = folder.getChildFile ("logos_extend.png");
            if (savePng (overlay, overlayFile))
                log << "wrote " << overlayFile.getFullPathName() << "\n";
        }

        const auto sheetFile = folder.getChildFile ("logos.png");
        if (savePng (renderLogoSheet (theme, log), sheetFile))
            log << "wrote " << sheetFile.getFullPathName() << "\n";
    }

    folder.getChildFile ("log.txt").replaceWithText (log);
    return log;
}

#endif
