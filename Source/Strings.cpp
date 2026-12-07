// FH Gate 2: Wörterbuch Englisch/Deutsch (Schlüssel, Englisch, Deutsch). Anleitung: PB Kit\I18N.md.
// Preset-Namen: Schlüssel = bisheriger deutscher Name (steht so in gespeicherten Projekten), nie ändern.
#include "PbI18n.h"

const pb::i18n::Table& pb::i18n::pluginStrings()
{
    static const Table table {
        // Parameter (Host und Editor)
        { "param.style",      "Style",              "Stil" },
        { "param.threshold",  "Threshold",          "Threshold" },
        { "param.ratio",      "Ratio",              "Ratio" },
        { "param.range",      "Range",              "Range" },
        { "param.knee",       "Knee",               "Knee" },
        { "param.attack",     "Attack",             "Attack" },
        { "param.hold",       "Hold",               "Hold" },
        { "param.release",    "Release",            "Release" },
        { "param.lookahead",  "Lookahead",          "Lookahead" },
        { "param.schp",       "SC High-Pass",       "SC High-Pass" },
        { "param.sclp",       "SC Low-Pass",        "SC Low-Pass" },
        { "param.audition",   "SC Listen",          "Sidechain abhören" },
        { "param.scext",      "External Sidechain", "Externer Sidechain" },
        { "param.mix",        "Mix",                "Mix" },
        { "param.output",     "Output",             "Output" },
        { "param.hysteresis", "Hysteresis",         "Hysterese" },
        { "param.autotime",   "Auto (Release, Hysteresis)", "Auto (Release, Hysterese)" },
        { "param.raw",        "Raw",                "Raw" },
        { "param.manual",     "Manual Open",        "Manuell offen" },

        // Werte-Anzeige
        { "value.closed",     "closed",             "ganz zu" },
        { "value.off",        "off",                "aus" },

        // Auswahl Sidechain-Quelle (Knöpfe)
        { "choice.sc.internal", "Internal",         "Intern" },
        { "choice.sc.external", "External",         "Extern" },

        // Anzeige (Profi-Linie, ProEditor.h)
        { "label.open",       "Open",               "Offen" },
        { "label.closed",     "Closed",             "Zu" },
        { "label.gate",       "Gate",               "Gate" },
        { "label.auto",       "Auto",               "Auto" },
        { "label.audition",   "Listen",             "Abhören" },
        { "label.sidechain",  "Sidechain",          "Sidechain" },
        { "label.hp",         "HP",                 "HP" },
        { "label.lp",         "LP",                 "TP" },
        { "label.curve",      "Input → Output",                 "Eingang → Ausgang" },
        { "label.curve.duck", "Sidechain → Reduction",          "Sidechain → Absenkung" },
        { "label.scFilter.internal", "Sidechain filter · internal", "Sidechain-Filter · intern" },
        { "label.scFilter.external", "Sidechain filter · external", "Sidechain-Filter · extern" },
        { "hint.drag",        "Drag the threshold in the history · drag HP and LP in the sidechain filter",
                              "Threshold im Verlauf ziehen · HP und TP im Sidechain-Filter ziehen" },

        // Tooltips
        { "tip.history",  "History of the last 6 s: input (area), output (line), threshold with hysteresis below it. "
                          "Below: one box per opening. Drag the threshold line or its chip.",
                          "Verlauf der letzten 6 s: Eingang (Fläche), Ausgang (Linie), Threshold mit Hysterese darunter. "
                          "Darunter ein Kästchen je Öffnung. Threshold-Linie oder Chip ziehen." },
        { "tip.curve",    "Transfer curve: level (horizontal) -> output (vertical). With ducking: sidechain level -> reduction.",
                          "Kennlinie: Pegel (waagrecht) -> Ausgang (senkrecht). Beim Ducking: Sidechain-Pegel -> Absenkung." },
        { "tip.scFilter", "Sidechain filter: only this frequency range triggers the gate. Drag the HP and LP chips, "
                          "double-click switches a filter off.",
                          "Sidechain-Filter: nur dieser Frequenzbereich steuert das Gate. HP- und TP-Chip ziehen, "
                          "Doppelklick schaltet den Filter aus." },
        { "tip.sc",       "Internal: the plugin's input. External: second input (the DAW's sidechain bus), e.g. kick for ducking",
                          "Intern: Eingang des Plugins. Extern: zweiter Eingang (Sidechain-Bus der DAW), z.B. Kick für Ducking" },
        { "tip.open",     "Open the gate by hand",
                          "Gate von Hand öffnen" },
        { "tip.audition", "Listen to the sidechain: hear what drives the gate (after the filters)",
                          "Sidechain abhören: hören, was das Gate steuert (nach den Filtern)" },
        { "tip.auto",     "Auto: release follows the decay of the material (up to 4x shorter or longer than the knob), "
                          "the hysteresis grows with an unsteady level (the knob is the minimum).",
                          "Auto: Release folgt dem Abklingen des Materials (bis 4x kürzer oder länger als der Regler), "
                          "die Hysterese wächst bei unruhigem Pegel (der Regler ist das Minimum)." },

        // Werks-Presets (Schlüssel = bisheriger deutscher Name)
        { "Toms freistellen",   "Isolate Toms",       "Toms freistellen" },
        { "Kick sauber",        "Clean Kick",         "Kick sauber" },
        { "Snare trocken",      "Dry Snare",          "Snare trocken" },
        { "Snare abgehackt",    "Chopped Snare",      "Snare abgehackt" },
        { "Atmer leiser",       "Softer Breaths",     "Atmer leiser" },
        { "Pausen ruhig",       "Quiet Pauses",       "Pausen ruhig" },
        { "Amp-Rauschen weg",   "Remove Amp Noise",   "Amp-Rauschen weg" },
        { "Riff stramm",        "Tight Riff",         "Riff stramm" },
        { "Raum sanft kürzen",  "Gently Shorten Room", "Raum sanft kürzen" },
        { "Mehr Dynamik",       "More Dynamics",      "Mehr Dynamik" },
        { "Ducking extern",     "External Ducking",   "Ducking extern" },
        { "Hall abschneiden",   "Cut Reverb Tail",    "Hall abschneiden" },
    };
    return table;
}
