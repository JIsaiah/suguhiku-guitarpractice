#include <juce_core/juce_core.h>
#include "../Source/Model/TempoMap.h"
#include "../Source/Model/Session.h"

// テンポの変化: 拍 ⇄ 秒
class TempoMapTests final : public juce::UnitTest
{
public:
    TempoMapTests() : juce::UnitTest ("TempoMap", "Model") {}

    void runTest() override
    {
        beginTest ("No changes: constant tempo (seconds = beats x 60 / BPM)");
        {
            TempoMap map;
            expectWithinAbsoluteError (map.secondsAt (8.0, 120.0), 4.0, 1.0e-9);
            expectWithinAbsoluteError (map.beatsAt (4.0, 120.0), 8.0, 1.0e-9);
            expectWithinAbsoluteError (map.secondsAt (-2.0, 120.0), -1.0, 1.0e-9);
        }

        beginTest ("Tempo change in the middle");
        {
            TempoMap map;
            map.changes = { { 0.0, 120.0 }, { 8.0, 60.0 } };   // 8拍まで 120、そのあと 60
            map.normalise();
            expectWithinAbsoluteError (map.secondsAt (8.0, 120.0), 4.0, 1.0e-9);
            expectWithinAbsoluteError (map.secondsAt (12.0, 120.0), 8.0, 1.0e-9);   // 4拍 × 1秒
            expectWithinAbsoluteError (map.beatsAt (8.0, 120.0), 12.0, 1.0e-9);
            expectWithinAbsoluteError (map.beatsAt (2.0, 120.0), 4.0, 1.0e-9);
            expectWithinAbsoluteError (map.bpmAt (10.0, 120.0), 60.0, 1.0e-9);

            // つまみを半分 (60) にすると、途中も半分 (30)
            expectWithinAbsoluteError (map.secondsAt (12.0, 60.0), 16.0, 1.0e-9);
            expectWithinAbsoluteError (map.bpmAt (10.0, 60.0), 30.0, 1.0e-9);

            // 行って戻る
            for (double b = 0.0; b < 30.0; b += 1.7)
                expectWithinAbsoluteError (map.beatsAt (map.secondsAt (b, 97.0), 97.0), b, 1.0e-9);
        }

        beginTest ("normalise: sorted, merged, starts at beat 0");
        {
            TempoMap map;
            map.changes = { { 4.0, 140.0 }, { 2.0, 100.0 }, { 6.0, 140.0 }, { 4.0, 150.0 } };
            map.normalise();
            expectEquals ((int) map.changes.size(), 3);
            expectEquals (map.changes[0].beat, 0.0);      // 最初は拍 0
            expectEquals (map.changes[0].bpm, 100.0);
            expectEquals (map.changes[1].bpm, 150.0);     // 同じ拍 (4) は後のもの
            expectEquals (map.changes[2].bpm, 140.0);

            TempoMap same;
            same.changes = { { 0.0, 120.0 }, { 8.0, 120.0 } };   // 同じテンポが続く → 1つにまとめる (一定)
            same.normalise();
            expect (same.isConstant());
        }

        beginTest ("fromTimedChanges: BPM changes placed on the playback bar (seconds)");
        {
            // 起点 2 秒、最初 120。10 秒から 60、20 秒から 180
            const auto map = TempoMap::fromTimedChanges (120.0, 2.0, { { 10.0, 60.0 }, { 20.0, 180.0 } });
            // 起点から 8 秒 (= 10 秒の位置) は 120 で 16 拍
            expectWithinAbsoluteError (map.beatsAt (8.0, 120.0), 16.0, 1.0e-9);
            // そこから 10 秒は 60 で 10 拍 → 26 拍。さらに 2 秒は 180 で 6 拍 → 32 拍
            expectWithinAbsoluteError (map.beatsAt (18.0, 120.0), 26.0, 1.0e-9);
            expectWithinAbsoluteError (map.beatsAt (20.0, 120.0), 32.0, 1.0e-9);
            expectWithinAbsoluteError (map.secondsAt (32.0, 120.0), 20.0, 1.0e-9);

            // 起点より前の変化: すぐにその BPM になる (最初のテンポはつまみのまま)
            const auto early = TempoMap::fromTimedChanges (120.0, 5.0, { { 1.0, 90.0 } });
            expectWithinAbsoluteError (early.firstBpm(), 120.0, 1.0e-9);
            expectWithinAbsoluteError (early.beatsAt (2.0, 120.0), 3.0, 1.0e-3);   // 90 で 2 秒 = 3 拍

            // 変化が無ければ一定
            expect (TempoMap::fromTimedChanges (100.0, 0.0, {}).isConstant());
        }

        beginTest ("mergeTimedChanges: tab tempo changes (beats) plus playback-bar BPM changes (seconds)");
        {
            // タブ譜: 120 で始まり、8 拍目から 60。つまみは 120 (割合 1)、起点 0
            TempoMap score;
            score.changes = { { 0.0, 120.0 }, { 8.0, 60.0 } };

            // 再生バーの変化なし: タブ譜と同じ
            const auto same = TempoMap::mergeTimedChanges (score, 120.0, 0.0, {});
            expectWithinAbsoluteError (same.secondsAt (8.0, 120.0), 4.0, 1.0e-9);
            expectWithinAbsoluteError (same.secondsAt (10.0, 120.0), 6.0, 1.0e-9);

            // 2 秒 (4 拍目) から 240: 8 拍目には 2 + 4/4 = 3 秒で着き、そこからはタブ譜の 60
            const auto merged = TempoMap::mergeTimedChanges (score, 120.0, 0.0, { { 2.0, 240.0 } });
            expectWithinAbsoluteError (merged.secondsAt (4.0, 120.0), 2.0, 1.0e-9);
            expectWithinAbsoluteError (merged.secondsAt (8.0, 120.0), 3.0, 1.0e-9);
            expectWithinAbsoluteError (merged.secondsAt (9.0, 120.0), 4.0, 1.0e-9);
            expectWithinAbsoluteError (merged.bpmAt (5.0, 120.0), 240.0, 1.0e-9);
            expectWithinAbsoluteError (merged.bpmAt (8.5, 120.0), 60.0, 1.0e-9);

            // タブ譜の変化のあとに再生バーの変化: 5 秒 (8 拍目の 1 秒あと = 9 拍目) から 90
            const auto after = TempoMap::mergeTimedChanges (score, 120.0, 0.0, { { 5.0, 90.0 } });
            expectWithinAbsoluteError (after.beatsAt (5.0, 120.0), 9.0, 1.0e-9);
            expectWithinAbsoluteError (after.beatsAt (7.0, 120.0), 12.0, 1.0e-9);   // 90 で 2 秒 = 3 拍

            // つまみを 60 にすると (半分の速さ)、タブ譜の変化も半分 (60 → 30)。再生バーの変化は書いた BPM のまま
            const auto slow = TempoMap::mergeTimedChanges (score, 60.0, 0.0, { { 12.0, 100.0 } });
            expectWithinAbsoluteError (slow.secondsAt (8.0, 60.0), 8.0, 1.0e-9);     // 60 で 8 拍
            expectWithinAbsoluteError (slow.bpmAt (9.0, 60.0), 30.0, 1.0e-9);
            expectWithinAbsoluteError (slow.secondsAt (10.0, 60.0), 12.0, 1.0e-9);   // 30 で 2 拍 = 4 秒
            expectWithinAbsoluteError (slow.bpmAt (10.5, 60.0), 100.0, 1.0e-9);

            // タブ譜が一定なら fromTimedChanges と同じ
            const auto flat = TempoMap::mergeTimedChanges ({}, 120.0, 2.0, { { 10.0, 60.0 } });
            expectWithinAbsoluteError (flat.beatsAt (18.0, 120.0), 26.0, 1.0e-9);
        }

        beginTest ("Session: BPM changes are sorted, replaced, clamped and saved");
        {
            Session s;
            s.bpm = 100.0;
            Session::addBpmChange (s.bpmChanges, { 30000, 150.0 });
            Session::addBpmChange (s.bpmChanges, { 10000, 80.0 });
            Session::addBpmChange (s.bpmChanges, { 30100, 1000.0 });   // 0.2 秒以内: 置き換え。300 まで
            expectEquals ((int) s.bpmChanges.size(), 2);
            expectEquals (s.bpmChanges[1].bpm, Session::maxBpm);
            expectEquals (s.bpmAt (5000), 100.0);
            expectEquals (s.bpmAt (15000), 80.0);

            const auto loaded = Session::fromVar (s.toVar());
            expectEquals ((int) loaded.bpmChanges.size(), 2);
            expectEquals (loaded.bpmChanges[0].ms, 10000);
            expectEquals (loaded.bpmChanges[0].bpm, 80.0);
        }

        beginTest ("Session: BPM edited per tab tempo section (score_edits)");
        {
            Session s;
            Session::setScoreTempoEdit (s.tab().tempoEdits, { 230.0, 128.0 });
            Session::setScoreTempoEdit (s.tab().tempoEdits, { 214.0, 999.0 });   // 300 まで
            Session::setScoreTempoEdit (s.tab().tempoEdits, { 230.0004, 126.0 }); // 同じ拍: 置き換え
            expectEquals ((int) s.tab().tempoEdits.size(), 2);
            expectEquals (s.tab().tempoEdits[0].beat, 214.0);
            expectEquals (s.tab().tempoEdits[0].bpm, Session::maxBpm);
            expectEquals (s.tab().tempoEdits[1].bpm, 126.0);

            const auto loaded = Session::fromVar (s.toVar());
            expectEquals ((int) loaded.tab().tempoEdits.size(), 2);
            expectEquals (loaded.tab().tempoEdits[1].beat, 230.0004);
            expectEquals (loaded.tab().tempoEdits[1].bpm, 126.0);

            // 別のタブ譜を入れると消える (拍の位置が合わないため)
            auto changed = loaded;
            changed.setScoreFiles ({ juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("other.gp") });
            expect (changed.tab().tempoEdits.empty());
        }
    }
};

static TempoMapTests tempoMapTests;
