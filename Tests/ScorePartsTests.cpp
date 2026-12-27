#include "../Source/Library/FreePlayStore.h"
#include "../Source/Model/ScoreParts.h"
#include "../Source/Model/Session.h"

// リード・バッキングの決め方と、保存・読み込み
class ScorePartsTests final : public juce::UnitTest
{
public:
    ScorePartsTests() : juce::UnitTest ("ScoreParts", "Score") {}

    void runTest() override
    {
        using ScoreParts::Track;

        beginTest ("Two guitar tracks: lead and backing");
        {
            const std::vector<Track> tracks { { "Vocals", false }, { "Lead", true }, { "Bass", false }, { "Rhythm", true } };
            const auto a = ScoreParts::assign (tracks);
            expectEquals (a.lead, 1);
            expectEquals (a.backing, 3);
            expect (! a.needsChoice);
        }

        beginTest ("Three or more guitar tracks: the author chooses");
        {
            const std::vector<Track> tracks { { "G1", true }, { "G2", true }, { "G3", true } };
            const auto a = ScoreParts::assign (tracks);
            expectEquals (a.lead, 0);
            expectEquals (a.backing, 1);
            expect (a.needsChoice);
            expectEquals ((int) ScoreParts::guitarTracks (tracks).size(), 3);
        }

        beginTest ("One guitar track: lead only. No guitar: the first track");
        {
            const auto one = ScoreParts::assign ({ { "Drums", false }, { "Guitar", true } });
            expectEquals (one.lead, 1);
            expectEquals (one.backing, -1);

            const auto none = ScoreParts::assign ({ { "Piano", false } });
            expectEquals (none.lead, 0);
            expectEquals (none.backing, -1);

            const auto empty = ScoreParts::assign ({});
            expectEquals (empty.lead, -1);
        }

        beginTest ("Display name");
        {
            const std::vector<Track> tracks { { "", true }, { "Lead", true } };
            expectEquals (ScoreParts::displayName (tracks, 1), juce::String ("2. Lead"));
            expect (ScoreParts::displayName (tracks, 0).startsWith ("1. "));
            expect (ScoreParts::displayName (tracks, 5).isEmpty());
        }

        beginTest ("Tabs and tone slots are saved and loaded");
        {
            Session s;
            s.tab().path = "C:/a.gp";
            s.tab().track = 2;
            s.tab().preset = 1;
            const auto second = s.addTab();
            s.tabs[(size_t) second].path = "C:/a.gp";
            s.tabs[(size_t) second].track = 4;
            s.tabs[(size_t) second].preset = 3;
            s.tabs[(size_t) second].name = "Rhythm";
            s.activeTab = second;
            s.toneSlots[0].tonePresetId = "nam";
            s.toneSlots[0].namModelPath = "C:/amp.nam";
            s.toneSlots[0].inputGainDb = -3.5;
            s.toneSlots[2].tonePresetId = "tone3000";
            s.toneSlots[2].pluginPath = "C:/plug.vst3";
            s.toneSlots[2].pluginState = "AAAA";

            const auto loaded = Session::fromVar (juce::JSON::parse (juce::JSON::toString (s.toVar())));
            expectEquals ((int) loaded.tabs.size(), 2);
            expectEquals (loaded.tabs[0].track, 2);
            expectEquals (loaded.tabs[1].track, 4);
            expectEquals (loaded.activeTab, 1);
            expectEquals (loaded.tabs[0].preset, 1);
            expectEquals (loaded.tabs[1].preset, 3);
            expectEquals (loaded.tabs[1].name, juce::String ("Rhythm"));
            expectEquals (loaded.toneSlots[0].namModelPath, juce::String ("C:/amp.nam"));
            expectEquals (loaded.toneSlots[0].inputGainDb, -3.5);
            expect (loaded.toneSlots[1].isEmpty());
            expectEquals (loaded.toneSlots[2].pluginState, juce::String ("AAAA"));
        }

        beginTest ("Old files: lead and backing become tabs 1 and 2");
        {
            const auto none = Session::fromVar (juce::JSON::parse (R"({ "score": { "path": "a.gp", "track_index": 1 } })"));
            expectEquals ((int) none.tabs.size(), 1);   // まだ決めていない: タブ 1 つ (トラックはこれから決める)
            expectEquals (none.tabs[0].track, -1);
            expectEquals (none.scorePath(), juce::String ("a.gp"));
            expect (none.toneSlots[0].isEmpty());

            const auto both = Session::fromVar (juce::JSON::parse (
                R"({ "score": { "path": "a.gp", "lead_track": 1, "backing_track": 3, "active": "backing",
                                "lead_preset": 2, "lead_name": "Solo" } })"));
            expectEquals ((int) both.tabs.size(), 2);
            expectEquals (both.tabs[0].track, 1);
            expectEquals (both.tabs[1].track, 3);
            expectEquals (both.tabs[1].path, juce::String ("a.gp"));
            expectEquals (both.tabs[0].preset, 2);
            expectEquals (both.tabs[0].name, juce::String ("Solo"));
            expectEquals (both.activeTab, 1);

            const auto backingOnly = Session::fromVar (juce::JSON::parse (
                R"({ "score": { "path": "a.gp", "lead_track": -1, "backing_track": 0 } })"));
            expectEquals ((int) backingOnly.tabs.size(), 1);
            expectEquals (backingOnly.tabs[0].track, 0);
        }

        beginTest ("Tabs: add, move, remove");
        {
            Session s;
            s.tab().name = "A";
            s.tabs[(size_t) s.addTab()].name = "B";
            s.tabs[(size_t) s.addTab()].name = "C";
            s.activeTab = 1;   // B
            s.moveTab (0, 2);  // B, C, A
            expectEquals (s.tabs[0].name, juce::String ("B"));
            expectEquals (s.tab().name, juce::String ("B"));   // 今のタブは同じタブのまま
            s.removeTab (0);   // C, A
            expectEquals ((int) s.tabs.size(), 2);
            expectEquals (s.activeTab, 0);
            s.removeTab (1);
            s.removeTab (0);   // 最後の 1 つは空のタブになる
            expectEquals ((int) s.tabs.size(), 1);
            expect (! s.tab().hasFile() && s.tab().name.isEmpty());
        }

        beginTest ("Mixer mutes are saved and loaded (tab sound starts muted)");
        {
            Session s;
            s.mixSource = 0.7;
            s.muteSource = true;
            s.tab().midiMuted = false;
            s.tabs[(size_t) s.addTab()].midiMuted = true;

            const auto loaded = Session::fromVar (juce::JSON::parse (juce::JSON::toString (s.toVar())));
            expectEquals (loaded.mixSource, 0.7);
            expect (loaded.muteSource);
            expect (! loaded.muteGuitar);
            expect (! loaded.tabs[0].midiMuted);
            expect (loaded.tabs[1].midiMuted);

            const auto old = Session::fromVar (juce::JSON::parse (R"({ "mixer": { "source": 0.5 } })"));
            expect (! old.muteSource && ! old.muteGuitar);
            expect (old.tabs[0].midiMuted);   // タブ譜の音は、はじめはミュート

            expect (Session().tab().midiMuted);   // 新しいセッションも
        }

        beginTest ("Metronome mute is saved; free play settings round-trip through FreePlayStore");
        {
            Session s;
            s.muteMetronome = true;
            const auto loaded = Session::fromVar (juce::JSON::parse (juce::JSON::toString (s.toVar())));
            expect (loaded.muteMetronome);
            expect (! Session::fromVar (juce::JSON::parse (R"({ "mixer": { "source": 0.5 } })")).muteMetronome);

            // フリー演奏: 無ければ新しい設定 (BPM 120)、保存したものはそのまま読める
            const juce::TemporaryFile file (".json");
            FreePlayStore::fileOverride() = file.getFile();
            expectEquals (FreePlayStore::load().bpm, 120.0);
            Session free = FreePlayStore::load();
            free.bpm = 96.0;
            free.mixMetronome = 0.4;
            expect (FreePlayStore::save (free));
            const auto back = FreePlayStore::load();
            expectEquals (back.bpm, 96.0);
            expectEquals (back.mixMetronome, 0.4);
            FreePlayStore::fileOverride() = juce::File();
        }
    }
};

static ScorePartsTests scorePartsTests;
