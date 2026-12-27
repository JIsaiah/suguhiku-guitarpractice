<!-- このファイルは design/check_design.py が作ります。直接編集しないでください -->
# デザイン仕様との食い違い

ルールは `design/デザイン仕様.md`。許す値は `design/tokens.json` から読んでいます。
余白のスケール: 0, 2, 4, 8, 12, 16, 24, 32, 48 / 角の丸み: 0, 6, 10, 14（3 以下は細い線の端として許す） / 大きさ: 4 の倍数

| 種類 | 件数 |
| --- | --- |
| すき間 | 8 |
| 大きさ | 26 |
| 角の丸み | 4 |
| 文字 | 0 |
| 色 | 5 |
| **合計** | **43** |

## ファイルごとの件数

| ファイル | すき間 | 大きさ | 角の丸み | 文字 | 色 | 合計 |
| --- | --- | --- | --- | --- | --- | --- |
| `Source/UI/DebugLogPanel.cpp` |  | 6 |  |  |  | 6 |
| `Source/UI/SetlistCard.cpp` | 2 | 4 |  |  |  | 6 |
| `Source/Theme/DeathMetalLookAndFeel.cpp` |  | 3 | 3 |  |  | 6 |
| `Source/UI/AppDialog.cpp` |  | 4 |  |  |  | 4 |
| `Source/UI/CountdownOverlay.cpp` |  |  | 1 |  | 3 | 4 |
| `Source/UI/SessionSetupScreen.cpp` | 2 | 2 |  |  |  | 4 |
| `Source/UI/SetlistBar.cpp` | 1 | 3 |  |  |  | 4 |
| `Source/UI/PluginToneCard.cpp` |  | 3 |  |  |  | 3 |
| `Source/UI/RadialMenu.cpp` | 1 |  |  |  | 1 | 2 |
| `Source/UI/SessionPickerPanel.cpp` |  | 1 |  |  |  | 1 |
| `Source/UI/SetlistPanel.cpp` | 1 |  |  |  |  | 1 |
| `Source/UI/TrackTabBar.h` | 1 |  |  |  |  | 1 |
| `Source/Theme/DeathMetalLookAndFeel.h` |  |  |  |  | 1 | 1 |

## `Source/Theme/DeathMetalLookAndFeel.cpp`

- 139 行目 [角の丸み] `fillRoundedRectangle` の丸み 8 → 6 か 10  
  `g.fillRoundedRectangle (bounds, 8.0f);`
- 372 行目 [角の丸み] `fillRoundedRectangle` の丸み 8 → 6 か 10  
  `g.fillRoundedRectangle (bounds, 8.0f);`
- 374 行目 [角の丸み] `drawRoundedRectangle` の丸み 8 → 6 か 10  
  `g.drawRoundedRectangle (bounds, 8.0f, 1.0f);`
- 409 行目 [大きさ] `withSizeKeepingCentre (13)` は 4 の倍数でない  
  `g.fillPath (tick, tick.getTransformToScaleToFit (tickArea.withSizeKeepingCentre (13.0f, 13.0f), true));`
- 409 行目 [大きさ] `withSizeKeepingCentre (13)` は 4 の倍数でない  
  `g.fillPath (tick, tick.getTransformToScaleToFit (tickArea.withSizeKeepingCentre (13.0f, 13.0f), true));`
- 416 行目 [大きさ] `removeFromRight (14)` は 4 の倍数でない  
  `const auto arrow = r.removeFromRight (14).toFloat();`

## `Source/Theme/DeathMetalLookAndFeel.h`

- 54 行目 [色] `Colours::black` を直接書いている (テーマの色を使う)  
  `static void fillScrim (juce::Graphics& g, float amount = 1.0f) { g.fillAll (juce::Colours::black.withAlpha (0.4f * amount)); }`

## `Source/UI/AppDialog.cpp`

- 263 行目 [大きさ] `removeFromTop (6)` は 4 の倍数でない  
  `area.removeFromTop (6);`
- 309 行目 [大きさ] `removeFromTop (10)` は 4 の倍数でない  
  `area.removeFromTop (10);`
- 313 行目 [大きさ] `removeFromTop (34)` は 4 の倍数でない  
  `f.editor->setBounds (area.removeFromTop (34));`
- 315 行目 [大きさ] `removeFromTop (30)` は 4 の倍数でない  
  `f.combo->setBounds (area.removeFromTop (30));`

## `Source/UI/CountdownOverlay.cpp`

- 25 行目 [色] `Colours::black` を直接書いている (テーマの色を使う)  
  `g.setColour (juce::Colours::black.withAlpha (0.8f));`
- 26 行目 [角の丸み] `fillRoundedRectangle` の丸み 8 → 6 か 10  
  `g.fillRoundedRectangle (bounds, 8.0f);`
- 33 行目 [色] `Colours::white` を直接書いている (テーマの色を使う)  
  `g.setColour (juce::Colours::white);`
- 44 行目 [色] `Colours::white` を直接書いている (テーマの色を使う)  
  `g.setColour (juce::Colours::white.withAlpha (0.85f));`

## `Source/UI/DebugLogPanel.cpp`

- 125 行目 [大きさ] `removeFromTop (6)` は 4 の倍数でない  
  `area.removeFromTop (6);`
- 128 行目 [大きさ] `removeFromLeft (110)` は 4 の倍数でない  
  `reloadButton.setBounds (buttons.removeFromLeft (110));`
- 130 行目 [大きさ] `removeFromLeft (130)` は 4 の倍数でない  
  `copyButton.setBounds (buttons.removeFromLeft (130));`
- 131 行目 [大きさ] `removeFromRight (190)` は 4 の倍数でない  
  `dumpFolderButton.setBounds (buttons.removeFromRight (190));`
- 133 行目 [大きさ] `removeFromRight (190)` は 4 の倍数でない  
  `logFolderButton.setBounds (buttons.removeFromRight (190));`
- 135 行目 [大きさ] `removeFromBottom (10)` は 4 の倍数でない  
  `area.removeFromBottom (10);`

## `Source/UI/PluginToneCard.cpp`

- 559 行目 [大きさ] `removeFromTop (6)` は 4 の倍数でない  
  `area.removeFromTop (6);`
- 561 行目 [大きさ] `removeFromTop (6)` は 4 の倍数でない  
  `area.removeFromTop (6);`
- 571 行目 [大きさ] `removeFromTop (6)` は 4 の倍数でない  
  `area.removeFromTop (6);`

## `Source/UI/RadialMenu.cpp`

- 309 行目 [色] `Colours::black` を直接書いている (テーマの色を使う)  
  `juce::DropShadow (juce::Colours::black.withAlpha (0.35f), 28, { 0, 8 }).drawForPath (g, disc);`
- 372 行目 [すき間] `reduced (6)` → 4 か 8  
  `hub.reduced (6.0f).toNearestInt(), juce::Justification::centred, 2);`

## `Source/UI/SessionPickerPanel.cpp`

- 45 行目 [大きさ] `removeFromRight (90)` は 4 の倍数でない  
  `area.removeFromRight (90), juce::Justification::centredRight);`

## `Source/UI/SessionSetupScreen.cpp`

- 260 行目 [すき間] `reduced (18)` → 16 か 24  
  `auto area = getLocalBounds().reduced (24, 18);`
- 293 行目 [大きさ] `removeFromRight (90)` は 4 の倍数でない  
  `tapButton.setBounds (bpmRow.removeFromRight (90));`
- 301 行目 [すき間] `reduced (18)` → 16 か 24  
  `auto buttons = getLocalBounds().reduced (24, 18).removeFromBottom (40);`
- 304 行目 [大きさ] `removeFromRight (130)` は 4 の倍数でない  
  `cancelButton.setBounds (buttons.removeFromRight (130));`

## `Source/UI/SetlistBar.cpp`

- 113 行目 [すき間] `reduced (14)` → 12 か 16  
  `auto area = getLocalBounds().reduced (14, 0);`
- 114 行目 [大きさ] `removeFromBottom (10)` は 4 の倍数でない  
  `progressArea = area.removeFromBottom (10).removeFromTop (4);`
- 117 行目 [大きさ] `removeFromRight (170)` は 4 の倍数でない  
  `stopButton.setBounds (buttons.removeFromRight (170));`
- 120 行目 [大きさ] `removeFromRight (6)` は 4 の倍数でない  
  `buttons.removeFromRight (6);`

## `Source/UI/SetlistCard.cpp`

- 187 行目 [すき間] `withTrimmedTop (10)` → 8 か 12  
  `g.drawText (title, header.withTrimmedBottom (headerHeight / 2 - 4).withTrimmedTop (10),`
- 228 行目 [大きさ] `removeFromRight (10)` は 4 の倍数でない  
  `header.removeFromRight (10);`
- 404 行目 [すき間] `reduced (20)` → 16 か 24  
  `auto area = getBox().reduced (20, 16);`
- 407 行目 [大きさ] `removeFromTop (22)` は 4 の倍数でない  
  `hint.setBounds (area.removeFromTop (22));`
- 411 行目 [大きさ] `removeFromTop (22)` は 4 の倍数でない  
  `error.setBounds (area.removeFromTop (22));   // 入力欄の下に、読めなかったことを出す`
- 421 行目 [大きさ] `withSizeKeepingCentre (230)` は 4 の倍数でない  
  `juce::Rectangle<int> getBox() const { return getLocalBounds().withSizeKeepingCentre (480, 230); }`

## `Source/UI/SetlistPanel.cpp`

- 17 行目 [すき間] `reduced (28)` → 24 か 32  
  `auto area = getLocalBounds().reduced (28, 0);`

## `Source/UI/TrackTabBar.h`

- 238 行目 [すき間] `reduced (10)` → 8 か 12  
  `g.drawFittedText (item.name, r.reduced (10, 0), juce::Justification::centred, 1, 1.0f);`
