#include "VinylSkin.h"
#include "PultData.h"
#include "PbI18n.h"
#include "DesignSystem.h"
#include "AluLookAndFeel.h"   // ds::alu::upper (Umlaute sicher gross)

using namespace juce;

namespace vskin
{
    //==============================================================================
    // Ressourcen

    /** Schriften, Texturen und zwischengespeicherte Bilder. Lebt, solange ein PbLookAndFeel (also ein Editor) lebt. */
    struct PultAssets
    {
        PultAssets()
        {
            title = Typeface::createSystemTypefaceFor (PultData::ArchivoExtraBold_ttf, (size_t) PultData::ArchivoExtraBold_ttfSize);
            label = Typeface::createSystemTypefaceFor (PultData::ArchivoNarrowBold_ttf, (size_t) PultData::ArchivoNarrowBold_ttfSize);
            mono  = Typeface::createSystemTypefaceFor (PultData::ShareTechMonoRegular_ttf, (size_t) PultData::ShareTechMonoRegular_ttfSize);
            lack    = ImageFileFormat::loadFrom (PultData::lacksanft_png, (size_t) PultData::lacksanft_pngSize);
            brushed = ImageFileFormat::loadFrom (PultData::brushed_png, (size_t) PultData::brushed_pngSize);
            grain   = ImageFileFormat::loadFrom (PultData::grain_png, (size_t) PultData::grain_pngSize);
            instance = this;
        }

        ~PultAssets() { if (instance == this) instance = nullptr; }

        Typeface::Ptr title, label, mono;
        Image lack, brushed, grain;
        std::map<int, Image> knobReflection;   // Schlüssel: klein/groß und Skalierung
        static inline PultAssets* instance = nullptr;
    };

    namespace
    {
        /** Beschriftung: Schlüssel bzw. Text übersetzen (PB Kit, unbekannte Texte bleiben), in Großbuchstaben. */
        String ui (const String& keyOrText) { return ds::alu::upper (pb::tr (keyOrText)); }

        PultAssets& assets()
        {
            if (PultAssets::instance == nullptr)
            {
                // Nur ohne Editor (z.B. Werkzeuge): einmal anlegen und halten.
                static SharedResourcePointer<PultAssets> fallback;
            }
            return *PultAssets::instance;
        }

        Colour rgba (int r, int g, int b, float a)  { return Colour ((uint8) r, (uint8) g, (uint8) b, a); }
        Colour hex (uint32 argb)                     { return Colour (argb); }
        const Colour black = Colours::black, white = Colours::white;

        float physicalScale (Graphics& g)
        {
            return jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        }

        //------------------------------------------------------------------------------
        /** Einkanaliger Box-Blur (drei Durchgänge ~ Gauß mit sigma). */
        void blurAlpha (Image& img, float sigma)
        {
            if (sigma < 0.35f)
                return;

            // Boxbreiten für drei Durchgänge (Kovesi)
            const float wIdeal = std::sqrt (12.0f * sigma * sigma / 3.0f + 1.0f);
            int wl = (int) std::floor (wIdeal);
            if (wl % 2 == 0) --wl;
            const int wu = wl + 2;
            const float mIdeal = (12.0f * sigma * sigma - 3.0f * (float) (wl * wl) - 12.0f * (float) wl - 9.0f) / (-4.0f * (float) wl - 4.0f);
            const int m = roundToInt (mIdeal);

            Image::BitmapData bd (img, Image::BitmapData::readWrite);
            const int w = bd.width, h = bd.height;
            std::vector<float> buf ((size_t) jmax (w, h)), out ((size_t) jmax (w, h));

            auto boxPass = [&] (int n, int radius)
            {
                const float inv = 1.0f / (float) (2 * radius + 1);
                float acc = 0.0f;
                for (int i = -radius; i <= radius; ++i)
                    acc += (i >= 0 && i < n) ? buf[(size_t) i] : 0.0f;
                for (int i = 0; i < n; ++i)
                {
                    out[(size_t) i] = acc * inv;
                    const int add = i + radius + 1, sub = i - radius;
                    acc += (add < n ? buf[(size_t) add] : 0.0f) - (sub >= 0 ? buf[(size_t) sub] : 0.0f);
                }
                std::copy (out.begin(), out.begin() + n, buf.begin());
            };

            for (int pass = 0; pass < 3; ++pass)
            {
                const int radius = ((pass < m ? wl : wu) - 1) / 2;
                if (radius <= 0)
                    continue;

                for (int y = 0; y < h; ++y)
                {
                    for (int x = 0; x < w; ++x) buf[(size_t) x] = *bd.getPixelPointer (x, y);
                    boxPass (w, radius);
                    for (int x = 0; x < w; ++x) *bd.getPixelPointer (x, y) = (uint8) jlimit (0, 255, roundToInt (buf[(size_t) x]));
                }
                for (int x = 0; x < w; ++x)
                {
                    for (int y = 0; y < h; ++y) buf[(size_t) y] = *bd.getPixelPointer (x, y);
                    boxPass (h, radius);
                    for (int y = 0; y < h; ++y) *bd.getPixelPointer (x, y) = (uint8) jlimit (0, 255, roundToInt (buf[(size_t) y]));
                }
            }
        }

        /** Füllt die Form weichgezeichnet (CSS blur: sigma = blur / 2). */
        void blurredFill (Graphics& g, const Path& path, Colour colour, float blur)
        {
            if (colour.isTransparent())
                return;
            if (blur <= 0.01f)
            {
                g.setColour (colour);
                g.fillPath (path);
                return;
            }

            const float s = physicalScale (g);
            auto area = path.getBounds().expanded (blur * 1.6f + 2.0f).getIntersection (g.getClipBounds().toFloat().expanded (blur * 2.0f + 2.0f));
            if (area.isEmpty())
                return;
            area = area.getSmallestIntegerContainer().toFloat();

            const int w = jmax (1, (int) std::ceil (area.getWidth() * s)), h = jmax (1, (int) std::ceil (area.getHeight() * s));
            Image img (Image::SingleChannel, w, h, true, SoftwareImageType());
            {
                Graphics g2 (img);
                g2.setColour (white);
                g2.fillPath (path, AffineTransform::translation (-area.getX(), -area.getY()).scaled (s));
            }
            blurAlpha (img, blur * 0.5f * s);
            g.setColour (colour);
            g.drawImageTransformed (img, AffineTransform::scale (1.0f / s).translated (area.getX(), area.getY()), true);
        }

        /** Ring zwischen zwei Kreisen. */
        Path annulus (Point<float> c, float r0, float r1)
        {
            Path p;
            p.addEllipse (c.x - r1, c.y - r1, r1 * 2.0f, r1 * 2.0f);
            p.addEllipse (c.x - r0, c.y - r0, r0 * 2.0f, r0 * 2.0f);
            p.setUsingNonZeroWinding (false);
            return p;
        }

        void circleShadow (Graphics& g, Point<float> c, float r, float dx, float dy, float blur, float spread, Colour col)
        {
            blurredFill (g, circle (c.translated (dx, dy), r + spread), col, blur);
        }

        /** Füllt eine Fläche außerhalb eines Kreises nicht (CSS: Außenschatten nur außerhalb der Form). */
        struct ExcludeCircle
        {
            ExcludeCircle (Graphics& gr, Point<float> c, float r) : g (gr)
            {
                g.saveState();
                Path p;
                p.addRectangle (g.getClipBounds().toFloat().expanded (4.0f));
                p.addEllipse (c.x - r, c.y - r, r * 2.0f, r * 2.0f);
                p.setUsingNonZeroWinding (false);
                g.reduceClipRegion (p);
            }
            ~ExcludeCircle() { g.restoreState(); }
            Graphics& g;
        };

        //------------------------------------------------------------------------------
        // Pixel-Shader (für Rändel, Teller, Rillen, Kegelverläufe): f (x, y) in Einheiten -> Farbe (nicht vormultipliziert)

        template <typename F>
        Image shade (Rectangle<float> area, float scale, int ss, F&& f)
        {
            const int w = jmax (1, (int) std::ceil (area.getWidth() * scale)), h = jmax (1, (int) std::ceil (area.getHeight() * scale));
            Image img (Image::ARGB, w, h, true, SoftwareImageType());
            Image::BitmapData bd (img, Image::BitmapData::writeOnly);
            const float inv = 1.0f / (scale * (float) ss);
            const float norm = 1.0f / (float) (ss * ss);

            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    float r = 0, gg = 0, b = 0, a = 0;
                    for (int sy = 0; sy < ss; ++sy)
                        for (int sx = 0; sx < ss; ++sx)
                        {
                            const float ux = area.getX() + ((float) (x * ss + sx) + 0.5f) * inv;
                            const float uy = area.getY() + ((float) (y * ss + sy) + 0.5f) * inv;
                            const Colour c = f (ux, uy);
                            const float ca = c.getFloatAlpha();
                            r += c.getFloatRed() * ca; gg += c.getFloatGreen() * ca; b += c.getFloatBlue() * ca; a += ca;
                        }
                    r *= norm; gg *= norm; b *= norm; a *= norm;
                    auto* p = (PixelARGB*) bd.getPixelPointer (x, y);
                    p->setARGB ((uint8) roundToInt (a * 255.0f), (uint8) roundToInt (r * 255.0f), (uint8) roundToInt (gg * 255.0f), (uint8) roundToInt (b * 255.0f));
                }
            }
            return img;
        }

        void drawShaded (Graphics& g, const Image& img, Rectangle<float> area, float scale)
        {
            g.drawImageTransformed (img, AffineTransform::scale (1.0f / scale).translated (area.getX(), area.getY()));
        }

        /** CSS-Winkel (0 = oben, im Uhrzeigersinn) des Punkts p um c, in Grad 0..360. */
        float cssAngle (Point<float> c, float x, float y)
        {
            float a = radiansToDegrees (std::atan2 (x - c.x, -(y - c.y)));
            return a < 0.0f ? a + 360.0f : a;
        }

        float coverage (float edgeDistance)   // > 0 innen
        {
            return jlimit (0.0f, 1.0f, edgeDistance + 0.5f);
        }

        /** Farbe einer Verlaufsliste an Position t (Stopps sortiert). */
        Colour lerpStops (const std::vector<std::pair<float, Colour>>& stops, float t)
        {
            if (t <= stops.front().first) return stops.front().second;
            for (size_t i = 1; i < stops.size(); ++i)
                if (t <= stops[i].first)
                {
                    const float span = stops[i].first - stops[i - 1].first;
                    const float k = span > 0.0f ? (t - stops[i - 1].first) / span : 1.0f;
                    return stops[i - 1].second.interpolatedWith (stops[i].second, k);
                }
            return stops.back().second;
        }

        ColourGradient radialGradient (Point<float> c, float radius, const std::vector<std::pair<float, Colour>>& stops)
        {
            ColourGradient cg;
            cg.isRadial = true;
            cg.point1 = c;
            cg.point2 = c.translated (radius, 0.0f);
            for (auto& s : stops)
                cg.addColour (jlimit (0.0, 1.0, (double) s.first), s.second);
            return cg;
        }

        GlyphArrangement layoutGlyphs (const String& s, const TextStyle& st)
        {
            GlyphArrangement ga;
            ga.addLineOfText (st.font, s, 0.0f, 0.0f);
            const int n = ga.getNumGlyphs();
            if (st.tracking != 0.0f)
                for (int i = 1; i < n; ++i)
                    ga.moveRangeOfGlyphs (i, n - i, st.tracking, 0.0f);
            return ga;
        }

        float glyphWidth (const GlyphArrangement& ga, const TextStyle& st)
        {
            const int n = ga.getNumGlyphs();
            return n > 0 ? ga.getGlyph (n - 1).getRight() + st.tracking : 0.0f;
        }

        Font makeFont (Typeface::Ptr tf, float px)
        {
            return Font (FontOptions (tf).withPointHeight (px));
        }

        /** Text mit weichem Leuchten (text-shadow mit blur). */
        void drawGlowText (Graphics& g, const GlyphArrangement& ga, AffineTransform t, Colour colour, float blur)
        {
            Path p;
            ga.createPath (p);
            p.applyTransform (t);
            blurredFill (g, p, colour, blur);
        }
    }

    //==============================================================================
    Font titleFont (float px) { return makeFont (assets().title, px); }
    Font labelFont (float px) { return makeFont (assets().label, px); }
    Font monoFont (float px)  { return makeFont (assets().mono, px); }

    const Image& texture (Tex t)
    {
        auto& a = assets();
        return t == Tex::lack ? a.lack : t == Tex::brushed ? a.brushed : a.grain;
    }

    TextStyle TextStyle::withAlpha (float a) const
    {
        auto t = *this;
        t.colour = colour.withMultipliedAlpha (a);
        t.shadowDown = shadowDown.withMultipliedAlpha (a);
        t.shadowUp = shadowUp.withMultipliedAlpha (a);
        return t;
    }

    namespace styles
    {
        TextStyle eng()       { return { labelFont (11.0f), 0.99f, hex (0xff262522), white.withAlpha (0.6f), black.withAlpha (0.15f) }; }
        TextStyle engSmall()  { return { labelFont (10.0f), 0.7f, hex (0xff262522), white.withAlpha (0.6f), black.withAlpha (0.15f) }; }
        TextStyle value()     { return { monoFont (10.5f), 0.0f, hex (0xff3f3c35), white.withAlpha (0.5f), Colours::transparentBlack }; }
        TextStyle toggle (bool active) { return { labelFont (10.0f), 0.8f, hex (active ? 0xff9a4a00 : 0xff3f3c35), white.withAlpha (0.55f), Colours::transparentBlack }; }
        TextStyle title()     { return { titleFont (21.0f), 2.94f, hex (0xff1f1e1c), white.withAlpha (0.55f), Colours::transparentBlack }; }
    }

    float textWidth (const String& s, const TextStyle& st)
    {
        return glyphWidth (layoutGlyphs (s, st), st);
    }

    void drawText (Graphics& g, const String& s, const TextStyle& st, Rectangle<float> box, Justification j, float maxWidth)
    {
        if (s.isEmpty() || st.colour.isTransparent())
            return;

        auto ga = layoutGlyphs (s, st);
        float w = glyphWidth (ga, st);
        float squeeze = 1.0f;

        // Zu breit für den Platz (lange Beschriftung, Deutsch): erst enger setzen, dann schmaler
        if (maxWidth > 0.0f && w > maxWidth)
        {
            const int gaps = jmax (1, s.length() - 1);
            auto tight = st;
            tight.tracking = jmax (0.0f, st.tracking - (w - maxWidth) / (float) gaps);
            ga = layoutGlyphs (s, tight);
            w = glyphWidth (ga, tight);
            if (w > maxWidth)
            {
                squeeze = jmax (0.8f, maxWidth / w);
                w *= squeeze;
            }
        }

        const auto hf = j.getOnlyHorizontalFlags();
        const float x = (hf & Justification::left) != 0 ? box.getX()
                      : (hf & Justification::right) != 0 ? box.getRight() - w
                      : box.getCentreX() - w * 0.5f;
        const float asc = st.font.getAscent(), desc = st.font.getDescent();
        const float base = box.getY() + (box.getHeight() - (asc + desc)) * 0.5f + asc;
        const auto t = AffineTransform::scale (squeeze, 1.0f).translated (x, base);

        if (! st.shadowDown.isTransparent()) { g.setColour (st.shadowDown); ga.draw (g, t.translated (0.0f, 1.0f)); }
        if (! st.shadowUp.isTransparent())   { g.setColour (st.shadowUp);   ga.draw (g, t.translated (0.0f, -0.5f)); }
        g.setColour (st.colour);
        ga.draw (g, t);
    }

    //==============================================================================
    Path roundRect (Rectangle<float> r, float radius)
    {
        Path p;
        p.addRoundedRectangle (r, jmax (0.0f, jmin (radius, r.getWidth() * 0.5f, r.getHeight() * 0.5f)));
        return p;
    }

    Path circle (Point<float> c, float r)
    {
        Path p;
        p.addEllipse (c.x - r, c.y - r, r * 2.0f, r * 2.0f);
        return p;
    }

    void boxShadow (Graphics& g, Rectangle<float> r, float radius, float dx, float dy, float blur, float spread, Colour c)
    {
        blurredFill (g, roundRect (r.expanded (spread).translated (dx, dy), radius + spread), c, blur);
    }

    void insetShadow (Graphics& g, Rectangle<float> r, float radius, float dx, float dy, float blur, float spread, Colour c)
    {
        g.saveState();
        g.reduceClipRegion (roundRect (r, radius));
        Path p;
        p.addRectangle (r.expanded (blur * 2.0f + std::abs (dx) + std::abs (dy) + spread + 4.0f));
        const auto hole = r.reduced (spread).translated (dx, dy);
        if (! hole.isEmpty())
            p.addRoundedRectangle (hole, jmax (0.0f, jmin (radius - spread, hole.getWidth() * 0.5f, hole.getHeight() * 0.5f)));
        p.setUsingNonZeroWinding (false);
        blurredFill (g, p, c, blur);
        g.restoreState();
    }

    void fillTexture (Graphics& g, const Path& p, Tex t, Point<float> origin, float opacity)
    {
        const auto& img = texture (t);
        if (! img.isValid())
            return;
        g.saveState();
        g.setFillType (FillType (img, AffineTransform::translation (origin)));
        g.setOpacity (opacity);
        g.fillPath (p);
        g.restoreState();
    }

    ColourGradient cssLinear (Rectangle<float> r, float angleDeg, const std::vector<std::pair<float, Colour>>& stops)
    {
        const float a = degreesToRadians (angleDeg);
        const float dx = std::sin (a), dy = -std::cos (a);
        const float len = std::abs (r.getWidth() * dx) + std::abs (r.getHeight() * dy);
        const auto c = r.getCentre();
        ColourGradient cg;
        cg.isRadial = false;
        cg.point1 = c - Point<float> (dx, dy) * (len * 0.5f);
        cg.point2 = c + Point<float> (dx, dy) * (len * 0.5f);
        for (auto& s : stops)
            cg.addColour (jlimit (0.0, 1.0, (double) s.first), s.second);
        return cg;
    }

    void fillRadial (Graphics& g, const Path& shape, Point<float> c, float rx, float ry, const std::vector<std::pair<float, Colour>>& stops)
    {
        if (rx <= 0.0f || ry <= 0.0f)
            return;
        g.saveState();
        g.reduceClipRegion (shape);
        const float k = ry / rx;
        g.addTransform (AffineTransform::scale (1.0f, k, c.x, c.y));
        g.setGradientFill (radialGradient (c, rx, stops));
        auto b = shape.getBounds();
        g.fillRect (Rectangle<float> (b.getX() - 2.0f, c.y + (b.getY() - c.y) / k - 2.0f, b.getWidth() + 4.0f, b.getHeight() / k + 4.0f));
        g.restoreState();
    }

    //==============================================================================
    // Statische Teile

    void drawHousing (Graphics& g, Rectangle<float> outer)
    {
        auto p = roundRect (outer, 12.0f);
        g.setGradientFill (cssLinear (outer, 180.0f, { { 0.0f, hex (0xff3a3935) }, { 0.6f, hex (0xff1e1d1b) }, { 1.0f, hex (0xff141312) } }));
        g.fillPath (p);
        fillTexture (g, p, Tex::grain, outer.getPosition());
        insetShadow (g, outer, 12.0f, 0.0f, 1.0f, 0.0f, 0.0f, white.withAlpha (0.18f));
        insetShadow (g, outer, 12.0f, 0.0f, -1.0f, 0.0f, 0.0f, black.withAlpha (0.6f));

        const auto face = outer.reduced (8.0f);
        g.setColour (white.withAlpha (0.08f));
        g.fillPath (roundRect (face.expanded (2.0f), 10.0f));
        g.setColour (hex (0xff0b0a09));
        g.fillPath (roundRect (face.expanded (1.0f), 9.0f));

        auto fp = roundRect (face, 8.0f);
        g.setGradientFill (cssLinear (face, 180.0f, { { 0.0f, hex (0xffeceae5) }, { 0.55f, hex (0xffe0ded8) }, { 1.0f, hex (0xffd5d3cc) } }));
        g.fillPath (fp);
        fillTexture (g, fp, Tex::lack, face.getPosition());
        fillRadial (g, fp, face.getRelativePoint (0.22f, 0.0f), face.getWidth() * 0.7f, face.getHeight() * 0.55f,
                    { { 0.0f, white.withAlpha (0.35f) }, { 0.7f, white.withAlpha (0.0f) } });
        fillRadial (g, fp, face.getBottomRight(), face.getWidth() * 0.5f, face.getHeight() * 0.35f,
                    { { 0.0f, rgba (70, 60, 40, 0.04f) }, { 0.7f, rgba (70, 60, 40, 0.0f) } });
        fillRadial (g, fp, face.getBottomLeft(), face.getWidth() * 0.6f, face.getHeight() * 0.4f,
                    { { 0.0f, rgba (70, 60, 40, 0.05f) }, { 0.7f, rgba (70, 60, 40, 0.0f) } });
        insetShadow (g, face, 8.0f, 0.0f, 2.0f, 0.0f, 0.0f, white.withAlpha (0.7f));
        insetShadow (g, face, 8.0f, 2.0f, 0.0f, 0.0f, 0.0f, white.withAlpha (0.35f));
        insetShadow (g, face, 8.0f, -2.0f, 0.0f, 0.0f, 0.0f, black.withAlpha (0.12f));
        insetShadow (g, face, 8.0f, 0.0f, -3.0f, 0.0f, 0.0f, black.withAlpha (0.22f));

        for (auto pt : { face.getTopLeft().translated (8.0f, 8.0f), face.getTopRight().translated (-20.0f, 8.0f),
                         face.getBottomLeft().translated (8.0f, -20.0f), face.getBottomRight().translated (-20.0f, -20.0f) })
            drawScrew (g, pt);
    }

    void drawScrew (Graphics& g, Point<float> tl)
    {
        const auto c = tl.translated (6.0f, 6.0f);
        g.setColour (white.withAlpha (0.35f));
        g.fillPath (annulus (c, 6.0f, 8.5f));
        g.setColour (black.withAlpha (0.28f));
        g.fillPath (annulus (c, 6.0f, 7.5f));

        const auto body = circle (c, 6.0f);
        const auto hc = tl.translated (12.0f * 0.38f, 12.0f * 0.32f);
        g.setGradientFill (radialGradient (hc, hc.getDistanceFrom (tl.translated (12.0f, 12.0f)),
                                           { { 0.0f, hex (0xfffbfaf7) }, { 0.45f, hex (0xffb5b3ad) }, { 0.85f, hex (0xff6f6d67) }, { 1.0f, hex (0xff6f6d67) } }));
        g.fillPath (body);
        g.saveState();
        g.reduceClipRegion (body);
        blurredFill (g, annulus (c.translated (0.0f, -1.0f), 6.0f, 12.0f), black.withAlpha (0.35f), 1.0f);
        g.restoreState();

        for (float deg : { 28.0f, 118.0f })
        {
            const auto rot = AffineTransform::rotation (degreesToRadians (deg), c.x, c.y);
            Path slot;
            slot.addRoundedRectangle (c.x - 4.0f, c.y - 1.0f, 8.0f, 2.0f, 1.0f);
            g.setColour (white.withAlpha (0.5f));
            g.fillPath (slot, rot.translated (0.0f, 1.0f));
            g.setColour (hex (0xff3a3833));
            g.fillPath (slot, rot);
        }
    }

    void drawLogo (Graphics& g, Point<float> tl)
    {
        const Rectangle<float> r (tl.x, tl.y, 40.0f, 40.0f);
        boxShadow (g, r, 6.0f, 2.0f, 4.0f, 5.0f, 0.0f, black.withAlpha (0.35f));
        boxShadow (g, r, 6.0f, 0.0f, 1.0f, 0.0f, 1.0f, white.withAlpha (0.45f));
        boxShadow (g, r, 6.0f, 0.0f, 0.0f, 0.0f, 1.0f, black);
        auto p = roundRect (r, 6.0f);
        g.setGradientFill (cssLinear (r, 160.0f, { { 0.0f, hex (0xff2a2927) }, { 1.0f, hex (0xff0e0e0d) } }));
        g.fillPath (p);
        fillTexture (g, p, Tex::grain, r.getPosition());
        insetShadow (g, r, 6.0f, 0.0f, 1.0f, 0.0f, 0.0f, white.withAlpha (0.18f));

        // Plattenscheibe mit Rillen und Glanz
        const auto c = r.getCentre();
        const float s = physicalScale (g);
        const auto area = Rectangle<float> (c.x - 14.0f, c.y - 14.0f, 28.0f, 28.0f);
        const std::vector<std::pair<float, Colour>> conic { { 0.0f, white.withAlpha (0.12f) }, { 30.0f, white.withAlpha (0.0f) }, { 180.0f, white.withAlpha (0.0f) },
                                                             { 210.0f, white.withAlpha (0.08f) }, { 240.0f, white.withAlpha (0.0f) }, { 360.0f, white.withAlpha (0.0f) } };
        auto img = shade (area, s, 2, [&] (float x, float y)
        {
            const float d = Point<float> (x, y).getDistanceFrom (c);
            if (d > 14.5f) return Colours::transparentBlack;
            Colour base = std::fmod (d, 2.0f) < 0.8f ? hex (0xff2e2e2c) : hex (0xff121211);
            float a = cssAngle (c, x, y) - 20.0f;
            if (a < 0.0f) a += 360.0f;
            base = base.overlaidWith (lerpStops (conic, a));
            return base.withMultipliedAlpha (coverage (14.0f - d));
        });
        drawShaded (g, img, area, s);

        g.setColour (hex (0xff121211));
        g.fillEllipse (c.x - 7.0f, c.y - 7.0f, 14.0f, 14.0f);
        const auto dot = Rectangle<float> (c.x - 5.0f, c.y - 5.0f, 10.0f, 10.0f);
        const auto hc = dot.getRelativePoint (0.4f, 0.35f);
        g.setGradientFill (radialGradient (hc, hc.getDistanceFrom (dot.getBottomRight()), { { 0.0f, hex (0xffffc864) }, { 1.0f, hex (0xffd4800e) } }));
        g.fillEllipse (dot);
    }

    void drawHSep (Graphics& g, float x, float y, float w)
    {
        g.setColour (black.withAlpha (0.28f)); g.fillRect (x, y, w, 1.0f);
        g.setColour (black.withAlpha (0.08f)); g.fillRect (x, y + 1.0f, w, 1.0f);
        g.setColour (white.withAlpha (0.6f));  g.fillRect (x, y + 2.0f, w, 1.0f);
    }

    void drawVSep (Graphics& g, float x, float y, float h)
    {
        g.setColour (black.withAlpha (0.28f)); g.fillRect (x, y, 1.0f, h);
        g.setColour (black.withAlpha (0.08f)); g.fillRect (x + 1.0f, y, 1.0f, h);
        g.setColour (white.withAlpha (0.6f));  g.fillRect (x + 2.0f, y, 1.0f, h);
    }

    void drawBracket (Graphics& g, float x, float y, float w, const String& text)
    {
        const auto st = styles::eng();
        const float tw = textWidth (text, st);
        const float tx = x + (w - tw) * 0.5f;
        const float l1 = tx - 8.0f, r0 = tx + tw + 8.0f;

        Path p;
        p.startNewSubPath (x + 0.75f, y + 12.0f);
        p.lineTo (x + 0.75f, y + 6.75f);
        p.lineTo (l1, y + 6.75f);
        p.startNewSubPath (r0, y + 6.75f);
        p.lineTo (x + w - 0.75f, y + 6.75f);
        p.lineTo (x + w - 0.75f, y + 12.0f);
        const PathStrokeType stroke (1.5f, PathStrokeType::mitered, PathStrokeType::butt);
        g.setColour (white.withAlpha (0.55f));
        g.strokePath (p, stroke, AffineTransform::translation (0.0f, 1.0f));
        g.setColour (hex (0xff46443e));
        g.strokePath (p, stroke);

        drawText (g, text, st, { tx, y + 0.5f, tw, 11.0f }, Justification::left);
    }

    void drawTurntableFrame (Graphics& g, Rectangle<float> r)
    {
        g.setColour (white.withAlpha (0.4f));      g.fillPath (roundRect (r.expanded (6.0f).translated (0.0f, 1.0f), 14.0f));
        g.setColour (hex (0xff5e5c56));            g.fillPath (roundRect (r.expanded (6.0f), 14.0f));
        g.setColour (hex (0xffb3b1aa));            g.fillPath (roundRect (r.expanded (5.0f), 13.0f));
        g.setColour (hex (0xff2a2926));            g.fillPath (roundRect (r.expanded (2.0f), 10.0f));
    }

    const Path& faderhausMark()
    {
        // Faderhaus-Marke 20 x 20 (fh-kuerzel-20.svg aus dem Faderhaus-Handoff)
        static const Path p = Drawable::parseSVGPath (
            "M2.5 8.35C2.5 7.88 2.83 7.3 3.23 7.06L9.38 3.37C9.72 3.17 10.28 3.17 10.62 3.37L16.77 7.06C17.17 7.3 17.5 7.88 17.5 8.35"
            "V14.35C17.5 15.26 16.76 16 15.85 16H4.15C3.24 16 2.5 15.26 2.5 14.35ZM7 10.5C6.45 10.5 6 10.95 6 11.5C6 12.05 6.45 12.5 7 12.5"
            "H13C13.55 12.5 14 12.05 14 11.5C14 10.95 13.55 10.5 13 10.5ZM11 17.25V18.5C11 19.05 10.55 19.5 10 19.5C9.45 19.5 9 19.05 9 18.5"
            "V17.25ZM10 0.5C10.55 0.5 11 0.95 11 1.5V2.02L10.81 1.9C10.37 1.61 9.63 1.61 9.19 1.9L9 2.02V1.5C9 0.95 9.45 0.5 10 0.5Z");
        return p;
    }

    void drawFaderhausMark (Graphics& g, Rectangle<float> box, const TextStyle& st)
    {
        const auto& mark = faderhausMark();
        const auto t = AffineTransform::scale (box.getWidth() / 20.0f, box.getHeight() / 20.0f).translated (box.getX(), box.getY());
        if (! st.shadowDown.isTransparent()) { g.setColour (st.shadowDown); g.fillPath (mark, t.translated (0.0f, 1.0f)); }
        if (! st.shadowUp.isTransparent())   { g.setColour (st.shadowUp);   g.fillPath (mark, t.translated (0.0f, -0.5f)); }
        g.setColour (st.colour);
        g.fillPath (mark, t);
    }

    void drawHeader (Graphics& g, Rectangle<float> face, const String& title, const String& subtitle)
    {
        const float x = face.getX() + 30.0f, y = face.getY() + 8.0f;
        drawLogo (g, { x, y + 2.0f });
        const float tx = x + 40.0f + 14.0f;
        // Faderhaus-Marke vor dem Namen, in Titelfarbe und gleicher Prägung wie der Titel
        drawFaderhausMark (g, { tx, y + 5.0f, 20.0f, 20.0f }, styles::title());
        drawText (g, title, styles::title(), { tx + 20.0f + 9.0f, y + 4.5f, 400.0f, 21.0f }, Justification::left);
        drawText (g, ds::alu::upper (subtitle), styles::engSmall().withColour (hex (0xff4a4740)), { tx, y + 29.5f, 400.0f, 10.0f }, Justification::left);
    }

    //==============================================================================
    void StateEffect::applyEffect (Image& img, Graphics& g, float, float alphaIn)
    {
        if (saturation != 1.0f || brightness != 1.0f || contrast != 1.0f)
        {
            Image::BitmapData bd (img, Image::BitmapData::readWrite);
            for (int y = 0; y < bd.height; ++y)
            {
                for (int x = 0; x < bd.width; ++x)
                {
                    auto* p = (PixelARGB*) bd.getPixelPointer (x, y);
                    const float a = p->getAlpha();
                    if (a <= 0.0f)
                        continue;
                    float r = p->getRed(), gg = p->getGreen(), b = p->getBlue();
                    const float lum = 0.2126f * r + 0.7152f * gg + 0.0722f * b;
                    r = lum + (r - lum) * saturation; gg = lum + (gg - lum) * saturation; b = lum + (b - lum) * saturation;
                    r = ((r - 0.5f * a) * contrast + 0.5f * a) * brightness;
                    gg = ((gg - 0.5f * a) * contrast + 0.5f * a) * brightness;
                    b = ((b - 0.5f * a) * contrast + 0.5f * a) * brightness;
                    p->setARGB ((uint8) a, (uint8) jlimit (0.0f, a, r), (uint8) jlimit (0.0f, a, gg), (uint8) jlimit (0.0f, a, b));
                }
            }
        }
        g.setOpacity (alpha * alphaIn);
        g.drawImageAt (img, 0, 0);
    }

    void PultControl::setFace (Rectangle<float> f)
    {
        faceSize = f;
        setBounds (f.getSmallestIntegerContainer().expanded (pad));
    }

    Rectangle<float> PultControl::face() const
    {
        return faceSize.translated ((float) -getX(), (float) -getY());
    }

    void PultControl::setLook (bool b, bool d)
    {
        if (b == bypassed && d == dimmed && (getComponentEffect() != nullptr) == (b || d))
            return;
        bypassed = b;
        dimmed = d;
        effect.saturation = d ? 0.0f : (b ? 0.35f : 1.0f);
        effect.brightness = b ? 0.94f : 1.0f;
        effect.contrast = d ? 0.9f : 1.0f;
        effect.alpha = d ? dimAlpha() : 1.0f;
        setComponentEffect (b || d ? &effect : nullptr);
        setInterceptsMouseClicks (! d, ! d);
        repaint();
    }

    bool PultControl::hitTest (int x, int y)
    {
        return face().contains ((float) x, (float) y);
    }

    //==============================================================================
    // Regler

    void drawKnob (Graphics& g, Point<float> c, bool small, float angleDeg, bool active)
    {
        const float R = small ? 22.0f : 27.0f;
        const float rb = R + 1.0f;   // ::before (inset -1)
        const float s = physicalScale (g);

        {
            ExcludeCircle ex (g, c, rb);
            if (active)
            {
                circleShadow (g, c, rb, 3.0f, 9.0f, 10.0f, 0.0f, black.withAlpha (0.42f));
                circleShadow (g, c, rb, 0.0f, 0.0f, 14.0f, 3.0f, rgba (240, 160, 40, 0.55f));
                g.setColour (hex (0xffe8961a));
                g.fillPath (annulus (c, rb, rb + 3.0f));
            }
            else
            {
                circleShadow (g, c, rb, 1.0f, 3.0f, 3.0f, 0.0f, black.withAlpha (0.45f));
                circleShadow (g, c, rb, 3.0f, 9.0f, 10.0f, 0.0f, black.withAlpha (0.42f));
                g.setColour (white.withAlpha (0.35f));
                g.fillPath (annulus (c, rb, rb + 4.0f));
                g.setColour (black.withAlpha (0.07f));
                g.fillPath (annulus (c, rb, rb + 3.0f));
            }
        }

        // 11 Skalenstriche außen
        {
            const float D = (R + 9.0f) * MathConstants<float>::sqrt2;
            const float r0 = 0.64f * D, r1 = 0.715f * D;
            g.setColour (hex (0xff2e2d29));
            for (int k = 0; k < 11; ++k)
            {
                const float a = degreesToRadians (-135.0f + 27.0f * (float) k + 0.8f);
                const Point<float> dir (std::sin (a), -std::cos (a));
                g.drawLine (Line<float> (c + dir * r0, c + dir * r1), 1.0f);
            }
        }

        // Rändel (dreht mit)
        {
            const auto area = Rectangle<float> (c.x - R, c.y - R, R * 2.0f, R * 2.0f);
            const Colour knurl[] = { hex (0xfff4f3ef), hex (0xffc9c8c3), hex (0xff7e7d78), hex (0xffb4b3ae) };
            const float dk = R * MathConstants<float>::sqrt2;
            auto img = shade (area, s, 2, [&] (float x, float y)
            {
                const float d = Point<float> (x, y).getDistanceFrom (c);
                if (d > R + 0.5f) return Colours::transparentBlack;
                float a = cssAngle (c, x, y) - angleDeg;
                a = std::fmod (a + 720.0f, 6.0f);
                Colour col = knurl[jlimit (0, 3, (int) (a / 1.5f))];
                const float t = d / dk;
                const float dark = t < 0.58f ? 0.0f : t < 0.88f ? (t - 0.58f) / 0.30f * 0.28f : 0.28f + (t - 0.88f) / 0.12f * 0.27f;
                col = col.overlaidWith (black.withAlpha (dark));
                return col.withMultipliedAlpha (coverage (R - d));
            });
            drawShaded (g, img, area, s);
        }

        // Kappe
        const float rc = small ? 15.0f : 19.0f;
        circleShadow (g, c, rc + 1.0f, 0.0f, 0.0f, 4.0f, 1.0f, black.withAlpha (0.6f));
        g.setColour (hex (0xff050505));
        g.fillPath (circle (c, rc + 1.0f));
        g.setGradientFill (radialGradient (c, rc * MathConstants<float>::sqrt2,
                                           { { 0.0f, hex (0xff262523) }, { 0.55f, hex (0xff181716) }, { 1.0f, hex (0xff0c0c0b) } }));
        g.fillPath (circle (c, rc));
        g.setColour (white.withAlpha (0.035f));
        for (float r = 0.3f; r < rc; r += 1.6f)
            g.drawEllipse (c.x - r, c.y - r, r * 2.0f, r * 2.0f, 0.6f);
        g.setColour (white.withAlpha (0.07f));
        g.fillPath (annulus (c, rc - 1.0f, rc));

        // Zeiger (dreht mit)
        {
            const float top = small ? 9.0f : 10.0f, len = small ? 9.0f : 13.0f;
            const auto rot = AffineTransform::rotation (degreesToRadians (angleDeg), c.x, c.y);
            const Rectangle<float> pr (c.x - 1.5f, c.y - R + top, 3.0f, len);
            Path outline;
            outline.addRoundedRectangle (pr.expanded (0.5f), 2.0f);
            g.setColour (black.withAlpha (0.6f));
            g.fillPath (outline, rot);
            Path ptr;
            ptr.addRoundedRectangle (pr, 1.5f);
            ptr.applyTransform (rot);
            ColourGradient cg (hex (0xffd9d5c8), Point<float> (pr.getX(), pr.getCentreY()).transformedBy (rot),
                               hex (0xffd9d5c8), Point<float> (pr.getRight(), pr.getCentreY()).transformedBy (rot), false);
            cg.addColour (0.5, hex (0xfffffdf6));
            g.setGradientFill (cg);
            g.fillPath (ptr);
        }

        // feststehender Glanz auf der Kappe
        {
            const auto capPath = circle (c, rc);
            const auto box = Rectangle<float> (c.x - rc, c.y - rc, rc * 2.0f, rc * 2.0f);
            fillRadial (g, capPath, box.getRelativePoint (0.42f, 0.18f), box.getWidth() * 0.7f, box.getHeight() * 0.5f,
                        { { 0.0f, white.withAlpha (0.30f) }, { 0.55f, white.withAlpha (0.06f) }, { 0.72f, white.withAlpha (0.0f) } });
            fillRadial (g, capPath, box.getRelativePoint (0.55f, 0.95f), box.getWidth() * 0.6f, box.getHeight() * 0.3f,
                        { { 0.0f, white.withAlpha (0.08f) }, { 0.7f, white.withAlpha (0.0f) } });
            insetShadow (g, box, rc, 0.0f, 1.0f, 0.0f, 0.0f, white.withAlpha (0.22f));
            insetShadow (g, box, rc, 0.0f, -1.0f, 2.0f, 0.0f, black.withAlpha (0.6f));
        }

        // feststehende Chromspiegelung auf dem Rändel (zwischengespeichert)
        {
            const int key = (small ? 1 : 0) + 2 * roundToInt (s * 100.0f);
            const auto area = Rectangle<float> (-R, -R, R * 2.0f, R * 2.0f);
            auto& img = assets().knobReflection[key];
            if (! img.isValid())
            {
                const float rin = small ? 15.0f : 19.0f;
                const std::vector<std::pair<float, Colour>> conic {
                    { 0.0f, white.withAlpha (0.75f) }, { 40.0f, white.withAlpha (0.1f) }, { 95.0f, black.withAlpha (0.3f) }, { 150.0f, black.withAlpha (0.08f) },
                    { 200.0f, white.withAlpha (0.35f) }, { 270.0f, black.withAlpha (0.35f) }, { 320.0f, white.withAlpha (0.2f) }, { 360.0f, white.withAlpha (0.75f) } };
                img = shade (area, s, 2, [&] (float x, float y)
                {
                    const float d = std::hypot (x, y);
                    if (d > R + 0.5f || d < rin) return Colours::transparentBlack;
                    float a = cssAngle ({}, x, y) + 40.0f;
                    if (a >= 360.0f) a -= 360.0f;
                    const auto col = lerpStops (conic, a);
                    return col.withMultipliedAlpha (jlimit (0.0f, 1.0f, (d - rin) / 0.5f) * coverage (R - d));
                });
            }
            drawShaded (g, img, area.translated (c.x, c.y), s);
        }
    }

    PbKnob::PbKnob (RangedAudioParameter& p, const String& l, Unit u, Scale sc, bool sm)
        : PultControl (12), param (p), label (l), unit (u), scale (sc), small (sm),
          attachment (p, [this] (float v) { value = v; repaint(); }, nullptr)
    {
        attachment.sendInitialUpdate();
        setTitle (pb::tr (l));
    }

    Point<float> PbKnob::preferredSize() const
    {
        return { cellWidth, 11.0f + 7.0f + knobRadius() * 2.0f + 7.0f + 10.5f };
    }

    float PbKnob::toNorm (float v) const
    {
        const auto& r = param.getNormalisableRange();
        if (scale == Scale::log && r.start > 0.0f)
            return jlimit (0.0f, 1.0f, std::log (v / r.start) / std::log (r.end / r.start));
        return jlimit (0.0f, 1.0f, (v - r.start) / (r.end - r.start));
    }

    float PbKnob::fromNorm (float n) const
    {
        const auto& r = param.getNormalisableRange();
        n = jlimit (0.0f, 1.0f, n);
        if (scale == Scale::log && r.start > 0.0f)
            return r.start * std::pow (r.end / r.start, n);
        return r.start + n * (r.end - r.start);
    }

    Point<float> PbKnob::knobCentre() const
    {
        const auto f = face();
        return { f.getCentreX(), f.getY() + 18.0f + knobRadius() };
    }

    String PbKnob::valueText() const
    {
        const float v = value;
        switch (unit)
        {
            case Unit::percent: return String (roundToInt (v * 100.0f)) + " %";
            case Unit::db:      return (v > 0.05f ? "+" : "") + String::formatted ("%.1f", std::abs (v) < 0.05f ? 0.0f : v) + " dB";
            case Unit::hz:      return (v < 1.0f ? String::formatted ("%.2f", v) : v < 100.0f ? String::formatted ("%.1f", v) : String (roundToInt (v))) + " Hz";
            case Unit::seconds: return String::formatted ("%.2f", v) + " s";
        }
        return {};
    }

    void PbKnob::paint (Graphics& g)
    {
        const auto f = face();
        // höchstens so breit wie die eigene Zelle, damit Nachbarn im 80er-Raster nie überlappen
        drawText (g, ui (label), styles::eng(), { f.getX() - 20.0f, f.getY(), f.getWidth() + 40.0f, 11.0f },
                  Justification::centred, cellWidth);
        drawKnob (g, knobCentre(), small, -135.0f + 270.0f * toNorm (value), (hover || dragging) && ! dimmed);
        drawText (g, valueText(), styles::value(), { f.getX() - 20.0f, f.getY() + 18.0f + knobRadius() * 2.0f + 7.0f, f.getWidth() + 40.0f, 10.5f });
    }

    bool PbKnob::hitTest (int x, int y)
    {
        return knobCentre().getDistanceFrom ({ (float) x, (float) y }) <= knobRadius() + 9.0f;
    }

    void PbKnob::mouseEnter (const MouseEvent&) { hover = true; repaint(); }
    void PbKnob::mouseExit (const MouseEvent&)  { hover = false; repaint(); }

    void PbKnob::setNorm (float n)
    {
        attachment.setValueAsPartOfGesture (fromNorm (n));
    }

    void PbKnob::mouseDown (const MouseEvent& e)
    {
        dragging = true;
        dragStartNorm = toNorm (value);
        dragStartY = e.position.y;
        attachment.beginGesture();
        repaint();
    }

    void PbKnob::mouseDrag (const MouseEvent& e)
    {
        const float sens = e.mods.isShiftDown() ? 700.0f : 180.0f;
        setNorm (dragStartNorm + (dragStartY - e.position.y) / sens);
        dragStartNorm = toNorm (value);
        dragStartY = e.position.y;
    }

    void PbKnob::mouseUp (const MouseEvent&)
    {
        if (dragging)
            attachment.endGesture();
        dragging = false;
        repaint();
    }

    void PbKnob::mouseDoubleClick (const MouseEvent&)
    {
        attachment.setValueAsCompleteGesture (param.getNormalisableRange().convertFrom0to1 (param.getDefaultValue()));
    }

    void PbKnob::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
    {
        const float step = (e.mods.isShiftDown() ? 0.01f : 0.04f) * (w.deltaY >= 0.0f ? 1.0f : -1.0f) * (w.isReversed ? -1.0f : 1.0f);
        if (std::abs (w.deltaY) > 0.0f)
            attachment.setValueAsCompleteGesture (fromNorm (toNorm (value) + step));
    }

    //==============================================================================
    // Leuchttasten

    namespace
    {
        struct LampPalette
        {
            std::vector<std::pair<float, Colour>> off, on;
            Colour textOff, textOn, glowText1, glowText2, insetRing, insetTop, halo;
        };

        const LampPalette& palette (PbLampButton::Tint t)
        {
            static const LampPalette amber {
                { { 0.0f, hex (0xff9c8152) }, { 0.55f, hex (0xff7a6136) }, { 1.0f, hex (0xff5a4422) } },
                { { 0.0f, hex (0xfffff6dc) }, { 0.28f, hex (0xffffe9a8) }, { 0.55f, hex (0xffffd46a) }, { 0.82f, hex (0xfff4ae3a) }, { 1.0f, hex (0xffde8e22) } },
                hex (0xff1c1307), hex (0xff3a2000), rgba (255, 248, 225, 0.8f), rgba (255, 236, 170, 0.5f),
                rgba (130, 60, 0, 0.5f), rgba (130, 60, 0, 0.25f), rgba (255, 180, 60, 1.0f) };
            static const LampPalette green {
                { { 0.0f, hex (0xff6e9478) }, { 0.55f, hex (0xff4b6d55) }, { 1.0f, hex (0xff33503c) } },
                { { 0.0f, hex (0xffeaffef) }, { 0.28f, hex (0xffbdf6cc) }, { 0.55f, hex (0xff86e6a2) }, { 0.82f, hex (0xff4cc473) }, { 1.0f, hex (0xff279a50) } },
                hex (0xff0a2212), hex (0xff02301a), rgba (240, 255, 245, 0.8f), rgba (210, 255, 225, 0.5f),
                rgba (0, 80, 30, 0.5f), rgba (0, 80, 30, 0.25f), rgba (80, 220, 130, 1.0f) };
            static const LampPalette red {
                { { 0.0f, hex (0xff9c6052) }, { 0.55f, hex (0xff743c30) }, { 1.0f, hex (0xff562a20) } },
                { { 0.0f, hex (0xffffe9e2) }, { 0.28f, hex (0xffffc2b0) }, { 0.55f, hex (0xffff8c72) }, { 0.82f, hex (0xffec5a42) }, { 1.0f, hex (0xffc63a26) } },
                hex (0xff220703), hex (0xff3a0600), rgba (255, 244, 240, 0.8f), rgba (255, 215, 200, 0.5f),
                rgba (110, 10, 0, 0.5f), rgba (110, 10, 0, 0.25f), rgba (240, 100, 70, 1.0f) };
            return t == PbLampButton::Tint::green ? green : t == PbLampButton::Tint::red ? red : amber;
        }

        TextStyle lampTextStyle (bool slim)
        {
            const float px = slim ? 10.0f : 11.0f;
            return { labelFont (px), 0.06f * px, Colours::black, Colours::transparentBlack, Colours::transparentBlack };
        }

        /** Glanzstreifen: oben kleine Ecken, unten elliptisch (border-radius a a 50% 50% / a a h h). */
        Path glarePath (Rectangle<float> r, float topR, float bottomRy)
        {
            const float k = 0.5523f;
            const float x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
            const float by = jmin (bottomRy, h - topR);
            Path p;
            p.startNewSubPath (x, y + topR);
            p.quadraticTo (x, y, x + topR, y);
            p.lineTo (x + w - topR, y);
            p.quadraticTo (x + w, y, x + w, y + topR);
            p.lineTo (x + w, y + h - by);
            p.cubicTo (x + w, y + h - by + by * k, x + w * 0.5f + w * 0.5f * k, y + h, x + w * 0.5f, y + h);
            p.cubicTo (x + w * 0.5f - w * 0.5f * k, y + h, x, y + h - by + by * k, x, y + h - by);
            p.closeSubPath();
            return p;
        }

        /** Drei-Pixel-Fase einer Leuchttaste: oben, rechts, unten, links. */
        void drawBevel (Graphics& g, Rectangle<float> r, float radius, float width, Colour top, Colour right, Colour bottom, Colour left)
        {
            const auto inner = r.reduced (width);
            Path ring = roundRect (r, radius);
            ring.addPath (roundRect (inner, jmax (0.0f, radius - width)));
            ring.setUsingNonZeroWinding (false);
            g.saveState();
            g.reduceClipRegion (ring);
            const auto c = r.getCentre();
            const float d = jmin (r.getWidth(), r.getHeight()) * 0.5f;
            auto quad = [&] (Point<float> a, Point<float> b, Point<float> cc, Point<float> dd, Colour col)
            {
                Path q;
                q.startNewSubPath (a); q.lineTo (b); q.lineTo (cc); q.lineTo (dd); q.closeSubPath();
                g.setColour (col);
                g.fillPath (q);
            };
            const auto tl = r.getTopLeft(), tr = r.getTopRight(), bl = r.getBottomLeft(), br = r.getBottomRight();
            const Point<float> itl (r.getX() + d, r.getY() + d), itr (r.getRight() - d, r.getY() + d),
                               ibl (r.getX() + d, r.getBottom() - d), ibr (r.getRight() - d, r.getBottom() - d);
            ignoreUnused (c);
            quad (tl.translated (-2, -2), tr.translated (2, -2), itr, itl, top);
            quad (tr.translated (2, -2), br.translated (2, 2), ibr, itr, right);
            quad (br.translated (2, 2), bl.translated (-2, 2), ibl, ibr, bottom);
            quad (bl.translated (-2, 2), tl.translated (-2, -2), itl, ibl, left);
            g.restoreState();
        }
    }

    PbLampButton::PbLampButton (const String& t, Tint ti, bool s)
        : PultControl (22), text (t), tint (ti), slim (s), minWidth (s ? 78.0f : 46.0f)
    {
        setTitle (pb::tr (t));
    }

    Point<float> PbLampButton::preferredSize() const
    {
        if (gear)
            return { 36.0f, 36.0f };
        const float w = textWidth (ui (text), lampTextStyle (slim)) + (slim ? 12.0f : 18.0f) + 6.0f;
        return { jmax (minWidth, std::ceil (w)), slim ? 26.0f : 36.0f };
    }

    void PbLampButton::paint (Graphics& g)
    {
        const auto& pal = palette (tint);
        const auto box = face();
        const bool down = pressed;
        const auto r = box.translated (0.0f, down ? 0.0f : -3.0f);
        const float rad = 5.0f;

        if (on)
        {
            boxShadow (g, r, rad, 0.0f, 0.0f, 36.0f, 6.0f, pal.halo.withAlpha (0.1f));
            boxShadow (g, r, rad, 0.0f, 0.0f, 16.0f, 3.0f, pal.halo.withAlpha (0.27f));
        }
        if (! down)
        {
            boxShadow (g, r, rad, 3.0f, 10.0f, 11.0f, 1.0f, black.withAlpha (0.32f));
            boxShadow (g, r, rad, 0.0f, 6.0f, 0.0f, 1.0f, black.withAlpha (0.25f));
            boxShadow (g, r, rad, 0.0f, 5.0f, 0.0f, 1.0f, hex (0xff4a4843));
            boxShadow (g, r, rad, 0.0f, 4.0f, 0.0f, 1.0f, hex (0xff77756e));
            boxShadow (g, r, rad, 0.0f, 3.0f, 0.0f, 1.0f, hex (0xff85837c));
            boxShadow (g, r, rad, 0.0f, 2.0f, 0.0f, 1.0f, hex (0xff939189));
            boxShadow (g, r, rad, 0.0f, 1.0f, 0.0f, 1.0f, hex (0xffa4a29b));
        }
        else
        {
            boxShadow (g, r, rad, 1.0f, 4.0f, 5.0f, 1.0f, black.withAlpha (0.3f));
            boxShadow (g, r, rad, 0.0f, 3.0f, 0.0f, 1.0f, black.withAlpha (0.25f));
            boxShadow (g, r, rad, 0.0f, 2.0f, 0.0f, 1.0f, hex (0xff4a4843));
            boxShadow (g, r, rad, 0.0f, 1.0f, 0.0f, 1.0f, hex (0xff85837c));
        }
        boxShadow (g, r, rad, 0.0f, 0.0f, 0.0f, 1.0f, hex (0xff2e2c28));

        // Milchglas
        const auto glass = r.reduced (3.0f);
        const float grad = 2.0f;
        const auto gp = roundRect (glass, grad);
        g.setColour (hex (0xff5a4422));
        g.fillPath (gp);
        if (on)
            fillRadial (g, gp, glass.getRelativePoint (0.5f, 0.52f), glass.getWidth() * 0.48f, glass.getHeight() * 0.52f, pal.on);
        else
            fillRadial (g, gp, glass.getCentre(), glass.getWidth() * 0.6f, glass.getHeight() * 0.55f, pal.off);
        fillTexture (g, gp, Tex::grain, glass.getPosition());

        if (on)
        {
            insetShadow (g, glass, grad, 0.0f, 0.0f, 10.0f, 0.0f, rgba (255, 250, 230, 0.4f));
            insetShadow (g, glass, grad, 0.0f, 3.0f, 5.0f, 0.0f, pal.insetTop);
            insetShadow (g, glass, grad, 0.0f, 0.0f, 0.0f, 1.0f, pal.insetRing);
        }
        else
        {
            insetShadow (g, glass, grad, 0.0f, -2.0f, 3.0f, 0.0f, rgba (255, 220, 150, 0.1f));
            insetShadow (g, glass, grad, 0.0f, 4.0f, 6.0f, 0.0f, black.withAlpha (0.4f));
            insetShadow (g, glass, grad, 0.0f, 0.0f, 0.0f, 1.0f, black.withAlpha (0.55f));
        }

        // Metallfassung (Fase)
        if (down)
            drawBevel (g, r, rad, 3.0f, hex (0xffc9c7c0), hex (0xffb3b1aa), hex (0xff8e8c86), hex (0xffc4c2bb));
        else
            drawBevel (g, r, rad, 3.0f, hex (0xfffaf9f5), hex (0xffb3b1aa), hex (0xff77756f), hex (0xffdad8d1));

        // Beschriftung
        {
            auto st = lampTextStyle (slim);
            const auto ga = layoutGlyphs (gear ? String() : ui (text), st);
            const float w = glyphWidth (ga, st);
            const float asc = st.font.getAscent(), desc = st.font.getDescent();
            const float px = slim ? 10.0f : 11.0f;
            const float lineTop = glass.getCentreY() - px * 0.5f;
            const float base = lineTop + (px - (asc + desc)) * 0.5f + asc;
            const auto t = AffineTransform::translation (glass.getCentreX() - w * 0.5f, base);
            g.saveState();
            g.reduceClipRegion (gp);
            if (on)
            {
                drawGlowText (g, ga, t, pal.glowText2, 7.0f);
                drawGlowText (g, ga, t, pal.glowText1, 3.0f);
                if (tint == Tint::amber)
                    drawGlowText (g, ga, t, rgba (110, 60, 0, 0.7f), 1.0f);
                g.setColour (pal.textOn);
            }
            else
            {
                g.setColour (rgba (255, 230, 180, 0.22f));
                ga.draw (g, t.translated (0.0f, 1.0f));
                g.setColour (pal.textOff);
            }
            ga.draw (g, t);
            g.restoreState();
        }

        // Zahnrad statt Beschriftung (Einstellungen / Sprache)
        if (gear)
        {
            const auto ic = Rectangle<float> (18.0f, 18.0f).withCentre (glass.getCentre());
            ds::drawIcon (g, ds::Icon::settings, ic.translated (0.0f, 1.0f), rgba (255, 230, 180, 0.22f));
            ds::drawIcon (g, ds::Icon::settings, ic, pal.textOff);
        }

        // dunkler Kern bzw. Glühkern (::after)
        {
            const auto core = Rectangle<float> (glass.getWidth() * 0.7f, glass.getHeight() * 0.6f).withCentre (glass.getCentre());
            Path cp;
            cp.addEllipse (core);
            const float rx = core.getWidth() * 0.5f * MathConstants<float>::sqrt2, ry = core.getHeight() * 0.5f * MathConstants<float>::sqrt2;
            if (on)
                fillRadial (g, cp, core.getCentre(), rx, ry, { { 0.0f, white.withAlpha (0.35f) }, { 0.7f, rgba (255, 250, 220, 0.0f) } });
            else
                fillRadial (g, cp, core.getCentre(), rx, ry, { { 0.0f, rgba (40, 25, 5, 0.35f) }, { 0.7f, rgba (40, 25, 5, 0.0f) } });
        }

        // Glanzstreifen (::before)
        {
            const auto gr = Rectangle<float> (glass.getX() + 2.0f, glass.getY() + 1.0f, glass.getWidth() - 4.0f, glass.getHeight() * 0.45f);
            g.setGradientFill (ColourGradient (white.withAlpha (0.42f), 0.0f, gr.getY(), white.withAlpha (0.03f), 0.0f, gr.getBottom(), false));
            g.fillPath (glarePath (gr, 2.0f, 6.0f));
        }
    }

    void PbLampButton::mouseDown (const MouseEvent&)
    {
        pressed = true;
        repaint();
    }

    void PbLampButton::mouseUp (const MouseEvent& e)
    {
        pressed = false;
        repaint();
        if (hitTest (e.getPosition().x, e.getPosition().y) && onClick)
            onClick();
    }

    PbChoiceLamps::PbChoiceLamps (RangedAudioParameter& p, const StringArray& texts, PbLampButton::Tint tint, bool slim)
        : param (p),
          attachment (p, [this] (float v)
          {
              current = roundToInt (v);
              for (int i = 0; i < buttons.size(); ++i)
                  buttons[i]->setOn (i == current);
          }, nullptr)
    {
        for (int i = 0; i < texts.size(); ++i)
        {
            auto* b = buttons.add (new PbLampButton (texts[i], tint, slim));
            b->onClick = [this, i] { attachment.setValueAsCompleteGesture ((float) i); };
        }
        attachment.sendInitialUpdate();
    }

    PbLampToggle::PbLampToggle (RangedAudioParameter& p, const String& t, Tint tint)
        : PbLampButton (t, tint), attachment (p, [this] (float v) { setOn (v > 0.5f); }, nullptr)
    {
        onClick = [this] { attachment.setValueAsCompleteGesture (isOn() ? 0.0f : 1.0f); };
        attachment.sendInitialUpdate();
    }

    //==============================================================================
    // Kleine Leuchtmelder (LED auf Metalltaste, Spitzen-LED, RPM-Lampen)

    namespace
    {
        struct Indicator
        {
            std::vector<std::pair<float, Colour>> body;
            Colour stripeA, stripeB;
            float highlight, hlInner, hlOuter;
            Colour ring1; float ring1W; Colour ring2; float ring2W;
            Colour glow; float glow1Blur, glow1Spread, glow1Alpha, glow2Blur, glow2Spread, glow2Alpha;
        };

        void drawIndicator (Graphics& g, Point<float> c, float d, const Indicator& in, bool lit, bool dropShadow)
        {
            const float r = d * 0.5f;
            {
                ExcludeCircle ex (g, c, r);
                if (lit)
                {
                    circleShadow (g, c, r, 0.0f, 0.0f, in.glow2Blur, in.glow2Spread, in.glow.withAlpha (in.glow2Alpha));
                    circleShadow (g, c, r, 0.0f, 0.0f, in.glow1Blur, in.glow1Spread, in.glow.withAlpha (in.glow1Alpha));
                }
                else if (dropShadow)
                    circleShadow (g, c, r, 0.0f, 2.0f, 3.0f, 3.0f, black.withAlpha (0.5f));
                g.setColour (in.ring2);
                g.fillPath (annulus (c, r, r + in.ring2W));
                g.setColour (in.ring1);
                g.fillPath (annulus (c, r, r + in.ring1W));
            }
            const float s = physicalScale (g);
            const auto area = Rectangle<float> (c.x - r, c.y - r, d, d);
            const std::vector<std::pair<float, Colour>> body (in.body);
            const auto hl = area.getRelativePoint (0.38f, d >= 11.0f ? 0.3f : 0.3f);
            auto img = shade (area, s, 3, [&] (float x, float y)
            {
                const float dist = Point<float> (x, y).getDistanceFrom (c);
                if (dist > r + 0.5f) return Colours::transparentBlack;
                Colour col = lerpStops (body, dist / (r * MathConstants<float>::sqrt2));
                const float a = cssAngle (c, x, y);
                col = col.overlaidWith (std::fmod (a, 60.0f) < 30.0f ? in.stripeA : in.stripeB);
                const float hd = Point<float> (x, y).getDistanceFrom (hl);
                const float hla = hd <= in.hlInner ? in.highlight : hd >= in.hlOuter ? 0.0f : in.highlight * (in.hlOuter - hd) / (in.hlOuter - in.hlInner);
                col = col.overlaidWith (white.withAlpha (hla));
                return col.withMultipliedAlpha (coverage (r - dist));
            });
            drawShaded (g, img, area, s);
            if (! lit)
                insetShadow (g, area, r, 0.0f, 1.0f, 2.0f, 0.0f, black.withAlpha (0.5f));
        }

        Indicator ledAmber (bool on)
        {
            if (on)
                return { { { 0.0f, white }, { 0.3f, hex (0xffffe38a) }, { 0.65f, hex (0xfff5a01e) }, { 1.0f, hex (0xffc46a08) } },
                         white.withAlpha (0.15f), rgba (160, 80, 0, 0.12f), 0.9f, 1.2f, 1.8f,
                         hex (0xffd8d7d2), 1.5f, hex (0xff5e5c56), 2.5f, rgba (255, 170, 40, 1.0f), 9.0f, 3.0f, 0.8f, 18.0f, 5.0f, 0.3f };
            return { { { 0.0f, hex (0xff8a6a38) }, { 0.75f, hex (0xff3e2c12) }, { 1.0f, hex (0xff3e2c12) } },
                     white.withAlpha (0.08f), black.withAlpha (0.12f), 0.55f, 1.2f, 1.8f,
                     hex (0xffd8d7d2), 1.5f, hex (0xff5e5c56), 2.5f, {}, 0, 0, 0, 0, 0, 0 };
        }

        Indicator ledPeak (bool on)
        {
            if (on)
                return { { { 0.0f, white }, { 0.3f, hex (0xffffb8a6) }, { 0.65f, hex (0xffff4a2e) }, { 1.0f, hex (0xffb01e0a) } },
                         white.withAlpha (0.15f), rgba (150, 20, 0, 0.12f), 0.9f, 1.2f, 1.8f,
                         hex (0xffd8d7d2), 1.5f, hex (0xff4e4c47), 2.5f, rgba (255, 70, 40, 1.0f), 9.0f, 3.0f, 0.75f, 18.0f, 5.0f, 0.3f };
            return { { { 0.0f, hex (0xff8a3a2c) }, { 0.75f, hex (0xff3e120a) }, { 1.0f, hex (0xff3e120a) } },
                     white.withAlpha (0.08f), black.withAlpha (0.14f), 0.55f, 1.2f, 1.8f,
                     hex (0xffd8d7d2), 1.5f, hex (0xff4e4c47), 2.5f, {}, 0, 0, 0, 0, 0, 0 };
        }

        Indicator rpmLamp (bool on)
        {
            if (on)
                return { { { 0.0f, white }, { 0.28f, hex (0xffffeaa0) }, { 0.62f, hex (0xffffb52e) }, { 1.0f, hex (0xffc9700a) } },
                         white.withAlpha (0.18f), rgba (160, 80, 0, 0.12f), 0.95f, 1.5f, 2.2f,
                         hex (0xffcfcec9), 2.0f, hex (0xff3a3936), 3.0f, rgba (255, 170, 40, 1.0f), 12.0f, 4.0f, 0.75f, 26.0f, 8.0f, 0.3f };
            return { { { 0.0f, hex (0xff6a5530) }, { 0.75f, hex (0xff241a0a) }, { 1.0f, hex (0xff241a0a) } },
                     white.withAlpha (0.08f), black.withAlpha (0.18f), 0.5f, 1.5f, 2.2f,
                     hex (0xffcfcec9), 2.0f, hex (0xff3a3936), 3.0f, {}, 0, 0, 0, 0, 0, 0 };
        }
    }

    //==============================================================================
    // Metalltasten

    PbMetalButton::PbMetalButton (RangedAudioParameter& p, const StringArray& l, Kind k)
        : PultControl (30), lines (l), kind (k), attachment (p, [this] (float v) { on = v > 0.5f; repaint(); }, nullptr)
    {
        attachment.sendInitialUpdate();
        setTitle (l.joinIntoString (""));
    }

    void PbMetalButton::paint (Graphics& g)
    {
        const auto box = face();
        const bool down = on;
        const auto r = box.translated (0.0f, down ? -1.0f : -4.0f);
        const float rad = 5.0f;

        // Schacht (immer in Ruhelage) und Seitenwand
        if (! down)
        {
            boxShadow (g, box, rad, 3.0f, 8.0f, 12.0f, 9.0f, black.withAlpha (0.2f));
            boxShadow (g, box, rad, 0.0f, 1.0f, 0.0f, 10.0f, white.withAlpha (0.5f));
        }
        else
        {
            boxShadow (g, box, rad, 3.0f, 8.0f, 12.0f, 9.0f, black.withAlpha (0.2f));
            boxShadow (g, box, rad, 0.0f, 1.0f, 0.0f, 10.0f, white.withAlpha (0.5f));
        }
        boxShadow (g, box, rad, 0.0f, 0.0f, 0.0f, 10.0f, hex (0xff6a6862));
        boxShadow (g, box, rad, 0.0f, 0.0f, 0.0f, 9.0f, hex (0xffc9c7c0));
        boxShadow (g, box, rad, 0.0f, 0.0f, 0.0f, 7.0f, hex (0xff121110));
        boxShadow (g, box, rad, 0.0f, 0.0f, 0.0f, 6.0f, hex (0xff222120));
        if (! down)
        {
            const Colour wall[] = { hex (0xff4e4d49), hex (0xff6e6d68), hex (0xff7e7d78), hex (0xff8c8b86), hex (0xff9a9994) };
            for (int i = 0; i < 5; ++i)
                boxShadow (g, r, rad, 0.0f, (float) (5 - i), 0.0f, 0.0f, wall[i]);
        }
        else
        {
            boxShadow (g, r, rad, 0.0f, 2.0f, 0.0f, 0.0f, hex (0xff4e4d49));
            boxShadow (g, r, rad, 0.0f, 1.0f, 0.0f, 0.0f, hex (0xff6e6d68));
        }

        // Kappe
        g.setColour (hex (0xff6a6863));
        g.fillPath (roundRect (r, rad));
        const auto inner = r.reduced (1.0f);
        const auto ip = roundRect (inner, rad - 1.0f);
        if (down)
            g.setGradientFill (cssLinear (inner, 180.0f, { { 0.0f, hex (0xffe9e9e5) }, { 0.6f, hex (0xffd2d2cd) }, { 1.0f, hex (0xffbdbdb8) } }));
        else
            g.setGradientFill (cssLinear (inner, 180.0f, { { 0.0f, white }, { 0.4f, hex (0xffe6e6e2) }, { 0.78f, hex (0xffcdcdc8) }, { 1.0f, hex (0xffb2b2ad) } }));
        g.fillPath (ip);
        fillTexture (g, ip, Tex::brushed, inner.getPosition());
        if (down)
        {
            insetShadow (g, inner, rad - 1.0f, 0.0f, 2.0f, 3.0f, 0.0f, black.withAlpha (0.22f));
            insetShadow (g, inner, rad - 1.0f, 0.0f, -1.0f, 0.0f, 0.0f, white.withAlpha (0.4f));
        }
        else
        {
            insetShadow (g, inner, rad - 1.0f, -2.0f, 0.0f, 2.0f, 0.0f, black.withAlpha (0.08f));
            insetShadow (g, inner, rad - 1.0f, 2.0f, 0.0f, 2.0f, 0.0f, white.withAlpha (0.6f));
            insetShadow (g, inner, rad - 1.0f, 0.0f, -3.0f, 4.0f, 0.0f, black.withAlpha (0.16f));
            insetShadow (g, inner, rad - 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, white);
        }

        // Glanz (::before)
        {
            const auto gr = Rectangle<float> (inner.getX() + 3.0f, inner.getY() + 2.0f, inner.getWidth() - 6.0f, inner.getHeight() * 0.38f);
            g.setGradientFill (ColourGradient (white.withAlpha (down ? 0.28f : 0.8f), 0.0f, gr.getY(), white.withAlpha (0.0f), 0.0f, gr.getBottom(), false));
            g.fillPath (glarePath (gr, 3.0f, 6.0f));
        }

        // Inhalt
        TextStyle st { labelFont (11.0f), 0.66f, hex (0xff262522), white.withAlpha (0.75f), Colours::transparentBlack };
        const float lineH = 11.0f * 1.15f;
        if (kind == Kind::stop)
        {
            const float total = 16.0f + 6.0f + lineH;
            const float top = inner.getCentreY() - total * 0.5f;
            const auto sq = Rectangle<float> (inner.getCentreX() - 8.0f, top, 16.0f, 16.0f);
            if (on)
            {
                boxShadow (g, sq, 2.0f, 0.0f, 0.0f, 10.0f, 3.0f, rgba (240, 60, 30, 0.7f));
                const auto sp = roundRect (sq, 2.0f);
                g.setGradientFill (radialGradient (sq.getRelativePoint (0.5f, 0.45f), sq.getRelativePoint (0.5f, 0.45f).getDistanceFrom (sq.getBottomRight()),
                                                   { { 0.0f, white }, { 0.25f, hex (0xffffc0ae) }, { 0.6f, hex (0xfff0442a) }, { 1.0f, hex (0xffa81c0c) } }));
                g.fillPath (sp);
                insetShadow (g, sq, 2.0f, 0.0f, 0.0f, 3.0f, 0.0f, rgba (255, 220, 200, 0.6f));
            }
            else
            {
                boxShadow (g, sq, 2.0f, 0.0f, 1.0f, 0.0f, 0.0f, white.withAlpha (0.7f));
                g.setGradientFill (ColourGradient (hex (0xff2c2b28), 0.0f, sq.getY(), hex (0xff141413), 0.0f, sq.getBottom(), false));
                g.fillPath (roundRect (sq, 2.0f));
                insetShadow (g, sq, 2.0f, 0.0f, 1.0f, 0.0f, 0.0f, white.withAlpha (0.18f));
            }
            drawText (g, ui (lines[0]), st, { inner.getX() - 10.0f, sq.getBottom() + 6.0f, inner.getWidth() + 20.0f, lineH });
        }
        else
        {
            const float total = lineH * (float) lines.size();
            float y = inner.getCentreY() - total * 0.5f;
            for (auto& l : lines)
            {
                drawText (g, ui (l), st, { inner.getX() - 10.0f, y, inner.getWidth() + 20.0f, lineH });
                y += lineH;
            }
            drawIndicator (g, { inner.getRight() - 6.0f - 4.5f, inner.getY() + 5.0f + 4.5f }, 9.0f, ledAmber (on), on, false);
        }
    }

    void PbMetalButton::mouseDown (const MouseEvent&)
    {
        attachment.setValueAsCompleteGesture (on ? 0.0f : 1.0f);
    }

    //==============================================================================
    // Kippschalter

    void drawToggleSwitch (Graphics& g, Rectangle<float> b, bool leverUp, float rotation)
    {
        // Schatten fallen auf dem Pult immer nach rechts unten: im gedrehten Bild die Richtung zurückdrehen.
        auto shadowOffset = [rotation] (float dx, float dy)
        {
            return Point<float> (dx, dy).transformedBy (AffineTransform::rotation (-rotation));
        };

        const auto plate = Rectangle<float> (b.getX() + 3.0f, b.getY() + 11.0f, 28.0f, 36.0f);
        {
            const auto o = shadowOffset (1.0f, 3.0f);
            boxShadow (g, plate, 4.0f, o.x, o.y, 4.0f, 0.0f, black.withAlpha (0.35f));
        }
        boxShadow (g, plate, 4.0f, 0.0f, 0.0f, 0.0f, 1.0f, hex (0xff4e4c47));
        const auto pp = roundRect (plate, 4.0f);
        g.setGradientFill (ColourGradient (hex (0xffd2d1cb), 0.0f, plate.getY(), hex (0xff9c9a94), 0.0f, plate.getBottom(), false));
        g.fillPath (pp);
        fillTexture (g, pp, Tex::brushed, plate.getPosition());
        insetShadow (g, plate, 4.0f, 0.0f, 1.0f, 0.0f, 0.0f, white.withAlpha (0.7f));
        insetShadow (g, plate, 4.0f, 0.0f, -1.0f, 0.0f, 0.0f, black.withAlpha (0.25f));

        // Rändelmutter
        const auto c = b.getCentre();
        {
            const auto o = shadowOffset (0.0f, 2.0f);
            circleShadow (g, c, 11.0f, o.x, o.y, 3.0f, 0.0f, black.withAlpha (0.45f));
        }
        g.setColour (hex (0xff4a4843));
        g.fillPath (circle (c, 12.0f));
        const float s = physicalScale (g);
        const auto area = Rectangle<float> (c.x - 11.0f, c.y - 11.0f, 22.0f, 22.0f);
        auto img = shade (area, jmax (1.0f, s), 2, [&] (float x, float y)
        {
            const float d = Point<float> (x, y).getDistanceFrom (c);
            if (d > 11.5f) return Colours::transparentBlack;
            Colour col = std::fmod (cssAngle (c, x, y), 15.0f) < 7.5f ? hex (0xfff2f1ed) : hex (0xff9c9b96);
            Colour washer = d <= 4.0f ? hex (0xff2a2926)
                          : d <= 4.5f ? hex (0xff2a2926).interpolatedWith (hex (0xff8a8984), (d - 4.0f) / 0.5f)
                          : d <= 6.5f ? hex (0xff8a8984).interpolatedWith (hex (0xffe9e8e4), (d - 4.5f) / 2.0f)
                          : d <= 7.0f ? hex (0xffe9e8e4).withAlpha (1.0f - (d - 6.5f) / 0.5f) : Colours::transparentBlack;
            col = col.overlaidWith (washer);
            return col.withMultipliedAlpha (coverage (11.0f - d));
        });
        drawShaded (g, img, area, jmax (1.0f, s));

        // Hebel mit Kugelkopf
        const auto bat = Rectangle<float> (c.x - 4.5f, b.getY() + (leverUp ? 4.0f : 28.0f), 9.0f, 26.0f);
        const auto ballC = Point<float> (c.x, leverUp ? b.getY() + 7.0f : b.getY() + 51.0f);
        const auto o = shadowOffset (3.0f, 4.0f);
        boxShadow (g, bat, 2.0f, o.x, o.y, 4.0f, 0.0f, black.withAlpha (0.4f));
        {
            ColourGradient cg (hex (0xff6e6e6a), bat.getX(), 0.0f, hex (0xff7a7a76), bat.getRight(), 0.0f, false);
            cg.addColour (0.25, hex (0xffc9c9c5));
            cg.addColour (0.45, white);
            cg.addColour (0.7, hex (0xffb8b8b4));
            g.setGradientFill (cg);
            g.fillPath (roundRect (bat, 2.0f));
        }
        circleShadow (g, ballC, 8.0f, o.x, o.y, 4.0f, 0.0f, black.withAlpha (0.4f));
        const auto ballBox = Rectangle<float> (ballC.x - 8.0f, ballC.y - 8.0f, 16.0f, 16.0f);
        const auto hc = ballBox.getRelativePoint (0.38f, 0.32f);
        g.setGradientFill (radialGradient (hc, hc.getDistanceFrom (ballBox.getBottomRight()),
                                           { { 0.0f, white }, { 0.35f, hex (0xffdadad6) }, { 0.75f, hex (0xff8e8e89) }, { 1.0f, hex (0xff5e5e5a) } }));
        g.fillEllipse (ballBox);
    }

    PbToggle::PbToggle (RangedAudioParameter& p, const String& a, const String& b, bool h, int fv)
        : PultControl (14), first (a), second (b), horizontal (h), firstValue (fv),
          attachment (p, [this] (float v) { state = roundToInt (v); repaint(); }, nullptr)
    {
        attachment.sendInitialUpdate();
        setTitle (pb::tr (a) + " / " + pb::tr (b));
    }

    Point<float> PbToggle::preferredSize() const
    {
        const float w1 = textWidth (ui (first), styles::toggle (false)), w2 = textWidth (ui (second), styles::toggle (false));
        if (horizontal)
            return { w1 + 10.0f + 58.0f + 10.0f + w2, 34.0f };
        return { jmax (34.0f, w1, w2), 10.0f + 2.0f + 58.0f + 2.0f + 10.0f };
    }

    void PbToggle::paint (Graphics& g)
    {
        const auto f = face();
        const bool a = atFirst();
        if (horizontal)
        {
            const float w1 = textWidth (ui (first), styles::toggle (false));
            drawText (g, ui (first), styles::toggle (a), { f.getX(), f.getCentreY() - 5.0f, w1, 10.0f }, Justification::left);
            drawText (g, ui (second), styles::toggle (! a), { f.getX() + w1 + 78.0f, f.getCentreY() - 5.0f, f.getWidth() - w1 - 78.0f, 10.0f }, Justification::left);
            const auto box = Rectangle<float> (34.0f, 58.0f).withCentre ({ f.getX() + w1 + 10.0f + 29.0f, f.getCentreY() });
            g.saveState();
            g.addTransform (AffineTransform::rotation (MathConstants<float>::halfPi, box.getCentreX(), box.getCentreY()));
            drawToggleSwitch (g, box, ! a, MathConstants<float>::halfPi);   // Hebel zeigt zur aktiven Seite (oben = rechts)
            g.restoreState();
        }
        else
        {
            drawText (g, ui (first), styles::toggle (a), { f.getX() - 10.0f, f.getY(), f.getWidth() + 20.0f, 10.0f });
            drawToggleSwitch (g, Rectangle<float> (34.0f, 58.0f).withCentre ({ f.getCentreX(), f.getY() + 12.0f + 29.0f }), a);
            drawText (g, ui (second), styles::toggle (! a), { f.getX() - 10.0f, f.getBottom() - 10.0f, f.getWidth() + 20.0f, 10.0f });
        }
    }

    void PbToggle::mouseDown (const MouseEvent&)
    {
        attachment.setValueAsCompleteGesture (state == 0 ? 1.0f : 0.0f);
    }

    //==============================================================================
    // Drehschalter

    PbRotarySelector::PbRotarySelector (RangedAudioParameter& p, const StringArray& l, Array<float> a, const String& cap)
        : PultControl (16), labels (l), angles (std::move (a)), caption (cap),
          attachment (p, [this] (float v) { current = roundToInt (v); repaint(); }, nullptr)
    {
        attachment.sendInitialUpdate();
        setTitle (pb::tr (cap));
    }

    Rectangle<float> PbRotarySelector::optionBox (int i) const
    {
        const auto f = face();
        const float a = degreesToRadians (angles[i]);
        const TextStyle st { labelFont (10.5f), 0.525f, {}, {}, {} };
        const float w = textWidth (pb::tr (labels[i]), st) + 8.0f;
        return Rectangle<float> (w, 16.5f).withCentre ({ f.getX() + 52.0f + 42.0f * std::sin (a), f.getY() + 52.0f - 42.0f * std::cos (a) });
    }

    void PbRotarySelector::paint (Graphics& g)
    {
        const auto f = face();
        for (int i = 0; i < labels.size(); ++i)
        {
            const bool active = i == current;
            const auto box = optionBox (i);
            TextStyle st { labelFont (10.5f), 0.525f, hex (active ? 0xff9a4a00 : 0xff3f3c35), white.withAlpha (0.55f), Colours::transparentBlack };
            drawText (g, pb::tr (labels[i]), st, box.reduced (0.0f, 3.0f));
            if (active)
            {
                const auto dot = Point<float> (box.getCentreX(), box.getBottom() + 2.0f);
                circleShadow (g, dot, 2.0f, 0.0f, 0.0f, 5.0f, 1.0f, hex (0xfff7a830));
                g.setColour (hex (0xfff09a1a));
                g.fillPath (circle (dot, 2.0f));
            }
        }

        const auto c = Point<float> (f.getX() + 52.0f, f.getY() + 52.0f);
        {
            ExcludeCircle ex (g, c, 22.0f);
            circleShadow (g, c, 22.0f, 3.0f, 8.0f, 9.0f, 0.0f, black.withAlpha (0.4f));
            g.setColour (black.withAlpha (0.07f));
            g.fillPath (annulus (c, 22.0f, 26.0f));
            g.setColour (hex (0xff4e4c47));
            g.fillPath (annulus (c, 22.0f, 23.0f));
        }
        const float s = physicalScale (g);
        const auto area = Rectangle<float> (c.x - 22.0f, c.y - 22.0f, 44.0f, 44.0f);
        const auto hl = area.getRelativePoint (0.4f, 0.32f);
        const float hlR = hl.getDistanceFrom (area.getBottomRight());
        auto img = shade (area, s, 2, [&] (float x, float y)
        {
            const float d = Point<float> (x, y).getDistanceFrom (c);
            if (d > 22.5f) return Colours::transparentBlack;
            Colour col = std::fmod (cssAngle (c, x, y), 8.0f) < 4.0f ? hex (0xfff0efeb) : hex (0xffa4a39e);
            const float t = Point<float> (x, y).getDistanceFrom (hl) / hlR;
            col = col.overlaidWith (white.withAlpha (t < 0.5f ? 0.7f * (1.0f - t / 0.5f) : 0.0f));
            return col.withMultipliedAlpha (coverage (22.0f - d));
        });
        drawShaded (g, img, area, s);

        // Bakelit-Zeigerkopf
        const auto rot = AffineTransform::rotation (degreesToRadians (angles[current]), c.x, c.y);
        const auto head = Rectangle<float> (c.x - 8.5f, c.y - 30.0f, 17.0f, 54.0f);
        Path headPath;
        headPath.addRoundedRectangle (head.getX(), head.getY(), head.getWidth(), head.getHeight(), 8.0f);
        headPath.applyTransform (rot);
        {
            Path sh (headPath);
            sh.applyTransform (AffineTransform::translation (2.0f, 5.0f));
            blurredFill (g, sh, black.withAlpha (0.55f), 6.0f);
        }
        g.setColour (black);
        g.strokePath (headPath, PathStrokeType (2.0f));
        {
            ColourGradient cg (hex (0xff070707), Point<float> (head.getX(), head.getCentreY()).transformedBy (rot),
                               hex (0xff0b0b0a), Point<float> (head.getRight(), head.getCentreY()).transformedBy (rot), false);
            cg.addColour (0.3, hex (0xff34322f));
            cg.addColour (0.42, hex (0xff5a5753));
            cg.addColour (0.6, hex (0xff22211f));
            g.setGradientFill (cg);
            g.fillPath (headPath);
        }
        Path line;
        line.addRoundedRectangle (c.x - 1.0f, c.y - 26.0f, 2.0f, 15.0f, 1.0f);
        g.setColour (hex (0xfffffdf6));
        g.fillPath (line, rot);

        drawText (g, ui (caption), styles::eng(), { f.getX() - 20.0f, f.getY() + 94.0f, f.getWidth() + 40.0f, 11.0f });
    }

    void PbRotarySelector::mouseDown (const MouseEvent& e)
    {
        const auto f = face();
        const auto c = Point<float> (f.getX() + 52.0f, f.getY() + 52.0f);
        if (c.getDistanceFrom (e.position) <= 22.0f)
        {
            attachment.setValueAsCompleteGesture ((float) ((current + 1) % labels.size()));
            return;
        }
        for (int i = 0; i < labels.size(); ++i)
            if (optionBox (i).expanded (2.0f).contains (e.position))
            {
                attachment.setValueAsCompleteGesture ((float) i);
                return;
            }
    }

    //==============================================================================
    // VU-Meter

    PbVuMeter::PbVuMeter() : PultControl (26)
    {
        setBufferedToImage (false);
        setInterceptsMouseClicks (false, false);
    }

    void PbVuMeter::setCaption (const String& c)
    {
        if (c != caption)
        {
            caption = c;
            cache = {};
            repaint();
        }
    }

    float PbVuMeter::needleAngleForDb (float db)
    {
        const float vmax = std::pow (10.0f, 3.0f / 20.0f);
        return -46.0f + 92.0f * ((std::pow (10.0f, db / 20.0f) - 0.1f) / (vmax - 0.1f));
    }

    void PbVuMeter::setLevel (float rectified, float dt)
    {
        const float rms = rectified / 0.9f;
        const float vuDb = Decibels::gainToDecibels (rms, -60.0f) + 18.0f;
        const float target = jlimit (-49.0f, 52.0f, needleAngleForDb (jlimit (-40.0f, 8.0f, vuDb)));

        // Nadel-Mechanik: gedämpftes Feder-Masse-System (leichtes Überschwingen wie ein echtes VU)
        const float w = MathConstants<float>::twoPi * 2.2f, zeta = 0.78f;
        const int steps = jmax (1, (int) std::ceil (dt / 0.004f));
        const float h = dt / (float) steps;
        const float before = needleDeg;
        for (int i = 0; i < steps; ++i)
        {
            velocity += h * (w * w * (target - needleDeg) - 2.0f * zeta * w * velocity);
            needleDeg += h * velocity;
        }
        needleDeg = jlimit (-50.0f, 53.0f, needleDeg);

        const bool wasPeak = peak;
        if (vuDb > 2.0f) peakHold = 0.35f;
        else peakHold = jmax (0.0f, peakHold - dt);
        peak = peakHold > 0.0f;

        if (std::abs (needleDeg - before) > 0.02f || wasPeak != peak)
            repaint (face().translated (0.0f, -3.0f).getSmallestIntegerContainer());
    }

    void PbVuMeter::renderCache (float s)
    {
        const auto f = face();
        const auto fr = f.translated (0.0f, -3.0f);
        const auto area = getLocalBounds().toFloat();
        auto makeImage = [&]
        {
            return Image (Image::ARGB, jmax (1, (int) std::ceil (area.getWidth() * s)), jmax (1, (int) std::ceil (area.getHeight() * s)), true);
        };

        cache = makeImage();
        {
            Graphics g (cache);
            g.addTransform (AffineTransform::scale (s));
            const float rad = 7.0f;
            boxShadow (g, fr, rad, 4.0f, 12.0f, 14.0f, 1.0f, black.withAlpha (0.35f));
            const Colour wall[] = { hex (0xff2e2d2a), hex (0xff4a4843), hex (0xff57554f), hex (0xff63615b), hex (0xff6e6c66) };
            for (int i = 0; i < 5; ++i)
                boxShadow (g, fr, rad, 0.0f, (float) (5 - i), 0.0f, 1.0f, wall[i]);
            boxShadow (g, fr, rad, 0.0f, 0.0f, 0.0f, 1.0f, hex (0xff3e3c37));
            const auto fp = roundRect (fr, rad);
            g.setGradientFill (cssLinear (fr, 180.0f, { { 0.0f, hex (0xffdadad5) }, { 0.55f, hex (0xffa9a7a1) }, { 1.0f, hex (0xff86847e) } }));
            g.fillPath (fp);
            fillTexture (g, fp, Tex::brushed, fr.getPosition());
            insetShadow (g, fr, rad, 0.0f, -2.0f, 2.0f, 0.0f, black.withAlpha (0.25f));
            insetShadow (g, fr, rad, -1.0f, 0.0f, 0.0f, 0.0f, black.withAlpha (0.15f));
            insetShadow (g, fr, rad, 1.0f, 0.0f, 0.0f, 0.0f, white.withAlpha (0.4f));
            insetShadow (g, fr, rad, 0.0f, 1.0f, 0.0f, 0.0f, white.withAlpha (0.9f));

            // Skala
            const auto vf = fr.reduced (8.0f);
            const auto vp = roundRect (vf, 3.0f);
            g.setGradientFill (cssLinear (vf, 180.0f, { { 0.0f, hex (0xfff7f9f6) }, { 0.65f, hex (0xffe6ece9) }, { 1.0f, hex (0xffd4dad7) } }));
            g.fillPath (vp);
            fillRadial (g, vp, vf.getRelativePoint (0.5f, 1.1f), vf.getWidth() * 0.9f, vf.getHeight() * 0.8f,
                        { { 0.0f, rgba (255, 232, 180, 0.55f) }, { 0.7f, rgba (255, 232, 180, 0.0f) } });
            fillTexture (g, vp, Tex::grain, vf.getPosition());
            insetShadow (g, vf, 3.0f, -2.0f, 0.0f, 6.0f, 0.0f, black.withAlpha (0.1f));
            insetShadow (g, vf, 3.0f, 4.0f, 0.0f, 8.0f, 0.0f, black.withAlpha (0.15f));
            insetShadow (g, vf, 3.0f, 0.0f, 8.0f, 14.0f, 0.0f, black.withAlpha (0.45f));
            insetShadow (g, vf, 3.0f, 0.0f, 0.0f, 0.0f, 2.0f, black.withAlpha (0.25f));
            insetShadow (g, vf, 3.0f, 0.0f, 0.0f, 0.0f, 1.0f, hex (0xff2e2d2a));

            g.saveState();
            g.reduceClipRegion (vp);
            const auto o = vf.getPosition();
            auto ang = [] (float db) { return degreesToRadians (needleAngleForDb (db)); };
            auto pt = [&] (float a, float r) { return o + Point<float> (82.0f + r * std::sin (a), 160.0f - r * std::cos (a)); };
            {
                Path arc;
                arc.addCentredArc (o.x + 82.0f, o.y + 160.0f, 110.0f, 110.0f, 0.0f, ang (0.0f), ang (3.0f), true);
                g.setColour (hex (0xffb8321c));
                g.strokePath (arc, PathStrokeType (5.0f));
                Path scale;
                scale.addCentredArc (o.x + 82.0f, o.y + 160.0f, 106.0f, 106.0f, 0.0f, ang (-20.0f), ang (3.0f), true);
                g.setColour (hex (0xff2f4f4a));
                g.strokePath (scale, PathStrokeType (1.0f));
            }
            const TextStyle num { labelFont (9.0f), 0.0f, {}, {}, {} };
            for (float db : { -20.0f, -10.0f, -7.0f, -5.0f, -3.0f, -2.0f, -1.0f, 0.0f, 1.0f, 2.0f, 3.0f })
            {
                const float a = ang (db);
                g.setColour (hex (db > 0.0f ? 0xffb8321c : 0xff2f4f4a));
                g.drawLine (Line<float> (pt (a, 106.0f), pt (a, 115.0f)), 1.4f);
                const auto p = pt (a, 125.0f);
                const String t = db > 0.0f ? "+" + String ((int) db) : String ((int) std::abs (db));
                const auto st = num.withColour (hex (db > 0.0f ? 0xffb8321c : 0xff2e6b60));
                // SVG: y = Grundlinie
                const auto ga = layoutGlyphs (t, st);
                const float w = glyphWidth (ga, st);
                g.setColour (st.colour);
                ga.draw (g, AffineTransform::translation (p.x - w * 0.5f, p.y + 3.0f));
            }
            {
                const TextStyle vu { titleFont (17.0f), 0.0f, hex (0xff1f3a36), {}, {} };
                const auto ga = layoutGlyphs ("VU", vu);
                g.setColour (vu.colour);
                ga.draw (g, AffineTransform::translation (o.x + 82.0f - glyphWidth (ga, vu) * 0.5f, o.y + 86.0f));
                const TextStyle cap { labelFont (8.0f), 1.2f, hex (0xff3c5550), {}, {} };
                const auto gc = layoutGlyphs (caption, cap);
                g.setColour (cap.colour);
                gc.draw (g, AffineTransform::translation (o.x + 82.0f - (glyphWidth (gc, cap) - 1.2f) * 0.5f, o.y + 100.0f));
            }
            g.restoreState();
        }

        for (int lit = 0; lit < 2; ++lit)
        {
            auto img = makeImage();
            Graphics g (img);
            g.addTransform (AffineTransform::scale (s));
            const auto vf = fr.reduced (8.0f);
            const auto vp = roundRect (vf, 3.0f);
            g.saveState();
            g.reduceClipRegion (vp);
            // Nadelkappe
            const auto capBox = Rectangle<float> (vf.getCentreX() - 26.0f, vf.getBottom() + 9.0f - 24.0f, 52.0f, 24.0f);
            Path cp;
            cp.addRoundedRectangle (capBox.getX(), capBox.getY(), capBox.getWidth(), capBox.getHeight(), 24.0f, 24.0f, true, true, false, false);
            {
                Path sh (cp);
                sh.applyTransform (AffineTransform::translation (0.0f, -2.0f));
                blurredFill (g, sh, black.withAlpha (0.35f), 4.0f);
                Path hi (cp);
                hi.applyTransform (AffineTransform::translation (0.0f, -1.0f));
                g.setColour (white.withAlpha (0.35f));
                g.fillPath (hi);
            }
            g.setGradientFill (ColourGradient (hex (0xff5e5c57), 0.0f, capBox.getY(), hex (0xff2e2d2a), 0.0f, capBox.getBottom(), false));
            g.fillPath (cp);
            fillTexture (g, cp, Tex::brushed, capBox.getPosition());
            // Glas
            g.setGradientFill (cssLinear (vf, 158.0f, { { 0.0f, white.withAlpha (0.5f) }, { 0.3f, white.withAlpha (0.12f) }, { 0.31f, white.withAlpha (0.0f) },
                                                         { 0.72f, white.withAlpha (0.0f) }, { 0.73f, white.withAlpha (0.08f) }, { 0.9f, white.withAlpha (0.0f) }, { 1.0f, white.withAlpha (0.0f) } }));
            g.fillPath (vp);
            insetShadow (g, vf, 3.0f, 0.0f, 1.0f, 0.0f, 0.0f, white.withAlpha (0.6f));
            g.restoreState();
            drawIndicator (g, { vf.getRight() - 9.0f - 4.5f, vf.getY() + 9.0f + 4.5f }, 9.0f, ledPeak (lit == 1), lit == 1, false);
            (lit == 1 ? overlayOn : overlayOff) = img;
        }
        cacheScale = s;
    }

    void PbVuMeter::paint (Graphics& g)
    {
        const float s = physicalScale (g);
        if (! cache.isValid() || std::abs (s - cacheScale) > 0.01f)
            renderCache (s);
        const auto t = AffineTransform::scale (1.0f / s);
        g.drawImageTransformed (cache, t);

        const auto vf = face().translated (0.0f, -3.0f).reduced (8.0f);
        g.saveState();
        g.reduceClipRegion (roundRect (vf, 3.0f));
        const auto pivot = Point<float> (vf.getX() + 82.0f, vf.getY() + 160.0f);
        const auto rot = AffineTransform::rotation (degreesToRadians (needleDeg), pivot.x, pivot.y);
        Path red, dark;
        red.addRectangle (pivot.x - 1.0f, pivot.y - 114.0f, 2.0f, 18.0f);
        dark.addRectangle (pivot.x - 1.0f, pivot.y - 96.0f, 2.0f, 96.0f);
        Path all;
        all.addRectangle (pivot.x - 1.0f, pivot.y - 114.0f, 2.0f, 114.0f);
        all.applyTransform (rot.translated (2.0f, 3.0f));
        blurredFill (g, all, black.withAlpha (0.32f), 1.2f);
        g.setColour (hex (0xffb8321c));
        g.fillPath (red, rot);
        g.setColour (hex (0xff141413));
        g.fillPath (dark, rot);
        g.restoreState();

        g.drawImageTransformed (peak ? overlayOn : overlayOff, t);
    }

    //==============================================================================
    // LED-Anzeige

    void PbLedDisplay::setText (const String& m, const String& u)
    {
        if (m != mainText || u != unitText)
        {
            mainText = m;
            unitText = u;
            repaint();
        }
    }

    void PbLedDisplay::paint (Graphics& g)
    {
        const auto r = face();
        const float rad = 4.0f;
        boxShadow (g, r, rad, 3.0f, 10.0f, 12.0f, 8.0f, black.withAlpha (0.25f));
        boxShadow (g, r, rad, 0.0f, 4.0f, 0.0f, 8.0f, hex (0xff5e5c56));
        boxShadow (g, r, rad, 0.0f, 3.0f, 0.0f, 8.0f, hex (0xff77756f));
        boxShadow (g, r, rad, 0.0f, 2.0f, 0.0f, 8.0f, hex (0xff8c8a84));
        boxShadow (g, r, rad, 0.0f, 1.0f, 0.0f, 8.0f, hex (0xffa3a19a));
        boxShadow (g, r, rad, 0.0f, 0.0f, 0.0f, 7.0f, hex (0xffc9c7c0));
        boxShadow (g, r, rad, 0.0f, -1.0f, 0.0f, 6.0f, hex (0xfff4f3ef));
        boxShadow (g, r, rad, 0.0f, 0.0f, 0.0f, 5.0f, hex (0xff8e8c86));
        boxShadow (g, r, rad, 0.0f, 0.0f, 0.0f, 4.0f, hex (0xff1c1b19));
        boxShadow (g, r, rad, 0.0f, 0.0f, 0.0f, 2.0f, hex (0xff3e3c37));

        const auto p = roundRect (r, rad);
        g.setColour (hex (0xff160303));
        g.fillPath (p);
        // farthest-corner-Ellipse um (50 %, 60 %)
        {
            const auto c = r.getRelativePoint (0.5f, 0.6f);
            const float cx = jmin (c.x - r.getX(), r.getRight() - c.x), cy = jmin (c.y - r.getY(), r.getBottom() - c.y);
            const float k = cx / cy;
            const float dx = jmax (c.x - r.getX(), r.getRight() - c.x), dy = jmax (c.y - r.getY(), r.getBottom() - c.y);
            const float ry = std::sqrt (dx * dx / (k * k) + dy * dy), rx = ry * k;
            fillRadial (g, p, c, rx, ry, { { 0.0f, hex (0xff3e0b08) }, { 0.75f, hex (0xff160303) }, { 1.0f, hex (0xff160303) } });
        }
        g.saveState();
        g.reduceClipRegion (p);
        g.setColour (black.withAlpha (0.2f));
        for (float y = r.getY(); y < r.getBottom(); y += 3.0f)
            g.fillRect (r.getX(), y, r.getWidth(), 1.0f);
        g.restoreState();
        insetShadow (g, r, rad, 0.0f, 0.0f, 0.0f, 1.0f, black);
        insetShadow (g, r, rad, 0.0f, 5.0f, 10.0f, 0.0f, black);

        // Ziffern
        {
            const TextStyle big { monoFont (27.0f), 27.0f * 0.06f, hex (0xffff4b32), {}, {} };
            const TextStyle small { monoFont (13.0f), 13.0f * 0.04f, hex (0xffff4b32).withAlpha (0.85f), {}, {} };
            const auto gb = layoutGlyphs (mainText, big);
            const auto gs = layoutGlyphs (unitText, small);
            const float ws = glyphWidth (gs, small), wb = glyphWidth (gb, big);
            const float right = r.getRight() - 12.0f;
            const float xs = right - ws, xb = xs - (unitText.isEmpty() ? 0.0f : 6.0f) - wb;
            auto baseFor = [&] (const TextStyle& st, float px)
            {
                const float asc = st.font.getAscent(), desc = st.font.getDescent();
                return r.getCentreY() - px * 0.5f + (px - (asc + desc)) * 0.5f + asc;
            };
            const auto tb = AffineTransform::translation (xb, baseFor (big, 27.0f));
            const auto ts = AffineTransform::translation (xs, baseFor (small, 13.0f));
            g.saveState();
            g.reduceClipRegion (p);
            drawGlowText (g, gb, tb, rgba (255, 40, 20, 0.55f), 14.0f);
            drawGlowText (g, gb, tb, rgba (255, 90, 60, 0.95f), 5.0f);
            drawGlowText (g, gs, ts, rgba (255, 40, 20, 0.55f * 0.85f), 14.0f);
            drawGlowText (g, gs, ts, rgba (255, 90, 60, 0.95f * 0.85f), 5.0f);
            g.setColour (big.colour);
            gb.draw (g, tb);
            g.setColour (small.colour);
            gs.draw (g, ts);
            g.restoreState();
        }

        g.setGradientFill (cssLinear (r, 170.0f, { { 0.0f, white.withAlpha (0.2f) }, { 0.38f, white.withAlpha (0.05f) }, { 0.39f, white.withAlpha (0.0f) }, { 1.0f, white.withAlpha (0.0f) } }));
        g.fillPath (p);
    }

    //==============================================================================
    // Plattenspieler

    namespace
    {
        const Point<float> platterCentre { 150.0f, 114.0f };
        const Point<float> armPivot { 310.0f, 46.0f };
    }

    void PbTurntable::setState (const State& s, bool smoothArm)
    {
        const bool turned = std::abs (s.turns - state.turns) > 1.0e-5f;
        const bool labelChanged = s.title != state.title || s.line1 != state.line1 || s.line2 != state.line2;
        const auto key = String (s.rpm) + "|" + s.name;
        state = s;

        float arm = shownArm;
        if (shownArm < -999.0f || ! smoothArm)
            arm = s.armDeg;
        else
            arm += (s.armDeg - arm) * 0.12f;
        const bool armMoved = std::abs (arm - shownArm) > 0.005f;
        shownArm = arm;

        if (turned || labelChanged || armMoved || key != overlayKey)
            repaint();
    }

    void PbTurntable::renderStatic (float s)
    {
        const Rectangle<float> win (0.0f, 0.0f, 348.0f, 228.0f);
        background = Image (Image::ARGB, (int) std::ceil (348.0f * s), (int) std::ceil (228.0f * s), true);
        Graphics g (background);
        g.addTransform (AffineTransform::scale (s));

        // Fenster
        const auto wp = roundRect (win, 8.0f);
        g.setGradientFill (cssLinear (win, 160.0f, { { 0.0f, hex (0xff2e323a) }, { 1.0f, hex (0xff14161a) } }));
        g.fillPath (wp);
        fillTexture (g, wp, Tex::grain, {});
        g.saveState();
        g.reduceClipRegion (wp);
        g.setColour (white.withAlpha (0.03f));
        for (float y = 0.0f; y < 228.0f; y += 10.0f)
            g.fillRect (0.0f, y, 348.0f, 2.0f);
        g.restoreState();
        fillRadial (g, wp, win.getRelativePoint (0.45f, 0.5f), 348.0f * 0.7f, 228.0f * 0.6f,
                    { { 0.0f, rgba (120, 130, 150, 0.18f) }, { 0.7f, rgba (120, 130, 150, 0.0f) } });
        insetShadow (g, win, 8.0f, 0.0f, 0.0f, 0.0f, 1.0f, black);
        insetShadow (g, win, 8.0f, 0.0f, 4.0f, 12.0f, 0.0f, black.withAlpha (0.9f));

        // Teller mit Stroboskop
        const auto c = platterCentre;
        circleShadow (g, c, 106.0f, 4.0f, 10.0f, 16.0f, 0.0f, black.withAlpha (0.75f));
        g.setColour (black);
        g.fillPath (circle (c, 107.0f));
        {
            const auto area = Rectangle<float> (c.x - 106.0f, c.y - 106.0f, 212.0f, 212.0f);
            const float dk = 106.0f * MathConstants<float>::sqrt2;
            auto img = shade (area, s, 3, [&] (float x, float y)
            {
                const float d = Point<float> (x, y).getDistanceFrom (c);
                if (d > 106.5f || d < 98.0f) return Colours::transparentBlack;
                Colour col = std::fmod (cssAngle (c, x, y), 2.8f) < 1.4f ? hex (0xffe2e2de) : hex (0xff3e3d3a);
                const float t = d / dk;
                col = col.overlaidWith (black.withAlpha (t < 0.66f ? 0.0f : (t - 0.66f) / 0.34f * 0.25f));
                if (d > 105.0f) col = col.overlaidWith (white.withAlpha (0.3f));
                return col.withMultipliedAlpha (coverage (106.0f - d));
            });
            drawShaded (g, img, area, s);
        }

        // Platte mit Rillen, Spurtrennringen und feststehendem Glanz
        {
            const auto area = Rectangle<float> (c.x - 100.0f, c.y - 100.0f, 200.0f, 200.0f);
            const float fc = 100.0f * MathConstants<float>::sqrt2;
            const std::vector<std::pair<float, Colour>> sheen {
                { 0.0f, white.withAlpha (0.0f) }, { 22.0f, white.withAlpha (0.0f) }, { 40.0f, white.withAlpha (0.16f) }, { 58.0f, white.withAlpha (0.03f) },
                { 64.0f, white.withAlpha (0.0f) }, { 196.0f, white.withAlpha (0.0f) }, { 220.0f, white.withAlpha (0.12f) }, { 240.0f, white.withAlpha (0.02f) },
                { 246.0f, white.withAlpha (0.0f) }, { 360.0f, white.withAlpha (0.0f) } };
            auto ring = [] (float t, float a, float b, float alpha)   // weiche Kanten wie CSS (0,5 % Übergang)
            {
                if (t < a - 0.005f || t > b + 0.005f) return 0.0f;
                if (t < a) return alpha * (t - (a - 0.005f)) / 0.005f;
                if (t > b) return alpha * ((b + 0.005f) - t) / 0.005f;
                return alpha;
            };
            record = shade (area, s, 3, [&] (float x, float y)
            {
                const float d = Point<float> (x, y).getDistanceFrom (c);
                if (d > 100.5f) return Colours::transparentBlack;
                Colour col = std::fmod (d, 1.4f) < 0.7f ? hex (0xff0e0e0f) : hex (0xff1e1e20);
                const float t = d / fc;
                const float rings = ring (t, 0.355f, 0.365f, 0.07f) + ring (t, 0.625f, 0.635f, 0.06f);
                col = col.overlaidWith (white.withAlpha (rings));
                if (d > 98.5f) col = hex (0xff050505);
                const float mask = jlimit (0.0f, 1.0f, (t - 0.34f) / 0.02f);
                float a = cssAngle (c, x, y) - 10.0f;
                if (a < 0.0f) a += 360.0f;
                col = col.overlaidWith (lerpStops (sheen, a).withMultipliedAlpha (mask));
                return col.withMultipliedAlpha (coverage (100.0f - d));
            });
            drawShaded (g, record, area, s);
        }

        // Tonarm-Lager
        {
            const auto pc = armPivot;
            circleShadow (g, pc, 19.0f, 4.0f, 8.0f, 10.0f, 0.0f, black.withAlpha (0.65f));
            g.setColour (white.withAlpha (0.08f));
            g.fillPath (annulus (pc, 19.0f, 23.0f));
            g.setColour (hex (0xff1e2024));
            g.fillPath (annulus (pc, 19.0f, 22.0f));
            g.setGradientFill (radialGradient (pc, 19.0f, { { 0.0f, hex (0xff2a2a28) }, { 5.0f / 19.0f, hex (0xff2a2a28) }, { 5.5f / 19.0f, hex (0xff9a9994) },
                                                            { 9.0f / 19.0f, hex (0xfff2f2ef) }, { 15.0f / 19.0f, hex (0xff7e7d78) }, { 18.0f / 19.0f, hex (0xffc8c7c2) }, { 1.0f, hex (0xffc8c7c2) } }));
            g.fillPath (circle (pc, 19.0f));
        }
        cacheScale = s;
        overlayKey = {};
        armImageDeg = -1000.0f;
    }

    void PbTurntable::renderOverlay (float s)
    {
        overlay = Image (Image::ARGB, (int) std::ceil (348.0f * s), (int) std::ceil (228.0f * s), true);
        Graphics g (overlay);
        g.addTransform (AffineTransform::scale (s));

        const TextStyle lampText { labelFont (9.5f), 0.57f, hex (0xffc3c7ce), {}, {} };
        float x = 266.0f;
        const char* names[] = { "33", "45", "78" };
        for (int i = 0; i < 3; ++i)
        {
            const bool on = i == state.rpm;
            const float tw = textWidth (names[i], lampText);
            const float w = jmax (12.0f, tw);
            drawIndicator (g, { x + w * 0.5f, 182.0f + 6.0f }, 12.0f, rpmLamp (on), on, true);
            drawText (g, names[i], lampText.withColour (hex (on ? 0xffffd27a : 0xffc3c7ce)), { x - 4.0f, 182.0f + 16.0f, w + 8.0f, 9.5f });
            x += w + 12.0f;
        }
        if (state.name.isNotEmpty())
            drawText (g, ds::alu::upper (state.name), styles::engSmall().withColour (hex (0xffc9ccd2)).withAlpha (1.0f), { 14.0f, 12.0f, 200.0f, 10.0f },
                      Justification::left);

        // Glasreflex
        const Rectangle<float> win (0.0f, 0.0f, 348.0f, 228.0f);
        const auto wp = roundRect (win, 8.0f);
        g.setGradientFill (cssLinear (win, 118.0f, { { 0.0f, white.withAlpha (0.09f) }, { 0.28f, white.withAlpha (0.03f) }, { 0.285f, white.withAlpha (0.0f) }, { 1.0f, white.withAlpha (0.0f) } }));
        g.fillPath (wp);
        overlayKey = String (state.rpm) + "|" + state.name;
    }

    void PbTurntable::renderArm (float s)
    {
        arm = Image (Image::ARGB, (int) std::ceil (348.0f * s), (int) std::ceil (228.0f * s), true);
        Graphics g (arm);
        g.addTransform (AffineTransform::scale (s));
        const auto rot = AffineTransform::rotation (degreesToRadians (shownArm), armPivot.x, armPivot.y);
        const auto o = armPivot;

        const Rectangle<float> cw (o.x - 11.0f, o.y - 58.0f, 22.0f, 30.0f);
        const Rectangle<float> tube (o.x - 2.5f, o.y - 30.0f, 5.0f, 196.0f);
        const Rectangle<float> shell (o.x - 9.0f, o.y + 160.0f, 18.0f, 28.0f);
        Path pcw, ptube, pshell;
        pcw.addRoundedRectangle (cw, 4.0f);
        ptube.addRoundedRectangle (tube, 2.5f);
        pshell.addRoundedRectangle (shell.getX(), shell.getY(), shell.getWidth(), shell.getHeight(), 4.0f, 4.0f, true, true, true, true);

        auto shadowOf = [&] (Path p, float alpha)
        {
            p.applyTransform (rot.translated (5.0f, 7.0f));
            blurredFill (g, p, black.withAlpha (alpha), 6.0f);
        };
        auto horiz = [&] (Rectangle<float> r, const std::vector<std::pair<float, Colour>>& stops)
        {
            ColourGradient cg;
            cg.point1 = Point<float> (r.getX(), r.getCentreY()).transformedBy (rot);
            cg.point2 = Point<float> (r.getRight(), r.getCentreY()).transformedBy (rot);
            for (auto& st : stops) cg.addColour (st.first, st.second);
            return cg;
        };

        shadowOf (pcw, 0.55f);
        {
            Path p (pcw);
            p.applyTransform (rot);
            g.setGradientFill (horiz (cw, { { 0.0f, hex (0xff161615) }, { 0.35f, hex (0xff4e4c48) }, { 0.45f, hex (0xff7a7873) }, { 0.7f, hex (0xff2a2927) }, { 1.0f, hex (0xff121211) } }));
            g.fillPath (p);
            g.saveState();
            g.reduceClipRegion (p);
            g.setColour (white.withAlpha (0.06f));
            for (float y = cw.getY(); y < cw.getBottom(); y += 3.0f)
            {
                Path line;
                line.addRectangle (cw.getX(), y, cw.getWidth(), 1.0f);
                g.fillPath (line, rot);
            }
            g.restoreState();
        }
        shadowOf (ptube, 0.6f);
        {
            Path p (ptube);
            p.applyTransform (rot);
            g.setGradientFill (horiz (tube, { { 0.0f, hex (0xff6e6e69) }, { 0.3f, hex (0xffd8d8d4) }, { 0.45f, white }, { 0.75f, hex (0xffa8a8a3) }, { 1.0f, hex (0xff6a6a65) } }));
            g.fillPath (p);
        }
        shadowOf (pshell, 0.6f);
        {
            Path p (pshell);
            p.applyTransform (rot);
            g.setGradientFill (horiz (shell, { { 0.0f, hex (0xff252524) }, { 0.4f, hex (0xff5e5c58) }, { 0.5f, hex (0xff8a8884) }, { 1.0f, hex (0xff2a2a28) } }));
            g.fillPath (p);
            const Rectangle<float> stylus (o.x - 4.0f, shell.getBottom() - 3.0f, 8.0f, 6.0f);
            Path sp;
            sp.addRoundedRectangle (stylus, 2.0f);
            sp.applyTransform (rot);
            g.setGradientFill (horiz (stylus, { { 0.0f, hex (0xffb86a08) }, { 0.5f, hex (0xfff5a623) }, { 1.0f, hex (0xffb86a08) } }));
            g.fillPath (sp);
        }
        armImageDeg = shownArm;
    }

    void PbTurntable::paint (Graphics& g)
    {
        const float k = (float) getWidth() / 348.0f;
        const float s = physicalScale (g) * k;
        if (std::abs (s - cacheScale) > 0.01f || ! background.isValid())
            renderStatic (s);
        if (overlayKey != String (state.rpm) + "|" + state.name)
            renderOverlay (s);
        if (std::abs (armImageDeg - shownArm) > 0.004f)
            renderArm (s);

        g.addTransform (AffineTransform::scale (k));
        const auto inv = AffineTransform::scale (1.0f / s);
        g.drawImageTransformed (background, inv);

        // Label (dreht mit der Platte)
        {
            const auto c = platterCentre;
            const float angle = state.turns * MathConstants<float>::twoPi;
            g.setColour (black.withAlpha (0.4f));
            g.fillPath (annulus (c, 38.0f, 39.0f));
            const auto lp = circle (c, 38.0f);
            g.setGradientFill (radialGradient (c, 38.0f * MathConstants<float>::sqrt2, { { 0.0f, hex (0xffbc5a1e) }, { 0.8f, hex (0xff93400f) }, { 1.0f, hex (0xff93400f) } }));
            g.fillPath (lp);
            fillTexture (g, lp, Tex::grain, c.translated (-38.0f, -38.0f));
            g.setColour (white.withAlpha (0.06f));
            g.fillPath (annulus (c, 35.0f, 38.0f));

            g.saveState();
            g.addTransform (AffineTransform::rotation (angle, c.x, c.y));
            const TextStyle t1 { titleFont (7.5f), 0.6f, hex (0xfffff1dc), {}, {} };
            drawText (g, state.title, t1, { c.x - 38.0f, c.y - 21.0f, 76.0f, 7.5f });
            const TextStyle t2 { labelFont (6.0f), 0.36f, hex (0xfffff1dc), {}, {} };
            drawText (g, state.line1, t2, { c.x - 28.0f, c.y + 7.0f, 56.0f, 8.1f });
            drawText (g, state.line2, t2, { c.x - 28.0f, c.y + 15.1f, 56.0f, 8.1f });
            g.restoreState();

            circleShadow (g, c, 3.5f, 1.0f, 2.0f, 2.0f, 0.0f, black.withAlpha (0.5f));
            const auto spindle = Rectangle<float> (c.x - 3.5f, c.y - 3.5f, 7.0f, 7.0f);
            const auto hc = spindle.getRelativePoint (0.4f, 0.35f);
            g.setGradientFill (radialGradient (hc, hc.getDistanceFrom (spindle.getBottomRight()), { { 0.0f, white }, { 0.7f, hex (0xff9a9994) }, { 1.0f, hex (0xff9a9994) } }));
            g.fillEllipse (spindle);
        }

        g.drawImageTransformed (arm, inv);
        g.drawImageTransformed (overlay, inv);
    }

    //==============================================================================
    PbLookAndFeel::PbLookAndFeel()
        : resources (std::make_unique<SharedResourcePointer<PultAssets>>())
    {
        setColour (TooltipWindow::backgroundColourId, hex (0xff1e1d1b));
        setColour (TooltipWindow::textColourId, hex (0xffeceae5));
        setColour (TooltipWindow::outlineColourId, hex (0xff46443e));
    }

    PbLookAndFeel::~PbLookAndFeel() = default;

    Typeface::Ptr PbLookAndFeel::getTypefaceForFont (const Font& f)
    {
        if (f.getTypefaceName() == Font::getDefaultSansSerifFontName())
            return assets().label;
        return LookAndFeel_V4::getTypefaceForFont (f);
    }

    void PbLookAndFeel::drawTooltip (Graphics& g, const String& text, int width, int height)
    {
        const auto r = Rectangle<float> ((float) width, (float) height);
        g.setColour (findColour (TooltipWindow::backgroundColourId));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (findColour (TooltipWindow::outlineColourId));
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
        g.setColour (findColour (TooltipWindow::textColourId));
        g.setFont (labelFont (12.0f));
        g.drawFittedText (text, Rectangle<int> (width, height).reduced (8, 4), Justification::centredLeft, 4);
    }

    Rectangle<int> PbLookAndFeel::getTooltipBounds (const String& tip, Point<int> pos, Rectangle<int> parent)
    {
        const float tipWidth = textWidth (tip, { labelFont (12.0f), 0.0f, {}, {}, {} });
        const int w = jmin (320, (int) std::ceil (tipWidth) + 18);
        const int lines = jmax (1, (int) std::ceil (tipWidth / 300.0f));
        const int h = 10 + lines * 16;
        return Rectangle<int> (pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 24,
                               pos.y > parent.getCentreY() ? pos.y - (h + 6) : pos.y + 6, w, h).constrainedWithin (parent);
    }
}
