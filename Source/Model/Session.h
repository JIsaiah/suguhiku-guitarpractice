#pragma once

#include <array>
#include <vector>
#include <juce_core/juce_core.h>

enum class SourceType
{
    none,
    local,
    youtube
};

// BPM の出どころ (設計書 #11)
enum class TempoOrigin
{
    score,
    online,
    tap,
    manual
};

// 音色のプリセット (1・2・3) に保存した音色。リード・バッキングに違う音色を割り当てるのに使う (作者の指示)
struct ToneSlot
{
    juce::String tonePresetId;   // 空なら、まだ保存していない
    juce::String namModelPath, irPath, pluginPath, pluginState;
    double inputGainDb = 0.0;
    double noiseGateDb = -90.0;   // ノイズゲートのしきい値 (-90 = オフ)
    juce::String name;            // 作者が付けた名前 (右クリックの「名前を変更」。16字まで)。空なら音色から作った名前を出す
    static constexpr int maxNameLength = 16;

    bool isEmpty() const noexcept { return tonePresetId.isEmpty(); }
};

// 1曲分の練習状態。保存・復元の単位 (設計書 6章)
// VST の状態 (長い文字列) を縮めて書く・広げて読む。縮めたものは "zlib:元の大きさ:Base64"。
// 縮めていないもの (前の版のファイル) は、そのまま読む
namespace PluginStateCodec
{
    juce::String compress (const juce::String& state);
    juce::String decompress (const juce::String& stored);   // 壊れていれば空
    void forgetRemembered();   // 覚えた結果を消す (開発用の測定で、初めて開くときの時間を測るため)
}

struct Session
{
    static constexpr int currentVersion = 4;   // 3: session_id を追加 (setlist-mode.md 3.1)。4: VST の状態を最後の plugin_states に縮めて書く

    juce::String id;         // 保存ファイル名。未保存なら空
    juce::String sessionId;  // ファイルの中に持つ ID (UUID)。セットリストはこれで曲を指す。ファイルを移動・改名しても変わらない
    juce::String title;

    // 曲の詳細 (一覧に表示する。一覧の右クリック「詳細を編集…」で変えられる)
    juce::String artist;
    juce::String tuning;     // 例: "E Standard"、"Drop D"、"D A D G A D"。タブ譜から自動で入ることがある
    int difficulty = 0;      // 難易度 (星の数 0〜5。0 = 未設定)。一覧の星をクリックして決める
    static constexpr int maxDifficulty = 5;
    juce::String folder;     // 一覧のフォルダの名前 (1段だけ)。空ならフォルダなし
    juce::Time lastOpened;   // 最後に練習画面で開いた日時 (一覧の「最後の練習日」)。開いたことが無ければ 0
    juce::Time created;      // 作った日時 (ファイル名に入れる)。初めて保存したときに決まる。古いファイルは 0

    SourceType sourceType = SourceType::none;
    juce::String sourcePath;  // local のとき
    juce::String youtubeUrl;  // youtube のとき
    double lengthSeconds = 0.0;  // 音源の長さ。練習画面で分かったときに記録する (0 = 不明)。セットリストの合計時間に使う

    // PDF のタブ譜: 流れる速さ (%)。100% = 画面1つ分の高さを 12 小節 (4/4 とみなす) で流す (前の「1画面 12 小節」と同じ)。
    // 作者の指示: 小節の数より % のほうが想像しやすい。200% で2倍の速さ
    int pdfSpeedPercent = 100;
    static constexpr int minPdfSpeedPercent = 10, maxPdfSpeedPercent = 400;
    static constexpr int pdfBarsPerScreenAt100 = 12;

    // PDF の繰り返し (作者が右クリックで置く)。位置は「ページの番号 (0 から) + ページの中の割合」。
    // count は弾く回数 (2 = 2回弾く)。タブごとに持つ
    struct PdfRepeat { double start = 0.0, end = 0.0; int count = 2; };
    static constexpr int maxPdfRepeatCount = 8;
    // 繰り返しを足す。重なる繰り返しは消し、始めの順に並べる。始めが終わりより後なら何もしない (false)
    static bool addPdfRepeat (std::vector<PdfRepeat>& repeats, PdfRepeat repeat);

    // 音色の自動切り替え (作者の指示): 再生がこの位置 (音源の時刻) に来たら、このプリセットの音色にする。位置の順に並ぶ
    struct ToneChange { int ms = 0; int preset = 1; };
    // 切り替えを足す。同じ位置 (前後 0.2 秒) にあれば置き換える。位置の順に並べる
    static void addToneChange (std::vector<ToneChange>& changes, ToneChange change);
    // position (ms) で効いている切り替え (その位置より前で、いちばん後ろのもの)。無ければ -1
    static int toneChangeAt (const std::vector<ToneChange>& changes, int positionMs);

    // タブ譜 (.gp) のテンポの変化の区間ごとに、手で直した BPM (作者の指示 2026-12-21: 録音とタブ譜のテンポが
    // 少し違って、タブ譜がずれるのを、区間ごとに BPM のつまみで合わせる)。beat は演奏する順の拍 (その区間が始まる拍)。
    // タブ譜モードだけ効く。曲の最初の区間は bpm (つまみ) そのもの
    struct ScoreTempoEdit { double beat = 0.0; double bpm = 120.0; };
    // 区間の BPM を決める。同じ拍 (±0.001) にあれば置き換える。拍の順に並べる
    static void setScoreTempoEdit (std::vector<ScoreTempoEdit>& edits, ScoreTempoEdit edit);

    // タブ譜のタブ (作者の指示 2026-12-25): ブラウザのタブのように、最大 5 つ。タブごとに別のタブ譜のファイル
    // (Guitar Pro のトラック・PDF・MusicXML) を持てる。ファイルを選ぶ前の空のタブもある (「＋ タブ譜を選択」を出すだけ)。
    // 前の版の「リード・バッキング」は、読み込むときにタブ 1・2 に直す
    struct ScoreTab
    {
        juce::String name;      // 作者が付けた名前 (16字まで)。空なら、トラックの名前・ファイルの名前から作る
        juce::String path;      // タブ譜のファイル。空 = まだ選んでいない
        int track = -1;         // Guitar Pro のトラックの番号 (-1 = 決めていない)
        int preset = 0;         // このタブで使う音色のプリセット (1〜3。0 = 割り当てなし)
        std::vector<ToneChange> toneChanges;       // 音色の自動切り替え (タブごと)
        std::vector<PdfRepeat> pdfRepeats;         // PDF の繰り返し
        std::vector<ScoreTempoEdit> tempoEdits;    // 区間ごとに直した BPM
        double midiVolume = 1.0;   // タブ譜の音 (MIDI) の音量 (1.0 = 100%)
        bool midiMuted = true;     // タブ譜の音は、はじめはミュート (作者の指示)

        bool hasFile() const { return path.isNotEmpty(); }
        bool isPdf() const { return path.endsWithIgnoreCase (".pdf"); }
        // ファイルを入れ替える (トラック・繰り返し・区間の BPM は、前のファイルのものなので消す)
        void setFile (const juce::String& newPath);
    };
    static constexpr int maxTabs = 5;
    static constexpr int maxPartNameLength = 16;
    std::vector<ScoreTab> tabs { ScoreTab() };   // いつも 1 つ以上
    int activeTab = 0;                           // 今出しているタブ

    ScoreTab& tab() { return tabs[(size_t) juce::jlimit (0, (int) tabs.size() - 1, activeTab)]; }
    const ScoreTab& tab() const { return tabs[(size_t) juce::jlimit (0, (int) tabs.size() - 1, activeTab)]; }
    // 今のタブのタブ譜のファイル (空 = まだ選んでいない)
    juce::String scorePath() const { return tab().path; }
    bool isPdfScore() const { return tab().isPdf(); }
    // どれかのタブにタブ譜がある
    bool hasAnyScore() const;
    // 一覧の「形式」や、安全の確かめに使う: ファイルのあるタブのパス (タブの順)
    juce::StringArray scorePaths() const;
    // タブを足す (今のタブの右ではなく、いちばん右)。足せなければ -1、足せたらその番号
    int addTab();
    // タブを消す。最後の 1 つは消さず、空のタブにする。今のタブの番号も合わせる
    void removeTab (int index);
    // タブの順を変える (ドラッグ)。今のタブはそのまま同じタブを指す
    void moveTab (int from, int to);
    // 名前の無いタブの、仮の名前 (「タブ 1」など)
    static juce::String defaultTabName (int index);

    // 「タブ譜を選択」で選んだファイルを入れる。1 つ目は今のタブに。PDF をいくつか選んだら、2 つ目からは新しいタブに
    // (名前の順。タブが 5 つになったら、それより後は使わない)。新しく足したタブの数を返す
    int setScoreFiles (juce::Array<juce::File> files);

    static constexpr int numToneSlots = 3;
    std::array<ToneSlot, numToneSlots> toneSlots;   // 音色のプリセット 1・2・3

    std::vector<ToneChange>& currentToneChanges() { return tab().toneChanges; }
    const std::vector<ToneChange>& currentToneChanges() const { return tab().toneChanges; }

    // BPM の変化 (作者の指示 2026-12-20): 再生がこの位置 (音源の時刻) に来たら、メトロノームをこの BPM にする。位置の順に並ぶ。
    // 動画モード (タブ譜の小節に合わせないとき) だけ効く。曲の最初の BPM は、BPM のつまみ
    struct BpmChange { int ms = 0; double bpm = 120.0; };
    std::vector<BpmChange> bpmChanges;
    static constexpr double minBpm = 40.0, maxBpm = 400.0;   // BPM のつまみと同じ範囲
    // 変化を足す。同じ位置 (前後 0.2 秒) にあれば置き換える。位置の順に並べる
    static void addBpmChange (std::vector<BpmChange>& changes, BpmChange change);
    // position (ms) で効いている BPM (その位置より前で、いちばん後ろの変化。無ければ bpm)
    double bpmAt (int positionMs) const;

    double bpm = 120.0;
    TempoOrigin tempoOrigin = TempoOrigin::manual;
    // メトロノームの拍子 (作者の指示: .gp が無いときに手で決める。例: 8/9 → 1小節 8 拍、1拍目を強く)。
    // .gp のタブ譜があるときは、タブ譜の拍子を使う
    int meterNumerator = 4, meterDenominator = 4;
    static constexpr int maxMeterNumerator = 32, maxMeterDenominator = 32;

    int speedPercent = 100;
    int syncOffsetMs = 0;    // 拍の位置: メトロノームとタブ譜を、音源に対してずらす
    int scoreOffsetMs = 0;   // タブ譜だけをずらす (タブ譜の再生開始の位置合わせ)
    int metronomeStartMs = 0;   // 動画モードで、メトロノームを始める位置 (「ここから開始」)。0 = 指定なし
    int scoreStartMs = 0;       // タブ譜の1小節目を合わせる、音源の位置 (「ここから流す」)。0 = 音源の頭から
    // 音源の開始・終了位置 (作者の指示: この間だけ再生する)。0 = 指定なし (頭から・最後まで)。
    // セットリストから開いたときは、エントリの専用の値を使う (PlaybackSettingsResolver)
    int sourceStartMs = 0, sourceEndMs = 0;

    bool videoInMainArea = false;   // タブ譜と動画を入れ替えて、動画を大きく表示する (タブ譜つきの動画で練習するとき)

    int loopStartMs = 0;
    int loopEndMs = 0;
    bool loopEnabled = false;

    double mixSource = 1.0;
    double mixGuitar = 1.0;
    double mixMetronome = 0.8;
    // ミュート (作者の指示で、開き直しても残るように保存する)。ミュートしても音量の値は変えない。
    // タブ譜の音 (MIDI) の音量・ミュートは、タブごと (ScoreTab)
    bool muteSource = false, muteGuitar = false;
    bool muteMetronome = false;   // メトロノームのミュート (作者の画像 2026-12-27。スライダーの値は変えない)

    juce::String tonePresetId = "clean-01";   // 簡易な音色の ID か、"nam"、"tone3000"
    juce::String pluginPath;                   // VST3 プラグイン (TONE3000) の .vst3
    juce::String pluginState;                  // プラグインの状態 (選んだ音色・つまみ)。Base64
    juce::String namModelPath;                 // NAM のアンプのモデル (.nam)
    juce::String irPath;                       // キャビネットの IR (.wav)
    double inputGainDb = 0.0;                  // ギターの入力の大きさ (dB)
    double noiseGateDb = -90.0;                // ノイズゲートのしきい値 (dB。-90 = オフ)

    // 読み込んだ値を、画面で選べる範囲に収める (fromVar が呼ぶ。人から受け取ったセッションの、範囲の外の値を防ぐ)
    void limitValues();
    static constexpr double minInputGainDb = -24.0, maxInputGainDb = 24.0;    // 「音色の設定」の入力のスライダーと同じ
    static constexpr double minNoiseGateDb = -90.0, maxNoiseGateDb = -20.0;   // ノイズゲートのスライダーと同じ (-90 = オフ)
    static constexpr int maxOffsetMs = 600000;   // ずらしの上限 (10 分)
    static constexpr int maxListItems = 500;     // 音色の切り替え・PDF の繰り返しの数の上限

    juce::var toVar() const;
    static Session fromVar (const juce::var& value);
};
