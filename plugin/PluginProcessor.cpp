// Voice to MIDI — Audio Unit effect.
// Put it on the audio track your mic comes in on. It listens, and sends the notes you sing
// out of a virtual MIDI port called "Voice to MIDI", which Logic sees as a MIDI keyboard.
// The audio passes through untouched.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include "V2MEngine.h"

namespace
{
juce::StringArray keyNames()   { return { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }; }
juce::StringArray scaleNames() { juce::StringArray a; for (const auto& s : v2m::kScales) a.add (s.name); return a; }
}

//==============================================================================
class VoiceToMidiProcessor final : public juce::AudioProcessor
{
public:
    VoiceToMidiProcessor()
        : AudioProcessor (BusesProperties().withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                                           .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
          apvts (*this, nullptr, "PARAMS", createLayout())
    {
        pKey      = apvts.getRawParameterValue ("key");
        pScale    = apvts.getRawParameterValue ("scale");
        pOctave   = apvts.getRawParameterValue ("octave");
        pChannel  = apvts.getRawParameterValue ("channel");
        pGate     = apvts.getRawParameterValue ("gate");
        pResponse = apvts.getRawParameterValue ("response");
        pVelocity = apvts.getRawParameterValue ("velocity");
        pDynamic  = apvts.getRawParameterValue ("dynamic");
        pRetrig   = apvts.getRawParameterValue ("retrigger");
        pActive   = apvts.getRawParameterValue ("active");

       #if JUCE_MAC || JUCE_LINUX || JUCE_IOS
        virtualOut = juce::MidiOutput::createNewDevice ("Voice to MIDI");
       #endif
    }

    ~VoiceToMidiProcessor() override { endNote(); }

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout l;
        l.add (std::make_unique<AudioParameterBool>   (ParameterID { "active", 1 },    "Listening", true));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "key", 1 },       "Key", keyNames(), 0));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "scale", 1 },     "Scale", scaleNames(), 0));
        l.add (std::make_unique<AudioParameterInt>    (ParameterID { "octave", 1 },    "Octave Shift", -3, 3, 0));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "gate", 1 },      "Mic Sensitivity (dB)",
                                                       NormalisableRange<float> (-70.0f, -20.0f, 1.0f), -45.0f));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "response", 1 },  "Response (ms)",
                                                       NormalisableRange<float> (10.0f, 150.0f, 5.0f), 30.0f));
        l.add (std::make_unique<AudioParameterInt>    (ParameterID { "velocity", 1 },  "Velocity", 1, 127, 100));
        l.add (std::make_unique<AudioParameterBool>   (ParameterID { "dynamic", 1 },   "Velocity Follows Loudness", false));
        l.add (std::make_unique<AudioParameterBool>   (ParameterID { "retrigger", 1 }, "Re-trigger Repeated Notes", true));
        l.add (std::make_unique<AudioParameterInt>    (ParameterID { "channel", 1 },   "MIDI Channel", 1, 16, 1));
        return l;
    }

    //==============================================================================
    void prepareToPlay (double sampleRate, int) override
    {
        endNote();
        detector.prepare (sampleRate);
        tracker = {};
    }

    void releaseResources() override { endNote(); }

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override
    {
        const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
        return in == out && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
    }

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        const int numIn = getTotalNumInputChannels(), numSamples = buffer.getNumSamples();
        for (int ch = numIn; ch < getTotalNumOutputChannels(); ++ch) buffer.clear (ch, 0, numSamples);

        const int newChannel = juce::jlimit (1, 16, (int) pChannel->load());
        if (newChannel != channel || pActive->load() < 0.5f) endNote();
        channel = newChannel;
        if (pActive->load() < 0.5f || numIn == 0 || ! detector.isPrepared()) return;

        v2m::Settings s;
        s.root            = (int) pKey->load();
        s.scale           = (int) pScale->load();
        s.octave          = (int) pOctave->load();
        s.gateDb          = pGate->load();
        s.responseMs      = pResponse->load();
        s.velocity        = (int) pVelocity->load();
        s.dynamicVelocity = pDynamic->load() > 0.5f;
        s.retrigger       = pRetrig->load() > 0.5f;

        auto on  = [this] (int note, int vel) { send (juce::MidiMessage::noteOn  (channel, note, (juce::uint8) vel)); };
        auto off = [this] (int note)          { send (juce::MidiMessage::noteOff (channel, note)); };

        const float gain = 1.0f / (float) numIn;
        v2m::Hop hop;
        for (int i = 0; i < numSamples; ++i)
        {
            float mono = 0.0f;
            for (int ch = 0; ch < numIn; ++ch) mono += buffer.getReadPointer (ch)[i];
            if (detector.push (mono * gain, hop))
                tracker.feed (hop, s, on, off);
        }
    }

    void processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
    {
        endNote();
        AudioProcessor::processBlockBypassed (buffer, midi);
    }

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
    bool hasEditor() const override                     { return true; }

    const juce::String getName() const override         { return "Voice to MIDI"; }
    bool acceptsMidi() const override                   { return false; }
    bool producesMidi() const override                  { return false; }
    bool isMidiEffect() const override                  { return false; }
    double getTailLengthSeconds() const override        { return 0.0; }

    int getNumPrograms() override                       { return 1; }
    int getCurrentProgram() override                    { return 0; }
    void setCurrentProgram (int) override               {}
    const juce::String getProgramName (int) override    { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override
    {
        if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, destData);
    }

    void setStateInformation (const void* data, int sizeInBytes) override
    {
        if (auto xml = getXmlFromBinary (data, sizeInBytes))
            if (xml->hasTagName (apvts.state.getType()))
                apvts.replaceState (juce::ValueTree::fromXml (*xml));
    }

private:
    void send (const juce::MidiMessage& m)
    {
        if (virtualOut != nullptr) virtualOut->sendMessageNow (m);
    }

    void endNote()
    {
        tracker.reset ([this] (int note) { send (juce::MidiMessage::noteOff (channel, note)); });
    }

    juce::AudioProcessorValueTreeState apvts;
    std::atomic<float>* pKey = nullptr, *pScale = nullptr, *pOctave = nullptr, *pChannel = nullptr, *pGate = nullptr,
                      * pResponse = nullptr, *pVelocity = nullptr, *pDynamic = nullptr, *pRetrig = nullptr, *pActive = nullptr;

    v2m::PitchDetector detector;
    v2m::NoteTracker tracker;
    std::unique_ptr<juce::MidiOutput> virtualOut;
    int channel = 1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoiceToMidiProcessor)
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new VoiceToMidiProcessor(); }
