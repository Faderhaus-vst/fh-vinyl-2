#include "VinylDsp.h"
#include <complex>

using namespace juce;

namespace
{
    constexpr double twoPi = MathConstants<double>::twoPi;

    /** Klang der Jahrzehnte: Bandbreite, Verzerrung, Grundgeräusch, Stereobreite, Präsenz. */
    struct Era { float hp, lp, dist, noise, width, bellHz, bellDb; };
    constexpr Era eras[VinylDsp::numDecades] = {
        { 110.0f,  4200.0f, 0.55f, 1.8f, 0.0f, 1500.0f, 3.0f },   // 1930: Schellack, 78er, mono
        {  55.0f,  8000.0f, 0.35f, 1.4f, 0.0f, 2200.0f, 1.5f },   // 1950: frühe LP, mono
        {  35.0f, 11500.0f, 0.22f, 1.0f, 1.0f, 3000.0f, 0.8f },   // 1960: Stereo
        {  25.0f, 14500.0f, 0.14f, 0.8f, 1.0f, 3000.0f, 0.0f },   // 1970
        {  20.0f, 17000.0f, 0.08f, 0.6f, 1.0f, 3000.0f, 0.0f },   // 1980
        {  14.0f, 19500.0f, 0.04f, 0.5f, 1.0f, 3000.0f, 0.0f },   // 2000: moderne Pressung
    };

    /** Tonabnehmer: Resonanz, Bass, Höhen. */
    struct Cart { float bellHz, bellDb, bellQ, lowDb, highDb; };
    constexpr Cart carts[3] = {
        { 11000.0f, 2.5f, 1.4f, 0.0f,  0.0f },   // MM: Spulen-Resonanz
        {  9000.0f, 0.5f, 0.7f, 0.0f,  1.0f },   // MC: offen, etwas heller
        {  2500.0f, 2.0f, 0.8f, 2.0f, -4.0f },   // DJ: Mitten und Bass, wenig Höhen
    };

    // Pegel der Geräusche bei Regler 1 (vor der Wiedergabe-Entzerrung), im Messtest kalibriert
    constexpr float kRumble = 0.05f, kMotor = 0.004f, kHiss = 0.03f, kCrackle = 4.5f, kClick = 0.8f,
                    kScratch = 1.2f, kBurst = 0.05f, kHum = 0.012f;

    inline float clamp01 (float x) noexcept { return jlimit (0.0f, 1.0f, x); }
    inline float sq01 (float x) noexcept    { x = clamp01 (x); return x * x; }
}

//==============================================================================
void VinylDsp::Svf::set (Mode mode, double sampleRate, float hz, float q, float gainDb)
{
    hz = jlimit (5.0f, (float) (0.49 * sampleRate), hz);
    const float A = std::pow (10.0f, gainDb / 40.0f);
    float g = (float) std::tan (MathConstants<double>::pi * hz / sampleRate);
    float k = 1.0f / q;

    switch (mode)
    {
        case lowpass:   m0 = 0.0f; m1 = 0.0f; m2 = 1.0f; break;
        case highpass:  m0 = 1.0f; m1 = -k;   m2 = -1.0f; break;
        case bandpass:  m0 = 0.0f; m1 = k;    m2 = 0.0f; break;
        case bell:      k = 1.0f / (q * A); m0 = 1.0f; m1 = k * (A * A - 1.0f); m2 = 0.0f; break;
        case lowShelf:  g /= std::sqrt (A); m0 = 1.0f; m1 = k * (A - 1.0f); m2 = A * A - 1.0f; break;
        case highShelf: g *= std::sqrt (A); m0 = A * A; m1 = k * (1.0f - A) * A; m2 = 1.0f - A * A; break;
    }

    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
}

float VinylDsp::Svf::process (int ch, float v0) noexcept
{
    const float v3 = v0 - ic2[ch];
    const float v1 = a1 * ic1[ch] + a2 * v3;
    const float v2 = ic2[ch] + a2 * ic1[ch] + a3 * v3;
    ic1[ch] = 2.0f * v1 - ic1[ch];
    ic2[ch] = 2.0f * v2 - ic2[ch];
    return m0 * v0 + m1 * v1 + m2 * v2;
}

void VinylDsp::FirstOrder::set (double sampleRate, double tz, double tp, double gain)
{
    const double K = 2.0 * sampleRate, a0 = 1.0 + K * tp;
    b0 = (float) (gain * (1.0 + K * tz) / a0);
    b1 = (float) (gain * (1.0 - K * tz) / a0);
    a1 = (float) ((1.0 - K * tp) / a0);
}

double VinylDsp::FirstOrder::magnitude (double hz, double sampleRate) const
{
    const auto z1 = std::polar (1.0, -twoPi * hz / sampleRate);
    return std::abs (((double) b0 + (double) b1 * z1) / (1.0 + (double) a1 * z1));
}

//==============================================================================
void VinylDsp::prepare (double sampleRate, int, int)
{
    sr = sampleRate;
    controlCoef = (float) (1.0 - std::exp (-16.0 / (0.04 * sr)));
    sampleCoef = (float) (1.0 - std::exp (-1.0 / (0.015 * sr)));
    vuCoef = (float) (1.0 - std::exp (-1.0 / (0.3 * sr)));
    dcR = (float) (1.0 - twoPi * 8.0 / sr);

    const double maxLagSeconds = maxStopSeconds * 0.5 + spinUpSeconds (maxStopSeconds) * 0.5 + 0.1;
    const int size = nextPowerOfTwo ((int) (maxLagSeconds * sr) + 64);
    for (auto& r : ring)
        r.assign ((size_t) size, 0.0f);
    ringMask = size - 1;

    // RIAA: Wiedergabe (1 + s·318µ) / ((1 + s·3180µ)(1 + s·75µ)), Schnitt umgekehrt mit Pol bei 3,18 µs.
    // Beide bei 1 kHz auf 0 dB normiert.
    const double t1 = 3180e-6, t2 = 318e-6, t3 = 75e-6, t4 = 3.18e-6;
    play1.set (sr, t2, t1, 1.0);
    play2.set (sr, 0.0, t3, 1.0);
    play1.set (sr, t2, t1, 1.0 / (play1.magnitude (1000.0, sr) * play2.magnitude (1000.0, sr)));
    pre1.set (sr, t1, t2, 1.0);
    pre2.set (sr, t3, t4, 1.0);
    pre1.set (sr, t1, t2, 1.0 / (pre1.magnitude (1000.0, sr) * pre2.magnitude (1000.0, sr)));

    motorBp.set (Svf::bandpass, sr, 95.0f, 6.0f);
    crackHp.set (Svf::highpass, sr, 400.0f, 0.7071f);
    reset();
}

void VinylDsp::reset()
{
    for (auto* f : { &eraHp, &eraLp1, &eraLp2, &eraBell, &cartBell, &lowShelf, &highShelf, &sideHp, &motorBp, &clickBp, &crackHp })
        f->reset();
    for (auto* f : { &pre1, &pre2, &play1, &play2 })
        f->reset();
    for (auto& r : ring)
        std::fill (r.begin(), r.end(), 0.0f);

    for (int ch = 0; ch < 2; ++ch)
    {
        dcX[ch] = dcY[ch] = ap1x[ch] = ap1y[ch] = ap2x[ch] = ap2y[ch] = 0.0f;
        rumbleA[ch] = rumbleB[ch] = rumbleHp[ch] = hissLp[ch] = tick[ch] = crackNext[ch] = crackLp[ch] = crackLp2[ch] = crackLp3[ch] = 0.0f;
        vuInState[ch] = vuOutState[ch] = 0.0f;
        vuIn[ch].store (0.0f);
        vuOut[ch].store (0.0f);
    }

    writePos = 0;
    rotPhase = wowPhase = flutterPhase = humPhase = 0.0;
    flutterNoise = phaseEnv = phaseRandom = phaseRandomTarget = burst = 0.0f;
    phaseRandomCountdown = 0;
    transport = Transport::running;
    transportSpeed = 1.0f;
    slowLag = xfadeLag = 0.0f;
    xfade = 1.0f;
    pendingTrigger = false;
    rng = {};
    needsSnap = true;
    speed.store (1.0f);
}

//==============================================================================
void VinylDsp::setTargets (const Settings& s)
{
    const auto& e = eras[jlimit (0, numDecades - 1, s.decade)];
    const auto& c = carts[jlimit (0, 2, s.cartridge)];
    const bool lacquer = s.generation == 0;
    const float wear = clamp01 (s.wear), lofi = clamp01 (s.lofi);

    // Innenrille: bei 33 U/min am stärksten (kürzere Rille je Schwingung), bei 78 am schwächsten
    const float rpmInner = s.rpm == 2 ? 0.55f : (s.rpm == 1 ? 0.75f : 1.0f);
    const float arm = clamp01 (s.armPosition) * rpmInner;

    const float lp = e.lp * (1.0f - 0.62f * arm) * (1.0f - 0.45f * wear) * std::exp2 (-2.3f * lofi) * (lacquer ? 1.06f : 1.0f);
    const float hp = e.hp * std::exp2 (1.8f * lofi) * (1.0f + 0.3f * wear);
    lpLog.tgt = std::log2 (jlimit (200.0f, (float) (0.45 * sr), lp));
    hpLog.tgt = std::log2 (hp);
    monoLog.tgt = std::log2 (s.monoBassHz > 0.0f ? jlimit (10.0f, 1000.0f, s.monoBassHz) : 5.0f);
    eraBellLog.tgt = std::log2 (e.bellHz);
    eraBellDb.tgt = e.bellDb + 5.0f * lofi;
    cartBellLog.tgt = std::log2 (c.bellHz);
    cartBellDb.tgt = c.bellDb;
    cartBellQ.tgt = c.bellQ;
    lowDb.tgt = c.lowDb;
    highDb.tgt = c.highDb + (lacquer ? 1.0f : 0.0f) - 2.0f * wear;
    phaseDepth.tgt = s.phaseOn ? clamp01 (s.phaseLevel) : 0.0f;
    phaseMix.tgt = s.phaseOn ? 1.0f : 0.0f;

    gIn.tgt = Decibels::decibelsToGain (s.inputDb);
    gDrive.tgt = Decibels::decibelsToGain (jmax (0.0f, s.driveDb));
    driveMix = jmax (0.0f, s.driveDb) / 24.0f;
    gOut.tgt = Decibels::decibelsToGain (s.outputDb);
    width.tgt = e.width;
    dist.tgt = e.dist * (lacquer ? 0.8f : 1.0f) + 0.35f * arm + 0.3f * wear + 0.25f * lofi;
    riaaAmt.tgt = s.riaa ? 1.0f : 0.0f;

    const float eraN = e.noise, genN = lacquer ? 0.35f : 1.0f, deckN = s.turntable == 1 ? 2.0f : 1.0f;
    gMech.tgt = sq01 (s.mechanical) * eraN * deckN;
    gElec.tgt = sq01 (s.electrical) * eraN;
    gHiss.tgt = sq01 (s.hiss + 0.6f * wear) * eraN * genN;
    gCrackle.tgt = sq01 (s.crackle) * eraN * genN;
    gClicks.tgt = sq01 (s.clicks) * eraN * genN;
    gScratch.tgt = sq01 (s.scratch) * eraN;

    const float d = clamp01 (s.density);
    crackleRate = (20.0f + 980.0f * d * std::sqrt (d)) * (1.0f + wear);   // hörbar wie die Referenzen: ~120-300 Klicks/s
    clickRate = (0.3f + 5.0f * d) * (1.0f + wear);

    revRate = rpmValue (s.rpm) / 60.0f;
    wowRate = jlimit (0.05f, 20.0f, s.wowRate);
    flutterRate = jlimit (0.5f, 60.0f, s.flutterRate);
    dWow.tgt = clamp01 (s.wowDepth) * 0.006f * (float) sr;
    dFlutter.tgt = clamp01 (s.flutterDepth) * 0.00035f * (float) sr;
    dWarp.tgt = clamp01 (s.warp) * 0.004f * (float) sr;
    humHz = s.humHz == 1 ? 60.0f : 50.0f;
    warpModel = jlimit (0, 2, s.warpModel);
    phaseModulator = jlimit (0, 2, s.phaseModulator);

    static constexpr float monitorWeights[4][4] = { { 1, 0, 0, 1 }, { 1, 0, 1, 0 }, { 0, 1, 0, 1 }, { 0.5f, 0.5f, 0.5f, 0.5f } };
    for (int i = 0; i < 4; ++i)
        mon[i].tgt = monitorWeights[jlimit (0, 3, s.monitor)][i];
}

void VinylDsp::stepControl()
{
    const float c = controlCoef;
    for (auto* v : { &lpLog, &hpLog, &monoLog, &eraBellLog, &eraBellDb, &cartBellLog, &cartBellDb, &cartBellQ, &lowDb, &highDb })
        v->step (c);

    eraHp.set (Svf::highpass, sr, std::exp2 (hpLog.cur), 0.7071f);
    eraLp1.set (Svf::lowpass, sr, std::exp2 (lpLog.cur), 0.5412f);
    eraLp2.set (Svf::lowpass, sr, std::exp2 (lpLog.cur), 1.3066f);
    eraBell.set (Svf::bell, sr, std::exp2 (eraBellLog.cur), 0.8f, eraBellDb.cur);
    cartBell.set (Svf::bell, sr, std::exp2 (cartBellLog.cur), cartBellQ.cur, cartBellDb.cur);
    lowShelf.set (Svf::lowShelf, sr, 100.0f, 0.7071f, lowDb.cur);
    highShelf.set (Svf::highShelf, sr, 8000.0f, 0.7071f, highDb.cur);
    sideHp.set (Svf::highpass, sr, std::exp2 (monoLog.cur), 0.7071f);

    // Phase Distortion: zwei Allpässe je Kanal, links und rechts gegenläufig moduliert
    const float depth = phaseDepth.step (c);
    if (--phaseRandomCountdown <= 0)
    {
        phaseRandomTarget = rng.bipolar();
        phaseRandomCountdown = (int) (0.25 * sr / 16.0);
    }
    phaseRandom += (float) (1.0 - std::exp (-twoPi * 4.0 * 16.0 / sr)) * (phaseRandomTarget - phaseRandom);

    float m = 0.0f;
    if (phaseModulator == 0)      m = (float) std::sin (twoPi * rotPhase * 4.0);
    else if (phaseModulator == 1) m = phaseRandom;
    else                          m = jlimit (-1.0f, 1.0f, phaseEnv * 6.0f - 1.0f);

    for (int ch = 0; ch < 2; ++ch)
    {
        const float hz = 700.0f * std::exp2 ((ch == 0 ? 2.5f : -2.5f) * depth * m);
        const float t = (float) std::tan (MathConstants<double>::pi * hz / sr);
        apA[ch] = (t - 1.0f) / (t + 1.0f);
    }
}

float VinylDsp::readDelayed (int ch, double lag) const noexcept
{
    lag = jlimit (0.0, (double) ringMask - 8.0, lag);
    const double pos = (double) writePos - lag;
    const double fl = std::floor (pos);
    const int i = (int) fl;
    const float f = (float) (pos - fl);
    const auto& b = ring[ch];
    auto at = [&] (int k) { return b[(size_t) (k & ringMask)]; };

    if (lag < 2.0)   // nicht in die Zukunft lesen: linear zwischen den letzten beiden Samples
        return at (i) + f * (at (i + 1) - at (i));

    const float xm1 = at (i - 1), x0 = at (i), x1 = at (i + 1), x2 = at (i + 2);
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

float VinylDsp::shape (float u, float k, float mix) const noexcept
{
    if (mix <= 0.0f)
        return u;
    const float v = u + 0.12f * mix * u * u;   // leicht unsymmetrisch: auch geradzahlige Obertöne
    return u + mix * (std::tanh (k * v) / k - u);
}

//==============================================================================
void VinylDsp::process (AudioBuffer<float>& buffer, const Settings& s)
{
    const int numChannels = jmin (2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    if (numChannels == 0 || numSamples == 0)
        return;

    setTargets (s);
    if (needsSnap)
    {
        for (auto* v : { &lpLog, &hpLog, &monoLog, &eraBellLog, &eraBellDb, &cartBellLog, &cartBellDb, &cartBellQ, &lowDb, &highDb,
                         &phaseDepth, &phaseMix, &gIn, &gDrive, &gOut, &width, &dist, &riaaAmt, &gMech, &gElec, &gHiss,
                         &gCrackle, &gClicks, &gScratch, &dWow, &dFlutter, &dWarp, &mon[0], &mon[1], &mon[2], &mon[3] })
            v->snap (v->tgt);
        controlCountdown = 0;
        needsSnap = false;
    }

    if (s.stop && ! prevStop)
        pendingTrigger = true;
    prevStop = s.stop;

    const float stopSeconds = jlimit (0.05f, maxStopSeconds, s.stopSeconds);
    const float down = 1.0f / (float) (stopSeconds * sr);
    const float up = 1.0f / (float) (spinUpSeconds (stopSeconds) * sr);
    const float xfadeStep = 1.0f / (float) (0.03 * sr);
    const float maxLag = (float) ringMask - 64.0f;
    const float c = sampleCoef;
    const float crackLpC = (float) (1.0 - std::exp (-twoPi * 5000.0 / sr));
    const float rumbleLp = (float) (1.0 - std::exp (-twoPi * 40.0 / sr));
    const float hissLpC = (float) (1.0 - std::exp (-twoPi * 6000.0 / sr));
    const float flutterNoiseC = (float) (1.0 - std::exp (-twoPi * 12.0 / sr));
    const float burstDecay = (float) std::exp (-1.0 / (0.015 * sr));
    const float envRelease = (float) (1.0 - std::exp (-1.0 / (0.08 * sr)));

    auto* L = buffer.getWritePointer (0);
    auto* R = numChannels > 1 ? buffer.getWritePointer (1) : nullptr;

    for (int i = 0; i < numSamples; ++i)
    {
        if (--controlCountdown <= 0)
        {
            stepControl();
            controlCountdown = 16;
        }

        //--- Laufwerk: Geschwindigkeit -------------------------------------------------
        switch (transport)
        {
            case Transport::running:
                if (xfade >= 1.0f && (s.autoResume ? pendingTrigger : s.stop))
                {
                    transport = Transport::stopping;
                    pendingTrigger = false;
                }
                break;

            case Transport::stopping:
                transportSpeed -= down;
                if (! s.autoResume && ! s.stop)
                    transport = Transport::starting;
                else if (transportSpeed <= 0.0f)
                {
                    transportSpeed = 0.0f;
                    transport = Transport::stopped;
                    slowLag = 0.0f;   // still: Leseposition darf springen
                }
                break;

            case Transport::stopped:
                if (s.autoResume || ! s.stop)
                    transport = Transport::starting;
                break;

            case Transport::starting:
                transportSpeed += up;
                if (! s.autoResume && s.stop)
                    transport = Transport::stopping;
                else if (transportSpeed >= 1.0f)
                {
                    transportSpeed = 1.0f;
                    transport = Transport::running;
                    pendingTrigger = false;
                    if (slowLag > 0.5f) { xfade = 0.0f; xfadeLag = slowLag; }   // zurück auf das Live-Signal blenden
                    slowLag = 0.0f;
                }
                break;
        }

        if (transport == Transport::stopping || transport == Transport::starting)
            slowLag = jmin (maxLag, slowLag + (1.0f - transportSpeed));

        const float spd = transportSpeed;
        const float fade = spd >= 0.12f ? 1.0f : [] (float x) { return x * x * (3.0f - 2.0f * x); } (spd / 0.12f);

        const double prevRot = rotPhase;
        rotPhase += revRate * spd / sr;
        const bool scratchNow = (prevRot < scratchAt && rotPhase >= scratchAt) || (rotPhase >= 1.0 + scratchAt);
        if (rotPhase >= 1.0)
            rotPhase -= 1.0;

        //--- Eingang, Breite, Mono-Bass -------------------------------------------------
        const float gi = gIn.step (c);
        float l = L[i] * gi;
        const float r = R != nullptr ? R[i] * gi : l;

        vuInState[0] += vuCoef * (std::abs (l) - vuInState[0]);
        vuInState[1] += vuCoef * (std::abs (r) - vuInState[1]);

        const float mid = 0.5f * (l + r);
        const float side = sideHp.process (0, 0.5f * (l - r) * width.step (c));
        float x[2] = { mid + side, mid - side };

        //--- Schnitt: RIAA-Vorverzerrung, Drive, Verzerrung -----------------------------
        const float riaa = riaaAmt.step (c);
        const float drive = gDrive.step (c);
        const float dd = dist.step (c);
        const float k = 1.0f + 5.0f * dd;
        const float mix = clamp01 (2.0f * dd + driveMix);

        phaseEnv += (std::abs (mid) > phaseEnv ? 0.2f : envRelease) * (std::abs (mid) - phaseEnv);
        const float pmix = phaseMix.step (c);

        for (int ch = 0; ch < 2; ++ch)
        {
            const float pre = pre2.process (ch, pre1.process (ch, x[ch]));
            float y = x[ch] + riaa * (pre - x[ch]);
            y = shape (y * 0.25f * drive, k, mix) * 4.0f / drive;

            const float dc = y - dcX[ch] + dcR * dcY[ch];   // Gleichanteil der Unsymmetrie entfernen
            dcX[ch] = y;
            dcY[ch] = dc;
            y = dc;

            if (pmix > 0.0f)
            {
                const float a = apA[ch];
                const float y1 = a * y + ap1x[ch] - a * ap1y[ch];
                ap1x[ch] = y; ap1y[ch] = y1;
                const float y2 = a * y1 + ap2x[ch] - a * ap2y[ch];
                ap2x[ch] = y1; ap2y[ch] = y2;
                y += pmix * (y2 - y);
            }

            ring[ch][(size_t) writePos] = y;
        }

        //--- Laufwerk: Wow, Flutter, Warp ----------------------------------------------
        wowPhase += wowRate * spd / sr;
        flutterPhase += flutterRate * spd / sr;
        if (wowPhase >= 1.0) wowPhase -= 1.0;
        if (flutterPhase >= 1.0) flutterPhase -= 1.0;
        flutterNoise += flutterNoiseC * (rng.bipolar() * 20.0f - flutterNoise);

        const double theta = twoPi * rotPhase;
        double warpShape = 0.5 * (1.0 + std::sin (theta));
        if (warpModel == 1)      warpShape = 0.5 * (1.0 + std::sin (2.0 * theta));
        else if (warpModel == 2) warpShape = 0.5 * (1.0 + 0.75 * std::sin (theta) + 0.25 * std::sin (3.0 * theta + 0.5));

        const float wd = dWow.step (c), fd = dFlutter.step (c), pd = dWarp.step (c);
        double modLag = 0.0;
        if (wd > 0.0f) modLag += wd * 0.5 * (1.0 + std::sin (twoPi * wowPhase));
        if (fd > 0.0f) modLag += fd * (0.4 * (1.0 + std::sin (twoPi * flutterPhase)) + 0.2 * jlimit (0.0f, 1.0f, 0.5f + flutterNoise));
        if (pd > 0.0f) modLag += pd * warpShape;

        float y[2];
        for (int ch = 0; ch < 2; ++ch)
        {
            if (xfade < 1.0f)
            {
                const float a = readDelayed (ch, xfadeLag + modLag), b = readDelayed (ch, modLag);
                y[ch] = a + (b - a) * xfade;
            }
            else
                y[ch] = readDelayed (ch, slowLag + modLag);
            y[ch] *= fade;
        }
        if (xfade < 1.0f)
            xfade = jmin (1.0f, xfade + xfadeStep);
        writePos = (writePos + 1) & ringMask;

        //--- Rillengeräusche ------------------------------------------------------------
        const float gm = gMech.step (c), gh = gHiss.step (c), gc = gCrackle.step (c), gk = gClicks.step (c), gs = gScratch.step (c);
        float noise[2] = { 0.0f, 0.0f };

        if (gm > 0.0f)
        {
            for (int j = 0; j < 2; ++j)   // 0 = Mitte (seitlich), 1 = Seite (senkrechte Bewegung)
            {
                rumbleA[j] += rumbleLp * (rng.bipolar() - rumbleA[j]);
                rumbleB[j] += rumbleLp * (rumbleA[j] - rumbleB[j]);
            }
            const float motor = motorBp.process (0, rng.bipolar()) * kMotor * spd;
            const float rm = 0.45f * rumbleB[0], rs = rumbleB[1];
            noise[0] += gm * ((rm + rs) * kRumble + motor);
            noise[1] += gm * ((rm - rs) * kRumble + motor);
        }

        if (gh > 0.0f)
            for (int ch = 0; ch < 2; ++ch)
            {
                hissLp[ch] += hissLpC * (rng.bipolar() - hissLp[ch]);
                noise[ch] += gh * kHiss * hissLp[ch];
            }

        if (gc > 0.0f && rng.uni() < crackleRate * spd / (float) sr)
        {
            // Pegel nach Potenzgesetz wie bei echten Platten: je 6 dB leiser etwa doppelt so viele Klicks, ~40 dB Spanne.
            // Form: sehr kurzer, zweipoliger Impuls (0,1 ms), Rückschwung zufällig - hell wie in den Referenzaufnahmen.
            const float u = jmax (1.0e-4f, rng.uni());
            const float amp = gc * kCrackle * jmin (1.0f, std::pow (u, -0.87f) / 120.0f) * (rng.bipolar() < 0.0f ? -1.0f : 1.0f);
            const float back = 0.1f + 0.5f * rng.uni();
            const float pan = rng.uni();
            const float gl = std::sqrt (1.0f - pan), gr = std::sqrt (pan);
            tick[0] += amp * gl;
            tick[1] += amp * gr;
            crackNext[0] -= amp * gl * back;
            crackNext[1] -= amp * gr * back;
        }

        float clickIn[2] = { 0.0f, 0.0f };
        if (gk > 0.0f && rng.uni() < clickRate * spd / (float) sr)
        {
            clickBp.set (Svf::bandpass, sr, 1500.0f + 3500.0f * rng.uni(), 1.2f);
            const float amp = gk * kClick * (0.4f + 0.6f * rng.uni()) * (rng.bipolar() < 0.0f ? -1.0f : 1.0f);
            const float pan = 0.25f + 0.5f * rng.uni();
            clickIn[0] += amp * std::sqrt (1.0f - pan);
            clickIn[1] += amp * std::sqrt (pan);
        }
        if (gs > 0.0f && scratchNow)
        {
            clickBp.set (Svf::bandpass, sr, 1200.0f, 1.2f);
            clickIn[0] += gs * kScratch;
            clickIn[1] += gs * kScratch * 0.8f;
            burst = 1.0f;
        }

        float bright[2];   // Knistern und Knackser: nach der Entzerrung, sonst werden sie dumpf
        for (int ch = 0; ch < 2; ++ch)
        {
            const float t = crackHp.process (ch, tick[ch]);
            tick[ch] = crackNext[ch];
            crackNext[ch] = 0.0f;
            crackLp[ch] += crackLpC * (t - crackLp[ch]);
            crackLp2[ch] += crackLpC * (crackLp[ch] - crackLp2[ch]);
            crackLp3[ch] += crackLpC * (crackLp2[ch] - crackLp3[ch]);   // Schwerpunkt 3-6 kHz, über 8 kHz fallend wie in den Referenzen
            bright[ch] = crackLp3[ch] + clickBp.process (ch, clickIn[ch]);
        }
        if (burst > 1.0e-4f)
        {
            noise[0] += gs * kBurst * burst * rng.bipolar();
            noise[1] += gs * kBurst * burst * rng.bipolar();
            burst *= burstDecay;
        }

        //--- Wiedergabe: RIAA-Entzerrung, Bandbreite, Tonabnehmer -----------------------
        const float ge = gElec.step (c), go = gOut.step (c);
        float hum = 0.0f;
        if (ge > 0.0f)
        {
            humPhase += humHz / sr;
            if (humPhase >= 1.0) humPhase -= 1.0;
            const double p = twoPi * humPhase;
            hum = ge * kHum * (float) (0.55 * std::sin (p) + 0.35 * std::sin (2.0 * p) + 0.3 * std::sin (3.0 * p) + 0.12 * std::sin (5.0 * p));
        }

        float out[2];
        for (int ch = 0; ch < 2; ++ch)
        {
            float v = y[ch] + noise[ch] * fade;
            const float play = play2.process (ch, play1.process (ch, v));
            v += riaa * (play - v) + bright[ch] * fade;
            v = eraHp.process (ch, v);
            v = eraLp2.process (ch, eraLp1.process (ch, v));
            v = eraBell.process (ch, v);
            v = cartBell.process (ch, v);
            v = highShelf.process (ch, lowShelf.process (ch, v));
            out[ch] = (v + hum) * go;
        }

        const float m0 = mon[0].step (c), m1 = mon[1].step (c), m2 = mon[2].step (c), m3 = mon[3].step (c);
        const float ol = m0 * out[0] + m1 * out[1];
        const float orr = m2 * out[0] + m3 * out[1];

        vuOutState[0] += vuCoef * (std::abs (ol) - vuOutState[0]);
        vuOutState[1] += vuCoef * (std::abs (orr) - vuOutState[1]);

        if (R != nullptr)
        {
            L[i] = ol;
            R[i] = orr;
        }
        else
            L[i] = 0.5f * (ol + orr);
    }

    speed.store (transportSpeed);
    platterTurns.store ((float) rotPhase);
    for (int ch = 0; ch < 2; ++ch)
    {
        vuIn[ch].store (vuInState[ch]);
        vuOut[ch].store (vuOutState[ch]);
    }
}
