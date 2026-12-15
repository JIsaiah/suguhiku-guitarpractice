#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Icons.h"
#include "../Model/SessionStore.h"

// セットリストに曲を追加するパネル (setlist-mode.md 4.4)
// - セッションをクリックするたびに、末尾に1件追加する (同じものを何度押しても追加される)
// - 開いたままにして続けて追加できる。「閉じる」で終わる
// - 追加した回数を「追加済み×2」のように出す
class SessionPickerPanel final : public juce::Component,
                                 private juce::ListBoxModel
{
public:
    SessionPickerPanel();

    // 一覧と、追加先のセットリストの名前・各セッションが入っている回数
    void setSessions (std::vector<SessionStore::Entry> sessions);
    void setTarget (const juce::String& setlistName, std::function<int (const juce::String& sessionId)> countInSetlist);
    void refreshCounts() { listBox.repaint(); }

    std::function<void (const juce::String& sessionId)> onAdd;
    std::function<void()> onClose;

    void paint (juce::Graphics& g) override;
    void resized() override;

    // キーボード操作 (一覧画面の矢印・Enter)
    int getNumItems() const noexcept { return (int) sessions.size(); }
    juce::Rectangle<int> getItemBounds (int index) const { return listBox.getRowPosition (index, true) + listBox.getPosition(); }
    juce::Rectangle<int> getListArea() const { return listBox.getBounds(); }
    void scrollToItem (int index) { listBox.scrollToEnsureRowIsOnscreen (index); }
    void addItem (int index);   // クリックと同じ (末尾に追加する)
    juce::Button& getCloseButton() noexcept { return closeButton; }

private:
    int getNumRows() override { return (int) sessions.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;

    std::vector<SessionStore::Entry> sessions;
    juce::String targetName;
    std::function<int (const juce::String&)> countOf;

    juce::ListBox listBox { {}, this };
    BackButton closeButton;   // 題の左の戻る矢印 (アプリ共通)
};
