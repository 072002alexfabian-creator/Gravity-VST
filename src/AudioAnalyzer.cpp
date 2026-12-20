#include "AudioAnalyzer.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

namespace gravity
{
const char* categoryName (int c) { static const char* n[] = { "KICK", "SNARE", "CLAP" }; return n[juce::jlimit (0, 2, c)]; }

namespace
{
constexpr int kOrder = 10;               // FFT de 1024 puntos
constexpr int kN = 1 << kOrder;
constexpr int kHop = 256;
constexpr uint32_t kCacheMagic = 0x47525631;   // "GRV1"
constexpr int kCacheVersion = 3;

// Huella del archivo (FNV-1a de 64 bits sobre todo el contenido + tamano)
juce::String fileHash (const juce::File& f)
{
    juce::FileInputStream in (f);
    if (! in.openedOk()) return {};
    uint64_t h = 1469598103934665603ull;
    std::vector<char> buf (1 << 20);
    for (;;)
    {
        const int n = in.read (buf.data(), (int) buf.size());
        if (n <= 0) break;
        for (int i = 0; i < n; ++i) { h ^= (uint8_t) buf[(size_t) i]; h *= 1099511628211ull; }
    }
    return juce::String::toHexString ((juce::int64) h) + juce::String::toHexString (f.getSize());
}

float smooth (float a, float b, float x)
{
    const float t = juce::jlimit (0.0f, 1.0f, (x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    float process (float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() noexcept { z1 = z2 = 0; }
    static Biquad make (bool high, double fc, double sr, double q)
    {
        fc = juce::jlimit (5.0, sr * 0.45, fc);
        const double w = 2.0 * juce::MathConstants<double>::pi * fc / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q);
        const double a0 = 1.0 + al;
        Biquad f;
        const double k = high ? (1.0 + c) : (1.0 - c);
        f.b0 = (float) (k / 2.0 / a0);
        f.b1 = (float) ((high ? -k : k) / a0);
        f.b2 = f.b0;
        f.a1 = (float) (-2.0 * c / a0);
        f.a2 = (float) ((1.0 - al) / a0);
        return f;
    }
};

// Filtro de 4º orden (dos biquads Butterworth)
struct Filter4
{
    Biquad s[2];
    Filter4() = default;
    Filter4 (bool high, double fc, double sr) { s[0] = Biquad::make (high, fc, sr, 0.5412); s[1] = Biquad::make (high, fc, sr, 1.3066); }
    float process (float x) noexcept { return s[1].process (s[0].process (x)); }
};

enum Band { bTotal = 0, bSub, bKick, bSnBody, bMid, bHigh, numBands };

struct Candidate { int64_t start = 0; float peak = 0; };

struct Verdict
{
    int cat = -1;
    float score[3] { 0, 0, 0 };
    float clean = 0, peak = 0;
    int64_t end = 0;
    bool contaminated = false;
    bool noise = false;     // no parece bombo/caja/palmas
};

// ---------------------------------------------------------------------------------
class Evaluator
{
public:
    explicit Evaluator (double sampleRate) : sr (sampleRate) {}

    Verdict run (const float* x, int64_t total, const Candidate& c, const Candidate* next)
    {
        Verdict v;
        const int64_t w0 = std::max<int64_t> (0, c.start - ms (50));
        const int64_t w1 = std::min<int64_t> (total, c.start + ms (420));
        const int n = (int) (w1 - w0);
        if (n < ms (30)) { v.noise = true; return v; }
        off = (int) (c.start - w0);
        len = n;

        Filter4 f[numBands];
        f[bSub] = Filter4 (false, 40, sr);
        Filter4 kickHp (true, 40, sr), kickLp (false, 120, sr), snHp (true, 150, sr), snLp (false, 260, sr),
                midHp (true, 1000, sr), midLp (false, 5000, sr), hiHp (true, 3000, sr);
        for (auto& c2 : cum) c2.assign ((size_t) n + 1, 0.0);
        mid.assign ((size_t) n, 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const float s = x[w0 + i];
            const float y[numBands] = { s, f[bSub].process (s), kickLp.process (kickHp.process (s)),
                                        snLp.process (snHp.process (s)), midLp.process (midHp.process (s)), hiHp.process (s) };
            for (int b = 0; b < numBands; ++b) cum[b][(size_t) i + 1] = cum[b][(size_t) i] + (double) y[b] * y[b];
            mid[(size_t) i] = y[bMid];
        }

        // ---------- rasgos ----------
        const double eT = seg (bTotal, 0, 80) + 1e-12;
        const float lowShare = (float) ((seg (bSub, 0, 80) + seg (bKick, 0, 80)) / eT);
        const float snBodyShare = (float) (seg (bSnBody, 0, 60) / (seg (bTotal, 0, 60) + 1e-12));
        const float hiShare = (float) (seg (bHigh, 0, 100) / (seg (bTotal, 0, 100) + 1e-12));
        const float midShare = (float) (seg (bMid, 0, 100) / (seg (bTotal, 0, 100) + 1e-12));
        const double early = seg (bTotal, 0, 40) / 40.0 + 1e-12;
        const double late = seg (bTotal, 100, 300) / 200.0;
        const float r = (float) std::sqrt (late / early);
        const double lateHi = seg (bHigh, 30, 200) / (seg (bTotal, 30, 200) + 1e-12);
        const double lateLow = (seg (bSub, 40, 200) + seg (bKick, 40, 200)) / (seg (bTotal, 40, 200) + 1e-12);

        // pico y cuando ocurre
        float pk = 0; int pkAt = 0;
        const int a30 = std::min (n, off + (int) ms (30));
        for (int i = off; i < a30; ++i) { const float a = std::abs (x[w0 + i]); if (a > pk) { pk = a; pkAt = i - off; } }
        v.peak = pk;
        const float tPeakMs = (float) pkAt * 1000.0f / (float) sr;

        // microgolpes en 1-5 kHz (aplauso)
        const int micro = countMicroPeaks();

        // ---------- puntuaciones por familia ----------
        const float kickDom = smooth (0.35f, 0.75f, lowShare);
        const float kickDecay = 1.0f - smooth (0.35f, 1.0f, r);
        v.score[Kick] = kickDom * (0.7f + 0.3f * kickDecay) * (1.0f - 0.8f * smooth (0.30f, 0.65f, hiShare));

        const float bodyOk = smooth (0.03f, 0.15f, snBodyShare);
        const float noiseOk = smooth (0.15f, 0.50f, hiShare);
        const float subPen = 1.0f - smooth (0.25f, 0.60f, lowShare);          // penaliza subgrave
        const float sustPen = 1.0f - 0.7f * smooth (0.5f, 1.2f, r);           // penaliza sostenido (bleed)
        v.score[Snare] = std::sqrt (bodyOk * noiseOk) * subPen * sustPen * (1.0f - 0.5f * smooth (2.5f, 4.0f, (float) micro));

        const float microOk = smooth (1.5f, 3.0f, (float) micro);
        v.score[Clap] = std::sqrt (microOk * smooth (0.25f, 0.55f, midShare)) * (1.0f - smooth (0.12f, 0.40f, lowShare));

        int best = 0;
        for (int k = 1; k < 3; ++k) if (v.score[k] > v.score[best]) best = k;
        v.cat = best;
        if (v.score[best] < 0.30f) { v.noise = true; return v; }

        // ---------- final natural del golpe ----------
        static const int maxLen[3] = { 500, 350, 300 };
        const int blocks = (int) (ms (1) > 0 ? ms (1) : 1);
        float peakAll = 0;
        std::vector<float>& bp = blockPeaks;
        bp.clear();
        for (int i = off; i + blocks <= n; i += blocks)
        {
            float m = 0;
            for (int k = 0; k < blocks; ++k) m = std::max (m, std::abs (x[w0 + i + k]));
            bp.push_back (m);
        }
        for (size_t i = 0; i < std::min<size_t> (bp.size(), 40); ++i) peakAll = std::max (peakAll, bp[i]);
        const float floorLvl = peakAll * 0.01f;     // -40 dB
        int endMs = 60;
        for (int i = (int) std::min<size_t> (bp.size(), (size_t) maxLen[best]) - 1; i >= 0; --i)
            if (bp[(size_t) i] > floorLvl) { endMs = i + 2; break; }
        endMs = juce::jlimit (60, maxLen[best], endMs);

        // ---------- contaminacion ----------
        double gapMs = 1e9;
        if (next != nullptr && next->peak >= 0.15f * pk)
            gapMs = (double) (next->start - c.start) * 1000.0 / sr;
        if (gapMs < endMs + 3) endMs = (int) std::max (0.0, gapMs - 3.0);
        v.end = c.start + ms (endMs);
        if (v.end > total) v.end = total;

        const double preMean = seg (bTotal, -25, -2) / 23.0, peakMean = seg (bTotal, 0, 30) / 30.0 + 1e-12;
        const float preRatio = (float) std::sqrt (preMean / peakMean);
        const float preScore = 1.0f - smooth (0.04f, 0.30f, preRatio);
        const float isoScore = smooth (50.0f, 200.0f, (float) std::min (gapMs, 1000.0));
        float bleed = 1.0f;
        if (best == Kick)  bleed = 1.0f - smooth (0.25f, 0.6f, (float) lateHi);
        if (best == Snare) bleed = 1.0f - smooth (0.20f, 0.5f, (float) lateLow);
        if (best == Clap)  bleed = 1.0f - smooth (0.20f, 0.5f, (float) lateLow);
        const float sharp = 1.0f - smooth (5.0f, 25.0f, tPeakMs);

        v.clean = 0.30f * v.score[best] + 0.25f * preScore + 0.20f * isoScore + 0.15f * bleed + 0.10f * sharp;
        v.contaminated = (preScore < 0.25f || isoScore < 0.12f || bleed < 0.2f || endMs < 60 || v.clean < 0.35f);
        return v;
    }

private:
    int64_t ms (double m) const { return (int64_t) (m * sr / 1000.0); }
    double seg (int b, double aMs, double bMs) const
    {
        const int ia = juce::jlimit (0, len, off + (int) (aMs * sr / 1000.0));
        const int ib = juce::jlimit (0, len, off + (int) (bMs * sr / 1000.0));
        return cum[b][(size_t) ib] - cum[b][(size_t) ia];
    }
    int countMicroPeaks()
    {
        // envolvente (media de |x| en ~0.7 ms) de la banda 1-5 kHz, primeros 40 ms
        const int w = std::max (8, (int) ms (0.7));
        const int end = std::min (len, off + (int) ms (40));
        env.clear();
        double acc = 0; float mx = 0;
        for (int i = off; i < end; ++i)
        {
            acc += std::abs (mid[(size_t) i]);
            if (i - off >= w) acc -= std::abs (mid[(size_t) (i - w)]);
            const float e = (float) (acc / w);
            env.push_back (e); mx = std::max (mx, e);
        }
        if (mx <= 0) return 0;
        const int half = (int) ms (1.5), sep = (int) ms (4);
        int count = 0, lastAt = -100000;
        for (int i = half; i + half < (int) env.size(); ++i)
        {
            bool isMax = env[(size_t) i] >= 0.35f * mx;
            for (int k = -half; k <= half && isMax; ++k) if (env[(size_t) (i + k)] > env[(size_t) i]) isMax = false;
            if (isMax && i - lastAt >= sep) { ++count; lastAt = i; }
        }
        return count;
    }

    double sr;
    int off = 0, len = 0;
    std::vector<double> cum[numBands];
    std::vector<float> mid, env, blockPeaks;
};

// ---------------------------------------------------------------------------------
struct SongBuilder
{
    std::array<std::vector<Hit>, numCategories> hits;
    std::array<int, numCategories> discarded { { 0, 0, 0 } };
};

std::shared_ptr<Song> snapshot (const std::shared_ptr<const juce::AudioBuffer<float>>& audio, double sr,
                                const SongBuilder& b, bool complete)
{
    auto s = std::make_shared<Song>();
    s->audio = audio; s->sampleRate = sr; s->hits = b.hits; s->discarded = b.discarded; s->complete = complete;
    for (auto& v : s->hits)
        std::stable_sort (v.begin(), v.end(), [] (const Hit& a, const Hit& c) { return a.clean > c.clean; });
    return s;
}

int64_t refineOnset (const float* m, int64_t total, int64_t frameStart, double sr)
{
    const int64_t a = std::max<int64_t> (0, frameStart - 128), z = std::min<int64_t> (total, frameStart + kN);
    float pk = 0; int64_t at = a;
    for (int64_t i = a; i < z; ++i) { const float v = std::abs (m[i]); if (v > pk) { pk = v; at = i; } }
    if (pk <= 0) return frameStart;
    const int64_t block = std::max<int64_t> (1, (int64_t) (sr * 0.0005));
    const int64_t limit = std::max<int64_t> (0, at - (int64_t) (sr * 0.030));
    int64_t s = at;
    int quiet = 0;                       // bloques seguidos por debajo del umbral (tolera huecos entre microgolpes)
    for (int64_t pos = at; pos - block > limit && quiet < 12; pos -= block)
    {
        float bm = 0;
        for (int64_t k = 0; k < block; ++k) bm = std::max (bm, std::abs (m[pos - block + k]));
        if (bm >= 0.12f * pk) { s = pos - block; quiet = 0; } else ++quiet;
    }
    return s;
}
} // namespace

// ---------------------------------------------------------------------------------
std::shared_ptr<Song> AudioAnalyzer::analyze (std::shared_ptr<const juce::AudioBuffer<float>> audio, double sr,
                                              const std::atomic<bool>* cancelFlag, std::atomic<float>* progress,
                                              const std::function<void (std::shared_ptr<Song>)>& partial)
{
    const int64_t total = audio->getNumSamples();
    // mono SOLO para analizar; el estereo original no se toca
    std::vector<float> mono ((size_t) total);
    {
        const int nc = audio->getNumChannels();
        for (int64_t i = 0; i < total; ++i)
        {
            float s = 0;
            for (int c = 0; c < nc; ++c) s += audio->getSample (c, (int) i);
            mono[(size_t) i] = s / (float) nc;
        }
    }

    juce::dsp::FFT fft (kOrder);
    std::vector<float> win ((size_t) kN), buf ((size_t) kN * 2), prev ((size_t) kN / 2 + 1, 0.0f), flux;
    for (int i = 0; i < kN; ++i) win[(size_t) i] = 0.5f * (1.0f - std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) kN));
    const int64_t numFrames = total >= kN ? (total - kN) / kHop + 1 : 0;
    flux.reserve ((size_t) numFrames);

    std::vector<Candidate> cands;
    SongBuilder built;
    Evaluator evaluator (sr);
    int64_t nextPick = 0; size_t nextEval = 0; float runMax = 0;
    double lastPublish = -1.0;
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    bool changed = false;

    auto pickPeaks = [&] (int64_t limit)
    {
        const int64_t nf = (int64_t) flux.size();
        for (; nextPick < limit; ++nextPick)
        {
            const int64_t i = nextPick;
            runMax = std::max (runMax, flux[(size_t) i]);
            const int64_t lo = std::max<int64_t> (0, i - 4), hi = std::min<int64_t> (nf - 1, i + 4);
            bool isMax = flux[(size_t) i] > 0;
            for (int64_t k = lo; k <= hi && isMax; ++k)
                if (flux[(size_t) k] > flux[(size_t) i] || (k < i && flux[(size_t) k] == flux[(size_t) i])) isMax = false;
            if (! isMax) continue;
            const int64_t ml = std::max<int64_t> (0, i - 43), mh = std::min<int64_t> (nf - 1, i + 43);
            double acc = 0; for (int64_t k = ml; k <= mh; ++k) acc += flux[(size_t) k];
            const float mean = (float) (acc / (double) (mh - ml + 1));
            if (flux[(size_t) i] < 1.5f * mean + 0.04f * runMax) continue;
            Candidate c;
            c.start = refineOnset (mono.data(), total, i * kHop, sr);
            if (! cands.empty() && c.start - cands.back().start < (int64_t) (sr * 0.020)) continue;
            const int64_t pe = std::min<int64_t> (total, c.start + (int64_t) (sr * 0.010));
            for (int64_t k = c.start; k < pe; ++k) c.peak = std::max (c.peak, std::abs (mono[(size_t) k]));
            cands.push_back (c);
        }
    };

    auto evaluateReady = [&] (int64_t readyUntil, bool all)
    {
        const int64_t lookahead = (int64_t) (sr * 0.65);
        while (nextEval < cands.size())
        {
            const auto& c = cands[nextEval];
            if (! all && c.start + lookahead > readyUntil) break;
            const Candidate* nx = nextEval + 1 < cands.size() ? &cands[nextEval + 1] : nullptr;
            const Verdict v = evaluator.run (mono.data(), total, c, nx);
            ++nextEval;
            if (v.noise || v.cat < 0) continue;
            if (v.contaminated) { ++built.discarded[(size_t) v.cat]; continue; }
            Hit h; h.start = c.start; h.end = v.end; h.clean = v.clean; h.peak = v.peak;
            built.hits[(size_t) v.cat].push_back (h);
            changed = true;
        }
    };

    auto maybePublish = [&] (bool force)
    {
        if (! partial || ! changed) return;
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (! force && lastPublish >= 0 && now - lastPublish < 0.25) return;
        lastPublish = now; changed = false;
        partial (snapshot (audio, sr, built, false));
    };

    const int chunkFrames = std::max (64, (int) (sr * 1.0 / kHop));    // ~1 s de audio por tanda
    for (int64_t f = 0; f < numFrames; ++f)
    {
        if (cancelFlag != nullptr && cancelFlag->load()) return nullptr;
        const float* src = mono.data() + f * kHop;
        for (int i = 0; i < kN; ++i) buf[(size_t) i] = src[i] * win[(size_t) i];
        std::fill (buf.begin() + kN, buf.end(), 0.0f);
        fft.performRealOnlyForwardTransform (buf.data(), true);
        float fl = 0;
        for (int k = 1; k < kN / 2; ++k)
        {
            const float mag = std::hypot (buf[(size_t) k * 2], buf[(size_t) k * 2 + 1]) * (4.0f / (float) kN);
            const float c = std::log (1.0f + 100.0f * mag);
            const float d = c - prev[(size_t) k];
            if (d > 0) fl += d;
            prev[(size_t) k] = c;
        }
        flux.push_back (fl);

        const bool last = f == numFrames - 1;
        if (((f + 1) % chunkFrames) == 0 || last)
        {
            pickPeaks (last ? (int64_t) flux.size() : (int64_t) flux.size() - 45);
            evaluateReady (f * kHop + kN, last);
            maybePublish (last || built.hits[0].size() + built.hits[1].size() + built.hits[2].size() <= 2);
            if (progress != nullptr) *progress = 0.25f + 0.75f * (float) f / (float) std::max<int64_t> (1, numFrames);
        }
    }
    pickPeaks ((int64_t) flux.size());
    evaluateReady (total, true);
    (void) t0;
    return snapshot (audio, sr, built, true);
}

// ---------------------------------------------------------------------------------
namespace
{
float monoAt (const juce::AudioBuffer<float>& b, int64_t i)
{
    float s = 0; const int nc = b.getNumChannels();
    for (int c = 0; c < nc; ++c) s += b.getSample (c, (int) i);
    return s / (float) nc;
}

int64_t snapZero (const juce::AudioBuffer<float>& b, int64_t at, int radius)
{
    const int64_t total = b.getNumSamples();
    at = juce::jlimit<int64_t> (0, total - 2, at);
    for (int d = 0; d <= radius; ++d)
        for (int sgn = -1; sgn <= 1; sgn += 2)
        {
            const int64_t i = at + (int64_t) sgn * d;
            if (i < 0 || i + 1 >= total) continue;
            const float a = monoAt (b, i), c = monoAt (b, i + 1);
            if (a == 0.0f) return i;
            if ((a < 0) != (c < 0)) return std::abs (a) <= std::abs (c) ? i : i + 1;
        }
    return at;
}

float stopWeight (int cat, float f)
{
    float s = 0;
    if (cat == Kick)  s = smooth (500.0f, 1500.0f, f);
    if (cat == Snare) s = 1.0f - smooth (55.0f, 110.0f, f);
    if (cat == Clap)  s = 1.0f - smooth (180.0f, 380.0f, f);
    return s;
}

void cleanChannel (float* x, int n, double sr, int cat, float clean, int protectedN)
{
    if (n < 64) return;
    juce::dsp::FFT fft (kOrder);
    const int H = kHop, N = kN;
    std::vector<float> in ((size_t) n + 2 * N, 0.0f), out (in.size(), 0.0f), win ((size_t) N), orig (x, x + n);
    std::copy (x, x + n, in.begin() + N);
    for (int i = 0; i < N; ++i) win[(size_t) i] = std::sqrt (0.5f * (1.0f - std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) N)));

    const int frames = ((int) in.size() - N) / H + 1;
    std::vector<float> spec ((size_t) frames * N * 2);
    float maxMag = 1e-9f;
    for (int f = 0; f < frames; ++f)
    {
        float* d = spec.data() + (size_t) f * N * 2;
        for (int i = 0; i < N; ++i) d[i] = in[(size_t) (f * H + i)] * win[(size_t) i];
        std::fill (d + N, d + 2 * N, 0.0f);
        fft.performRealOnlyForwardTransform (d, true);
        for (int k = 0; k <= N / 2; ++k) maxMag = std::max (maxMag, std::hypot (d[2 * k], d[2 * k + 1]));
    }
    const float thr = clean * 0.04f * maxMag;
    const float resFloor = std::pow (10.0f, -20.0f * clean / 20.0f);
    for (int f = 0; f < frames; ++f)
    {
        float* d = spec.data() + (size_t) f * N * 2;
        const float center = (float) (f * H + N / 2 - N);
        const float tw = smooth ((float) protectedN, (float) protectedN + 512.0f, center);
        for (int k = 0; k <= N / 2; ++k)
        {
            const float freq = (float) k * (float) sr / (float) N;
            float sw = stopWeight (cat, freq);
            if (cat == Kick) sw = std::max (sw, 1.0f - smooth (15.0f, 30.0f, freq));   // sin rumble
            float g = std::pow (10.0f, -36.0f * clean * sw * tw / 20.0f);
            const float mag = std::hypot (d[2 * k], d[2 * k + 1]);
            if (thr > 0 && mag < thr)
            {
                const float gr = std::max (mag / thr, resFloor);
                g *= 1.0f + (gr - 1.0f) * tw;
            }
            d[2 * k] *= g; d[2 * k + 1] *= g;
        }
        fft.performRealOnlyInverseTransform (d);
        for (int i = 0; i < N; ++i) out[(size_t) (f * H + i)] += d[i] * win[(size_t) i] * 0.5f;
    }
    // el ataque original (primeros 6-16 ms) se conserva intacto
    for (int i = 0; i < n; ++i)
    {
        const float y = out[(size_t) (i + N)];
        float w = 1.0f;
        if (i < protectedN) w = 0.0f;
        else if (i < protectedN + 256) w = (float) (i - protectedN) / 256.0f;
        x[i] = orig[(size_t) i] + (y - orig[(size_t) i]) * w;
    }
}

void gateTail (juce::AudioBuffer<float>& b, double sr, float clean, int protectedN)
{
    const int n = b.getNumSamples(), nc = b.getNumChannels();
    if (n < 64) return;
    std::vector<float> env ((size_t) n);
    const float aUp = 1.0f - std::exp (-1.0f / (float) (sr * 0.0003)), aDn = 1.0f - std::exp (-1.0f / (float) (sr * 0.012));
    float e = 0, peak = 0;
    for (int i = 0; i < n; ++i)
    {
        float a = 0; for (int c = 0; c < nc; ++c) a = std::max (a, std::abs (b.getSample (c, i)));
        e += (a - e) * (a > e ? aUp : aDn);
        env[(size_t) i] = e; peak = std::max (peak, e);
    }
    const float T = clean * 0.06f * peak;
    if (T <= 0) return;
    const float aG = 1.0f - std::exp (-1.0f / (float) (sr * 0.002));
    float g = 1.0f;
    for (int i = 0; i < n; ++i)
    {
        float target = env[(size_t) i] < T ? (env[(size_t) i] / T) * (env[(size_t) i] / T) : 1.0f;
        if (i < protectedN + 256) target = 1.0f;
        g += (target - g) * aG;
        for (int c = 0; c < nc; ++c) b.getWritePointer (c)[i] *= g;
    }
}
} // namespace

juce::AudioBuffer<float> AudioAnalyzer::renderClip (const Song& song, int category, int index, float clean01, ClipInfo* info)
{
    juce::AudioBuffer<float> out;
    if (song.audio == nullptr || category < 0 || category >= numCategories) return out;
    const auto& list = song.hits[(size_t) category];
    if (index < 0 || index >= (int) list.size()) return out;
    const auto& src = *song.audio;
    const double sr = song.sampleRate;
    const Hit& h = list[(size_t) index];

    const int radius = (int) (sr * 0.002);
    int64_t s = snapZero (src, h.start, radius);
    int64_t e = snapZero (src, h.end, radius);
    if (e <= s + 16) e = std::min<int64_t> (src.getNumSamples(), s + 16);
    const int len = (int) (e - s);

    out.setSize (src.getNumChannels(), len);
    for (int c = 0; c < out.getNumChannels(); ++c) out.copyFrom (c, 0, src, c, (int) s, len);

    clean01 = juce::jlimit (0.0f, 1.0f, clean01);
    const int protectedN = (int) (juce::jmap (clean01, 16.0f, 6.0f) * (float) sr / 1000.0f);
    if (clean01 > 0.0f)
    {
        for (int c = 0; c < out.getNumChannels(); ++c) cleanChannel (out.getWritePointer (c), len, sr, category, clean01, protectedN);
        gateTail (out, sr, clean01, protectedN);
    }

    const int fi = std::min (len / 2, std::max (1, (int) (sr * 0.001)));
    const int fo = std::min (len / 4, (int) (sr * 0.020));
    for (int c = 0; c < out.getNumChannels(); ++c)
    {
        auto* d = out.getWritePointer (c);
        for (int i = 0; i < fi; ++i) d[i] *= (float) i / (float) fi;
        for (int i = 0; i < fo; ++i)
        {
            const float t = (float) i / (float) fo;                // 0..1 hacia el final
            d[len - fo + i] *= 0.5f * (1.0f + std::cos (juce::MathConstants<float>::pi * t));
        }
    }
    if (info != nullptr)
    {
        info->start = s; info->end = e; info->durationMs = (double) len * 1000.0 / sr;
        info->fadeInSamples = fi; info->fadeOutSamples = fo;
    }
    return out;
}

bool AudioAnalyzer::writeWav24 (const juce::File& file, const juce::AudioBuffer<float>& b, double sr)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    std::unique_ptr<juce::FileOutputStream> fs (file.createOutputStream());
    if (fs == nullptr) return false;
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (fs.get(), sr, (unsigned) b.getNumChannels(), 24, {}, 0));
    if (w == nullptr) return false;
    fs.release();
    return w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
}

juce::File AudioAnalyzer::cacheFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Gravity").getChildFile ("cache");
}

// ---------------------------------------------------------------------------------
AudioAnalyzer::AudioAnalyzer() : juce::Thread ("Gravity analisis") {}
AudioAnalyzer::~AudioAnalyzer() { cancelFlag = true; stopThread (8000); }

juce::String AudioAnalyzer::getError() const { const juce::ScopedLock sl (lock); return errorText; }
std::shared_ptr<const Song> AudioAnalyzer::getSong() const { const juce::ScopedLock sl (lock); return song; }

void AudioAnalyzer::publish (std::shared_ptr<Song> s)
{
    {
        const juce::ScopedLock sl (lock);
        s->name = pendingName;
        song = std::move (s);
    }
    ++version;
}

void AudioAnalyzer::cancel()
{
    cancelFlag = true;
}

void AudioAnalyzer::load (const juce::File& file)
{
    cancelFlag = true;
    stopThread (8000);
    pendingFile = file; pendingBuffer = nullptr; pendingName = file.getFileNameWithoutExtension();
    cancelFlag = false; progress = 0.0f; cacheHit = false;
    { const juce::ScopedLock sl (lock); song = nullptr; errorText.clear(); }
    ++version;
    state = State::decoding;
    startThread();
}

void AudioAnalyzer::loadBuffer (juce::AudioBuffer<float> audio, double sampleRate, const juce::String& name)
{
    cancelFlag = true;
    stopThread (8000);
    pendingFile = juce::File(); pendingName = name; pendingRate = sampleRate;
    pendingBuffer = std::make_shared<juce::AudioBuffer<float>> (std::move (audio));
    cancelFlag = false; progress = 0.0f; cacheHit = false;
    { const juce::ScopedLock sl (lock); song = nullptr; errorText.clear(); }
    ++version;
    state = State::decoding;
    startThread();
}

void AudioAnalyzer::run()
{
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    firstHitSeconds = 0.0; analysisSeconds = 0.0;
    std::shared_ptr<const juce::AudioBuffer<float>> audio;
    double sr = 44100.0;
    juce::String hash;

    auto fail = [this] (const juce::String& why)
    {
        { const juce::ScopedLock sl (lock); errorText = why; }
        state = State::failed; ++version;
    };

    if (pendingBuffer != nullptr) { audio = pendingBuffer; sr = pendingRate; }
    else
    {
        // ---- decodificar en este hilo secundario ----
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (pendingFile));
        if (reader == nullptr || reader->lengthInSamples <= 0) { fail ("No se pudo leer el archivo"); return; }
        sr = reader->sampleRate;
        const int64_t cap = (int64_t) (sr * 60.0 * 15.0);
        const int64_t total = std::min<int64_t> (reader->lengthInSamples, cap);
        const int nc = (int) std::min<unsigned> (2, reader->numChannels);
        auto buffer = std::make_shared<juce::AudioBuffer<float>> (nc, (int) total);
        const int chunk = 1 << 18;
        for (int64_t pos = 0; pos < total; pos += chunk)
        {
            if (cancelFlag.load() || threadShouldExit()) { state = State::cancelled; ++version; return; }
            const int n = (int) std::min<int64_t> (chunk, total - pos);
            float* dest[2] = { buffer->getWritePointer (0, (int) pos), nc > 1 ? buffer->getWritePointer (1, (int) pos) : nullptr };
            reader->read (dest, nc, pos, n);
            progress = 0.25f * (float) (pos + n) / (float) total;
        }
        audio = buffer;
        hash = fileHash (pendingFile);
    }

    // ---- cache por hash del archivo ----
    const auto cacheFile = hash.isNotEmpty() ? cacheFolder().getChildFile (hash + ".gcache") : juce::File();
    if (cacheFile.existsAsFile())
    {
        juce::FileInputStream in (cacheFile);
        if (in.openedOk() && (uint32_t) in.readInt() == kCacheMagic && in.readInt() == kCacheVersion
            && in.readInt64() == audio->getNumSamples() && in.readDouble() == sr)
        {
            auto s = std::make_shared<Song>();
            s->audio = audio; s->sampleRate = sr; s->hash = hash; s->complete = true;
            bool ok = true;
            for (int c = 0; c < numCategories && ok; ++c)
            {
                s->discarded[(size_t) c] = in.readInt();
                const int cnt = in.readInt();
                if (cnt < 0 || cnt > 200000) { ok = false; break; }
                for (int i = 0; i < cnt; ++i)
                {
                    Hit h; h.start = in.readInt64(); h.end = in.readInt64(); h.clean = in.readFloat(); h.peak = in.readFloat();
                    s->hits[(size_t) c].push_back (h);
                }
            }
            if (ok)
            {
                cacheHit = true;
                publish (s);
                analysisSeconds = (juce::Time::getMillisecondCounterHiRes() - t0) * 0.001;
                firstHitSeconds = analysisSeconds.load();
                progress = 1.0f; state = State::ready; ++version;
                return;
            }
        }
    }

    // ---- analisis por tandas (cancelable) ----
    state = State::analyzing;
    bool first = true;
    auto partial = [&] (std::shared_ptr<Song> s)
    {
        s->hash = hash;
        if (first) { firstHitSeconds = (juce::Time::getMillisecondCounterHiRes() - t0) * 0.001; first = false; }
        publish (s);
    };
    auto result = analyze (audio, sr, &cancelFlag, &progress, partial);
    if (result == nullptr || cancelFlag.load() || threadShouldExit()) { state = State::cancelled; ++version; return; }
    result->hash = hash;
    publish (result);
    analysisSeconds = (juce::Time::getMillisecondCounterHiRes() - t0) * 0.001;
    if (first) firstHitSeconds = analysisSeconds.load();

    if (cacheFile != juce::File())
    {
        cacheFile.getParentDirectory().createDirectory();
        cacheFile.deleteFile();
        juce::FileOutputStream out (cacheFile);
        if (out.openedOk())
        {
            out.writeInt ((int) kCacheMagic); out.writeInt (kCacheVersion);
            out.writeInt64 (audio->getNumSamples()); out.writeDouble (sr);
            for (int c = 0; c < numCategories; ++c)
            {
                out.writeInt (result->discarded[(size_t) c]);
                out.writeInt ((int) result->hits[(size_t) c].size());
                for (auto& h : result->hits[(size_t) c])
                { out.writeInt64 (h.start); out.writeInt64 (h.end); out.writeFloat (h.clean); out.writeFloat (h.peak); }
            }
        }
    }
    progress = 1.0f; state = State::ready; ++version;
}
} // namespace gravity
