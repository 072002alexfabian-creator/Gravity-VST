#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace gravity
{
enum Category { Kick = 0, Snare = 1, Clap = 2, numCategories = 3 };
const char* categoryName (int c);

// Un golpe encontrado en la cancion (posiciones en muestras del original).
struct Hit
{
    int64_t start = 0;
    int64_t end = 0;      // fin natural (ya recortado si el siguiente golpe pisa)
    float clean = 0.0f;   // 0..1  limpieza de transitorio (sirve para el ranking)
    float peak = 0.0f;
};

// Resultado del analisis. El audio original (estereo) nunca se modifica.
struct Song
{
    std::shared_ptr<const juce::AudioBuffer<float>> audio;
    double sampleRate = 44100.0;
    juce::String name, hash;
    std::array<std::vector<Hit>, numCategories> hits;   // ordenados: el mas limpio primero
    std::array<int, numCategories> discarded { { 0, 0, 0 } };   // contaminados que se descartaron
    bool complete = false;
};

struct ClipInfo
{
    int64_t start = 0, end = 0;       // ya ajustados a cruce por cero
    double durationMs = 0.0;
    int fadeInSamples = 0, fadeOutSamples = 0;
};

class AudioAnalyzer : private juce::Thread
{
public:
    enum class State { idle, decoding, analyzing, ready, cancelled, failed };

    AudioAnalyzer();
    ~AudioAnalyzer() override;

    void load (const juce::File& file);                 // asincrono, cancela lo anterior
    void loadBuffer (juce::AudioBuffer<float> audio, double sampleRate, const juce::String& name);
    void cancel();

    State getState() const noexcept          { return state.load(); }
    float getProgress() const noexcept       { return progress.load(); }
    int getVersion() const noexcept          { return version.load(); }
    bool wasCacheHit() const noexcept        { return cacheHit.load(); }
    double getAnalysisSeconds() const noexcept { return analysisSeconds.load(); }
    double getFirstHitSeconds() const noexcept { return firstHitSeconds.load(); }
    juce::String getError() const;
    std::shared_ptr<const Song> getSong() const;

    // Estado REAL del motor neuronal (Demucs / ONNX). Esta version no lo incluye.
    static bool neuralEngineLoaded() noexcept { return false; }

    // ---- funciones puras (se usan en el editor y en las pruebas) ----
    static std::shared_ptr<Song> analyze (std::shared_ptr<const juce::AudioBuffer<float>> audio, double sr,
                                          const std::atomic<bool>* cancelFlag, std::atomic<float>* progress,
                                          const std::function<void (std::shared_ptr<Song>)>& partial);
    // CLEAN 0..1.  0 = recorte exacto del original (solo bordes en cruce por cero + fundidos).
    static juce::AudioBuffer<float> renderClip (const Song& song, int category, int index, float clean01,
                                                ClipInfo* info = nullptr);
    static bool writeWav24 (const juce::File& file, const juce::AudioBuffer<float>& b, double sr);
    static juce::File cacheFolder();

private:
    void run() override;
    void publish (std::shared_ptr<Song> s);

    juce::CriticalSection lock;
    std::shared_ptr<const Song> song;
    juce::String errorText;
    juce::File pendingFile;
    juce::String pendingName;
    std::shared_ptr<const juce::AudioBuffer<float>> pendingBuffer;
    double pendingRate = 44100.0;
    std::atomic<bool> cancelFlag { false };
    std::atomic<State> state { State::idle };
    std::atomic<float> progress { 0.0f };
    std::atomic<int> version { 0 };
    std::atomic<bool> cacheHit { false };
    std::atomic<double> analysisSeconds { 0.0 }, firstHitSeconds { 0.0 };
};
} // namespace gravity
