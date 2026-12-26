#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../Audio/AudioEngine.h"
#include "../Library/SessionLibrary.h"
#include "../Library/SetlistStore.h"
#include "../Session/PlaybackSettingsResolver.h"
#include "../Session/SessionOpenContext.h"
#include "../Setlist/SetlistPlayer.h"

class SessionScreen;
#include "../Theme/ThemeManager.h"
#include "../AppSettings.h"
#include "../Web/YouTubePlayer.h"
#include "../Web/ScoreViewer.h"
#include "../Platform/NetworkMonitor.h"
#include "OfflineNotice.h"

class LoadingOverlay;   // PracticeViews.h

// 画面の切り替えを担当する
//   セッション一覧 ─(新規)→ セッション作成 ─(練習を始める)→ セッション画面
//        ↑   └────────(開く)──────────────────────────────┘    │
//        └─────────────────(◀ 一覧)─────────────────────────────┘
class MainComponent final : public juce::Component, private juce::ChangeListener
{
public:
    MainComponent (AudioEngine& engine, SessionLibrary& library, SetlistStore& setlists, ThemeManager& theme, AppSettings& settings);

    // 起動して一覧を初めて描いた直後に呼ぶ (アプリがオーディオデバイスを開く。ウィンドウを先に出すため)
    std::function<void()> onFirstListShown;
    ~MainComponent() override;

    void resized() override;
    void paintOverChildren (juce::Graphics&) override;

private:
    void showList();
    void showSetup();
    void showSession (Session session, SessionOpenContext context = {}, PlaybackSettingsResolver resolver = {});
    // セットリストの曲を開き、startDelaySeconds 待ってから自動で再生を始める (setlist-mode.md 5、7)。負なら開くだけ
    void openSetlistEntryLater (const juce::String& setlistId, int entryIndex, double startDelaySeconds);
    void connectSetlist (SessionScreen& screen, const juce::String& setlistId, const juce::String& entryId);
    std::optional<SetlistPlayer> makeSetlistPlayer (const juce::String& setlistId, const juce::String& entryId);
    void openSessionLater (std::function<std::optional<Session> (MainComponent&)> load);
    // 人から受け取ったセッションの危ないものを、開く前に確かめる (セキュリティ)。開くと決まったら proceed を呼ぶ
    void checkBeforeOpening (Session session, std::function<void (Session)> proceed);
    void openSettings();
    void openLogoTuner();
    void openDebugLog();   // 動作ログ・クラッシュの記録 (設定画面のボタンから)

    // 画面のボタン処理の途中でその画面を破棄しないよう、切り替えは次のメッセージで行う
    void navigate (std::function<void (MainComponent&)> action);

    // 一覧で曲を押したとき: すぐに「読み込み中…」のポップアップを出し、それが画面に出てから action (重い読み込み) を始める
    // (作者の指示: 押したことが分かるように。読み込みの間はメッセージスレッドが止まるので、先に描いておかないと出ない)。
    // 一覧のほかの画面 (練習画面からセットリストの次の曲へ) では、ふつうの navigate と同じ
    void navigateWithLoadingPopup (std::function<void (MainComponent&)> action);
    void hideLoadingPopup();

    // 起動したあと、裏で作った WebView にキー入力を取られていたら、一覧に戻す (作者の指示: 起動してすぐ Enter で開けるように)
    void refocusListAfterStartup();
    std::unique_ptr<LoadingOverlay> loadingPopup;
    juce::Image listSnapshot;   // 曲を押したときの一覧の写し。練習画面の「読み込み中…」の後ろに出す
    void setScreen (std::unique_ptr<juce::Component> screen);

    AudioEngine& engine;
    SessionLibrary& library;
    SessionStore& store;
    SetlistStore& setlistStore;
    ThemeManager& theme;
    AppSettings& settings;
    std::unique_ptr<juce::Component> currentScreen;

    // 通し再生: 曲が終わったら次の曲へ進むか (「通し再生を止める」で false。次・前・再開で true に戻る)
    bool setlistAutoAdvance = true;

    // 通し再生で次・前の曲へ移るときに、前の曲の画面から取っておく状態 (メトロノーム・右のパネル)。
    // 次の曲を開いたら当てて消す。一覧から通し再生を始めたときは無い
    std::optional<SetlistCarryOver> setlistCarryOver;

    // YouTube のプレイヤー (WebView)。アプリの起動中に1つだけ作り、練習画面に貸す (実装指示 T5)
    YouTubePlayer youtubePlayer;
    ScoreViewer scoreViewer;   // タブ譜 (alphaTab) の WebView。これも1つだけ作って使い回す

    // 時間の計測 (実装指示 T5): 次に描画されたときに記録する
    struct PendingMark { juce::String label; double startMs; bool isFirstList; };
    std::optional<PendingMark> pendingPaintMark;
    double listShownAtMs = 0.0;
    bool firstListShown = false;
    double sessionOpenedAtMs = 0.0;

    // オフラインモード (作者の指示 2026-12-26): インターネットにつながっているかを 5 秒ごとに調べ、
    // つながっていなければ右下に通知 (5 秒) を出し、右上に小さなアイコンを出し続ける (paintOverChildren)
    NetworkMonitor network;
    OfflineToast offlineToast;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;   // つながった・切れた
    juce::Rectangle<int> offlineIconBounds() const;

    // デスメタルモードで、ロゴにしたボタンの元の文字列を出す
    juce::TooltipWindow tooltipWindow;

    // 開発用のロゴ調整ウィンドウ (Debug ビルドのみ)
    std::unique_ptr<juce::DocumentWindow> logoTuner;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
