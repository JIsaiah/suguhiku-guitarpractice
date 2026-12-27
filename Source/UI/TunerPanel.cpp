#include "TunerPanel.h"
#include "../Audio/PitchDetector.h"
#include "../Theme/DeathMetalLookAndFeel.h"
#include "../Text.h"

namespace
{
    constexpr double rangeCents = 50.0;   // ゲージの端 = ±50 セント
    constexpr double inTuneCents = 5.0;   // これ以内なら「合っている」
    constexpr int segmentsPerSide = 10;   // 片側の目盛りの数 (1つ 5 セント)

    juce::FontOptions font (float size, int style = juce::Font::plain)
    {
        return AppLookAndFeel::scaled (juce::FontOptions (size, style));
    }
}

TunerPanel::TunerPanel (AudioEngine& e)
    : engine (e)
{
    closeButton.onClick = [this] { if (onClose != nullptr) onClose(); };
    addAndMakeVisible (closeButton);

    // 前回の残りを捨ててから測り始める
    while (engine.readTunerInput (incoming.data(), analysisSize) > 0) {}

    engine.setTunerActive (true);
    // 画面の書き換えのタイミング (VBlank) で動かす: 60 Hz でも 144 Hz でも同じなめらかさになる
    lastFrameMs = juce::Time::getMillisecondCounterHiRes();
    vblank = std::make_unique<juce::VBlankAttachment> (this, [this] (double t) { onFrame (t * 1000.0); });
}

TunerPanel::~TunerPanel()
{
    engine.setTunerActive (false);
}

void TunerPanel::analyse()
{
    bool received = false;

    for (;;)
    {
        const auto count = engine.readTunerInput (incoming.data(), analysisSize);
        if (count <= 0)
            break;

        // 古いものを前に詰め、新しいものを後ろに足す
        std::move (history.begin() + count, history.end(), history.begin());
        std::copy_n (incoming.data(), count, history.end() - count);
        received = true;
    }

    if (! received)
        return;

    const auto detected = detectPitchHz (history.data(), analysisSize, engine.getDeviceSampleRate());

    if (detected > 0.0)
    {
        frequency = detected;
        silentFrames = 0;

        const auto midi = 69.0 + 12.0 * std::log2 (frequency / 440.0);
        targetCents = (midi - std::round (midi)) * 100.0;
    }
    else if (++silentFrames > 15)  // 1秒ほど無音なら表示を消す
    {
        frequency = 0.0;
        targetCents = 0.0;
    }
}

void TunerPanel::onFrame (double nowMs)
{
    // 音程の解析: 約 15 Hz (67 ms ごと)。毎フレーム呼ぶと CPU 無駄遣いになるため経過時間で抑える
    if (nowMs - lastAnalyseMs >= 67.0)
    {
        lastAnalyseMs = nowMs;
        analyse();
    }

    // 表示位置を目標へ近づける: 経過時間ベース (30 Hz のときと同じ速さ。tau ≈ 65 ms)
    const double dtMs = nowMs - lastFrameMs;
    lastFrameMs = nowMs;
    if (dtMs > 0.0 && dtMs < 200.0)
    {
        const double alpha = 1.0 - std::exp (-dtMs / 65.0);
        shownCents += (targetCents - shownCents) * alpha;
    }

    // 針が止まっていて、音も変わっていなければ描き直さない (毎フレーム描くと、CPU で描く画面では重いため)
    if (juce::exactlyEqual (frequency, paintedFrequency) && std::abs (shownCents - paintedCents) < 0.01)
        return;

    paintedFrequency = frequency;
    paintedCents = shownCents;
    repaint();
}

#if JUCE_DEBUG
void TunerPanel::setTestFrequency (double hz)
{
    vblank = nullptr;   // 開発用: VBlank を止めてテスト周波数を固定する
    frequency = hz;
    const auto midi = 69.0 + 12.0 * std::log2 (frequency / 440.0);
    targetCents = shownCents = (midi - std::round (midi)) * 100.0;
}
#endif

void TunerPanel::paint (juce::Graphics& g)
{
    const auto panel = findColour (ThemeColourIds::panel);
    const auto border = findColour (ThemeColourIds::border);
    const auto text = findColour (juce::Label::textColourId);
    const auto muted = findColour (ThemeColourIds::textMuted);
    const auto accent = findColour (ThemeColourIds::accent);
    const auto good = findColour (ThemeColourIds::good);

    const bool hasNote = frequency > 0.0;
    const bool inTune = hasNote && std::abs (targetCents) < inTuneCents;
    const bool flat = hasNote && targetCents <= -inTuneCents;
    const bool sharp = hasNote && targetCents >= inTuneCents;

    // ---- カード ----
    auto bounds = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (panel);
    g.fillRoundedRectangle (bounds, (float) DesignTokens::Radius::lg);
    g.setColour (findColour (ThemeColourIds::cardBorder));
    g.drawRoundedRectangle (bounds, (float) DesignTokens::Radius::lg, 1.0f);

    auto area = getLocalBounds().reduced (DesignTokens::Space::xl, DesignTokens::Space::lg);
    area.removeFromTop (DesignTokens::Size::controlSmall);      // 左上の閉じるボタンの分 (「チューナー」の文字は出さない。作者の指示)

    // ---- 音名と、低い／高いの矢印 ----
    auto noteRow = area.removeFromTop (92);
    auto flatArea = noteRow.removeFromLeft (112);
    auto sharpArea = noteRow.removeFromRight (112);

    const auto drawArrow = [&] (juce::Rectangle<int> r, bool pointsRight, bool on, const juce::String& label)
    {
        auto tri = r.withSizeKeepingCentre (24, 28).toFloat().translated (0.0f, -8.0f);
        juce::Path p;
        if (pointsRight) p.addTriangle (tri.getTopLeft(), tri.getBottomLeft(), { tri.getRight(), tri.getCentreY() });
        else             p.addTriangle (tri.getTopRight(), tri.getBottomRight(), { tri.getX(), tri.getCentreY() });
        g.setColour (on ? accent : border);
        g.fillPath (p);
        g.setColour (on ? text : muted);
        g.setFont (font (DesignTokens::FontSize::caption));
        g.drawText (label, r.withTop (juce::roundToInt (tri.getBottom()) + DesignTokens::Space::xs).withHeight (20), juce::Justification::centredTop);
    };
    // 低いときは右向き (上げる)、高いときは左向き (下げる) の矢印が点く
    drawArrow (flatArea, true, flat, "低い (締める)"_jp);
    drawArrow (sharpArea, false, sharp, "高い (緩める)"_jp);

    static const char* noteNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (hasNote)
    {
        const auto midi = (int) std::round (69.0 + 12.0 * std::log2 (frequency / 440.0));
        g.setColour (inTune ? good : text);
        g.setFont (font (DesignTokens::FontSize::tuner, juce::Font::bold));
        g.drawText (noteNames[((midi % 12) + 12) % 12], noteRow, juce::Justification::centred);
        // 「〇弦」は出さない (作者の指示)
    }
    else
    {
        g.setColour (muted);
        g.setFont (font (DesignTokens::FontSize::body));
        g.drawText ("弦を1本鳴らしてください"_jp, noteRow, juce::Justification::centred);
    }

    // ---- 左右のゲージ ----
    area.removeFromTop (DesignTokens::Space::md);
    auto gauge = area.removeFromTop (44);
    const int count = segmentsPerSide * 2 + 1;
    const auto gap = 4.0f;
    const auto segmentWidth = ((float) gauge.getWidth() - gap * (float) (count - 1)) / (float) count;
    const auto position = juce::jlimit (-rangeCents, rangeCents, shownCents);
    const auto litIndex = juce::roundToInt (position / (rangeCents / segmentsPerSide));   // -10〜+10

    for (int i = -segmentsPerSide; i <= segmentsPerSide; ++i)
    {
        const auto x = (float) gauge.getX() + (float) (i + segmentsPerSide) * (segmentWidth + gap);
        const bool centre = i == 0;
        const auto height = centre ? (float) gauge.getHeight() : (float) gauge.getHeight() * (0.55f + 0.03f * (float) (segmentsPerSide - std::abs (i)));
        auto segment = juce::Rectangle<float> (x, (float) gauge.getCentreY() - height * 0.5f, segmentWidth, height);

        // 中央から今の位置までを点ける (どちらにどれだけずれているかが、長さで分かる)
        const bool lit = hasNote && ((litIndex > 0 && i > 0 && i <= litIndex) || (litIndex < 0 && i < 0 && i >= litIndex) || (centre && inTune));
        juce::Colour colour = border;
        if (lit)
            colour = centre ? good : accent.withAlpha (i == litIndex ? 1.0f : 0.55f);

        g.setColour (colour);
        g.fillRoundedRectangle (segment, 2.5f);

        if (centre)
        {
            g.setColour (inTune ? good : muted);
            g.drawRoundedRectangle (segment.expanded (2.0f), 3.0f, 1.5f);   // 中央は枠でも示す
        }
    }

    // ---- 数値 ----
    area.removeFromTop (8);
    auto info = area.removeFromTop (DesignTokens::Size::controlSmall);
    g.setFont (font (DesignTokens::FontSize::label));
    g.setColour (muted);
    g.drawText ("-50", info, juce::Justification::centredLeft);
    g.drawText ("+50", info, juce::Justification::centredRight);

    if (hasNote)
    {
        g.setColour (inTune ? good : text);
        // セントと Hz は数字の幅がそろった文字で (値が変わっても横に揺れない)
        g.setFont (AppLookAndFeel::scaled (AppLookAndFeel::numericFont (DesignTokens::FontSize::body, inTune ? juce::Font::bold : juce::Font::plain)));
        const auto cents = juce::roundToInt (targetCents);
        g.drawText ((inTune ? "OK   "_jp : juce::String()) + (cents > 0 ? "+" : "") + juce::String (cents) + " cent   "
                        + juce::String (frequency, 1) + " Hz",
                    info, juce::Justification::centred);
    }
}

void TunerPanel::resized()
{
    closeButton.setBounds (8, 8, BackButton::size, BackButton::size);   // ウィンドウの左上 (作者の指示)
}
