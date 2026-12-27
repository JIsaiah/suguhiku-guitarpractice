#include "SetlistPanel.h"
#include "AppDialog.h"
#include "../Text.h"

namespace
{
    constexpr int cardGap = 12;
    constexpr int newButtonSize = 44;   // 右下の「＋」(正方形)
    constexpr int pastHeadingHeight = 24;   // 「過去のセトリ」の区切り
}

void SetlistPanel::PastHeading::paint (juce::Graphics& g)
{
    const auto text = "過去のセトリ"_jp;
    const auto font = AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label, juce::Font::bold));
    const auto textWidth = juce::GlyphArrangement::getStringWidthInt (juce::Font (font), text) + 24;
    auto area = getLocalBounds().reduced (DesignTokens::Space::xxl, 0);
    const auto centre = area.getCentreX();
    const auto y = (float) area.getCentreY();

    g.setColour (findColour (ThemeColourIds::border));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom ((float) area.getX(), y, (float) (centre - textWidth / 2), y + 1.0f));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom ((float) (centre + textWidth / 2), y, (float) area.getRight(), y + 1.0f));

    g.setColour (findColour (ThemeColourIds::textMuted));
    g.setFont (font);
    g.drawText (text, area.withSizeKeepingCentre (textWidth, area.getHeight()), juce::Justification::centred);
}

SetlistPanel::SetlistPanel (SessionLibrary& l, SetlistStore& s, ThemeManager& t, AppSettings& a)
    : library (l), store (s), theme (t), settings (a)
{
    for (const auto& id : settings.getExpandedSetlists())
        expandedIds.insert (id);

    newButton.setTooltip ("新しいセットリスト"_jp);
    newButton.onClick = [this] { createSetlist(); };

    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
    addAndMakeVisible (newButton);   // カードの上に重ねて、右下に置く (スクロールしても動かない)

    refresh();
}

void SetlistPanel::refresh()
{
    cards.clear();

    for (auto& setlist : store.list())
    {
        const auto id = setlist.setlistId;
        auto card = std::make_unique<SetlistCard> (std::move (setlist), library, store, theme);

        card->setExpanded (expandedIds.count (id) > 0);
        card->onLayoutChanged = [this] { layoutCards(); };
        card->onPlay = [this, id] (int index) { if (onPlay != nullptr) onPlay (id, index); };
        card->onOpenSession = [this] (const juce::String& sessionId) { if (onOpenSession != nullptr) onOpenSession (sessionId); };
        card->onRequestAdd = [this, raw = card.get()] { if (onRequestAdd != nullptr) onRequestAdd (raw); };
        card->onDeleted = [this, id] { removeCardLater (id); };
        // 「ライブ終わった」を付けた・外した: 並べ直す (カードのメニューの中から呼ばれるので、作り直しは次のメッセージで)
        card->onFinishedChanged = [this]
        {
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)] { if (safe != nullptr) safe->refresh(); });
        };

        content.addAndMakeVisible (*card);
        cards.push_back (std::move (card));
    }

    // ライブが終わったセットリストは、まだのものの後ろに並べる (それぞれの中の順はそのまま)
    std::stable_partition (cards.begin(), cards.end(), [] (const auto& c) { return ! c->getSetlist().finished; });
    content.addChildComponent (pastHeading);

    layoutCards();
}

SetlistCard* SetlistPanel::findCard (const juce::String& setlistId) const
{
    for (const auto& card : cards)
        if (card->getSetlist().setlistId == setlistId)
            return card.get();

    return nullptr;
}

void SetlistPanel::createSetlist()
{
    auto setlist = store.createNew();
    if (! store.save (setlist))
    {
        AppDialog::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon,
                                                "保存できませんでした"_jp,
                                                store.getDirectory().getFullPathName());
        return;
    }

    // 作ったものは開いた状態で先頭に出し、すぐに追加パネルを開く (名前はあとから変えられる)
    expandedIds.insert (setlist.setlistId);
    refresh();
    viewport.setViewPosition (0, 0);

    if (auto* card = findCard (setlist.setlistId); card != nullptr && onRequestAdd != nullptr)
        onRequestAdd (card);
}

void SetlistPanel::removeCardLater (const juce::String& setlistId)
{
    // カード自身のコールバックの中から呼ばれるので、カードの破棄は次のメッセージで
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this), setlistId]
    {
        if (safe == nullptr)
            return;

        if (auto* card = safe->findCard (setlistId); card != nullptr && safe->onRequestAdd != nullptr)
            safe->onRequestAdd (nullptr);   // 追加パネルがこのカードを指していたら閉じる

        safe->expandedIds.erase (setlistId);
        safe->refresh();
    });
}

void SetlistPanel::layoutCards()
{
    // 開閉はここを通るので、開いているカードを覚えておく (消したセットリストは自然に外れる)
    juce::StringArray ids;
    expandedIds.clear();
    for (const auto& card : cards)
        if (card->isExpanded())
        {
            ids.add (card->getSetlist().setlistId);
            expandedIds.insert (card->getSetlist().setlistId);
        }

    ids.sort (false);
    auto saved = settings.getExpandedSetlists();
    saved.sort (false);
    if (ids != saved)
        settings.setExpandedSetlists (ids);

    // スクロールバーの分の幅は、出ていないときも空けておく (作者の指示: スクロールバーが出たり消えたりしても、
    // カードの幅・右の端が変わらないように。たたむアニメーションの途中で出入りしても、カードが揺れない)
    const auto width = juce::jmax (0, viewport.getWidth() - viewport.getScrollBarThickness());
    int y = 0;

    bool headingPlaced = false;
    for (const auto& card : cards)
    {
        // ライブが終わったセットリストの前に「過去のセトリ」の区切り
        if (card->getSetlist().finished && ! headingPlaced)
        {
            headingPlaced = true;
            pastHeading.setBounds (0, y, width, pastHeadingHeight);
            y += pastHeadingHeight + cardGap;
        }

        const auto height = card->getPreferredHeight();
        card->setBounds (0, y, width, height);
        y += height + cardGap;
    }
    pastHeading.setVisible (headingPlaced);

    // いちばん下のカードが「＋」に隠れないよう、下に「＋」の分の余白を足す
    content.setSize (width, juce::jmax (y + newButtonSize + 8, viewport.getHeight()));
}

void SetlistPanel::paint (juce::Graphics& g)
{
    if (! cards.empty())
        return;

    g.setColour (findColour (ThemeColourIds::textMuted));
    g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::body)));
    g.drawFittedText ("セットリストがありません。\n右下の「＋」から作成してください。"_jp,
                      getLocalBounds().withHeight (160), juce::Justification::centred, 2);
}

void SetlistPanel::resized()
{
    viewport.setBounds (getLocalBounds());
    newButton.setBounds (getLocalBounds().removeFromBottom (newButtonSize + 8).removeFromRight (newButtonSize + 8)
                             .removeFromTop (newButtonSize).removeFromLeft (newButtonSize));
    layoutCards();
}
