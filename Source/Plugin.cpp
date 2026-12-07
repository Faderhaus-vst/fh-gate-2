#include "PbPlugin.h"
#include "Gate2Dsp.h"
#include "ProEditor.h"

using namespace juce;

namespace
{
    /** Fließkomma-Parameter mit eigener Anzeige. */
    std::unique_ptr<AudioParameterFloat> customParam (const String& id, const String& name, float min, float max, float def,
                                                      float centre, std::function<String (float)> text)
    {
        NormalisableRange<float> range (min, max);
        if (centre > min && centre < max)
            range.setSkewForCentre (centre);
        return std::make_unique<pb::Translated<AudioParameterFloat>> (ParameterID { id, 1 }, name, range, def,
                                                      AudioParameterFloatAttributes()
                                                          .withStringFromValueFunction ([text] (float v, int) { return text (v); })
                                                          .withValueFromStringFunction ([] (const String& s) { return s.getFloatValue(); }));
    }

    String msText (float v)
    {
        if (v >= 1000.0f) return String (v / 1000.0f, 2) + " s";
        if (v < 1.0f)     return String (v, 2) + " ms";
        return String (v, v < 10.0f ? 1 : 0) + " ms";
    }

    String hzText (float v)
    {
        return v >= 1000.0f ? String (v / 1000.0f, v >= 10000.0f ? 1 : 2) + " kHz" : String (roundToInt (v)) + " Hz";
    }

    /** Editor-Bild ohne Host (PB_DEMO=1): echter DSP-Lauf über Schläge mit leisem Rauschen dazwischen. */
    bool demoRequested() { return SystemStats::getEnvironmentVariable ("PB_DEMO", {}).isNotEmpty(); }

    std::vector<gate2::Frame> demoFrames (const Gate2Dsp::Settings& s, float& levelDb, float& gainDb)
    {
        constexpr double sr = 48000.0;
        const int total = (int) (sr * 6.0), hop = (int) (sr / 30.0);
        AudioBuffer<float> signal (2, total);
        Random rng (7);
        for (int i = 0; i < total; ++i)
        {
            const double t = i / sr;
            const double beat = std::fmod (t, 0.5), off = std::fmod (t + 0.25, 0.5);
            double x = 0.0025 * (rng.nextFloat() * 2.0f - 1.0f);   // Rauschen um -52 dB
            x += 0.8 * std::exp (-beat / 0.09) * std::sin (MathConstants<double>::twoPi * (50.0 + 60.0 * std::exp (-beat / 0.02)) * beat);
            if (std::fmod (t, 1.0) > 0.5)
                x += 0.4 * std::exp (-off / 0.05) * (rng.nextFloat() * 2.0f - 1.0f);
            signal.setSample (0, i, (float) x);
            signal.setSample (1, i, (float) x);
        }

        Gate2Dsp dsp;
        dsp.prepare (sr, hop, 2);
        std::vector<gate2::Frame> frames;
        AudioBuffer<float> block (2, hop);
        for (int start = 0; start + hop <= total; start += hop)
        {
            for (int ch = 0; ch < 2; ++ch)
                block.copyFrom (ch, 0, signal, ch, start, hop);
            dsp.process (block, nullptr, s);
            frames.push_back (gate2::takeFrame (dsp.meter));
            // ein Bild vor dem Ende anhalten, damit der Punkt auf der Kennlinie etwas zeigt
            if (start + hop * 2 > (int) (5.62 * sr) && start <= (int) (5.62 * sr))
            {
                levelDb = dsp.meter.levelDb.load();
                gainDb = dsp.meter.gainDb.load();
            }
        }
        return frames;
    }
}

/** FH Gate 2: großes Gate mit fünf Stilen, Sidechain-Filter, externem Sidechain und Lookahead. */
class Gate2Processor : public pb::Processor
{
public:
    Gate2Processor() : pb::Processor (createLayout())
    {
        // zweiter Eingang als Sidechain (das Kit legt nur Haupt-Ein/Ausgang an)
        addingSidechain = true;
        addBus (true);
        addingSidechain = false;
    }

    static pb::Layout createLayout()
    {
        pb::Layout layout;
        layout.add (pb::choiceParam ("style", "param.style", { "Classic", "Clean", "Expander", "Ducking", "Upward" }, 0));
        layout.add (pb::dbParam ("threshold", "param.threshold", -80.0f, 0.0f, -40.0f));
        layout.add (customParam ("ratio", "param.ratio", 1.0f, 100.0f, 20.0f, 6.0f,
                                 [] (float v) { return String (v, v < 10.0f ? 1 : 0) + ":1"; }));
        layout.add (customParam ("range", "param.range", 0.0f, 80.0f, 80.0f, 0.0f,
                                 [] (float v) { return v >= Gate2Dsp::maxRangeDb - 0.05f ? pb::tr ("value.closed") : String (v, 1) + " dB"; }));
        layout.add (customParam ("knee", "param.knee", 0.0f, 30.0f, 0.0f, 0.0f, [] (float v) { return String (v, 1) + " dB"; }));
        layout.add (customParam ("attack", "param.attack", 0.01f, 250.0f, 1.0f, 3.0f, msText));
        layout.add (customParam ("hold", "param.hold", 0.0f, 500.0f, 30.0f, 40.0f, msText));
        layout.add (customParam ("release", "param.release", 1.0f, 5000.0f, 150.0f, 150.0f, msText));
        layout.add (customParam ("lookahead", "param.lookahead", 0.0f, Gate2Dsp::maxLookaheadMs, 0.0f, 0.0f,
                                 [] (float v) { return v < 0.005f ? pb::tr ("value.off") : String (v, 2) + " ms"; }));
        layout.add (customParam ("schp", "param.schp", Gate2Dsp::minHighPassHz, Gate2Dsp::maxLowPassHz, Gate2Dsp::minHighPassHz,
                                 450.0f, [] (float v) { return v <= Gate2Dsp::minHighPassHz * 1.01f ? pb::tr ("value.off") : hzText (v); }));
        layout.add (customParam ("sclp", "param.sclp", Gate2Dsp::minHighPassHz, Gate2Dsp::maxLowPassHz, Gate2Dsp::maxLowPassHz,
                                 450.0f, [] (float v) { return v >= Gate2Dsp::maxLowPassHz * 0.99f ? pb::tr ("value.off") : hzText (v); }));
        layout.add (pb::boolParam ("audition", "param.audition", false));
        layout.add (pb::boolParam ("scext", "param.scext", false));
        layout.add (pb::percentParam ("mix", "param.mix", 1.0f));
        layout.add (pb::dbParam ("output", "param.output", -24.0f, 24.0f, 0.0f));
        // ab 0.2: hinten angehängt, damit gespeicherte Projekte und Presets passen
        layout.add (customParam ("hysteresis", "param.hysteresis", 0.0f, Gate2Dsp::maxHysteresisDb, 0.0f, 0.0f,
                                 [] (float v) { return String (v, 1) + " dB"; }));
        layout.add (pb::boolParam ("autotime", "param.autotime", false));
        layout.add (pb::percentParam ("raw", "param.raw", 0.0f));
        layout.add (pb::boolParam ("manual", "param.manual", false));
        return layout;
    }

    StringArray getEditorParameters() const override { return {}; }   // eigener Editor (createEditor)

    // Werks-Presets: je Kategorie von zurückhaltend bis extrem. Nur Abweichungen vom Standard
    // (Classic, Threshold -40, Ratio 20, Range 80 = ganz zu, Attack 1, Hold 30, Release 150, Sidechain-Filter aus).
    // Stil: 0 Classic, 1 Clean, 2 Expander, 3 Ducking, 4 Upward.
    std::vector<pb::Preset> getFactoryPresets() const override
    {
        return {
            { "Drums", "Toms freistellen",       { { "threshold", -30 }, { "range", 30 }, { "hold", 80 }, { "release", 250 }, { "lookahead", 2 },
                                                   { "schp", 60 }, { "sclp", 5000 } } },
            { "Drums", "Kick sauber",            { { "threshold", -28 }, { "range", 40 }, { "attack", 0.5f }, { "hold", 40 }, { "release", 80 },
                                                   { "lookahead", 1 }, { "sclp", 150 } } },
            { "Drums", "Snare trocken",          { { "threshold", -24 }, { "range", 24 }, { "attack", 0.3f }, { "release", 90 }, { "lookahead", 1 },
                                                   { "schp", 150 }, { "sclp", 8000 } } },
            { "Drums", "Snare abgehackt",        { { "threshold", -18 }, { "attack", 0.1f }, { "hold", 10 }, { "release", 20 }, { "lookahead", 2 } } },

            { "Gesang", "Atmer leiser",          { { "style", 2 }, { "threshold", -45 }, { "ratio", 2 }, { "range", 10 }, { "knee", 6 }, { "attack", 5 },
                                                   { "release", 250 } } },
            { "Gesang", "Pausen ruhig",          { { "style", 1 }, { "threshold", -48 }, { "ratio", 4 }, { "range", 18 }, { "knee", 6 }, { "attack", 2 },
                                                   { "hold", 80 }, { "release", 300 }, { "schp", 100 } } },

            { "Gitarre", "Amp-Rauschen weg",     { { "threshold", -50 }, { "range", 30 }, { "hold", 60 }, { "release", 200 }, { "schp", 80 } } },
            { "Gitarre", "Riff stramm",          { { "threshold", -38 }, { "range", 60 }, { "attack", 0.2f }, { "hold", 15 }, { "release", 40 }, { "lookahead", 2 } } },

            { "Bus", "Raum sanft kürzen", { { "style", 2 }, { "threshold", -35 }, { "ratio", 1.8f }, { "range", 12 }, { "knee", 10 }, { "attack", 10 },
                                                   { "release", 600 } } },
            { "Bus", "Mehr Dynamik",             { { "style", 4 }, { "threshold", -24 }, { "ratio", 1.5f }, { "range", 6 }, { "knee", 12 }, { "attack", 5 } } },

            { "Kreativ", "Ducking extern", { { "style", 3 }, { "threshold", -30 }, { "ratio", 4 }, { "range", 10 }, { "attack", 10 }, { "hold", 50 },
                                                   { "release", 300 }, { "scext", 1 } } },
            { "Kreativ", "Hall abschneiden", { { "threshold", -26 }, { "attack", 0.05f }, { "hold", 0 }, { "release", 15 } } },
        };
    }
    // Akzent der Profi-Linie (palette.json): FH Gate 2
    Colour getPluginColour() const override { return pb::pro::accentFor ("Gate 2").dark; }

    // Editor der FH Profi-Linie (Source/ProEditor.h). Editor-Bild ohne Host (PB_DEMO): echter DSP-Lauf als Verlauf.
    AudioProcessorEditor* createEditor() override
    {
        std::vector<gate2::Frame> frames;
        float level = -100.0f, gain = 0.0f;
        if (demoRequested())
        {
            // PB_DEMO_STYLE=0..4: anderer Stil fürs Editor-Bild (nur zum Prüfen der Anzeige)
            const auto demoStyle = SystemStats::getEnvironmentVariable ("PB_DEMO_STYLE", {});
            if (demoStyle.isNotEmpty())
                if (auto* p = params.getParameter ("style"))
                    p->setValueNotifyingHost (p->convertTo0to1 ((float) demoStyle.getIntValue()));
            frames = demoFrames (settings(), level, gain);
        }
        return new gate2::Editor (*this, dsp.meter, frames, level, gain);
    }

    //--- Sidechain-Bus ---------------------------------------------------------------
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override
    {
        const auto& out = layouts.getMainOutputChannelSet();
        if (! (out == AudioChannelSet::mono() || out == AudioChannelSet::stereo()) || layouts.getMainInputChannelSet() != out)
            return false;
        if (layouts.inputBuses.size() > 1)
        {
            const auto& sc = layouts.inputBuses.getReference (1);
            if (! (sc.isDisabled() || sc == AudioChannelSet::mono() || sc == AudioChannelSet::stereo()))
                return false;
        }
        return true;
    }

    bool canAddBus (bool isInput) const override    { return isInput && addingSidechain; }
    bool canRemoveBus (bool) const override         { return false; }

    bool canApplyBusCountChange (bool isInput, bool isAdding, BusProperties& props) override
    {
        if (! (isInput && isAdding && addingSidechain))
            return false;
        props.busName = "Sidechain";
        props.defaultLayout = AudioChannelSet::stereo();
        props.isActivatedByDefault = true;
        return true;
    }

    void processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi) override
    {
        // Sidechain-Kanäle merken und dem Kit nur den Hauptbus geben (es löscht sonst alles über Kanal 2)
        const int n = buffer.getNumSamples();
        sidechain = nullptr;
        if (getBusCount (true) > 1)
            if (auto* bus = getBus (true, 1); bus != nullptr && bus->isEnabled() && bus->getNumberOfChannels() > 0)
            {
                const int first = bus->getChannelIndexInProcessBlockBuffer (0);
                const int count = jmin (2, bus->getNumberOfChannels(), buffer.getNumChannels() - first);
                if (count > 0)
                {
                    sidechainView.setDataToReferTo (buffer.getArrayOfWritePointers() + first, count, n);
                    sidechain = &sidechainView;
                }
            }

        const int mainChannels = jmax (getMainBusNumInputChannels(), getMainBusNumOutputChannels());
        AudioBuffer<float> main (buffer.getArrayOfWritePointers(), jmin (mainChannels, buffer.getNumChannels()), n);
        pb::Processor::processBlock (main, midi);
        sidechain = nullptr;
    }
    using pb::Processor::processBlock;

    //--- DSP --------------------------------------------------------------------------
    void prepareDsp (double newSampleRate, int maxBlockSize, int numChannels) override
    {
        dsp.prepare (newSampleRate, maxBlockSize, numChannels);
        setDspLatency (Gate2Dsp::lookaheadSamples (param ("lookahead"), newSampleRate));
    }

    void resetDsp() override { dsp.reset(); }

    void processDsp (AudioBuffer<float>& buffer) override
    {
        dsp.process (buffer, sidechain, settings());
        setDspLatency (dsp.getLatencySamples());
    }

private:
    Gate2Dsp::Settings settings() const
    {
        Gate2Dsp::Settings s;
        s.style = roundToInt (param ("style"));
        s.thresholdDb = param ("threshold");
        s.ratio = param ("ratio");
        s.rangeDb = param ("range");
        s.kneeDb = param ("knee");
        s.attackMs = param ("attack");
        s.holdMs = param ("hold");
        s.releaseMs = param ("release");
        s.lookaheadMs = param ("lookahead");
        s.scHighPassHz = param ("schp");
        s.scLowPassHz = param ("sclp");
        s.audition = param ("audition") > 0.5f;
        s.external = param ("scext") > 0.5f;
        s.mix = param ("mix");
        s.outputDb = param ("output");
        s.hysteresisDb = param ("hysteresis");
        s.autoTime = param ("autotime") > 0.5f;
        s.raw = param ("raw");
        s.manual = param ("manual") > 0.5f;
        return s;
    }

    Gate2Dsp dsp;
    bool addingSidechain = false;
    AudioBuffer<float> sidechainView;
    const AudioBuffer<float>* sidechain = nullptr;
};

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Gate2Processor(); }
