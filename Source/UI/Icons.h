#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../Text.h"

// アイコン (作者が `svg icons/` に置いた SVG。実行ファイルに埋め込む)
// 黒で描かれた SVG を、テーマの文字の色に塗り替えて描く
namespace Icons
{
    // `svg icons/` の中のファイル名
    inline constexpr const char* help         = "help-circle-svgrepo-com.svg";
    inline constexpr const char* back         = "back-arrow-direction-down-right-left-up-svgrepo-com.svg";
    inline constexpr const char* toStart      = "media-backward-end-svgrepo-com.svg";
    inline constexpr const char* toEnd        = "media-forward-end-svgrepo-com.svg";
    inline constexpr const char* menuHorizontal = "menu-horizontal-svgrepo-com.svg";
    inline constexpr const char* marker       = "marker-svgrepo-com.svg";
    inline constexpr const char* backward     = "media-backward-svgrepo-com.svg";
    inline constexpr const char* forward      = "media-forward-svgrepo-com.svg";
    inline constexpr const char* play         = "media-play-svgrepo-com.svg";
    inline constexpr const char* pause        = "media-pause-svgrepo-com.svg";
    inline constexpr const char* plus         = "plus-svgrepo-com.svg";
    inline constexpr const char* switchArrows = "switch-arrows-svgrepo-com.svg";   // タブ譜と動画の入れ替え (練習画面の音源のカード)
    inline constexpr const char* settings     = "setting-2-svgrepo-com.svg";
    inline constexpr const char* tuner        = "diapason-tuner-svgrepo-com.svg";   // 音叉 (練習画面のチューナー)
    inline constexpr const char* save         = "save-01-svgrepo-com.svg";          // 保存 (練習画面)
    inline constexpr const char* appLogo      = "app-logo-1.svg";                   // アプリのアイコン (ウィンドウ・タスクバー)
    inline constexpr const char* trash        = "trash-svgrepo-com.svg";
    inline constexpr const char* sort         = "sort-sortable-anchor-table-order-desc-asc-svgrepo-com.svg";
    inline constexpr const char* sortAscending  = "sort-asc-sortable-anchor-table-order-desc-asc-svgrepo-com.svg";
    inline constexpr const char* sortDescending = "sort-desc-sortable-anchor-table-order-desc-asc-svgrepo-com.svg";
    // 練習画面 (作者の画像 2026-12-25)
    inline constexpr const char* loop         = "loop-svgrepo-com.svg";         // ループの「繰り返す」
    inline constexpr const char* equalBars    = "measure-number.svg";           // 小節を同じ幅に (|↔|)
    inline constexpr const char* scoreStart   = "scroll-start-marker.svg";      // ここからタブ譜を流す (ピン)
    inline constexpr const char* muted        = "mute-svgrepo-com.svg";         // ミュート中 (斜線のスピーカー)
    inline constexpr const char* sound        = "sound-svgrepo-com.svg";        // 音が出ている (スピーカー)
    inline constexpr const char* offline      = "wifi-disconnected-svgrepo-com.svg";   // インターネットにつながっていない
    // メトロノーム (作者が置いた SVG 2026-12-27)。「曲に合わせる」はメトロノームとリンクを組み合わせたもの
    inline constexpr const char* metronome     = "metronome-svgrepo-com.svg";       // 単体 (メトロノームだけ)
    inline constexpr const char* metronomeSync = "metronome-sync.svg";              // 曲に合わせる
    inline constexpr const char* record        = "record-svgrepo-com.svg";          // 録音 (作者が置いた SVG 2027-01-02)

    // area の中に、縦横比を保って真ん中に描く。見つからないファイルなら何も描かない
    void draw (juce::Graphics& g, const char* fileName, juce::Rectangle<float> area, juce::Colour colour);

    // アプリのアイコン (作者の指示: app-logo-1.svg)。黒一色の形なので、暗いタスクバーでも見えるよう、
    // アクセントの色の角の丸い四角に、白で形を描く。size × size の画像。
    // 色を渡さなければ、ライトのテーマのアクセントの色。exe のアイコン (テーマで変えられない) は黒 (作者の指示。DevSnapshots で書き出す)
    juce::Image renderAppIcon (int size, juce::Colour accent = juce::Colour (0xffb45309));
}

// アイコン (と文字) のボタン。文字の代わりにアイコンを描く。
// ボタンの文字 (setButtonText) があれば、アイコンの横に並べる (「◀◀ 5秒」のような形)。
// 作者の指示 (2026年12月): 枠と背景は描かず、マウスを乗せる・オンのときはアイコンをアクセントの色にする
class IconButton : public juce::TextButton
{
public:
    // 枠なしのアイコンは押せるように見えにくいので、マウスを乗せると手の形のカーソルにする (作者の指示 2026-12-16)。
    // 枠のあるボタン (setFrameless (false)) は、ほかのボタンと同じ矢印のまま
    IconButton() { setMouseCursor (juce::MouseCursor::PointingHandCursor); }
    explicit IconButton (const char* iconFile) : icon (iconFile) { setMouseCursor (juce::MouseCursor::PointingHandCursor); }

    void setIcon (const char* iconFile);               // nullptr: アイコンなし (文字だけ)
    void setIconAfterText (bool after) { iconAfterText = after; repaint(); }   // 「1小節 ▶▶」のように、アイコンを文字の右に
    void setIconScale (float scale) { iconScale = scale; repaint(); }          // ボタンの高さに対するアイコンの大きさ
    void setIconSize (float pixels) { iconPixels = pixels; repaint(); }       // アイコンの大きさを決める (ボタンの高さに関係なく。0 = 使わない)
    // 描くときだけアイコンを拡大する (並べる場所は変えない。ボタンの幅で小さく切られない)。
    // SVG の絵が枠 (viewBox) の中で小さいとき、見た目の大きさをほかのアイコンにそろえるのに使う
    void setIconZoom (float zoom) { iconZoom = zoom; }
    // 枠と背景を描かず、アイコンだけにする (標準)。false にすると、普通のボタンと同じ枠と背景を描く
    void setFrameless (bool shouldBeFrameless)
    {
        frameless = shouldBeFrameless;
        setMouseCursor (frameless ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
    // 右上に小さな丸 (アクセントの色) を出す。練習画面の保存ボタンで「未保存の変更がある」ことを示す
    void setMarked (bool shouldBeMarked) { if (marked != shouldBeMarked) { marked = shouldBeMarked; repaint(); } }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override;

private:
    const char* icon = nullptr;
    bool iconAfterText = false;
    float iconScale = 0.45f;
    float iconPixels = 0.0f;
    float iconZoom = 1.0f;
    bool frameless = true;
    bool marked = false;
};

// 戻る・閉じるの矢印 (作者の指示: アプリ中で同じ見た目にそろえる)。題の左に置く。
// 練習画面の「一覧に戻る」・設定・動作ログ・音色の設定・チューナー・曲の追加で使う。
// 矢印の大きさは、練習画面の前の戻る矢印 (22px) の 7 割 (作者の指示)
class BackButton final : public IconButton
{
public:
    static constexpr float iconPixels = 15.5f;
    static constexpr int size = 36;   // ボタン (押せる所) の大きさ。正方形

    explicit BackButton (const juce::String& tooltip = {})
        : IconButton (Icons::back)
    {
        setFrameless (true);
        setIconSize (iconPixels);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setMouseClickGrabsKeyboardFocus (false);
        setTooltip (tooltip.isNotEmpty() ? tooltip : "閉じる (Esc)"_jp);
    }
};
