#pragma once

// Studio-Pult-Optik von FH Vinyl und FH Vinyl 2 (gemeinsam, kanonisch in FH Vinyl; FH Vinyl 2 übernimmt sie mit
// sync-core.ps1). Heller Lack, schwarze Regler mit Chrom-Rändel, Leuchttasten mit Milchglas, Metalltasten,
// Kippschalter, Drehschalter, VU-Meter, LED-Anzeige und Plattenspieler. Alles selbst gezeichnet; Schriften
// (Archivo, Archivo Narrow, Share Tech Mono, SIL OFL) und Texturen kommen aus Resources/pult über BinaryData.
// Maße und Farben folgen dem Design-Handoff (panel.css): 1 Einheit = 1 CSS-Pixel.

#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>
#include <map>

namespace vskin
{
    //==============================================================================
    // Schriften und Texturen

    enum class Tex { lack, brushed, grain };

    juce::Font titleFont (float px);   // Archivo ExtraBold 800
    juce::Font labelFont (float px);   // Archivo Narrow Bold 700
    juce::Font monoFont (float px);    // Share Tech Mono
    const juce::Image& texture (Tex);

    /** Textstil wie im CSS: Schrift, Laufweite in px, Farbe und bis zu zwei scharfe Schatten (0 1px hell, 0 -0.5px dunkel). */
    struct TextStyle
    {
        juce::Font font { juce::FontOptions() };
        float tracking = 0.0f;
        juce::Colour colour;
        juce::Colour shadowDown = juce::Colours::transparentBlack;   // 0 1px 0
        juce::Colour shadowUp = juce::Colours::transparentBlack;     // 0 -0.5px 0

        TextStyle withColour (juce::Colour c) const          { auto t = *this; t.colour = c; return t; }
        TextStyle withAlpha (float a) const;
    };

    namespace styles
    {
        TextStyle eng();        // Gravur 11 px
        TextStyle engSmall();   // Gravur 10 px
        TextStyle value();      // Share Tech Mono 10,5 px
        TextStyle toggle (bool active);    // Kippschalter-Beschriftung 10 px
        TextStyle title();      // Archivo 800 21 px
    }

    float textWidth (const juce::String&, const TextStyle&);
    /** Zeichnet eine Textzeile wie eine CSS-Zeilenbox (Höhe = Zeilenhöhe, Text senkrecht darin zentriert).
        maxWidth > 0: ist der Text breiter, wird zuerst die Laufweite bis auf 0 verringert, dann die Schrift
        waagrecht gestaucht (höchstens auf 80 %), bis er passt. Text, der passt, bleibt unverändert. */
    void drawText (juce::Graphics&, const juce::String&, const TextStyle&, juce::Rectangle<float> lineBox,
                   juce::Justification horizontal = juce::Justification::centred, float maxWidth = 0.0f);

    //==============================================================================
    // Zeichen-Hilfen (CSS -> JUCE)

    juce::Path roundRect (juce::Rectangle<float>, float radius);
    juce::Path circle (juce::Point<float> c, float r);
    /** box-shadow außen: Form um spread gewachsen, um (dx, dy) verschoben, blur weich. */
    void boxShadow (juce::Graphics&, juce::Rectangle<float>, float radius, float dx, float dy, float blur, float spread, juce::Colour);
    /** box-shadow inset auf einem abgerundeten Rechteck. */
    void insetShadow (juce::Graphics&, juce::Rectangle<float>, float radius, float dx, float dy, float blur, float spread, juce::Colour);
    void fillTexture (juce::Graphics&, const juce::Path&, Tex, juce::Point<float> origin, float opacity = 1.0f);
    /** CSS linear-gradient mit Winkel (0 = nach oben, 90 = nach rechts) über die Fläche. */
    juce::ColourGradient cssLinear (juce::Rectangle<float>, float angleDeg, const std::vector<std::pair<float, juce::Colour>>& stops);
    /** CSS radial-gradient (Ellipse rx, ry um c), gefüllt in die Form. */
    void fillRadial (juce::Graphics&, const juce::Path& shape, juce::Point<float> c, float rx, float ry,
                     const std::vector<std::pair<float, juce::Colour>>& stops);

    //==============================================================================
    // Statische Pult-Teile (werden im Editor einmal in ein Bild gerendert)

    void drawHousing (juce::Graphics&, juce::Rectangle<float> window);         // Gehäuse + Frontplatte (8 px eingerückt)
    void drawScrew (juce::Graphics&, juce::Point<float> topLeft);
    void drawLogo (juce::Graphics&, juce::Point<float> topLeft);
    void drawHSep (juce::Graphics&, float x, float y, float w);
    void drawVSep (juce::Graphics&, float x, float y, float h);
    void drawBracket (juce::Graphics&, float x, float y, float w, const juce::String& text);
    void drawTurntableFrame (juce::Graphics&, juce::Rectangle<float>);         // Ringe außen um das Plattenspieler-Fenster
    /** Faderhaus-Marke (20 x 20, auf box skaliert) mit Farbe und Prägung eines Textstils. */
    void drawFaderhausMark (juce::Graphics&, juce::Rectangle<float> box, const TextStyle&);
    /** Kopfzeile links: Logo, Faderhaus-Marke, Titel, Untertitel. face = Frontplatte. */
    void drawHeader (juce::Graphics&, juce::Rectangle<float> face, const juce::String& title, const juce::String& subtitle);

    //==============================================================================
    /** Grafik-Effekt für Bypass (entsättigt) und ausgegraute Bedienelemente. */
    class StateEffect : public juce::ImageEffectFilter
    {
    public:
        float saturation = 1.0f, brightness = 1.0f, contrast = 1.0f, alpha = 1.0f;
        void applyEffect (juce::Image&, juce::Graphics&, float scaleFactor, float alpha) override;
    };

    /** Basis aller Bedienelemente: sichtbare Fläche plus Rand für Schatten und Lichthof. */
    class PultControl : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit PultControl (int padding) : pad (padding) { setBufferedToImage (true); }

        /** Setzt die sichtbare Fläche (Layout-Box aus dem Handoff) in Eltern-Koordinaten. */
        void setFace (juce::Rectangle<float> faceInParent);
        juce::Rectangle<float> face() const;    // in eigenen Koordinaten
        virtual juce::Point<float> preferredSize() const { return { 10.0f, 10.0f }; }

        /** Bypass-Entsättigung und Ausgrauen (Deckkraft + Graustufen); ausgegraute Elemente sind nicht bedienbar. */
        void setLook (bool bypassed, bool dimmed);
        bool isDimmed() const noexcept { return dimmed; }
        bool hitTest (int x, int y) override;

    protected:
        virtual float dimAlpha() const { return 0.45f; }
        int pad;
        juce::Rectangle<float> faceSize;
        bool bypassed = false, dimmed = false;

    private:
        StateEffect effect;
    };

    //==============================================================================
    /** Regler: Chrom-Rändel, schwarze Kappe, feststehende Spiegelung. Zelle 72 breit: Beschriftung, Regler, Wert. */
    class PbKnob : public PultControl
    {
    public:
        enum class Scale { linear, log };
        enum class Unit { percent, db, hz, seconds };

        PbKnob (juce::RangedAudioParameter&, const juce::String& label, Unit, Scale = Scale::linear, bool small = false);

        juce::Point<float> preferredSize() const override;
        void setCellWidth (float w) { cellWidth = w; }
        void paint (juce::Graphics&) override;
        void mouseEnter (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool hitTest (int x, int y) override;

        juce::String valueText() const;
        float knobRadius() const noexcept { return small ? 22.0f : 27.0f; }

    private:
        float toNorm (float v) const;
        float fromNorm (float n) const;
        juce::Point<float> knobCentre() const;
        void setNorm (float n);

        juce::RangedAudioParameter& param;
        juce::String label;
        Unit unit;
        Scale scale;
        bool small;
        float cellWidth = 72.0f;
        float value = 0.0f;
        bool hover = false, dragging = false;
        float dragStartNorm = 0.0f, dragStartY = 0.0f;
        juce::ParameterAttachment attachment;
    };

    /** Zeichnet einen Regler. angle in Grad, -135..135. */
    void drawKnob (juce::Graphics&, juce::Point<float> centre, bool small, float angleDeg, bool active);

    //==============================================================================
    /** Leuchttaste: Metallfassung, Milchglas, Glühlampe. Steht 3 px hoch, beim Drücken bündig. */
    class PbLampButton : public PultControl
    {
    public:
        enum class Tint { amber, green, red };

        PbLampButton (const juce::String& text, Tint, bool slim = false);

        juce::Point<float> preferredSize() const override;
        void setMinWidth (float w) { minWidth = w; }
        /** Zahnrad statt Text (Einstellungen / Sprache im Kopf), quadratisch 36 x 36. */
        void setGear() { gear = true; }
        void setOn (bool shouldBeOn) { if (on != shouldBeOn) { on = shouldBeOn; repaint(); } }
        bool isOn() const noexcept { return on; }

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

        std::function<void()> onClick;

    private:
        float dimAlpha() const override { return 0.5f; }
        juce::String text;
        Tint tint;
        bool slim, on = false, pressed = false, gear = false;
        float minWidth;
    };

    /** Gruppe von Leuchttasten an einem Auswahl-Parameter: genau eine leuchtet. */
    class PbChoiceLamps
    {
    public:
        PbChoiceLamps (juce::RangedAudioParameter&, const juce::StringArray& texts, PbLampButton::Tint = PbLampButton::Tint::amber, bool slim = false);
        juce::OwnedArray<PbLampButton> buttons;
        int selected() const noexcept { return current; }

    private:
        juce::RangedAudioParameter& param;
        int current = 0;
        juce::ParameterAttachment attachment;
    };

    /** Leuchttaste an einem Bool-Parameter (Bypass, RIAA, Mono-Bass). */
    class PbLampToggle : public PbLampButton
    {
    public:
        PbLampToggle (juce::RangedAudioParameter&, const juce::String& text, Tint);

    private:
        juce::ParameterAttachment attachment;
    };

    //==============================================================================
    /** Metalltaste: gebürstete Kappe, steht 4 px hoch in einem dunklen Schacht. STOP mit rotem Quadrat, sonst mit LED. */
    class PbMetalButton : public PultControl
    {
    public:
        enum class Kind { stop, led };

        PbMetalButton (juce::RangedAudioParameter&, const juce::StringArray& lines, Kind);
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;

    private:
        juce::StringArray lines;
        Kind kind;
        bool on = false;
        juce::ParameterAttachment attachment;
    };

    //==============================================================================
    /** Kippschalter (34 × 58) mit Beschriftung an beiden Enden; senkrecht oder waagerecht. */
    class PbToggle : public PultControl
    {
    public:
        /** firstValue: Parameterwert (0/1), bei dem der Hebel zur ersten Beschriftung (oben bzw. links) zeigt. */
        PbToggle (juce::RangedAudioParameter&, const juce::String& first, const juce::String& second, bool horizontal, int firstValue);

        juce::Point<float> preferredSize() const override;
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        bool atFirst() const noexcept { return state == firstValue; }

    private:
        juce::String first, second;
        bool horizontal;
        int firstValue, state = 0;
        juce::ParameterAttachment attachment;
    };

    /** rotation: Drehung des Schalters in Bogenmass (waagerecht = pi/2), damit Schatten trotzdem nach rechts unten fallen. */
    void drawToggleSwitch (juce::Graphics&, juce::Rectangle<float> box34x58, bool leverUp, float rotation = 0.0f);

    //==============================================================================
    /** Drehschalter: Chromnabe, Bakelit-Zeigerkopf, Stufen im Radius 42 rundherum, Beschriftung darunter. */
    class PbRotarySelector : public PultControl
    {
    public:
        PbRotarySelector (juce::RangedAudioParameter&, const juce::StringArray& labels, juce::Array<float> anglesDeg, const juce::String& caption);

        juce::Point<float> preferredSize() const override { return { 104.0f, 105.0f }; }
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        int selected() const noexcept { return current; }

    private:
        float dimAlpha() const override { return 0.42f; }
        juce::Rectangle<float> optionBox (int i) const;
        juce::StringArray labels;
        juce::Array<float> angles;
        juce::String caption;
        int current = 0;
        juce::ParameterAttachment attachment;
    };

    //==============================================================================
    /** VU-Meter 180 × 140: gebürsteter Rahmen, hinterleuchtete Skala, Nadel mit Mechanik, Spitzen-LED, Glas. */
    class PbVuMeter : public PultControl
    {
    public:
        PbVuMeter();
        void setCaption (const juce::String&);
        /** Gleichgerichteter Mittelwert aus der DSP (~300 ms). 0 VU = -18 dBFS RMS. Aufruf mit dt Sekunden Abstand. */
        void setLevel (float rectifiedAverage, float dt);
        void paint (juce::Graphics&) override;
        void resized() override { cache = {}; }
        static float needleAngleForDb (float db);

    private:
        void renderCache (float scale);
        juce::String caption;
        float needleDeg = -48.0f, velocity = 0.0f, peakHold = 0.0f;
        bool peak = false;
        juce::Image cache, overlayOn, overlayOff;
        float cacheScale = 0.0f;
    };

    //==============================================================================
    /** LED-Anzeige: Rauchglas in erhabenem Rahmen, rote Ziffern mit Glühen. */
    class PbLedDisplay : public PultControl
    {
    public:
        PbLedDisplay() : PultControl (16) { setInterceptsMouseClicks (false, false); }
        void setText (const juce::String& main, const juce::String& unit);
        void paint (juce::Graphics&) override;

    private:
        juce::String mainText, unitText;
    };

    //==============================================================================
    /** Kleine Textzeile (z.B. Statuszeile, Gravur mit veränderlicher Deckkraft). */
    class PbText : public juce::Component
    {
    public:
        PbText (TextStyle s, juce::Justification j) : style (std::move (s)), just (j) { setInterceptsMouseClicks (false, false); }
        void setText (const juce::String& t) { if (t != text) { text = t; repaint(); } }
        void setTextAlpha (float a) { if (a != alpha) { alpha = a; repaint(); } }
        void paint (juce::Graphics& g) override { drawText (g, text, style.withAlpha (alpha), getLocalBounds().toFloat(), just); }

    private:
        TextStyle style;
        juce::Justification just;
        juce::String text;
        float alpha = 1.0f;
    };

    //==============================================================================
    /** Plattenspieler-Fenster (Geometrie 348 × 228, wird auf die Komponentengröße skaliert). */
    class PbTurntable : public juce::Component
    {
    public:
        struct State
        {
            float turns = 0.0f;           // Drehwinkel der Platte in Umdrehungen
            int rpm = 0;                  // 0 = 33, 1 = 45, 2 = 78
            float armDeg = 37.0f;         // Tonarm-Winkel (im Uhrzeigersinn von senkrecht)
            juce::String title = "FH VINYL", line1, line2, name;
        };

        PbTurntable() { setInterceptsMouseClicks (false, false); }
        /** armSmoothing: true = Tonarm gleitet weich zum Zielwinkel (Aufruf mit 60 Hz). */
        void setState (const State&, bool armSmoothing = true);
        void paint (juce::Graphics&) override;
        void resized() override { cacheScale = 0.0f; }

    private:
        void renderStatic (float scale);
        void renderOverlay (float scale);
        void renderArm (float scale);
        State state;
        float shownArm = -1000.0f;
        juce::Image background, record, pivot, overlay, arm;
        float cacheScale = 0.0f, armImageDeg = -1000.0f;
        juce::String overlayKey;
    };

    //==============================================================================
    struct PultAssets;

    /** LookAndFeel des Pults: Archivo Narrow als Standardschrift, Tooltips im Pult-Stil.
        Hält Schriften und Texturen, solange der Editor lebt - im Editor als erstes Mitglied anlegen. */
    class PbLookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        PbLookAndFeel();
        ~PbLookAndFeel() override;
        juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
        void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
        juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;

    private:
        std::unique_ptr<juce::SharedResourcePointer<PultAssets>> resources;
    };
}
