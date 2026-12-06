// Messtest des Vinyl-DSP-Kerns (gleich in FH Vinyl und FH Vinyl 2).

#include "PbTest.h"
#include "VinylDsp.h"
#include <complex>
#include <memory>
#include <vector>

using namespace pbtest;
using S = VinylDsp::Settings;

namespace
{
    constexpr double sr = 48000.0;

    std::unique_ptr<VinylDsp> make (double rate = sr, int channels = 2)
    {
        auto d = std::make_unique<VinylDsp>();
        d->prepare (rate, 512, channels);
        return d;
    }

    /** Puffer blockweise verarbeiten; change (sampleIndex, settings) darf die Einstellungen je Block ändern. */
    template <typename Fn>
    void run (VinylDsp& d, Buffer& b, S s, Fn change)
    {
        for (int pos = 0; pos < b.getNumSamples(); pos += 512)
        {
            const int n = juce::jmin (512, b.getNumSamples() - pos);
            change (pos, s);
            Buffer view (b.getArrayOfWritePointers(), b.getNumChannels(), pos, n);
            d.process (view, s);
        }
    }

    void run (VinylDsp& d, Buffer& b, const S& s) { run (d, b, s, [] (int, S&) {}); }

    /** Saubere Grundeinstellung: modernes Jahrzehnt, keine Geräusche. */
    S clean()
    {
        S s;
        s.decade = 5;
        s.cartridge = 1;
        return s;
    }

    /** Pegel (dB relativ zu 1 kHz) eines Sinus nach dem Kern. */
    float responseDb (const S& s, double hz, double ref = 1000.0)
    {
        auto level = [&] (double f)
        {
            auto d = make();
            auto x = sine (f, 1.0, sr, 0.05f);
            run (*d, x, s);
            return magnitudeAt (x, f, sr, 0, 24000, 24000);
        };
        return toDb (level (hz)) - toDb (level (ref));
    }

    /** Aufwärts-Nulldurchgänge mit Interpolation: (Zeit, momentane Frequenz). */
    std::vector<std::pair<double, double>> instantFrequency (const Buffer& b, int start, int length)
    {
        std::vector<std::pair<double, double>> out;
        double last = -1.0;
        const auto* x = b.getReadPointer (0);
        for (int i = start + 1; i < start + length; ++i)
            if (x[i - 1] < 0.0f && x[i] >= 0.0f)
            {
                const double t = (i - 1 + x[i - 1] / (double) (x[i - 1] - x[i])) / sr;
                if (last >= 0.0)
                    out.push_back ({ t, 1.0 / (t - last) });
                last = t;
            }
        return out;
    }

    double meanFrequency (const Buffer& b, double fromSeconds, double toSeconds)
    {
        const auto f = instantFrequency (b, (int) (fromSeconds * sr), (int) ((toSeconds - fromSeconds) * sr));
        double sum = 0.0;
        for (auto& p : f) sum += p.second;
        return f.empty() ? 0.0 : sum / (double) f.size();
    }

    /** Stärkste Modulationsfrequenz der momentanen Frequenz im Bereich lo..hi Hz. */
    double modulationRate (const Buffer& b, double lo, double hi, double step)
    {
        const auto f = instantFrequency (b, (int) (0.5 * sr), b.getNumSamples() - (int) (0.5 * sr));
        double mean = 0.0;
        for (auto& p : f) mean += p.second;
        mean /= (double) f.size();

        double best = lo, bestPower = -1.0;
        for (double rate = lo; rate <= hi; rate += step)
        {
            std::complex<double> acc;
            for (auto& p : f)
                acc += (p.second - mean) * std::polar (1.0, -juce::MathConstants<double>::twoPi * rate * p.first);
            if (std::norm (acc) > bestPower) { bestPower = std::norm (acc); best = rate; }
        }
        return best;
    }

    /** Obere/untere -3-dB-Grenze in 1/12-Oktav-Schritten. */
    float upperEdge (const S& s)
    {
        for (double f = 1000.0; f < 21000.0; f *= std::pow (2.0, 1.0 / 12.0))
            if (responseDb (s, f) < -3.0f)
                return (float) f;
        return 21000.0f;
    }

    float lowerEdge (const S& s)
    {
        for (double f = 1000.0; f > 10.0; f /= std::pow (2.0, 1.0 / 12.0))
            if (responseDb (s, f) < -3.0f)
                return (float) f;
        return 10.0f;
    }

    float noiseRmsDb (S s, int seconds = 4)
    {
        auto d = make();
        auto x = silence (seconds, sr);
        run (*d, x, s);
        return rmsDb (x, (int) sr, -1, 0);
}


    /** Ereignis-Spitzen: lokale Maxima von |x| über 'threshold', mindestens 1,5 ms auseinander. */
    int countEvents (const Buffer& b, float threshold, int start)
    {
        int count = 0, last = -100000;
        const int gap = (int) (0.0015 * sr);
        const auto* x = b.getReadPointer (0);
        for (int i = start + 1; i < b.getNumSamples() - 1; ++i)
        {
            const float a = std::abs (x[i]);
            if (a > threshold && a >= std::abs (x[i - 1]) && a >= std::abs (x[i + 1]) && i - last >= gap)
            {
                ++count;
                last = i;
            }
        }
        return count;
    }

    /** Energie oberhalb bzw. unterhalb einer Frequenz (einpolige Filter, Kanal 0). */
    float bandEnergyDb (const Buffer& b, double hz, bool high, int start)
    {
        const float c = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * hz / sr));
        float lp = 0.0f, lp2 = 0.0f;
        double e = 0.0;
        const auto* x = b.getReadPointer (0);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            lp += c * (x[i] - lp);
            lp2 += c * (lp - lp2);
            const float v = high ? x[i] - lp2 : lp2;
            if (i >= start) e += (double) v * v;
        }
        return 10.0f * std::log10 ((float) juce::jmax (1.0e-30, e / (b.getNumSamples() - start)));
    }

    /** 16-Bit-WAV schreiben (zum Vergleich mit Referenzaufnahmen). */
    void writeWav (const Buffer& b, const juce::File& file, int rate)
    {
        juce::MemoryOutputStream out;
        const int ch = b.getNumChannels(), n = b.getNumSamples();
        auto u32 = [&] (uint32_t v) { out.writeInt ((int) v); };
        auto u16 = [&] (uint16_t v) { out.writeShort ((short) v); };
        out.write ("RIFF", 4); u32 (36u + (uint32_t) (n * ch * 2)); out.write ("WAVEfmt ", 8);
        u32 (16); u16 (1); u16 ((uint16_t) ch); u32 ((uint32_t) rate); u32 ((uint32_t) (rate * ch * 2)); u16 ((uint16_t) (ch * 2)); u16 (16);
        out.write ("data", 4); u32 ((uint32_t) (n * ch * 2));
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < ch; ++c)
                u16 ((uint16_t) (int16_t) juce::jlimit (-32767, 32767, juce::roundToInt (b.getSample (c, i) * 32767.0f)));
        file.replaceWithData (out.getData(), out.getDataSize());
    }
}

/** Optional: Knister-Proben als WAV rendern (VinylTest --wav <ordner>), Referenzvergleich mit echten Aufnahmen. */
static void renderSamples (const juce::File& dir)
{
    dir.createDirectory();
    struct Sample { const char* name; S s; };
    S only; only.crackle = 1.0f; only.density = 0.5f;
    S v1; v1.crackle = 0.3f; v1.density = 0.25f + 0.75f * 0.3f; v1.clicks = 0.18f; v1.wear = 0.2f; v1.mechanical = 0.2f;
    S v2; v2.hiss = 0.25f; v2.crackle = 0.35f; v2.density = 0.4f; v2.clicks = 0.15f; v2.wear = 0.1f; v2.mechanical = 0.15f;
    const Sample samples[] = { { "knistern-allein", only }, { "vinyl-standard", v1 }, { "vinyl2-standard", v2 } };
    for (auto& smp : samples)
    {
        auto d = std::make_unique<VinylDsp>();
        d->prepare (44100.0, 512, 2);
        auto x = silence (10.0, 44100.0);
        run (*d, x, smp.s);
        Buffer tail (2, x.getNumSamples() - 44100);
        for (int c = 0; c < 2; ++c) tail.copyFrom (c, 0, x, c, 44100, tail.getNumSamples());
        writeWav (tail, dir.getChildFile (juce::String (smp.name) + ".wav"), 44100);
    }
    std::printf ("Proben in %s\n", dir.getFullPathName().toRawUTF8());
}

int main (int argc, char** argv)
{
    if (argc > 2 && juce::String (argv[1]) == "--wav")
    {
        renderSamples (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]));
        return 0;
    }

    Report r ("FH Vinyl 2 - DSP-Kern");
    const char* decadeNames[] = { "1930", "1950", "1960", "1970", "1980", "2000" };

    //--- Stille -------------------------------------------------------------------------
    {
        bool allSilent = true;
        for (int dec = 0; dec < VinylDsp::numDecades; ++dec)
        {
            S s;
            s.decade = dec;
            s.lofi = 0.7f; s.armPosition = 1.0f; s.warp = 1.0f; s.wowDepth = 1.0f; s.flutterDepth = 1.0f;
            s.driveDb = 12.0f; s.phaseOn = true; s.monoBassHz = 150.0f; s.density = 1.0f;
            auto d = make();
            auto x = silence (1.0, sr);
            run (*d, x, s);
            allSilent = allSilent && peak (x) == 0.0f;
        }
        r.check (allSilent, "Stille bleibt exakt still (alle Jahrzehnte, Geräuschregler 0, alles andere an)");
    }

    //--- Rauschpegel folgt dem Regler --------------------------------------------------
    {
        struct Source { const char* name; float S::* field; float tol; };
        const Source sources[] = {
            { "Mechanical (Rumpeln)", &S::mechanical, 1.0f },
            { "Electrical (Brummen)", &S::electrical, 0.5f },
            { "Rauschen", &S::hiss, 1.0f },
            { "Knistern", &S::crackle, 1.0f },
            { "Knackser", &S::clicks, 1.0f },
            { "Kratzer", &S::scratch, 1.0f },
        };

        for (auto& src : sources)
        {
            S s;   // 1970
            s.*(src.field) = 1.0f;
            const float full = noiseRmsDb (s);
            s.*(src.field) = 0.5f;
            const float half = noiseRmsDb (s);
            s.*(src.field) = 0.0f;
            const float zero = noiseRmsDb (s);
            r.check (near (half - full, -12.04f, src.tol) && zero <= -149.0f,
                     juce::String (src.name) + ": Regler 1 = " + fmt (full, 1) + " dBFS RMS, 0,5 = " + fmt (half - full, 1)
                         + " dB (erwartet -12,0), 0 = Stille");
        }

        // Regler während des Laufs auf 0: Stille nach dem Ausklingen
        S s;
        s.mechanical = s.electrical = s.hiss = s.crackle = s.clicks = s.scratch = 1.0f;
        auto d = make();
        auto x = silence (3.0, sr);
        run (*d, x, s, [] (int pos, S& t) { if (pos > (int) sr) t.mechanical = t.electrical = t.hiss = t.crackle = t.clicks = t.scratch = 0.0f; });
        r.check (peakDb (x, (int) (2.5 * sr)) < -120.0f, "Alle Geräusche auf 0 gedreht: nach 1,5 s unter -120 dB ("
                                                        + fmt (peakDb (x, (int) (2.5 * sr)), 0) + " dB)");

        S lac; lac.hiss = 1.0f; lac.generation = 0;
        S print = lac; print.generation = 1;
        const float diff = noiseRmsDb (print) - noiseRmsDb (lac);
        r.check (diff > 6.0f, "Lacquer rauscht leiser als Print (" + fmt (diff, 1) + " dB)");

        S studio; studio.mechanical = 1.0f;
        S dj = studio; dj.turntable = 1;
        r.check (noiseRmsDb (dj) - noiseRmsDb (studio) > 4.0f, "DJ-Plattenspieler rumpelt lauter als Studio");

        // Knistern wie echte Platten: hell (Schwerpunkt über 3 kHz) und Pegel nach Potenzgesetz
        {
            S c; c.crackle = 1.0f; c.density = 0.5f; c.decade = 4;
            auto d = make();
            auto x = silence (8.0, sr);
            run (*d, x, c);
            const int from = (int) sr;
            const float hi = bandEnergyDb (x, 3000.0, true, from), lo = bandEnergyDb (x, 1000.0, false, from);
            r.check (hi > lo + 3.0f, "Knistern ist hell: Energie über 3 kHz " + fmt (hi - lo, 1) + " dB über der unter 1 kHz");

            const float top = peak (x, from);
            const int n1 = countEvents (x, top * 0.25f, from), n2 = countEvents (x, top * 0.125f, from), n3 = countEvents (x, top * 0.0625f, from);
            const float r1 = (float) n2 / juce::jmax (1, n1), r2 = (float) n3 / juce::jmax (1, n2);
            const float perSecond = (float) countEvents (x, top * 0.01f, from) / 7.0f;
            r.check (r1 > 1.4f && r1 < 3.5f && r2 > 1.4f && r2 < 3.5f && perSecond > 100.0f && perSecond < 400.0f,
                     "Knister-Pegel wie echte Platten: je 6 dB leiser " + fmt (r1, 1) + "x / " + fmt (r2, 1) + "x so viele Klicks, "
                         + fmt (perSecond, 0) + " Klicks/s über -40 dB");
        }

        S hum50; hum50.electrical = 1.0f; hum50.decade = 5;
        S hum60 = hum50; hum60.humHz = 1;
        auto a = make(); auto xa = silence (2.0, sr); run (*a, xa, hum50);
        auto b = make(); auto xb = silence (2.0, sr); run (*b, xb, hum60);
        r.check (magnitudeAt (xa, 50.0, sr, 0, 48000, 48000) > 10.0f * magnitudeAt (xa, 60.0, sr, 0, 48000, 48000)
                     && magnitudeAt (xb, 60.0, sr, 0, 48000, 48000) > 10.0f * magnitudeAt (xb, 50.0, sr, 0, 48000, 48000),
                 "Brummen liegt bei 50 bzw. 60 Hz");
    }

    //--- Jahrzehnte: Bandbreite ----------------------------------------------------------
    {
        float upper[VinylDsp::numDecades], lower[VinylDsp::numDecades];
        juce::String text;
        bool ordered = true;
        for (int dec = 0; dec < VinylDsp::numDecades; ++dec)
        {
            S s;
            s.decade = dec;
            upper[dec] = upperEdge (s);
            lower[dec] = lowerEdge (s);
            text << decadeNames[dec] << " " << juce::roundToInt (lower[dec]) << "-" << juce::roundToInt (upper[dec]) << " Hz  ";
            if (dec > 0)
                ordered = ordered && upper[dec] > upper[dec - 1] && lower[dec] <= lower[dec - 1];
        }
        std::printf ("  Bandbreite (-3 dB): %s\n", text.toRawUTF8());
        r.check (ordered, "Jahrzehnte: Bandbreite wächst von 1930 bis 2000 (oben und unten)");
        r.check (upper[0] < 6000.0f && upper[5] > 16000.0f, "1930 endet unter 6 kHz, 2000 reicht über 16 kHz");

        float worst = 0.0f;
        for (double f : { 100.0, 300.0, 3000.0, 6000.0 })
            worst = juce::jmax (worst, std::abs (responseDb (clean(), f)));
        r.check (worst < 1.0f, "RIAA Schnitt + Wiedergabe: 2000 sauber 100 Hz - 6 kHz flach (max " + fmt (worst, 2) + " dB)");

        S outer = clean(); S inner = outer; inner.armPosition = 1.0f;
        const float loss = responseDb (outer, 10000.0) - responseDb (inner, 10000.0);
        r.check (loss > 4.0f, "Tonarm innen: 10 kHz um " + fmt (loss, 1) + " dB leiser als außen");

        S fast = inner; fast.rpm = 2;
        r.check (responseDb (fast, 10000.0) > responseDb (inner, 10000.0) + 1.0f, "78 U/min verliert innen weniger Höhen als 33");

        auto thd = [] (S s)
        {
            auto d = make();
            auto x = sine (1000.0, 1.0, sr, 0.5f);
            run (*d, x, s);
            const float h1 = magnitudeAt (x, 1000.0, sr, 0, 24000, 24000);
            const float h2 = magnitudeAt (x, 2000.0, sr, 0, 24000, 24000), h3 = magnitudeAt (x, 3000.0, sr, 0, 24000, 24000);
            return toDb (std::sqrt (h2 * h2 + h3 * h3) / h1);
        };
        S modern = clean(); S old = modern; old.decade = 0;
        const float thdModern = thd (modern), thdOld = thd (old), thdInner = thd (inner);
        r.check (thdOld > thdModern + 10.0f && thdInner > thdModern + 3.0f,
                 "Verzerrung (1 kHz, -6 dBFS): 2000 " + fmt (thdModern, 0) + " dB, 1930 " + fmt (thdOld, 0) + " dB, Innenrille " + fmt (thdInner, 0) + " dB");
    }

    //--- Wow, Flutter, Warp: Rate ------------------------------------------------------
    {
        auto measure = [] (S s, double lo, double hi, double step)
        {
            auto d = make();
            auto x = sine (1000.0, 12.0, sr, 0.3f);
            run (*d, x, s);
            return modulationRate (x, lo, hi, step);
        };

        S w = clean(); w.wowDepth = 1.0f; w.wowRate = 0.8f;
        const double wow = measure (w, 0.2, 3.0, 0.002);
        r.check (near ((float) wow, 0.8f, 0.024f), "Wow 0,8 Hz gemessen: " + fmt ((float) wow, 3) + " Hz");

        S f = clean(); f.flutterDepth = 1.0f; f.flutterRate = 8.0f;
        const double flutter = measure (f, 3.0, 20.0, 0.01);
        r.check (near ((float) flutter, 8.0f, 0.24f), "Flutter 8 Hz gemessen: " + fmt ((float) flutter, 2) + " Hz");

        const float rpms[] = { 100.0f / 3.0f, 45.0f, 78.0f };
        for (int rpm = 0; rpm < 3; ++rpm)
        {
            S p = clean(); p.warp = 1.0f; p.rpm = rpm;
            const double rate = measure (p, 0.2, 3.0, 0.002), expected = rpms[rpm] / 60.0;
            r.check (near ((float) rate, (float) expected, (float) expected * 0.03f),
                     "Warp bei " + fmt (rpms[rpm], 1) + " U/min: " + fmt ((float) rate, 3) + " Hz (erwartet " + fmt ((float) expected, 3) + ")");
        }
        S saddle = clean(); saddle.warp = 1.0f; saddle.warpModel = 1;
        const double rate = measure (saddle, 0.2, 3.0, 0.002);
        r.check (near ((float) rate, 1.111f, 0.035f), "Warp-Modell Sattel: zweimal je Umdrehung (" + fmt ((float) rate, 3) + " Hz)");
    }

    //--- Spindown / Slow Down ------------------------------------------------------------
    {
        const double T = 1.0, t0 = 0.5;
        S s = clean(); s.stopSeconds = (float) T;
        auto d = make();
        auto x = sine (1000.0, 4.0, sr, 0.3f);
        run (*d, x, s, [&] (int pos, S& t) { t.stop = pos >= (int) (t0 * sr) && pos < (int) (2.0 * sr); });

        bool ok = true;
        juce::String text;
        for (double frac : { 0.25, 0.5, 0.75 })
        {
            const double f = meanFrequency (x, t0 + frac * T - 0.02, t0 + frac * T + 0.02), expected = 1000.0 * (1.0 - frac);
            ok = ok && std::abs (f - expected) < 0.05 * expected;
            text << juce::roundToInt (f) << " ";
        }
        r.check (ok, "Spindown 1 s: Tonhöhe nach 1/4, 1/2, 3/4 der Zeit " + text + "Hz (erwartet 750 500 250)");
        const float stopped = rmsDb (x, (int) ((t0 + T + 0.1) * sr), (int) (0.3 * sr));
        r.check (stopped < -80.0f, "Nach der eingestellten Zeit steht die Platte (" + fmt (stopped, 0) + " dB)");

        // Loslassen bei 2 s: Anlauf, danach wieder genau auf dem Live-Signal
        auto ref = make();
        auto y = sine (1000.0, 4.0, sr, 0.3f);
        run (*ref, y, s);
        const int from = (int) ((2.0 + VinylDsp::spinUpSeconds ((float) T) + 0.1) * sr);
        float diff = 0.0f;
        for (int i = from; i < x.getNumSamples(); ++i)
            diff = juce::jmax (diff, std::abs (x.getSample (0, i) - y.getSample (0, i)));
        r.check (toDb (diff / 0.3f) < -60.0f, "Nach dem Anlauf wieder synchron mit dem Live-Signal (Abweichung " + fmt (toDb (diff / 0.3f), 0) + " dB)");

        S a = clean(); a.stopSeconds = 0.5f; a.autoResume = true;
        auto e = make();
        auto z = sine (1000.0, 3.0, sr, 0.3f);
        run (*e, z, a, [] (int pos, S& t) { t.stop = pos >= (int) (0.5 * sr); });   // bleibt gedrückt
        const float back = rmsDb (z, (int) (2.0 * sr), (int) (0.5 * sr));
        r.check (near ((float) meanFrequency (z, 0.73, 0.77), 500.0f, 25.0f) && back > -15.0f,
                 "Auto-Resume: bremst ab und läuft von selbst wieder an (" + fmt (back, 1) + " dBFS)");

        r.check (near (VinylDsp::barsToSeconds (1.0f, 120.0), 2.0f, 0.001f) && near (VinylDsp::barsToSeconds (0.25f, 90.0), 0.6667f, 0.001f),
                 "Takt in Sekunden: 1 Takt bei 120 BPM = 2 s, 1/4 Takt bei 90 BPM = 0,667 s");
    }

    //--- Mono-Bass, Stereobreite, Monitor --------------------------------------------
    {
        auto sideToMid = [] (S s, double hz)
        {
            auto d = make();
            auto x = sine (hz, 1.0, sr, 0.2f);
            x.clear (1, 0, x.getNumSamples());   // nur links
            run (*d, x, s);
            Buffer ms (2, x.getNumSamples());
            for (int i = 0; i < x.getNumSamples(); ++i)
            {
                ms.setSample (0, i, 0.5f * (x.getSample (0, i) + x.getSample (1, i)));
                ms.setSample (1, i, 0.5f * (x.getSample (0, i) - x.getSample (1, i)));
            }
            return toDb (magnitudeAt (ms, hz, sr, 1, 24000, 24000)) - toDb (magnitudeAt (ms, hz, sr, 0, 24000, 24000));
        };

        S mono = clean(); mono.monoBassHz = 200.0f;
        const float low = sideToMid (mono, 50.0), high = sideToMid (mono, 3000.0), off = sideToMid (clean(), 50.0);
        r.check (low < -20.0f && near (high, 0.0f, 1.0f) && near (off, 0.0f, 1.0f),
                 "Mono-Bass 200 Hz: Seite bei 50 Hz " + fmt (low, 1) + " dB, bei 3 kHz " + fmt (high, 1) + " dB, aus " + fmt (off, 1) + " dB");

        S old; old.decade = 0;
        r.check (sideToMid (old, 1000.0) < -60.0f, "1930 und 1950 sind mono");

        S left = clean(); left.monitor = 1;
        auto d = make();
        auto x = sine (1000.0, 0.5, sr, 0.2f);
        x.clear (1, 0, x.getNumSamples());
        run (*d, x, left);
        r.check (rms (x, 12000, -1, 1) > 0.1f && near (rms (x, 12000, -1, 0), rms (x, 12000, -1, 1), 0.001f), "Monitor L: links auf beiden Seiten");
    }

    //--- Phase Distortion, Latenz, VU, Knackser -------------------------------------------
    {
        S p = clean(); p.phaseOn = true; p.phaseLevel = 1.0f; p.phaseModulator = 1;
        auto d = make();
        auto x = sine (1000.0, 2.0, sr, 0.2f);
        run (*d, x, p);
        const float levelOn = rmsDb (x, 48000, -1, 0);
        float side = 0.0f;
        for (int i = 48000; i < x.getNumSamples(); ++i)
            side = juce::jmax (side, std::abs (x.getSample (0, i) - x.getSample (1, i)));
        r.check (near (levelOn, toDb (0.2f / std::sqrt (2.0f)), 0.5f) && side > 0.01f,
                 "Phase Distortion: Pegel bleibt (" + fmt (levelOn, 2) + " dBFS), links/rechts verschieben sich gegeneinander");

        auto e = make();
        auto imp = impulse (4096, 100);
        run (*e, imp, clean());
        const int at = indexOfPeak (imp) - 100;
        r.check (at >= 0 && at <= 3, "Latenz 0 (Impulsspitze nach " + juce::String (at) + " Samples, nur Filterphase)");

        auto f = make();
        auto v = sine (1000.0, 2.0, sr, 0.1778f);   // -18 dBFS RMS = 0 VU
        run (*f, v, clean());
        const float vu = toDb (f->vuOut[0].load() / 0.9f) - toDb (0.1778f / std::sqrt (2.0f));
        r.check (near (vu, 0.0f, 1.0f), "VU-Messung Ausgang: " + fmt (vu, 2) + " dB neben dem RMS");

        auto steady = make();
        auto a = sine (200.0, 2.0, sr, 0.3f);
        run (*steady, a, S());
        auto switching = make();
        auto b = sine (200.0, 2.0, sr, 0.3f);
        run (*switching, b, S(), [] (int pos, S& t) { t.decade = (pos / 9600) % VinylDsp::numDecades; t.rpm = (pos / 14400) % 3;
                                                       t.cartridge = (pos / 7200) % 3; t.monitor = (pos / 12000) % 4; t.generation = (pos / 6000) % 2; });
        const float ratio = maxStep (b) / juce::jmax (1.0e-9f, maxStep (a));
        r.check (ratio < 1.6f, "Umschalten von Jahrzehnt, RPM, Tonabnehmer, Monitor: keine Sprünge (" + fmt (ratio, 2) + "x)");
    }

    //--- Keine NaN ---------------------------------------------------------------------
    {
        bool finite = true;
        for (double rate : { 44100.0, 48000.0, 96000.0 })
            for (int channels : { 1, 2 })
            {
                auto d = make (rate, channels);
                auto x = noise (6.0, rate, 1.0f, channels, 7);
                juce::Random rng (3);
                S s;
                run (*d, x, s, [&] (int, S& t)
                {
                    if (rng.nextFloat() < 0.1f)
                    {
                        t.decade = rng.nextInt (6); t.rpm = rng.nextInt (3); t.cartridge = rng.nextInt (3); t.generation = rng.nextInt (2);
                        t.inputDb = rng.nextFloat() * 36.0f - 12.0f; t.driveDb = rng.nextFloat() * 24.0f; t.outputDb = rng.nextFloat() * 24.0f - 12.0f;
                        t.mechanical = rng.nextFloat(); t.electrical = rng.nextFloat(); t.hiss = rng.nextFloat(); t.crackle = rng.nextFloat();
                        t.density = rng.nextFloat(); t.clicks = rng.nextFloat(); t.scratch = rng.nextFloat(); t.warp = rng.nextFloat();
                        t.warpModel = rng.nextInt (3); t.lofi = rng.nextFloat(); t.wear = rng.nextFloat(); t.wowDepth = rng.nextFloat();
                        t.wowRate = rng.nextFloat() * 6.0f; t.flutterDepth = rng.nextFloat(); t.flutterRate = 2.0f + rng.nextFloat() * 30.0f;
                        t.stop = rng.nextBool(); t.stopSeconds = 0.1f + rng.nextFloat() * 9.9f; t.autoResume = rng.nextBool();
                        t.armPosition = rng.nextFloat(); t.phaseOn = rng.nextBool(); t.phaseLevel = rng.nextFloat(); t.phaseModulator = rng.nextInt (3);
                        t.riaa = rng.nextBool(); t.monoBassHz = rng.nextBool() ? 0.0f : 20.0f + rng.nextFloat() * 300.0f; t.monitor = rng.nextInt (4);
                    }
                });
                finite = finite && allFinite (x) && peak (x) < 100.0f;
            }
        r.check (finite, "Keine NaN/Inf und kein Ausbrechen bei wilden Reglerwechseln (44,1/48/96 kHz, mono/stereo)");
    }

    return r.finish();
}
