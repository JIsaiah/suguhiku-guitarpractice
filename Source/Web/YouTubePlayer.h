#pragma once

#include <juce_gui_extra/juce_gui_extra.h>

// YouTube の埋め込みプレイヤー (設計書 v0.7 3.2、5.1、実装指示 T5)
//
// - WebView2 (別プロセス) の中で、同梱のページ (Resources/Web/youtube-player.html) を開き、
//   YouTube の公式プレイヤー API で操作する。音は YouTube から Windows の通常の出力に出る (アプリのミキサーは通らない)
// - ページは https://juce.backend/ の住所で開く。パソコン内のファイルとして開くと、
//   YouTube に埋め込み先が伝わらず、再生を拒否される (エラー 153)
// - WebView はアプリの起動中に1つだけ作り、作り直さずに使い回す。
//   一覧画面を表示した直後に prepare() で裏で準備しておき、練習画面では表示するだけにする
// - この部品は MainComponent の子のまま動かさない (親を替えると WebView が作り直されるおそれがあるため)。
//   練習画面は placeOver() で、表示する場所を指定する
class YouTubePlayer final : public juce::Component
{
public:
    struct State
    {
        bool pageReady = false;     // ページを読み込んだ
        bool apiReady = false;      // YouTube の API を読み込んだ (ネットが必要)
        bool videoReady = false;    // 動画を再生できる状態になった
        int playerState = -1;       // YouTube の状態: -1 未開始, 0 終了, 1 再生中, 2 一時停止, 3 読み込み中, 5 頭出し済み
        double time = 0.0, duration = 0.0, rate = 1.0;
        double receivedAtMs = 0.0;  // time を受け取った時刻 (位置の推定に使う)
    };

    YouTubePlayer();
    ~YouTubePlayer() override;

    // WebView を作ってページを読み込む (1回だけ。2回目以降は何もしない)
    void prepare();

    // 練習画面の target の上に表示する。target の位置・大きさが変わったら、もう一度呼ぶ
    // fullWidth: 高さは target に合わせ、左右はウィンドウ (親) の端から端まで広げる
    // (右のパネルを隠して動画を左右いっぱいに出すとき。作者の指示 2026-12-21)
    void placeOver (juce::Component& target, bool fullWidth = false);
    void hide();
    // 見せないが、ページは「見えている」ままにする (ウィンドウの外に置く)。
    // 一度も見えていないページでは、WebView2 (Chromium) が動画の再生を見えるまで待たせるため、
    // 右のパネルを隠したまま開いたセッションで、再生を押しても音が出なかった (作者の指摘 2027-01-02)
    void park();

    //==== 操作 (メッセージスレッドから) ====
    void load (const juce::String& videoId, double startSeconds);
    void unload();
    void play();
    void pause();
    void seek (double seconds);
    void setRate (double rate);
    void setVolume (double gain);   // ミキサーの値 (0〜1.5)。YouTube の音量は 0〜100 なので、1.0 以上は 100
    void setLoop (double startSeconds, double endSeconds, bool enabled);
    // マウスのカーソルを隠す・出す (作者の指示: 大きな枠の上で 3 秒動かさないと消える)。変わったときだけ送る
    void setCursorHidden (bool hidden);
    void showCountdown (int number, const juce::String& caption = {});   // 動画の上に大きく出す。0 なら消す
    // 動画のまわり (16:9 の枠の外) の色と、案内の文字 (読み込めないときなど) の色。
    // 覚えておき、ページを読み込み直したときにも送る
    void setBackground (juce::Colour colour, juce::Colour text);
    // 右のパネルを出す「<」を、動画の右端に重ねて出すか (右のパネルを隠して、動画を左右いっぱいに出しているとき)。
    // 押すと onShowPanel。変わったときだけ送り、ページを読み込み直したときにも送る
    void setPanelButtonShown (bool shown);
    // 動画の枠の角を丸くする (右のパネルの音源のカードの中に出すとき。ほかの枠・カードと同じ形に。作者の指示 2026-12-25)。
    // radius 0 で四角に戻す。outside は角の外の色 (カードの色)、border は枠の線の色
    void setCorners (float radius, juce::Colour outside, juce::Colour border);
    void warmUp();   // 音を消して一瞬だけ再生して止め、動画の読み込みを済ませる (再生を始めたときの待ちを無くす)
    // オフラインモード (作者の指示 2026-12-26)
    void showMessage (const juce::String& text);   // 動画の上に案内の文字を出す (空で消す)
    // YouTube の API を読み込み直す (つながっていない間に起動して、読み込めなかったとき)。
    // ページ全体は読み込み直さず、API のスクリプトだけを入れ直す。読み込めていれば何もしない
    void retryApi();

    //==== 状態 ====
    const State& getState() const noexcept { return state; }
    bool isPlaying() const noexcept { return state.playerState == 1; }
    double getEstimatedTime() const;   // 最後に届いた位置から、経過時間で進めた推定値

    std::function<void()> onStateChanged;                    // 位置や状態が届くたびに (約50msごと)
    std::function<void (const juce::String& message)> onError;
    // 動画が無くなった (削除された・非公開になった。YouTube のエラー 100)。onError の代わりに呼ぶ
    std::function<void (const juce::String& message)> onVideoUnavailable;
    std::function<void()> onApiReady;                        // 準備完了 (時間の計測用)
    std::function<void (const juce::String& key)> onKey;     // ページの上で押された再生の操作キー
    std::function<void()> onClicked;                         // 動画を (左のボタンだけで) クリックした
    std::function<void()> onShowPanel;                       // 動画の上の「<」(右のパネルを出す) を押した

    void resized() override;

    static juce::String describeError (const juce::var& code);
    static bool isVideoUnavailable (const juce::var& code);

private:
    bool cursorHidden = false;
    bool panelButtonShown = false;
    struct Corners { float radius = 0.0f; juce::Colour outside, border; bool operator== (const Corners&) const = default; };
    Corners corners;   // setCorners で決めた形 (ページの読み込み終わりにも送り直す)
    void sendCorners();
    std::optional<std::pair<juce::Colour, juce::Colour>> background;   // setBackground で決めた色 (まだなら、ページの CSS の色のまま)
    void handleEvent (const juce::var& event);
    void send (const juce::var& command);

    std::unique_ptr<juce::WebBrowserComponent> browser;
    State state;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (YouTubePlayer)
};
