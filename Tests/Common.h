#pragma once
#include "PluginProcessor.h"
#include <functional>
#include <vector>

namespace hdp
{
using Processor = HolterdipolterAudioProcessor;

struct PlayHead : juce::AudioPlayHead
{
    double ppq = 0.0, bpm = 156.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (bpm);
        p.setPpqPosition (ppq);
        p.setIsPlaying (true);
        return p;
    }
};

inline void set (Processor& p, const char* id, float value)
{
    auto* prm = p.apvts.getParameter (id);
    jassert (prm != nullptr);
    prm->setValueNotifyingHost (prm->convertTo0to1 (value));
}

inline std::unique_ptr<Processor> make (PlayHead& ph, double sr = 48000.0, int block = 512)
{
    auto p = std::make_unique<Processor>();
    p->setPlayHead (&ph);
    p->setRateAndBufferSizeDetails (sr, block);
    p->prepareToPlay (sr, block);
    return p;
}

// Signal mit Bass, Hoehen und kurzen Impulsen; MIDI-Note alle 21000 Samples.
inline std::vector<float> renderReferenceSignal (Processor& p, PlayHead& ph)
{
    const double sr = 48000.0;
    const int block = 512, blocks = 120;
    std::vector<float> out;
    juce::Random rnd (4711);
    ph.ppq = 3.37;

    for (int b = 0; b < blocks; ++b)
    {
        juce::AudioBuffer<float> buf (4, block);
        juce::MidiBuffer midi;

        for (int i = 0; i < block; ++i)
        {
            const int n = b * block + i;
            const float s = 0.5f * std::sin (0.0072f * (float) (n % 87266)) + 0.2f * (rnd.nextFloat() - 0.5f);
            const float kick = n % 18461 < 400 ? 0.8f : 0.0f;
            buf.setSample (0, i, s);
            buf.setSample (1, i, -0.7f * s);
            buf.setSample (2, i, kick);
            buf.setSample (3, i, kick);
            if (n % 21000 == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 36, 1.0f), i);
        }

        p.processBlock (buf, midi);
        for (int ch = 0; ch < 2; ++ch)
            out.insert (out.end(), buf.getReadPointer (ch), buf.getReadPointer (ch) + block);
        ph.ppq += block / sr * ph.bpm / 60.0;
    }
    return out;
}
}
