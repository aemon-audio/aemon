// Aemon Rack: the lane (Pro). The take, the path line by line, the sends, the open stage with all its controls, the one ear. It shows
// everything, so it is also the test bench: every hand on it is a method here, and each is one undo step. AGPL-3.0-or-later.
#pragma once

#include "RackProcessor.h"

namespace rackui { class Take; class PathList; class StagePanel; class EarLine; class Lane; class Simple; class Looks; class SimpleSide; }

class RackEditor : public aemon::EffectEditor
{
public:
    explicit RackEditor (RackProcessor&);
    ~RackEditor() override;
    RackProcessor& rack;

    // ---- what a hand does in the lane; each is one undo step ----
    /** A stage at the end of the path; returns its place, or -1 when the path is full. It opens in the lane. */
    int addStage (const juce::String& kind);
    /** A stage on the echo (0) or the space (1) send; "" takes it away. */
    void addSend (int which, const juce::String& kind);
    /** Takes a stage away; the stages after it move up. */
    void removeStage (int place);
    void replaceStage (int place, const juce::String& kind);
    void move (int from, int to);
    void listen (int place, rack::Listen);
    void setMix (int place, float percent);
    void toggleDelta (int place);
    /** The stage's dot: off, the sound passes it lined up. */
    void toggleOn (int place);
    /** The echo send (0), the space send (1), the echo into the space (2), in dB. */
    void setSendDb (int which, float db);
    void choosePreset (int place, const juce::String& name);
    void resetStage (int place);
    /** A control of a stage as its knob would set it (0..1). */
    void setSlot (int place, int k, float value);
    void switchAB (int to);
    void undo();
    void redo();
    bool savePath (const juce::String& name);
    bool openPath (const juce::String& name);
    bool saveStageAs (int place, const juce::String& name);
    /** For listening, not a setting: -1 none, a place of the path, or a send. */
    void solo (int place);
    void open (int place);
    int opened() const { return openPlace; }
    void lockKey (bool);

    // ---- Simple: the voice and six words ----
    /** A word at -100 (its left end) .. 100 (its right end); one undo step. */
    void setWord (int word, float percent);
    /** A hand on a word (down) or let go: the picture lights where it acts, before it moves. */
    void touchWord (int word, bool down);
    /** The parts of the picture lit now: S, level, air, body, space, echo. */
    juce::StringArray litParts() const;
    /** What made a part of the picture, in words. */
    juce::String partText (const juce::String& part) const;
    juce::String wordText (int word) const;
    bool simpleShown() const;

    // ---- Looks: which sound do I want? (opens first) ----
    /** A look of the twelve, played on the voice; one undo step. Fit to my voice follows by itself. */
    void chooseLook (int index);
    /** A look of mine, by name; one undo step. */
    bool chooseMine (const juce::String& name);
    bool saveLook (const juce::String& name);
    juce::StringArray mineNames() const;
    juce::String lookSentence() const;
    /** What fit to my voice did, in words; and when a hot voice needs a limiter. */
    juce::String fitText() const;
    void setFit (bool on);
    void fitAgain();
    /** The pad: darker / brighter (the word "bright") and closer / further (the word "wide space"), -100 .. 100; one undo step. */
    void setPad (float brighter, float further);
    void setHeld (float percent);
    void setThrown (float percent);
    /** A/B: the voice as recorded, as loud as the look. For listening, not a setting. */
    void hearRecorded (bool on);
    bool looksShown() const;
    /** How many cards can be played on the voice now: all twelve once the voice has been heard. */
    int cardsReady() const;
    /** An agreement on or off; one undo step. */
    void setAgreement (int index, bool on);

    // ---- what it shows, as text (the tests read it) ----
    juce::String earLine() const;
    juce::String delayText() const;
    juce::String takeCaption() const;
    juce::String rowText (int place) const;
    int controlsShown() const;

    /** Things the parts ask for. */
    void menuFor (int place, juce::Component& at);
    void addMenu (juce::Component& at);
    void refresh();

private:
    void tick (bool simple, int frame) override;
    void presetChosen (const aemon::Preset&) override { refresh(); }
    int openPlace = -1, touched = -1;
    rackui::Lane* lane = nullptr; rackui::Simple* simple = nullptr; rackui::Looks* looks = nullptr; rackui::SimpleSide* side = nullptr;
    int seenPath = 0; juce::String lastPath;
    friend class rackui::Lane;
};
