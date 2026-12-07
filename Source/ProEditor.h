#pragma once

// FH Gate 2 im Look der FH Profi-Linie (kit/FhPro.h). Vorlage: profi-linie-handoff, Abschnitt "FH Gate 2",
// mockups/quelle/Gate2.dc.html (Maße in Design-Pixeln des Inhalts 960 x 520).
//
//   oben        Style (Pillen) links, Sidechain Internal/External rechts
//   oben links  Verlauf (0..676): Pegel grau, Ausgang Linie, Threshold mit Chip (senkrecht ziehen), Hysterese als blasse
//               Fläche darunter; Tür-Spur: Kästchen je Öffnung
//   oben rechts Kennlinie (690, 40, 254 x 188) mit Sprung an der Schwelle, Ratio und Knee
//   Mitte       Sidechain-Filter (238..304): HP- und LP-Chip waagerecht ziehen ("HP off" / "LP off")
//   unten       Konsole (214 hoch): Threshold als Ring, Ratio/Range/Attack/Release/Mix/Output, Knee/Hysteresis/Hold/
//               Lookahead/Raw als Bogenschieber, AUTO, OPEN, LISTEN

#include "FhPro.h"
#include "Gate2Dsp.h"
#include <functional>
#include <vector>

namespace gate2
{
    namespace pro = pb::pro;

    struct Frame
    {
        float inDb = -100.0f, outDb = -100.0f, scDb = -100.0f;
        float minGainDb = 0.0f, maxGainDb = 0.0f;
        bool opened = false, closed = false, engaged = false;
    };

    inline float toDb (float g) { return g > 1.0e-6f ? 20.0f * std::log10 (g) : -120.0f; }

    inline Frame takeFrame (Gate2Dsp::Meter& m)
    {
        Frame f;
        f.inDb = toDb (m.input.exchange (0.0f));
        f.outDb = toDb (m.output.exchange (0.0f));
        f.scDb = toDb (m.sidechain.exchange (0.0f));
        f.minGainDb = m.minGainDb.exchange (0.0f);
        f.maxGainDb = m.maxGainDb.exchange (0.0f);
        f.opened = m.opened.exchange (0) > 0;
        f.closed = m.closed.exchange (0) > 0;
        f.engaged = m.engaged.load();
        return f;
    }

    //==============================================================================
    // Werttexte (Deutsch mit Komma, echtes Minus) - die Parametertexte des Hosts bleiben unverändert.
    namespace text
    {
        inline juce::String ratio (float v)      { return pro::fmt::number (v, v < 10.0f ? 1 : 0) + ":1"; }
        inline juce::String range (float v)      { return v >= Gate2Dsp::maxRangeDb - 0.05f ? pb::tr ("value.closed") : pro::fmt::dbUnsigned (v); }
        inline juce::String attack (float v)     { return v < 10.0f ? pro::fmt::number (v, 2) + " ms" : pro::fmt::ms (v); }
        inline juce::String lookahead (float v)  { return v < 0.005f ? pb::tr ("value.off") : pro::fmt::number (v, 2) + " ms"; }
        inline bool hpOff (float v)              { return v <= Gate2Dsp::minHighPassHz * 1.01f; }
        inline bool lpOff (float v)              { return v >= Gate2Dsp::maxLowPassHz * 0.99f; }
        inline juce::String hp (float v)         { return hpOff (v) ? pb::tr ("value.off") : pro::fmt::hz (v); }
        inline juce::String lp (float v)         { return lpOff (v) ? pb::tr ("value.off") : pro::fmt::hz (v); }
    }

    //==============================================================================
    /** Anzeige über die Inhaltsfläche bis zur Konsole: Verlauf mit Tür-Spur, Kennlinie, Sidechain-Filter. */
    class Display : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit Display (juce::AudioProcessorValueTreeState& p)
            : params (p), style (p, "style"), threshold (p, "threshold"), ratio (p, "ratio"), range (p, "range"), knee (p, "knee"),
              hysteresis (p, "hysteresis"), hp (p, "schp"), lp (p, "sclp"), scext (p, "scext"), manual (p, "manual")
        {
            frames.resize (numFrames);
        }

        void push (const Frame& f)
        {
            frames[(size_t) write] = f;
            write = (write + 1) % numFrames;
        }

        const Frame& at (int k) const     { return frames[(size_t) ((write + k) % numFrames)]; }
        bool openNow() const              { return manual.value01() > 0.5f || at (numFrames - 1).engaged; }

        float levelDb = -100.0f, gainDb = 0.0f;

        /** Segmentring des Hauptreglers: voll, solange offen; sonst wie nah der Pegel am Threshold ist. */
        float ringActivity() const
        {
            if (openNow())
                return 12.0f;
            return juce::jmax (0.0f, levelDb - threshold.plain() + 12.0f);
        }

        bool hitTest (int, int y) override   { return y < 306; }

        void paint (juce::Graphics& g) override
        {
            const auto& look = pro::lookOf (*this);
            const auto& T = look.tokens();
            const auto acc = look.acc();
            const auto lineC = look.dark ? pro::mix (juce::Colours::white, acc, 0.5f) : acc;
            const auto lf = pro::font (10.0f, pro::Weight::semiBold, 0.0f, true);

            //--- Verlauf -----------------------------------------------------------------
            for (float d : { 0.0f, -20.0f, -40.0f, -60.0f })
            {
                g.setColour (T.grid);
                g.fillRect (juce::Rectangle<float> (0.0f, LY (d) - 0.5f, W, 1.0f));
                pro::drawText (g, d == 0.0f ? juce::String ("0") : pro::fmt::realMinus (juce::String ((int) d)),
                               { W - 46.0f, LY (d) + 2.0f, 40.0f, pro::lineHeight (10.0f) }, lf, T.faint, juce::Justification::centredRight);
            }

            const float th = threshold.plain();
            g.setColour (acc.withAlpha (0.10f));
            g.fillRect (juce::Rectangle<float> (0.0f, LY (th), W, juce::jmax (0.0f, hysteresis.plain() / 80.0f * 146.0f)));

            const float dx = W / (float) (numFrames - 1);
            juce::Path in, out;
            in.startNewSubPath (0.0f, 186.0f);
            for (int k = 0; k < numFrames; ++k)
            {
                const auto& f = at (k);
                const float x = (float) k * dx;
                in.lineTo (x, LY (f.inDb));
                if (k == 0) out.startNewSubPath (x, LY (f.outDb)); else out.lineTo (x, LY (f.outDb));
            }
            in.lineTo (W, 186.0f);
            in.closeSubPath();
            g.setColour (look.dark ? juce::Colour (154, 163, 174).withAlpha (0.12f) : juce::Colour (90, 98, 110).withAlpha (0.10f));
            g.fillPath (in);
            g.setColour (look.dark ? juce::Colour (200, 206, 214).withAlpha (0.35f) : juce::Colour (60, 66, 74).withAlpha (0.3f));
            g.strokePath (in, juce::PathStrokeType (1.0f));
            g.setColour (lineC);
            g.strokePath (out, juce::PathStrokeType (1.6f));

            {
                juce::Path line, dashed;
                line.startNewSubPath (0.0f, LY (th));
                line.lineTo (W, LY (th));
                const float dash[] = { 7.0f, 6.0f };
                juce::PathStrokeType (thHot || drag == Drag::threshold ? 2.0f : 1.4f).createDashedStroke (dashed, line, dash, 2);
                g.setColour (acc);
                g.fillPath (dashed);
            }

            // Tür-Spur: schraffiert, Kästchen je Öffnung
            {
                const auto lane = juce::Rectangle<float> (0.0f, 206.0f, W, 22.0f);
                juce::Graphics::ScopedSaveState s (g);
                juce::Path clip;
                clip.addRoundedRectangle (lane, 4.0f);
                g.reduceClipRegion (clip);
                g.setColour (look.dark ? juce::Colours::white.withAlpha (0.07f) : juce::Colours::black.withAlpha (0.08f));
                const float step = 6.0f * std::sqrt (2.0f);
                for (float x = -22.0f; x < W + 22.0f; x += step)
                    g.drawLine (x, lane.getBottom(), x + 22.0f, lane.getY(), 1.5f);
            }
            g.setColour (acc.withAlpha (0.85f));
            for (int k = 0; k < numFrames;)
            {
                if (! at (k).engaged) { ++k; continue; }
                int e = k;
                while (e + 1 < numFrames && at (e + 1).engaged)
                    ++e;
                const float x0 = (float) k * dx, w = juce::jmax (2.0f, (float) (e + 1 - k) * dx);
                g.fillRoundedRectangle ({ x0, 206.0f, juce::jmin (w, W - x0), 22.0f }, 3.0f);
                k = e + 1;
            }
            const auto capF = pro::font (9.5f, pro::Weight::bold, 0.14f);
            const float capH = pro::lineHeight (9.5f);
            pro::drawText (g, pro::upper (pb::tr ("label.gate")), { 8.0f, 189.0f, 60.0f, capH }, capF, T.muted, juce::Justification::centredLeft);
            const bool open = openNow();
            const float gw = pro::textWidth (capF, pro::upper (pb::tr ("label.gate")));
            pro::drawText (g, pro::upper (pb::tr (open ? "label.open" : "label.closed")), { juce::jmax (50.0f, 8.0f + gw + 10.0f), 189.0f, 120.0f, capH },
                           capF, open ? look.accText() : T.faint, juce::Justification::centredLeft);

            //--- Kennlinie ---------------------------------------------------------------
            const auto box = juce::Rectangle<float> (690.0f, 40.0f, 254.0f, 188.0f);
            g.setColour (look.dark ? juce::Colour (12, 14, 16).withAlpha (0.6f) : juce::Colours::white.withAlpha (0.75f));
            g.fillRoundedRectangle (box, 10.0f);
            g.setColour (T.line2);
            g.drawRoundedRectangle (box.reduced (0.5f), 10.0f, 1.0f);
            for (float d : { -60.0f, -40.0f, -20.0f })
            {
                g.setColour (T.grid);
                g.fillRect (juce::Rectangle<float> (TX (d) - 0.5f, 52.0f, 1.0f, 164.0f));
                g.fillRect (juce::Rectangle<float> (704.0f, TY (d) - 0.5f, 228.0f, 1.0f));
            }
            const auto s = settings();
            const bool duck = s.style == Gate2Dsp::ducking;
            if (! duck)
            {
                juce::Path diag, dd;
                diag.startNewSubPath (704.0f, 216.0f);
                diag.lineTo (932.0f, 52.0f);
                const float dash[] = { 3.0f, 4.0f };
                juce::PathStrokeType (1.0f).createDashedStroke (dd, diag, dash, 2);
                g.setColour (T.grid2);
                g.fillPath (dd);
            }
            juce::Path curve;
            for (int i = 0; i <= 160; ++i)
            {
                const float x = -80.0f + (float) i * 0.5f;
                const float y = juce::jlimit (52.0f, 216.0f, TY (outFor (s, x)));
                if (i == 0) curve.startNewSubPath (TX (x), y); else curve.lineTo (TX (x), y);
            }
            g.setColour (acc.withAlpha (0.18f));
            g.strokePath (curve, juce::PathStrokeType (7.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (lineC);
            g.strokePath (curve, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (levelDb > -80.0f)
            {
                const float o = duck ? gainDb : levelDb + gainDb;
                g.setColour (T.text);
                g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ TX (levelDb), juce::jlimit (52.0f, 216.0f, TY (o)) }));
            }
            const auto bf = pro::font (10.5f, pro::Weight::bold, 0.0f, true);
            pro::drawText (g, pb::tr (duck ? "label.curve.duck" : "label.curve"), { 702.0f, 46.0f, 150.0f, pro::lineHeight (10.5f) }, bf, T.muted,
                           juce::Justification::centredLeft);
            pro::drawText (g, text::ratio (ratio.plain()) + " " + juce::String::charToString ((juce::juce_wchar) 0x00b7) + " " + pb::tr ("param.knee") + " "
                                  + pro::fmt::dbUnsigned (knee.plain()),
                           { 780.0f, 46.0f, 150.0f, pro::lineHeight (10.5f) }, bf, T.text, juce::Justification::centredRight);

            //--- Sidechain-Filter --------------------------------------------------------
            g.setColour (look.dark ? juce::Colours::white.withAlpha (0.025f) : juce::Colours::black.withAlpha (0.025f));
            g.fillRect (juce::Rectangle<float> (0.0f, 238.0f, 960.0f, 66.0f));
            pro::drawText (g, pro::upper (pb::tr (scext.value01() > 0.5f ? "label.scFilter.external" : "label.scFilter.internal")),
                           { 14.0f, 242.0f, 400.0f, capH }, pro::font (9.5f, pro::Weight::bold, 0.12f), T.muted, juce::Justification::centredLeft);
            const std::pair<float, const char*> freqs[] = { { 20.0f, "20" }, { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } };
            for (auto& [fr, l] : freqs)
            {
                g.setColour (T.grid);
                g.fillRect (juce::Rectangle<float> (BX (fr) - 0.5f, 256.0f, 1.0f, 44.0f));
                pro::drawText (g, l, { BX (fr) + 4.0f, 286.0f, 40.0f, pro::lineHeight (10.0f) }, lf, T.faint, juce::Justification::centredLeft);
            }
            juce::Path sl;
            for (int i = 0; i <= 160; ++i)
            {
                const float fr = 10.0f * std::pow (2000.0f, (float) i / 160.0f);
                const float y = juce::jmin (298.0f, 252.0f - scResp (fr) * 1.6f);
                if (i == 0) sl.startNewSubPath (BX (fr), y); else sl.lineTo (BX (fr), y);
            }
            auto fill = sl;
            fill.lineTo (BX (20000.0f), 300.0f);
            fill.lineTo (BX (10.0f), 300.0f);
            fill.closeSubPath();
            g.setColour (acc.withAlpha (0.14f));
            g.fillPath (fill);
            g.setColour (lineC);
            g.strokePath (sl, juce::PathStrokeType (1.8f));

            pro::drawChip (g, thChipPos(), thChipText(), look);
            for (auto* r : { &hp, &lp })
            {
                const auto b = scChip (*r);
                const bool hot = scHot == r || dragSc == r;
                juce::Path p;
                p.addRoundedRectangle (b.reduced (0.5f), 11.0f);
                if (hot)
                    juce::DropShadow (look.A (0.35f), 10, {}).drawForPath (g, p);
                g.setColour (look.dark ? juce::Colour (0xff16181b) : juce::Colours::white);
                g.fillPath (p);
                g.setColour (acc);
                g.strokePath (p, juce::PathStrokeType (hot ? 1.5f : 1.0f));
                g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ b.getX() + 12.5f, b.getCentreY() }));
                pro::drawText (g, scChipText (*r), b.withTrimmedLeft (22.0f).withTrimmedRight (9.0f), chipFont(), T.text,
                               juce::Justification::centredLeft);
            }
        }

        //--- Maus --------------------------------------------------------------------
        void mouseMove (const juce::MouseEvent& e) override
        {
            const bool th = onThreshold (e.position);
            auto* sc = scAt (e.position);
            if (th != thHot || sc != scHot)
            {
                thHot = th;
                scHot = sc;
                setMouseCursor (sc != nullptr ? juce::MouseCursor::LeftRightResizeCursor
                                              : th ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override   { thHot = false; scHot = nullptr; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            dragSc = scAt (e.position);
            drag = dragSc != nullptr ? Drag::sc : onThreshold (e.position) ? Drag::threshold : Drag::none;
            if (drag == Drag::threshold)
            {
                start = threshold.plain();
                threshold.begin();
            }
            else if (drag == Drag::sc)
            {
                start = BX (dragSc->plain());
                dragSc->begin();
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            const float fine = e.mods.isShiftDown() ? pro::interact::fineFactor : 1.0f;
            if (drag == Drag::threshold)
                threshold.setPlain (juce::jlimit (-80.0f, 0.0f, start - (float) e.getDistanceFromDragStartY() * 80.0f / 146.0f * fine));
            else if (drag == Drag::sc)
                dragSc->setPlain (BF (start + (float) e.getDistanceFromDragStartX() * fine));
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (drag == Drag::threshold)
                threshold.end();
            else if (drag == Drag::sc)
                dragSc->end();
            drag = Drag::none;
            dragSc = nullptr;
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (auto* r = scAt (e.position))
                r->reset();
            else if (onThreshold (e.position))
                threshold.reset();
        }

        juce::String getTooltip() override
        {
            const auto p = getMouseXYRelative().toFloat();
            if (p.y >= 238.0f)                                                  return pb::tr ("tip.scFilter");
            if (juce::Rectangle<float> (690.0f, 40.0f, 254.0f, 188.0f).contains (p)) return pb::tr ("tip.curve");
            if (p.x < W && p.y >= 40.0f)                                        return pb::tr ("tip.history");
            return {};
        }

    private:
        static constexpr int numFrames = 180;   // 6 s bei 30 Hz
        static constexpr float W = 676.0f;

        static float LY (float db)   { return juce::jlimit (40.0f, 186.0f, 40.0f + (-db / 80.0f) * 146.0f); }
        static float TX (float db)   { return 704.0f + (db + 80.0f) / 80.0f * 228.0f; }
        static float TY (float db)   { return 216.0f - (db + 80.0f) / 80.0f * 164.0f; }
        static float BX (float fr)   { return 14.0f + std::log (juce::jmax (1.0f, fr) / 10.0f) / std::log (2000.0f) * 932.0f; }
        static float BF (float x)    { return 10.0f * std::pow (2000.0f, (x - 14.0f) / 932.0f); }

        Gate2Dsp::Settings settings() const
        {
            Gate2Dsp::Settings s;
            s.style = juce::jlimit (0, (int) Gate2Dsp::numStyles - 1, juce::roundToInt (style.plain()));
            s.thresholdDb = threshold.plain();
            s.ratio = ratio.plain();
            s.rangeDb = range.plain();
            s.kneeDb = knee.plain();
            return s;
        }

        static float outFor (const Gate2Dsp::Settings& s, float in)
        {
            const float gdb = Gate2Dsp::staticGainDb (s, in);
            return s.style == Gate2Dsp::ducking ? gdb : in + gdb;
        }

        /** Betrag des Sidechain-Filters in dB (wie im Mockup: je 4. Ordnung, aus = flach). */
        float scResp (float fr) const
        {
            float g = 0.0f;
            const float h = hp.plain(), l = lp.plain();
            if (! text::hpOff (h)) g -= 10.0f * std::log10 (1.0f + std::pow (h / fr, 4.0f));
            if (! text::lpOff (l)) g -= 10.0f * std::log10 (1.0f + std::pow (fr / l, 4.0f));
            return g;
        }

        static juce::Font chipFont()        { return pro::font (11.0f, pro::Weight::bold, 0.0f, true); }
        juce::String thChipText() const     { return pb::tr ("param.threshold") + " " + threshold.text(); }
        juce::Point<float> thChipPos() const { return { 14.0f, juce::jmax (40.0f, LY (threshold.plain()) - 11.0f) }; }

        juce::String scChipText (const pro::ParamRef& r) const
        {
            return &r == &hp ? pb::tr ("label.hp") + " " + text::hp (hp.plain()) : pb::tr ("label.lp") + " " + text::lp (lp.plain());
        }

        juce::Rectangle<float> scChip (const pro::ParamRef& r) const
        {
            const float w = std::ceil (22.0f + pro::textWidth (chipFont(), scChipText (r)) + 9.0f + 2.0f);
            const float hz = &r == &hp ? juce::jmax (10.5f, hp.plain()) : juce::jmin (19900.0f, lp.plain());
            const float x = juce::jlimit (70.0f, 890.0f, BX (hz));
            return { x - w * 0.5f, 262.0f, w, 22.0f };
        }

        bool onThreshold (juce::Point<float> p) const
        {
            if (pro::chipBounds (thChipPos(), thChipText(), pro::ChipStyle::accent).expanded (2.0f).contains (p))
                return true;
            return p.x < W && p.y < 200.0f && std::abs (p.y - LY (threshold.plain())) < 6.0f;
        }

        pro::ParamRef* scAt (juce::Point<float> p)
        {
            for (auto* r : { &lp, &hp })
                if (scChip (*r).expanded (2.0f).contains (p))
                    return r;
            return nullptr;
        }

        enum class Drag { none, threshold, sc };
        juce::AudioProcessorValueTreeState& params;
        pro::ParamRef style, threshold, ratio, range, knee, hysteresis, hp, lp, scext, manual;
        std::vector<Frame> frames;
        int write = 0;
        Drag drag = Drag::none;
        pro::ParamRef* dragSc = nullptr;
        pro::ParamRef* scHot = nullptr;
        float start = 0.0f;
        bool thHot = false;
    };

    //==============================================================================
    /** Beschriftung links neben Pillen ("STYLE", "SIDECHAIN"). */
    class Caption : public juce::Component
    {
    public:
        explicit Caption (juce::String k) : key (std::move (k))   { setInterceptsMouseClicks (false, false); }

        static juce::Font captionFont()   { return pro::font (10.5f, pro::Weight::bold, 0.13f); }
        int preferredWidth() const        { return (int) std::ceil (pro::textWidth (captionFont(), pro::upper (pb::tr (key))) + 1.0f); }

        void paint (juce::Graphics& g) override
        {
            pro::drawText (g, pro::upper (pb::tr (key)), getLocalBounds().toFloat(), captionFont(), pro::lookOf (*this).tokens().muted,
                           juce::Justification::centredLeft);
        }

    private:
        juce::String key;
    };

    //==============================================================================
    class Editor : public pro::Editor
    {
    public:
        Editor (pb::Processor& p, Gate2Dsp::Meter& m, const std::vector<Frame>& demo, float demoLevel, float demoGain)
            : pro::Editor (p, pro::accentFor ("Gate 2")), meter (m), live (demo.empty()),
              display (p.params),
              styleCap ("param.style"), scCap ("label.sidechain"),
              style (p.params, "style", 22, 9, 11.0f), sc (p.params, "scext", 22, 9, 11.0f),
              threshold (p.params, "threshold"),
              ratio (p.params, "ratio", 62), range (p.params, "range", 62), attack (p.params, "attack", 62),
              release (p.params, "release", 62), mix (p.params, "mix", 62), output (p.params, "output", 52),
              knee (p.params, "knee", 80), hysteresis (p.params, "hysteresis", 80), hold (p.params, "hold", 80),
              lookahead (p.params, "lookahead", 80), raw (p.params, "raw", 80),
              open (p.params, "manual", "label.open"), autoTime (p.params, "autotime", "label.auto"),
              listen (p.params, "audition", "label.audition")
        {
            for (auto& f : demo)
                display.push (f);
            display.levelDb = demoLevel;
            display.gainDb = demoGain;

            auto& c = content();
            c.addAndMakeVisible (display);
            c.addAndMakeVisible (shade);
            for (juce::Component* comp : std::initializer_list<juce::Component*> {
                     &styleCap, &scCap, &style, &sc, &threshold, &ratio, &range, &attack, &release, &mix, &output,
                     &knee, &hysteresis, &hold, &lookahead, &raw, &open, &autoTime, &listen })
                c.addAndMakeVisible (comp);

            sc.setItemKeys ({ "choice.sc.internal", "choice.sc.external" });
            ratio.setFormatter (text::ratio);
            range.setFormatter (text::range);
            knee.setFormatter ([] (float v) { return pro::fmt::dbUnsigned (v); });
            hysteresis.setFormatter ([] (float v) { return pro::fmt::dbUnsigned (v); });
            attack.setFormatter (text::attack);
            hold.setFormatter ([] (float v) { return pro::fmt::ms (v); });
            release.setFormatter ([] (float v) { return pro::fmt::ms (v); });
            lookahead.setFormatter (text::lookahead);

            sc.setTooltipKey ("tip.sc");
            open.setTooltipKey ("tip.open");
            autoTime.setTooltipKey ("tip.auto");
            listen.setTooltipKey ("tip.audition");

            setHintKey ("hint.drag");
            layoutContent();
            tick();
        }

    protected:
        void layoutContent() override
        {
            // Konsole: 214 hoch am unteren Rand (Oberkante 306), Maße aus Gate2.dc.html
            constexpr int top = contentH - 214;
            display.setBounds (0, 0, designW, contentH);
            shade.setBounds (0, top, designW, 214);

            // Kopfzeile der Anzeige: STYLE + Pillen links, SIDECHAIN + Pillen rechts (oben 8)
            const int sw = styleCap.preferredWidth();
            styleCap.setBounds (14, 8, sw, 22);
            style.setBounds (14 + sw + 8, 8, style.preferredSize().x, 22);
            const int pw = sc.preferredSize().x, cw = scCap.preferredWidth();
            sc.setBounds (designW - 14 - pw, 8, pw, 22);
            scCap.setBounds (sc.getX() - 8 - cw, 8, cw, 22);

            threshold.setTopCentre (92, top + 6);
            ratio.setTopCentre (212, top + 24);
            range.setTopCentre (316, top + 24);
            attack.setTopCentre (470, top + 24);
            release.setTopCentre (584, top + 24);
            mix.setTopCentre (730, top + 24);
            output.setTopCentre (840, top + 30);
            const int arcX[] = { 212, 316, 470, 584, 730 };
            int i = 0;
            for (auto* a : { &knee, &hysteresis, &hold, &lookahead, &raw })
                a->setTopCentre (arcX[i++], top + 138);
            // Schilder: Mitte wie im Mockup (OPEN 24 hoch, AUTO und LISTEN dort 20 hoch)
            open.setTopCentre (866, top + 138);
            autoTime.setTopCentre (584, top + 2);
            listen.setTopCentre (866, top + 172);
        }

        void tick() override
        {
            if (live)
            {
                display.push (takeFrame (meter));
                display.levelDb = meter.levelDb.load();
                display.gainDb = meter.gainDb.load();
            }
            threshold.setActivityDb (display.ringActivity());
            display.repaint (0, 0, designW, 306);
        }

    private:
        Gate2Dsp::Meter& meter;
        bool live;
        Display display;
        pro::ConsoleShade shade;
        Caption styleCap, scCap;
        pro::Pills style, sc;
        pro::RingKnob threshold;
        pro::Knob ratio, range, attack, release, mix, output;
        pro::ArcSlider knee, hysteresis, hold, lookahead, raw;
        pro::GlowTag open, autoTime, listen;
    };
}
