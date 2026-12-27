#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Icons.h"
#include "DesignTokens.h"
#include "../Text.h"
#include "../Theme/Palette.h"
#include "../Theme/DeathMetalLookAndFeel.h"

// オフラインモード (作者の指示 2026-12-26)
//   右下の通知: インターネットにつながっていないときに 5 秒出す。× で消せる
//   右上のアイコン: つながっていない間ずっと、どの画面でも小さく出す (MainComponent::paintOverChildren が描く)

// 通知の × (線 2 本。マウスを乗せると濃く)
class NoticeCloseButton final : public juce::Button
{
public:
    NoticeCloseButton() : juce::Button ("close")
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip ("閉じる"_jp);
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        if (highlighted || down)
        {
            g.setColour (findColour (ThemeColourIds::listSelection));
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f), (float) DesignTokens::Radius::sm);
        }
        g.setColour (findColour (highlighted || down ? juce::Label::textColourId : ThemeColourIds::textMuted));
        const auto r = getLocalBounds().toFloat().withSizeKeepingCentre (8.0f, 8.0f);
        g.drawLine ({ r.getTopLeft(), r.getBottomRight() }, 1.5f);
        g.drawLine ({ r.getTopRight(), r.getBottomLeft() }, 1.5f);
    }
};

class OfflineToast final : public juce::Component, private juce::Timer
{
public:
    static constexpr int width = 330, height = 60, margin = 16, shownMs = 5000;

    OfflineToast()
    {
        closeButton.onClick = [this] { dismiss(); };
        addAndMakeVisible (closeButton);
        setVisible (false);
    }

    // 出す (5 秒たつと消える)。もう出ていれば、5 秒を数え直す
    void show()
    {
        setVisible (true);
        toFront (false);
        startTimer (shownMs);
    }

    void dismiss()
    {
        stopTimer();
        setVisible (false);
    }

    // 親 (ウィンドウ全体) の右下に置く
    void place (juce::Rectangle<int> parentBounds)
    {
        setBounds (parentBounds.getRight() - margin - width, parentBounds.getBottom() - margin - height, width, height);
    }

    void paint (juce::Graphics& g) override
    {
        const auto box = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (findColour (ThemeColourIds::panel));
        g.fillRoundedRectangle (box, (float) DesignTokens::Radius::md);
        g.setColour (findColour (ThemeColourIds::border));
        g.drawRoundedRectangle (box, (float) DesignTokens::Radius::md, 1.0f);

        auto r = getLocalBounds().reduced (DesignTokens::Space::md, DesignTokens::Space::sm).withTrimmedRight (closeButton.getWidth());
        Icons::draw (g, Icons::offline, r.removeFromLeft (DesignTokens::Size::controlSmall).toFloat().withSizeKeepingCentre (20.0f, 20.0f),
                     findColour (ThemeColourIds::textMuted));
        r.removeFromLeft (12);

        g.setColour (findColour (juce::Label::textColourId));
        g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label, juce::Font::bold)));
        g.drawText ("インターネットにつながっていません"_jp, r.removeFromTop (r.getHeight() / 2), juce::Justification::bottomLeft, true);
        g.setColour (findColour (ThemeColourIds::textMuted));
        g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::caption)));
        g.drawText ("YouTube の音源は、つながると読み込みます"_jp, r.withTrimmedTop (DesignTokens::Space::xs), juce::Justification::topLeft, true);
    }

    void resized() override
    {
        closeButton.setBounds (getLocalBounds().removeFromRight (36).withSizeKeepingCentre (28, 28));
    }

private:
    void timerCallback() override { dismiss(); }

    NoticeCloseButton closeButton;
};
