#include "Common.h"
#include "PluginEditor.h"
#include <iostream>

//==============================================================================
#if HDP_COUNT_RT
#include <pthread.h>
static thread_local bool rtActive = false;
static int rtAllocs = 0, rtLocks = 0;
extern "C"
{
    void* __real_malloc (size_t);
    void* __real_calloc (size_t, size_t);
    void* __real_realloc (void*, size_t);
    int   __real_pthread_mutex_lock (pthread_mutex_t*);
    void* __wrap_malloc (size_t n)                       { if (rtActive) ++rtAllocs; return __real_malloc (n); }
    void* __wrap_calloc (size_t a, size_t b)             { if (rtActive) ++rtAllocs; return __real_calloc (a, b); }
    void* __wrap_realloc (void* p, size_t n)             { if (rtActive) ++rtAllocs; return __real_realloc (p, n); }
    int   __wrap_pthread_mutex_lock (pthread_mutex_t* m) { if (rtActive) ++rtLocks;  return __real_pthread_mutex_lock (m); }
}
void* operator new (size_t n)              { if (auto* p = __wrap_malloc (n)) return p; throw std::bad_alloc(); }
void* operator new[] (size_t n)            { return operator new (n); }
void  operator delete (void* p) noexcept           { std::free (p); }
void  operator delete[] (void* p) noexcept         { std::free (p); }
void  operator delete (void* p, size_t) noexcept   { std::free (p); }
void  operator delete[] (void* p, size_t) noexcept { std::free (p); }
#endif

//==============================================================================
static int fails = 0;
static void check (bool ok, const juce::String& msg)
{
    std::cout << (ok ? "OK    " : "FEHLER ") << msg << std::endl;
    if (! ok) ++fails;
}

// Vorgabe, bewusst unabhaengig vom Plugin-Code notiert
static const double spec[24] = { -9.4, -17.5, -19.1, -18.2, -18.1, -14.4, -11.1, -12.3, -10.4, -10.3, -8.1, -5.9,
                                  0.0, -3.0, -4.2, -7.0, -9.7, -10.4, -3.3, -1.5, -10.8, -9.7, -13.7, -11.5 };

static double specDb (double beat)
{
    const double u = beat * 24.0 - 0.5, f = std::floor (u);
    const int i = ((int) f % 24 + 24) % 24;
    return spec[i] + (spec[(i + 1) % 24] - spec[i]) * (u - f);
}
static int active (hdp::Processor& p) { return (int) p.apvts.getRawParameterValue ("curve")->load(); }
static double toDb (double g)   { return 20.0 * std::log10 (juce::jmax (1.0e-9, g)); }
static double toGain (double d) { return std::pow (10.0, d / 20.0); }

// Konstantes Signal 1.0; beforeBlock darf Position/Tempo des Hosts veraendern.
struct Run { std::vector<double> beat, gain, expected; };

static Run runConstant (hdp::Processor& p, hdp::PlayHead& ph, double sr, int block, int blocks,
                        std::function<void (int)> beforeBlock = {})
{
    Run r;
    double smooth = 1.0;
    const double c = 1.0 - std::exp (-1.0 / (0.0015 * sr));   // 1,5 ms wie im Plugin

    for (int b = 0; b < blocks; ++b)
    {
        if (beforeBlock) beforeBlock (b);
        juce::AudioBuffer<float> buf (4, block);
        buf.clear();
        for (int ch = 0; ch < 2; ++ch)
            juce::FloatVectorOperations::fill (buf.getWritePointer (ch), 1.0f, block);
        juce::MidiBuffer midi;
        p.processBlock (buf, midi);

        for (int i = 0; i < block; ++i)
        {
            const double pos = ph.ppq + (i + 1) / sr * ph.bpm / 60.0;
            smooth += c * (toGain (specDb (pos)) - smooth);
            r.beat.push_back (pos);
            r.gain.push_back (buf.getSample (0, i));
            r.expected.push_back (smooth);
        }
        ph.ppq += block / sr * ph.bpm / 60.0;
    }
    return r;
}

static double maxDeviation (const Run& r, size_t from)
{
    double m = 0.0;
    for (size_t i = from; i < r.gain.size(); ++i)
        m = juce::jmax (m, std::abs (toDb (r.gain[i]) - toDb (r.expected[i])));
    return m;
}

//==============================================================================
static void testShape()
{
    std::cout << "\n-- Kurve\n";
    hdp::Processor p;
    const auto pts = p.curves.getPoints (CurveBank::grooveSlot);
    check (pts.size() == 26, "24 Stuetzpunkte + 2 Randpunkte vorhanden");

    double worstPoint = 0.0, worstBetween = 0.0;
    for (int i = 0; i < 24; ++i)
        worstPoint = juce::jmax (worstPoint, std::abs (toDb (p.curves.eval (CurveBank::grooveSlot, (float) ((i + 0.5) / 24.0))) - spec[i]));
    for (int i = 0; i <= 4800; ++i)
        worstBetween = juce::jmax (worstBetween, std::abs (toDb (p.curves.eval (CurveBank::grooveSlot, (float) i / 4800.0f)) - specDb (i / 4800.0)));
    check (worstPoint < 0.1,   "Stuetzpunkte getroffen, max. Abweichung " + juce::String (worstPoint, 3) + " dB");
    check (worstBetween < 0.5, "dB-lineare Verbindung, max. Abweichung " + juce::String (worstBetween, 3) + " dB");

    // Laute Spitzen: lokale Maxima ueber -6 dB. Der erste Punkt (-9,4 dB) ist ebenfalls
    // ein kleines lokales Maximum, liegt aber rund 8 dB unter dem leiseren Akzent.
    juce::StringArray peaks;
    auto at = [&] (int i) { return toDb (p.curves.eval (CurveBank::grooveSlot, (float) (((i + 24) % 24 + 0.5) / 24.0))); };
    for (int i = 0; i < 24; ++i)
        if (at (i) > -6.0 && at (i) > at (i - 1) && at (i) > at (i + 1))
            peaks.add (juce::String ((i + 0.5) / 24.0, 2));
    check (peaks.joinIntoString (" ") == "0.52 0.81", "Genau zwei laute Spitzen: " + peaks.joinIntoString (" "));
}

static void testLevel()
{
    std::cout << "\n-- Konstantes Signal, 156 BPM\n";
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (int block : { 64, 512 })
        {
            hdp::PlayHead ph;
            auto p = hdp::make (ph, sr, block);
            hdp::set (*p, "curve", 16.0f);
            const auto r = runConstant (*p, ph, sr, block, (int) (sr * 2.0 / block));

            juce::StringArray over;
            double worst = 0.0, worstNear = 0.0;
            const bool print = juce::exactlyEqual (sr, 48000.0) && block == 512;
            bool rule = true;
            for (int k = 0; k < 24; ++k)
            {
                const double x = 3.0 + (k + 0.5) / 24.0;
                size_t i = 0; while (r.beat[i] < x) ++i;
                const double dev = toDb (r.gain[i]) - spec[k];
                // Ausgenommen: Punkte direkt nach einem Sprung von mehr als 5,5 dB
                const bool nearJump = std::abs (spec[k] - spec[(k + 23) % 24]) > 5.5;
                if (print) std::cout << "      " << juce::String (x - 3.0, 3) << "  soll " << juce::String (spec[k], 1).paddedLeft (' ', 5)
                                     << "  ist " << juce::String (toDb (r.gain[i]), 2).paddedLeft (' ', 6) << "  Abw. " << juce::String (dev, 2).paddedLeft (' ', 5) << (nearJump ? "  (nach Sprung)" : "") << "\n";
                (nearJump ? worstNear : worst) = juce::jmax (nearJump ? worstNear : worst, std::abs (dev));
                if (std::abs (dev) > 0.5) { over.add (juce::String (x - 3.0, 2)); rule = rule && nearJump; }
            }
            check (worst <= 0.5 && rule, juce::String (sr / 1000.0, 1) + " kHz/" + juce::String (block) + ": max. " + juce::String (worst, 2)
                   + " dB, direkt nach Spruengen " + juce::String (worstNear, 2) + " dB; ueber 0,5 dB: " + over.joinIntoString (" "));
            const double d = maxDeviation (r, 0);
            check (d < 0.5, "  gesamter Verlauf gegen Vorgabe mit 1,5 ms Glaettung: max. " + juce::String (d, 2) + " dB");
        }
}

static void testDepthZero()
{
    std::cout << "\n-- Tiefe\n";
    hdp::PlayHead ph;
    auto p = hdp::make (ph);
    hdp::set (*p, "curve", 16.0f);
    hdp::set (*p, "mix", 0.0f);
    juce::Random rnd (1);
    bool same = true;
    for (int b = 0; b < 200; ++b)
    {
        juce::AudioBuffer<float> buf (4, 512), copy;
        for (int ch = 0; ch < 4; ++ch) for (int i = 0; i < 512; ++i) buf.setSample (ch, i, rnd.nextFloat() * 2.0f - 1.0f);
        copy.makeCopyOf (buf);
        juce::MidiBuffer m; p->processBlock (buf, m);
        for (int ch = 0; ch < 2; ++ch) for (int i = 0; i < 512; ++i) same = same && juce::exactlyEqual (buf.getSample (ch, i), copy.getSample (ch, i));
        ph.ppq += 512 / 48000.0 * 156.0 / 60.0;
    }
    check (same, "0 %: Ausgang bitgleich mit dem Eingang");
}

static void testTiming()
{
    std::cout << "\n-- Auf dem Schlag bleiben\n";
    const double sr = 48000.0;
    const int block = 256;
    auto fresh = [&] (hdp::PlayHead& ph) { auto p = hdp::make (ph, sr, block); hdp::set (*p, "curve", 16.0f); return p; };
    {
        double worst = 0.0;
        for (double start : { 0.0, 0.52, 2.37, 17.81, 1023.99 })
        {
            hdp::PlayHead ph; ph.ppq = start;
            auto p = fresh (ph);
            worst = juce::jmax (worst, maxDeviation (runConstant (*p, ph, sr, block, 400), 0));
        }
        check (worst < 0.5, "Start mitten im Takt: max. " + juce::String (worst, 2) + " dB");
    }
    {
        hdp::PlayHead ph; auto p = fresh (ph);
        const auto r = runConstant (*p, ph, sr, block, 800, [&] (int b) { if (b % 57 == 56) ph.ppq = 4.0 + 0.173 * (b % 5); });
        const double d = maxDeviation (r, 0);
        check (d < 0.5, "Loop-Spruenge (auch krumme Laengen): max. " + juce::String (d, 2) + " dB");
    }
    {
        hdp::PlayHead ph; auto p = fresh (ph);
        const auto r = runConstant (*p, ph, sr, block, 1200, [&] (int b) { ph.bpm = b < 300 ? 156.0 : b < 600 ? 128.0 : b < 900 ? 128.0 + (b - 600) * 0.15 : 173.0; });
        const double d = maxDeviation (r, 0);
        check (d < 0.5, "Tempowechsel und Tempofahrt: max. " + juce::String (d, 2) + " dB");
    }
}

static void testClicks()
{
    std::cout << "\n-- Knacksen / Echtzeit\n";
    auto maxStep = [] (std::function<void (hdp::Processor&)> setup)
    {
        hdp::PlayHead ph; auto p = hdp::make (ph); setup (*p);
        const auto r = runConstant (*p, ph, 48000.0, 512, 200);
        double m = 0.0;
        for (size_t i = 1; i < r.gain.size(); ++i) m = juce::jmax (m, std::abs (r.gain[i] - r.gain[i - 1]));
        return m;
    };
    const double classic = maxStep ([] (auto&) {});
    const double groove  = maxStep ([] (auto& p) { hdp::set (p, "curve", 16.0f); });
    check (groove <= classic, "Groesster Gain-Schritt je Sample: Groove " + juce::String (groove, 4) + ", Kurve 1 " + juce::String (classic, 4));

   #if HDP_COUNT_RT
    hdp::PlayHead ph; auto p = hdp::make (ph);
    juce::AudioBuffer<float> buf (4, 512); juce::MidiBuffer midi;
    buf.clear();
    { rtActive = true; delete new int (1); rtActive = false; }
    const bool counterWorks = rtAllocs == 1;
    rtAllocs = rtLocks = 0;
    for (int b = 0; b < 300; ++b)
    {
        hdp::set (*p, "curve", (b / 20) % 2 ? 0.0f : 16.0f);
        hdp::set (*p, "band",   (b / 50) % 2 ? 1.0f : 0.0f);
        rtActive = true; p->processBlock (buf, midi); rtActive = false;
        ph.ppq += 0.027;
    }
    check (counterWorks && rtAllocs == 0 && rtLocks == 0, "processBlock: " + juce::String (rtAllocs) + " Allokationen, " + juce::String (rtLocks) + " Locks");
   #endif
}

static void testCompatibility (const juce::File& dir)
{
    std::cout << "\n-- Vorversion\n";
    hdp::Processor p;
    const char* ids[] = { "curve", "mix", "mode", "rate", "band", "xover", "thresh" };
    bool order = p.getParameters().size() == 7;
    for (int i = 0; order && i < 7; ++i)
        order = dynamic_cast<juce::AudioProcessorParameterWithID*> (p.getParameters()[i])->paramID == ids[i];
    check (order, "Parameter-IDs und Reihenfolge unveraendert");

    check (p.apvts.getParameter ("curve")->getNumSteps() == 17, "\"Kurve\" hat 17 Eintraege");

    auto files = dir.findChildFiles (juce::File::findFiles, false, "*.state");
    files.sort();
    int good = 0; float worst = 0.0f;
    for (auto& f : files)
    {
        juce::MemoryBlock state, audio;
        f.loadFileAsData (state);
        f.withFileExtension (".audio").loadFileAsData (audio);

        // Laden in eine Instanz, in der die neue Kurve aktiv und verbogen ist
        hdp::PlayHead ph; auto q = hdp::make (ph);
        hdp::set (*q, "curve", 16.0f);
        q->curves.setPoints (CurveBank::grooveSlot, { { 0.0f, 0.1f, 0.0f }, { 1.0f, 0.1f, 0.0f } });
        q->setStateInformation (state.getData(), (int) state.getSize());

        const auto out = hdp::renderReferenceSignal (*q, ph);
        const auto* ref = static_cast<const float*> (audio.getData());
        float diff = audio.getSize() == out.size() * sizeof (float) ? 0.0f : 99.0f;
        for (size_t i = 0; diff < 99.0f && i < out.size(); ++i) diff = juce::jmax (diff, std::abs (out[i] - ref[i]));
        const bool off = active (*q) != CurveBank::grooveSlot && q->curves.getPoints (CurveBank::grooveSlot).size() == 26;
        worst = juce::jmax (worst, diff);
        if (juce::exactlyEqual (diff, 0.0f) && off) ++good; else std::cout << "      abweichend: " << f.getFileName() << " " << diff << "\n";
    }
    check (good == files.size() && good > 0, juce::String (good) + "/" + juce::String (files.size()) + " Zustaende aus v0.1.0 klingen wie vorher, groesste Differenz " + juce::String (worst));
}

static void testEditor (const juce::File& png)
{
    std::cout << "\n-- Oberflaeche\n";
    hdp::PlayHead ph; auto p = hdp::make (ph);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
    CurveThumbs* thumbs = nullptr; CurveDisplay* display = nullptr;
    for (auto* c : ed->getChildren()) { if (auto* t = dynamic_cast<CurveThumbs*> (c)) thumbs = t; if (auto* d = dynamic_cast<CurveDisplay*> (c)) display = d; }

    auto event = [] (juce::Component* c, juce::Point<float> pos, juce::Point<float> down)
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys::leftButtonModifier,
                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, c, c, now, down, now, 1, pos != down);
    };
    auto clickThumb = [&] (int i)
    {
        const float w = ((float) thumbs->getWidth() + 6.0f) / 9.0f, h = ((float) thumbs->getHeight() + 6.0f) / 2.0f;
        const juce::Point<float> pos ((float) (i % 9) * w + w * 0.4f, (float) (i / 9) * h + h * 0.4f);
        thumbs->mouseDown (event (thumbs, pos, pos));
    };

    bool all = true;
    auto expectSlot = [&] (int i) { all = all && active (*p) == i; };
    for (int i = 0; i < 17; ++i) { clickThumb (i); expectSlot (i); }
    clickThumb (15); expectSlot (15);       // zuletzt gewaehlte Kurve erneut
    clickThumb (16); expectSlot (16);
    clickThumb (3);  expectSlot (3);
    check (all, "Alle 17 Miniaturen waehlen ihre Kurve, Wechsel hin und zurueck");

    clickThumb (16);
    const auto area = display->getLocalBounds().toFloat().reduced (14.0f);
    auto at = [&] (float x, float y) { return juce::Point<float> (area.getX() + x * area.getWidth(), area.getBottom() - y * area.getHeight()); };
    const auto before = p->curves.getPoints (16);
    const auto from = at (before[13].x, before[13].y), to = at (before[13].x, 0.6f);
    display->mouseDown (event (display, from, from));
    display->mouseDrag (event (display, to, from));
    display->mouseUp   (event (display, to, from));
    const auto moved = p->curves.getPoints (16);
    check (moved.size() == 26 && std::abs (moved[13].y - 0.6f) < 0.01f, "Punkt am Offbeat laesst sich mit der Maus ziehen");
    display->mouseDoubleClick (event (display, to, to));
    check (p->curves.getPoints (16).size() == 25, "Doppelklick loescht den Punkt");

    juce::MemoryBlock state; p->getStateInformation (state);
    hdp::PlayHead ph2; auto q = hdp::make (ph2); q->setStateInformation (state.getData(), (int) state.getSize());
    bool same = active (*q) == 16;
    for (int i = 0; i <= 500; ++i) same = same && std::abs (p->curves.eval (16, (float) i / 500.0f) - q->curves.eval (16, (float) i / 500.0f)) < 1.0e-3f;
    check (same, "Bearbeitete Kurve und Auswahl werden gespeichert und geladen");

    for (auto* c : ed->getChildren()) if (auto* b = dynamic_cast<juce::TextButton*> (c)) if (b->getButtonText() == "RESET") b->onClick();
    const auto reset = p->curves.getPoints (16);
    check (reset.size() == 26 && juce::approximatelyEqual (reset[13].y, 1.0f), "RESET stellt die Werkskurve wieder her");

    if (png != juce::File())
    {
        hdp::set (*p, "mix", 100.0f);
        hdp::renderReferenceSignal (*p, ph);
        for (int k = 0; k < 40; ++k) (void) ed->createComponentSnapshot (ed->getLocalBounds(), true, 0.25f);
        png.deleteFile();
        juce::FileOutputStream os (png);
        juce::PNGImageFormat().writeImageToStream (ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f), os);
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    testShape();
    testLevel();
    testDepthZero();
    testTiming();
    testClicks();
    if (argc > 1) testCompatibility (cwd.getChildFile (argv[1]));
    testEditor (argc > 2 ? cwd.getChildFile (argv[2]) : juce::File());
    std::cout << (fails == 0 ? "\nALLE TESTS OK\n" : "\nFEHLER: " + juce::String (fails) + "\n");
    return fails;
}
