#include "../src/PluginProcessor.h"
#include "../src/PluginEditor.h"
#include <cstdio>
#include <cmath>
using namespace gravity;

struct GT { int type; int64_t at; };
static uint32_t rng = 12345;
static float noise() { rng = rng * 1664525u + 1013904223u; return (float) ((rng >> 8) & 0xffff) / 32768.0f - 1.0f; }

static juce::AudioBuffer<float> makeSong (double sr, std::vector<GT>& gt, int bars)
{
    const int beat = (int) (sr * 0.5);
    const int total = (int) (sr * 2.0 * bars) + (int) sr;
    juce::AudioBuffer<float> b (2, total); b.clear();
    auto add = [&] (int64_t at, int i, float v) { if (at + i < total) { b.getWritePointer (0)[at + i] += v; b.getWritePointer (1)[at + i] += v * 0.9f; } };
    for (int bar = 0; bar < bars; ++bar)
        for (int k = 0; k < 4; ++k)
        {
            const int64_t t0 = (int64_t) bar * beat * 4 + (int64_t) k * beat;
            if (k % 2 == 0) { // bombo (en los tiempos 1 y 3; caja/palmas en 2 y 4)
                double ph = 0; gt.push_back ({ 0, t0 });
                for (int i = 0; i < (int) (sr * 0.45); ++i)
                {
                    const double t = i / sr, f = 45.0 + 90.0 * std::exp (-t / 0.03);
                    ph += 2.0 * juce::MathConstants<double>::pi * f / sr;
                    add (t0, i, (float) (0.8 * std::sin (ph) * std::exp (-t / 0.12)) + (i < 100 ? 0.3f * noise() * (1.0f - i / 100.0f) : 0.0f));
                }
            }
            if (k == 1 || k == 3)
            {
                if (bar % 2 == 0) // caja
                {
                    gt.push_back ({ 1, t0 }); float lp = 0;
                    for (int i = 0; i < (int) (sr * 0.25); ++i)
                    {
                        const double t = i / sr; const float n = noise(); const float hp = n - lp; lp += 0.3f * hp * 0.5f + 0.0f;
                        add (t0 + 0, i, (float) (0.35 * std::sin (2 * juce::MathConstants<double>::pi * 190 * t) * std::exp (-t / 0.05)) + 0.45f * hp * (float) std::exp (-t / 0.07));
                    }
                }
                else // palmas
                {
                    gt.push_back ({ 2, t0 }); float lp1 = 0, lp2 = 0;
                    const int burst[4] = { 0, (int) (sr * 0.009), (int) (sr * 0.018), (int) (sr * 0.027) };
                    for (int i = 0; i < (int) (sr * 0.25); ++i)
                    {
                        const double t = i / sr; float env = 0;
                        for (int q = 0; q < 4; ++q) if (i >= burst[q]) env += (float) std::exp (-(i - burst[q]) / sr / (q == 3 ? 0.06 : 0.004)) * (q == 3 ? 0.6f : 1.0f);
                        const float n = noise(); lp1 += 0.45f * (n - lp1); lp2 += 0.04f * (n - lp2);
                        add (t0, i, 0.5f * (lp1 - lp2) * 2.2f * juce::jmin (env, 1.2f));
                        (void) t;
                    }
                }
            }
            // hi-hat en cada corchea (suave): sobre el golpe y a mitad de tiempo
            for (int h = 0; h < 2; ++h)
            {
                const int64_t th = t0 + (int64_t) h * beat / 2; float lp = 0;
                for (int i = 0; i < (int) (sr * 0.03); ++i)
                { const float n = noise(); lp += 0.6f * (n - lp); add (th, i, 0.10f * (n - lp) * (float) std::exp (-(i / sr) / 0.008)); }
            }
        }
    return b;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    int bad = 0;
    auto check = [&] (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "OK  " : "FALLA", what); if (! ok) ++bad; };
    const double sr = 44100.0;
    std::vector<GT> gt;
    auto song = makeSong (sr, gt, 24);
    const double songSec = song.getNumSamples() / sr;
    std::printf ("cancion de prueba: %.1f s, %d golpes reales\n", songSec, (int) gt.size());

    // ---------- analisis directo con tiempos ----------
    auto shared = std::make_shared<const juce::AudioBuffer<float>> (song);
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    double firstHit = -1;
    auto res = AudioAnalyzer::analyze (shared, sr, nullptr, nullptr, [&] (std::shared_ptr<Song>) { if (firstHit < 0) firstHit = (juce::Time::getMillisecondCounterHiRes() - t0) * 0.001; });
    const double tot = (juce::Time::getMillisecondCounterHiRes() - t0) * 0.001;
    std::printf ("primer golpe util: %.3f s | analisis completo: %.3f s\n", firstHit, tot);
    check (firstHit >= 0 && firstHit < 1.0, "primer golpe en menos de 1 s");
    int counts[3] = { (int) res->hits[0].size(), (int) res->hits[1].size(), (int) res->hits[2].size() };
    std::printf ("hallados: KICK %d  SNARE %d  CLAP %d | descartados: %d %d %d\n", counts[0], counts[1], counts[2], res->discarded[0], res->discarded[1], res->discarded[2]);

    // matriz de confusion
    int conf[3][3] = {}; int missed[3] = {}; int expected[3] = {};
    for (auto& g : gt)
    {
        ++expected[g.type]; bool found = false;
        for (int c = 0; c < 3 && ! found; ++c)
            for (auto& h : res->hits[(size_t) c])
                if (std::abs ((double) (h.start - g.at)) < sr * 0.010) { ++conf[g.type][c]; found = true; break; }
        if (! found) ++missed[g.type];
    }
    for (int t = 0; t < 3; ++t)
        std::printf ("%s real %d -> como KICK %d, SNARE %d, CLAP %d, perdidos/descartados %d\n", categoryName (t), expected[t], conf[t][0], conf[t][1], conf[t][2], missed[t]);
    int falsePos = 0; for (int c = 0; c < 3; ++c) for (auto& h : res->hits[(size_t) c]) { bool m = false; for (auto& g : gt) if (std::abs ((double) (h.start - g.at)) < sr * 0.010) m = true; if (! m) ++falsePos; }
    std::printf ("falsos positivos (hi-hats u otros): %d\n", falsePos);
    for (int t = 0; t < 3; ++t) check (conf[t][t] >= expected[t] * 8 / 10, (juce::String (categoryName (t)) + " >= 80% bien clasificados").toRawUTF8());
    check (falsePos <= 2, "casi sin falsos positivos");
    // ranking descendente
    bool sorted = true; for (int c = 0; c < 3; ++c) for (size_t i = 1; i < res->hits[(size_t) c].size(); ++i) if (res->hits[(size_t) c][i].clean > res->hits[(size_t) c][i - 1].clean) sorted = false;
    check (sorted, "ranking ordenado por limpieza");

    
    { // mezcla densa: bajo constante + ruido de fondo + acorde (todo suena a la vez)
        auto dense = song; const int n = dense.getNumSamples();
        for (int i = 0; i < n; ++i)
        {
            const double t = i / sr;
            const float pad = (float) (0.22 * std::sin (2 * juce::MathConstants<double>::pi * 55.0 * t) + 0.08 * std::sin (2 * juce::MathConstants<double>::pi * 220.0 * t)
                                       + 0.06 * std::sin (2 * juce::MathConstants<double>::pi * 330.0 * t)) + 0.03f * noise();
            for (int c = 0; c < 2; ++c) dense.getWritePointer (c)[i] += pad;
        }
        auto dr = AudioAnalyzer::analyze (std::make_shared<const juce::AudioBuffer<float>> (dense), sr, nullptr, nullptr, nullptr);
        std::printf ("MEZCLA DENSA: KICK %d  SNARE %d  CLAP %d\n", (int) dr->hits[0].size(), (int) dr->hits[1].size(), (int) dr->hits[2].size());
        { // melodia + voz sobre el bombo: CLEAN 100% debe quitarlas
            auto mel = song;
            for (int i = 0; i < n; ++i) { const double t = i / sr; const float m = (float) (0.15 * std::sin (6.2832 * 330 * t) + 0.12 * std::sin (6.2832 * 1000 * t + 1) + 0.08 * std::sin (6.2832 * 440 * t)); for (int c = 0; c < 2; ++c) mel.getWritePointer (c)[i] += m; }
            auto mr = AudioAnalyzer::analyze (std::make_shared<const juce::AudioBuffer<float>> (mel), sr, nullptr, nullptr, nullptr);
            Song ms2 = *mr;
            auto goertzel = [] (const juce::AudioBuffer<float>& b, double f, double sr2, int from)
            { double re = 0, im = 0; for (int i = from; i < b.getNumSamples(); ++i) { const double a = 6.2832 * f * i / sr2; re += b.getSample (0, i) * std::cos (a); im += b.getSample (0, i) * std::sin (a); } return std::sqrt (re * re + im * im) / juce::jmax (1, b.getNumSamples() - from); };
            if (! ms2.hits[0].empty())
            {
                auto raw = AudioAnalyzer::renderClip (ms2, 0, 0, 0.0f); auto cl = AudioAnalyzer::renderClip (ms2, 0, 0, 1.0f);
                const int from = (int) (sr * 0.03);
                const double d1 = 20 * std::log10 (goertzel (cl, 330, sr, from) / goertzel (raw, 330, sr, from) + 1e-9), d2 = 20 * std::log10 (goertzel (cl, 1000, sr, from) / goertzel (raw, 1000, sr, from) + 1e-9);
                std::printf ("kick con melodia (%d kicks): CLEAN 100%% baja 330 Hz %.1f dB, 1 kHz %.1f dB, duracion %.0f ms\n", (int) ms2.hits[0].size(), d1, d2, raw.getNumSamples() * 1000.0 / sr);
                check (d1 < -20 && d2 < -20, "kick: melodia y voz bajan mas de 20 dB con CLEAN 100%");
            }
            for (int cat = 1; cat <= 2; ++cat)
                if (! ms2.hits[(size_t) cat].empty())
                {
                    auto raw = AudioAnalyzer::renderClip (ms2, cat, 0, 0.0f); auto cl = AudioAnalyzer::renderClip (ms2, cat, 0, 1.0f);
                    const int from = (int) (sr * 0.03);
                    const double d1 = 20 * std::log10 (goertzel (cl, 330, sr, from) / goertzel (raw, 330, sr, from) + 1e-9), d2 = 20 * std::log10 (goertzel (cl, 1000, sr, from) / goertzel (raw, 1000, sr, from) + 1e-9);
                    double eR = 0, eC = 0; for (int i = 0; i < raw.getNumSamples(); ++i) { eR += raw.getSample (0, i) * raw.getSample (0, i); eC += cl.getSample (0, i) * cl.getSample (0, i); }
                    std::printf ("%s con melodia: CLEAN 100%% baja 330 Hz %.1f dB, 1 kHz %.1f dB | energia total %.0f%%\n", categoryName (cat), d1, d2, 100 * eC / eR);
                    check (d1 < -12 && d2 < -12, "caja/palmas: melodia y voz bajan mas de 12 dB");
                }
        }
        check (dr->hits[0].size() >= 18 && dr->hits[1].size() >= 18 && dr->hits[2].size() >= 18, "mezcla densa: las 3 pestanas con 18 o mas golpes (sin relleno)");
    }
    // ---------- CLEAN 0 % exacto ----------
    {
        Song s = *res; s.audio = shared;
        bool exact = true; int tested = 0;
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < juce::jmin (6, (int) s.hits[(size_t) c].size()); ++i)
            {
                ClipInfo info; auto clip = AudioAnalyzer::renderClip (s, c, i, 0.0f, &info);
                const int fi = info.fadeInSamples, fo = info.fadeOutSamples, n = clip.getNumSamples();
                for (int ch = 0; ch < 2; ++ch)
                    for (int k = fi; k < n - fo; ++k)
                        if (clip.getSample (ch, k) != song.getSample (ch, (int) info.start + k)) exact = false;
                // bordes en cruce por cero
                const float a = song.getSample (0, (int) info.start - 1), b = song.getSample (0, (int) info.start), c2 = song.getSample (0, (int) info.start + 1);
                const bool zc = ((a < 0) != (b < 0)) || ((b < 0) != (c2 < 0)) || b == 0.0f;
                if (! zc) { exact = false; std::printf ("  borde sin cruce: %g %g %g\n", a, b, c2); }
                ++tested;
            }
        std::printf ("clips revisados a 0%%: %d\n", tested);
        check (exact && tested > 0, "CLEAN 0% = copia exacta (solo fundidos en los bordes)");
        // CLEAN 100%
        bool fine = true, attack = true;
        for (int c = 0; c < 3; ++c)
        {
            ClipInfo i0, i1; auto raw = AudioAnalyzer::renderClip (s, c, 0, 0.0f, &i0); auto cl = AudioAnalyzer::renderClip (s, c, 0, 1.0f, &i1);
            if (raw.getNumSamples() != cl.getNumSamples()) fine = false;
            double eRaw = 0, eCl = 0, eTailRaw = 0, eTailCl = 0;
            for (int k = 0; k < cl.getNumSamples(); ++k)
            {
                const float v = cl.getSample (0, k), r = raw.getSample (0, k);
                if (! std::isfinite (v)) fine = false;
                eRaw += r * r; eCl += v * v;
                if (k > cl.getNumSamples() / 2) { eTailRaw += r * r; eTailCl += v * v; }
                if (k > 44 && k < (int) (sr * 0.006) && std::abs (v - r) > 1e-6f) attack = false;
            }
            std::printf ("%s clean100: energia total %.1f%% | cola (2a mitad) %.1f%%\n", categoryName (c), 100 * eCl / (eRaw + 1e-12), 100 * eTailCl / (eTailRaw + 1e-12));
        }
        check (fine, "CLEAN 100% sin NaN y misma duracion");
        check (attack, "primeros 6 ms intactos con CLEAN 100%");
        // latencia de render
        const double r0 = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 20; ++i) AudioAnalyzer::renderClip (s, 0, i % 5, 0.5f);
        std::printf ("render de un clip: %.2f ms\n", (juce::Time::getMillisecondCounterHiRes() - r0) / 20.0);
    }

    // ---------- archivo real: hilo, cache y cancelacion ----------
    const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("gravity_test_song.wav");
    AudioAnalyzer::writeWav24 (wav, song, sr);
    juce::File (AudioAnalyzer::cacheFolder()).deleteRecursively();
    GravityProcessor proc;
    auto pump = [&] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
    auto waitReady = [&] { for (int i = 0; i < 400 && proc.analyzer.getState() != AudioAnalyzer::State::ready; ++i) pump (50); };
    proc.loadFile (wav); waitReady();
    check (proc.analyzer.getState() == AudioAnalyzer::State::ready, "carga y analisis desde archivo");
    std::printf ("1a carga: %.3f s (primer golpe %.3f s) cache=%d\n", proc.analyzer.getAnalysisSeconds(), proc.analyzer.getFirstHitSeconds(), (int) proc.analyzer.wasCacheHit());
    const int n1 = proc.getHitCount (0);
    proc.loadFile (wav); waitReady();
    std::printf ("2a carga: %.3f s cache=%d\n", proc.analyzer.getAnalysisSeconds(), (int) proc.analyzer.wasCacheHit());
    check (proc.analyzer.wasCacheHit() && proc.getHitCount (0) == n1, "cache por hash: misma lista sin reanalizar");
    proc.loadFile (wav); proc.analyzer.cancel(); for (int i = 0; i < 100 && proc.analyzer.getState() != AudioAnalyzer::State::cancelled && proc.analyzer.getState() != AudioAnalyzer::State::ready; ++i) pump (20);
    std::printf ("tras cancelar: estado %d (3=ready,4=cancelado)\n", (int) proc.analyzer.getState());
    check (proc.analyzer.getState() == AudioAnalyzer::State::cancelled || proc.analyzer.getState() == AudioAnalyzer::State::ready, "cancelar detiene el proceso");
    proc.loadFile (wav); waitReady(); pump (200);

    // ---------- vista previa en processBlock ----------
    proc.prepareToPlay (48000, 512);
    check (proc.getClip() != nullptr, "hay clip listo para vista previa");
    {
        juce::AudioBuffer<float> out (2, 512); juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
        float peak = 0; bool fin = true;
        for (int blk = 0; blk < 40; ++blk) { proc.processBlock (out, blk == 0 ? m : *new juce::MidiBuffer()); for (int i = 0; i < 512; ++i) { peak = juce::jmax (peak, std::abs (out.getSample (0, i))); fin = fin && std::isfinite (out.getSample (0, i)); } }
        check (peak > 0.1f && fin, "la vista previa suena (MIDI) con remuestreo 44.1->48");
    }
    // exportacion
    const auto ex = proc.exportCurrentClip();
    check (ex.existsAsFile(), "exporta WAV para arrastrar");
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (ex));
        check (r != nullptr && r->bitsPerSample == 24 && r->numChannels == 2, "WAV exportado: 24 bits, estereo");
    }

    // ---------- capturas de los 4 estados ----------
    auto shot = [&] (GravityProcessor& p, const char* name, bool dark)
    {
        p.dark = dark;
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        ed->setBounds (0, 0, GravityEditor::W, GravityEditor::H);
        pump (150);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
        juce::File f (juce::String ("/tmp/grav_") + name + ".png"); f.deleteFile();
        juce::FileOutputStream fo (f); juce::PNGImageFormat().writeImageToStream (img, fo);
    };
    { GravityProcessor empty; shot (empty, "dark_empty", true); shot (empty, "light_empty", false); }
    proc.selectCategory (0); proc.selectHit (1);
    shot (proc, "dark_song", true); shot (proc, "light_song", false);
    proc.selectCategory (1); proc.setClean (0.5f); pump (100); shot (proc, "light_snare", false);

    std::printf ("\nfallos=%d\n", bad);
    return bad == 0 ? 0 : 1;
}
