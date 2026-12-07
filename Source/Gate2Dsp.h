#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <vector>

/**
    DSP von FH Gate 2 - großes Gate/Expander/Ducker, ohne JUCE-Processor (der Test misst ihn direkt).

    Signalweg
      Sidechain (intern = Eingang, extern = Sidechain-Bus) -> Hochpass -> Tiefpass -> Pegel (Kanäle gekoppelt)
      -> Kennlinie des Stils (Soll-Verstärkung in dB) -> Hüllkurve (Attack / Hold / Release)
      -> Verstärkung auf den um den Lookahead verzögerten Eingang -> Mix mit dem (gleich verzögerten) Trockensignal
      -> Output. "Abhören" gibt statt dessen die gefilterte Sidechain aus.

    Pegel
      Peak-Stile (Classic, Ducking): gleitendes Maximum über 10 ms - folgt der Spitze, flattert bei tiefen Tönen nicht.
      RMS-Stile (Clean, Expander, Upward): gleitender Effektivwert über 10 ms + 3 dB (bei einem Sinus = Spitze).

    Kennlinien (g = Verstärkung in dB, d = Abstand zum Threshold, weiches Knie quadratisch)
      Classic, Clean, Expander: unter dem Threshold g = -(Ratio - 1) * d, höchstens die Range.
                                Range 80 dB = ganz zu (Ausgang exakt 0).
      Ducking:  über dem Threshold (Sidechain!) g = -(Ratio - 1) * d, höchstens die Range.
      Upward:   über dem Threshold g = +(1 - 1/Ratio) * d, höchstens die Range (und höchstens +24 dB).

    Zeiten (gleichmäßig und dadurch genau messbar)
      Gate-Stile:  Attack = von zu (Range) bis ganz offen, linear in der Amplitude.
                   Release = von offen bis zur Range, gleichmäßig in dB (bei ganz zu: bis -80 dB, dann 0).
      Ducking:     Attack = Absenken um die Range, Release = Zurückkehren, beides gleichmäßig in dB.
      Upward:      Attack = Anheben um die Range, Release = Zurück, gleichmäßig in dB.
      Hold:        die Hüllkurve wartet so lange, bevor sie in Release-Richtung läuft. Bei den Peak-Stilen
                   enthält Hold das 10-ms-Fenster des Detektors (Hold unter 10 ms wirkt wie 10 ms).
      Expander hat kein Hold (folgt dem Pegel frei). Clean rundet die Verstärkung zusätzlich 1 ms weich
      (weniger Knacken bei Bass und sehr kurzen Zeiten).

    Hysterese 0..12 dB: solange das Gate offen ist (bzw. duckt / anhebt), liegt die Kennlinie um die Hysterese tiefer -
      es schließt erst dort, flattert also nicht, wenn der Pegel um den Threshold pendelt.
    Auto: alle 10 ms wird aus dem Detektor-Pegel gemessen, wie schnell das Material abklingt (dB/s) und wie unruhig es ist
      (zweite Differenz, gleichmäßiges Abklingen zählt nicht). Release folgt dem Abklingen (höchstens 4x schneller oder
      langsamer als der Regler), die Hysterese = max (Regler, 1,5 x Unruhe), höchstens 12 dB.
    Manuell: Gate von Hand offen (Kennlinie aus, Ziel 0 dB) - mit Attack, beim Loslassen Hold und Release.
    Raw 0..1: blendet vom Gate-Ausgang zum Weggeschnittenen (Eingang minus Gate-Ausgang) - bei 100 % hört man nur,
      was das Gate entfernt.

    Lookahead 0..10 ms: Audio wird verzögert, der Detektor sieht es früher. Latenz = Lookahead (getLatencySamples).
    Ein Wechsel der Lookahead-Zeit wird über 10 ms überblendet (kein Knacken).
*/
class Gate2Dsp
{
public:
    enum Style { classic = 0, clean, expander, ducking, upward, numStyles };

    struct Settings
    {
        int style = classic;
        float thresholdDb = -40.0f;
        float ratio = 20.0f;          // 1..100
        float rangeDb = 80.0f;        // 0..80 (80 = ganz zu bei den Gate-Stilen)
        float kneeDb = 0.0f;          // 0..30
        float attackMs = 1.0f;
        float holdMs = 30.0f;
        float releaseMs = 150.0f;
        float lookaheadMs = 0.0f;     // 0..10
        float scHighPassHz = 10.0f;   // <= 10 Hz = aus
        float scLowPassHz = 20000.0f; // >= 20 kHz = aus
        bool audition = false;        // gefilterte Sidechain abhören
        bool external = false;        // Sidechain-Bus statt Eingang
        float mix = 1.0f;             // 0..1
        float outputDb = 0.0f;
        float hysteresisDb = 0.0f;    // 0..12: zu erst so viel unter dem Threshold, wie es aufging
        bool autoTime = false;        // Release und Hysterese passen sich dem Material an
        float raw = 0.0f;             // 0..1: 0 = Gate-Ausgang, 1 = nur das Weggeschnittene
        bool manual = false;          // Gate von Hand offen (Klick / Gedrückthalten)
    };

    static constexpr float maxRangeDb = 80.0f;
    static constexpr float maxBoostDb = 24.0f;
    static constexpr float maxLookaheadMs = 10.0f;
    static constexpr float detectorWindowMs = 10.0f;
    static constexpr float minHighPassHz = 10.0f, maxLowPassHz = 20000.0f;
    static constexpr float maxHysteresisDb = 12.0f;
    static constexpr float autoRange = 4.0f;   // Auto-Release: höchstens 4x schneller oder langsamer als der Regler

    static bool isPeakStyle (int style) noexcept   { return style == classic || style == ducking; }
    static bool isGateStyle (int style) noexcept   { return style == classic || style == clean || style == expander; }

    /** Statische Kennlinie: Soll-Verstärkung in dB für einen Detektor-Pegel in dB. */
    static float staticGainDb (const Settings&, float levelDb) noexcept;

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();

    /** main wird an Ort und Stelle verarbeitet (1 oder 2 Kanäle). sidechain: Sidechain-Bus (darf nullptr sein
        oder 0 Kanäle haben - dann wird bei "extern" auf den Eingang zurückgefallen). */
    void process (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* sidechain, const Settings&);

    /** Latenz in Samples (= eingestellter Lookahead). */
    int getLatencySamples() const noexcept { return latencyTarget; }
    static int lookaheadSamples (float ms, double sampleRate) noexcept
    {
        return (int) std::lround (juce::jlimit (0.0f, maxLookaheadMs, ms) * 0.001 * sampleRate);
    }

    // für Tests
    float getGainDb() const noexcept      { return (float) gainDb; }
    float getOutputGain() const noexcept  { return lastLinearGain; }
    float getLevelDb() const noexcept     { return lastLevelDb; }
    bool isEngaged() const noexcept       { return engaged; }
    bool usedExternal() const noexcept    { return externalUsed; }
    float getHysteresisDb() const noexcept { return (float) effHyst; }   // wirksam (mit Auto)
    float getReleaseMs() const noexcept   { return releaseMsNow; }       // wirksam (mit Auto), über die volle Range
    float getDecayRate() const noexcept   { return (float) decayRate; }  // gemessenes Abklingen dB/s

    /** Anzeige: vom Audio-Thread geschrieben, vom Editor abgeholt (Extremwerte seit dem letzten Abholen). */
    struct Meter
    {
        std::atomic<float> input { 0.0f }, output { 0.0f }, sidechain { 0.0f };
        std::atomic<float> minGainDb { 0.0f }, maxGainDb { 0.0f };
        std::atomic<int> opened { 0 }, closed { 0 };
        std::atomic<bool> engaged { false }, externalUsed { false };
        std::atomic<float> levelDb { -100.0f }, gainDb { 0.0f };   // zuletzt (Punkt auf der Kennlinie)
        std::atomic<float> hysteresisDb { 0.0f }, releaseMs { 0.0f };  // wirksam (Auto)
        std::atomic<bool> manual { false };

        static void raise (std::atomic<float>& a, float v) noexcept
        {
            auto cur = a.load();
            while (v > cur && ! a.compare_exchange_weak (cur, v)) {}
        }
        static void lower (std::atomic<float>& a, float v) noexcept
        {
            auto cur = a.load();
            while (v < cur && ! a.compare_exchange_weak (cur, v)) {}
        }
    } meter;

private:
    /** Zustandsvariablen-Filter 2. Ordnung (Butterworth), TPT-Form. */
    struct Svf
    {
        float k = 1.41421356f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
        float ic1[2] {}, ic2[2] {};
        void set (double hz, double sr) noexcept;
        void reset() noexcept { ic1[0] = ic1[1] = ic2[0] = ic2[1] = 0.0f; }
        inline void tick (int ch, float x, float& low, float& high) noexcept
        {
            const float v3 = x - ic2[ch];
            const float v1 = a1 * ic1[ch] + a2 * v3;
            const float v2 = ic2[ch] + a2 * ic1[ch] + a3 * v3;
            ic1[ch] = 2.0f * v1 - ic1[ch];
            ic2[ch] = 2.0f * v2 - ic2[ch];
            low = v2;
            high = x - k * v1 - v2;
        }
    };

    /** Gleitendes Maximum (monotone Warteschlange). */
    struct SlidingMax
    {
        void prepare (int windowSamples);
        void reset() noexcept { head = size = 0; n = 0; }
        float push (float x) noexcept;
        int window = 1, head = 0, size = 0;
        juce::int64 n = 0;
        std::vector<float> value;
        std::vector<juce::int64> index;
    };

    double sampleRate = 44100.0;

    // Detektor
    Svf highPass, lowPass;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> hpHz { 10.0f }, lpHz { 20000.0f };
    SlidingMax peakMax;
    std::vector<float> rmsRing;
    int rmsPos = 0, window = 1;
    double rmsSum = 0.0;

    // Hüllkurve
    double gainDb = 0.0;
    int holdLeft = 0;
    bool engaged = false;
    double moved = 0.0;        // seit dem letzten Zustandswechsel in Gegenrichtung gelaufen (dB)
    double cleanGain = 1.0;    // Clean: zusätzlich weich gerundet
    double cleanCoeff = 0.0;
    bool first = true;
    int lastStyle = -1;

    // Lookahead
    juce::AudioBuffer<float> delay;
    int delayWrite = 0, delayLength = 1;
    int latencyTarget = 0, tapCurrent = 0, tapNext = 0, fadeLeft = 0, fadeLength = 1;

    // Programmabhängige Zeiten (alle 10 ms aus dem Detektor-Pegel)
    int analysisCount = 0;
    double lastAnalysisDb = -1000.0, lastDelta = 0.0, decayRate = 0.0, jitter = 0.0, effHyst = 0.0;
    float releaseMsNow = 0.0f;

    // Ausgang
    juce::SmoothedValue<float> mix { 1.0f }, output { 1.0f }, audition { 0.0f }, raw { 0.0f };

    float lastLinearGain = 1.0f, lastLevelDb = -100.0f;
    bool externalUsed = false;
};
