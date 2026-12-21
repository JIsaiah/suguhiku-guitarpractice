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
    limit (mixLeadTab, 0.0, 1.5, 1.0);
    limit (mixBackingTab, 0.0, 1.5, 1.0);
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
        { "score",    makeObject ({ { "path", scorePath }, { "track_index", scoreTrackIndex },
                                    { "pdf_speed_percent", pdfSpeedPercent },
                                    { "pdf_backing_path", pdfBackingPath },
                                    { "pdf_repeats", repeatsToVar (pdfRepeats) },
                                    { "pdf_backing_repeats", repeatsToVar (pdfBackingRepeats) },
                                    // リード・バッキング
                                    { "lead_track", leadTrack }, { "backing_track", backingTrack },
                                    { "active", backingActive ? "backing" : "lead" },
                                    { "lead_preset", leadPreset }, { "backing_preset", backingPreset },
                                    { "lead_name", leadName }, { "backing_name", backingName } }) },
        // 音色の自動切り替え: [位置 (ms), プリセット] の並び。tone_changes がリード、backing_tone_changes がバッキング
        { "tone_changes", toneChangesToVar (toneChanges) },
        { "backing_tone_changes", toneChangesToVar (backingToneChanges) },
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
                                        }() },
                                    // タブ譜のテンポの区間ごとに直した BPM: [区間が始まる拍, BPM] の並び
                                    { "score_edits", [this]
                                        {
                                            juce::Array<juce::var> list;
                                            for (const auto& e : scoreTempoEdits)
                                                list.add (juce::Array<juce::var> { e.beat, e.bpm });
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
                                    { "lead_tab", mixLeadTab }, { "backing_tab", mixBackingTab },
                                    { "source_muted", muteSource }, { "guitar_muted", muteGuitar },
                                    { "lead_tab_muted", muteLeadTab }, { "backing_tab_muted", muteBackingTab } }) },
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
    s.scorePath = getOr<juce::String> (score["path"], {});
    s.scoreTrackIndex = getOr<int> (score["track_index"], 0);
    // 流れる速さ: 前の版は「1画面 ○ 小節」(pdf_bars_per_screen) で保存していたので、同じ速さの % に直して読む
    if (! score["pdf_speed_percent"].isVoid())
        s.pdfSpeedPercent = getOr<int> (score["pdf_speed_percent"], 100);
    else if (const auto bars = getOr<int> (score["pdf_bars_per_screen"], 0); bars > 0)
        s.pdfSpeedPercent = juce::roundToInt (100.0 * pdfBarsPerScreenAt100 / bars);
    s.pdfSpeedPercent = juce::jlimit (minPdfSpeedPercent, maxPdfSpeedPercent, s.pdfSpeedPercent);
    s.pdfRepeats = repeatsFromVar (score["pdf_repeats"]);
    s.pdfBackingRepeats = repeatsFromVar (score["pdf_backing_repeats"]);
    s.pdfBackingPath = getOr<juce::String> (score["pdf_backing_path"], {});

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
    if (const auto* edits = tempo["score_edits"].getArray())
        for (const auto& item : *edits)
            if (s.scoreTempoEdits.size() >= (size_t) maxListItems)
                break;
            else if (const auto* e = item.getArray(); e != nullptr && e->size() >= 2
                     && std::isfinite ((double) (*e)[0]) && std::isfinite ((double) (*e)[1]) && (double) (*e)[0] > 0.0)
                setScoreTempoEdit (s.scoreTempoEdits, { (double) (*e)[0], (double) (*e)[1] });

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
    s.mixLeadTab = getOr<double> (mixer["lead_tab"], 1.0);
    s.mixBackingTab = getOr<double> (mixer["backing_tab"], 1.0);
    s.muteSource = getOr<bool> (mixer["source_muted"], false);
    s.muteGuitar = getOr<bool> (mixer["guitar_muted"], false);
    s.muteLeadTab = getOr<bool> (mixer["lead_tab_muted"], true);        // 項目が無い (古い) ファイルも、はじめはミュート
    s.muteBackingTab = getOr<bool> (mixer["backing_tab_muted"], true);

    const auto& tone = value["tone"];
    s.tonePresetId = getOr<juce::String> (tone["preset_id"], "clean-01");
    s.namModelPath = getOr<juce::String> (tone["nam_model"], {});
    s.irPath = getOr<juce::String> (tone["ir"], {});
    s.inputGainDb = getOr<double> (tone["input_gain_db"], 0.0);
    s.noiseGateDb = getOr<double> (tone["noise_gate_db"], -90.0);

    // リード・バッキング (無い古いファイルは -1 = これから決める)
    const auto& parts = value["score"];
    s.leadTrack = getOr<int> (parts["lead_track"], -1);
    s.backingTrack = getOr<int> (parts["backing_track"], -1);
    s.backingActive = getOr<juce::String> (parts["active"], "lead") == "backing";
    s.leadPreset = juce::jlimit (0, numToneSlots, getOr<int> (parts["lead_preset"], 0));
    s.backingPreset = juce::jlimit (0, numToneSlots, getOr<int> (parts["backing_preset"], 0));
    s.leadName = getOr<juce::String> (parts["lead_name"], {}).substring (0, maxPartNameLength);
    s.backingName = getOr<juce::String> (parts["backing_name"], {}).substring (0, maxPartNameLength);

    s.toneChanges = toneChangesFromVar (value["tone_changes"]);
    s.backingToneChanges = toneChangesFromVar (value["backing_tone_changes"]);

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

bool Session::setScoreFiles (juce::Array<juce::File> files)
{
    files.removeIf ([] (const juce::File& f) { return f == juce::File(); });
    if (files.isEmpty())
        return false;

    scoreTempoEdits.clear();   // 区間ごとに直した BPM は、前のタブ譜の拍の位置なので使えない

    // ファイルを選ぶ画面は、選んだ順に返すとは限らないので、名前の順にする (01.pdf → リード、02.pdf → バッキング)
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileName().compareNatural (b.getFileName()) < 0; });

    const auto isPdf = [] (const juce::File& f) { return f.hasFileExtension ("pdf"); };
    scorePath = files[0].getFullPathName();
    pdfBackingPath = files.size() >= 2 && isPdf (files[0]) && isPdf (files[1]) ? files[1].getFullPathName() : juce::String();
    backingActive = false;
    pdfRepeats.clear();
    pdfBackingRepeats.clear();
    return pdfBackingPath.isNotEmpty();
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
