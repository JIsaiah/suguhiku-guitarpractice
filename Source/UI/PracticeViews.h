#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../Text.h"
#include "../Theme/DeathMetalLookAndFeel.h"
#include "Icons.h"

// 未実装の領域を示す枠 (タブ譜、動画など)
class PlaceholderView final : public juce::Component
{
public:
    void setText (const juce::String& newText)
    {
        text = newText;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (findColour (ThemeColourIds::panel));
        g.fillRoundedRectangle (bounds, 6.0f);
        g.setColour (findColour (ThemeColourIds::cardBorder));
        g.drawRoundedRectangle (bounds, 6.0f, 1.0f);
        g.setColour (findColour (ThemeColourIds::textMuted));
        g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::body)));
        g.drawFittedText (text, getLocalBounds().reduced (12), juce::Justification::centred, 6);
    }

private:
    juce::String text;
};

// タブ譜の枠。タブ譜があるときは、この上に ScoreViewer (WebView) を重ねる。
// タブ譜がないときは、再生位置を小節・拍で大きく表示し、選び方を案内する
class ScoreView final : public juce::Component
{
public:
    void setBarAndBeat (int newBar, int newBeat)
    {
        if (newBar != bar || newBeat != beat)
        {
            bar = newBar;
            beat = newBeat;
            repaint();
        }
    }

    // ローカル音源をタブ譜と入れ替えたとき (作者の指示): 映像が無いので、動画の代わりに、
    // 今の時刻と音源の名前を大きく出す。この枠をクリックすると再生・停止 (onClicked)
    void setAudioMode (bool on, const juce::String& fileName)
    {
        if (on != audioMode || fileName != audioName)
        {
            audioMode = on;
            audioName = fileName;
            setMouseCursor (on ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void setTimeText (const juce::String& text)
    {
        if (text != timeText)
        {
            timeText = text;
            if (audioMode)
                repaint();
        }
    }

    std::function<void()> onClicked;

    void mouseUp (const juce::MouseEvent& e) override
    {
        // 左のボタンだけで、動かさずに押して離したとき (ラジアルメニューの操作や、右クリックは数えない)
        if (onClicked != nullptr && e.mods.isLeftButtonDown() && ! e.mods.isRightButtonDown() && ! e.mods.isMiddleButtonDown()
            && ! e.mouseWasDraggedSinceMouseDown())
            onClicked();
    }

    // 音源もタブ譜も無いとき: 小節・拍の代わりに、選ぶボタン (練習画面が上に置く) のための案内だけを描く
    void setEmptySession (bool empty)
    {
        if (empty != emptySession)
        {
            emptySession = empty;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        auto bounds = getLocalBounds();
        g.setColour (findColour (ThemeColourIds::panel));
        g.fillRoundedRectangle (bounds.toFloat(), (float) DesignTokens::Radius::md);
        g.setColour (findColour (ThemeColourIds::cardBorder));
        g.drawRoundedRectangle (bounds.toFloat().reduced (0.5f), (float) DesignTokens::Radius::md, 1.0f);

        if (audioMode)
        {
            g.setColour (findColour (juce::Label::textColourId));
            g.setFont (AppLookAndFeel::scaled (AppLookAndFeel::numericFont (DesignTokens::FontSize::display, juce::Font::bold)));
            g.drawText (timeText, bounds.withSizeKeepingCentre (bounds.getWidth(), 88), juce::Justification::centred);

            g.setColour (findColour (ThemeColourIds::textMuted));
            g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::body)));
            g.drawText ("ローカル音源: "_jp + audioName, bounds.withSizeKeepingCentre (bounds.getWidth() - 24, 32).translated (0, -70),
                        juce::Justification::centred, true);
            g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label)));
            g.drawText ("クリックで再生・停止"_jp, bounds.withSizeKeepingCentre (bounds.getWidth(), 32).translated (0, 70),
                        juce::Justification::centred);
            return;
        }

        if (emptySession)
        {
            g.setColour (findColour (juce::Label::textColourId));
            g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::title, juce::Font::bold)));
            g.drawText ("タブ譜か音源を選んでください"_jp, bounds.withSizeKeepingCentre (bounds.getWidth(), 40).translated (0, -60),
                        juce::Justification::centred);
            g.setColour (findColour (ThemeColourIds::textMuted));
            g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label)));
            g.drawText ("どちらか一方だけでも練習できます。あとから両方そろえることもできます"_jp,
                        bounds.withSizeKeepingCentre (bounds.getWidth(), 24).translated (0, -26), juce::Justification::centred);
            return;
        }

        if (noScore)
        {
            // タブ譜が無いとき: 真ん中の「＋ タブ譜を選択」(練習画面が置く) の下に、選べる種類だけ出す
            g.setColour (findColour (ThemeColourIds::textMuted));
            g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label)));
            g.drawText ("Guitar Pro、PDF、MusicXML"_jp, bounds.withSizeKeepingCentre (bounds.getWidth(), 24).translated (0, 40),
                        juce::Justification::centred);
            return;
        }

        g.setColour (findColour (juce::Label::textColourId));
        g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::display, juce::Font::bold)));
        g.drawText ("小節 "_jp + juce::String (bar) + "   拍 "_jp + juce::String (beat),
                    bounds.withSizeKeepingCentre (bounds.getWidth(), 88), juce::Justification::centred);
    }

    // タブ譜が無いとき (音源はある): 真ん中に「＋ タブ譜を選択」を置くので、小節・拍は描かない (作者の指示 2026-12-16)
    void setNoScore (bool none)
    {
        if (none != noScore)
        {
            noScore = none;
            repaint();
        }
    }

private:
    int bar = 0, beat = 0;
    bool emptySession = false;
    bool noScore = false;
    bool audioMode = false;
    juce::String audioName, timeText { "00:00.0 / 00:00.0" };   // 再生位置が届くまでの表示
};

// 再生位置のバー。A-B ループの範囲と、経過時間 / 長さも表示する
// - クリックでその位置へ移動する。ドラッグ中は表示だけを動かし、離したときに1回だけ移動する
//   (ドラッグ中に何度も移動させると、YouTube では位置の報告が追いつかず、つまみが前後に飛ぶため)
// - 現在位置は「針」で示す。マウスを乗せるとバーと針が太く長くなり (操作できることを伝える)、針の近くではさらに太くなる
//
// 細かい調整 (拡大モード): バーをダブルクリックして、2回目を押したままにする (0.35 秒) と、
// 針のまわり (前後 2 秒) を拡大する。そのまま左右に動かすと、ミリ秒単位で位置を決められ、離すとそこへ移動する。
// メトロノームの開始位置などを、正確に決めるため (作者の指示)。
// 針をバーの端に 0.5 秒以上くっつけておくと、拡大した範囲が少しずつその向きへずれる (範囲の外も調整できる。作者の指示)
class TimelineView final : public juce::Component,
                           private juce::Timer
{
public:
    std::function<void (double seconds)> onSeek;

    TimelineView() { setMouseCursor (juce::MouseCursor::PointingHandCursor); }

    // 目印 (メトロノームの開始位置)。マイナスなら出さない
    void setMarker (double seconds)
    {
        if (! juce::approximatelyEqual (seconds, markerSeconds))
        {
            markerSeconds = seconds;
            repaint();
        }
    }

    // 音色の自動切り替えの印 (作者の指示): 位置 (秒) と、切り替えるプリセットの番号。再生バーの上に「↓1」のように出す
    struct ToneMark { double seconds; int preset; };
    void setToneMarks (std::vector<ToneMark> marks)
    {
        toneMarks = std::move (marks);
        repaint();
    }
    // 右クリック (練習画面がメニューを出す)。押した場所の時刻も渡す (印の近くなら、その印を消せるように)
    std::function<void (double seconds)> onRightClick;
    // x の近く (8px) にある音色の印の番号 (toneMarks の中)。無ければ -1
    int toneMarkNear (double seconds) const
    {
        for (int i = 0; i < (int) toneMarks.size(); ++i)
            if (std::abs (xFor (toneMarks[(size_t) i].seconds) - xFor (seconds)) <= 8.0f)
                return i;
        return -1;
    }

    // BPM の変化の印 (作者の指示 2026-12-20): 位置 (秒) と BPM。バーの下に「♩140」のように出す
    struct BpmMark { double seconds; double bpm; };
    void setBpmMarks (std::vector<BpmMark> marks)
    {
        bpmMarks = std::move (marks);
        repaint();
    }
    // x の近く (8px) にある BPM の印の番号 (bpmMarks の中)。無ければ -1
    int bpmMarkNear (double seconds) const
    {
        for (int i = 0; i < (int) bpmMarks.size(); ++i)
            if (std::abs (xFor (bpmMarks[(size_t) i].seconds) - xFor (seconds)) <= 8.0f)
                return i;
        return -1;
    }

    // 音源の開始・終了位置 (作者の指示)。マイナスなら、その側は指定なし
    void setRange (double startSeconds, double endSeconds)
    {
        if (! juce::approximatelyEqual (startSeconds, rangeStart) || ! juce::approximatelyEqual (endSeconds, rangeEnd))
        {
            rangeStart = startSeconds;
            rangeEnd = endSeconds;
            repaint();
        }
    }

    static constexpr double zoomSpanSeconds = 4.0;   // 拡大したときに見せる範囲 (針の前後 2 秒)
    static constexpr double holdMs = 350.0;          // ダブルクリックの2回目を、これだけ押し続けると拡大
    static constexpr double edgeHoldMs = 500.0;      // 拡大中、針をバーの端にこれだけ置くと、範囲をずらし始める
    static constexpr double edgeScrollPerSecond = 1.0;   // ずらす速さ (曲の秒 / 1 秒)。少しずつ (前後 4 秒の範囲の 1/4)

    void setState (double positionSeconds, double lengthSeconds, double loopStart, double loopEnd, bool loopOn)
    {
        // 毎フレーム (144 Hz なら 1秒に144回) 呼ばれるので、何も変わっていなければ描き直さない (止めている間など)
        if (juce::exactlyEqual (positionSeconds, position) && juce::exactlyEqual (lengthSeconds, length)
            && juce::exactlyEqual (loopStart, loopStartSeconds) && juce::exactlyEqual (loopEnd, loopEndSeconds)
            && loopOn == loopEnabled)
            return;

        position = positionSeconds;
        length = lengthSeconds;
        loopStartSeconds = loopStart;
        loopEndSeconds = loopEnd;
        loopEnabled = loopOn;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        if (zoomed)
        {
            paintZoomed (g);
            return;
        }

        const auto shown = dragging ? dragSeconds : position;

        // 右端に「経過 / 長さ」
        g.setColour (findColour (juce::Label::textColourId));
        g.setFont (AppLookAndFeel::scaled (AppLookAndFeel::numericFont (DesignTokens::FontSize::heading, juce::Font::bold)));
        g.drawText (formatTime (shown) + " / " + formatTime (length), getTimeArea(), juce::Justification::centredRight);

        const bool active = hovering || dragging;
        const auto thickness = active ? 8.0f : 4.0f;
        const auto area = getBarArea().toFloat();
        const auto bar = area.withSizeKeepingCentre (area.getWidth(), thickness);

        g.setColour (findColour (ThemeColourIds::border));
        g.fillRoundedRectangle (bar, thickness * 0.5f);

        if (length <= 0.0)
            return;

        if (loopEndSeconds > loopStartSeconds)
        {
            g.setColour (loopEnabled ? findColour (ThemeColourIds::accent).withAlpha (0.35f)
                                     : findColour (ThemeColourIds::textMuted).withAlpha (0.3f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xFor (loopStartSeconds), bar.getY() - 6.0f,
                                                                    xFor (loopEndSeconds), bar.getBottom() + 6.0f));
        }

        g.setColour (findColour (ThemeColourIds::timelineProgress));
        g.fillRoundedRectangle (bar.withRight (xFor (shown)), thickness * 0.5f);

        // 音源の開始・終了位置: 外側を薄くし、位置に「[」「]」の形の印を出す
        if (rangeStart >= 0.0 || rangeEnd >= 0.0)
        {
            const auto dim = findColour (ThemeColourIds::panel).withAlpha (0.6f);
            const auto mark = findColour (juce::Label::textColourId);
            const auto top = bar.getY() - 7.0f, bottom = bar.getBottom() + 7.0f;
            if (rangeStart >= 0.0)
            {
                const auto x = xFor (rangeStart);
                g.setColour (dim);
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (area.getX(), top, x, bottom));
                g.setColour (mark);
                g.fillRect (x - 1.0f, top, 2.0f, bottom - top);
                g.fillRect (x - 1.0f, top, 6.0f, 2.0f);
                g.fillRect (x - 1.0f, bottom - 2.0f, 6.0f, 2.0f);
            }
            if (rangeEnd >= 0.0)
            {
                const auto x = xFor (rangeEnd);
                g.setColour (dim);
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x, top, area.getRight(), bottom));
                g.setColour (mark);
                g.fillRect (x - 1.0f, top, 2.0f, bottom - top);
                g.fillRect (x - 5.0f, top, 6.0f, 2.0f);
                g.fillRect (x - 5.0f, bottom - 2.0f, 6.0f, 2.0f);
            }
        }

        if (markerSeconds >= 0.0)
            drawMarker (g, xFor (markerSeconds), bar.getY());

        // 音色の自動切り替えの印: マーカー (svg icons/marker。地図のピンの形) の先をバーの上に置き、
        // 丸い頭の中にプリセットの番号を重ねる (作者の指示: 再生バーの枠の高さに収まるように。前は数字が上にはみ出していた)
        for (const auto& mark : toneMarks)
        {
            const auto x = xFor (mark.seconds);
            const auto tip = bar.getY() + 1.0f;                                    // ピンの先 (バーに触れる)
            const auto size = juce::jlimit (DesignTokens::FontSize::label, DesignTokens::FontSize::title, tip - 2.0f);           // 枠の上の端からはみ出さない大きさ
            const auto pin = juce::Rectangle<float> (x - size * 0.5f, tip - size, size, size);
            Icons::draw (g, Icons::marker, pin, findColour (ThemeColourIds::accent));

            // ピンの丸い頭 (形の上から 0〜7 割ほど) の真ん中に番号
            g.setColour (findColour (ThemeColourIds::onAccent));
            g.setFont (AppLookAndFeel::scaled (juce::FontOptions (size * 0.5f, juce::Font::bold)));
            g.drawText (juce::String (mark.preset), pin.withHeight (size * 0.7f), juce::Justification::centred, false);
        }

        // BPM の変化の印: バーを横切る細い線と、バーの下に「♩140」(音色の印はバーの上なので、重ならない)
        for (const auto& mark : bpmMarks)
        {
            const auto x = xFor (mark.seconds);
            g.setColour (findColour (ThemeColourIds::accent));
            g.fillRect (x - 1.0f, bar.getY() - 3.0f, 2.0f, bar.getHeight() + 6.0f);
            g.setFont (AppLookAndFeel::scaled (AppLookAndFeel::numericFont (DesignTokens::FontSize::caption, juce::Font::bold)));
            g.drawText (juce::String::fromUTF8 ("\u2669") + juce::String (juce::roundToInt (mark.bpm)),
                        juce::Rectangle<float> (x - 2.0f, bar.getBottom() + 2.0f, 60.0f, (float) getHeight() - bar.getBottom() - 2.0f),
                        juce::Justification::topLeft, false);
        }

        // 現在位置の針。形は変えずに、太さ・長さ・色だけを変える
        //   ふだん: 細い針 (2px)  /  バーの上: 太い針 (4px, アクセント色)  /  針の近く・ドラッグ中: さらに太く長い針 (6px)
        const bool grabbing = dragging || nearKnob;
        const auto needleWidth = grabbing ? 6.0f : (active ? 4.0f : 2.0f);
        const auto needleHeight = grabbing ? (float) getHeight() - 2.0f : (active ? 28.0f : 20.0f);
        // 針はバーの外へはみ出さない (曲の頭・終わりでも、針の幅の分だけ内側に置く。作者の指示)
        const auto needleX = juce::jlimit (area.getX() + needleWidth * 0.5f, area.getRight() - needleWidth * 0.5f, xFor (shown));
        const auto needle = juce::Rectangle<float> (needleWidth, juce::jmin (needleHeight, (float) getHeight()))
                                .withCentre ({ needleX, area.getCentreY() });

        if (active)
        {
            // 背景と区別できるよう、針の周りを面の色で縁取る
            g.setColour (findColour (ThemeColourIds::panel));
            g.fillRoundedRectangle (needle.expanded (1.5f), needleWidth * 0.5f + 1.5f);
        }

        g.setColour (active ? findColour (ThemeColourIds::accent) : findColour (juce::Label::textColourId));
        g.fillRoundedRectangle (needle, needleWidth * 0.5f);
    }

   #if JUCE_DEBUG
    // 開発用 (DevSnapshots): マウスを乗せた状態を再現する
    void setTestHover (bool hover, bool nearNeedle) { hovering = hover; nearKnob = nearNeedle; repaint(); }
   #endif

    void mouseEnter (const juce::MouseEvent& e) override { mouseMove (e); }
    void mouseExit (const juce::MouseEvent&) override    { hovering = nearKnob = false; repaint(); }

    void mouseMove (const juce::MouseEvent& e) override
    {
        hovering = e.x <= getBarArea().getRight();
        nearKnob = hovering && length > 0.0 && std::abs ((float) e.x - xFor (position)) < 16.0f;
        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (length <= 0.0 || e.x > getBarArea().getRight())
            return;

        if (e.mods.isPopupMenu())
        {
            if (onRightClick != nullptr)
                onRightClick (secondsAt (e.x));
            return;
        }

        // ダブルクリックの2回目: 押し続けたら拡大する (すぐに離したら何もしない。1回目で、もうそこへ移動している)
        if (e.getNumberOfClicks() >= 2)
        {
            waitingForHold = true;
            holdStartX = e.x;
            startTimer ((int) holdMs);
            return;
        }

        dragging = true;
        dragSeconds = secondsAt (e.x);
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! isEnabled())
            return;

        if (zoomed)
        {
            // ふだん: 針はカーソルの真下 (拡大した範囲の中で、カーソルの位置の時刻)。1px はおよそ 8ms。
            // Shift を押している間: 動かした量の 1/10 だけ動かす (およそ 0.8ms/px)。このときはカーソルと針がずれるので、
            // Shift を離したら、針がまたカーソルの真下に来るように、拡大の範囲をずらす (針は飛ばない)
            const bool fine = e.mods.isShiftDown();

            if (fine)
            {
                if (! fineDrag)
                {
                    fineDrag = true;
                    zoomAnchorSeconds = dragSeconds;
                    holdStartX = e.x;
                }

                const auto perPixel = zoomSpanSeconds / juce::jmax (1, getBarArea().getWidth()) * 0.1;
                dragSeconds = juce::jlimit (0.0, length, zoomAnchorSeconds + (e.x - holdStartX) * perPixel);

                // 細かく動かして範囲の外に出たら、範囲をずらす
                if (dragSeconds < zoomStart || dragSeconds > zoomStart + zoomSpanSeconds)
                    zoomStart = dragSeconds - zoomSpanSeconds * 0.5;
            }
            else
            {
                if (fineDrag)
                {
                    fineDrag = false;
                    alignZoomTo (dragSeconds, e.x);   // 今の針がカーソルの真下に来るように
                }

                dragSeconds = juce::jlimit (0.0, length, zoomStart + zoomFractionAt (e.x) * zoomSpanSeconds);
            }

            repaint();
            return;
        }

        if (! dragging)
            return;

        dragSeconds = secondsAt (e.x);
        repaint();
    }

    // ラジアルメニューを出したとき、押し始めた部品は一時的に使えなくなる。そのときは、ドラッグをやめる (離しても移動しない)
    void enablementChanged() override
    {
        if (! isEnabled())
        {
            dragging = zoomed = waitingForHold = false;
            edgeSinceMs = -1.0;
            stopTimer();
            repaint();
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! isEnabled())
            return;

        if (waitingForHold)   // 押し続けずに離した
        {
            waitingForHold = false;
            stopTimer();
            return;
        }

        if (! dragging && ! zoomed)
            return;

        zoomVBlank = nullptr; // 端でずらす動きも止める
        edgeSinceMs = -1.0;
        dragging = zoomed = false;
        position = dragSeconds;   // 次の位置の報告が届くまで、離した位置を表示しておく
        if (onSeek != nullptr)
            onSeek (dragSeconds);
        mouseMove (e);
    }

   #if JUCE_DEBUG
    // 開発用 (DevSnapshots): 拡大モードの見た目を再現する
    void setTestZoom (double seconds)
    {
        zoomed = true;
        dragSeconds = zoomAnchorSeconds = seconds;
        zoomStart = juce::jlimit (0.0, juce::jmax (0.0, length - zoomSpanSeconds), seconds - zoomSpanSeconds * 0.5);
        repaint();
    }
   #endif

private:
    // ダブルクリックの2回目を押し続けた: 針のまわりを拡大する
    // 拡大中は VBlankAttachment で端のスクロールと再描画を行う (30 Hz のタイマーより 144 Hz でもなめらか)
    void timerCallback() override
    {
        // ホールド検出の一発タイマー (zoomed 中には来ない)
        stopTimer();
        if (! waitingForHold)
            return;

        waitingForHold = false;
        zoomed = true;
        fineDrag = false;
        edgeSinceMs = -1.0;

        // 針は、マウスのところ (作者の指示)。拡大しても針がカーソルの真下に来るように、拡大の範囲を決める
        const auto mouseX = getMouseXYRelative().x;
        dragSeconds = secondsAt (mouseX);
        alignZoomTo (dragSeconds, mouseX);

        // 拡大中は画面の書き換えのたびに端のスクロールと再描画をする (VBlank)
        zoomVBlank = std::make_unique<juce::VBlankAttachment> (this, [this] (double)
        {
            scrollAtEdge();
            repaint();
        });
        repaint();
    }

    // 拡大中、マウス (針) をバーの端 (か、その外) に 0.5 秒以上置いていたら、範囲を少しずつその向きへずらす。
    // 針は端に残ったまま、指している時刻が進む (戻る)。曲の頭・終わりまで来たら止まる。Shift の細かい調整中はしない
    void scrollAtEdge()
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto bar = getBarArea();
        const auto x = getMouseXYRelative().x;
        const int direction = fineDrag ? 0 : x <= bar.getX() + 2 ? -1 : x >= bar.getRight() - 2 ? 1 : 0;

        if (direction == 0 || length <= 0.0)
        {
            edgeSinceMs = -1.0;
            return;
        }

        if (edgeSinceMs < 0.0)
        {
            edgeSinceMs = lastEdgeTickMs = now;
            return;
        }

        const auto elapsed = (now - lastEdgeTickMs) / 1000.0;
        lastEdgeTickMs = now;
        if (now - edgeSinceMs < edgeHoldMs)
            return;

        // 針の時刻をずらし、範囲も同じだけずらす (針は端のまま)
        const auto before = dragSeconds;
        dragSeconds = juce::jlimit (0.0, length, dragSeconds + direction * edgeScrollPerSecond * elapsed);
        zoomStart += dragSeconds - before;
        // repaint は VBlank コールバックが行う
    }

    // 拡大した範囲の中での、x の位置の割合 (0〜1)
    double zoomFractionAt (int x) const
    {
        const auto bar = getBarArea();
        return juce::jlimit (0.0, 1.0, (x - bar.getX()) / (double) juce::jmax (1, bar.getWidth()));
    }

    // seconds の位置が、x の真下に来るように、拡大の範囲をずらす。
    // 曲の頭・終わりの近くでも合わせられるよう、範囲が曲の外にはみ出してもよい (その部分は目盛りを描かない)
    void alignZoomTo (double seconds, int x)
    {
        zoomStart = seconds - zoomFractionAt (x) * zoomSpanSeconds;
    }

    // 拡大モードの絵: 前後 2 秒を、100ms ごとの目盛りで。時刻はミリ秒まで
    void paintZoomed (juce::Graphics& g)
    {
        const auto area = getBarArea().toFloat();
        const auto text = findColour (juce::Label::textColourId);
        const auto accent = findColour (ThemeColourIds::accent);

        g.setColour (findColour (ThemeColourIds::panel));
        const auto zoomBox = area.expanded ((float) DesignTokens::Space::sm, 0.0f);
        g.fillRoundedRectangle (zoomBox, (float) DesignTokens::Radius::sm);
        g.setColour (accent.withAlpha (0.6f));
        g.drawRoundedRectangle (zoomBox.reduced (0.5f), (float) DesignTokens::Radius::sm, 1.0f);

        const auto xAt = [&] (double seconds)
        {
            return area.getX() + area.getWidth() * (float) ((seconds - zoomStart) / zoomSpanSeconds);
        };

        // 目盛り: 100ms ごと。1秒ごとは長く、時刻を添える
        const auto firstTick = std::ceil (juce::jmax (0.0, zoomStart) * 10.0);
        for (auto tick = firstTick; tick / 10.0 <= juce::jmin (length, zoomStart + zoomSpanSeconds); tick += 1.0)
        {
            const auto seconds = tick / 10.0;
            const auto x = xAt (seconds);
            const bool whole = std::fmod (tick, 10.0) == 0.0;
            const auto h = whole ? area.getHeight() * 0.55f : (std::fmod (tick, 5.0) == 0.0 ? area.getHeight() * 0.35f : area.getHeight() * 0.2f);

            g.setColour (text.withAlpha (whole ? 0.7f : 0.35f));
            g.fillRect (juce::Rectangle<float> (1.0f, h).withCentre ({ x, area.getCentreY() }));

            if (whole)
            {
                g.setFont (AppLookAndFeel::scaled (AppLookAndFeel::numericFont (DesignTokens::FontSize::caption)));
                g.drawText (formatTime (seconds), juce::Rectangle<float> (x + 3.0f, area.getY(), 60.0f, 14.0f),
                            juce::Justification::topLeft);
            }
        }

        if (markerSeconds >= zoomStart && markerSeconds <= zoomStart + zoomSpanSeconds)
            drawMarker (g, xAt (markerSeconds), area.getCentreY() - 6.0f);

        // 針
        const auto needleX = juce::jlimit (area.getX() + 1.5f, area.getRight() - 1.5f, xAt (dragSeconds));   // 枠からはみ出さない
        const auto needle = juce::Rectangle<float> (3.0f, area.getHeight()).withCentre ({ needleX, area.getCentreY() });
        g.setColour (accent);
        g.fillRoundedRectangle (needle, 1.5f);

        // 右端: ミリ秒までの時刻と、操作の案内
        auto timeArea = getTimeArea();
        g.setColour (text);
        g.setFont (AppLookAndFeel::scaled (AppLookAndFeel::numericFont (DesignTokens::FontSize::title, juce::Font::bold)));
        g.drawFittedText (formatTimeMs (dragSeconds), timeArea.removeFromTop (getHeight() * 2 / 3), juce::Justification::centredRight, 1);
        g.setColour (text.withAlpha (0.6f));
        g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::caption)));
        g.drawFittedText ("左右で調整 (Shift で細かく・端で止めると先へ)・離すと移動"_jp, timeArea, juce::Justification::centredRight, 1);
    }

    // 目印 (小さな下向きの三角): メトロノームの開始位置。グレーで薄く (作者の指示 2026-12-21。目立ちすぎないように)
    void drawMarker (juce::Graphics& g, float x, float barTop) const
    {
        juce::Path triangle;
        triangle.addTriangle (x - 5.0f, barTop - 9.0f, x + 5.0f, barTop - 9.0f, x, barTop - 1.0f);
        g.setColour (findColour (ThemeColourIds::textMuted).withMultipliedAlpha (0.55f));
        g.fillPath (triangle);
    }

    static juce::String formatTimeMs (double seconds)
    {
        const auto totalMs = juce::roundToInt (juce::jmax (0.0, seconds) * 1000.0);
        return juce::String (totalMs / 60000).paddedLeft ('0', 2) + ":" + juce::String ((totalMs / 1000) % 60).paddedLeft ('0', 2)
               + "." + juce::String (totalMs % 1000).paddedLeft ('0', 3);
    }

    // 時間の表示の幅は、文字の幅に合わせる (バーを時間の表示のすぐ手前まで伸ばす。作者の指示)。
    // 数字が変わるたびにバーの長さが変わらないよう、決まった見本の文字列で測る
    int getTimeWidth() const
    {
        // 描くときと同じ文字 (数字の幅がそろった文字) で測る。違う文字で測ると、幅が足りずに「…」になる
        const auto font = juce::Font (AppLookAndFeel::scaled (AppLookAndFeel::numericFont (DesignTokens::FontSize::heading, juce::Font::bold)));
        return (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, "00:00.0 / 00:00.0")) + 4;
    }

    juce::Rectangle<int> getTimeArea() const { return getLocalBounds().removeFromRight (getTimeWidth()); }
    juce::Rectangle<int> getBarArea() const  { return getLocalBounds().withTrimmedRight (getTimeWidth() + 14).withTrimmedLeft (12); }

    float xFor (double seconds) const
    {
        const auto bar = getBarArea().toFloat();
        return bar.getX() + bar.getWidth() * (float) juce::jlimit (0.0, 1.0, length > 0.0 ? seconds / length : 0.0);
    }

    double secondsAt (int x) const
    {
        const auto bar = getBarArea();
        return length * juce::jlimit (0.0, 1.0, (x - bar.getX()) / (double) juce::jmax (1, bar.getWidth()));
    }

    double position = 0.0, length = 0.0, loopStartSeconds = 0.0, loopEndSeconds = 0.0;
    bool loopEnabled = false;
    bool hovering = false, nearKnob = false, dragging = false;
    double dragSeconds = 0.0;
    double markerSeconds = -1.0;
    double rangeStart = -1.0, rangeEnd = -1.0;
    std::vector<ToneMark> toneMarks;
    std::vector<BpmMark> bpmMarks;   // 音源の開始・終了位置 (マイナス = 指定なし)

    // 拡大モード
    bool waitingForHold = false, zoomed = false, fineDrag = false;
    int holdStartX = 0;
    double zoomStart = 0.0, zoomAnchorSeconds = 0.0;
    double edgeSinceMs = -1.0, lastEdgeTickMs = 0.0;   // 針を端に置き始めた時刻 (-1 = 端にいない)
    // 拡大中の VBlank (端スクロール + 再描画を画面の書き換えに合わせる。30 Hz タイマーより 144 Hz でもなめらか)
    std::unique_ptr<juce::VBlankAttachment> zoomVBlank;
};

// ずらしの操作: 「◀ -10 ms」[値]「+10 ms ▶」
// - ボタンを押し続けると、連続で変わる (setRepeatSpeed)
// - 値をクリックすると、数値 (ms) を直接入力できる
class OffsetControl final : public juce::Component
{
public:
    std::function<void (int newMs)> onChange;
    std::function<void()> onEditFinished;   // 数値の入力を終えたとき (キー操作を練習画面に戻すため)

    static constexpr int minMs = -5000, maxMs = 5000;
    // 中の文字 (「◀ -10 ms」「0 ms」「+10 ms ▶」) の大きさ。caption (12) の 1.4 倍にしたあと、2 割小さくした (1.4 × 0.8 = 1.12。作者の指示 2027-01-02)
    static constexpr float textSize = DesignTokens::FontSize::caption * 1.12f;

    OffsetControl()
    {
        for (auto* button : { &downButton, &upButton })
        {
            button->setRepeatSpeed (400, 50);   // 0.4 秒押し続けると、0.05 秒ごとにくり返す
            button->setMouseClickGrabsKeyboardFocus (false);
            button->setWantsKeyboardFocus (false);
            addAndMakeVisible (button);
        }
        downButton.onClick = [this] { change (value - step); };
        upButton.onClick = [this] { change (value + step); };

        valueLabel.setEditable (true, false, false);
        valueLabel.setJustificationType (juce::Justification::centred);
        valueLabel.setFont (AppLookAndFeel::numericFont (textSize));   // 細字。小さすぎたので 4 割大きく (作者の指示 2027-01-02)
        valueLabel.setTooltip ("クリックすると、数値 (ms) を入力できます"_jp);
        AppLookAndFeel::markAsTextInput (valueLabel);
        valueLabel.onEditorShow = [this]
        {
            if (auto* editor = valueLabel.getCurrentTextEditor())
            {
                editor->setInputRestrictions (6, "-+0123456789");
                editor->setText (juce::String (value), false);
                editor->selectAll();
            }
        };
        valueLabel.onTextChange = [this] { change (valueLabel.getText().removeCharacters (" msMS+").getIntValue()); };
        valueLabel.onEditorHide = [this]
        {
            // 「+10 ms」の形に戻すのは、あとで (次のメッセージで) 行う。
            // JUCE は Enter で確定したとき、入力欄を閉じる知らせ (ここ) を、値が変わった知らせ (onTextChange) より先に出す。
            // ここで表示を書き戻すと、onTextChange が書き戻した古い値を読んでしまい、入力した数字が反映されなかった
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<OffsetControl> (this)]
            {
                if (safe != nullptr)
                    safe->show();
            });
            if (onEditFinished != nullptr)
                onEditFinished();
        };
        addAndMakeVisible (valueLabel);

        setStep (10);
        show();
    }

    void setValue (int ms)
    {
        value = juce::jlimit (minMs, maxMs, ms);
        show();
    }

    void setStep (int ms)
    {
        step = juce::jmax (1, ms);
        downButton.setButtonText (juce::String::fromUTF8 ("◀ -") + juce::String (step) + " ms");
        upButton.setButtonText ("+" + juce::String (step) + juce::String::fromUTF8 (" ms ▶"));
    }

    void setTooltips (const juce::String& down, const juce::String& up)
    {
        downButton.setTooltip (down);
        upButton.setTooltip (up);
    }

    // 作者の画像 (2026-12-25): 全体を 1 つの角の丸い枠で囲み、3 つに分けて、間に短い縦線
    //   [ ◀ -10 ms  |  0 ms  |  +10 ms ▶ ]
    void paint (juce::Graphics& g) override
    {
        const auto box = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (findColour (juce::TextButton::buttonColourId));   // 枠線でなく、ボタンと同じ塗りで 1 つのまとまりに見せる (2026-12-27)
        g.fillRoundedRectangle (box, (float) DesignTokens::Radius::sm);

        const auto lineHeight = box.getHeight() * 0.45f;
        g.setColour (findColour (ThemeColourIds::border));   // 間の短い縦線
        for (const auto x : { downButton.getRight(), upButton.getX() })
            g.fillRect (juce::Rectangle<float> ((float) x - 0.5f, box.getCentreY() - lineHeight / 2.0f, 1.0f, lineHeight));
    }

    void resized() override
    {
        auto r = getLocalBounds();
        const auto third = r.getWidth() / 3;
        downButton.setBounds (r.removeFromLeft (third));
        upButton.setBounds (r.removeFromRight (third));
        valueLabel.setBounds (r);
    }

private:
    void change (int ms)
    {
        ms = juce::jlimit (minMs, maxMs, ms);
        if (ms != value)
        {
            value = ms;
            if (onChange != nullptr)
                onChange (value);
        }
        show();
    }

    void show()
    {
        valueLabel.setText ((value > 0 ? "+" : "") + juce::String (value) + " ms", juce::dontSendNotification);
    }

    // 枠の中の「◀ -10 ms」「+10 ms ▶」。枠は OffsetControl が描くので、ボタンは文字と、マウスを乗せたときの薄い塗りだけ
    class SegmentButton final : public juce::Button
    {
    public:
        SegmentButton() : juce::Button ({}) { setMouseCursor (juce::MouseCursor::PointingHandCursor); }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            if (isEnabled() && (highlighted || down))
            {
                g.setColour (findColour (ThemeColourIds::listSelection).withMultipliedAlpha (down ? 1.0f : 0.6f));
                g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f), (float) DesignTokens::Radius::sm);
            }
            g.setColour (findColour (juce::TextButton::textColourOffId).withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
            g.setFont (AppLookAndFeel::scaled (AppLookAndFeel::numericFont (textSize)));
            g.drawText (getButtonText(), getLocalBounds().reduced (4, 0), juce::Justification::centred, true);
        }
    };

    int value = 0, step = 10;
    SegmentButton downButton, upButton;
    juce::Label valueLabel;
};

// カード (角の丸い面) を並べる入れ物。右のパネルの、スクロールする部分の中身に使う
class CardColumn final : public juce::Component
{
public:
    std::vector<juce::Rectangle<int>> cards;   // 面を描く場所 (この部品の中の座標)
    std::vector<juce::Rectangle<int>> lines;   // カードの中の区切り線 (音色のボタンの下など)

    void paint (juce::Graphics& g) override
    {
        for (const auto& card : cards)
        {
            g.setColour (findColour (ThemeColourIds::panel));
            g.fillRoundedRectangle (card.toFloat(), (float) DesignTokens::Radius::md);
            g.setColour (findColour (ThemeColourIds::cardBorder));
            g.drawRoundedRectangle (card.toFloat().reduced (0.5f), (float) DesignTokens::Radius::md, 1.0f);
        }

        g.setColour (findColour (ThemeColourIds::border));
        for (const auto& line : lines)
            g.fillRect (line);
    }
};

// スクロールする枠。見えている範囲が変わったら知らせる (プラグインの画面を出す・隠すの判定に使う)
class ScrollArea final : public juce::Viewport
{
public:
    std::function<void()> onScrolled;

    void visibleAreaChanged (const juce::Rectangle<int>&) override
    {
        if (onScrolled != nullptr)
            onScrolled();
    }
};

// 「読み込み中…」のポップアップ (作者の指示: 別の画面ではなく、押したらすぐ出るポップアップに)。
// 後ろを暗くする幕の真ん中に、回る弧と文字のカードを出す。幕は画面全体を覆い、読み込み中のクリック・キーを受け取らない。
// 一覧で曲を押した直後 (MainComponent) と、練習画面の準備ができるまで (SessionScreen) の両方で使う。
// 回る弧を動かすのは、使う側 (repaint を呼ぶ)
class LoadingOverlay final : public juce::Component
{
public:
    LoadingOverlay() { setWantsKeyboardFocus (true); }

    // 次に描き終えたときに一度だけ呼ぶ (MainComponent: ポップアップが画面に出てから、重い読み込みを始めるため)
    std::function<void()> onPainted;

    // 後ろに描く画像 (一覧の写し)。練習画面は、準備ができるまで、一覧の上にポップアップが出ているように見せる
    // (作者の指示: ポップアップと練習画面を一緒に見せず、準備ができてから練習画面に切り替える)
    juce::Image background;

    bool keyPressed (const juce::KeyPress&) override { return true; }   // 読み込み中の Enter で、もう一度開かないように

    void paint (juce::Graphics& g) override
    {
        if (background.isValid())
            g.drawImage (background, getLocalBounds().toFloat());
        AppLookAndFeel::fillScrim (g);

        const auto card = getLocalBounds().withSizeKeepingCentre (152, 152).toFloat();   // 正方形 (作者の指示)
        g.setColour (findColour (ThemeColourIds::panel));
        g.fillRoundedRectangle (card, 10.0f);
        g.setColour (findColour (ThemeColourIds::cardBorder));
        g.drawRoundedRectangle (card.reduced (0.5f), 10.0f, 1.0f);

        const auto centre = card.getCentre().translated (0.0f, -14.0f);
        const auto radius = 22.0f;
        const auto angle = (float) std::fmod (juce::Time::getMillisecondCounterHiRes() / 1000.0 * juce::MathConstants<double>::twoPi,
                                              juce::MathConstants<double>::twoPi);

        juce::Path ring;
        ring.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, 0.0f, juce::MathConstants<float>::twoPi, true);
        g.setColour (findColour (ThemeColourIds::border));
        g.strokePath (ring, juce::PathStrokeType (4.0f));

        juce::Path arc;
        arc.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, angle, angle + juce::MathConstants<float>::pi * 0.6f, true);
        g.setColour (findColour (ThemeColourIds::accent));
        g.strokePath (arc, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        g.setColour (findColour (ThemeColourIds::textMuted));
        g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::body)));
        g.drawText ("読み込み中…"_jp, card.toNearestInt().withSizeKeepingCentre ((int) card.getWidth(), 24).translated (0, 34),
                    juce::Justification::centred);

        if (onPainted != nullptr)
        {
            auto callback = std::move (onPainted);
            onPainted = nullptr;
            callback();
        }
    }
};

// チューナーなどを開いている間、後ろの画面を少し暗くする幕。クリックすると onClick (閉じる)
class DimOverlay final : public juce::Component
{
public:
    std::function<void()> onClick;

    void paint (juce::Graphics& g) override { AppLookAndFeel::fillScrim (g); }
    void mouseDown (const juce::MouseEvent&) override { if (onClick != nullptr) onClick(); }
};

// ホイール1目盛りで、決まった量だけ値を変えるスライダー (設計書 4.3)
// JUCE の標準では、ホイールで動く量が範囲の広さで決まるため、設定画面で決めた量 (wheelStep) にする
// ホイールの一続きの操作 (前のホイールから gapMs 以内に続いたもの) を、どこで始めたか覚える。
// スライダー以外 (パネルなど) の上のホイールは、アプリ全体のマウスの見張り役で受け取って「スライダーでない」と覚える。
// WheelSlider が1つでもある間だけ見張る
struct WheelGesture final : private juce::MouseListener
{
    static constexpr juce::int64 gapMs = 500;

    struct State
    {
        juce::int64 lastMs = -1000000;
        const juce::Component* owner = nullptr;   // この操作を受け取ったスライダー (nullptr: パネルなど)
    };
    static State& state() { static State s; return s; }

    static void retain()
    {
        if (count()++ == 0)
            juce::Desktop::getInstance().addGlobalMouseListener (&instance());
    }
    static void release()
    {
        if (--count() == 0)
            juce::Desktop::getInstance().removeGlobalMouseListener (&instance());
    }

private:
    static int& count() { static int n = 0; return n; }
    static WheelGesture& instance() { static WheelGesture g; return g; }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails&) override
    {
        // スライダー (とその数字の欄) の上なら、スライダーが自分で決める
        if (e.originalComponent != nullptr
            && (dynamic_cast<juce::Slider*> (e.originalComponent) != nullptr
                || e.originalComponent->findParentComponentOfClass<juce::Slider>() != nullptr))
            return;
        auto& s = state();
        s.lastMs = e.eventTime.toMilliseconds();
        s.owner = nullptr;
    }
};

class WheelSlider final : public juce::Slider
{
public:
    double wheelStep = 1.0;

    WheelSlider() { WheelGesture::retain(); }
    ~WheelSlider() override { WheelGesture::release(); }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        // ほかの場所 (パネル・別のスライダー) で始めたホイールの操作が続いている間は、値を変えずに
        // 親 (スクロールするパネル) へ渡す (作者の指示 2026-12-21: パネルをスクロールしていて、スライダーの上に
        // 来たところで音量が変わらないように)。前のホイールから gapMs あけば、新しい操作としてこのスライダーが受け取る
        auto& gesture = WheelGesture::state();
        const auto now = e.eventTime.toMilliseconds();
        const bool continuingOther = now - gesture.lastMs < WheelGesture::gapMs && gesture.owner != this;
        gesture.lastMs = now;
        if (continuingOther)
        {
            juce::Component::mouseWheelMove (e, wheel);   // 親へ (パネルがスクロールする)
            return;
        }
        gesture.owner = this;

        if (! isEnabled())
            return;

        // タッチパッドの細かいスクロールは、ある程度たまってから1目盛りとして扱う
        accumulated += wheel.deltaY != 0.0f ? wheel.deltaY : -wheel.deltaX;
        const auto threshold = wheel.isSmooth ? 0.1f : 0.0001f;

        if (std::abs (accumulated) < threshold)
            return;

        const auto direction = accumulated > 0.0f ? 1.0 : -1.0;
        accumulated = 0.0f;
        setValue (getValue() + direction * wheelStep, juce::sendNotificationSync);
    }

    // 横の数字の欄でのダブルクリックは、数字の入力に使う (作者の指示)。
    // JUCE のスライダーは数字の欄のマウスの操作も受け取るので、そのままだと「ダブルクリックで値を戻す」が働き、
    // 値を戻すときに入力欄が閉じてしまう。値を戻すのは、スライダーの部分をダブルクリックしたときだけにする
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != this)
            return;

        juce::Slider::mouseDoubleClick (e);
    }

private:
    float accumulated = 0.0f;
};

// ゴミ箱のアイコンのボタン (音源・タブ譜を外す)
class TrashButton final : public juce::Button
{
public:
    TrashButton() : juce::Button ("trash") {}

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto colour = findColour (ThemeColourIds::textMuted);
        if (highlighted) colour = findColour (ThemeColourIds::accent);
        if (down)        colour = colour.darker (0.2f);
        if (! isEnabled()) colour = colour.withMultipliedAlpha (0.4f);

        // 作者が置いたアイコン (`svg icons/trash`)
        Icons::draw (g, Icons::trash, getLocalBounds().toFloat().withSizeKeepingCentre (24.0f, 24.0f), colour);
    }
};

// 左右の領域の境目のバー。引っ張ると、右のパネルの幅を変える
class SplitterBar final : public juce::Component
{
public:
    std::function<void (int deltaX)> onDragStart, onDrag;   // deltaX: 押した位置からの移動量 (右が正)

    SplitterBar() { setMouseCursor (juce::MouseCursor::LeftRightResizeCursor); }

    // 線を描かない縦の範囲 (この部品の中の y)。真ん中に重ねたボタン (右のパネルをたたむ ▶) の上下に余白をあける
    // (作者の指示 2026-12-25)。空なら、上から下まで 1 本の線
    void setGap (juce::Range<int> newGap)
    {
        if (newGap != gap)
        {
            gap = newGap;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto hot = isMouseOverOrDragging();
        g.setColour (hot ? findColour (ThemeColourIds::accent) : findColour (ThemeColourIds::border));
        const auto line = getLocalBounds().toFloat().withSizeKeepingCentre (hot ? 3.0f : 2.0f, (float) getHeight());
        if (gap.isEmpty())
        {
            g.fillRoundedRectangle (line, 1.5f);
            return;
        }
        // ボタンの上と下の 2 本に分ける
        g.fillRoundedRectangle (line.withBottom ((float) gap.getStart()), 1.5f);
        g.fillRoundedRectangle (line.withTop ((float) gap.getEnd()), 1.5f);
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { repaint(); }
    void mouseDown (const juce::MouseEvent&) override  { if (onDragStart != nullptr) onDragStart (0); }
    void mouseDrag (const juce::MouseEvent& e) override { if (onDrag != nullptr) onDrag (e.getDistanceFromDragStartX()); }
    void mouseUp (const juce::MouseEvent&) override    { repaint(); }

private:
    juce::Range<int> gap;
};

// 小さな見出し (ミキサー、ずらし など)。何の部品かが分かるように
class SectionHeading final : public juce::Label
{
public:
    explicit SectionHeading (const juce::String& text = {})
    {
        setText (text, juce::dontSendNotification);
        // カードの題は、補助の色の小さな字でなく、ふつうの文字の色の label の太字 (デザイン仕様 3 章。2026-12-27)。
        // 題がはっきりすると、枠線が無くてもカードのまとまりが分かる
        setFont (juce::FontOptions (DesignTokens::FontSize::label, juce::Font::bold));
        setBorderSize ({ 0, 2, 0, 2 });
    }

    void lookAndFeelChanged() override { setColour (textColourId, findColour (juce::Label::textColourId)); }
    void parentHierarchyChanged() override { lookAndFeelChanged(); }
};

// メトロノームのビジュアライザー。小節の拍子の分子の数だけドットを並べ、今の拍を点ける
// (4/4 ならドット4個、9/8 なら9個)。小節の頭 (1つ目) は少し大きく描く
class MetronomeDots final : public juce::Component,
                            public juce::SettableTooltipClient
{
public:
    // numerator/denominator: 今の小節の拍子。activeBeat: 点ける拍 (0 から)。-1 なら点けない (止まっているとき)
    void setState (int numerator, int denominator, int activeBeat)
    {
        numerator = juce::jlimit (1, 32, numerator);
        const auto now = juce::Time::getMillisecondCounterHiRes();

        if (numerator != count || denominator != unit || activeBeat != active)
        {
            if (activeBeat != active && activeBeat >= 0)
                litAtMs = now;   // 新しい拍: ここから光を弱めていく

            count = numerator;
            unit = denominator;
            active = activeBeat;
            repaint();
        }
        else if (active >= 0 && now - litAtMs < glowMs + 50.0)
        {
            repaint();   // 光が弱まっていく途中 (呼ぶ側のタイマー 30 回/秒 で描き直す)
        }
    }

    int getCount() const noexcept { return count; }

    // 左の拍子の文字 ("4/4") の場所 (paint と同じ計算)。拍子の入力のカードを、この下に出すため
    juce::Rectangle<int> getLabelBounds() const
    {
        const auto labelSize = large ? (float) getHeight() * 0.32f : DesignTokens::FontSize::label;
        return getLocalBounds().toFloat().withWidth (labelSize * 2.6f)
                   .withSizeKeepingCentre (labelSize * 2.6f, labelSize * 1.2f).withX (0.0f).getSmallestIntegerContainer();
    }

    // 大きく表示する (画面の真ん中に出すとき)。ドットと拍子の文字を、部品の高さに合わせて大きくする
    void setLarge (bool shouldBeLarge) { large = shouldBeLarge; repaint(); }

    std::function<void()> onClick;   // クリックされた (練習画面が、大きな表示を出す・消す)
    std::function<void()> onRightClick;   // 右クリック (練習画面が、拍子を選ぶメニューを出す)

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! getLocalBounds().contains (e.getPosition()))
            return;
        if (e.mods.isPopupMenu())
        {
            if (onRightClick != nullptr)
                onRightClick();
        }
        else if (onClick != nullptr)
        {
            onClick();
        }
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat();

        // 左に拍子 ("4/4")
        const auto labelSize = large ? area.getHeight() * 0.32f : DesignTokens::FontSize::label;
        g.setColour (findColour (ThemeColourIds::textMuted));
        g.setFont (AppLookAndFeel::scaled (juce::FontOptions (labelSize, juce::Font::bold)));
        g.drawText (juce::String (count) + "/" + juce::String (unit), area.removeFromLeft (labelSize * 2.6f),
                    juce::Justification::centredLeft);

        // ドットが多い (9/8 など) と、1列では小さくなりすぎるので、何列かに折り返す (作者の指示)。
        // 1列で十分な大きさ (minPitch) が取れるなら1列のまま。取れなければ、ドットがいちばん大きくなる列の数にする
        const auto pitchFor = [&area, this] (int rows)
        {
            const auto perRow = (count + rows - 1) / rows;
            return juce::jmin (area.getHeight() / (float) rows, area.getWidth() / (float) perRow);
        };
        const auto minPitch = large ? area.getHeight() * 0.3f : 16.0f;
        int rows = 1;
        if (pitchFor (1) < minPitch)
            for (int r = 2; r <= 4; ++r)
                if (pitchFor (r) > pitchFor (rows))
                    rows = r;

        const auto perRow = (count + rows - 1) / rows;
        auto pitch = pitchFor (rows);
        // 大きな表示: 拍の光 (いちばん外の輪 = 半径の 1.88 倍、小節の頭はさらに 1.25 倍) が部品の上下・右で切れないように、
        // 半径を高さで抑え、右に光の分の余白を取る (作者の指示 2026-12-27: 光が上下で切れていた)
        if (large)
        {
            area.removeFromRight (area.getHeight() * 0.2f);
            pitch = pitchFor (rows);
        }
        const auto maxRadius = large ? area.getHeight() * 0.5f / ((float) rows * 1.25f * 1.88f) : 7.0f;
        const auto radius = juce::jlimit (2.0f, juce::jmax (2.0f, maxRadius), pitch * 0.36f);
        const auto top = area.getCentreY() - pitch * (float) rows * 0.5f;   // 何列でも、縦は真ん中にそろえる
        const auto accent = findColour (ThemeColourIds::accent);
        const auto idle = findColour (ThemeColourIds::textMuted);

        for (int i = 0; i < count; ++i)
        {
            const auto row = i / perRow, column = i % perRow;
            const auto centre = juce::Point<float> (area.getX() + pitch * ((float) column + 0.5f),
                                                    top + pitch * ((float) row + 0.5f));
            const auto r = i == 0 ? radius * 1.25f : radius;
            const auto dot = juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (centre);

            if (i == active)
            {
                // 光: 拍の頭で強く、だんだん弱まる。外側ほど薄い円を重ねて、ぼんやり光って見せる
                const auto elapsed = juce::Time::getMillisecondCounterHiRes() - litAtMs;
                const auto glow = (float) juce::jlimit (0.0, 1.0, 1.0 - elapsed / glowMs);
                const auto glowColour = i == 0 ? accent.brighter (0.3f) : accent;

                for (int ring = 4; ring >= 1; --ring)
                {
                    const auto spread = r * (1.0f + 0.22f * (float) ring);
                    g.setColour (glowColour.withAlpha ((0.10f + 0.22f * glow) / (float) ring));
                    g.fillEllipse (juce::Rectangle<float> (spread * 2.0f, spread * 2.0f).withCentre (centre));
                }

                g.setColour ((i == 0 ? accent : accent.withMultipliedAlpha (0.85f)).brighter (0.5f * glow));
                g.fillEllipse (dot);
            }
            else
            {
                g.setColour (idle.withAlpha (0.55f));
                g.drawEllipse (dot.reduced (0.75f), 1.5f);
            }
        }
    }

private:
    static constexpr double glowMs = 350.0;   // 拍の頭の光が弱まるまでの時間
    int count = 4, unit = 4, active = -1;
    double litAtMs = 0.0;
    bool large = false;
};

// 拍子の入力 (フリー演奏のメトロノーム。作者の指示 2026-12-27)。
// 拍子の表示の下に出る、小さな浮かぶカード (右クリックのメニューと同じ見た目)。上に「拍子」、下に「[分子] / [分母]」の 2 つの欄。
// それぞれ 2 桁まで、数字だけ。左の欄で Enter か 2 桁目を入れると右の欄へ、右の欄で Enter か 2 桁目を入れると決める (onCommit)。
// Esc か、カードの外を押すと、決めずに閉じる (onCancel)
class MeterInput final : public juce::Component
{
public:
    ~MeterInput() override { juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClicks); }

    MeterInput()
    {
        for (auto* box : { &numeratorBox, &denominatorBox })
        {
            box->setInputRestrictions (2, "0123456789");
            box->setJustification (juce::Justification::centred);
            box->setSelectAllWhenFocused (true);
            box->setFont (AppLookAndFeel::scaled (AppLookAndFeel::numericFont (DesignTokens::FontSize::body, juce::Font::bold)));
            box->onEscapeKey = [this] { cancel(); };
            addAndMakeVisible (*box);
        }
        numeratorBox.onReturnKey = [this] { focusDenominator(); };
        numeratorBox.onTextChange = [this] { if (numeratorBox.getText().length() >= 2) focusDenominator(); };
        denominatorBox.onReturnKey = [this] { commit(); };
        denominatorBox.onTextChange = [this] { if (denominatorBox.getText().length() >= 2) commit(); };
    }

    std::function<void (int numerator, int denominator)> onCommit;
    std::function<void()> onCancel;

    static constexpr int padding = DesignTokens::Space::md, headingHeight = 18, boxHeight = 32;
    static constexpr int preferredWidth = 128, preferredHeight = padding * 2 + headingHeight + DesignTokens::Space::xs + boxHeight;

    // 今の拍子を入れて開き、左の欄を選ぶ。below: 拍子の表示 (親の座標)。その下に、左をそろえて出す (親からはみ出すときは中へずらす)
    void open (int numerator, int denominator, juce::Rectangle<int> below)
    {
        numeratorBox.setText (juce::String (numerator), juce::dontSendNotification);
        denominatorBox.setText (juce::String (denominator), juce::dontSendNotification);
        if (auto* parent = getParentComponent())
        {
            auto bounds = juce::Rectangle<int> (preferredWidth, preferredHeight)
                              .withPosition (below.getX(), below.getBottom() + DesignTokens::Space::xs);
            setBounds (bounds.constrainedWithin (parent->getLocalBounds().reduced (DesignTokens::Space::sm)));
        }
        closing = false;
        setVisible (true);
        toFront (false);
        juce::Desktop::getInstance().addGlobalMouseListener (&outsideClicks);
        numeratorBox.grabKeyboardFocus();
        numeratorBox.selectAll();
    }

    // 選んでいる数字 (開いたとき・欄を移ったとき) が読めるように、選択の塗りは薄いアクセント、字はふつうの色
    void lookAndFeelChanged() override
    {
        for (auto* box : { &numeratorBox, &denominatorBox })
        {
            box->setColour (juce::TextEditor::highlightColourId, findColour (ThemeColourIds::accent).withAlpha (0.35f));
            box->setColour (juce::TextEditor::highlightedTextColourId, findColour (juce::Label::textColourId));
            box->applyColourToAllText (findColour (juce::Label::textColourId));
        }
    }
    void parentHierarchyChanged() override { lookAndFeelChanged(); }

    bool isOpen() const noexcept { return isVisible() && ! closing; }
    void close() { cancel(); }

    void paint (juce::Graphics& g) override
    {
        // 右クリックのメニューと同じ面 (AppLookAndFeel::drawPopupMenuBackground)
        getLookAndFeel().drawPopupMenuBackground (g, getWidth(), getHeight());

        g.setColour (findColour (ThemeColourIds::textMuted));
        g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::caption, juce::Font::bold)));
        g.drawText ("拍子"_jp, headingArea, juce::Justification::centredLeft);

        g.setFont (AppLookAndFeel::scaled (AppLookAndFeel::numericFont (DesignTokens::FontSize::subtitle, juce::Font::bold)));
        g.drawText ("/", slashArea, juce::Justification::centred);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (padding);
        headingArea = area.removeFromTop (headingHeight);
        area.removeFromTop (DesignTokens::Space::xs);
        const auto boxWidth = (area.getWidth() - slashWidth) / 2;
        numeratorBox.setBounds (area.removeFromLeft (boxWidth));
        slashArea = area.removeFromLeft (slashWidth);
        denominatorBox.setBounds (area);
    }

    // 2 つの欄の外へ入力が移ったら (ほかの場所を押した)、決めずに閉じる。欄から欄へ移るときは閉じない
    void focusOfChildComponentChanged (FocusChangeType) override
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer (this)]
        {
            if (safe != nullptr && safe->isVisible() && ! safe->hasKeyboardFocus (true))
                safe->cancel();
        });
    }

private:
    void focusDenominator()
    {
        if (numeratorBox.getText().getIntValue() < 1)   // 空・0 は進まない
        {
            numeratorBox.selectAll();
            return;
        }
        denominatorBox.grabKeyboardFocus();
        denominatorBox.selectAll();
    }

    void commit()
    {
        const auto n = numeratorBox.getText().getIntValue();
        const auto d = denominatorBox.getText().getIntValue();
        if (n < 1) { numeratorBox.grabKeyboardFocus(); numeratorBox.selectAll(); return; }
        if (d < 1) { denominatorBox.selectAll(); return; }
        if (closing)
            return;
        closing = true;   // 閉じる途中で、入力の移動の知らせからもう一度呼ばれないように
        hide();
        if (onCommit != nullptr)
            onCommit (n, d);
    }

    void cancel()
    {
        if (closing)
            return;
        closing = true;
        hide();
        if (onCancel != nullptr)
            onCancel();
    }

    void hide()
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClicks);
        setVisible (false);
    }

    // カードの外を押したら閉じる (入力の行き先が変わらない場所 (パネルの余白など) を押したときのため)
    struct OutsideClicks final : public juce::MouseListener
    {
        explicit OutsideClicks (MeterInput& o) : owner (o) {}
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! owner.isShowing() || owner.getScreenBounds().contains (e.getScreenPosition()))
                return;
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MeterInput> (&owner)]
            {
                if (safe != nullptr)
                    safe->cancel();
            });
        }
        MeterInput& owner;
    };

    static constexpr int slashWidth = 24;
    juce::TextEditor numeratorBox, denominatorBox;
    juce::Rectangle<int> headingArea, slashArea;
    OutsideClicks outsideClicks { *this };
    bool closing = false;
};

// メトロノームのビジュアライザーを、画面の真ん中に大きく出すウィンドウ (小さいドットをクリックすると出る)。
// タブ譜や動画は WebView (Windows の別の窓) で、アプリの部品より手前に描かれるため、
// 練習画面の部品として重ねると隠れてしまう。そこで、枠のない別のウィンドウにして、アプリのウィンドウの手前に出す。
// クリックすると閉じる
class MetronomeBigWindow final : public juce::Component
{
public:
    MetronomeBigWindow()
    {
        setOpaque (false);   // 角を丸くして、まわりを透かす
        dots.setLarge (true);
        dots.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (dots);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    std::function<void()> onClose;
    MetronomeDots& getDots() noexcept { return dots; }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (findColour (ThemeColourIds::panel).withAlpha (0.94f));
        g.fillRoundedRectangle (bounds, (float) DesignTokens::Radius::lg);
        g.setColour (findColour (ThemeColourIds::border));
        g.drawRoundedRectangle (bounds, (float) DesignTokens::Radius::lg, 1.0f);

        g.setColour (findColour (ThemeColourIds::textMuted));
        g.setFont (AppLookAndFeel::scaled (juce::FontOptions (DesignTokens::FontSize::label)));
        g.drawText ("クリックで閉じる"_jp, getLocalBounds().removeFromBottom (DesignTokens::Size::controlMedium), juce::Justification::centred);
    }

    void resized() override
    {
        dots.setBounds (getLocalBounds().reduced (DesignTokens::Space::xxl, DesignTokens::Space::xxl).withTrimmedBottom (DesignTokens::Space::sm));
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (onClose != nullptr)
            onClose();
    }

private:
    MetronomeDots dots;
};

// 右クリックにも反応するアイコンのボタン (タブ譜の上の「ここから流す」(ピン)・「小節を同じ幅に」(|↔|))
class RightClickableIconButton final : public IconButton
{
public:
    explicit RightClickableIconButton (const char* iconFile) : IconButton (iconFile) {}
    std::function<void()> onRightClick;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (onRightClick != nullptr)
                onRightClick();
            return;
        }
        IconButton::mouseDown (e);
    }
};

// ミュートのボタン (作者の画像 2026-12-25): 音が出ているときはスピーカー、ミュート中 (オン) は斜線のスピーカー
class MuteIconButton final : public IconButton
{
public:
    MuteIconButton() : IconButton (Icons::sound) { setIconSize (18.0f); }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        // ミュートの SVG は、絵が枠 (viewBox) の半分ほどしかない (スピーカーの高さ 52%。音のアイコンは 79%)。
        // 同じ px で描くと小さく見えるので、ミュートは 1.5 倍に描いて、見た目の大きさをそろえる (作者の指示 2026-12-25)
        setIconZoom (getToggleState() ? 1.5f : 1.0f);
        setIcon (getToggleState() ? Icons::muted : Icons::sound);
        IconButton::paintButton (g, highlighted, down);
    }
};

// 右クリックにも反応するボタン (「ここから開始」: 左クリックで決める、右クリックで解除のメニュー)
class RightClickableButton final : public juce::TextButton
{
public:
    std::function<void()> onRightClick;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (onRightClick != nullptr)
                onRightClick();
            return;
        }
        TextButton::mouseDown (e);
    }
};
