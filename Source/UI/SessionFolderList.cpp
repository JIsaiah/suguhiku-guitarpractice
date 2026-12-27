#include "SessionFolderList.h"
#include "../Theme/DeathMetalLookAndFeel.h"

SessionFolderList::SessionFolderList()
{
    list.setRowHeight (36);
    list.setTooltip ("クリックで、そのフォルダのセッションだけを出します。フォルダの右クリックで名前の変更・削除"_jp);
    addAndMakeVisible (list);

    newButton.setTooltip ("新しいフォルダ"_jp);
    newButton.onClick = [this] { if (onNewFolder != nullptr) onNewFolder(); };
    addAndMakeVisible (newButton);
}

void SessionFolderList::setItems (std::vector<SessionFolders::Item> newItems, const juce::String& selectedKey)
{
    items = std::move (newItems);

    // 選び直しの知らせ (selectedRowsChanged) で onSelect を呼ばないよう、updating の間は無視する
    const juce::ScopedValueSetter<bool> guard (updating, true);
    list.updateContent();

    int row = 0;
    for (int i = 0; i < (int) items.size(); ++i)
        if (items[(size_t) i].getKey() == selectedKey)
            row = i;

    list.selectRow (row);
    updateRowHeight();
    list.repaint();
}

juce::Font SessionFolderList::nameFont (bool special) const
{
    return AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::body, special ? juce::Font::bold : juce::Font::plain));
}

// 名前を書く場所 (件数・フォルダの形の右)
juce::Rectangle<int> SessionFolderList::nameArea (const SessionFolders::Item& item, int width, int height) const
{
    auto area = juce::Rectangle<int> (0, 0, width, height).reduced (DesignTokens::Space::md, 0);
    area.removeFromRight (36);   // 件数
    if (item.kind == SessionFolders::Item::Kind::named)
        area.removeFromLeft (16 + DesignTokens::Space::sm);   // フォルダの形 (描くほうと同じ幅)
    return area;
}

int SessionFolderList::countNameLines (const SessionFolders::Item& item, int width) const
{
    const auto area = nameArea (item, width, 1000);
    if (area.getWidth() <= 0)
        return 1;
    juce::AttributedString text;
    text.append (item.getLabel(), nameFont (item.kind != SessionFolders::Item::Kind::named));
    text.setWordWrap (juce::AttributedString::byChar);   // 日本語は単語の区切りが無いので、文字ごとに折り返す
    juce::TextLayout layout;
    layout.createLayout (text, (float) area.getWidth());
    return juce::jlimit (1, maxNameLines, layout.getNumLines());
}

void SessionFolderList::updateRowHeight()
{
    // スクロールバーが出ても入るよう、その分を引いた幅で数える
    const auto width = list.getWidth() - list.getVerticalScrollBar().getWidth();
    int lines = 1;
    if (width > 0)
        for (const auto& item : items)
            lines = juce::jmax (lines, countNameLines (item, width));

    nameLines = lines;
    const auto height = lines <= 1 ? 36 : 12 + lines * juce::roundToInt (nameFont (false).getHeight() * 1.15f);
    if (list.getRowHeight() != height)
        list.setRowHeight (height);
}

void SessionFolderList::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (! juce::isPositiveAndBelow (row, (int) items.size()))
        return;

    const auto& item = items[(size_t) row];
    const bool highlighted = keyboardIndex == -2 ? selected : row == keyboardIndex;   // キーボードで操作中は、その場所だけ
    if (highlighted)
        AppLookAndFeel::fillListHighlight (g, { 0, 0, width, height }, list.findColour (ThemeColourIds::listSelection));

    const auto textColour = list.findColour (juce::ListBox::textColourId);
    auto area = juce::Rectangle<int> (0, 0, width, height).reduced (DesignTokens::Space::md, 0);

    g.setColour (textColour.withAlpha (0.6f));
    g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label)));
    g.drawText (juce::String (item.count), area.removeFromRight (36), juce::Justification::centredRight);

    // 「すべて」「フォルダなし」は、名前のフォルダと区別がつくよう、少し薄く・太く
    const bool special = item.kind != SessionFolders::Item::Kind::named;
    g.setColour (special ? textColour.withAlpha (0.85f) : textColour);
    g.setFont (nameFont (special));
    if (! special)
    {
        // フォルダの形 (つまみのある四角)
        auto icon = area.removeFromLeft (16).withSizeKeepingCentre (16, 12).toFloat();
        juce::Path folder;
        folder.startNewSubPath (icon.getX(), icon.getBottom());
        folder.lineTo (icon.getX(), icon.getY());
        folder.lineTo (icon.getX() + 6.0f, icon.getY());
        folder.lineTo (icon.getX() + 8.0f, icon.getY() + 2.0f);
        folder.lineTo (icon.getRight(), icon.getY() + 2.0f);
        folder.lineTo (icon.getRight(), icon.getBottom());
        folder.closeSubPath();
        g.setColour (list.findColour (ThemeColourIds::accent).withAlpha (0.85f));
        g.strokePath (folder, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved));   // 塗らずに線だけ (作者の指示)
        area.removeFromLeft (DesignTokens::Space::sm);   // 形 (16) + すき間 (8) = 24。名前の位置は前と同じ
        g.setColour (textColour);
    }

    // 長い名前は折り返す (日本語は単語の区切りが無いので、文字ごと)。行に入りきらない分は切る
    juce::AttributedString text;
    text.append (item.getLabel(), nameFont (special), special ? textColour.withAlpha (0.85f) : textColour);
    text.setWordWrap (juce::AttributedString::byChar);
    text.setJustification (juce::Justification::centredLeft);
    juce::TextLayout layout;
    layout.createLayout (text, (float) area.getWidth());
    const auto textHeight = juce::jmin (layout.getHeight(), (float) area.getHeight());
    const auto textArea = area.toFloat().withSizeKeepingCentre ((float) area.getWidth(), textHeight);
    juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (area);
    layout.draw (g, textArea.withHeight (layout.getHeight()));
}

juce::Rectangle<int> SessionFolderList::getItemBounds (int index) const
{
    return list.getRowPosition (index, true) + list.getPosition();
}

void SessionFolderList::selectedRowsChanged (int row)
{
    if (! updating && juce::isPositiveAndBelow (row, (int) items.size()) && onSelect != nullptr)
        onSelect (items[(size_t) row].getKey());
}

void SessionFolderList::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() || ! juce::isPositiveAndBelow (row, (int) items.size()))
        return;

    const auto item = items[(size_t) row];
    if (item.kind != SessionFolders::Item::Kind::named)
        return;   // 「すべて」「フォルダなし」は変えられない

    juce::PopupMenu menu;
    menu.addItem (1, "名前の変更…"_jp);
    menu.addItem (2, "削除 (中のセッションは消しません)"_jp);
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                        [safe = juce::Component::SafePointer (this), name = item.name] (int result)
    {
        if (safe == nullptr)
            return;
        if (result == 1 && safe->onRename != nullptr)
            safe->onRename (name);
        if (result == 2 && safe->onDelete != nullptr)
            safe->onDelete (name);
    });
}

void SessionFolderList::paint (juce::Graphics& g)
{
    // 枠 (一覧の枠と同じ見た目)
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (findColour (ThemeColourIds::panel));
    g.fillRoundedRectangle (bounds, (float) DesignTokens::Radius::md);
    g.setColour (findColour (ThemeColourIds::cardBorder));
    g.drawRoundedRectangle (bounds.reduced (0.5f), (float) DesignTokens::Radius::md, 1.0f);

    // 見出し (一覧の列の見出しと同じ高さ・文字)
    g.setColour (findColour (ThemeColourIds::textMuted));
    g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::caption, juce::Font::bold)));
    g.drawText ("フォルダー"_jp, getHeadingArea().withTrimmedLeft (DesignTokens::Space::md), juce::Justification::centredLeft);
}

juce::Rectangle<int> SessionFolderList::getHeadingArea() const
{
    return getLocalBounds().reduced (8).removeFromTop (headingHeight).withTrimmedTop (4);
}

void SessionFolderList::resized()
{
    auto area = getLocalBounds().reduced (8);
    area.removeFromTop (headingHeight);
    auto bottom = area.removeFromBottom (52);
    newButton.setBounds (bottom.removeFromRight (44).withSizeKeepingCentre (44, 44));
    list.setBounds (area);
    updateRowHeight();   // 幅が変わると、名前の行数が変わる
}
