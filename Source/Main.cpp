#include <juce_gui_extra/juce_gui_extra.h>
#include "Audio/AudioEngine.h"
#include "AppLog.h"
#include "Platform/CrashLog.h"
#include "Platform/TitleBar.h"
#include "Platform/Foreground.h"
#include "AppSettings.h"
#include "AppPaths.h"
#include "DevAudioCheck.h"
#include "DevSnapshots.h"
#include "Library/SessionLibrary.h"
#include "Library/SetlistStore.h"
#include "Theme/ThemeManager.h"
#include "UI/RenderingMode.h"
#include "UI/MainComponent.h"
#include "UI/Icons.h"
#include "TimingLog.h"

class GuitarPracticeApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise (const juce::String& commandLine) override
    {
       #if JUCE_DEBUG
        // 開発用の起動では、作者の動作ログに書かない
        if (commandLine.contains (DevSnapshots::commandLineFlag) || commandLine.contains (DevAudioCheck::pluginWindowTestFlag)
            || commandLine.contains (DevAudioCheck::pluginSlotsTestFlag)
            || commandLine.contains (DevAudioCheck::sourceLoadTestFlag)
            || commandLine.contains (DevAudioCheck::commandLineFlag))
            AppLog::setEnabled (false);

        // 開発用: わざと落ちて、落ちた場所が動作ログに書かれるかを確かめる。ログは指定のフォルダに書く
        if (commandLine.contains ("--crash-test"))
        {
            AppLog::fileOverride() = juce::File (commandLine.fromFirstOccurrenceOf ("--crash-test", false, false).trim().unquoted())
                                         .getChildFile ("app.log");
            AppLog::setEnabled (true);
            AppLog::noteStart (getApplicationVersion());
            CrashLog::install();
            juce::MessageManager::callAsync ([]
            {
                AppLog::write ("わざと落ちます"_jp);
                volatile int* nowhere = nullptr;
                *nowhere = 1;
            });
            return;
        }

        // 開発用: 画面とロゴを PNG に書き出して終わる (DevSnapshots.h)
        if (commandLine.contains (DevSnapshots::commandLineFlag))
        {
            DevSnapshots::renderAll (juce::File (commandLine.fromFirstOccurrenceOf (DevSnapshots::commandLineFlag, false, false)
                                                            .trim().unquoted()));
            quit();
            return;
        }

        // 開発用: ローカル音源を少しずつ展開する読み込みを確かめて終わる (DevAudioCheck.h)
        if (commandLine.contains (DevAudioCheck::sourceLoadTestFlag))
        {
            devTest = DevAudioCheck::startSourceLoadTest (commandLine, [this] { quit(); });
            return;
        }

        // 開発用: 作者のセッションを全部 (写しで) 練習画面で開いて動かして終わる (DevAudioCheck.h)
        if (commandLine.contains (DevAudioCheck::openAllSessionsFlag))
        {
            AppLog::setEnabled (false);
            devTest = DevAudioCheck::startOpenAllSessionsTest (commandLine, [this] { quit(); });
            return;
        }

        // 開発用: プラグインのスロット (VST の複数プリセット) を確かめて終わる (DevAudioCheck.h)
        if (commandLine.contains (DevAudioCheck::pluginSlotsTestFlag))
        {
            devTest = DevAudioCheck::startPluginSlotsTest (commandLine, [this] { quit(); });
            return;
        }

        // 開発用: プラグインの画面のウィンドウが開くかを確かめて終わる (DevAudioCheck.h)
        if (commandLine.contains (DevAudioCheck::pluginWindowTestFlag))
        {
            devTest = DevAudioCheck::startPluginWindowTest (commandLine, [this] { quit(); });
            return;
        }

        // 開発用: 起動の各段の時間を測って終わる (DevAudioCheck.h)
        if (commandLine.contains (DevAudioCheck::startupTimingFlag))
        {
            AppLog::setEnabled (false);
            DevAudioCheck::runStartupTiming (commandLine);
            quit();
            return;
        }

        // 開発用: メトロノームのクリックがいつ鳴るかを数えて終わる (DevAudioCheck.h)
        if (commandLine.contains (DevAudioCheck::metronomeCheckFlag))
        {
            AppLog::setEnabled (false);
            DevAudioCheck::runMetronomeCheck (commandLine);
            quit();
            return;
        }

        // 開発用: オーディオデバイスの一覧と、NAM の処理時間を確かめて終わる (DevAudioCheck.h)
        if (commandLine.contains (DevAudioCheck::commandLineFlag))
        {
            DevAudioCheck::run (commandLine);
            quit();
            return;
        }
       #else
        juce::ignoreUnused (commandLine);
       #endif

        // 起動の各段の時間 (timing.log。Debug だけ)。「1. 起動 → 一覧の表示」のうち、どこに時間がかかっているかを見る
        auto stepStart = TimingLog::now();
        TimingLog::mark ("1a. プロセスの開始 → アプリの処理の開始"_jp, TimingLog::processStart());
        const auto step = [&stepStart] (const juce::String& label)
        {
            TimingLog::mark (label, stepStart);
            stepStart = TimingLog::now();
        };

        // 動作ログ: 前回が正しく終わったかを記録し、落ちたときに場所を書くようにする
        AppLog::noteStart (getApplicationVersion());
        CrashLog::install();

        juce::PropertiesFile::Options options;
        options.applicationName = "GuitarPractice";
        options.folderName = "GuitarPractice";
        options.filenameSuffix = ".settings";
        options.osxLibrarySubFolder = "Application Support";
        properties.setStorageParameters (options);

        // 見た目 (通常／デスメタル)。既定のフォント「Meiryo UI」の設定も、通常モードの LookAndFeel が持つ
        themeManager = std::make_unique<ThemeManager> (*properties.getUserSettings());
        appSettings = std::make_unique<AppSettings> (*properties.getUserSettings());
        step ("1b. 動作ログ・設定・テーマ"_jp);

        // オーディオデバイスは、一覧を描いたあとで開く (openAudioDevice)。ASIO は開くのに 0.5 秒ほどかかり、
        // 前はその間、ウィンドウが出なかった。デバイスが無い・まだ開いていないときも、アプリは動くように作ってある
        audioEngine = std::make_unique<AudioEngine>();
        step ("1c. オーディオエンジンを作る"_jp);

        // ドキュメントの保存先の名前を「GuitarPractice」から「suguhiku」に変える (前のフォルダしか無いときだけ。AppPaths.h)
        switch (AppPaths::migrateDocumentsFolder())
        {
            case AppPaths::MigrationResult::moved:
                AppLog::write ("保存先のフォルダの名前を変えました: ドキュメント\\GuitarPractice → ドキュメント\\suguhiku"_jp);
                break;
            case AppPaths::MigrationResult::failed:
                AppLog::write ("保存先のフォルダの名前を変えられませんでした (前の GuitarPractice をそのまま使います)"_jp);
                break;
            case AppPaths::MigrationResult::nothingToDo:
                break;
        }

        sessionStore = std::make_unique<SessionStore>();
        sessionLibrary = std::make_unique<SessionLibrary> (*sessionStore);   // 走査は一覧画面を出すときに行う
        setlistStore = std::make_unique<SetlistStore>();
        step ("1d. 保存先の確認・セッションの記録"_jp);
        mainWindow = std::make_unique<MainWindow> (getApplicationName(), *audioEngine, *sessionLibrary, *setlistStore,
                                                   *themeManager, *appSettings, [this] { openAudioDevice(); });
        step ("1e. ウィンドウを作る"_jp);

        // 一覧が描かれないとき (ウィンドウが最小化されているなど) も、少し後には開く
        juce::Timer::callAfterDelay (2000, [this] { openAudioDevice(); });
    }

    // オーディオデバイスを開く (1回だけ)。一覧を描いたあと、または起動から 2 秒後の早いほう
    void openAudioDevice()
    {
        if (audioDeviceOpened || audioEngine == nullptr)
            return;

        audioDeviceOpened = true;
        const auto start = TimingLog::now();
        audioEngine->initialise (properties.getUserSettings()->getXmlValue (audioDeviceKey).get());
        TimingLog::mark ("1f. オーディオデバイスを開く (一覧を描いたあと)"_jp, start);
    }

    void shutdown() override
    {
        devTest = nullptr;   // 開発用のテスト (--plugin-window-test) で起動したとき
        mainWindow = nullptr;

        if (audioEngine == nullptr)   // --render-logos で起動したとき
            return;

        // まだ開いていなければ (起動してすぐ閉じた)、保存してある設定をそのまま残す
        if (audioDeviceOpened)
            if (auto state = audioEngine->createDeviceState())
                properties.getUserSettings()->setValue (audioDeviceKey, state.get());

        properties.saveIfNeeded();
        audioEngine = nullptr;   // プラグインもここで消える (落ちるならここ。だから「終了」はこの後に書く)
        setlistStore = nullptr;
        sessionLibrary = nullptr;
        sessionStore = nullptr;
        appSettings = nullptr;
        themeManager = nullptr;   // 画面がすべて消えてから、LookAndFeel を消す

        AppLog::write (AppLog::endMarker());   // 最後まで来た印。次の起動で「正しく終了したか」を見る
    }

    void systemRequestedQuit() override
    {
        if (audioEngine != nullptr)
            AppLog::write ("終了の要求"_jp);
        quit();
    }
    void anotherInstanceStarted (const juce::String&) override {}

private:
    class MainWindow final : public juce::DocumentWindow,
                             private juce::ChangeListener
    {
    public:
        MainWindow (const juce::String& name, AudioEngine& engine, SessionLibrary& library, SetlistStore& setlists,
                    ThemeManager& theme, AppSettings& settings, std::function<void()> onFirstListShown)
            : DocumentWindow (name,
                              juce::Desktop::getInstance().getDefaultLookAndFeel()
                                  .findColour (juce::ResizableWindow::backgroundColourId),
                              DocumentWindow::allButtons),
              themeManager (theme)
        {
            setUsingNativeTitleBar (true);
            auto* content = new MainComponent (engine, library, setlists, theme, settings);
            // アプリのアイコン (タスクバー・Alt+Tab) は、一覧を描いたあとで作る。初めて作るときは 0.2 秒ほどかかり (Debug)、
            // 前はその間、一覧が出なかった。描いたあとは今までどおり、テーマを変えたら作り直す
            content->onFirstListShown = [this, firstShown = std::move (onFirstListShown)]
            {
                iconReady = true;
                applyThemeToTitleBar();
                if (firstShown != nullptr)
                    firstShown();
            };
            setContentOwned (content, true);
            setResizable (true, true);
            setResizeLimits (1280, 720, 10000, 10000);   // いちばん小さくて 1280x720 (作者の指示)
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            // 起動したら前に出して、キー入力を受け取る (起動してすぐ Enter で一番上の曲を開けるように)。
            // ほかのアプリから起動すると toFront だけでは前に出ないので、Foreground で出す
            toFront (true);
            Foreground::bringToFront (getWindowHandle());
            RenderingMode::apply (settings.getGpuRendering());   // 画面の描き方 (GPU か CPU か。設定)

            applyThemeToTitleBar();
            TitleBar::hideIconAndTitle (getWindowHandle());
            // 一覧が描かれないとき (最小化で起動したなど) も、少し後にはアイコンを付ける
            juce::Timer::callAfterDelay (2000, [safe = juce::Component::SafePointer<MainWindow> (this)]
            {
                if (safe != nullptr && ! safe->iconReady)
                {
                    safe->iconReady = true;
                    safe->applyThemeToTitleBar();
                }
            });
            themeManager.addChangeListener (this);
        }

        ~MainWindow() override
        {
            themeManager.removeChangeListener (this);
        }

        void closeButtonPressed() override
        {
            AppLog::write ("アプリのウィンドウの × が押された"_jp);
            JUCEApplication::getInstance()->systemRequestedQuit();
        }

        // Ctrl+W でアプリを閉じる (× と同じ。未保存なら確認が出る。作者の指示 2026-12-27)。
        // どの画面でも、画面が使わなかったキーはここまで上がってくる。タブ譜・動画のページの上で押したときは、
        // ページがアプリに渡す (SessionScreen::handlePageKey)
        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress ('w', juce::ModifierKeys::ctrlModifier, 0))
            {
                AppLog::write ("Ctrl+W が押された"_jp);
                JUCEApplication::getInstance()->systemRequestedQuit();
                return true;
            }
            return DocumentWindow::keyPressed (key);
        }

    private:
        // 題名の帯 (Windows が描く帯) を、アプリの背景・文字の色にそろえる。テーマ・デスメタルモードを変えたときも。
        // タスクバー・Alt+Tab のアイコン (作者の指示: app-logo-1.svg) も、テーマのアクセントの色にする (作者の指示)
        void applyThemeToTitleBar()
        {
            const auto& palette = themeManager.getPalette();
            if (iconReady && palette.accent != iconAccent)
            {
                iconAccent = palette.accent;
                setIcon (Icons::renderAppIcon (256, iconAccent));
            }
            setBackgroundColour (palette.background);
            TitleBar::setColours (getWindowHandle(), palette.background.getARGB(), palette.text.getARGB(),
                                  palette.background.getPerceivedBrightness() < 0.5f);
        }

        void changeListenerCallback (juce::ChangeBroadcaster*) override { applyThemeToTitleBar(); }

        ThemeManager& themeManager;
        juce::Colour iconAccent;   // 今のアイコンの色 (同じ色なら作り直さない)
        bool iconReady = false;    // 一覧を描いたか (それまではアイコンを作らない)

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

    static constexpr const char* audioDeviceKey = "audioDevice";

    juce::ApplicationProperties properties;
    std::unique_ptr<AudioEngine> audioEngine;
    bool audioDeviceOpened = false;
    std::unique_ptr<SessionStore> sessionStore;
    std::unique_ptr<SessionLibrary> sessionLibrary;
    std::unique_ptr<SetlistStore> setlistStore;
    std::unique_ptr<ThemeManager> themeManager;
    std::unique_ptr<AppSettings> appSettings;
    std::unique_ptr<MainWindow> mainWindow;
    std::unique_ptr<juce::Timer> devTest;   // 開発用のテスト (Debug のみで使う)
};

START_JUCE_APPLICATION (GuitarPracticeApplication)
