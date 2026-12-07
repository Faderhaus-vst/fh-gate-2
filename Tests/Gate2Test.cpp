// Messprogramm für FH Gate 2 - läuft im Release-CI, Release nur wenn alles grün ist.
#include "Gate2Dsp.h"
#include "PbTest.h"
#include <memory>
#include <functional>

using namespace pbtest;
using Settings = Gate2Dsp::Settings;

namespace
{
    std::unique_ptr<Gate2Dsp> make (double sr)
    {
        auto d = std::make_unique<Gate2Dsp>();
        d->prepare (sr, 512, 2);
        return d;
    }

    float dbToGain (float db) { return juce::Decibels::decibelsToGain (db, -300.0f); }

    /** Ton, dessen Pegel abschnittsweise wechselt: { bis Sekunde, Pegel dB } ... (-200 = still) */
    Buffer toneSections (double hz, double sr, std::initializer_list<std::pair<double, float>> sections, int channels = 2)
    {
        double total = 0.0;
        for (auto& s : sections)
            total = juce::jmax (total, s.first);
        auto b = sine (hz, total, sr, 1.0f, channels);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double t = i / sr;
            float db = -200.0f;
            for (auto& s : sections)
                if (t < s.first) { db = s.second; break; }
            for (int ch = 0; ch < channels; ++ch)
                b.setSample (ch, i, b.getSample (ch, i) * dbToGain (db));
        }
        return b;
    }

    /** Verarbeitet in Blöcken; perBlock darf die Einstellungen je Block ändern (Startsample).
        trace: Verstärkung (dB) nach jedem Block. */
    void run (Gate2Dsp& d, Buffer& x, const Buffer* sc, Settings s, int block = 64,
              std::vector<float>* trace = nullptr, std::function<void (Settings&, int)> perBlock = {})
    {
        for (int start = 0; start < x.getNumSamples(); start += block)
        {
            const int len = juce::jmin (block, x.getNumSamples() - start);
            Buffer view (x.getArrayOfWritePointers(), x.getNumChannels(), start, len);
            std::unique_ptr<Buffer> scView;
            if (sc != nullptr)
                scView = std::make_unique<Buffer> (const_cast<float* const*> (sc->getArrayOfReadPointers()), sc->getNumChannels(), start, len);
            if (perBlock)
                perBlock (s, start);
            d.process (view, scView.get(), s);
            if (trace != nullptr)
                trace->push_back (d.getGainDb());
        }
    }

    /** Ausgang / Eingang in dB (RMS) über ein Stück. */
    float changeDb (const Buffer& in, const Buffer& out, double sr, double from, double to)
    {
        const int a = (int) (from * sr), len = (int) ((to - from) * sr);
        return rmsDb (out, a, len) - rmsDb (in, a, len);
    }

    /** Erstes Sample (ab from), ab dem cond gilt; -1 = nie. */
    int firstWhere (const std::vector<float>& g, int from, std::function<bool (float)> cond)
    {
        for (int k = juce::jmax (0, from); k < (int) g.size(); ++k)
            if (cond (g[(size_t) k]))
                return k;
        return -1;
    }

    /** Größter Sprung relativ zum Sprung eines Sinus gleicher Spitze und Frequenz (1 = so glatt wie der Ton).
        clickAt: wo er liegt (Sekunden), für die Meldung. */
    double clickAt = 0.0;
    float clickRatio (const Buffer& out, float amplitude, double hz, double sr)
    {
        const float sineStep = amplitude * (float) (2.0 * std::sin (juce::MathConstants<double>::pi * hz / sr));
        float m = 0.0f;
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
            for (int i = 1; i < out.getNumSamples(); ++i)
            {
                const float step = std::abs (out.getSample (ch, i) - out.getSample (ch, i - 1));
                if (step > m)
                {
                    m = step;
                    clickAt = i / sr;
                }
            }
        return m / sineStep;
    }

    /** Wie clickRatio, aber auf die örtliche Spitze (± eine Periode) bezogen - für Signale, deren Pegel sich
        gewollt ändert (Upward hebt an, Ducking senkt ab). */
    float localClickRatio (const Buffer& out, double hz, double sr)
    {
        const int w = (int) std::ceil (sr / hz);
        const float unit = (float) (2.0 * std::sin (juce::MathConstants<double>::pi * hz / sr));
        float m = 0.0f;
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
        {
            const auto* y = out.getReadPointer (ch);
            for (int i = 1; i < out.getNumSamples(); ++i)
            {
                const float step = std::abs (y[i] - y[i - 1]);
                float local = 0.0f;
                for (int k = juce::jmax (0, i - w); k < juce::jmin (out.getNumSamples(), i + w); ++k)
                    local = juce::jmax (local, std::abs (y[k]));
                const float ratio = step / juce::jmax (1.0e-4f, local * unit);
                if (ratio > m)
                {
                    m = ratio;
                    clickAt = i / sr;
                }
            }
        }
        return m;
    }

    const char* styleName (int s)
    {
        static const char* names[] = { "Classic", "Clean", "Expander", "Ducking", "Upward" };
        return names[s];
    }
}

int main()
{
    Report r ("FH Gate 2");
    constexpr double sr = 48000.0;

    //==========================================================================
    // 1) Schließt unter dem Threshold um die Range, offen bitgenau
    for (int style : { (int) Gate2Dsp::classic, (int) Gate2Dsp::clean, (int) Gate2Dsp::expander })
    {
        Settings s;
        s.style = style;
        s.thresholdDb = -40.0f;
        s.ratio = 100.0f;
        s.rangeDb = 30.0f;

        auto d = make (sr);
        auto x = sine (1000.0, 1.0, sr, dbToGain (-30.0f));
        const auto in = x;
        run (*d, x, nullptr, s);
        float diff = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 24000; i < 48000; ++i)
                diff = juce::jmax (diff, std::abs (x.getSample (ch, i) - in.getSample (ch, i)));
        r.check (diff == 0.0f, juce::String (styleName (style)) + ": über Threshold offen, Ausgang bitgenau" + (diff > 0.0f ? " (Abw. " + juce::String (diff) + ", g " + juce::String (d->getOutputGain(), 9) + ")" : juce::String()));

        auto d2 = make (sr);
        auto y = sine (1000.0, 1.0, sr, dbToGain (-50.0f));
        const auto in2 = y;
        run (*d2, y, nullptr, s);
        const float c = changeDb (in2, y, sr, 0.5, 1.0);
        r.check (near (c, -30.0f, 0.05f), juce::String (styleName (style)) + ": unter Threshold -" + fmt (-c) + " dB (Range 30)");

        s.rangeDb = 80.0f;
        auto d3 = make (sr);
        auto z = sine (1000.0, 1.0, sr, dbToGain (-50.0f));
        run (*d3, z, nullptr, s);
        r.check (peak (z, 24000, 24000) == 0.0f, juce::String (styleName (style)) + ": Range 80 dB = ganz zu (exakt 0)");
    }
    {
        Settings s;
        s.rangeDb = 0.0f;
        auto d = make (sr);
        auto x = sine (1000.0, 1.0, sr, dbToGain (-60.0f));
        const auto in = x;
        run (*d, x, nullptr, s);
        float diff = 0.0f;
        for (int i = 0; i < 48000; ++i)
            diff = juce::jmax (diff, std::abs (x.getSample (0, i) - in.getSample (0, i)));
        r.check (diff == 0.0f, "Range 0 dB: wirkungslos, bitgenau");
    }

    //==========================================================================
    // 2) Kennlinien (stehende Töne, gemessen gegen die Formel)
    {
        struct Case { int style; float thr, ratio, knee, range, level, expected; };
        const Case cases[] = {
            { Gate2Dsp::expander, -30.0f, 2.0f,  0.0f, 80.0f, -20.0f,   0.0f },
            { Gate2Dsp::expander, -30.0f, 2.0f,  0.0f, 80.0f, -30.0f,   0.0f },
            { Gate2Dsp::expander, -30.0f, 2.0f,  0.0f, 80.0f, -36.0f,  -6.0f },
            { Gate2Dsp::expander, -30.0f, 2.0f,  0.0f, 80.0f, -50.0f, -20.0f },
            { Gate2Dsp::expander, -30.0f, 4.0f,  0.0f, 80.0f, -40.0f, -30.0f },
            { Gate2Dsp::expander, -30.0f, 4.0f,  0.0f, 20.0f, -40.0f, -20.0f },   // Range begrenzt
            { Gate2Dsp::expander, -30.0f, 4.0f, 12.0f, 80.0f, -30.0f, -4.5f },    // Knie-Mitte: 3 * 6² / 24
            { Gate2Dsp::expander, -30.0f, 4.0f, 12.0f, 80.0f, -25.0f, -0.125f },  // im Knie: 3 * 1² / 24
            { Gate2Dsp::expander, -30.0f, 4.0f, 12.0f, 80.0f, -40.0f, -30.0f },   // unter dem Knie: linear
            { Gate2Dsp::classic,  -40.0f, 4.0f,  0.0f, 80.0f, -45.0f, -15.0f },
            { Gate2Dsp::clean,    -40.0f, 3.0f,  0.0f, 80.0f, -45.0f, -10.0f },
            { Gate2Dsp::upward,   -30.0f, 2.0f,  0.0f, 24.0f, -24.0f,   3.0f },   // 6 dB über: +6 * (1 - 1/2)
            { Gate2Dsp::upward,   -30.0f, 4.0f,  0.0f, 24.0f, -18.0f,   9.0f },   // 12 dB über: +12 * 0,75
            { Gate2Dsp::upward,   -30.0f, 4.0f,  0.0f,  6.0f, -18.0f,   6.0f },   // Range begrenzt
            { Gate2Dsp::upward,   -30.0f, 4.0f,  0.0f, 24.0f, -40.0f,   0.0f },
        };
        for (auto& c : cases)
        {
            Settings s;
            s.style = c.style;
            s.thresholdDb = c.thr;
            s.ratio = c.ratio;
            s.kneeDb = c.knee;
            s.rangeDb = c.range;
            s.attackMs = 5.0f;
            s.releaseMs = 50.0f;
            const float formula = Gate2Dsp::staticGainDb (s, c.level);

            auto d = make (sr);
            auto x = sine (1000.0, 1.5, sr, dbToGain (c.level));
            const auto in = x;
            run (*d, x, nullptr, s);
            const float got = changeDb (in, x, sr, 1.0, 1.5);
            r.check (near (got, c.expected, 0.05f) && near (formula, c.expected, 1.0e-3f),
                     juce::String (styleName (c.style)) + " Thr " + fmt (c.thr, 0) + ", Ratio " + fmt (c.ratio, 0)
                         + ", Knie " + fmt (c.knee, 0) + ", Range " + fmt (c.range, 0) + ": " + fmt (c.level, 0) + " dB -> "
                         + fmt (got, 2) + " dB (soll " + fmt (c.expected, 3) + ")");
        }
    }

    //==========================================================================
    // 3) Ducking mit externem Sidechain
    {
        Settings s;
        s.style = Gate2Dsp::ducking;
        s.thresholdDb = -30.0f;
        s.ratio = 100.0f;
        s.rangeDb = 12.0f;
        s.attackMs = 10.0f;
        s.holdMs = 0.0f;
        s.releaseMs = 100.0f;
        s.external = true;

        auto main = sine (1000.0, 2.0, sr, dbToGain (-20.0f));   // laut, über dem Threshold - darf selbst nicht ducken
        const auto in = main;
        auto sc = toneSections (200.0, sr, { { 0.5, -200.0f }, { 1.5, -10.0f }, { 2.0, -200.0f } });
        auto d = make (sr);
        std::vector<float> g;
        run (*d, main, &sc, s, 1, &g);

        r.check (d->usedExternal(), "Ducking: externer Sidechain wird benutzt");
        r.check (near (changeDb (in, main, sr, 0.2, 0.5), 0.0f, 0.01f), "Ducking: Sidechain still -> Signal unverändert (Eingang laut)");
        const float ducked = changeDb (in, main, sr, 1.0, 1.45);
        r.check (near (ducked, -12.0f, 0.05f), "Ducking: Sidechain laut -> " + fmt (ducked) + " dB (Range 12)");
        r.check (near (changeDb (in, main, sr, 1.8, 2.0), 0.0f, 0.01f), "Ducking: danach wieder unverändert");

        const int onset = (int) (0.5 * sr);
        const int full = firstWhere (g, onset, [] (float v) { return v <= -12.0f + 1.0e-4f; });
        const double attack = (full - onset) * 1000.0 / sr;
        r.check (std::abs (attack - 10.0) < 0.2, "Ducking Attack 10 ms: ganz abgesenkt nach " + fmt ((float) attack, 2) + " ms");
        const int stop = (int) (1.5 * sr);
        const int rise = firstWhere (g, stop, [] (float v) { return v > -12.0f + 1.0e-4f; });
        const int back = firstWhere (g, stop, [] (float v) { return v >= 0.0f; });
        const double wait = (rise - stop) * 1000.0 / sr, rel = (back - rise) * 1000.0 / sr;
        r.check (std::abs (wait - 10.0) < 0.3, "Ducking: Rückkehr beginnt " + fmt ((float) wait, 2) + " ms nach dem Ende (Detektor-Fenster 10 ms)");
        r.check (std::abs (rel - 100.0) < 0.3, "Ducking Release 100 ms: zurück nach " + fmt ((float) rel, 2) + " ms");

        // ohne Sidechain-Bus fällt "extern" auf den Eingang zurück -> der laute Eingang duckt sich selbst
        auto d2 = make (sr);
        auto m2 = sine (1000.0, 1.0, sr, dbToGain (-20.0f));
        const auto in2 = m2;
        run (*d2, m2, nullptr, s);
        r.check (! d2->usedExternal() && near (changeDb (in2, m2, sr, 0.5, 1.0), -12.0f, 0.05f),
                 "Ducking ohne Sidechain-Bus: Eingang als Sidechain (-12 dB)");

        // Mono-Sidechain an Stereo-Eingang
        auto d3 = make (sr);
        auto m3 = sine (1000.0, 1.0, sr, dbToGain (-20.0f));
        const auto in3 = m3;
        auto sc3 = sine (200.0, 1.0, sr, dbToGain (-10.0f), 1);
        run (*d3, m3, &sc3, s);
        r.check (near (changeDb (in3, m3, sr, 0.5, 1.0), -12.0f, 0.05f) && allFinite (m3), "Ducking: Mono-Sidechain");
    }

    //==========================================================================
    // 4) Zeiten (Classic): Attack linear auf, Hold, Release gleichmäßig in dB - bei 44,1 / 48 / 96 kHz
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        Settings s;
        s.thresholdDb = -40.0f;
        s.ratio = 100.0f;
        s.rangeDb = 80.0f;
        s.attackMs = 5.0f;
        s.holdMs = 50.0f;
        s.releaseMs = 200.0f;
        auto d = make (rate);
        auto x = toneSections (1000.0, rate, { { 0.5, -60.0f }, { 1.0, -20.0f }, { 1.5, -60.0f } });
        std::vector<float> g;
        run (*d, x, nullptr, s, 1, &g);
        const auto msAt = [&] (int k) { return k * 1000.0 / rate; };
        const juce::String at = " @" + fmt ((float) rate / 1000.0f, 1) + " kHz";

        const int full = firstWhere (g, (int) (0.5 * rate), [] (float v) { return v >= 0.0f; });
        const double attack = msAt (full) - 500.0;
        r.check (std::abs (attack - 5.0) < 0.1, "Attack 5 ms: ganz offen nach " + fmt ((float) attack, 2) + " ms" + at);

        const int startClose = firstWhere (g, (int) (1.0 * rate), [] (float v) { return v < 0.0f; });
        const int minus40 = firstWhere (g, (int) (1.0 * rate), [] (float v) { return v <= -40.0f; });
        const int closed = firstWhere (g, (int) (1.0 * rate), [] (float v) { return v <= -80.0f; });
        const double hold = msAt (startClose) - 1000.0;
        const double half = msAt (minus40) - msAt (startClose), all = msAt (closed) - msAt (startClose);
        r.check (std::abs (hold - 50.0) < 0.2, "Hold 50 ms: schließt nach " + fmt ((float) hold, 2) + " ms" + at);
        r.check (std::abs (half - 100.0) < 0.2, "Release 200 ms: -40 dB nach " + fmt ((float) half, 2) + " ms (gleichmäßig in dB)" + at);
        r.check (std::abs (all - 200.0) < 0.2, "Release 200 ms: ganz zu nach " + fmt ((float) all, 2) + " ms" + at);
        r.check (peak (x, (int) (1.25 * rate), (int) (0.2 * rate)) == 0.0f, "danach exakt 0" + at);
    }

    // Expander ohne Hold, Upward-Zeiten
    {
        Settings s;
        s.style = Gate2Dsp::upward;
        s.thresholdDb = -30.0f;
        s.ratio = 2.0f;
        s.rangeDb = 12.0f;
        s.attackMs = 20.0f;
        s.releaseMs = 100.0f;
        s.holdMs = 0.0f;
        auto d = make (sr);
        auto x = toneSections (1000.0, sr, { { 0.5, -40.0f }, { 1.0, 0.0f }, { 1.5, -40.0f } });   // 30 dB über -> +12 (Range)
        std::vector<float> g;
        run (*d, x, nullptr, s, 1, &g);
        const int top = firstWhere (g, (int) (0.5 * sr), [] (float v) { return v >= 12.0f - 1.0e-4f; });
        const double attack = (top - (int) (0.5 * sr)) * 1000.0 / sr;
        // RMS-Detektor: der Pegel steigt über das 10-ms-Fenster an, darum etwas Spiel
        r.check (attack > 20.0 && attack < 21.0, "Upward Attack 20 ms: +12 dB nach " + fmt ((float) attack, 2) + " ms");
        const int down = firstWhere (g, (int) (1.0 * sr), [] (float v) { return v < 12.0f - 1.0e-4f; });
        const int zero = firstWhere (g, (int) (1.0 * sr), [] (float v) { return v <= 0.0f; });
        const double rel = (zero - down) * 1000.0 / sr;
        r.check (std::abs (rel - 100.0) < 0.3, "Upward Release 100 ms: zurück nach " + fmt ((float) rel, 2) + " ms");
    }

    //==========================================================================
    // 5) Lookahead: Latenz gemeldet, Gate ist offen, wenn der Einsatz ankommt
    {
        Settings s;
        s.lookaheadMs = 5.0f;
        s.attackMs = 5.0f;
        s.rangeDb = 80.0f;
        auto d = make (sr);
        auto x = toneSections (1000.0, sr, { { 0.5, -200.0f }, { 1.0, -20.0f } });
        const auto in = x;
        run (*d, x, nullptr, s);
        const int lat = d->getLatencySamples();
        r.check (lat == 240, "Lookahead 5 ms: Latenz " + juce::String (lat) + " Samples gemeldet (soll 240)");

        const int onset = (int) (0.5 * sr);
        float before = 0.0f, diff = 0.0f;
        for (int i = 0; i < onset + lat; ++i)
            before = juce::jmax (before, std::abs (x.getSample (0, i)));
        for (int i = onset + lat + 2; i < onset + lat + 4800; ++i)
            diff = juce::jmax (diff, std::abs (x.getSample (0, i) - in.getSample (0, i - lat)));
        r.check (before < 1.0e-6f && diff == 0.0f, "Lookahead = Attack: Einsatz kommt voll offen und bitgenau heraus");

        Settings s0;
        auto d0 = make (sr);
        auto y = silence (0.2, sr);
        run (*d0, y, nullptr, s0);
        r.check (d0->getLatencySamples() == 0, "Lookahead 0 (Standard): keine Latenz");

        Settings sm;
        sm.lookaheadMs = 10.0f;
        sm.mix = 0.0f;
        auto d1 = make (sr);
        auto imp = impulse (4800, 1000);
        run (*d1, imp, nullptr, sm);
        r.check (indexOfPeak (imp) == 1000 + 480 && d1->getLatencySamples() == 480, "Lookahead 10 ms: Trockensignal um 480 Samples verzögert (passt zur Latenz)");
    }

    //==========================================================================
    // 6) Sidechain-Filter und Abhören
    {
        Settings s;
        s.thresholdDb = -40.0f;
        s.ratio = 100.0f;
        auto open = [&] (Settings st, double hz)
        {
            auto d = make (sr);
            auto x = sine (hz, 1.0, sr, dbToGain (-20.0f));
            run (*d, x, nullptr, st);
            return peak (x, 24000, 24000) > 0.0f;
        };
        r.check (open (s, 100.0), "100 Hz -20 dB ohne Filter: Gate offen");
        auto hp = s;
        hp.scHighPassHz = 1000.0f;
        r.check (! open (hp, 100.0), "Hochpass 1 kHz: 100 Hz öffnet nicht mehr (-40 dB im Detektor)");
        r.check (open (hp, 5000.0), "Hochpass 1 kHz: 5 kHz öffnet");
        auto lp = s;
        lp.scLowPassHz = 500.0f;
        r.check (! open (lp, 5000.0), "Tiefpass 500 Hz: 5 kHz öffnet nicht mehr");
        r.check (open (lp, 100.0), "Tiefpass 500 Hz: 100 Hz öffnet");

        // Abhören: Ausgang = gefilterte Sidechain
        auto a = s;
        a.audition = true;
        a.scHighPassHz = 1000.0f;
        auto d = make (sr);
        auto x = sine (100.0, 1.0, sr, 0.25f);
        x.addFrom (0, 0, sine (5000.0, 1.0, sr, 0.25f), 0, 0, x.getNumSamples());
        x.addFrom (1, 0, sine (5000.0, 1.0, sr, 0.25f), 1, 0, x.getNumSamples());
        run (*d, x, nullptr, a);
        const float m100 = toDb (magnitudeAt (x, 100.0, sr, 0, 24000, 24000) / 0.25f);
        const float m5k = toDb (magnitudeAt (x, 5000.0, sr, 0, 24000, 24000) / 0.25f);
        r.check (near (m5k, 0.0f, 0.2f) && near (m100, -40.0f, 0.5f),
                 "Abhören, Hochpass 1 kHz: 5 kHz " + fmt (m5k) + " dB, 100 Hz " + fmt (m100) + " dB (soll 0 / -40)");
    }

    //==========================================================================
    // 7) Mix und Output
    {
        Settings s;
        s.mix = 0.0f;
        auto d = make (sr);
        auto x = sine (1000.0, 1.0, sr, dbToGain (-60.0f));
        const auto in = x;
        run (*d, x, nullptr, s);
        float diff = 0.0f;
        for (int i = 0; i < 48000; ++i)
            diff = juce::jmax (diff, std::abs (x.getSample (1, i) - in.getSample (1, i)));
        r.check (diff == 0.0f, "Mix 0 %: Ausgang = Eingang (bitgenau), obwohl zu");

        s.mix = 0.5f;
        auto d2 = make (sr);
        auto y = sine (1000.0, 1.0, sr, dbToGain (-60.0f));
        const auto in2 = y;
        run (*d2, y, nullptr, s);
        const float c = changeDb (in2, y, sr, 0.5, 1.0);
        r.check (near (c, -6.02f, 0.02f), "Mix 50 %, ganz zu: " + fmt (c) + " dB (soll -6,02)");

        Settings o;
        o.outputDb = 6.0f;
        o.thresholdDb = -80.0f;
        auto d3 = make (sr);
        auto z = sine (1000.0, 1.0, sr, dbToGain (-20.0f));
        const auto in3 = z;
        run (*d3, z, nullptr, o);
        r.check (near (changeDb (in3, z, sr, 0.5, 1.0), 6.0f, 0.01f), "Output +6 dB");
    }

    //==========================================================================
    // 7b) Von Hand öffnen
    {
        Settings s;
        s.thresholdDb = -40.0f;
        s.manual = true;
        auto d = make (sr);
        auto x = sine (1000.0, 1.0, sr, dbToGain (-60.0f));   // weit unter dem Threshold
        const auto in = x;
        run (*d, x, nullptr, s, 64, nullptr, [] (Settings& st, int start) { st.manual = start < 24000; });
        float diff = 0.0f;
        for (int i = 4800; i < 24000; ++i)
            diff = juce::jmax (diff, std::abs (x.getSample (0, i) - in.getSample (0, i)));
        r.check (diff == 0.0f, "Manuell offen: Signal unter dem Threshold kommt bitgenau durch");
        // losgelassen bei 0,5 s: Hold 30 ms + Release 150 ms, danach zu
        r.check (peak (x, (int) (0.5 * sr), (int) (0.025 * sr)) > 0.0f && peak (x, (int) (0.70 * sr)) == 0.0f,
                 "Manuell losgelassen: Hold, Release, dann zu");

        Settings dk;
        dk.style = Gate2Dsp::ducking;
        dk.thresholdDb = -30.0f;
        dk.rangeDb = 12.0f;
        dk.external = true;
        dk.manual = true;
        auto d2 = make (sr);
        auto m = sine (1000.0, 1.0, sr, dbToGain (-20.0f));
        const auto in2 = m;
        auto sc = sine (200.0, 1.0, sr, dbToGain (-10.0f));
        run (*d2, m, &sc, dk);
        r.check (near (changeDb (in2, m, sr, 0.5, 1.0), 0.0f, 0.01f), "Manuell beim Ducking: Sidechain laut, trotzdem kein Absenken");
    }

    //==========================================================================
    // 7c) Hysterese
    {
        Settings s;
        s.thresholdDb = -40.0f;
        s.ratio = 100.0f;
        s.hysteresisDb = 6.0f;
        const auto ends = [&] (std::initializer_list<std::pair<double, float>> sections)
        {
            auto d = make (sr);
            auto x = toneSections (1000.0, sr, sections);
            run (*d, x, nullptr, s);
            return d->isEngaged();
        };
        r.check (ends ({ { 0.5, -30.0f }, { 1.5, -43.0f } }), "Hysterese 6 dB: offen geblieben bei -43 dB (zu erst unter -46)");
        r.check (! ends ({ { 0.5, -30.0f }, { 1.5, -47.0f } }), "Hysterese 6 dB: bei -47 dB geschlossen");
        r.check (! ends ({ { 1.0, -43.0f } }), "Hysterese 6 dB: zu geblieben bei -43 dB (auf erst ab -40)");
    }

    //==========================================================================
    // 7d) Auto: Release folgt dem Abklingen, Hysterese folgt der Unruhe
    {
        // Ton-Stöße, die gleichmäßig in dB abklingen (R dB/s), alle 1,5 s; Release-Regler 400 ms (80 dB -> 200 dB/s)
        const auto releaseFor = [&] (double rate, bool autoTime, float& msOut)
        {
            Settings s;
            s.thresholdDb = -40.0f;
            s.ratio = 100.0f;
            s.holdMs = 30.0f;
            s.releaseMs = 400.0f;
            s.autoTime = autoTime;
            auto x = sine (1000.0, 6.0, sr, 1.0f);
            for (int i = 0; i < x.getNumSamples(); ++i)
            {
                const double tb = std::fmod (i / sr, 1.5);
                const double db = -10.0 - rate * tb;
                const float gn = db < -90.0 ? 0.0f : dbToGain ((float) db);
                for (int ch = 0; ch < 2; ++ch)
                    x.setSample (ch, i, x.getSample (ch, i) * gn);
            }
            auto d = make (sr);
            std::vector<float> g;
            run (*d, x, nullptr, s, 1, &g);
            const int burst = (int) (4.5 * sr);
            const int start = firstWhere (g, burst + 2400, [] (float v) { return v < 0.0f; });
            const int closed = firstWhere (g, burst + 2400, [] (float v) { return v <= -80.0f; });
            msOut = (float) ((closed - start) * 1000.0 / sr);
        };
        float slowOff, slowAuto, fastAuto;
        releaseFor (100.0, false, slowOff);
        releaseFor (100.0, true, slowAuto);
        releaseFor (400.0, true, fastAuto);
        r.check (near (slowOff, 400.0f, 1.0f), "Auto aus: Release 400 ms wie eingestellt (" + fmt (slowOff, 1) + " ms)");
        r.check (near (slowAuto, 800.0f, 80.0f), "Auto: langsam abklingend (100 dB/s) -> Release " + fmt (slowAuto, 0) + " ms (soll ~800)");
        r.check (near (fastAuto, 200.0f, 20.0f), "Auto: schnell abklingend (400 dB/s) -> Release " + fmt (fastAuto, 0) + " ms (soll ~200)");

        // unruhiger Pegel um den Threshold: ohne Auto flattert das Gate, mit Auto wächst die Hysterese
        const auto events = [&] (bool autoTime, float& hyst)
        {
            Settings s;
            s.thresholdDb = -40.0f;
            s.ratio = 100.0f;
            s.attackMs = 1.0f;
            s.holdMs = 0.0f;
            s.releaseMs = 20.0f;
            s.autoTime = autoTime;
            auto x = sine (1000.0, 4.0, sr, 1.0f);
            juce::Random rng (3);
            float from = -40.0f, to = -40.0f;
            const int seg = (int) (0.015 * sr);
            for (int i = 0; i < x.getNumSamples(); ++i)
            {
                if (i % seg == 0) { from = to; to = -40.0f + 4.0f * (rng.nextFloat() * 2.0f - 1.0f); }
                const float k = juce::jmin (1.0f, (float) (i % seg) / (0.002f * (float) sr));
                const float gn = dbToGain (from + k * (to - from));
                for (int ch = 0; ch < 2; ++ch)
                    x.setSample (ch, i, x.getSample (ch, i) * gn);
            }
            auto d = make (sr);
            d->meter.opened = 0;
            run (*d, x, nullptr, s);
            hyst = d->getHysteresisDb();
            return d->meter.opened.load();
        };
        float hOff, hAuto;
        const int eOff = events (false, hOff), eAuto = events (true, hAuto);
        r.check (hAuto > 2.0f && eAuto * 2 < eOff, "Auto-Hysterese bei unruhigem Pegel: " + fmt (hAuto, 1) + " dB, "
                                                     + juce::String (eAuto) + " statt " + juce::String (eOff) + " Öffnungen");

        Settings st;
        st.thresholdDb = -40.0f;
        st.autoTime = true;
        auto d = make (sr);
        auto steady = sine (1000.0, 1.0, sr, dbToGain (-30.0f));
        run (*d, steady, nullptr, st);
        r.check (d->getHysteresisDb() < 0.3f, "Auto-Hysterese bei ruhigem Ton: " + fmt (d->getHysteresisDb(), 2) + " dB");
    }

    //==========================================================================
    // 7e) Raw: vom Gate-Ausgang hinüber zum Weggeschnittenen
    {
        const auto measure = [&] (float level, float rawAmount, float range)
        {
            Settings s;
            s.thresholdDb = -40.0f;
            s.ratio = 100.0f;
            s.rangeDb = range;
            s.raw = rawAmount;
            auto d = make (sr);
            auto x = sine (1000.0, 1.0, sr, dbToGain (level));
            const auto in = x;
            run (*d, x, nullptr, s);
            return std::make_pair (changeDb (in, x, sr, 0.5, 1.0), peak (x, 24000));
        };
        const auto closedFull = measure (-50.0f, 1.0f, 20.0f);   // Gate -20 dB -> weggeschnitten 1 - 0,1 = 0,9
        r.check (near (closedFull.first, -0.915f, 0.02f), "Raw 100 %, Gate 20 dB zu: nur das Weggeschnittene (" + fmt (closedFull.first) + " dB, soll -0,92)");
        r.check (measure (-30.0f, 1.0f, 20.0f).second == 0.0f, "Raw 100 %, Gate offen: nichts weggeschnitten -> exakt still");
        const auto half = measure (-50.0f, 0.5f, 20.0f);         // 0,5 * 0,1 + 0,5 * 0,9 = 0,5
        r.check (near (half.first, -6.02f, 0.02f), "Raw 50 %: Hälfte Gate, Hälfte Weggeschnittenes (" + fmt (half.first) + " dB)");
    }

    //==========================================================================
    // 8) Keine Knackser: Gate auf/zu, Parameter springen während ein Ton läuft
    {
        const float amp = 0.5f;
        const double hz = 220.0;
        Settings s;
        s.thresholdDb = -30.0f;
        s.attackMs = 1.0f;
        s.releaseMs = 50.0f;
        s.holdMs = 10.0f;
        // Ton in Stößen: 80 ms an (5 ms weiche Flanken), 120 ms fast still - der Eingang selbst hat keine Sprünge
        auto x = sine (hz, 3.0, sr, amp);
        for (int i = 0; i < x.getNumSamples(); ++i)
        {
            const double t = std::fmod (i / sr, 0.2);
            const double ramp = juce::jlimit (0.0, 1.0, juce::jmin (t, 0.08 - t) / 0.005);
            const float w = (float) (0.001 + 0.999 * (0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * ramp)));
            for (int ch = 0; ch < 2; ++ch)
                x.setSample (ch, i, x.getSample (ch, i) * w);
        }
        auto d = make (sr);
        run (*d, x, nullptr, s);
        const float k1 = clickRatio (x, amp, hz, sr);
        r.check (k1 < 1.5f, "Classic, Attack 1 ms: Auf/Zu ohne Knackser (Sprung " + fmt (k1) + "x Sinus bei " + fmt ((float) clickAt, 3) + " s)");

        // Sprünge in allen Parametern
        auto y = sine (hz, 6.0, sr, amp);
        auto sc = sine (330.0, 6.0, sr, 0.3f);
        auto d2 = make (sr);
        Settings p;
        p.attackMs = 10.0f;
        p.releaseMs = 80.0f;
        run (*d2, y, &sc, p, 64, nullptr, [&] (Settings& st, int start)
        {
            const int step = start / 4800;   // alle 100 ms etwas anderes
            st.style = step % Gate2Dsp::numStyles;
            st.thresholdDb = (step % 3 == 0) ? -10.0f : -50.0f;
            st.rangeDb = (step % 4 < 2) ? 80.0f : 20.0f;
            st.ratio = (step % 5 < 2) ? 100.0f : 2.0f;
            st.kneeDb = (step % 7 < 3) ? 0.0f : 24.0f;
            st.lookaheadMs = (step % 6 < 3) ? 0.0f : 10.0f;
            st.audition = step % 9 == 4;
            st.external = step % 8 >= 4;
            st.mix = (step % 11 < 6) ? 1.0f : 0.3f;
            st.outputDb = (step % 13 < 7) ? 0.0f : -12.0f;
            st.scHighPassHz = (step % 10 < 5) ? 10.0f : 2000.0f;
            st.scLowPassHz = (step % 12 < 6) ? 20000.0f : 200.0f;
            st.hysteresisDb = (step % 14 < 7) ? 0.0f : 12.0f;
            st.autoTime = step % 15 >= 8;
            st.raw = (step % 17 < 9) ? 0.0f : 0.7f;
            st.manual = step % 19 >= 12;
        });
        const float k2 = localClickRatio (y, hz, sr);
        r.check (k2 < 2.0f && allFinite (y), "Sprünge in Stil, Threshold, Range, Ratio, Knie, Lookahead, Abhören, Sidechain, Mix, Output, Filtern, "
                                             "Hysterese, Auto, Raw, Manuell: "
                                             "größter Sprung " + fmt (k2) + "x Sinus bei " + fmt ((float) clickAt, 3) + " s");
    }

    //==========================================================================
    // 9) Keine ungültigen Werte, Stille bleibt still, Mono
    {
        bool finite = true, silent = true;
        for (int style = 0; style < Gate2Dsp::numStyles; ++style)
        {
            Settings s;
            s.style = style;
            s.attackMs = 0.01f;
            s.releaseMs = 1.0f;
            s.holdMs = 0.0f;
            s.kneeDb = 30.0f;
            s.ratio = 100.0f;
            s.lookaheadMs = 10.0f;
            s.scHighPassHz = 20000.0f;
            s.scLowPassHz = 10.0f;
            s.thresholdDb = -6.0f;
            auto d = make (sr);
            auto x = noise (1.0, sr, 4.0f);
            run (*d, x, nullptr, s, 37);
            finite = finite && allFinite (x);
            s.scHighPassHz = 10.0f;
            s.scLowPassHz = 20000.0f;
            s.ratio = 1.0f;
            auto y = noise (0.5, sr, 1.0f);
            run (*d, y, &y, s, 512);
            finite = finite && allFinite (y);
            auto q = silence (1.0, sr);
            run (*d, q, nullptr, s);
            silent = silent && peak (q, 4800) == 0.0f;
        }
        r.check (finite, "lautes Rauschen, extreme Einstellungen, alle Stile: keine ungültigen Werte");
        r.check (silent, "Stille bleibt still (alle Stile)");

        Settings s;
        s.thresholdDb = -40.0f;
        auto d = make (sr);
        auto m = sine (1000.0, 1.0, sr, 0.5f, 1);
        const auto in = m;
        run (*d, m, nullptr, s);
        auto d2 = make (sr);
        auto q = sine (1000.0, 1.0, sr, dbToGain (-60.0f), 1);
        run (*d2, q, nullptr, s);
        r.check (allFinite (m) && m.getSample (0, 40000) == in.getSample (0, 40000) && peak (q, 24000) == 0.0f,
                 "Mono: öffnet und schließt");
    }

    return r.finish();
}
