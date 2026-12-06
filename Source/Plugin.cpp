#include "PbPlugin.h"
#include "VinylDsp.h"
#include "VinylSkin.h"
#include "ClassicPresetBar.h"
#include "AluLookAndFeel.h"

using namespace juce;

namespace
{
    const StringArray barChoices { "1/8", "1/4", "1/2", "1", "2", "4" };
    constexpr float barValues[] = { 0.125f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f };

    // Auswahl als Schlüssel (Reihenfolge = gespeicherter Index, nie ändern)
    const StringArray warpModelChoices { "choice.warpModel.bowl", "choice.warpModel.saddle", "choice.warpModel.wave" };
    const StringArray slowFormatChoices { "choice.slowFormat.time", "choice.slowFormat.bars" };
    const StringArray phaseModChoices { "choice.phaseMod.rotation", "choice.phaseMod.random", "choice.phaseMod.signal" };

    String utf8 (const char* s) { return String (CharPointer_UTF8 (s)); }
}

/** FH Vinyl 2: Schneid- und Wiedergabekette einer Schallplatte (große Fassung, Pult-Optik). DSP-Kern wie FH Vinyl. */
class Vinyl2Processor : public pb::Processor
{
public:
    Vinyl2Processor() : pb::Processor (createLayout()) {}

    static pb::Layout createLayout()
    {
        pb::Layout layout;
        layout.add (pb::choiceParam ("decade", "param.decade", { "1930", "1950", "1960", "1970", "1980", "2000" }, 3));
        layout.add (pb::choiceParam ("generation", "param.generation", { "Lacquer", "Print" }, 1));
        layout.add (pb::choiceParam ("turntable", "param.turntable", { "Studio", "DJ" }, 0));
        layout.add (pb::choiceParam ("cartridge", "param.cartridge", { "MM", "MC", "DJ" }, 0));
        layout.add (pb::choiceParam ("rpm", "param.rpm", { "33", "45", "78" }, 0));

        layout.add (pb::percentParam ("noise", "param.noise", 0.25f));
        layout.add (pb::percentParam ("density", "param.density", 0.4f));
        layout.add (pb::percentParam ("clicks", "param.clicks", 0.15f));
        layout.add (pb::percentParam ("scratch", "param.scratch", 0.0f));
        layout.add (pb::percentParam ("mechanical", "param.mechanical", 0.15f));
        layout.add (pb::percentParam ("electrical", "param.electrical", 0.0f));
        layout.add (pb::choiceParam ("hum", "param.hum", { "50 Hz", "60 Hz" }, 0));

        layout.add (pb::floatParam ("wowRate", "param.wowRate", 0.1f, 6.0f, 0.55f, "Hz", 1.0f, 2));
        layout.add (pb::percentParam ("wowDepth", "param.wowDepth", 0.1f));
        layout.add (pb::floatParam ("flutterRate", "param.flutterRate", 2.0f, 30.0f, 8.0f, "Hz", 8.0f, 1));
        layout.add (pb::percentParam ("flutterDepth", "param.flutterDepth", 0.1f));
        layout.add (pb::percentParam ("warp", "param.warp", 0.0f));
        layout.add (pb::choiceParam ("warpModel", "param.warpModel", warpModelChoices, 0));

        layout.add (pb::boolParam ("stop", "param.stop", false));
        layout.add (pb::choiceParam ("slowFormat", "param.slowFormat", slowFormatChoices, 0));
        layout.add (pb::floatParam ("slowTime", "param.slowTime", 0.1f, VinylDsp::maxStopSeconds, 2.0f, "s", 1.5f, 2));
        layout.add (pb::choiceParam ("slowBars", "param.slowBars", barChoices, 3));
        layout.add (pb::boolParam ("autoResume", "param.autoResume", false));

        layout.add (pb::percentParam ("arm", "param.arm", 0.2f));
        layout.add (pb::percentParam ("wear", "param.wear", 0.1f));
        layout.add (pb::percentParam ("lofi", "param.lofi", 0.0f));
        layout.add (pb::boolParam ("phaseOn", "param.phaseOn", false));
        layout.add (pb::percentParam ("phaseLevel", "param.phaseLevel", 0.5f));
        layout.add (pb::choiceParam ("phaseMod", "param.phaseMod", phaseModChoices, 0));

        layout.add (pb::boolParam ("riaa", "param.riaa", true));
        layout.add (pb::boolParam ("monoOn", "param.monoOn", true));
        layout.add (pb::hzParam ("monoHz", "param.monoHz", 40.0f, 400.0f, 150.0f));

        layout.add (pb::dbParam ("input", "param.input", -24.0f, 24.0f, 0.0f));
        layout.add (pb::floatParam ("drive", "param.drive", 0.0f, 24.0f, 0.0f, "dB", 6.0f, 1));
        layout.add (pb::dbParam ("output", "param.output", -24.0f, 24.0f, 0.0f));
        layout.add (pb::choiceParam ("monitor", "param.monitor", { "Stereo", "L", "R", "Mono" }, 0));
        layout.add (pb::choiceParam ("vuSource", "param.vuSource", { "In", "Out" }, 1));
        return layout;
    }

    StringArray getEditorParameters() const override
    {
        return { "decade", "generation", "turntable", "cartridge", "noise", "density", "clicks", "wowDepth", "flutterDepth", "stop", "input", "drive", "output" };
    }

    Point<int> getEditorSize() const override { return { 1120, 700 }; }
    AudioProcessorEditor* createEditor() override;

    /** Werks-Presets: von der neuen Pressung bis zur Schellackplatte. Auswahl als Index: Jahrzehnt 0 = 1930 ... 5 = 2000,
        Generation 0 = Lacquer / 1 = Print, Plattenspieler 0 = Studio / 1 = DJ, Tonabnehmer 0 = MM / 1 = MC / 2 = DJ,
        RPM 0/1/2 = 33/45/78, Monitor 3 = Mono. Slow Down bleibt aus (sonst stünde die Platte). */
    std::vector<pb::Preset> getFactoryPresets() const override
    {
        return {
            { "Dezent", "Mastering-Hauch",       { { "decade", 5 }, { "noise", 8 }, { "density", 20 }, { "clicks", 5 }, { "mechanical", 5 }, { "wowDepth", 3 }, { "flutterDepth", 3 }, { "wear", 3 } } },
            { "Dezent", "Frisch gepresst",       { { "decade", 4 }, { "noise", 15 }, { "density", 30 }, { "clicks", 8 }, { "wowDepth", 6 }, { "flutterDepth", 5 }, { "wear", 5 } } },
            { "Dezent", "Lackfolie",             { { "generation", 0 }, { "cartridge", 1 }, { "noise", 10 }, { "clicks", 5 }, { "mechanical", 8 }, { "wear", 0 } } },

            { "Jahrzehnte", "Siebziger Studio",  { { "drive", 3 }, { "noise", 30 }, { "clicks", 18 }, { "wear", 15 } } },
            { "Jahrzehnte", "Sechziger Mono",    { { "decade", 2 }, { "monitor", 3 }, { "noise", 35 }, { "density", 50 }, { "clicks", 25 }, { "wowDepth", 15 }, { "wear", 25 } } },
            { "Jahrzehnte", "Fünfziger Radio", { { "decade", 1 }, { "monitor", 3 }, { "noise", 45 }, { "density", 55 }, { "clicks", 30 }, { "electrical", 10 }, { "wowDepth", 18 }, { "flutterDepth", 15 }, { "lofi", 25 }, { "wear", 40 } } },
            { "Jahrzehnte", "Schellack 78",      { { "decade", 0 }, { "rpm", 2 }, { "monitor", 3 }, { "noise", 60 }, { "density", 70 }, { "clicks", 45 }, { "scratch", 20 }, { "wowDepth", 20 }, { "flutterDepth", 20 }, { "lofi", 40 }, { "wear", 70 } } },

            { "DJ", "DJ-Deck",                   { { "turntable", 1 }, { "cartridge", 2 }, { "noise", 20 }, { "clicks", 10 }, { "mechanical", 25 }, { "drive", 4 } } },
            { "DJ", "Abgenudelte Clubplatte",    { { "turntable", 1 }, { "cartridge", 2 }, { "noise", 40 }, { "density", 60 }, { "clicks", 35 }, { "scratch", 25 }, { "drive", 6 }, { "wear", 55 } } },

            { "Lo-Fi", "Lo-Fi Beat",             { { "noise", 40 }, { "density", 55 }, { "clicks", 25 }, { "wowRate", 0.4f }, { "wowDepth", 25 }, { "flutterDepth", 12 }, { "drive", 4 }, { "lofi", 35 }, { "wear", 35 } } },
            { "Lo-Fi", "Leiernde Platte",        { { "wowRate", 0.7f }, { "wowDepth", 60 }, { "flutterDepth", 20 }, { "warp", 40 }, { "warpModel", 2 } } },
            { "Lo-Fi", "Phasen-Taumel",          { { "phaseOn", 1 }, { "phaseLevel", 60 }, { "wowDepth", 15 } } },

            { "Effekt", "Endrille",              { { "arm", 95 }, { "noise", 40 }, { "clicks", 40 }, { "wear", 60 } } },
            { "Effekt", "Übersteuerter Schnitt", { { "drive", 14 }, { "output", -6 }, { "wear", 30 } } },
        };
    }

    void prepareDsp (double rate, int maxBlockSize, int numChannels) override { dsp.prepare (rate, maxBlockSize, numChannels); }
    void resetDsp() override { dsp.reset(); }

    void processDsp (AudioBuffer<float>& buffer) override
    {
        double bpm = 120.0;
        if (auto* head = getPlayHead())
            if (auto pos = head->getPosition())
                if (auto b = pos->getBpm())
                    bpm = *b;

        VinylDsp::Settings s;
        s.decade = roundToInt (param ("decade"));
        s.generation = roundToInt (param ("generation"));
        s.turntable = roundToInt (param ("turntable"));
        s.cartridge = roundToInt (param ("cartridge"));
        s.rpm = roundToInt (param ("rpm"));
        s.hiss = param ("noise");
        s.crackle = jmin (1.0f, 1.4f * param ("noise"));   // Knistern etwas über dem Rauschbett, wie in echten Aufnahmen
        s.density = param ("density");
        s.clicks = param ("clicks");
        s.scratch = param ("scratch");
        s.mechanical = param ("mechanical");
        s.electrical = param ("electrical");
        s.humHz = roundToInt (param ("hum"));
        s.wowRate = param ("wowRate");
        s.wowDepth = param ("wowDepth");
        s.flutterRate = param ("flutterRate");
        s.flutterDepth = param ("flutterDepth");
        s.warp = param ("warp");
        s.warpModel = roundToInt (param ("warpModel"));
        s.stop = param ("stop") > 0.5f;
        s.stopSeconds = roundToInt (param ("slowFormat")) == 1
                            ? jmin (VinylDsp::maxStopSeconds, VinylDsp::barsToSeconds (barValues[jlimit (0, 5, roundToInt (param ("slowBars")))], bpm))
                            : param ("slowTime");
        s.autoResume = param ("autoResume") > 0.5f;
        s.armPosition = param ("arm");
        s.wear = param ("wear");
        s.lofi = param ("lofi");
        s.phaseOn = param ("phaseOn") > 0.5f;
        s.phaseLevel = param ("phaseLevel");
        s.phaseModulator = roundToInt (param ("phaseMod"));
        s.riaa = param ("riaa") > 0.5f;
        s.monoBassHz = param ("monoOn") > 0.5f ? param ("monoHz") : 0.0f;
        s.inputDb = param ("input");
        s.driveDb = param ("drive");
        s.outputDb = param ("output");
        s.monitor = roundToInt (param ("monitor"));
        dsp.process (buffer, s);
    }

    VinylDsp dsp;
};

//==============================================================================
/** Editor: helles Studio-Pult (1120 × 700) nach dem Design-Handoff. Koordinaten relativ zur Frontplatte (+8 px). */
class Vinyl2Editor : public AudioProcessorEditor, private Timer, private pb::i18n::Listener
{
public:
    explicit Vinyl2Editor (Vinyl2Processor& p)
        : AudioProcessorEditor (p), proc (p),
          bypass (par ("bypass"), "Bypass", Tint::red),
          status (vskin::styles::engSmall().withColour (Colour (0xff4a4740)), Justification::right),
          vuSource (par ("vuSource"), "In", "Out", true, 0),
          slowFormat (par ("slowFormat"), slowFormatChoices[0], slowFormatChoices[1], false, 0),
          stop (par ("stop"), { "Stop" }, vskin::PbMetalButton::Kind::stop),
          autoResume (par ("autoResume"), { "Auto-", "Resume" }, vskin::PbMetalButton::Kind::led),
          slowTime (par ("slowTime"), "Length", Unit::seconds, Scale::log),
          slowBars (par ("slowBars"), barChoices, { -75.0f, -45.0f, -15.0f, 15.0f, 45.0f, 75.0f }, "unit.bars"),
          decade (par ("decade"), { "1930", "1950", "1960", "1970", "1980", "2000" }),
          generation (par ("generation"), { "Lacquer", "Print" }),
          turntableType (par ("turntable"), { "Studio", "DJ" }),
          cartridge (par ("cartridge"), { "MM", "MC", "DJ" }),
          rpm (par ("rpm"), { "33", "45", "78" }),
          hum (par ("hum"), { "50 Hz", "60 Hz" }),
          input (par ("input"), "Input", Unit::db), drive (par ("drive"), "Drive", Unit::db), output (par ("output"), "Output", Unit::db),
          monitor (par ("monitor"), { "ST", "L", "R", "MONO" }, { -60.0f, -20.0f, 20.0f, 60.0f }, "Monitor"),
          riaa (par ("riaa"), "RIAA", Tint::green), monoOn (par ("monoOn"), "label.monoBass", Tint::green),
          monoHz (par ("monoHz"), "label.freq", Unit::hz, Scale::log, true),
          noise (par ("noise"), "Noise", Unit::percent), density (par ("density"), "Density", Unit::percent),
          clicks (par ("clicks"), "Clicks", Unit::percent), scratch (par ("scratch"), "Scratch", Unit::percent),
          mechanical (par ("mechanical"), "Mechanical", Unit::percent), electrical (par ("electrical"), "Electrical", Unit::percent),
          wowRate (par ("wowRate"), "Wow Rate", Unit::hz, Scale::log), wowDepth (par ("wowDepth"), "Wow Depth", Unit::percent),
          warp (par ("warp"), "Warp", Unit::percent),
          flutterRate (par ("flutterRate"), "Flutter Rate", Unit::hz, Scale::log), flutterDepth (par ("flutterDepth"), "Flutter Depth", Unit::percent),
          warpModel (par ("warpModel"), warpModelChoices, Tint::amber, true),
          arm (par ("arm"), "Position", Unit::percent), wear (par ("wear"), "Wear", Unit::percent), lofi (par ("lofi"), "Lo-Fi", Unit::percent),
          phaseOn (par ("phaseOn"), "kit.on", "kit.off", false, 1),
          phaseLevel (par ("phaseLevel"), "Level", Unit::percent),
          phaseMod (par ("phaseMod"), phaseModChoices, Tint::amber, true),
          modulatorLabel (vskin::styles::eng(), Justification::centred)
    {
        setLookAndFeel (&lookAndFeel);
        setOpaque (false);

        for (Component* c : std::initializer_list<Component*> { &turntable, &vuLeft, &vuRight, &display, &status, &modulatorLabel, &presetBar })
            addAndMakeVisible (c);
        for (auto* c : controls())
            addAndMakeVisible (c);

        bypass.setMinWidth (86.0f);
        riaa.setMinWidth (86.0f);
        monoOn.setMinWidth (86.0f);
        for (auto* b : phaseMod.buttons)
            b->setMinWidth (84.0f);
        phaseLevel.setCellWidth (64.0f);
        modulatorLabel.setText ("MODULATOR");

        pb::setTooltipKey (stop, "tip.stop");
        pb::setTooltipKey (autoResume, "tip.autoResume");
        pb::setTooltipKey (riaa, "tip.riaa");
        pb::setTooltipKey (monoOn, "tip.monoBass");
        turntable.setComponentEffect (nullptr);

        setSize (1120, 700);
        lastTick = Time::getMillisecondCounterHiRes();
        updateState (true);
        startTimerHz (60);
    }

    ~Vinyl2Editor() override
    {
        stopTimer();
        setLookAndFeel (nullptr);
    }

    void paint (Graphics& g) override
    {
        const float s = jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        if (! background.isValid() || std::abs (s - backgroundScale) > 0.01f)
            renderBackground (s);
        g.drawImageTransformed (background, AffineTransform::scale (1.0f / s));
    }

    void resized() override
    {
        const Point<float> o (8.0f, 8.0f);   // Frontplatte
        auto at = [o] (float x, float y, float w, float h) { return Rectangle<float> (x, y, w, h) + o; };
        auto place = [&] (vskin::PultControl& c, float x, float y) { const auto sz = c.preferredSize(); c.setFace (at (x, y, sz.x, sz.y)); };

        // Kopfzeile
        {
            const auto sz = bypass.preferredSize();
            const float bx = 1104.0f - 30.0f - sz.x;
            bypass.setFace (at (bx, 12.0f, sz.x, 36.0f));
            const float gx = bx - 10.0f - 36.0f;   // Statuszeile endet wie bisher (Platz des früheren Zahnrads bleibt frei)
            status.setBounds (at (gx - 14.0f - 400.0f, 25.0f, 400.0f, 10.0f).getSmallestIntegerContainer());
            presetBar.setBounds (at (330.0f, 15.0f, 270.0f, (float) vinyl::ClassicPresetBar::arrowSize + 4.0f).toNearestInt());
        }

        turntable.setBounds (at (14.0f, 72.0f, 348.0f, 228.0f).toNearestInt());

        // Meter
        vuLeft.setFace (at (386.0f, 92.0f, 180.0f, 140.0f));
        vuRight.setFace (at (578.0f, 92.0f, 180.0f, 140.0f));
        quelleWidth = vskin::textWidth (pb::tr ("label.source"), vskin::styles::eng());
        place (vuSource, 476.0f + quelleWidth + 10.0f, 246.0f);

        // Slow Down
        display.setFace (at (790.0f, 96.0f, 220.0f, 46.0f));
        {
            const auto sz = slowFormat.preferredSize();
            slowFormat.setFace (at (1056.0f - sz.x * 0.5f, 84.0f, sz.x, sz.y));
        }
        stop.setFace (at (792.0f, 182.0f, 78.0f, 50.0f));
        autoResume.setFace (at (792.0f, 256.0f, 78.0f, 38.0f));
        place (slowTime, 882.0f, 178.0f);
        place (slowBars, 978.0f, 172.0f);

        // Epoche: sechs Gruppen, gleichmäßig verteilt
        {
            epochGroups.clear();
            const std::pair<const char*, vskin::PbChoiceLamps*> groups[] = {
                { "param.decade", &decade }, { "param.generation", &generation }, { "param.turntable", &turntableType },
                { "param.cartridge", &cartridge }, { "param.rpm", &rpm }, { "param.hum", &hum } };
            float total = 0.0f;
            std::vector<float> widths;
            for (auto& gr : groups)
            {
                float w = 8.0f;
                for (auto* b : gr.second->buttons)
                    w += b->preferredSize().x;
                w += 8.0f * (float) (gr.second->buttons.size() - 1);
                w = jmax (w, vskin::textWidth (ds::alu::upper (pb::tr (gr.first)), vskin::styles::eng()) + 40.0f);
                widths.push_back (w);
                total += w;
            }
            const float gap = (1064.0f - total) / 5.0f;
            float x = 20.0f;
            for (size_t i = 0; i < widths.size(); ++i)
            {
                epochGroups.push_back ({ ds::alu::upper (pb::tr (groups[i].first)), x, widths[i] });
                float bx = x + 4.0f;
                for (auto* b : groups[i].second->buttons)
                {
                    const auto sz = b->preferredSize();
                    b->setFace (at (bx, 346.0f, sz.x, sz.y));
                    bx += sz.x + 8.0f;
                }
                x += widths[i] + gap;
            }
        }

        // Pegel & Schnitt
        place (input, 29.0f, 434.0f);
        place (drive, 135.0f, 434.0f);
        place (output, 241.0f, 434.0f);
        place (monitor, 18.0f, 548.0f);
        riaa.setFace (at (136.0f, 579.0f, 86.0f, 36.0f));
        monoOn.setFace (at (136.0f, 627.0f, 86.0f, 36.0f));
        place (monoHz, 246.0f, 566.0f);

        // Rauschen & Knistern, Wow & Flutter: Raster 3 × 2
        const float row2 = 434.0f + 89.5f + 31.0f;
        auto grid = [&] (float x0, std::initializer_list<vskin::PbKnob*> knobs)
        {
            int i = 0;
            for (auto* k : knobs)
            {
                place (*k, x0 + 80.0f * (float) (i % 3) + 4.0f, i < 3 ? 434.0f : row2);
                ++i;
            }
        };
        grid (342.0f, { &noise, &density, &clicks, &scratch, &mechanical, &electrical });
        grid (594.0f, { &wowRate, &wowDepth, &warp, &flutterRate, &flutterDepth });
        {
            float y = row2 + 11.0f + 9.0f;
            for (auto* b : warpModel.buttons)
            {
                b->setFace (at (794.0f - 39.0f, y, 78.0f, 26.0f));
                y += 26.0f + 9.0f;
            }
        }

        // Tonarm & Phase
        place (arm, 851.0f, 434.0f);
        place (wear, 933.0f, 434.0f);
        place (lofi, 1015.0f, 434.0f);
        {
            phaseWidth = jmax (phaseOn.preferredSize().x, vskin::textWidth ("PHASE", vskin::styles::eng()));
            const auto tsz = phaseOn.preferredSize();
            phaseOn.setFace (at (852.0f + (phaseWidth - tsz.x) * 0.5f, 556.0f + 11.0f + 4.0f + 3.0f, tsz.x, tsz.y));
            const float modX = 852.0f + 236.0f - 84.0f;
            const float levelX = 852.0f + phaseWidth + (236.0f - phaseWidth - 64.0f - 84.0f) * 0.5f;
            place (phaseLevel, levelX, 556.0f);
            modulatorLabel.setBounds (at (modX - 20.0f, 556.0f, 124.0f, 11.0f).getSmallestIntegerContainer());
            float y = 556.0f + 11.0f + 9.0f;
            for (auto* b : phaseMod.buttons)
            {
                b->setFace (at (modX, y, 84.0f, 26.0f));
                y += 26.0f + 9.0f;
            }
        }
        background = {};
    }

private:
    /** Sprache umgeschaltet (in Faderhaus): Beschriftungen, Layout und Hintergrund neu. */
    void languageChanged() override
    {
        pb::applyLanguage (*this);
        resized();
        updateState (true);
        repaint();
    }

    using Tint = vskin::PbLampButton::Tint;
    using Unit = vskin::PbKnob::Unit;
    using Scale = vskin::PbKnob::Scale;

    RangedAudioParameter& par (const String& id) { return *proc.params.getParameter (id); }

    std::vector<vskin::PultControl*> controls()
    {
        std::vector<vskin::PultControl*> v { &bypass, &vuSource, &slowFormat, &stop, &autoResume, &slowTime, &slowBars,
                                             &input, &drive, &output, &monitor, &riaa, &monoOn, &monoHz,
                                             &noise, &density, &clicks, &scratch, &mechanical, &electrical,
                                             &wowRate, &wowDepth, &warp, &flutterRate, &flutterDepth,
                                             &arm, &wear, &lofi, &phaseOn, &phaseLevel };
        for (auto* group : { &decade, &generation, &turntableType, &cartridge, &rpm, &hum, &warpModel, &phaseMod })
            for (auto* b : group->buttons)
                v.push_back (b);
        return v;
    }

    void renderBackground (float s)
    {
        background = Image (Image::ARGB, (int) std::ceil ((float) getWidth() * s), (int) std::ceil ((float) getHeight() * s), true);
        backgroundScale = s;
        Graphics g (background);
        g.addTransform (AffineTransform::scale (s));
        const auto full = getLocalBounds().toFloat();
        vskin::drawHousing (g, full);
        const Point<float> o (8.0f, 8.0f);
        const auto face = full.reduced (8.0f);
        vskin::drawHeader (g, face, "VINYL 2", "Cutting & Playback Console");

        vskin::drawHSep (g, o.x + 12.0f, o.y + 60.0f, 1080.0f);
        vskin::drawTurntableFrame (g, Rectangle<float> (14.0f, 72.0f, 348.0f, 228.0f) + o);

        vskin::drawBracket (g, o.x + 380.0f, o.y + 68.0f, 384.0f, "METER");
        vskin::drawText (g, pb::tr ("label.source"), vskin::styles::eng(), Rectangle<float> (476.0f, 246.0f + 11.5f, quelleWidth + 4.0f, 11.0f) + o, Justification::left);
        vskin::drawBracket (g, o.x + 780.0f, o.y + 68.0f, 312.0f, "SLOW DOWN");

        vskin::drawHSep (g, o.x + 12.0f, o.y + 310.0f, 1080.0f);
        for (auto& gr : epochGroups)
            vskin::drawBracket (g, o.x + gr.x, o.y + 322.0f, gr.width, gr.title);
        vskin::drawHSep (g, o.x + 12.0f, o.y + 398.0f, 1080.0f);

        vskin::drawBracket (g, o.x + 12.0f, o.y + 408.0f, 318.0f, pb::tr ("label.levelCut"));
        vskin::drawText (g, pb::tr ("label.physics"), vskin::styles::eng(), Rectangle<float> (136.0f, 556.0f, 86.0f, 11.0f) + o);
        vskin::drawVSep (g, o.x + 335.0f, o.y + 412.0f, 256.0f);
        vskin::drawBracket (g, o.x + 342.0f, o.y + 408.0f, 240.0f, pb::tr ("label.noiseCrackle"));
        vskin::drawVSep (g, o.x + 587.0f, o.y + 412.0f, 256.0f);
        vskin::drawBracket (g, o.x + 594.0f, o.y + 408.0f, 240.0f, "WOW & FLUTTER");
        // so breit wie eine Reglerzelle, damit es nicht an FLUTTER DEPTH stößt
        vskin::drawText (g, pb::tr ("label.warpModel"), vskin::styles::eng(), Rectangle<float> (754.0f, 434.0f + 89.5f + 31.0f, 80.0f, 11.0f) + o,
                         Justification::centred, 72.0f);
        vskin::drawVSep (g, o.x + 839.0f, o.y + 412.0f, 256.0f);
        vskin::drawBracket (g, o.x + 846.0f, o.y + 408.0f, 246.0f, pb::tr ("label.armPhase"));
        vskin::drawText (g, "PHASE", vskin::styles::eng(), Rectangle<float> (852.0f, 556.0f, phaseWidth, 11.0f) + o);
    }

    void timerCallback() override
    {
        const double now = Time::getMillisecondCounterHiRes();
        const float dt = (float) jlimit (0.001, 0.1, (now - lastTick) * 0.001);
        lastTick = now;
        updateState (false);

        const bool in = roundToInt (proc.param ("vuSource")) == 0;
        auto& src = in ? proc.dsp.vuIn : proc.dsp.vuOut;
        vuLeft.setLevel (src[0].load(), dt);
        vuRight.setLevel (src[1].load(), dt);
    }

    void updateState (bool force)
    {
        const bool bypassed = proc.param ("bypass") > 0.5f;
        const bool bars = roundToInt (proc.param ("slowFormat")) == 1;
        const bool phase = proc.param ("phaseOn") > 0.5f;
        const bool mono = proc.param ("monoOn") > 0.5f;
        const bool stopped = proc.param ("stop") > 0.5f;
        const int barsIndex = jlimit (0, barChoices.size() - 1, roundToInt (proc.param ("slowBars")));
        const int rpmIndex = jlimit (0, 2, roundToInt (proc.param ("rpm")));
        const int decadeIndex = jlimit (0, 5, roundToInt (proc.param ("decade")));
        const bool in = roundToInt (proc.param ("vuSource")) == 0;

        if (force || bypassed != lastBypass || bars != lastBars || phase != lastPhase || mono != lastMono)
        {
            lastBypass = bypassed; lastBars = bars; lastPhase = phase; lastMono = mono;
            for (auto* c : controls())
                if (c != &bypass)
                    c->setLook (bypassed, false);
            vuLeft.setLook (bypassed, false);
            vuRight.setLook (bypassed, false);
            display.setLook (bypassed, false);
            slowTime.setLook (bypassed, bars);
            slowBars.setLook (bypassed, ! bars);
            phaseLevel.setLook (bypassed, ! phase);
            for (auto* b : phaseMod.buttons)
                b->setLook (bypassed, ! phase);
            monoHz.setLook (bypassed, ! mono);
            modulatorLabel.setTextAlpha (phase ? 1.0f : 0.42f);
            turntableEffect.saturation = 0.35f;
            turntableEffect.brightness = 0.94f;
            turntable.setComponentEffect (bypassed ? &turntableEffect : nullptr);
        }

        status.setText (bypassed ? pb::tr ("status.bypass")
                                 : stopped ? pb::tr ("status.stopping") : pb::tr ("status.running"));

        if (bars)
            display.setText (barChoices[barsIndex], pb::tr (barsIndex <= 3 ? "label.bar" : "label.bars"));
        else
            display.setText (String::formatted ("%.2f", proc.param ("slowTime")), "S");

        vuLeft.setCaption (utf8 (in ? "L · IN" : "L · OUT"));
        vuRight.setCaption (utf8 (in ? "R · IN" : "R · OUT"));

        vskin::PbTurntable::State s;
        s.turns = proc.dsp.platterTurns.load();
        s.rpm = rpmIndex;
        s.armDeg = 33.0f + 16.0f * proc.param ("arm");
        s.title = "FH VINYL 2";
        const char* decades[] = { "1930", "1950", "1960", "1970", "1980", "2000" };
        s.line1 = String (decades[decadeIndex]) + utf8 (" · ") + (roundToInt (proc.param ("generation")) == 0 ? "LACQUER" : "PRINT");
        s.line2 = rpmLabel (rpmIndex) + " " + pb::tr ("label.rpmUnit");
        s.name = roundToInt (proc.param ("turntable")) == 0 ? "STUDIO" : "DJ";
        turntable.setState (s, ! force);
    }

    static String rpmLabel (int index)
    {
        return index == 0 ? utf8 ("33⅓") : index == 1 ? String ("45") : String ("78");
    }

    struct EpochGroup { String title; float x, width; };

    vskin::PbLookAndFeel lookAndFeel;   // zuerst: hält Schriften und Texturen
    Vinyl2Processor& proc;
    TooltipWindow tooltips { this, 600 };

    vskin::PbLampToggle bypass;
    vskin::PbText status;
    vskin::PbTurntable turntable;
    vskin::StateEffect turntableEffect;
    vskin::PbVuMeter vuLeft, vuRight;
    vskin::PbToggle vuSource;
    vskin::PbLedDisplay display;
    vskin::PbToggle slowFormat;
    vskin::PbMetalButton stop, autoResume;
    vskin::PbKnob slowTime;
    vskin::PbRotarySelector slowBars;
    vskin::PbChoiceLamps decade, generation, turntableType, cartridge, rpm, hum;
    vskin::PbKnob input, drive, output;
    vskin::PbRotarySelector monitor;
    vskin::PbLampToggle riaa, monoOn;
    vskin::PbKnob monoHz;
    vskin::PbKnob noise, density, clicks, scratch, mechanical, electrical;
    vskin::PbKnob wowRate, wowDepth, warp, flutterRate, flutterDepth;
    vskin::PbChoiceLamps warpModel;
    vskin::PbKnob arm, wear, lofi;
    vskin::PbToggle phaseOn;
    vskin::PbKnob phaseLevel;
    vskin::PbChoiceLamps phaseMod;
    vskin::PbText modulatorLabel;

    std::vector<EpochGroup> epochGroups;
    float quelleWidth = 40.0f, phaseWidth = 36.0f;
    vinyl::ClassicPresetBar presetBar { proc.presets() };   // im Kopf zwischen Titel und Statuszeile (bisheriger Look, nicht Kit §6.9)
    Image background;
    float backgroundScale = 0.0f;
    double lastTick = 0.0;
    bool lastBypass = false, lastBars = false, lastPhase = false, lastMono = false;
};

AudioProcessorEditor* Vinyl2Processor::createEditor() { return new Vinyl2Editor (*this); }

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Vinyl2Processor(); }
