#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../Text.h"
#include "../Theme/DeathMetalLookAndFeel.h"
#include "../Theme/Palette.h"
#include "DesignTokens.h"

// タブ譜のタブ (作者の指示 2026-12-25)。ブラウザのタブのように、タブ譜の枠の上に並べる (最大 5 つ)。
//   左クリック: そのタブにする   右クリック: メニュー (名前・トラック・ファイル・消す)
//   ドラッグ: 順を変える        「＋」: 新しいタブ
// 今のタブは、下のタブ譜の枠と同じ色で塗り、枠とつながって見えるようにする (下の線を描かない)
class TrackTabBar final : public juce::Component, public juce::TooltipClient
{
public:
    struct Item
    {
        juce::String name;      // タブの文字
        juce::String tooltip;   // マウスを乗せたときの説明 (ファイル・トラック)
        bool empty = false;     // ファイルを選んでいない (文字を薄くする)
    };

    std::function<void (int index)> onSelect, onRightClick;
    std::function<void()> onAdd;
    std::function<void (int from, int to)> onMove;

    TrackTabBar() { setRepaintsOnMouseActivity (true); }

    void setItems (std::vector<Item> newItems, int newActive, bool newCanAdd)
    {
        items = std::move (newItems);
        active = newActive;
        canAdd = newCanAdd;
        repaint();
    }

    int getActive() const noexcept { return active; }
    int getNumTabs() const noexcept { return (int) items.size(); }

    // タブと「＋」を並べるのに要る幅
    int getPreferredWidth() const
    {
        int w = 0;
        for (const auto& item : items)
            w += tabWidth (item) + gap;
        return w + (canAdd ? addWidth : 0);
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = tabBounds();
        const auto font = juce::Font (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::body)));
        const auto panel = findColour (ThemeColourIds::panel);
        const auto background = findColour (juce::ResizableWindow::backgroundColourId);
        const auto border = findColour (ThemeColourIds::border);
        const auto text = findColour (juce::Label::textColourId);
        const auto muted = findColour (ThemeColourIds::textMuted);

        for (int i = 0; i < (int) items.size(); ++i)
        {
            if (i == dragIndex && dragging)
                continue;   // ドラッグ中のタブは、最後にマウスの所へ描く
            paintTab (g, i, bounds[(size_t) i], font, panel, background, border, text, muted);
        }

        if (dragging && juce::isPositiveAndBelow (dragIndex, (int) items.size()))
        {
            auto r = bounds[(size_t) dragIndex];
            r.setX (juce::jlimit (0, juce::jmax (0, getWidth() - r.getWidth()), dragX - dragGrabOffset));
            paintTab (g, dragIndex, r, font, panel, background, border, text, muted);
        }

        if (canAdd)
        {
            const auto plus = addBounds();
            const auto hot = addHover();
            g.setColour (hot ? text : muted);
            g.setFont (juce::Font (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::subtitle))));
            g.drawText ("+", plus, juce::Justification::centred);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = false;
        dragIndex = indexAt (e.getPosition());

        if (e.mods.isPopupMenu())
        {
            if (dragIndex >= 0 && onRightClick != nullptr)
                onRightClick (dragIndex);
            dragIndex = -1;
            return;
        }

        if (dragIndex < 0)
        {
            if (canAdd && addBounds().contains (e.getPosition()) && onAdd != nullptr)
                onAdd();
            return;
        }

        // ブラウザと同じく、押したときに切り替える (離すのを待たない)
        dragGrabOffset = e.x - tabBounds()[(size_t) dragIndex].getX();
        if (dragIndex != active && onSelect != nullptr)
            onSelect (dragIndex);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragIndex < 0 || items.size() < 2)
            return;
        if (! dragging && e.getDistanceFromDragStart() < 5)
            return;   // 少し動かしただけでは、ドラッグにしない
        dragging = true;
        dragX = e.x;
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (dragging && dragIndex >= 0)
        {
            const auto to = dropIndexFor (e.x - dragGrabOffset + tabBounds()[(size_t) dragIndex].getWidth() / 2);
            if (to != dragIndex && onMove != nullptr)
                onMove (dragIndex, to);
        }
        dragging = false;
        dragIndex = -1;
        repaint();
    }

    juce::String getTooltip() override
    {
        const auto index = indexAt (getMouseXYRelative());
        if (index >= 0)
            return items[(size_t) index].tooltip;
        if (canAdd && addBounds().contains (getMouseXYRelative()))
            return "新しいタブ (タブは 5 つまで。Shift+Tab で順に切り替え)"_jp;
        return {};
    }

private:
    static constexpr int gap = 2, addWidth = 28, minTabWidth = 72, maxTabWidth = 170, textPadding = 16;

    std::vector<Item> items;
    int active = 0;
    bool canAdd = true;
    int dragIndex = -1, dragX = 0, dragGrabOffset = 0;
    bool dragging = false;

    int tabWidth (const Item& item) const
    {
        const auto font = juce::Font (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::body)));
        const auto w = juce::GlyphArrangement::getStringWidthInt (font, item.name) + textPadding * 2;
        return juce::jlimit (minTabWidth, maxTabWidth, w);
    }

    std::vector<juce::Rectangle<int>> tabBounds() const
    {
        std::vector<juce::Rectangle<int>> result;
        int x = 0;
        // 幅が足りないときは、どのタブも同じ割合で狭くする
        const auto wanted = getPreferredWidth();
        const auto scale = wanted > getWidth() && wanted > 0 ? (float) (getWidth() - (canAdd ? addWidth : 0)) / (float) (wanted - (canAdd ? addWidth : 0)) : 1.0f;
        for (const auto& item : items)
        {
            const auto w = juce::jmax (24, juce::roundToInt ((float) tabWidth (item) * scale));
            result.push_back ({ x, 0, w, getHeight() });
            x += w + gap;
        }
        return result;
    }

    juce::Rectangle<int> addBounds() const
    {
        const auto bounds = tabBounds();
        const auto x = bounds.empty() ? 0 : bounds.back().getRight() + gap;
        return { x, 0, addWidth, getHeight() };
    }

    bool addHover() const
    {
        return isMouseOver() && canAdd && addBounds().contains (getMouseXYRelative());
    }

    int indexAt (juce::Point<int> p) const
    {
        const auto bounds = tabBounds();
        for (int i = 0; i < (int) bounds.size(); ++i)
            if (bounds[(size_t) i].contains (p))
                return i;
        return -1;
    }

    // ドラッグしたタブの真ん中 (x) が、どのタブの真ん中より右にあるかで、置く場所を決める
    int dropIndexFor (int centreX) const
    {
        const auto bounds = tabBounds();
        int to = 0;
        for (int i = 0; i < (int) bounds.size(); ++i)
            if (i != dragIndex && centreX > bounds[(size_t) i].getCentreX())
                ++to;
        return juce::jlimit (0, (int) bounds.size() - 1, to);
    }

    void paintTab (juce::Graphics& g, int i, juce::Rectangle<int> r, const juce::Font& font, juce::Colour panel,
                   juce::Colour background, juce::Colour border, juce::Colour text, juce::Colour muted) const
    {
        const auto& item = items[(size_t) i];
        const auto isActive = i == active;
        const auto hot = ! dragging && isMouseOver() && r.contains (getMouseXYRelative());
        const auto area = r.toFloat();

        // 上の角だけ丸い形 (下はタブ譜の枠につながる)
        juce::Path shape;
        shape.addRoundedRectangle (area.getX(), area.getY(), area.getWidth(), area.getHeight() + 8.0f, 6.0f, 6.0f,
                                   true, true, false, false);

        if (isActive)
        {
            g.setColour (panel);
            g.fillPath (shape);
            g.setColour (border);
            g.strokePath (shape, juce::PathStrokeType (1.0f));
            // 下の線を消して、タブ譜の枠とつなげる
            g.setColour (panel);
            g.fillRect (area.withTop (area.getBottom() - 1.0f).reduced (1.0f, 0.0f));
        }
        else
        {
            g.setColour (panel.interpolatedWith (background, hot ? 0.35f : 0.6f));
            g.fillPath (shape);
        }

        g.setColour (isActive ? (item.empty ? muted : text) : (hot ? text : muted));
        g.setFont (font);
        g.drawFittedText (item.name, r.reduced (DesignTokens::Space::md, 0), juce::Justification::centred, 1, 1.0f);
    }
};
