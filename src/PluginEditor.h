#pragma once
#include "PluginProcessor.h"

class GravityEditor : public juce::AudioProcessorEditor,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
{
public:
    explicit GravityEditor (GravityProcessor&);
    ~GravityEditor() override;

    static constexpr int W = 560, H = 350;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dropHover = false; repaint(); }

    // zonas (tambien las usan las pruebas)
    static juce::Rectangle<float> themeRect()   { return { 452, 16, 92, 30 }; }
    static juce::Rectangle<float> tabRect (int i) { return { 16.0f + (float) i * 179.0f, 62, 170, 46 }; }
    static juce::Rectangle<float> viewerRect()  { return { 16, 122, 528, 120 }; }
    static juce::Rectangle<float> prevRect()    { return { 59, 263, 28, 28 }; }
    static juce::Rectangle<float> nextRect()    { return { 133, 263, 28, 28 }; }
    static juce::Rectangle<float> sliderRect()  { return { 221, 267, 84, 20 }; }
    static juce::Rectangle<float> percentRect() { return { 317, 268, 50, 18 }; }
    static juce::Rectangle<float> dragBtnRect() { return { 381, 257, 160, 40 }; }
    static juce::Rectangle<float> footerRect()  { return { 0, 318, (float) W, 32 }; }

private:
    void timerCallback() override;
    void chooseFile();
    void startExport();
    void setCleanFromX (float x);
    bool hasClip() const { return proc.getClip() != nullptr; }

    GravityProcessor& proc;
    std::unique_ptr<juce::FileChooser> chooser;
    bool dropHover = false, exporting = false, draggedOut = false;
    juce::Point<int> downPos;
    int pressed = -1;             // que se pulso (ver mouseDown)
    juce::int64 signature = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GravityEditor)
};
