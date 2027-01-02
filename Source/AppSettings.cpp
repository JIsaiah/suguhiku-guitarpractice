#include "AppSettings.h"

namespace
{
    constexpr const char* skipKey = "skipSeconds";
    constexpr const char* preStartDelayKey = "preStartDelaySeconds";
    constexpr const char* songGapKey = "setlistCountdownSeconds";   // 前の "songGapSeconds" (既定 5) は引き継がない
    constexpr const char* expandedSetlistsKey = "expandedSetlists";
    constexpr const char* wheelSpeedKey = "wheelStepSpeed";
    constexpr const char* wheelBpmKey = "wheelStepBpm";
    constexpr const char* wheelVolumeKey = "wheelStepVolume";
    constexpr const char* wheelOffsetKey = "wheelStepOffset";
    constexpr const char* sidePanelWidthKey = "sidePanelWidth";
    constexpr const char* scoreEqualBarsKey = "scoreEqualBars";
    constexpr const char* scoreBarsPerRowKey = "scoreBarsPerRow";
    constexpr const char* libraryTabKey = "libraryTab";
    constexpr const char* guitarMasterKey = "guitarMasterPercent";
    constexpr const char* sessionFoldersKey = "sessionFolders";
    constexpr const char* sessionFolderFilterKey = "sessionFolderFilter";
    constexpr const char* sessionSortKeyKey = "sessionSortKey";
    constexpr const char* sessionSortAscendingKey = "sessionSortAscending";
}

AppSettings::AppSettings (juce::PropertiesFile& f)
    : file (f)
{
    skipSeconds = juce::jlimit (minSkipSeconds, maxSkipSeconds, file.getIntValue (skipKey, 5));
    preStartDelaySeconds = juce::jlimit (0, maxPreStartDelaySeconds, file.getIntValue (preStartDelayKey, defaultPreStartDelaySeconds));
    songGapSeconds = juce::jlimit (0, maxSongGapSeconds, file.getIntValue (songGapKey, defaultSongGapSeconds));
    guitarMasterPercent = juce::jlimit (0, maxGuitarMasterPercent, file.getIntValue (guitarMasterKey, 100));
    wheel.speedPercent = juce::jlimit (1, 50, file.getIntValue (wheelSpeedKey, 5));
    wheel.bpm = juce::jlimit (1, 20, file.getIntValue (wheelBpmKey, 1));
    wheel.volumePercent = juce::jlimit (1, 50, file.getIntValue (wheelVolumeKey, 5));
    wheel.offsetMs = juce::jlimit (1, 500, file.getIntValue (wheelOffsetKey, 10));
    sidePanelWidth = juce::jlimit (minSidePanelWidth, maxSidePanelWidth, file.getIntValue (sidePanelWidthKey, 400));
    scoreEqualBars = file.getBoolValue (scoreEqualBarsKey, false);
    scoreBarsPerRow = file.getIntValue (scoreBarsPerRowKey, 0);
    if (scoreBarsPerRow != 0)
        scoreBarsPerRow = juce::jlimit (2, 6, scoreBarsPerRow);
    libraryTab = juce::jlimit (0, 2, file.getIntValue (libraryTabKey, 0));
}

bool AppSettings::getGpuRendering() const
{
    return file.getBoolValue ("gpuRendering", true);
}

void AppSettings::setGpuRendering (bool useGpu)
{
    file.setValue ("gpuRendering", useGpu);   // 描き方を変えるのは画面の側 (RenderingMode::apply)
}

void AppSettings::setLibraryTab (int tab)
{
    // 一覧のタブを押したときだけ変わるので、知らせは出さずに保存する
    libraryTab = juce::jlimit (0, 2, tab);
    file.setValue (libraryTabKey, libraryTab);
}

bool AppSettings::getFreePlayBigMetronome() const
{
    return file.getBoolValue ("freePlayBigMetronome", false);
}

void AppSettings::setFreePlayBigMetronome (bool big)
{
    file.setValue ("freePlayBigMetronome", big);   // ボタンを押したときだけ変わるので、知らせは出さない
}

bool AppSettings::getRecordMetronome() const
{
    return file.getBoolValue ("recordMetronome", true);
}

void AppSettings::setRecordMetronome (bool include)
{
    file.setValue ("recordMetronome", include);
}

juce::String AppSettings::getRecordFolder() const
{
    return file.getValue ("recordFolder");
}

void AppSettings::setRecordFolder (const juce::String& path)
{
    file.setValue ("recordFolder", path);
}

juce::String AppSettings::getRecordFormat() const
{
    return file.getValue ("recordFormat", "wav") == "mp3" ? "mp3" : "wav";
}

void AppSettings::setRecordFormat (const juce::String& format)
{
    file.setValue ("recordFormat", format);
}

bool AppSettings::getVideoCardCollapsed() const
{
    return file.getBoolValue ("videoCardCollapsed", false);
}

void AppSettings::setVideoCardCollapsed (bool collapsed)
{
    // ボタンを押したときだけ変わるので、知らせは出さずに保存する
    file.setValue ("videoCardCollapsed", collapsed);
}

bool AppSettings::getBottomBarCollapsed() const
{
    return file.getBoolValue ("bottomBarCollapsed", false);
}

void AppSettings::setBottomBarCollapsed (bool collapsed)
{
    // ボタンを押したときだけ変わるので、知らせは出さずに保存する
    file.setValue ("bottomBarCollapsed", collapsed);
}

bool AppSettings::getSidePanelVisible() const
{
    return file.getBoolValue ("sidePanelVisible", true);
}

void AppSettings::setSidePanelVisible (bool visible)
{
    file.setValue ("sidePanelVisible", visible);   // ボタンを押したときだけ変わるので、知らせは出さない
}

void AppSettings::setScoreEqualBars (bool equal)
{
    // 練習画面のトグルで変えるだけなので、知らせは出さずに保存する
    scoreEqualBars = equal;
    file.setValue (scoreEqualBarsKey, equal);
}

void AppSettings::setScoreBarsPerRow (int bars)
{
    scoreBarsPerRow = bars == 0 ? 0 : juce::jlimit (2, 6, bars);
    file.setValue (scoreBarsPerRowKey, scoreBarsPerRow);
}

void AppSettings::setSkipSeconds (int seconds)
{
    seconds = juce::jlimit (minSkipSeconds, maxSkipSeconds, seconds);
    if (seconds != skipSeconds)
    {
        skipSeconds = seconds;
        save();
    }
}

void AppSettings::setPreStartDelaySeconds (int seconds)
{
    seconds = juce::jlimit (0, maxPreStartDelaySeconds, seconds);
    if (seconds != preStartDelaySeconds)
    {
        preStartDelaySeconds = seconds;
        save();
    }
}

void AppSettings::setSongGapSeconds (int seconds)
{
    seconds = juce::jlimit (0, maxSongGapSeconds, seconds);
    if (seconds != songGapSeconds)
    {
        songGapSeconds = seconds;
        save();
    }
}

void AppSettings::setGuitarMasterPercent (int percent)
{
    percent = juce::jlimit (0, maxGuitarMasterPercent, percent);
    if (percent != guitarMasterPercent)
    {
        guitarMasterPercent = percent;
        save();
    }
}

juce::StringArray AppSettings::getSessionFolders() const
{
    // フォルダ名には「,」も使えるよう、改行で区切って保存する
    auto names = juce::StringArray::fromLines (file.getValue (sessionFoldersKey));
    names.removeEmptyStrings();
    return names;
}

void AppSettings::setSessionFolders (const juce::StringArray& names)
{
    file.setValue (sessionFoldersKey, names.joinIntoString ("\n"));
}

juce::String AppSettings::getSessionFolderFilter() const
{
    return file.getValue (sessionFolderFilterKey, "all");
}

void AppSettings::setSessionFolderFilter (const juce::String& filter)
{
    file.setValue (sessionFolderFilterKey, filter);
}

double AppSettings::getFolderPanelFraction() const
{
    return file.getDoubleValue ("folderPanelFraction", 0.23);
}

void AppSettings::setFolderPanelFraction (double fraction)
{
    // ドラッグを離したときだけ変わるので、知らせは出さずに保存する
    file.setValue ("folderPanelFraction", fraction);
}

juce::String AppSettings::getSessionSortKey() const
{
    return file.getValue (sessionSortKeyKey, "lastPracticed");
}

bool AppSettings::getSessionSortAscending() const
{
    return file.getBoolValue (sessionSortAscendingKey, false);
}

void AppSettings::setSessionSort (const juce::String& key, bool ascending)
{
    // 見出しをクリックしたときだけ変わるので、知らせは出さずに保存する
    file.setValue (sessionSortKeyKey, key);
    file.setValue (sessionSortAscendingKey, ascending);
}

juce::StringArray AppSettings::getExpandedSetlists() const
{
    return juce::StringArray::fromTokens (file.getValue (expandedSetlistsKey), ",", {});
}

void AppSettings::setExpandedSetlists (const juce::StringArray& setlistIds)
{
    // カードを開閉したときだけ変わるので、知らせは出さずに保存する
    file.setValue (expandedSetlistsKey, setlistIds.joinIntoString (","));
}

void AppSettings::setWheelSteps (const WheelSteps& steps)
{
    wheel = steps;
    save();
}

void AppSettings::setSidePanelWidth (int width)
{
    // 引っ張っている間に何度も呼ばれるので、知らせは出さずに保存だけする
    sidePanelWidth = juce::jlimit (minSidePanelWidth, maxSidePanelWidth, width);
    file.setValue (sidePanelWidthKey, sidePanelWidth);
}

void AppSettings::save()
{
    file.setValue (skipKey, skipSeconds);
    file.setValue (preStartDelayKey, preStartDelaySeconds);
    file.setValue (songGapKey, songGapSeconds);
    file.setValue (guitarMasterKey, guitarMasterPercent);
    file.setValue (wheelSpeedKey, wheel.speedPercent);
    file.setValue (wheelBpmKey, wheel.bpm);
    file.setValue (wheelVolumeKey, wheel.volumePercent);
    file.setValue (wheelOffsetKey, wheel.offsetMs);
    sendChangeMessage();
}
