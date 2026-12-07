#include "Gate2Dsp.h"

//==============================================================================
void Gate2Dsp::Svf::set (double hz, double sr) noexcept
{
    const double g = std::tan (juce::MathConstants<double>::pi * juce::jlimit (1.0, sr * 0.49, hz) / sr);
    k = 1.41421356f;   // Q = 0,707 (Butterworth)
    a1 = (float) (1.0 / (1.0 + g * (g + k)));
    a2 = (float) g * a1;
    a3 = (float) g * a2;
}

void Gate2Dsp::SlidingMax::prepare (int windowSamples)
{
    window = juce::jmax (1, windowSamples);
    value.assign ((size_t) window + 1, 0.0f);
    index.assign ((size_t) window + 1, 0);
    reset();
}

float Gate2Dsp::SlidingMax::push (float x) noexcept
{
    const int cap = (int) value.size();
    while (size > 0 && value[(size_t) ((head + size - 1) % cap)] <= x)
        --size;
    const int pos = (head + size) % cap;
    value[(size_t) pos] = x;
    index[(size_t) pos] = n;
    ++size;
    while (index[(size_t) head] <= n - window)
    {
        head = (head + 1) % cap;
        --size;
    }
    ++n;
    return value[(size_t) head];
}

//==============================================================================
float Gate2Dsp::staticGainDb (const Settings& s, float levelDb) noexcept
{
    const float half = 0.5f * juce::jlimit (0.0f, 30.0f, s.kneeDb);
    const float ratio = juce::jlimit (1.0f, 100.0f, s.ratio);
    const float range = juce::jlimit (0.0f, maxRangeDb, s.rangeDb);

    // over: Abstand in die Richtung, in der der Stil wirkt; slope: dB Wirkung je dB Abstand
    const auto curve = [half] (float over, float slope)
    {
        if (over <= -half)
            return 0.0f;
        if (half > 0.0f && over < half)
        {
            const float d = over + half;
            return slope * d * d / (4.0f * half);
        }
        return slope * over;
    };

    switch (s.style)
    {
        case ducking: return -juce::jmin (range, curve (levelDb - s.thresholdDb, ratio - 1.0f));
        case upward:  return juce::jmin (juce::jmin (range, maxBoostDb), curve (levelDb - s.thresholdDb, 1.0f - 1.0f / ratio));
        default:      return -juce::jmin (range, curve (s.thresholdDb - levelDb, ratio - 1.0f));
    }
}

//==============================================================================
void Gate2Dsp::prepare (double sr, int, int)
{
    sampleRate = sr;
    window = juce::jmax (1, (int) std::lround (detectorWindowMs * 0.001 * sr));
    peakMax.prepare (window);
    rmsRing.assign ((size_t) window, 0.0f);

    delayLength = lookaheadSamples (maxLookaheadMs, sr) + 2;
    delay.setSize (2, delayLength);
    fadeLength = juce::jmax (1, (int) std::lround (0.01 * sr));

    mix.reset (sr, 0.02);
    output.reset (sr, 0.02);
    audition.reset (sr, 0.01);
    raw.reset (sr, 0.02);
    hpHz.reset (sr, 0.05);
    lpHz.reset (sr, 0.05);
    cleanCoeff = std::exp (-1.0 / (0.001 * sr));
    reset();
}

void Gate2Dsp::reset()
{
    highPass.reset();
    lowPass.reset();
    peakMax.reset();
    std::fill (rmsRing.begin(), rmsRing.end(), 0.0f);
    rmsPos = 0;
    rmsSum = 0.0;
    delay.clear();
    delayWrite = 0;
    tapCurrent = tapNext = latencyTarget;
    fadeLeft = 0;
    holdLeft = 0;
    engaged = false;
    moved = 0.0;
    analysisCount = 0;
    lastAnalysisDb = -1000.0;
    lastDelta = 0.0;
    jitter = 0.0;
    first = true;
}

void Gate2Dsp::process (juce::AudioBuffer<float>& buffer, const juce::AudioBuffer<float>* sidechain, const Settings& s)
{
    const int numChannels = juce::jmin (2, buffer.getNumChannels());
    const int n = buffer.getNumSamples();
    if (numChannels <= 0 || n <= 0)
        return;

    const int style = juce::jlimit (0, (int) numStyles - 1, s.style);
    const bool gateStyle = isGateStyle (style);
    const float range = juce::jlimit (0.0f, maxRangeDb, s.rangeDb);
    const bool fullyClosing = gateStyle && range >= maxRangeDb;

    // Lookahead / Latenz
    latencyTarget = lookaheadSamples (s.lookaheadMs, sampleRate);

    // Sidechain-Quelle
    const int scChannels = sidechain != nullptr ? juce::jmin (2, sidechain->getNumChannels()) : 0;
    const bool useExternal = s.external && scChannels > 0 && sidechain->getNumSamples() >= n;
    externalUsed = useExternal;
    const int detChannels = useExternal ? scChannels : numChannels;

    const float hpTarget = juce::jlimit (minHighPassHz, maxLowPassHz, s.scHighPassHz);
    const float lpTarget = juce::jlimit (minHighPassHz, maxLowPassHz, s.scLowPassHz);

    if (first)
    {
        gainDb = gateStyle ? -(double) range : 0.0;
        cleanGain = fullyClosing ? 0.0 : std::pow (10.0, gainDb / 20.0);
        mix.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, s.mix));
        output.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (s.outputDb));
        audition.setCurrentAndTargetValue (s.audition ? 1.0f : 0.0f);
        raw.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, s.raw));
        decayRate = (double) juce::jmax (1.0f, range) / juce::jmax (0.001, s.releaseMs * 0.001);
        effHyst = juce::jlimit (0.0f, maxHysteresisDb, s.hysteresisDb);
        hpHz.setCurrentAndTargetValue (hpTarget);
        lpHz.setCurrentAndTargetValue (lpTarget);
        highPass.set (hpTarget, sampleRate);
        lowPass.set (lpTarget, sampleRate);
        tapCurrent = tapNext = latencyTarget;
        fadeLeft = 0;
        lastStyle = style;
        first = false;
    }

    if (style != lastStyle)
    {
        if (style == clean)
            cleanGain = lastLinearGain;   // ohne Sprung in die Rundung
        lastStyle = style;
    }

    mix.setTargetValue (juce::jlimit (0.0f, 1.0f, s.mix));
    output.setTargetValue (juce::Decibels::decibelsToGain (juce::jlimit (-48.0f, 24.0f, s.outputDb)));
    audition.setTargetValue (s.audition ? 1.0f : 0.0f);
    raw.setTargetValue (juce::jlimit (0.0f, 1.0f, s.raw));
    hpHz.setTargetValue (hpTarget);
    lpHz.setTargetValue (lpTarget);

    if (fadeLeft == 0 && latencyTarget != tapCurrent)
    {
        tapNext = latencyTarget;
        fadeLeft = fadeLength;
    }

    // Zeiten
    const double ms = 0.001 * sampleRate;
    const double attackN = juce::jmax (1.0, (double) s.attackMs * ms);
    const double releaseN = juce::jmax (1.0, (double) s.releaseMs * ms);
    const double span = juce::jmax (1.0, (double) (style == upward ? juce::jmin (range, maxBoostDb) : range));
    const double floorLin = fullyClosing ? 0.0 : std::pow (10.0, -range / 20.0);
    const double attackLinStep = (1.0 - floorLin) / attackN;
    const double attackDbStep = span / attackN;
    const double releaseDbStep = span / releaseN;
    int holdN = 0;
    if (style != expander)
    {
        const double holdMs = isPeakStyle (style) ? juce::jmax (0.0, (double) s.holdMs - detectorWindowMs) : (double) s.holdMs;
        holdN = (int) std::lround (holdMs * ms);
    }
    const bool attackUp = style != ducking;
    const bool peakStyle = isPeakStyle (style);

    // Auto: Release folgt dem gemessenen Abklingen des Materials (dB/s), höchstens 4x schneller/langsamer als der Regler;
    // Hysterese wächst mit der Unruhe des Pegels (zweite Differenz alle 10 ms, Abklingen zählt nicht).
    const double knobRate = releaseDbStep * sampleRate;   // dB/s
    const double decayAlpha = 1.0 - std::exp (-detectorWindowMs / 100.0), jitterAlpha = 1.0 - std::exp (-detectorWindowMs / 200.0);
    const double hystKnob = juce::jlimit (0.0f, maxHysteresisDb, s.hysteresisDb);
    Settings curve = s;
    curve.style = style;
    double releaseStepNow = releaseDbStep;

    auto* l = buffer.getWritePointer (0);
    auto* r = numChannels > 1 ? buffer.getWritePointer (1) : nullptr;
    const float* scL = useExternal ? sidechain->getReadPointer (0) : nullptr;
    const float* scR = useExternal ? sidechain->getReadPointer (scChannels > 1 ? 1 : 0) : nullptr;

    float inMax = 0.0f, outMax = 0.0f, scMax = 0.0f, gMin = 0.0f, gMax = 0.0f;
    int opens = 0, closes = 0;
    float levelDb = -180.0f;

    for (int i = 0; i < n; ++i)
    {
        const float xL = l[i];
        const float xR = r != nullptr ? r[i] : xL;
        inMax = juce::jmax (inMax, std::abs (xL), std::abs (xR));

        // --- Detektor ---------------------------------------------------------------
        if ((i & 15) == 0 && (hpHz.isSmoothing() || lpHz.isSmoothing()))
        {
            highPass.set (hpHz.getCurrentValue(), sampleRate);
            lowPass.set (lpHz.getCurrentValue(), sampleRate);
        }
        const float hpNow = hpHz.getNextValue();
        const float lpNow = lpHz.getNextValue();
        const bool hpOn = hpNow > minHighPassHz * 1.001f;
        const bool lpOn = lpNow < maxLowPassHz * 0.999f;

        float f[2];
        f[0] = useExternal ? scL[i] : xL;
        f[1] = useExternal ? scR[i] : (detChannels > 1 ? xR : xL);
        for (int ch = 0; ch < 2; ++ch)
        {
            float low, high;
            if (hpOn)
            {
                highPass.tick (ch, f[ch], low, high);
                f[ch] = high;
            }
            if (lpOn)
            {
                lowPass.tick (ch, f[ch], low, high);
                f[ch] = low;
            }
        }

        const float pk = peakMax.push (juce::jmax (std::abs (f[0]), std::abs (f[1])));
        const float sq = juce::jmax (f[0] * f[0], f[1] * f[1]);
        rmsSum += (double) sq - (double) rmsRing[(size_t) rmsPos];
        rmsRing[(size_t) rmsPos] = sq;
        if (++rmsPos >= window)
        {
            rmsPos = 0;
            double sum = 0.0;   // gegen Rundungsdrift neu aufsummieren
            for (auto v : rmsRing)
                sum += v;
            rmsSum = sum;
        }
        const float level = peakStyle ? pk : (float) std::sqrt (juce::jmax (0.0, 2.0 * rmsSum / window));
        scMax = juce::jmax (scMax, level);
        levelDb = level > 1.0e-9f ? 20.0f * std::log10 (level) : -180.0f;

        // --- Programmabhängige Zeiten ---------------------------------------------
        if (++analysisCount >= window)
        {
            analysisCount = 0;
            const double now = levelDb;
            if (lastAnalysisDb > -500.0)
            {
                const double delta = now - lastAnalysisDb;   // dB je 10 ms
                const bool relevant = juce::jmax (now, lastAnalysisDb) > s.thresholdDb - 24.0 && now > -120.0;
                if (delta > 6.0)
                    lastDelta = 0.0;   // Einsatz: zählt weder als Abklingen noch als Unruhe
                else if (relevant)
                {
                    const double fall = juce::jlimit (0.0, knobRate * autoRange, -delta / (detectorWindowMs * 0.001));
                    decayRate += decayAlpha * (fall - decayRate);
                    jitter += jitterAlpha * (juce::jmin (12.0, std::abs (delta - lastDelta)) - jitter);
                    lastDelta = delta;
                }
            }
            lastAnalysisDb = now;
        }
        effHyst = s.autoTime ? juce::jmin ((double) maxHysteresisDb, juce::jmax (hystKnob, 1.5 * jitter)) : hystKnob;
        releaseStepNow = s.autoTime ? juce::jlimit (releaseDbStep / autoRange, releaseDbStep * autoRange, decayRate / sampleRate)
                                    : releaseDbStep;

        // --- Hüllkurve -------------------------------------------------------------
        curve.thresholdDb = s.thresholdDb - (engaged ? (float) effHyst : 0.0f);
        const double t = s.manual ? 0.0 : staticGainDb (curve, levelDb);
        const double diff = t - gainDb;
        const double before = gainDb;

        if (diff == 0.0)
        {
            holdLeft = holdN;
        }
        else if (attackUp ? diff > 0.0 : diff < 0.0)
        {
            holdLeft = holdN;
            if (gateStyle)
            {
                const double lin = (fullyClosing && gainDb <= -maxRangeDb) ? 0.0 : std::pow (10.0, gainDb / 20.0);
                const double next = lin + attackLinStep;
                gainDb = juce::jmin (t, next >= 1.0 ? 0.0 : 20.0 * std::log10 (next));
            }
            else if (attackUp)
                gainDb = juce::jmin (t, gainDb + attackDbStep);
            else
                gainDb = juce::jmax (t, gainDb - attackDbStep);
        }
        else if (holdLeft > 0)
        {
            --holdLeft;
        }
        else
        {
            if (attackUp)
                gainDb = juce::jmax (t, gainDb - releaseStepNow);
            else
                gainDb = juce::jmin (t, gainDb + releaseStepNow);
        }

        // Zustand (auf / zu) mit 1 dB Toleranz, damit kleine Bewegungen keine Ereignisse auslösen
        const double step = gainDb - before;
        if (step != 0.0)
        {
            const bool towardEngaged = attackUp ? step > 0.0 : step < 0.0;
            if (towardEngaged != engaged)
            {
                moved += std::abs (step);
                if (moved >= 1.0)
                {
                    engaged = towardEngaged;
                    moved = 0.0;
                    (engaged ? opens : closes)++;
                }
            }
            else
                moved = 0.0;
        }

        float g = (fullyClosing && gainDb <= -maxRangeDb + 1.0e-9) ? 0.0f : (float) std::pow (10.0, gainDb / 20.0);
        if (style == clean)
        {
            cleanGain = g + cleanCoeff * (cleanGain - g);
            if (std::abs (cleanGain - g) < 1.0e-9)
                cleanGain = g;
            g = (float) cleanGain;
        }
        lastLinearGain = g;
        const float appliedDb = g > 1.0e-4f ? 20.0f * std::log10 (g) : -maxRangeDb;
        gMin = juce::jmin (gMin, appliedDb);
        gMax = juce::jmax (gMax, appliedDb);

        // --- Lookahead-Verzögerung ---------------------------------------------------
        float d[2];
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* ring = delay.getWritePointer (ch);
            ring[delayWrite] = ch == 0 ? xL : xR;
            const auto read = [&] (int tap) { return ring[(delayWrite - tap + delayLength) % delayLength]; };
            if (fadeLeft > 0)
            {
                const float a = 1.0f - (float) fadeLeft / (float) fadeLength;
                d[ch] = read (tapCurrent) + a * (read (tapNext) - read (tapCurrent));
            }
            else
                d[ch] = read (tapCurrent);
        }
        delayWrite = (delayWrite + 1) % delayLength;
        if (fadeLeft > 0 && --fadeLeft == 0)
            tapCurrent = tapNext;

        // --- Ausgang -----------------------------------------------------------------
        const float m = mix.getNextValue();
        const float o = output.getNextValue();
        const float a = audition.getNextValue();
        const float rw = raw.getNextValue();
        // Raw: vom Gate-Ausgang hinüber zum Weggeschnittenen (Eingang minus Gate-Ausgang)
        const float gated = 1.0f + m * (g - 1.0f);
        const float wetGain = (rw > 0.0f ? gated + rw * ((1.0f - gated) - gated) : gated) * o;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            float y = d[ch] * wetGain;
            if (a > 0.0f)
            {
                const float heard = numChannels == 1 && detChannels > 1 ? 0.5f * (f[0] + f[1]) : f[ch];
                y += a * (heard - y);
            }
            (ch == 0 ? l : r)[i] = y;
            outMax = juce::jmax (outMax, std::abs (y));
        }
    }

    lastLevelDb = levelDb;
    releaseMsNow = (float) (span / juce::jmax (1.0e-9, releaseStepNow) / sampleRate * 1000.0);
    meter.hysteresisDb = (float) effHyst;
    meter.releaseMs = releaseMsNow;
    meter.manual = s.manual;

    Meter::raise (meter.input, inMax);
    Meter::raise (meter.output, outMax);
    Meter::raise (meter.sidechain, scMax);
    Meter::lower (meter.minGainDb, gMin);
    Meter::raise (meter.maxGainDb, gMax);
    meter.opened += opens;
    meter.closed += closes;
    meter.engaged = engaged;
    meter.externalUsed = useExternal;
    meter.levelDb = levelDb;
    meter.gainDb = lastLinearGain > 1.0e-4f ? 20.0f * std::log10 (lastLinearGain) : -maxRangeDb;
}
