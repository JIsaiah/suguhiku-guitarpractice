#include "Session.h"

namespace
{
    // PDF の繰り返しは [始め, 終わり, 回数] の並びで保存する
    juce::var repeatsToVar (const std::vector<Session::PdfRepeat>& repeats)
    {
        juce::Array<juce::var> list;
        for (const auto& r : repeats)
            list.add (juce::Array<juce::var> { r.start, r.end, r.count });
        return list;
    }

    juce::var toneChangesToVar (const std::vector<Session::ToneChange>& changes)
    {
        juce::Array<juce::var> list;
        for (const auto& c : changes)
            list.add (juce::Array<juce::var> { c.ms, c.preset });
        return list;
    }

    std::vector<Session::ToneChange> toneChangesFromVar (const juce::var& value)
    {
        std::vector<Session::ToneChange> changes;
        if (const auto* list = value.getArray())
            for (const auto& item : *list)
                if (changes.size() >= (size_t) Session::maxListItems)
                    break;   // 多すぎる (作り変えたファイル) ときは、それ以上読まない
                else if (const auto* c = item.getArray(); c != nullptr && c->size() >= 2)
                    if (const int preset = (int) (*c)[1]; preset >= 1 && preset <= Session::numToneSlots)
                        Session::addToneChange (changes, { juce::jmax (0, (int) (*c)[0]), preset });
        return changes;
    }

    juce::var tempoEditsToVar (const std::vector<Session::ScoreTempoEdit>& edits)
    {
        juce::Array<juce::var> list;
        for (const auto& e : edits)
            list.add (juce::Array<juce::var> { e.beat, e.bpm });
        return list;
    }

    std::vector<Session::ScoreTempoEdit> tempoEditsFromVar (const juce::var& value)
    {
        std::vector<Session::ScoreTempoEdit> edits;
        if (const auto* list = value.getArray())
            for (const auto& item : *list)
                if (edits.size() >= (size_t) Session::maxListItems)
                    break;
                else if (const auto* e = item.getArray(); e != nullptr && e->size() >= 2
                         && std::isfinite ((double) (*e)[0]) && std::isfinite ((double) (*e)[1]) && (double) (*e)[0] > 0.0)
                    Session::setScoreTempoEdit (edits, { (double) (*e)[0], (double) (*e)[1] });
        return edits;
    }

    std::vector<Session::PdfRepeat> repeatsFromVar (const juce::var& value)
    {
        std::vector<Session::PdfRepeat> repeats;
        if (const auto* list = value.getArray())
            for (const auto& item : *list)
                if (repeats.size() >= (size_t) Session::maxListItems)
                    break;   // 多すぎる (作り変えたファイル) ときは、それ以上読まない
                else if (const auto* r = item.getArray(); r != nullptr && r->size() >= 3
                         && std::isfinite ((double) (*r)[0]) && std::isfinite ((double) (*r)[1]))
                    Session::addPdfRepeat (repeats, { (double) (*r)[0], (double) (*r)[1], (int) (*r)[2] });
        return repeats;
    }
}

// 読み込んだ値を、画面で選べる範囲に収める (セキュリティ: 人から受け取ったセッションに、とても大きい音量などを書かれても、
// 耳や機材を傷めるような音にならないように)。数でないもの (無限大など) は初めの値にする
void Session::limitValues()
{
    const auto limit = [] (double& v, double lo, double hi, double fallback)
    {
        v = std::isfinite (v) ? juce::jlimit (lo, hi, v) : fallback;
    };

    limit (mixSource, 0.0, 1.0, 1.0);           // 音源は 100% まで (スライダーと同じ)
    limit (mixGuitar, 0.0, 1.5, 1.0);
    limit (mixMetronome, 0.0, 1.5, 0.8);
    for (auto& t : tabs)
    {
        limit (t.midiVolume, 0.0, 1.5, 1.0);
        t.preset = juce::jlimit (0, numToneSlots, t.preset);
        t.name = t.name.substring (0, maxPartNameLength);
    }
    limit (inputGainDb, minInputGainDb, maxInputGainDb, 0.0);
    limit (noiseGateDb, minNoiseGateDb, maxNoiseGateDb, minNoiseGateDb);
    for (auto& slot : toneSlots)
    {
        limit (slot.inputGainDb, minInputGainDb, maxInputGainDb, 0.0);
        limit (slot.noiseGateDb, minNoiseGateDb, maxNoiseGateDb, minNoiseGateDb);
    }

    limit (bpm, 20.0, 400.0, 120.0);            // メトロノームが鳴らせる範囲 (AudioEngine::setBpm と同じ)
    limit (lengthSeconds, 0.0, 24.0 * 3600.0, 0.0);
    speedPercent = juce::jlimit (50, 200, speedPercent);   // 下の「速度」のスライダーと同じ
    syncOffsetMs = juce::jlimit (-maxOffsetMs, maxOffsetMs, syncOffsetMs);
    scoreOffsetMs = juce::jlimit (-maxOffsetMs, maxOffsetMs, scoreOffsetMs);
    loopStartMs = juce::jmax (0, loopStartMs);
    loopEndMs = juce::jmax (0, loopEndMs);
}

namespace
{
    juce::String toString (SourceType type)
    {
        switch (type)
        {
            case SourceType::local:   return "local";
            case SourceType::youtube: return "youtube";
            case SourceType::none:    break;
        }
        return "none";
    }

    SourceType sourceTypeFromString (const juce::String& text)
    {
        if (text == "local")   return SourceType::local;
        if (text == "youtube") return SourceType::youtube;
        return SourceType::none;
    }

    juce::String toString (TempoOrigin origin)
    {
        switch (origin)
        {
            case TempoOrigin::score:  return "score";
            case TempoOrigin::online: return "online";
            case TempoOrigin::tap:    return "tap";
            case TempoOrigin::manual: break;
        }
        return "manual";
    }

    TempoOrigin tempoOriginFromString (const juce::String& text)
    {
        if (text == "score")  return TempoOrigin::score;
        if (text == "online") return TempoOrigin::online;
        if (text == "tap")    return TempoOrigin::tap;
        return TempoOrigin::manual;
    }

    juce::var makeObject (std::initializer_list<std::pair<juce::Identifier, juce::var>> properties)
    {
        auto* object = new juce::DynamicObject();

        for (const auto& [key, value] : properties)
            object->setProperty (key, value);

        return juce::var (object);
    }

    juce::var emptyArray()
    {
        return juce::var (juce::Array<juce::var>());
    }

    template <typename T>
    T getOr (const juce::var& value, T fallback)
    {
        if (value.isVoid())
            return fallback;

        if constexpr (std::is_same_v<T, juce::String>)
            return value.toString();
        else
            return static_cast<T> (value);
    }
}

juce::var Session::toVar() const
{
    auto source = sourceType == SourceType::youtube
                    ? makeObject ({ { "type", toString (sourceType) }, { "url", youtubeUrl }, { "length_sec", lengthSeconds } })
                    : makeObject ({ { "type", toString (sourceType) }, { "path", sourcePath }, { "length_sec", lengthSeconds } });

    return makeObject ({
        { "version",    currentVersion },
        { "session_id", sessionId },
        { "title",      title },
        { "artist",     artist },
        { "tuning",     tuning },
        { "difficulty", difficulty },
        { "folder",     folder },
        { "last_opened", lastOpened.toMilliseconds() > 0 ? lastOpened.toISO8601 (true) : juce::String() },
        { "created",     created.toMilliseconds() > 0 ? created.toISO8601 (true) : juce::String() },
        { "source",   source },
        // path は一覧の「形式」のために、ファイルのある最初のタブのものを書く (タブの中身は tabs)
        { "score",    makeObject ({ { "path", scorePaths()[0] },
                                    { "pdf_speed_percent", pdfSpeedPercent } }) },
        // タブ譜のタブ (作者の指示 2026-12-25)。音色の自動切り替えは [位置 (ms), プリセット]、
        // PDF の繰り返しは [始め, 終わり, 回数]、区間の BPM は [拍, BPM] の並び
        { "tabs", [this]
            {
                juce::Array<juce::var> list;
                for (const auto& t : tabs)
                    list.add (makeObject ({ { "name", t.name }, { "path", t.path }, { "track", t.track },
                                            { "preset", t.preset },
                                            { "tone_changes", toneChangesToVar (t.toneChanges) },
                                            { "pdf_repeats", repeatsToVar (t.pdfRepeats) },
                                            { "tempo_edits", tempoEditsToVar (t.tempoEdits) },
                                            { "midi_volume", t.midiVolume }, { "midi_muted", t.midiMuted } }));
                return juce::var (list);
            }() },
        { "active_tab", activeTab },
        { "tone_slots", [this]
            {
                // 音色のプリセット 1・2・3 (空きは null)
                juce::Array<juce::var> slots;
                for (const auto& slot : toneSlots)
                    slots.add (slot.isEmpty() ? juce::var()
                                              : makeObject ({ { "preset_id", slot.tonePresetId }, { "nam_model", slot.namModelPath },
                                                              { "ir", slot.irPath }, { "input_gain_db", slot.inputGainDb },
                                                              { "noise_gate_db", slot.noiseGateDb },
                                                              { "plugin_path", slot.pluginPath }, { "plugin_state", slot.pluginState },
                                                              { "name", slot.name } }));
                return juce::var (slots);
            }() },
        { "tempo",    makeObject ({ { "bpm", bpm }, { "origin", toString (tempoOrigin) },
                                    { "meter", juce::String (meterNumerator) + "/" + juce::String (meterDenominator) },
                                    // BPM の変化: [位置 (ms), BPM] の並び
                                    { "changes", [this]
                                        {
                                            juce::Array<juce::var> list;
                                            for (const auto& c : bpmChanges)
                                                list.add (juce::Array<juce::var> { c.ms, c.bpm });
                                            return juce::var (list);
                                        }() } }) },
        { "playback", makeObject ({ { "speed_percent", speedPercent } }) },
        { "sync",     makeObject ({ { "offset_ms", syncOffsetMs }, { "score_offset_ms", scoreOffsetMs },
                                    { "metronome_start_ms", metronomeStartMs }, { "score_start_ms", scoreStartMs },
                                    { "source_start_ms", sourceStartMs }, { "source_end_ms", sourceEndMs },
                                    { "points", emptyArray() } }) },
        { "layout",   makeObject ({ { "video_in_main_area", videoInMainArea } }) },
        { "loop",     makeObject ({ { "a_ms", loopStartMs }, { "b_ms", loopEndMs }, { "enabled", loopEnabled } }) },
        { "mixer",    makeObject ({ { "source", mixSource }, { "guitar", mixGuitar }, { "metronome", mixMetronome },
                                    { "source_muted", muteSource }, { "guitar_muted", muteGuitar },
                                    { "metronome_muted", muteMetronome } }) },
        { "tone",     makeObject ({ { "type", tonePresetId == "nam" ? "nam" : tonePresetId == "tone3000" ? "vst3" : "builtin" },
                                    { "preset_id", tonePresetId },
                                    { "nam_model", namModelPath },
                                    { "ir", irPath },
                                    { "input_gain_db", inputGainDb },
                                    { "noise_gate_db", noiseGateDb },
                                    // 設計書 6章の "vst3": プラグインのファイルと状態 (今は1つだけ)
                                    { "vst3", pluginPath.isEmpty() ? emptyArray()
                                                                   : juce::var (juce::Array<juce::var> {
                                                                         makeObject ({ { "path", pluginPath },
                                                                                       { "state", pluginState } }) }) } }) },
    });
}

Session Session::fromVar (const juce::var& value)
{
    Session s;

    s.sessionId = getOr<juce::String> (value["session_id"], {});
    s.title = getOr<juce::String> (value["title"], {});
    s.artist = getOr<juce::String> (value["artist"], {});
    s.tuning = getOr<juce::String> (value["tuning"], {});
    s.difficulty = juce::jlimit (0, maxDifficulty, getOr<int> (value["difficulty"], 0));
    s.folder = getOr<juce::String> (value["folder"], {});
    if (const auto opened = getOr<juce::String> (value["last_opened"], {}); opened.isNotEmpty())
        s.lastOpened = juce::Time::fromISO8601 (opened);
    if (const auto made = getOr<juce::String> (value["created"], {}); made.isNotEmpty())
        s.created = juce::Time::fromISO8601 (made);

    const auto& source = value["source"];
    s.sourceType = sourceTypeFromString (getOr<juce::String> (source["type"], "none"));
    s.sourcePath = getOr<juce::String> (source["path"], {});
    s.youtubeUrl = getOr<juce::String> (source["url"], {});
    s.lengthSeconds = getOr<double> (source["length_sec"], 0.0);

    const auto& score = value["score"];
    // 流れる速さ: 前の版は「1画面 ○ 小節」(pdf_bars_per_screen) で保存していたので、同じ速さの % に直して読む
    if (! score["pdf_speed_percent"].isVoid())
        s.pdfSpeedPercent = getOr<int> (score["pdf_speed_percent"], 100);
    else if (const auto bars = getOr<int> (score["pdf_bars_per_screen"], 0); bars > 0)
        s.pdfSpeedPercent = juce::roundToInt (100.0 * pdfBarsPerScreenAt100 / bars);
    s.pdfSpeedPercent = juce::jlimit (minPdfSpeedPercent, maxPdfSpeedPercent, s.pdfSpeedPercent);

    const auto& tempo = value["tempo"];
    s.bpm = getOr<double> (tempo["bpm"], 120.0);
    s.tempoOrigin = tempoOriginFromString (getOr<juce::String> (tempo["origin"], "manual"));
    if (const auto meter = getOr<juce::String> (tempo["meter"], "4/4"); meter.containsChar ('/'))
    {
        s.meterNumerator = juce::jlimit (1, maxMeterNumerator, meter.upToFirstOccurrenceOf ("/", false, false).getIntValue());
        s.meterDenominator = juce::jlimit (1, maxMeterDenominator, meter.fromFirstOccurrenceOf ("/", false, false).getIntValue());
    }
    if (const auto* changes = tempo["changes"].getArray())
        for (const auto& item : *changes)
            if (s.bpmChanges.size() >= (size_t) maxListItems)
                break;   // 多すぎる (作り変えたファイル) ときは、それ以上読まない
            else if (const auto* c = item.getArray(); c != nullptr && c->size() >= 2 && std::isfinite ((double) (*c)[1]))
                addBpmChange (s.bpmChanges, { (int) (*c)[0], (double) (*c)[1] });

    s.speedPercent = getOr<int> (value["playback"]["speed_percent"], 100);
    s.syncOffsetMs = getOr<int> (value["sync"]["offset_ms"], 0);
    s.scoreOffsetMs = getOr<int> (value["sync"]["score_offset_ms"], 0);
    s.metronomeStartMs = juce::jmax (0, getOr<int> (value["sync"]["metronome_start_ms"], 0));
    s.scoreStartMs = juce::jmax (0, getOr<int> (value["sync"]["score_start_ms"], 0));
    s.sourceStartMs = juce::jmax (0, getOr<int> (value["sync"]["source_start_ms"], 0));
    s.sourceEndMs = juce::jmax (0, getOr<int> (value["sync"]["source_end_ms"], 0));
    s.videoInMainArea = getOr<bool> (value["layout"]["video_in_main_area"], false);

    const auto& loop = value["loop"];
    s.loopStartMs = getOr<int> (loop["a_ms"], 0);
    s.loopEndMs = getOr<int> (loop["b_ms"], 0);
    s.loopEnabled = getOr<bool> (loop["enabled"], false);

    const auto& mixer = value["mixer"];
    s.mixSource = getOr<double> (mixer["source"], 1.0);
    s.mixGuitar = getOr<double> (mixer["guitar"], 1.0);
    s.mixMetronome = getOr<double> (mixer["metronome"], 0.8);
    s.muteSource = getOr<bool> (mixer["source_muted"], false);
    s.muteGuitar = getOr<bool> (mixer["guitar_muted"], false);
    s.muteMetronome = getOr<bool> (mixer["metronome_muted"], false);

    const auto& tone = value["tone"];
    s.tonePresetId = getOr<juce::String> (tone["preset_id"], "clean-01");
    s.namModelPath = getOr<juce::String> (tone["nam_model"], {});
    s.irPath = getOr<juce::String> (tone["ir"], {});
    s.inputGainDb = getOr<double> (tone["input_gain_db"], 0.0);
    s.noiseGateDb = getOr<double> (tone["noise_gate_db"], -90.0);

    // タブ譜のタブ
    if (const auto* list = value["tabs"].getArray(); list != nullptr && ! list->isEmpty())
    {
        s.tabs.clear();
        for (const auto& item : *list)
        {
            if (s.tabs.size() >= (size_t) maxTabs || ! item.isObject())
                continue;
            ScoreTab t;
            t.name = getOr<juce::String> (item["name"], {});
            t.path = getOr<juce::String> (item["path"], {});
            t.track = getOr<int> (item["track"], -1);
            t.preset = getOr<int> (item["preset"], 0);
            t.toneChanges = toneChangesFromVar (item["tone_changes"]);
            t.pdfRepeats = repeatsFromVar (item["pdf_repeats"]);
            t.tempoEdits = tempoEditsFromVar (item["tempo_edits"]);
            t.midiVolume = getOr<double> (item["midi_volume"], 1.0);
            t.midiMuted = getOr<bool> (item["midi_muted"], true);
            s.tabs.push_back (std::move (t));
        }
        if (s.tabs.empty())
            s.tabs.emplace_back();
        s.activeTab = juce::jlimit (0, (int) s.tabs.size() - 1, getOr<int> (value["active_tab"], 0));
    }
    else
    {
        // 前の版 (リード・バッキング) のファイル: リードをタブ 1、バッキングをタブ 2 にする。
        // .gp はリード・バッキングで同じファイルの別のトラック、PDF は 1つ目・2つ目のファイル
        const auto& oldMixer = value["mixer"];
        const auto path = getOr<juce::String> (score["path"], {});
        const auto pdf = path.endsWithIgnoreCase (".pdf");
        const auto backingPdf = getOr<juce::String> (score["pdf_backing_path"], {});
        const auto leadTrack = getOr<int> (score["lead_track"], -1);
        const auto backingTrack = getOr<int> (score["backing_track"], -1);
        const auto tempoEdits = tempoEditsFromVar (tempo["score_edits"]);

        ScoreTab lead;
        lead.name = getOr<juce::String> (score["lead_name"], {});
        lead.path = path;
        lead.track = pdf ? -1 : leadTrack;
        lead.preset = getOr<int> (score["lead_preset"], 0);
        lead.toneChanges = toneChangesFromVar (value["tone_changes"]);
        lead.pdfRepeats = repeatsFromVar (score["pdf_repeats"]);
        lead.tempoEdits = tempoEdits;
        lead.midiVolume = getOr<double> (oldMixer["lead_tab"], 1.0);
        lead.midiMuted = getOr<bool> (oldMixer["lead_tab_muted"], true);

        ScoreTab backing;
        backing.name = getOr<juce::String> (score["backing_name"], {});
        backing.path = pdf ? backingPdf : path;
        backing.track = pdf ? -1 : backingTrack;
        backing.preset = getOr<int> (score["backing_preset"], 0);
        backing.toneChanges = toneChangesFromVar (value["backing_tone_changes"]);
        backing.pdfRepeats = repeatsFromVar (score["pdf_backing_repeats"]);
        backing.tempoEdits = tempoEdits;
        backing.midiVolume = getOr<double> (oldMixer["backing_tab"], 1.0);
        backing.midiMuted = getOr<bool> (oldMixer["backing_tab_muted"], true);

        const auto hasBacking = path.isNotEmpty() && (pdf ? backingPdf.isNotEmpty() : backingTrack >= 0);
        const auto hasLead = ! (hasBacking && ! pdf && leadTrack < 0);   // バッキングだけのセッション

        s.tabs.clear();
        if (hasLead)
            s.tabs.push_back (lead);
        if (hasBacking)
            s.tabs.push_back (backing);
        s.activeTab = hasLead && hasBacking && getOr<juce::String> (score["active"], "lead") == "backing" ? 1 : 0;
    }

    if (const auto* slots = value["tone_slots"].getArray())
        for (int i = 0; i < juce::jmin (numToneSlots, slots->size()); ++i)
        {
            const auto& slot = slots->getReference (i);
            if (! slot.isObject())
                continue;

            auto& t = s.toneSlots[(size_t) i];
            t.tonePresetId = getOr<juce::String> (slot["preset_id"], {});
            t.namModelPath = getOr<juce::String> (slot["nam_model"], {});
            t.irPath = getOr<juce::String> (slot["ir"], {});
            t.inputGainDb = getOr<double> (slot["input_gain_db"], 0.0);
            t.noiseGateDb = getOr<double> (slot["noise_gate_db"], -90.0);
            t.pluginPath = getOr<juce::String> (slot["plugin_path"], {});
            t.pluginState = getOr<juce::String> (slot["plugin_state"], {});
            t.name = getOr<juce::String> (slot["name"], {}).substring (0, ToneSlot::maxNameLength);
        }

    if (const auto* plugins = tone["vst3"].getArray(); plugins != nullptr && ! plugins->isEmpty())
    {
        const auto& plugin = plugins->getReference (0);
        s.pluginPath = getOr<juce::String> (plugin["path"], {});
        s.pluginState = getOr<juce::String> (plugin["state"], {});
    }

    s.limitValues();
    return s;
}

void Session::ScoreTab::setFile (const juce::String& newPath)
{
    path = newPath;
    track = -1;
    pdfRepeats.clear();
    tempoEdits.clear();   // 区間ごとに直した BPM は、前のタブ譜の拍の位置なので使えない
}

bool Session::hasAnyScore() const
{
    return std::any_of (tabs.begin(), tabs.end(), [] (const ScoreTab& t) { return t.hasFile(); });
}

juce::StringArray Session::scorePaths() const
{
    juce::StringArray paths;
    for (const auto& t : tabs)
        if (t.hasFile())
            paths.add (t.path);
    return paths;
}

int Session::addTab()
{
    if ((int) tabs.size() >= maxTabs)
        return -1;
    tabs.emplace_back();
    return (int) tabs.size() - 1;
}

void Session::removeTab (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) tabs.size()))
        return;

    if (tabs.size() == 1)
    {
        tabs[0] = ScoreTab();   // 最後の 1 つは、空のタブにする
        activeTab = 0;
        return;
    }

    tabs.erase (tabs.begin() + index);
    if (activeTab > index || activeTab >= (int) tabs.size())
        activeTab = juce::jmax (0, activeTab - 1);
}

void Session::moveTab (int from, int to)
{
    const auto n = (int) tabs.size();
    if (! juce::isPositiveAndBelow (from, n) || ! juce::isPositiveAndBelow (to, n) || from == to)
        return;

    auto moved = std::move (tabs[(size_t) from]);
    tabs.erase (tabs.begin() + from);
    tabs.insert (tabs.begin() + to, std::move (moved));

    // 今のタブは、同じタブを指したまま
    if (activeTab == from)
        activeTab = to;
    else if (from < activeTab && to >= activeTab)
        --activeTab;
    else if (from > activeTab && to <= activeTab)
        ++activeTab;
}

juce::String Session::defaultTabName (int index)
{
    return juce::String::fromUTF8 ("タブ ") + juce::String (index + 1);
}

int Session::setScoreFiles (juce::Array<juce::File> files)
{
    files.removeIf ([] (const juce::File& f) { return f == juce::File(); });
    if (files.isEmpty())
        return 0;

    // ファイルを選ぶ画面は、選んだ順に返すとは限らないので、名前の順にする (01.pdf → 今のタブ、02.pdf → 新しいタブ)
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileName().compareNatural (b.getFileName()) < 0; });

    tab().setFile (files[0].getFullPathName());

    // PDF をいくつか選んだときだけ、2 つ目からを新しいタブにする (Guitar Pro などは 1 つ目だけ)
    int added = 0;
    const auto isPdf = [] (const juce::File& f) { return f.hasFileExtension ("pdf"); };
    if (isPdf (files[0]))
        for (int i = 1; i < files.size(); ++i)
        {
            if (! isPdf (files[i]))
                continue;
            const auto index = addTab();
            if (index < 0)
                break;
            tabs[(size_t) index].setFile (files[i].getFullPathName());
            ++added;
        }
    return added;
}

bool Session::addPdfRepeat (std::vector<PdfRepeat>& repeats, PdfRepeat repeat)
{
    if (! (repeat.end > repeat.start))
        return false;

    repeat.count = juce::jlimit (2, maxPdfRepeatCount, repeat.count);
    // 重なる繰り返しは消す (繰り返しの中の繰り返しは扱わない)
    repeats.erase (std::remove_if (repeats.begin(), repeats.end(), [&repeat] (const PdfRepeat& r)
                                   { return r.start < repeat.end && repeat.start < r.end; }),
                   repeats.end());
    repeats.push_back (repeat);
    std::sort (repeats.begin(), repeats.end(), [] (const PdfRepeat& a, const PdfRepeat& b) { return a.start < b.start; });
    return true;
}

void Session::addToneChange (std::vector<ToneChange>& changes, ToneChange change)
{
    changes.erase (std::remove_if (changes.begin(), changes.end(),
                                   [&change] (const ToneChange& c) { return std::abs (c.ms - change.ms) <= 200; }),
                   changes.end());
    changes.push_back (change);
    std::sort (changes.begin(), changes.end(), [] (const ToneChange& a, const ToneChange& b) { return a.ms < b.ms; });
}

void Session::addBpmChange (std::vector<BpmChange>& changes, BpmChange change)
{
    change.ms = juce::jmax (0, change.ms);
    change.bpm = juce::jlimit (minBpm, maxBpm, change.bpm);
    changes.erase (std::remove_if (changes.begin(), changes.end(),
                                   [&change] (const BpmChange& c) { return std::abs (c.ms - change.ms) <= 200; }),
                   changes.end());
    changes.push_back (change);
    std::sort (changes.begin(), changes.end(), [] (const BpmChange& a, const BpmChange& b) { return a.ms < b.ms; });
}

void Session::setScoreTempoEdit (std::vector<ScoreTempoEdit>& edits, ScoreTempoEdit edit)
{
    edit.bpm = juce::jlimit (minBpm, maxBpm, edit.bpm);
    edits.erase (std::remove_if (edits.begin(), edits.end(),
                                 [&edit] (const ScoreTempoEdit& e) { return std::abs (e.beat - edit.beat) < 1.0e-3; }),
                 edits.end());
    edits.push_back (edit);
    std::sort (edits.begin(), edits.end(), [] (const ScoreTempoEdit& a, const ScoreTempoEdit& b) { return a.beat < b.beat; });
}

double Session::bpmAt (int positionMs) const
{
    auto result = bpm;
    for (const auto& c : bpmChanges)
        if (c.ms <= positionMs)
            result = c.bpm;
    return result;
}

int Session::toneChangeAt (const std::vector<ToneChange>& changes, int positionMs)
{
    int found = -1;
    for (int i = 0; i < (int) changes.size(); ++i)
        if (changes[(size_t) i].ms <= positionMs)
            found = i;
    return found;
}
