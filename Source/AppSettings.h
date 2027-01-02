#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

// アプリ全体の操作の設定 (設定画面の「一般」)。セッションではなく、アプリの設定ファイルに保存する
// 値が変わると sendChangeMessage() で知らせる (開いている練習画面がすぐに反映する)
class AppSettings final : public juce::ChangeBroadcaster
{
public:
    explicit AppSettings (juce::PropertiesFile& file);

    // 「◀◀」「▶▶」と ← → キーで移動する秒数
    int getSkipSeconds() const noexcept { return skipSeconds; }
    void setSkipSeconds (int seconds);

    // 再生ボタンの待ち時間 (秒)。「▶ 再生」を押してから、ギターに手を戻すまでの時間。0 ならすぐに始める
    int getPreStartDelaySeconds() const noexcept { return preStartDelaySeconds; }
    void setPreStartDelaySeconds (int seconds);
    static constexpr int maxPreStartDelaySeconds = 10;
    static constexpr int defaultPreStartDelaySeconds = 3;   // 【仮決め】

    // セットリストのカウントダウン (秒)。曲が終わって次の曲を始めるときと、「次の曲」「前の曲」「通し再生を再開」のとき
    // (setlist-mode.md 7.1)。作者の指示で、再生ボタンの待ち時間とは別にし、セットリストの中ではひとつにした
    int getSongGapSeconds() const noexcept { return songGapSeconds; }
    void setSongGapSeconds (int seconds);
    static constexpr int maxSongGapSeconds = 30;
    static constexpr int defaultSongGapSeconds = 3;

    // ギターの総音量 (%)。曲ごとのミキサーの「ギター」に、さらに掛ける (ギターが全体的に大きいとき用。作者の指示)
    int getGuitarMasterPercent() const noexcept { return guitarMasterPercent; }
    void setGuitarMasterPercent (int percent);
    static constexpr int maxGuitarMasterPercent = 150;

    // 一覧のフォルダ。セッションが1つも入っていないフォルダも残すため、名前の一覧をここに保存する
    // (どのセッションがどのフォルダかは、セッションのファイルの "folder" に書く)
    juce::StringArray getSessionFolders() const;
    void setSessionFolders (const juce::StringArray& names);

    // 一覧で選んでいるフォルダ: "all" (すべて)、"none" (フォルダなし)、"folder:名前"
    juce::String getSessionFolderFilter() const;
    void setSessionFolderFilter (const juce::String& filter);

    // 一覧の左の「フォルダー」の枠の幅 (枠を並べる場所の幅に対する割合。ドラッグで変える。作者の指示)
    double getFolderPanelFraction() const;
    void setFolderPanelFraction (double fraction);

    // 一覧の並び替え (列の見出しの ↓↑)。key は SessionSort::toString の名前。既定は「最後の練習日」の新しい順
    juce::String getSessionSortKey() const;
    bool getSessionSortAscending() const;
    void setSessionSort (const juce::String& key, bool ascending);

    // 一覧で開いていたセットリスト (練習画面から戻ったときと、次の起動のときに開いたままにする)
    juce::StringArray getExpandedSetlists() const;
    void setExpandedSetlists (const juce::StringArray& setlistIds);

    // ホイール1目盛りで変わる量 (設計書 4.3)
    struct WheelSteps
    {
        int speedPercent = 5;   // 速度 (%)
        int bpm = 1;            // BPM
        int volumePercent = 5;  // 音量 (%。ミキサーの値 1.0 = 100%)
        int offsetMs = 10;      // ずらし (ms)
    };
    const WheelSteps& getWheelSteps() const noexcept { return wheel; }
    void setWheelSteps (const WheelSteps& steps);

    // 練習画面の右パネル (動画・音色・ミキサー) の幅。境目のバーを引っ張って変える
    int getSidePanelWidth() const noexcept { return sidePanelWidth; }
    void setSidePanelWidth (int width);
    static constexpr int minSidePanelWidth = 340, maxSidePanelWidth = 760;

    // タブ譜の小節を同じ幅で並べるか (練習画面のトグル)
    bool getScoreEqualBars() const noexcept { return scoreEqualBars; }
    void setScoreEqualBars (bool equal);
    // 小節を同じ幅にしたときの 1 段の小節の数 (0 = 枠の幅に合わせて自動。2〜6 = その数)
    int getScoreBarsPerRow() const noexcept { return scoreBarsPerRow; }
    void setScoreBarsPerRow (int bars);

    // 練習画面の音源 (動画) のカードをたたんでいるか (カードの右上のボタン)
    bool getVideoCardCollapsed() const;
    void setVideoCardCollapsed (bool collapsed);

    // 練習画面の下の帯 (再生・速度・ループ・メトロノーム) を右へたたんでいるか (帯の右上の ▶ / 右下の ◀)
    bool getBottomBarCollapsed() const;
    void setBottomBarCollapsed (bool collapsed);

    // 練習画面の右のパネルを出しているか (「>」「<」)。どのセッションでも同じにする (作者の指示 2026-12-21)
    bool getSidePanelVisible() const;
    void setSidePanelVisible (bool visible);

    // 一覧画面で最後に開いていたタブ (0: セッション、1: セットリスト、2: フリー演奏。setlist-mode.md 4.1)
    int getLibraryTab() const noexcept { return libraryTab; }
    void setLibraryTab (int tab);

    // 画面を GPU (Direct2D) で描くか。false なら CPU (ソフトウェア) で描く。
    // 画面によっては (別の GPU につながったモニターなど) GPU のほうが遅く、アニメーションがガタつくことがあるため、選べるようにした
    bool getGpuRendering() const;

    // フリー演奏で、大きなメトロノームを左の大きな枠に出しているか (メトロノームのカードの入れ替えのボタン)
    bool getFreePlayBigMetronome() const;
    void setFreePlayBigMetronome (bool big);

    // 録音にメトロノームの音も入れるか (録音のボタンの右クリックのメニュー)
    bool getRecordMetronome() const;
    void setRecordMetronome (bool include);
    // 録音の保存の画面で最後に選んだ保存先・形式 ("wav" / "mp3")。保存先が空なら「ダウンロード」
    juce::String getRecordFolder() const;
    void setRecordFolder (const juce::String& path);
    juce::String getRecordFormat() const;
    void setRecordFormat (const juce::String& format);
    void setGpuRendering (bool useGpu);

    // 選べる範囲
    static constexpr int minSkipSeconds = 1, maxSkipSeconds = 30;

private:
    void save();

    juce::PropertiesFile& file;
    int skipSeconds = 5;
    int preStartDelaySeconds = defaultPreStartDelaySeconds;
    int songGapSeconds = defaultSongGapSeconds;
    int guitarMasterPercent = 100;
    WheelSteps wheel;
    int sidePanelWidth = 400;
    bool scoreEqualBars = false;
    int scoreBarsPerRow = 0;
    int libraryTab = 0;
};
