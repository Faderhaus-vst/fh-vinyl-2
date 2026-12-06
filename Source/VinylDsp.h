#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <cstdint>
#include <vector>

/*  Gemeinsamer DSP-Kern von FH Vinyl und FH Vinyl 2.
    Kanonisch in "D:\Claude Projekte\FH Vinyl\Source\VinylDsp.*" - FH Vinyl 2 hat eine Kopie (sync-core.ps1 dort).

    Signalweg je Sample:
      Input -> Stereobreite der Epoche, Mono-Bass (Seite hochpassgefiltert, wie beim Schnitt)
      -> RIAA-Schneidkurve -> Drive + Verzerrung (Epoche, Tonarm, Abnutzung, Lo-fi) -> Phase Distortion
      -> Laufwerk: Wow, Flutter, Warp und Slow Down über eine Leseposition mit veränderlicher Geschwindigkeit
      -> Rillengeräusche (Rumpeln, Motor, Rauschen, Knistern, Knackser, Kratzer)
      -> RIAA-Wiedergabe-Entzerrung -> Bandbreite (Epoche, Tonarm, Abnutzung, Lo-fi), Tonabnehmer, Generation
      -> Brummen -> Output, Monitor.

    Latenz 0: Wow/Flutter verzögern nur so weit, wie die Modulation gerade ausschlägt (nie in die Zukunft).
*/
class VinylDsp
{
public:
    struct Settings
    {
        float inputDb = 0.0f, driveDb = 0.0f, outputDb = 0.0f;
        int monitor = 0;              // 0 Stereo, 1 L, 2 R, 3 Mono

        int decade = 3;               // 0..5 = 1930, 1950, 1960, 1970, 1980, 2000
        int generation = 1;           // 0 Lacquer, 1 Print
        int turntable = 0;            // 0 Studio, 1 DJ
        int cartridge = 0;            // 0 MM, 1 MC, 2 DJ

        float mechanical = 0.0f;      // Rumpeln + Motor, 0..1
        float electrical = 0.0f;      // Brummen, 0..1
        int humHz = 0;                // 0 = 50 Hz, 1 = 60 Hz
        float hiss = 0.0f;            // Oberflächenrauschen, 0..1
        float crackle = 0.0f;         // Pegel des Knisterns, 0..1
        float density = 0.5f;         // Dichte des Knisterns, 0..1
        float clicks = 0.0f;          // große Knackser, 0..1
        float scratch = 0.0f;         // Kratzer (einmal je Umdrehung), 0..1

        float warp = 0.0f;            // Verformung, 0..1
        int warpModel = 0;            // 0 Schüssel (1x je Umdrehung), 1 Sattel (2x), 2 Welle (1x + 3x)
        int rpm = 0;                  // 0 = 33 1/3, 1 = 45, 2 = 78
        float lofi = 0.0f, wear = 0.0f;

        float wowRate = 0.55f, wowDepth = 0.0f;       // Hz, 0..1
        float flutterRate = 6.0f, flutterDepth = 0.0f;

        bool stop = false;            // Spindown / Slow Down
        float stopSeconds = 1.5f;     // Zeit bis zum Stillstand
        bool autoResume = false;      // an: Einmal-Auslösung, läuft danach von selbst wieder an

        float armPosition = 0.0f;     // 0 außen .. 1 innen (Innenrille)
        bool phaseOn = false;
        float phaseLevel = 0.5f;
        int phaseModulator = 0;       // 0 Umdrehung, 1 Zufall, 2 Signal

        bool riaa = true;
        float monoBassHz = 0.0f;      // 0 = aus
    };

    static constexpr int numDecades = 6;
    static constexpr float maxStopSeconds = 10.0f;

    static float rpmValue (int rpm) noexcept   { return rpm == 2 ? 78.0f : (rpm == 1 ? 45.0f : 100.0f / 3.0f); }
    static float barsToSeconds (float bars, double bpm, int beatsPerBar = 4) noexcept
    {
        return (float) (bars * beatsPerBar * 60.0 / juce::jmax (20.0, bpm));
    }
    static float spinUpSeconds (float stopSeconds) noexcept { return juce::jlimit (0.15f, 1.5f, 0.35f * stopSeconds); }

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();
    void process (juce::AudioBuffer<float>&, const Settings&);

    //--- für den Editor (Audio-Thread schreibt, UI liest) --------------------------------
    std::atomic<float> speed { 1.0f };          // Laufwerk 0..1
    std::atomic<float> platterTurns { 0.0f };   // Drehwinkel des Tellers in Umdrehungen (0..1)
    std::atomic<float> vuIn[2] { 0.0f, 0.0f }, vuOut[2] { 0.0f, 0.0f };   // gleichgerichteter Mittelwert, ~300 ms

private:
    struct Svf
    {
        enum Mode { lowpass, highpass, bell, lowShelf, highShelf, bandpass };
        void set (Mode, double sr, float hz, float q, float gainDb = 0.0f);
        float process (int ch, float x) noexcept;
        void reset() noexcept { ic1[0] = ic1[1] = ic2[0] = ic2[1] = 0.0f; }
        float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f, m0 = 1.0f, m1 = 0.0f, m2 = 0.0f;
        float ic1[2] {}, ic2[2] {};
    };

    struct FirstOrder   // bilineare Abbildung von (1 + s tz) / (1 + s tp)
    {
        void set (double sr, double tz, double tp, double gain);
        double magnitude (double hz, double sr) const;
        float process (int ch, float x) noexcept
        {
            const float y = b0 * x + b1 * x1[ch] - a1 * y1[ch];
            x1[ch] = x;
            y1[ch] = y;
            return y;
        }
        void reset() noexcept { x1[0] = x1[1] = y1[0] = y1[1] = 0.0f; }
        float b0 = 1.0f, b1 = 0.0f, a1 = 0.0f;
        float x1[2] {}, y1[2] {};
    };

    struct Smooth
    {
        float cur = 0.0f, tgt = 0.0f;
        void snap (float v) noexcept { cur = tgt = v; }
        float step (float c) noexcept
        {
            cur += c * (tgt - cur);
            if (std::abs (tgt - cur) < 1.0e-6f)
                cur = tgt;
            return cur;
        }
    };

    struct Rng
    {
        uint32_t s = 0x9e3779b9u;
        float bipolar() noexcept { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float) (int32_t) s * (1.0f / 2147483648.0f); }
        float uni() noexcept { return 0.5f * (bipolar() + 1.0f); }
    };

    enum class Transport { running, stopping, stopped, starting };

    void setTargets (const Settings&);
    void stepControl();
    float readDelayed (int ch, double lag) const noexcept;
    float shape (float x, float k, float mix) const noexcept;

    double sr = 48000.0;
    int controlCountdown = 0;
    float controlCoef = 0.1f, sampleCoef = 0.01f;

    // Ziele (pro Block) und geglättete Werte
    bool needsSnap = true, pendingTrigger = false;
    float driveMix = 0.0f;
    Smooth lpLog, hpLog, monoLog, eraBellLog, eraBellDb, cartBellLog, cartBellDb, cartBellQ, lowDb, highDb, phaseDepth, phaseMix;
    Smooth gIn, gDrive, gOut, width, dist, riaaAmt, gMech, gElec, gHiss, gCrackle, gClicks, gScratch;
    Smooth dWow, dFlutter, dWarp, mon[4];
    float crackleRate = 0.0f, clickRate = 0.0f, revRate = 0.5556f, wowRate = 0.55f, flutterRate = 6.0f, humHz = 50.0f;
    int warpModel = 0, phaseModulator = 0;

    // Filter
    Svf eraHp, eraLp1, eraLp2, eraBell, cartBell, lowShelf, highShelf, sideHp, motorBp, clickBp, crackHp;
    FirstOrder pre1, pre2, play1, play2;
    float dcX[2] {}, dcY[2] {}, dcR = 0.999f;
    float apA[2] {}, ap1x[2] {}, ap1y[2] {}, ap2x[2] {}, ap2y[2] {};
    float phaseEnv = 0.0f, phaseRandom = 0.0f, phaseRandomTarget = 0.0f;
    int phaseRandomCountdown = 0;

    // Laufwerk
    std::vector<float> ring[2];
    int ringMask = 0, writePos = 0;
    double rotPhase = 0.0, wowPhase = 0.0, flutterPhase = 0.0, humPhase = 0.0;
    float flutterNoise = 0.0f;
    Transport transport = Transport::running;
    float transportSpeed = 1.0f, slowLag = 0.0f, xfade = 1.0f, xfadeLag = 0.0f;
    bool prevStop = false;

    // Geräusche
    Rng rng;
    float rumbleA[2] {}, rumbleB[2] {}, rumbleHp[2] {}, hissLp[2] {}, tick[2] {}, crackNext[2] {}, crackLp[2] {}, crackLp2[2] {}, crackLp3[2] {};
    float burst = 0.0f, scratchAt = 0.37f;

    // Anzeige
    float vuInState[2] {}, vuOutState[2] {}, vuCoef = 0.0f;
};
