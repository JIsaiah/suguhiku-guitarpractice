#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Palette.h"

// アプリ共通の描き方 (通常モードとデスメタルモードの土台)
// - ボタン・スライダー・コンボボックスを、平らで角の丸い形に揃える (影は使わない。設計書 v0.7 4.9 の制約)
// - 文字の大きさを、設定の「文字の大きさ」(textScale) 倍にする
class AppLookAndFeel : public juce::LookAndFeel_V4
{
public:
    // 文字の大きさの倍率 (設定画面で変える)。すべての LookAndFeel で共通
    static inline float textScale = 1.0f;
    static juce::FontOptions scaled (juce::FontOptions font) { return withUiMetrics (font.withHeight (font.getHeight() * textScale)); }

    // ふつうの文字 (書体名を指定していない文字) の「高さ → 字の大きさ」の変え方。
    // JUCE の高さは「上の伸び + 下の伸び」で、IBM Plex Sans JP はこれが字の大きさ (em) の 1.5 倍もあるので、
    // そのままだと高さ 16 の字が 10.7px にしかならない (Web の 16px より 3 割以上小さい)。
    // 上の伸び・下の伸びを em の割合で上書きし、高さ = em の 1.2 倍にする (CSS の ascent-override と同じ)。
    // 通常モードで ThemeManager が入れ、デスメタルモードでは空にする (Dela Gothic One には効かせない)
    struct UiFontMetrics { float ascent, descent; };
    static inline std::optional<UiFontMetrics> uiFontMetrics;
    static bool isDefaultFontName (const juce::String& name)
    {
        return name.isEmpty() || name == juce::Font::getDefaultSansSerifFontName();
    }
    static juce::FontOptions withUiMetrics (juce::FontOptions font)
    {
        if (! uiFontMetrics.has_value() || ! isDefaultFontName (font.getName()) || font.getTypeface() != nullptr)
            return font;
        return font.withAscentOverride (uiFontMetrics->ascent).withDescentOverride (uiFontMetrics->descent);
    }
    static juce::Font withUiMetrics (juce::Font font)
    {
        if (uiFontMetrics.has_value() && isDefaultFontName (font.getTypefaceName()))
        {
            font.setAscentOverride (uiFontMetrics->ascent);
            font.setDescentOverride (uiFontMetrics->descent);
        }
        return font;
    }

    // 数字だけの表示 (再生時間・ms・セント) の文字。Segoe UI は数字の幅がそろっているので、値が変わっても横に揺れない。
    // 倍率は掛けない (自分で描くときは scaled() で包む。ラベルは getLabelFont が掛ける)
    // 通常モードでは、ふつうの文字と一緒に 2 割小さくする (作者の指示 2026-12-27。デスメタルモードはそのまま)
    // さらに 15% 大きくした (0.8 × 1.15 = 0.92。作者の指示 2027-01-02)
    static constexpr float numericScale = 0.92f;
    static juce::FontOptions numericFont (float size, int style = juce::Font::plain)
    {
        return juce::FontOptions (DesignTokens::Font::numeric, uiFontMetrics.has_value() ? size * numericScale : size, style);
    }

    // 後ろの画面を暗くする幕 (ダイアログ・ポップアップ・丸いメニュー・チューナーの後ろ)。濃さはアプリ中でそろえる。
    // amount: 0〜1 (開くときのアニメーション用)
    static void fillScrim (juce::Graphics& g, float amount = 1.0f) { g.fillAll (juce::Colours::black.withAlpha (0.4f * amount)); }   // design-ok: 幕はどのテーマでも黒 (デザイン仕様 3 章)

    // 一覧の選んでいる行 (・マウスを乗せた行) の塗り。ボタンと同じ角の丸みにする (四角だと浮いて見える。作者の指示)
    static void fillListHighlight (juce::Graphics& g, juce::Rectangle<int> row, juce::Colour colour)
    {
        g.setColour (colour);
        g.fillRoundedRectangle (row.toFloat().reduced (4.0f, 1.5f), 6.0f);
    }

    // マウスを乗せたときの塗りの濃さ (0〜1)。target に向かって 120ms で動き、途中なら描き直しを頼む
    static float animateHover (juce::Component& component, bool target);

    // カード (面) を描く: 面の色で塗り、カードの枠の色 (ふだんは透明) があれば枠も描く
    static void paintCard (juce::Graphics& g, juce::Rectangle<float> bounds, float radius, const juce::Component& from)
    {
        g.setColour (from.findColour (ThemeColourIds::panel));
        g.fillRoundedRectangle (bounds, radius);
        paintCardBorder (g, bounds, radius, from);
    }
    static void paintCardBorder (juce::Graphics& g, juce::Rectangle<float> bounds, float radius, const juce::Component& from)
    {
        const auto border = from.findColour (ThemeColourIds::cardBorder);
        if (border.isTransparent())
            return;
        g.setColour (border);
        g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 1.0f);
    }

    // Font が覚えている書体を捨てた写し (テーマを切り替えたあと、新しい書体で描かせるため)
    static juce::Font withoutCachedTypeface (const juce::Font& font);

    void applyPalette (const Palette& palette);

    // 文字
    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getPopupMenuFont() override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowTitleFont() override;
    juce::Font getAlertWindowFont() override;

    // 形
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override { return 8; }
    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH, juce::ComboBox&) override;
    void fillTextEditorBackground (juce::Graphics&, int width, int height, juce::TextEditor&) override;
    // 手入力できる所の見た目をそろえる (作者の指示 2027-01-02): クリックで数字を入れられるラベル (スライダーの数字・
    // ずらしの「0 ms」・設定の秒数など) を、入力欄 (TextEditor) と同じ面と枠で描く。マウスを乗せると枠がアクセントの色
    void drawLabel (juce::Graphics&, juce::Label&) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
    static void markAsTextInput (juce::Label& label);   // 自分で作った「クリックで入力」のラベルにも同じ見た目を付ける
    void drawTextEditorOutline (juce::Graphics&, int width, int height, juce::TextEditor&) override;

    // 右クリックのメニュー (作者の指示: 大きくして見やすく、見た目をアプリに揃える)。
    // 行を高く・文字を大きく、角の丸い面と細い枠、選んでいる行は一覧と同じ角の丸い塗り。影は付けない
    void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight,
                                    int& idealWidth, int& idealHeight) override;
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                            bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                            const juce::String& shortcutKeyText, const juce::Drawable* icon,
                            const juce::Colour* textColour) override;
    void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>& area, const juce::String& sectionName) override;
    int getPopupMenuBorderSize() override { return 6; }
    int getMenuWindowFlags() override { return 0; }   // 影なし (設計書 v0.7 4.9)

    // ポップアップ (確認・お知らせ): アイコン (「？」「！」) を描かず、角の丸い面と細い枠だけにする (作者の指示)
    void drawAlertBox (juce::Graphics&, juce::AlertWindow&, const juce::Rectangle<int>& textArea, juce::TextLayout&) override;

    // スクロールバー: ふだんは細く、マウスを乗せる・つまむと太くなる (作者の指示: 引っ張りやすく)。
    // 太さの分の場所はいつも取っておき (ずれないように)、描く幅だけを変える
    int getDefaultScrollbarWidth() override { return 14; }
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height, bool vertical,
                        int thumbStart, int thumbSize, bool isMouseOver, bool isMouseDown) override;
};

// 通常モードの LookAndFeel。デザイントークンのテーマ (ライト／ダーク) の色で描く。文字は埋め込んだ IBM Plex Sans JP (読めなければ Meiryo UI)
class NormalLookAndFeel final : public AppLookAndFeel
{
public:
    NormalLookAndFeel();

    // 高さ = em の何倍か。1.0 倍 (CSS と同じ) は大きすぎ、1.2 倍もまだ大きかったので、そこから字を 2 割小さくした
    // (1.2 / 0.8 = 1.5。作者の指示 2026-12-27)
    // さらに 15% 大きくした (1.5 / 1.15。作者の指示 2027-01-02)
    static constexpr float uiHeightPerEm = 1.5f / 1.15f;
    // 上・下の伸び (em の割合)。書体の値 (hhea 1060 / 440) は下が深すぎて、真ん中に置いた字が上に寄る。
    // 漢字・かなの箱 (ベースラインの 0.12 下 〜 0.88 上) の真ん中が、高さの真ん中に来るように分ける:
    // 上 - 下 = 0.76、上 + 下 = uiHeightPerEm
    static constexpr AppLookAndFeel::UiFontMetrics uiMetrics { (uiHeightPerEm + 0.76f) * 0.5f,
                                                               (uiHeightPerEm - 0.76f) * 0.5f };

private:
    // 埋め込んだ IBM Plex Sans JP の Regular と Bold (作者の指示 2026-12-27)。持っている間だけ、Windows にその名前で登録されている
    juce::Typeface::Ptr uiTypeface, uiBoldTypeface;
};

// デスメタルモードの LookAndFeel (death-metal-mode.md 4.2)
// 配色を差し替え、通常フォントで描く文字 (曲名などユーザーが入力した文字も含む) をすべて Dela Gothic One にする
class DeathMetalLookAndFeel final : public AppLookAndFeel
{
public:
    explicit DeathMetalLookAndFeel (juce::Typeface::Ptr delaGothicOne);

    juce::Typeface::Ptr getTypefaceForFont (const juce::Font& font) override;

private:
    juce::Typeface::Ptr typeface;
};
