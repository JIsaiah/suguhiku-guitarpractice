#include "Icons.h"
#include "../Theme/Palette.h"   // ThemeColourIds (アクセントの色)
#include <BinaryData.h>
#include <map>

namespace
{
    // 読み込んだ SVG (1つのファイルにつき1回だけ読む)
    struct LoadedIcon
    {
        std::unique_ptr<juce::Drawable> drawable;
        juce::Rectangle<float> area;   // 描く範囲 (SVG の viewBox。形の座標はこの範囲で書かれている)
    };

    const LoadedIcon* findIcon (const char* fileName)
    {
        static std::map<juce::String, LoadedIcon> cache;

        if (auto it = cache.find (fileName); it != cache.end())
            return it->second.drawable != nullptr ? &it->second : nullptr;

        auto& loaded = cache[fileName];

        for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
        {
            const auto* name = BinaryData::namedResourceList[i];
            if (juce::String (BinaryData::getNamedResourceOriginalFilename (name)) != fileName)
                continue;

            int size = 0;
            const auto* data = BinaryData::getNamedResource (name, size);
            const auto xml = juce::XmlDocument::parse (juce::String::fromUTF8 (data, size));
            if (xml == nullptr)
                break;

            loaded.drawable = juce::Drawable::createFromSVG (*xml);

            // 範囲は形の外枠ではなく、SVG の viewBox で決める
            // (外枠で決めると、形の無い大きな四角 (fill: none) を含むアイコンが小さくなるため。
            //  width・height (800px) は使わない。形の座標は viewBox (0〜24 など) のままで読み込まれる)
            const auto viewBox = juce::StringArray::fromTokens (xml->getStringAttribute ("viewBox"), " ,", {});
            if (viewBox.size() == 4)
                loaded.area = { viewBox[0].getFloatValue(), viewBox[1].getFloatValue(),
                                viewBox[2].getFloatValue(), viewBox[3].getFloatValue() };
            else if (loaded.drawable != nullptr)
                loaded.area = loaded.drawable->getDrawableBounds();
            break;
        }

        return loaded.drawable != nullptr ? &loaded : nullptr;
    }
}

namespace
{
    // アイコンの色を、テーマの色に塗り替える (ライト・ダークの両方で見えるように)。
    // アイコンごとに元の色が違う (黒、紺 #1C274C、濃い灰 #292D32 …) ので、色の名前ではなく明るさで決める:
    //   暗い色 → テーマの文字の色、明るい色 (並び替えの向きのアイコンの薄い側など) → それを薄くしたもの
    juce::Colour tintFor (juce::Colour original, juce::Colour colour)
    {
        if (original.isTransparent())
            return original;
        return original.getPerceivedBrightness() < 0.5f ? colour.withMultipliedAlpha (original.getFloatAlpha())
                                                        : colour.withMultipliedAlpha (0.25f * original.getFloatAlpha());
    }

    void tint (juce::Drawable& drawable, juce::Colour colour)
    {
        if (auto* shape = dynamic_cast<juce::DrawableShape*> (&drawable))
        {
            if (auto fill = shape->getFill(); fill.isColour())
                shape->setFill (tintFor (fill.colour, colour));
            if (auto stroke = shape->getStrokeFill(); stroke.isColour())
                shape->setStrokeFill (tintFor (stroke.colour, colour));
        }

        for (auto* child : drawable.getChildren())
            if (auto* d = dynamic_cast<juce::Drawable*> (child))
                tint (*d, colour);
    }
}

void Icons::draw (juce::Graphics& g, const char* fileName, juce::Rectangle<float> area, juce::Colour colour)
{
    const auto* icon = findIcon (fileName);
    if (icon == nullptr || area.isEmpty() || icon->area.isEmpty())
        return;

    // 色を塗り替えた複製を描く。複製は、アイコンと色ごとに1度だけ作って使い回す
    // (前は描くたびに作っていた。一覧の見出しなどは、アニメーションの1コマごとに描き直すので重かった)
    static std::map<std::pair<juce::String, juce::uint32>, std::unique_ptr<juce::Drawable>> tinted;
    auto& copy = tinted[{ juce::String (fileName), colour.getARGB() }];
    if (copy == nullptr)
    {
        copy = icon->drawable->createCopy();
        tint (*copy, colour);
        copy->setTransform ({});   // 形の座標 (viewBox) から、そのまま area へ
    }

    const auto transform = juce::RectanglePlacement (juce::RectanglePlacement::centred).getTransformToFit (icon->area, area);
    copy->draw (g, 1.0f, transform);
}

//==============================================================================
void IconButton::setIcon (const char* iconFile)
{
    // 同じアイコンなら描き直さない (再生ボタンは 1秒に30回呼ばれるため)
    if (icon == iconFile)
        return;

    icon = iconFile;
    repaint();
}

juce::Image Icons::renderAppIcon (int size, juce::Colour accent)
{
    juce::Image image (juce::Image::ARGB, size, size, true);
    juce::Graphics g (image);
    const auto bounds = juce::Rectangle<float> ((float) size, (float) size);

    g.setColour (accent);   // テーマのアクセントの色 (作者の指示)
    g.fillRoundedRectangle (bounds.reduced ((float) size * 0.04f), (float) size * 0.2f);
    draw (g, appLogo, bounds.reduced ((float) size * 0.18f), juce::Colours::white);
    return image;
}

void IconButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto& lf = getLookAndFeel();
    auto colour = findColour (getToggleState() ? textColourOnId : textColourOffId);

    if (frameless)
    {
        // 枠なし: アイコンの色だけで、マウスを乗せた・押した・オン (チューナーを開いている間など) を示す。
        // オンの文字の色 (textColourOnId) は、アクセントの塗りの上に置く白なので、枠なしでは使わない
        colour = findColour (textColourOffId);
        if (getToggleState() || (isEnabled() && (highlighted || down)))
            colour = findColour (ThemeColourIds::accent);
        if (down)
            colour = colour.darker (0.2f);
    }
    else
    {
        const auto background = findColour (getToggleState() ? buttonOnColourId : buttonColourId);
        lf.drawButtonBackground (g, *this, background, highlighted, down);
    }

    if (! isEnabled())
        colour = colour.withMultipliedAlpha (0.5f);

    const auto label = getButtonText();
    const auto font = lf.getTextButtonFont (*this, getHeight());
    const auto wanted = iconPixels > 0.0f ? iconPixels : (float) getHeight() * iconScale;
    const auto iconSize = icon != nullptr ? juce::jmin (wanted, (float) getWidth() - 8.0f) : 0.0f;

    float textWidth = 0.0f;
    if (label.isNotEmpty())
    {
        juce::GlyphArrangement glyphs;
        glyphs.addLineOfText (font, label, 0.0f, 0.0f);
        textWidth = glyphs.getBoundingBox (0, -1, true).getWidth();
    }

    // アイコンと文字をひとかたまりにして、真ん中に置く
    const auto gap = icon != nullptr && label.isNotEmpty() ? 4.0f : 0.0f;
    const auto total = juce::jmin ((float) getWidth() - 6.0f, iconSize + gap + textWidth);
    auto area = getLocalBounds().toFloat().withSizeKeepingCentre (total, (float) getHeight());

    const auto iconArea = [&] { return (iconAfterText ? area.removeFromRight (iconSize) : area.removeFromLeft (iconSize))
                                           .withSizeKeepingCentre (iconSize, iconSize); };

    if (icon != nullptr)
    {
        const auto drawArea = iconArea();
        Icons::draw (g, icon, drawArea.withSizeKeepingCentre (drawArea.getWidth() * iconZoom, drawArea.getHeight() * iconZoom), colour);
        if (iconAfterText) area.removeFromRight (gap); else area.removeFromLeft (gap);
    }

    if (label.isNotEmpty())
    {
        g.setColour (colour);
        g.setFont (font);
        g.drawText (label, area, juce::Justification::centred, true);
    }

    if (marked)
    {
        g.setColour (findColour (ThemeColourIds::accent));
        g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ (float) getWidth() - 9.0f, 9.0f }));
    }
}
