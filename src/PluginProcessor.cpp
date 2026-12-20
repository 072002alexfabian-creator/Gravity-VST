#include "PluginProcessor.h"
#include "PluginEditor.h"

juce::AudioProcessorValueTreeState::ParameterLayout GravityProcessor::layout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "clean", 1 }, "CLEAN",
                                                        juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 100.0f));
    return l;
}

GravityProcessor::GravityProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "GRAVITY", layout())
{
    cleanParam = apvts.getRawParameterValue ("clean");
    startTimerHz (20);
}

GravityProcessor::~GravityProcessor() { stopTimer(); analyzer.cancel(); }

void GravityProcessor::prepareToPlay (double sr, int) { hostRate = sr; playing = false; }

juce::AudioProcessorEditor* GravityProcessor::createEditor() { return new GravityEditor (*this); }

float GravityProcessor::getClean() const { return juce::jlimit (0.0f, 1.0f, cleanParam->load() / 100.0f); }
void GravityProcessor::setClean (float v01)
{
    if (auto* p = apvts.getParameter ("clean"))
        p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, v01));
}

int GravityProcessor::getHitCount (int cat) const
{
    auto s = analyzer.getSong();
    return s != nullptr ? (int) s->hits[(size_t) juce::jlimit (0, 2, cat)].size() : 0;
}

void GravityProcessor::loadFile (const juce::File& f)
{
    filePath = f.getFullPathName();
    hitIndex = 0; autoSelected = false;
    live = nullptr;
    analyzer.load (f);
}

void GravityProcessor::selectCategory (int c) { category = juce::jlimit (0, 2, c); hitIndex = 0; updateClip(); }
void GravityProcessor::selectHit (int idx)
{
    const int n = getHitCount (category);
    if (n > 0) hitIndex = juce::jlimit (0, n - 1, idx);
    updateClip();
}

void GravityProcessor::timerCallback()
{
    const int v = analyzer.getVersion();
    if (v != lastVersion)
    {
        lastVersion = v;
        auto s = analyzer.getSong();
        if (s == nullptr) live = nullptr;
        else
        {
            // primera categoria con golpes, en cuanto aparece el primer golpe util
            if (! autoSelected && getHitCount (category) == 0)
                for (int c = 0; c < 3; ++c) if (getHitCount (c) > 0) { category = c; hitIndex = 0; break; }
            if (getHitCount (category) > 0) autoSelected = true;
            if (s->complete && hitIndex >= getHitCount (category)) hitIndex = 0;
        }
    }
    updateClip();
}

void GravityProcessor::updateClip (bool force)
{
    auto s = analyzer.getSong();
    const int n = s != nullptr ? (int) s->hits[(size_t) category].size() : 0;
    if (n == 0) { if (live.load() != nullptr) { live = nullptr; ++clipRevision; } lastIdx = -1; return; }
    hitIndex = juce::jlimit (0, n - 1, hitIndex);
    const float clean = std::round (getClean() * 100.0f) / 100.0f;
    if (! force && lastCat == category && lastIdx == hitIndex && lastClean == clean
        && live.load() != nullptr && clipSongVersion == analyzer.getVersion())
        return;
    lastCat = category; lastIdx = hitIndex; lastClean = clean; clipSongVersion = analyzer.getVersion();
    gravity::ClipInfo info;
    auto buf = gravity::AudioAnalyzer::renderClip (*s, category, hitIndex, clean, &info);
    if (buf.getNumSamples() == 0) return;
    songName = s->name; clipRate = s->sampleRate; clipInfo = info;
    ringPos = (ringPos + 1) % 8;
    ring[ringPos] = std::make_unique<juce::AudioBuffer<float>> (std::move (buf));
    live = ring[ringPos].get();
    ++clipRevision;
}

juce::File GravityProcessor::exportCurrentClip() const
{
    auto* clip = live.load();
    if (clip == nullptr) return {};
    auto clean = [] (juce::String s) { return s.retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-").substring (0, 40); };
    const auto name = clean (songName.replaceCharacter (' ', '_')) + "_" + gravity::categoryName (category) + "_" + juce::String (hitIndex + 1)
                      + "_clean" + juce::String ((int) std::round (getClean() * 100.0f)) + ".wav";
    auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Gravity").getChildFile (name);
    return gravity::AudioAnalyzer::writeWav24 (f, *clip, clipRate) ? f : juce::File();
}

void GravityProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    for (const auto m : midi)
        if (m.getMessage().isNoteOn()) previewRequest = true;

    const auto* clip = live.load();
    if (clip != playingClip) { playingClip = clip; playing = false; }
    if (previewRequest.exchange (false) && clip != nullptr) { playing = true; playPos = 0.0; }
    if (! playing || clip == nullptr) return;

    const int n = buffer.getNumSamples(), len = clip->getNumSamples(), nc = clip->getNumChannels();
    const double step = clipRate / hostRate;
    for (int i = 0; i < n; ++i)
    {
        const int i0 = (int) playPos;
        if (i0 >= len - 1) { playing = false; break; }
        const float fr = (float) (playPos - i0);
        for (int c = 0; c < buffer.getNumChannels(); ++c)
        {
            const int sc = juce::jmin (c, nc - 1);
            const float* d = clip->getReadPointer (sc);
            buffer.getWritePointer (c)[i] = d[i0] + (d[i0 + 1] - d[i0]) * fr;
        }
        playPos += step;
    }
}

void GravityProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("path", filePath, nullptr);
    state.setProperty ("cat", category, nullptr);
    state.setProperty ("idx", hitIndex, nullptr);
    state.setProperty ("dark", dark, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void GravityProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        auto state = juce::ValueTree::fromXml (*xml);
        if (! state.isValid()) return;
        apvts.replaceState (state);
        category = juce::jlimit (0, 2, (int) state.getProperty ("cat", 0));
        hitIndex = juce::jmax (0, (int) state.getProperty ("idx", 0));
        dark = (bool) state.getProperty ("dark", true);
        const juce::String path = state.getProperty ("path", "").toString();
        if (path.isNotEmpty() && juce::File (path).existsAsFile() && path != filePath)
        {
            filePath = path;
            autoSelected = true;     // respeta el golpe guardado
            analyzer.load (juce::File (path));
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new GravityProcessor(); }
