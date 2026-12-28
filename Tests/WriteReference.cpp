// Wird gegen eine AELTERE Plugin-Version gebaut (-DHDP_REFERENCE=ON -DPLUGIN_SOURCE=...).
// Schreibt je Fall den gespeicherten Zustand und die Ausgabe des Plugins.
#include "Common.h"
#include <iostream>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2) return 1;
    const juce::File dir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]);
    dir.createDirectory();

    int n = 0;
    auto write = [&] (const juce::String& name, const std::function<void (hdp::Processor&)>& setup)
    {
        hdp::PlayHead ph;
        auto p = hdp::make (ph);
        setup (*p);
        juce::MemoryBlock state;
        p->getStateInformation (state);

        // Wie beim Oeffnen eines Projekts: frische Instanz laedt den Zustand (rundet auf 5 Stellen)
        auto loaded = hdp::make (ph);
        loaded->setStateInformation (state.getData(), (int) state.getSize());
        const auto audio = hdp::renderReferenceSignal (*loaded, ph);
        dir.getChildFile (name + ".state").replaceWithData (state.getData(), state.getSize());
        dir.getChildFile (name + ".audio").replaceWithData (audio.data(), audio.size() * sizeof (float));
        ++n;
    };

    for (int s = 0; s < 16; ++s)
        write ("slot" + juce::String (s + 1).paddedLeft ('0', 2), [s] (auto& p) { hdp::set (p, "curve", (float) s); });

    for (int r = 0; r < 5; ++r)
        write ("laenge" + juce::String (r), [r] (auto& p) { hdp::set (p, "rate", (float) r); hdp::set (p, "mix", 63.0f); });

    write ("midi",  [] (auto& p) { hdp::set (p, "mode", 1.0f); hdp::set (p, "curve", 12.0f); });
    write ("audio", [] (auto& p) { hdp::set (p, "mode", 2.0f); hdp::set (p, "curve", 4.0f); });
    write ("split", [] (auto& p) { hdp::set (p, "band", 1.0f); hdp::set (p, "xover", 210.0f); hdp::set (p, "curve", 15.0f); });
    write ("editiert", [] (auto& p)
    {
        hdp::set (p, "curve", 9.0f);
        p.curves.setPoints (9, { { 0.0f, 0.2f, 0.4f }, { 0.31f, 0.9f, -0.6f }, { 0.31f, 0.1f, 0.0f }, { 1.0f, 0.75f, 0.0f } });
    });
    std::cout << n << " Referenzen geschrieben\n";
}
