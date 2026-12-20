#pragma once
#include "AudioAnalyzer.h"

class GravityProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    GravityProcessor();
    ~GravityProcessor() override;

    // ---- AudioProcessor ----
    void prepareToPlay (double sampleRate, int blockSize) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "GRAVITY"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- API para el editor (hilo de mensajes) ----
    void loadFile (const juce::File& f);
    void selectCategory (int c);
    void selectHit (int idx);
    int getCategory() const noexcept { return category; }
    int getHitIndex() const noexcept { return hitIndex; }
    int getHitCount (int cat) const;
    float getClean() const;                     // 0..1
    void setClean (float v01);
    void triggerPreview() { previewRequest = true; }
    const juce::AudioBuffer<float>* getClip() const noexcept { return live.load(); }
    gravity::ClipInfo getClipInfo() const noexcept { return clipInfo; }
    double getClipSampleRate() const noexcept { return clipRate; }
    int getClipRevision() const noexcept { return clipRevision; }
    juce::File exportCurrentClip() const;       // escribe un WAV de 24 bits en la carpeta temporal
    void updateClip (bool force = false);

    gravity::AudioAnalyzer analyzer;
    juce::AudioProcessorValueTreeState apvts;
    bool dark = true;
    juce::String filePath;

private:
    void timerCallback() override;
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();

    int category = 0, hitIndex = 0;
    int clipSongVersion = -1, lastVersion = -1, lastCat = -1, lastIdx = -1, clipRevision = 0;
    float lastClean = -1.0f;
    bool autoSelected = false;

    // reproduccion previa: sin reservas ni bloqueos en processBlock
    std::unique_ptr<juce::AudioBuffer<float>> ring[8];
    int ringPos = 0;
    std::atomic<const juce::AudioBuffer<float>*> live { nullptr };
    std::atomic<bool> previewRequest { false };
    gravity::ClipInfo clipInfo;
    double clipRate = 44100.0, hostRate = 44100.0;
    // estado del hilo de audio
    const juce::AudioBuffer<float>* playingClip = nullptr;
    double playPos = 0.0;
    bool playing = false;
    std::atomic<float>* cleanParam = nullptr;
    juce::String songName;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GravityProcessor)
};
