#pragma once

// このファイルは design/generate_tokens.py が design/tokens.json から作ります。直接編集しないでください
// 色・文字・余白などのデザイントークン (設計書 v0.7 4.7〜4.9)。画面の数値は、ここからだけ取る

#include <juce_graphics/juce_graphics.h>

namespace DesignTokens
{
    // テーマごとに変わる値。テーマは「この組」を1つ足せば増やせる
    struct Theme
    {
        const char* name;
        juce::Colour background;
        juce::Colour surface;
        juce::Colour text;
        juce::Colour textMuted;
        juce::Colour accent;
        juce::Colour onAccent;
        juce::Colour border;
        juce::Colour control;
        juce::Colour cardBorder;
        juce::Colour shadowColour;
        int shadowOffsetY, shadowBlur;
    };

    inline const Theme light { "light",
        juce::Colour (0xffeef2f6),  // background
        juce::Colour (0xfff8fafc),  // surface
        juce::Colour (0xff1e2630),  // text
        juce::Colour (0xff5a6573),  // textMuted
        juce::Colour (0xffb45309),  // accent
        juce::Colour (0xfff8fafc),  // onAccent
        juce::Colour (0xffd3dae2),  // border
        juce::Colour (0xffe3e8ee),  // control
        juce::Colour (0x00000000),  // cardBorder
        juce::Colour (0x241e2630),
        2,
        8 };

    inline const Theme dark { "dark",
        juce::Colour (0xff121315),  // background
        juce::Colour (0xff1b1c1f),  // surface
        juce::Colour (0xffe2e4e7),  // text
        juce::Colour (0xff9a9fa6),  // textMuted
        juce::Colour (0xfff0a43a),  // accent
        juce::Colour (0xff121315),  // onAccent
        juce::Colour (0xff2b2d31),  // border
        juce::Colour (0xff26282c),  // control
        juce::Colour (0x00000000),  // cardBorder
        juce::Colour (0x800a0b0c),
        2,
        10 };

    inline const Theme oled { "oled",
        juce::Colour (0xff000000),  // background
        juce::Colour (0xff080808),  // surface
        juce::Colour (0xffa3a3a3),  // text
        juce::Colour (0xff7a7a7a),  // textMuted
        juce::Colour (0xff808080),  // accent
        juce::Colour (0xff000000),  // onAccent
        juce::Colour (0xff1a1a1a),  // border
        juce::Colour (0xff141414),  // control
        juce::Colour (0xff1a1a1a),  // cardBorder
        juce::Colour (0x00000000),
        0,
        0 };

    inline const Theme* const allThemes[] { &light, &dark, &oled };

    // 名前からテーマを探す。見つからなければ最初のテーマ
    inline const Theme& findTheme (const juce::String& name)
    {
        for (auto* theme : allThemes)
            if (name == theme->name)
                return *theme;
        return *allThemes[0];
    }

    namespace Font
    {
        inline constexpr const char* ui = "IBM Plex Sans JP";
        inline constexpr const char* numeric = "Segoe UI";  // 等幅の数字で使う
    }

    namespace FontSize
    {
        inline constexpr float caption = 12.0f;
        inline constexpr float label = 14.0f;
        inline constexpr float body = 16.0f;
        inline constexpr float subtitle = 18.0f;
        inline constexpr float title = 22.0f;
        inline constexpr float heading = 26.0f;
        inline constexpr float display = 56.0f;
        inline constexpr float tuner = 64.0f;
    }

    namespace Space
    {
        inline constexpr int xxs = 2;
        inline constexpr int xs = 4;
        inline constexpr int sm = 8;
        inline constexpr int md = 12;
        inline constexpr int lg = 16;
        inline constexpr int xl = 24;
        inline constexpr int xxl = 32;
        inline constexpr int xxxl = 48;
    }

    namespace Radius
    {
        inline constexpr int sm = 6;
        inline constexpr int md = 10;
        inline constexpr int lg = 14;
    }

    namespace Size
    {
        inline constexpr int controlSmall = 24;
        inline constexpr int controlMedium = 32;
        inline constexpr int controlLarge = 40;
        inline constexpr int buttonHeight = 40;
        inline constexpr int largeButtonHeight = 56;
        inline constexpr int cardMinWidth = 260;
    }

    namespace Motion
    {
        inline constexpr int durationMs = 180;
        inline constexpr int staggerMs = 50;
        inline constexpr int distancePx = 8;
        inline constexpr int maxTotalMs = 300;
    }
}
