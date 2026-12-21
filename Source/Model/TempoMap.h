#pragma once

#include <vector>
#include <algorithm>
#include <cmath>

// テンポの変化 (作者の指示: .gp に書かれた、曲の途中のテンポの変化に合わせる)。
//
// 拍 (4分音符の数) と、曲の頭からの時間 (秒) を行き来する。テンポが一定なら「秒 = 拍 × 60 ÷ BPM」と同じ。
// 変化は「この拍から、このテンポ」の並び (タブ譜のページが、繰り返しを展開した演奏の順で数えて送ってくる)。
// 練習画面の BPM のつまみは「曲の最初のテンポ」として扱い、途中のテンポも同じ割合で変える
// (例: 最初 120・途中 150 のタブ譜で、つまみを 60 にすると、途中は 75)
struct TempoMap
{
    struct Change
    {
        double beat;   // この拍から
        double bpm;    // タブ譜に書かれたテンポ
    };

    std::vector<Change> changes;   // 拍の順。空なら、テンポは一定 (つまみの BPM)

    bool isConstant() const noexcept { return changes.size() < 2; }
    double firstBpm() const noexcept { return changes.empty() ? 0.0 : changes.front().bpm; }

    // 時刻 (秒) で決めた BPM の変化 (再生バーの BPM の変化。作者の指示 2026-12-20) から作る。
    // 拍は originSeconds (メトロノームの起点) から数える。最初のテンポは startBpm (BPM のつまみ)。
    // changes は「この時刻から、この BPM」の並び (時刻の順)。起点より前の変化は、拍 0 のすぐ後ろに置く
    // (最初のテンポ = つまみ のまま、すぐに変わる。secondsAt・beatsAt は、つまみと最初のテンポの割合で全体を変えるため)
    static TempoMap fromTimedChanges (double startBpm, double originSeconds, const std::vector<std::pair<double, double>>& changes)
    {
        TempoMap map;
        map.changes.push_back ({ 0.0, startBpm });
        double beat = 0.0, at = originSeconds, bpm = startBpm;
        for (const auto& [seconds, newBpm] : changes)
        {
            if (seconds > at)
            {
                beat += (seconds - at) * bpm / 60.0;
                at = seconds;
            }
            map.changes.push_back ({ std::max (beat, 1.0e-6), newBpm });
            bpm = newBpm;
        }
        map.normalise();
        return map;
    }

    // 拍の順に並べ、同じテンポが続くところはまとめる。最初の変化は拍 0 にする
    // タブ譜のテンポの変化 (拍で決まる) に、再生バーの BPM の変化 (時刻で決まる。作者の指示 2026-12-21) を足す。
    //   score: タブ譜の TempoMap (タブ譜に書かれた BPM。一定なら空)、knobBpm: BPM のつまみ (曲の最初のテンポ)、
    //   originSeconds: 拍 0 の時刻、changes: [時刻 (秒), BPM]。
    // タブ譜の変化は、その拍に来たとき (つまみの割合を掛けた BPM)、再生バーの変化は、その時刻に来たとき (書いた BPM そのもの) に変わる。
    // どちらも「次の変化まで」続く。返す TempoMap は、最初のテンポ = つまみの BPM で作るので、つまみの BPM で読めばそのままの値になる
    static TempoMap mergeTimedChanges (const TempoMap& score, double knobBpm, double originSeconds,
                                       std::vector<std::pair<double, double>> changes)
    {
        if (! (knobBpm > 0.0))
            return {};

        std::stable_sort (changes.begin(), changes.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
        const auto scale = score.isConstant() ? 1.0 : knobBpm / score.firstBpm();

        TempoMap map;
        map.changes.push_back ({ 0.0, knobBpm });
        double beat = 0.0, at = originSeconds, bpm = knobBpm;
        size_t nextScore = 1, nextTimed = 0;   // タブ譜の 0 番目は曲の最初 (= つまみ)

        while (nextTimed < changes.size() || (! score.isConstant() && nextScore < score.changes.size()))
        {
            const bool hasScore = ! score.isConstant() && nextScore < score.changes.size();
            const auto scoreTime = hasScore ? at + (score.changes[nextScore].beat - beat) * 60.0 / bpm : 0.0;
            const bool takeScore = hasScore && (nextTimed >= changes.size() || scoreTime <= changes[nextTimed].first);

            if (takeScore)
            {
                beat = score.changes[nextScore].beat;
                at = scoreTime;
                bpm = score.changes[nextScore].bpm * scale;
                ++nextScore;
            }
            else
            {
                const auto [seconds, newBpm] = changes[nextTimed++];
                if (! (newBpm > 0.0))
                    continue;
                if (seconds > at)
                {
                    beat += (seconds - at) * bpm / 60.0;
                    at = seconds;
                }
                bpm = newBpm;
            }
            map.changes.push_back ({ std::max (beat, 1.0e-6), bpm });
        }

        map.normalise();
        return map;
    }

    void normalise()
    {
        std::stable_sort (changes.begin(), changes.end(), [] (const Change& a, const Change& b) { return a.beat < b.beat; });
        std::vector<Change> merged;
        for (const auto& c : changes)
        {
            if (! (c.bpm > 0.0))
                continue;
            if (! merged.empty() && std::abs (merged.back().beat - c.beat) < 1.0e-9)
                merged.back().bpm = c.bpm;          // 同じ拍: 後のもの
            else if (merged.empty() || std::abs (merged.back().bpm - c.bpm) > 1.0e-9)
                merged.push_back (c);
        }
        if (! merged.empty())
            merged.front().beat = 0.0;
        changes = std::move (merged);
    }

    // bpm: つまみの BPM (曲の最初のテンポ)。拍 → 秒 (曲の頭から。マイナスの拍は最初のテンポで)
    double secondsAt (double beats, double bpm) const
    {
        if (! (bpm > 0.0))
            return 0.0;
        if (isConstant() || beats <= 0.0)
            return beats * 60.0 / bpm;

        const auto scale = bpm / firstBpm();
        double seconds = 0.0;
        for (size_t i = 0; i < changes.size(); ++i)
        {
            const auto start = changes[i].beat;
            const auto end = i + 1 < changes.size() ? changes[i + 1].beat : beats;
            const auto upTo = std::min (beats, end);
            if (upTo > start)
                seconds += (upTo - start) * 60.0 / (changes[i].bpm * scale);
            if (beats <= end)
                break;
        }
        return seconds;
    }

    // 秒 → 拍 (secondsAt の逆)
    double beatsAt (double seconds, double bpm) const
    {
        if (! (bpm > 0.0))
            return 0.0;
        if (isConstant() || seconds <= 0.0)
            return seconds * bpm / 60.0;

        const auto scale = bpm / firstBpm();
        double elapsed = 0.0;
        for (size_t i = 0; i < changes.size(); ++i)
        {
            const auto rate = changes[i].bpm * scale / 60.0;   // 1秒の拍の数
            const bool last = i + 1 == changes.size();
            const auto segmentSeconds = last ? 0.0 : (changes[i + 1].beat - changes[i].beat) / rate;
            if (last || seconds < elapsed + segmentSeconds)
                return changes[i].beat + (seconds - elapsed) * rate;
            elapsed += segmentSeconds;
        }
        return 0.0;
    }

    // その拍のテンポ (つまみの BPM の割合を掛けたもの)
    double bpmAt (double beats, double bpm) const
    {
        if (isConstant() || ! (bpm > 0.0))
            return bpm;
        double tempo = changes.front().bpm;
        for (const auto& c : changes)
            if (c.beat <= beats)
                tempo = c.bpm;
        return tempo * bpm / firstBpm();
    }
};
