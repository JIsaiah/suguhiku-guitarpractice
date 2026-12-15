#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../Theme/Palette.h"

// 色の輪 (カラーホイール)。設定の「詳細設定」の色を選ぶ (作者の指示: ドラッグしながら、その色をすぐ画面に反映する)
//   左: 色の輪。角度が色合い (色相)、真ん中からの距離があざやかさ (彩度)
//   右: 明るさのバー (上が明るい)
// ドラッグの間も onChange を呼ぶ (アプリ全体の色の塗り直しは重いので、0.04 秒に1回まで。離したときは必ず呼ぶ)
class ColourWheel final : public juce::Component
{
public:
    explicit ColourWheel (juce::Colour initial)
    {
        initial.getHSB (hue, saturation, brightness);
        setSize (260, 220);
    }

    std::function<void (juce::Colour)> onChange;

    juce::Colour getColour() const { return juce::Colour::fromHSV (hue, saturation, brightness, 1.0f); }

    void paint (juce::Graphics& g) override
    {
        const auto disc = getDiscArea();
        if (discImage.isNull() || discImage.getWidth() != (int) disc.getWidth() || ! juce::approximatelyEqual (imageBrightness, brightness))
            renderDisc ((int) disc.getWidth());

        g.drawImageAt (discImage, (int) disc.getX(), (int) disc.getY());
        g.setColour (findColour (ThemeColourIds::border));
        g.drawEllipse (disc.reduced (0.5f), 1.0f);

        // 今の色の印 (白い輪と黒い輪の二重。どの色の上でも見える)
        const auto angle = hue * juce::MathConstants<float>::twoPi;
        const auto radius = saturation * disc.getWidth() * 0.5f;
        const juce::Point<float> p { disc.getCentreX() + std::sin (angle) * radius, disc.getCentreY() - std::cos (angle) * radius };
        drawMarker (g, p);

        // 明るさのバー
        const auto bar = getBarArea();
        juce::ColourGradient gradient (juce::Colour::fromHSV (hue, saturation, 1.0f, 1.0f), bar.getX(), bar.getY(),
                                       juce::Colours::black, bar.getX(), bar.getBottom(), false);
        g.setGradientFill (gradient);
        g.fillRoundedRectangle (bar, 6.0f);
        g.setColour (findColour (ThemeColourIds::border));
        g.drawRoundedRectangle (bar.reduced (0.5f), 6.0f, 1.0f);
        drawMarker (g, { bar.getCentreX(), bar.getBottom() - brightness * bar.getHeight() });
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = getBarArea().expanded (8.0f, 4.0f).contains (e.position) ? Part::bar : Part::disc;
        update (e.position, false);
    }

    void mouseDrag (const juce::MouseEvent& e) override { update (e.position, false); }
    void mouseUp (const juce::MouseEvent& e) override   { update (e.position, true); }

private:
    enum class Part { disc, bar };

    juce::Rectangle<float> getDiscArea() const
    {
        const auto size = (float) juce::jmin (getHeight() - 16, getWidth() - 70);
        return { 8.0f, 8.0f, size, size };
    }

    juce::Rectangle<float> getBarArea() const
    {
        const auto disc = getDiscArea();
        return { disc.getRight() + 24.0f, disc.getY(), 22.0f, disc.getHeight() };
    }

    void update (juce::Point<float> position, bool finished)
    {
        if (dragging == Part::bar)
        {
            const auto bar = getBarArea();
            brightness = juce::jlimit (0.0f, 1.0f, (bar.getBottom() - position.y) / bar.getHeight());
        }
        else
        {
            const auto disc = getDiscArea();
            const auto offset = position - disc.getCentre();
            const auto radius = disc.getWidth() * 0.5f;
            saturation = juce::jlimit (0.0f, 1.0f, offset.getDistanceFromOrigin() / radius);
            auto angle = std::atan2 (offset.x, -offset.y);   // 上が 0、時計回り
            if (angle < 0.0f)
                angle += juce::MathConstants<float>::twoPi;
            hue = angle / juce::MathConstants<float>::twoPi;

            // 真っ黒 (明るさ 0) のまま輪を触っても色が見えないので、明るさを上げる
            if (brightness < 0.05f)
                brightness = 1.0f;
        }

        repaint();

        // アプリ全体を塗り直すのは重いので、ドラッグの間は 0.04 秒に1回まで。離したときは必ず知らせる
        const auto now = juce::Time::getMillisecondCounterHiRes();
        if (finished || now - lastNotifiedMs >= 40.0)
        {
            lastNotifiedMs = now;
            if (onChange != nullptr)
                onChange (getColour());
        }
    }

    void renderDisc (int size)
    {
        // 色の輪の画像。明るさが変わったときだけ作り直す
        discImage = juce::Image (juce::Image::ARGB, size, size, true);
        imageBrightness = brightness;
        const auto r = (float) size * 0.5f;
        juce::Image::BitmapData pixels (discImage, juce::Image::BitmapData::writeOnly);

        for (int y = 0; y < size; ++y)
        {
            for (int x = 0; x < size; ++x)
            {
                const auto dx = (float) x + 0.5f - r, dy = (float) y + 0.5f - r;
                const auto distance = std::sqrt (dx * dx + dy * dy);
                if (distance > r)
                    continue;

                auto angle = std::atan2 (dx, -dy);
                if (angle < 0.0f)
                    angle += juce::MathConstants<float>::twoPi;

                const auto alpha = juce::jlimit (0.0f, 1.0f, r - distance);   // 縁をなめらかに
                pixels.setPixelColour (x, y, juce::Colour::fromHSV (angle / juce::MathConstants<float>::twoPi,
                                                                    distance / r, brightness, alpha));
            }
        }
    }

    static void drawMarker (juce::Graphics& g, juce::Point<float> p)
    {
        const auto ring = juce::Rectangle<float> (14.0f, 14.0f).withCentre (p);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.drawEllipse (ring.expanded (1.0f), 1.0f);
        g.setColour (juce::Colours::white);
        g.drawEllipse (ring, 2.0f);
    }

    float hue = 0.0f, saturation = 0.0f, brightness = 1.0f;
    juce::Image discImage;
    float imageBrightness = -1.0f;
    Part dragging = Part::disc;
    double lastNotifiedMs = 0.0;
};
