#include "PluginEditor.h"
#include <BinaryData.h>

using juce::Colour;
using juce::Rectangle;
using namespace gravity;

namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

juce::Typeface::Ptr face()
{
    static auto f = juce::Typeface::createSystemTypefaceFor (BinaryData::DDINCondensedBold_ttf, (size_t) BinaryData::DDINCondensedBold_ttfSize);
    return f;
}
juce::Font din (float h) { return juce::Font (juce::FontOptions (face()).withHeight (h)); }

const Colour kLime (0xffc8ff00);

struct Pal
{
    bool dark;
    Colour bg, ink, fg, line, tabFill, viewerFill, wave, shadow, dimFill, dimLine, dimText, footFill, footText;
    explicit Pal (bool d) : dark (d)
    {
        if (d)
        {
            bg = Colour (0xff121316); ink = Colour (0xff0e0f11); fg = Colour (0xfff0f0ea); line = Colour (0xfff0f0ea);
            tabFill = Colour (0xff2a2c31); viewerFill = Colour (0xfff0f0ea); wave = Colour (0xff0e0f11);
            shadow = Colour (0xff4b5a08); dimFill = Colour (0xff1b1c1f); dimLine = Colour (0xff5a5b60); dimText = Colour (0xff6b6c71);
            footFill = Colour (0xfff0f0ea); footText = Colour (0xff0e0f11);
        }
        else
        {
            bg = Colour (0xfff0f0ea); ink = Colour (0xff0e0f11); fg = Colour (0xff0e0f11); line = Colour (0xff0e0f11);
            tabFill = Colour (0xfff8f8f4); viewerFill = Colour (0xff141518); wave = kLime;
            shadow = Colour (0xff0e0f11); dimFill = Colour (0xffeeeee8); dimLine = Colour (0xff9b9b96); dimText = Colour (0xff9b9b96);
            footFill = Colour (0xff141518); footText = Colour (0xfff0f0ea);
        }
    }
};

void text (juce::Graphics& g, const juce::String& s, Rectangle<float> r, float h, juce::Justification j, Colour c)
{
    g.setColour (c); g.setFont (din (h)); g.drawText (s, r, j, false);
}

void outlined (juce::Graphics& g, const juce::String& s, Rectangle<float> r, float h, juce::Justification j, Colour fill, Colour edge, float w)
{
    juce::GlyphArrangement ga;
    ga.addFittedText (din (h), s, r.getX(), r.getY(), r.getWidth(), r.getHeight(), j, 1);
    juce::Path p; ga.createPath (p);
    g.setColour (edge);
    g.strokePath (p, juce::PathStrokeType (w, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (fill); g.fillPath (p);
}

void pill (juce::Graphics& g, Rectangle<float> r, const juce::String& s, Colour fill, Colour edge, Colour tc, float th, float border = 2.0f)
{
    g.setColour (fill); g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (edge); g.drawRoundedRectangle (r.reduced (border * 0.5f), r.getHeight() * 0.5f, border);
    text (g, s, r, th, juce::Justification::centred, tc);
}

void hardBox (juce::Graphics& g, Rectangle<float> r, float corner, Colour fill, Colour edge, Colour shadow, float border, float off)
{
    if (off > 0) { g.setColour (shadow); g.fillRoundedRectangle (r.translated (off, off), corner); }
    g.setColour (fill); g.fillRoundedRectangle (r, corner);
    g.setColour (edge); g.drawRoundedRectangle (r.reduced (border * 0.5f), corner, border);
}

void logo (juce::Graphics& g, const Pal& pal)
{
    const juce::String word = "GRAVITY";
    juce::GlyphArrangement ga;
    ga.addLineOfText (din (45.0f), word, 0.0f, 0.0f);
    float x = 22.0f;
    for (int i = 0; i < ga.getNumGlyphs(); ++i)
    {
        juce::Path p; ga.getGlyph (i).createPath (p);
        const auto b = ga.getGlyph (i).getBounds();
        const float sx = 1.22f, tilt = (i % 2 == 0 ? -0.07f : 0.05f) - 0.035f;
        auto t = juce::AffineTransform::translation (-b.getX(), 0.0f).scaled (sx, 1.0f)
                     .rotated (tilt, b.getWidth() * sx * 0.5f, -17.0f)
                     .translated (x, 46.0f + (i % 2 == 0 ? 0.0f : 2.0f) + (float) i * -0.8f);
        p.applyTransform (t);
        x += b.getWidth() * sx + 5.0f;
        const bool white = (word[i] == 'A' || word[i] == 'I');
        if (pal.dark)
        {
            g.setColour (Colour (0xfff0f0ea));
            g.strokePath (p, juce::PathStrokeType (7.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (pal.ink);
        g.strokePath (p, juce::PathStrokeType (pal.dark ? 4.0f : 6.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (white ? Colour (0xfff0f0ea) : kLime);
        g.fillPath (p);
    }
}

void waveform (juce::Graphics& g, const juce::AudioBuffer<float>& b, Rectangle<float> area, Colour col)
{
    const int len = b.getNumSamples(), cols = juce::jmax (2, (int) area.getWidth());
    if (len < 2) return;
    std::vector<float> lo ((size_t) cols), hi ((size_t) cols);
    float peak = 1e-6f;
    const int nc = b.getNumChannels();
    for (int c = 0; c < cols; ++c)
    {
        const int a = (int) ((juce::int64) c * len / cols), z = juce::jmax (a + 1, (int) ((juce::int64) (c + 1) * len / cols));
        float mn = 1e9f, mx = -1e9f;
        for (int i = a; i < juce::jmin (z, len); ++i)
        {
            float s = 0; for (int ch = 0; ch < nc; ++ch) s += b.getSample (ch, i);
            s /= (float) nc;
            mn = juce::jmin (mn, s); mx = juce::jmax (mx, s);
        }
        lo[(size_t) c] = mn; hi[(size_t) c] = mx;
        peak = juce::jmax (peak, std::abs (mn), std::abs (mx));
    }
    const float cy = area.getCentreY(), sc = area.getHeight() * 0.46f / peak;
    juce::Path mid;
    g.setColour (col);
    for (int c = 0; c < cols; ++c)
    {
        const float x = area.getX() + (float) c * area.getWidth() / (float) (cols - 1);
        const float yTop = cy - hi[(size_t) c] * sc, yBot = cy - lo[(size_t) c] * sc;
        if (yBot - yTop > 2.0f) g.drawLine (x, yTop, x, yBot, 1.6f);
        const float ym = (yTop + yBot) * 0.5f;
        if (c == 0) mid.startNewSubPath (x, ym); else mid.lineTo (x, ym);
    }
    g.strokePath (mid, juce::PathStrokeType (3.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}
} // namespace

// ---------------------------------------------------------------------------------
GravityEditor::GravityEditor (GravityProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    setSize (W, H);
    setOpaque (true);
    startTimerHz (30);
}
GravityEditor::~GravityEditor() { stopTimer(); }

bool GravityEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
    {
        const auto e = juce::File (f).getFileExtension().toLowerCase();
        if (e == ".wav" || e == ".mp3" || e == ".flac" || e == ".ogg" || e == ".aif" || e == ".aiff") return true;
    }
    return false;
}

void GravityEditor::filesDropped (const juce::StringArray& files, int, int)
{
    dropHover = false;
    for (auto& f : files) if (isInterestedInFileDrag ({ f })) { proc.loadFile (juce::File (f)); break; }
    repaint();
}


void GravityEditor::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> (U ("Elige una canci\xc3\xb3n"), juce::File(), "*.wav;*.mp3;*.flac;*.ogg;*.aif;*.aiff", true);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (f.existsAsFile()) proc.loadFile (f);
                          });
}

void GravityEditor::timerCallback()
{
    auto& a = proc.analyzer;
    const juce::int64 sig = (juce::int64) a.getVersion() * 1000003LL + (juce::int64) a.getState() * 7919LL
                            + (juce::int64) (a.getProgress() * 200.0f) * 31LL + proc.getClipRevision() * 131LL
                            + proc.getCategory() * 17LL + proc.getHitIndex() * 997LL + (proc.dark ? 5 : 0)
                            + (juce::int64) std::round (proc.getClean() * 100.0f) * 1013LL + (dropHover ? 3 : 0);
    if (sig != signature) { signature = sig; repaint(); }
}

// ---------------------------------------------------------------------------------
void GravityEditor::paint (juce::Graphics& g)
{
    const Pal pal (proc.dark);
    auto& an = proc.analyzer;
    const auto st = an.getState();
    const auto song = an.getSong();
    const bool busy = st == AudioAnalyzer::State::decoding || st == AudioAnalyzer::State::analyzing;
    const auto* clip = proc.getClip();
    const bool hasSong = song != nullptr;
    const int cat = proc.getCategory();
    const int hitsInCat = hasSong ? (int) song->hits[(size_t) cat].size() : 0;

    // ---- fondo y marco ----
    g.fillAll (pal.bg);
    const auto body = Rectangle<float> (3, 3, (float) W - 6, (float) H - 6);
    g.setColour (pal.dark ? Colour (0xff111214) : pal.bg);
    g.fillRoundedRectangle (body, 24.0f);
    g.setColour (pal.dark ? Colour (0xff3a3c42) : pal.ink);
    g.drawRoundedRectangle (body.reduced (1.5f), 24.0f, 3.0f);

    // ---- cabecera ----
    logo (g, pal);
    {
        auto r = themeRect();
        const Colour fill = pal.dark ? Colour (0xfff0f0ea) : pal.ink, tc = pal.dark ? pal.ink : Colour (0xfff0f0ea);
        g.setColour (fill); g.fillRoundedRectangle (r, 15.0f);
        const auto ic = Rectangle<float> (r.getX() + 12, r.getCentreY() - 6, 12, 12);
        g.setColour (tc); g.drawEllipse (ic, 1.8f);
        juce::Path half; half.addPieSegment (ic, juce::MathConstants<float>::halfPi * 2, juce::MathConstants<float>::twoPi, 0.0f);
        g.fillPath (half);
        text (g, pal.dark ? "CLARO" : "NEGRO", r.withTrimmedLeft (22), 15.0f, juce::Justification::centred, tc);
    }

    // ---- pestanas ----
    for (int i = 0; i < 3; ++i)
    {
        const auto r = tabRect ((int) i);
        const bool active = hasSong && i == cat;
        juce::String count = U ("\xe2\x80\x94 golpes");
        if (hasSong) { const int n = (int) song->hits[(size_t) i].size(); count = juce::String (n) + (n == 1 ? " golpe" : " golpes"); }
        if (! hasSong)
        {
            hardBox (g, r.withTrimmedRight (3).withTrimmedBottom (3), 14.0f, pal.dimFill, pal.dimLine, pal.dimLine, 3.0f, 0);
            text (g, categoryName (i), r.withTrimmedBottom (14), 20.0f, juce::Justification::centredBottom, pal.dimText);
            text (g, count, r.withTrimmedTop (30), 9.0f, juce::Justification::centredTop, pal.dimText);
        }
        else if (active)
        {
            hardBox (g, r.withTrimmedRight (5).withTrimmedBottom (5), 14.0f, kLime, pal.dark ? pal.fg : pal.ink, pal.shadow, 3.0f, 5.0f);
            text (g, categoryName (i), r.withTrimmedBottom (14).withTrimmedRight (5), 20.0f, juce::Justification::centredBottom, pal.ink);
            text (g, count, r.withTrimmedTop (30).withTrimmedRight (5), 9.0f, juce::Justification::centredTop, pal.ink);
        }
        else
        {
            hardBox (g, r.withTrimmedRight (3).withTrimmedBottom (3), 14.0f, pal.tabFill, pal.dark ? pal.fg : pal.ink, pal.shadow, 3.0f, 0);
            text (g, categoryName (i), r.withTrimmedBottom (14), 20.0f, juce::Justification::centredBottom, pal.fg);
            text (g, count, r.withTrimmedTop (30), 9.0f, juce::Justification::centredTop, pal.fg);
        }
    }

    // ---- visor ----
    const auto V = viewerRect();
    if (clip == nullptr)
    {
        // zona para soltar la cancion (o progreso / mensajes)
        const auto line = dropHover ? kLime : (pal.dark ? pal.fg : pal.ink);
        juce::Path rr, dashed;
        rr.addRoundedRectangle (V.reduced (2.0f), 20.0f);
        const float dashes[] = { 6.0f, 5.0f };
        juce::PathStrokeType (2.6f).createDashedStroke (dashed, rr, dashes, 2);
        g.setColour (line); g.fillPath (dashed);

        if (busy || (st == AudioAnalyzer::State::ready && hasSong))
        {
            juce::String head = busy ? (st == AudioAnalyzer::State::decoding ? U ("DECODIFICANDO\xe2\x80\xa6") : U ("BUSCANDO GOLPES\xe2\x80\xa6"))
                                     : U ("SIN GOLPES LIMPIOS DE ") + categoryName (cat);
            outlined (g, head, V.withTrimmedTop (30).withHeight (34), 24.0f, juce::Justification::centred, pal.fg, pal.dark ? pal.ink : pal.bg, 0.0f);
            if (busy)
            {
                const auto bar = Rectangle<float> (V.getCentreX() - 110, V.getCentreY() + 10, 220, 14);
                g.setColour (pal.dark ? Colour (0xff2a2c31) : Colour (0xffd8d8d0)); g.fillRoundedRectangle (bar, 7);
                g.setColour (kLime); g.fillRoundedRectangle (bar.withWidth (juce::jmax (14.0f, bar.getWidth() * an.getProgress())), 7);
                g.setColour (pal.dark ? pal.fg : pal.ink); g.drawRoundedRectangle (bar, 7, 2.0f);
                text (g, U ("clic para cancelar"), V.withTrimmedTop (V.getHeight() - 38), 11.0f, juce::Justification::centred, pal.fg);
            }
            else
                text (g, U ("prueba con otra pesta\xc3\xb1" "a u otra canci\xc3\xb3n"), V.withTrimmedTop (62), 12.0f, juce::Justification::centred, pal.fg);
        }
        else
        {
            // icono de descarga
            const float cx = V.getCentreX(), top = V.getY() + 22;
            g.setColour (pal.dark ? pal.fg : pal.ink);
            g.drawLine (cx, top, cx, top + 16, 3.0f);
            juce::Path ar; ar.startNewSubPath (cx - 8, top + 9); ar.lineTo (cx, top + 18); ar.lineTo (cx + 8, top + 9);
            g.strokePath (ar, juce::PathStrokeType (3.0f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
            g.drawLine (cx - 10, top + 25, cx + 10, top + 25, 3.0f);
            outlined (g, U ("SUELTA UNA CANCI\xc3\x93N"), Rectangle<float> (V.getX(), V.getY() + 50, V.getWidth(), 34), 28.0f,
                      juce::Justification::centred, pal.fg, pal.dark ? pal.ink : pal.bg, 0.0f);
            text (g, U ("o haz clic para elegir un archivo \xc2\xb7 WAV \xc2\xb7 MP3 \xc2\xb7 FLAC"), Rectangle<float> (V.getX(), V.getY() + 84, V.getWidth(), 18),
                  12.0f, juce::Justification::centred, pal.fg);
            if (st == AudioAnalyzer::State::failed)
                text (g, an.getError(), Rectangle<float> (V.getX(), V.getBottom() - 22, V.getWidth(), 16), 11.0f, juce::Justification::centred, Colour (0xffff5a4a));
        }
    }
    else
    {
        g.setColour (pal.viewerFill); g.fillRoundedRectangle (V, 18.0f);
        g.setColour (pal.dark ? pal.fg : pal.ink); g.drawRoundedRectangle (V.reduced (1.5f), 18.0f, 3.0f);
        const float x0 = V.getX() + 16.0f, x1 = V.getRight() - 28.0f;
        const auto wf = Rectangle<float> (x0, V.getY() + 14, x1 - x0, V.getHeight() - 28);
        g.setColour (pal.dark ? Colour (0xffb9b9b2) : Colour (0xff4a4c52));
        g.drawLine (V.getX() + 8, wf.getCentreY(), V.getRight() - 8, wf.getCentreY(), 1.2f);
        waveform (g, *clip, wf, pal.wave);

        // marcadores de inicio / final y linea diagonal del fundido
        const auto info = proc.getClipInfo();
        const float len = (float) clip->getNumSamples();
        const float fadeX = x1 - (float) info.fadeOutSamples / len * (x1 - x0);
        const Colour mk = pal.dark ? pal.ink : Colour (0xfff0f0ea);
        const float top = V.getY() + 14, bot = V.getBottom() - 8;
        g.setColour (mk);
        g.drawLine (x0, top, x0, bot, 1.8f);
        g.drawLine (fadeX, top, x1, bot, 1.8f);
        auto node = [&] (float cx, float cy)
        {
            const auto e = Rectangle<float> (cx - 6.5f, cy - 6.5f, 13, 13);
            g.setColour (pal.dark ? kLime : Colour (0xfff0f0ea)); g.fillEllipse (e);
            g.setColour (pal.dark ? pal.ink : kLime); g.drawEllipse (e, 2.6f);
        };
        node (x0, top); node (fadeX, top);

        pill (g, Rectangle<float> (V.getCentreX() - 92, V.getY() + 9, 184, 16), "ARRASTRA LA ONDA A LA PLAYLIST", kLime, pal.ink, pal.ink, 10.0f, 2.0f);
        const int total = hitsInCat;
        pill (g, Rectangle<float> (V.getX() + 14, V.getBottom() - 29, 156, 18), "LIMPIADO DE " + juce::String (total) + " GOLPES", kLime, pal.ink, pal.ink, 10.5f);
        pill (g, Rectangle<float> (V.getRight() - 72, V.getBottom() - 29, 56, 18), juce::String (juce::roundToInt (info.durationMs)) + " ms", kLime, pal.ink, pal.ink, 11.0f);
        if (busy)
        {
            const auto bar = Rectangle<float> (V.getCentreX() - 70, V.getBottom() - 27, 140, 12);
            g.setColour (Colour (0xff2a2c31)); g.fillRoundedRectangle (bar, 6);
            g.setColour (kLime); g.fillRoundedRectangle (bar.withWidth (juce::jmax (12.0f, bar.getWidth() * an.getProgress())), 6);
            g.setColour (pal.ink); g.drawRoundedRectangle (bar, 6, 2.0f);
        }
    }

    // ---- fila inferior: GOLPE / CLEAN / ARRASTRAR ----
    const bool live = clip != nullptr;
    if (! live) g.beginTransparencyLayer (0.40f);
    {
        const Colour lab = live ? pal.fg : pal.dimText;
        text (g, "GOLPE", Rectangle<float> (16, 263, 42, 28), 13.0f, juce::Justification::centredLeft, lab.withAlpha (live ? 0.85f : 1.0f));
        auto arrow = [&] (Rectangle<float> r, bool left)
        {
            g.setColour (kLime); g.fillEllipse (r);
            g.setColour (pal.dark ? pal.fg : pal.ink); g.drawEllipse (r.reduced (1.5f), 3.0f);
            juce::Path c; const float cx = r.getCentreX(), cy = r.getCentreY(), d = left ? -1.0f : 1.0f;
            c.startNewSubPath (cx - 2.5f * d, cy - 5); c.lineTo (cx + 2.5f * d, cy); c.lineTo (cx - 2.5f * d, cy + 5);
            g.setColour (pal.ink);
            g.strokePath (c, juce::PathStrokeType (2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        };
        arrow (prevRect(), true);
        arrow (nextRect(), false);
        text (g, live ? juce::String (proc.getHitIndex() + 1) + " / " + juce::String (hitsInCat) : U ("\xe2\x80\x94/\xe2\x80\x94"),
              Rectangle<float> (90, 263, 42, 28), 15.0f, juce::Justification::centred, lab);
        text (g, "CLEAN", Rectangle<float> (170, 263, 48, 28), 13.0f, juce::Justification::centredLeft, lab.withAlpha (live ? 0.85f : 1.0f));

        // control CLEAN
        const auto s = sliderRect();
        const float clean = proc.getClean();
        const auto track = Rectangle<float> (s.getX() + 2, s.getCentreY() - 5, s.getWidth() - 4, 10);
        g.setColour (pal.dark ? Colour (0xff3b4410) : Colour (0xffe3f58a)); g.fillRoundedRectangle (track, 5);
        g.setColour (kLime); g.fillRoundedRectangle (track.withWidth (10 + (track.getWidth() - 10) * clean), 5);
        g.setColour (pal.dark ? pal.fg : pal.ink); g.drawRoundedRectangle (track, 5, 2.4f);
        const float tx = s.getX() + 10 + (s.getWidth() - 20) * clean;
        const auto th = Rectangle<float> (tx - 10, s.getCentreY() - 10, 20, 20);
        g.setColour (pal.dark ? Colour (0xff3a3d44) : kLime); g.fillEllipse (th);
        g.setColour (pal.dark ? pal.fg : pal.ink); g.drawEllipse (th.reduced (1.2f), 2.6f);
        pill (g, percentRect(), live ? juce::String (juce::roundToInt (clean * 100.0f)) + " %" : U ("\xe2\x80\x94 %"), kLime, pal.ink, pal.ink, 11.0f);

        // boton principal
        const auto b = dragBtnRect().withTrimmedRight (5).withTrimmedBottom (5);
        hardBox (g, b, 13.0f, kLime, pal.dark ? pal.fg : pal.ink, pal.shadow, 3.0f, 5.0f);
        g.setColour (pal.ink);
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 2; ++c) g.fillEllipse (b.getX() + 14 + (float) c * 6.0f, b.getCentreY() - 8 + (float) r * 7.0f, 3.2f, 3.2f);
        text (g, "ARRASTRAR A FL", b.withTrimmedLeft (28), 17.0f, juce::Justification::centred, pal.ink);
    }
    if (! live) g.endTransparencyLayer();

    // ---- pie ----
    {
        const auto f = footerRect();
        g.saveState();
        g.reduceClipRegion (juce::Path ([&] { juce::Path p; p.addRoundedRectangle (body, 24.0f); return p; }()));
        g.setColour (pal.footFill); g.fillRect (f.withTrimmedTop (3));
        g.setColour (kLime); g.fillRect (f.withHeight (3.0f));
        g.restoreState();
        juce::String msg = U ("Arrastra una canci\xc3\xb3n para empezar");
        if (st == AudioAnalyzer::State::decoding) msg = U ("Decodificando\xe2\x80\xa6 ") + juce::String (juce::roundToInt (an.getProgress() * 100.0f)) + " %";
        else if (st == AudioAnalyzer::State::analyzing)
            msg = U ("Analizando\xe2\x80\xa6 ") + juce::String (juce::roundToInt (an.getProgress() * 100.0f)) + " %";
        else if (st == AudioAnalyzer::State::failed) msg = an.getError();
        else if (st == AudioAnalyzer::State::cancelled && clip == nullptr) msg = U ("An\xc3\xa1lisis cancelado");
        else if (clip != nullptr)
            msg = U ("Arrastra el WAV a la Playlist \xc2\xb7 24 bits / ") + juce::String (proc.getClipSampleRate() / 1000.0, 1) + " kHz";
        text (g, msg, Rectangle<float> (16, f.getY() + 3, 340, f.getHeight() - 6), 12.5f, juce::Justification::centredLeft, pal.footText);

        const bool ai = AudioAnalyzer::neuralEngineLoaded();
        pill (g, Rectangle<float> (W - 16.0f - 112.0f, f.getY() + 9, 112, 19), ai ? "IA: ACTIVADA" : "IA: NO CARGADA",
              ai ? kLime : Colour (0xffffb020), Colour (0xff0e0f11), Colour (0xff0e0f11), 11.0f);
    }
}

// ---------------------------------------------------------------------------------
void GravityEditor::setCleanFromX (float x)
{
    const auto s = sliderRect();
    proc.setClean (juce::jlimit (0.0f, 1.0f, (x - (s.getX() + 10)) / (s.getWidth() - 20)));
}

void GravityEditor::startExport()
{
    if (exporting) return;
    const auto f = proc.exportCurrentClip();
    if (! f.existsAsFile()) return;
    exporting = true; draggedOut = true;
    juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this, [this] { exporting = false; });
}

void GravityEditor::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.position;
    downPos = e.getPosition(); draggedOut = false; pressed = -1;
    auto& an = proc.analyzer;
    const bool busy = an.getState() == AudioAnalyzer::State::decoding || an.getState() == AudioAnalyzer::State::analyzing;
    const bool hasSong = an.getSong() != nullptr, live = hasClip();

    if (themeRect().contains (p)) { proc.dark = ! proc.dark; repaint(); return; }
    for (int i = 0; i < 3; ++i)
        if (tabRect (i).contains (p) && hasSong) { proc.selectCategory (i); return; }

    if (viewerRect().contains (p))
    {
        if (e.mods.isPopupMenu() && live)
        {
            juce::PopupMenu m; m.addItem (1, U ("Cargar otra canci\xc3\xb3n\xe2\x80\xa6"));
            m.showMenuAsync (juce::PopupMenu::Options(), [this] (int r) { if (r == 1) chooseFile(); });
            return;
        }
        if (busy && ! (live && p.y < viewerRect().getBottom() - 34)) { an.cancel(); return; }
        if (! live && ! busy) { chooseFile(); return; }
        if (live) pressed = 1;
        return;
    }
    if (! live) return;
    if (prevRect().contains (p) || nextRect().contains (p))
    {
        const int n = proc.getHitCount (proc.getCategory());
        if (n > 0) proc.selectHit ((proc.getHitIndex() + (prevRect().contains (p) ? n - 1 : 1)) % n);
        return;
    }
    if (sliderRect().expanded (4).contains (p)) { pressed = 2; setCleanFromX (p.x); return; }
    if (dragBtnRect().contains (p)) pressed = 3;
}

void GravityEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (pressed == 2) { setCleanFromX (e.position.x); return; }
    if ((pressed == 1 || pressed == 3) && ! draggedOut && e.getPosition().getDistanceFrom (downPos) > 6) startExport();
}

void GravityEditor::mouseUp (const juce::MouseEvent&)
{
    if (pressed == 1 && ! draggedOut) proc.triggerPreview();     // clic simple: escuchar el golpe
    if (pressed == 3 && ! draggedOut) proc.triggerPreview();
    pressed = -1;
}
