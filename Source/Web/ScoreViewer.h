#pragma once

#include <juce_gui_extra/juce_gui_extra.h>
#include "../Theme/Palette.h"
#include "../Model/ScoreParts.h"
#include "../Model/MusicInfo.h"
#include "../Model/TempoMap.h"
#include "GpScoreEdit.h"

// タブ譜の表示 (設計書 #5、PoC-3)
// - WebView2 の中で alphaTab (同梱) を動かし、タブ譜を描く
// - 再生位置 (秒) と BPM・ずらしから、今の小節と小節の中の位置を求めて、カーソルを動かす
//   (設計書 3.1 の「開始位置のずらし + 一定テンポ」。拍子はタブ譜から読む)
// - YouTubePlayer と同じく、MainComponent の子のまま動かさず、練習画面のタブ譜の枠に重ねる
//
// ※ 設計書 v0.7 は「WebView は1つ」。今は練習画面がネイティブなので、YouTube 用とタブ譜用の2つを使う。
//   練習画面全体を HTML にするときに1つにまとめる
class ScoreViewer final : public juce::Component
{
public:
    ScoreViewer();
    ~ScoreViewer() override;

    void prepare();
    void placeOver (juce::Component& target);
    void hide();

    // タブ譜のファイルを読み込む。空の File なら消す
    void load (const juce::File& file, int trackIndex);
    // 再生位置。rate と playing も送り、ページの中で次の報告までの間を補って、針をなめらかに動かす
    void setPosition (double seconds, double bpm, double offsetSeconds, double rate, bool playing);
    void setColours (const Palette& palette);
    // 小節を同じ幅で並べる。barsPerRow は 1 段の小節の数 (0 = 枠の幅に合わせて自動)
    void setEqualBarWidths (bool equal, int barsPerRow = 0);

    // 表示するトラックを変える (リード・バッキングの切り替え)。ファイルは読み直さない
    void showTrack (int trackIndex);

    // ラジアルメニューを出している間、タブ譜を止める (マウスでのスクロールや、タブ譜へのマウスの操作をさせない)
    void setFrozen (bool frozen);
    // マウスのカーソルを隠す・出す (作者の指示: 大きな枠の上で 3 秒動かさないと消える)。変わったときだけ送る
    void setCursorHidden (bool hidden);

    // タブ譜の音 (MIDI) で鳴らすトラック。ここに無いトラックは鳴らさない。音は再生中だけ (setPosition の playing)
    struct MidiTrack { int index; double volume; bool muted; };
    void setMidiTracks (const std::vector<MidiTrack>& tracks);

    // 読み込んだタブ譜のトラック (名前と、ギターか)
    const std::vector<ScoreParts::Track>& getTracks() const noexcept { return tracks; }

    // 再生前のカウントダウンを、タブ譜の上に大きく出す。number が 0 なら消す (setlist-mode.md 7.2)
    void showCountdown (int number, const juce::String& caption = {});

    // PDF のタブ譜: 画面1つ分を何小節で流すか (流れる速さ)
    void setPdfSpeedPercent (int percent);
    void scrollPdfToEnd();   // PDF の最後のページの終わりへ (止まっているとき)。その時刻は onPdfSeek で届く   // PDF のタブ譜の流れる速さ (100% = 画面1つ分を 12 小節で)
    // タブ譜のカーソルが使うテンポの変化を、これに置き換える (再生バーの BPM の変化を合わせたもの。作者の指示 2026-12-21)。
    // [拍, BPM] (最初の BPM = つまみ)。空ならタブ譜に書かれたテンポに戻す
    void setTempoOverride (const std::vector<TempoMap::Change>& changes);
    // PDF のタブ譜の繰り返し ([{start, end, count}] の並び) と、「ここから繰り返し」だけ置いた始め (-1 = なし)
    void setPdfRepeats (const juce::var& repeats, double pendingStart);

    bool isRendered() const noexcept { return rendered; }   // 今のタブ譜を描き終えたか (練習画面の「読み込み中…」を消すのに使う)

    // 各小節が曲の頭から何拍目 (4分音符の数) で始まるか。タブ譜がなければ空。
    // 「小節」は **演奏する順** に並ぶ (繰り返し記号・1番かっこ 2番かっこを展開したもの。作者の指示)。
    // 例: 2〜3小節目を2回くり返す曲なら、楽譜の小節 1 2 3 2 3 4 … の順に並ぶ
    const std::vector<double>& getBarStartBeats() const noexcept { return barStartBeats; }
    // 各小節の拍子 (getBarStartBeats() と同じ数)
    const std::vector<MusicInfo::TimeSignature>& getBarSignatures() const noexcept { return barSignatures; }
    // 演奏する順の index 番目の小節が、楽譜の何小節目か (1 から。画面に出す番号)。タブ譜の最後より後は、その続きの番号
    int getBarNumber (int index) const;
    // 曲の終わり (最後の小節の終わり) が、曲の頭から何拍目か。タブ譜がなければ 0
    double getScoreEndBeats() const noexcept { return scoreEndBeats; }
    // タブ譜のテンポの変化 (演奏する順。作者の指示: 曲の途中のテンポの変化に合わせる)。変わったら番号が増える
    const TempoMap& getTempoMap() const noexcept { return tempoMap; }
    int getTempoMapVersion() const noexcept { return tempoMapVersion; }

    // タブ譜に書かれている曲の情報 (読み込めたあと)。無ければ空
    const juce::String& getScoreTitle() const noexcept { return scoreTitle; }
    const juce::String& getScoreArtist() const noexcept { return scoreArtist; }
    const juce::String& getScoreTuning() const noexcept { return scoreTuning; }   // 例: "Drop D"

    std::function<void (double tempo)> onLoaded;   // 読み込めたとき (タブ譜のテンポ)
    std::function<void (const juce::String& message)> onError;
    std::function<void (double barStartBeats)> onBarClicked;   // 小節をクリックした (その小節が曲の頭から何拍目で始まるか)
    std::function<void (const juce::String& key)> onKey;      // タブ譜の上で押されたキー ("Space"、"ArrowLeft" など)
    std::function<void (double position, int repeat)> onPdfContext;   // PDF の右クリック (場所と、そこを含む繰り返しの番号。-1 = なし)
    // PDF: 止まっているときに自分でスクロールした (か「最後へ」で動いた)。読んでいる線の場所の時刻 (秒)
    std::function<void (double seconds)> onPdfSeek;

    // タブ譜の編集 (作者の指示。.gp だけ): ページで音のフレットを変えた・編集モードに入った/終わった
    std::function<void (const GpScoreEdit::NoteEdit& edit)> onNoteEdited;
    std::function<void (bool editing)> onEditModeChanged;
    bool isEditing() const noexcept { return editing; }
    void endEditing();   // 編集モードを終わらせる
    void undoEdit();     // 元に戻す (Ctrl+Z。練習画面がキーを持っているとき)
    void redoEdit();     // やり直す (Ctrl+Y)

    // 拍・小節の挿入 (作者の指示): 編集中の右クリックで、ページが選んでいる場所を知らせる (onEditContext)。
    // 挿入は、ファイルの楽譜に edits を当てたもの (メモリの中だけ) をページに読み直させて見せる (reloadWithEdits)。
    // keepSelection: 読み直したあとに選ぶ場所 (slot・masterBar・voice・beat・string)。スクロールの位置も保つ
    std::function<void (const GpScoreEdit::NoteEdit& place)> onEditContext;   // place.tuning も入る
    std::function<void()> onUndoInsert;   // ページで戻せる編集が無いときの Ctrl+Z (挿入を戻すかはアプリが決める)
    std::function<void()> onPreviewLoaded;   // reloadWithEdits の読み直しが終わった (onLoaded の代わりに呼ぶ)
    void reloadWithEdits (const std::vector<GpScoreEdit::NoteEdit>& edits, int trackIndex, const GpScoreEdit::NoteEdit& keepSelection);
    void clearPreviewEdits();   // 保存したあと (ファイルが編集どおりになった) に呼ぶ

    void resized() override;

private:
    void handleEvent (const juce::var& event);
    void loadInternal (const juce::File& file, int trackIndex, const juce::var& keep);
    void send (const juce::var& command);
    std::optional<juce::WebBrowserComponent::Resource> provide (const juce::String& path);

    std::unique_ptr<juce::WebBrowserComponent> browser;
    bool pageReady = false, rendered = false, editing = false, cursorHidden = false;
    std::vector<juce::var> pending;   // ページの準備ができる前に来た命令

    juce::CriticalSection fileLock;   // 読み込みの要求は、別のスレッドから来ることがあるため
    juce::File scoreFile;
    juce::File cachedFile;            // ページに渡したデータの元のファイル (fileLock の中で使う)
    juce::Time cachedModified;
    juce::MemoryBlock cachedData;     // ページに渡すデータ (音声入りの .gp は音声を抜いたもの)
    std::vector<GpScoreEdit::NoteEdit> previewEdits;   // ページに渡す前に当てる編集 (挿入を見せるため。fileLock の中で使う)
    juce::MemoryBlock previewData;    // cachedData に previewEdits を当てたもの
    int previewVersion = 0, previewDataVersion = -1;
    bool previewLoading = false;      // 今の読み込みは reloadWithEdits のもの
    int loadCount = 0;
    double scoreTempo = 0.0;
    std::vector<double> barStartBeats;
    std::vector<MusicInfo::TimeSignature> barSignatures;
    std::vector<int> barNumbers;     // 演奏する順の小節ごとの、楽譜の小節の番号 (1 から)
    double scoreEndBeats = 0.0;
    TempoMap tempoMap;
    int tempoMapVersion = 0;
    juce::String scoreTitle, scoreArtist, scoreTuning;
    std::vector<ScoreParts::Track> tracks;
    double lastSentSeconds = -1.0, lastSentBpm = 0.0, lastSentOffset = 0.0, lastSentRate = 1.0, lastSentAtMs = 0.0;
    bool lastSentPlaying = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ScoreViewer)
};
