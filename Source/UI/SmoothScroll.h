#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../TimingLog.h"

// ホイールで一覧が飛ばずに流れるようにする (Viewport・ListBox の中の Viewport に付ける)。
// JUCE はホイールで一覧を先に飛ばしてから、付けたマウスの見張り役 (this) に知らせる。そこで飛んだ先を目標にして、
// 位置を元に戻し、画面の書き換えの合図 (VBlank) ごとに経過時間で目標へ近づける (60 Hz でも 165 Hz でも同じ速さ)。
// 戻す位置は、合図ごとに覚えておく (キーボード・スクロールバーで動いたときも、その位置から始められる)
class SmoothScroll final : private juce::MouseListener
{
public:
    explicit SmoothScroll (juce::Viewport& v) : viewport (v)
    {
        viewport.addMouseListener (this, true);
        lastSet = viewport.getViewPositionY();
        shown = target = lastSet;
        vblank = std::make_unique<juce::VBlankAttachment> (&viewport, [this] (double timestampSec) { step (timestampSec * 1000.0); });
    }

    ~SmoothScroll() override { viewport.removeMouseListener (this); }

private:
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override
    {
        const auto now = viewport.getViewPositionY();
        const auto shownY = juce::roundToInt (shown);
        if (now == shownY)
            return;   // 端で動かなかった・Ctrl などで JUCE が使わなかった

        const auto base = animating ? target : shown;
        target = juce::jlimit (0.0, (double) maxY(), base + (now - shownY));
        setY (shownY);
        if (! animating)
            lastFrameMs = juce::Time::getMillisecondCounterHiRes();
        animating = true;
    }

    void step (double frameMs)
    {
        const auto current = viewport.getViewPositionY();
        if (current != lastSet)
        {
            // キーボード・スクロールバー・一覧の読み直しで動いた: そこに合わせ、流れは止める
            animating = false;
            shown = target = current;
            lastSet = current;
        }

        if (! animating)
        {
            lastFrameMs = frameMs;
            return;
        }

        // 目標との差を、時定数 tau で縮める (ホイールを続けて回すと目標が先へ伸び、止めると約 0.25 秒で止まる)
        constexpr double tau = 60.0;
        const auto dt = juce::jlimit (0.0, 100.0, frameMs - lastFrameMs);
        lastFrameMs = frameMs;
        shown += (target - shown) * (1.0 - std::exp (-dt / tau));

       #if JUCE_DEBUG
        // 開発用: 流れ1回ごとのコマ数と間隔を timing.log へ (ガタつきを数字で見るため。Debug は Release より描くのが遅い)
        stats.frames++;
        stats.intervalSum += dt;
        stats.intervalMax = juce::jmax (stats.intervalMax, dt);
       #endif

        if (std::abs (target - shown) < 0.5)
        {
            shown = target;
            animating = false;
           #if JUCE_DEBUG
            if (stats.frames > 1)
                TimingLog::note ("スクロール: コマ数 " + juce::String (stats.frames)
                                 + " / 間隔の平均 " + juce::String (stats.intervalSum / stats.frames, 1) + " ms"
                                 + " / 間隔の最大 " + juce::String (stats.intervalMax, 1) + " ms");
            stats = {};
           #endif
        }
        setY (juce::roundToInt (shown));
    }

   #if JUCE_DEBUG
    struct { int frames = 0; double intervalSum = 0.0, intervalMax = 0.0; } stats;
   #endif

    int maxY() const
    {
        const auto* content = viewport.getViewedComponent();
        return content != nullptr ? juce::jmax (0, content->getHeight() - viewport.getViewHeight()) : 0;
    }

    void setY (int y)
    {
        lastSet = y;
        viewport.setViewPosition (viewport.getViewPositionX(), y);
        lastSet = viewport.getViewPositionY();   // 一覧の範囲で切られることがある
    }

    juce::Viewport& viewport;
    std::unique_ptr<juce::VBlankAttachment> vblank;
    double shown = 0.0, target = 0.0, lastFrameMs = 0.0;
    int lastSet = 0;
    bool animating = false;
};
