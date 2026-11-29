// Aemon Rack: the engine. The path of stages, two sends beside it, every delay lined up, every control of every stage reachable by the DAW.
// AGPL-3.0-or-later.
#pragma once

#include "RackStages.h"
#include "RackEar.h"

namespace rack
{
    constexpr int pathPlaces = 12, sendPlaces = 2, places = pathPlaces + sendPlaces;
    /** Where the sends stand: the first is the echo (fed from the path), the second the space (fed from the path and, if wanted, the echo). */
    constexpr int send1 = pathPlaces, send2 = pathPlaces + 1;
    /** Controls per place: as many as the stage with the most has (the EQ), so every control of every stage has a fixed place for the DAW. */
    constexpr int slots = 160;      // the EQ has 148
    inline juce::String slotId (int place, int k) { return "p" + juce::String (place + 1) + "_" + juce::String (k + 1); }

    /** The six words of the simple view. Each moves a few controls of the stages there, from where they stand; in the middle it moves nothing. */
    constexpr int numWords = 6;
    struct Word { const char* left; const char* right; const char* part; const char* needs; };
    const std::array<Word, numWords>& words();
    inline juce::String wordId (int i) { return "w" + juce::String (i + 1); }
    /** A control a word reaches: of a kind of stage ("rack": the Rack's own), how far the word's right end moves it, in its own units, and
        the farthest the word may take it (the control's own range when none is given). */
    struct Reach { const char* kind; const char* control; float amount; float lowest = -1.0e9f, highest = 1.0e9f; };
    const std::vector<Reach>& reachesOf (int word);
    /** A control a word reaches in this Rack now. */
    struct WordTarget { juce::RangedAudioParameter* param = nullptr; float amount = 0, lowest = 0, highest = 1; int place = -1; };
    /** A control the words reach, once, with how far each word moves it, and where it stands with the words in the middle (its base). */
    struct Aim
    {
        juce::RangedAudioParameter* param = nullptr; float amount[numWords] {}; float lowest = 0, highest = 1;
        float base = 0, last = 0; bool known = false; juce::String id;
    };
    constexpr int maxAims = 32;

    /** The looks: a whole sound for the voice, made of the stages' own presets. A stage of a look: its kind, the start of its preset's
        name, and controls set apart from that preset (in their own units). */
    constexpr int numLooks = 12, numAgreements = 3;
    struct LookStage { juce::String kind, preset; std::vector<std::pair<juce::String, float>> set; };
    struct Look
    {
        juce::String name, sentence; std::vector<LookStage> path; LookStage echo, space;
        float send1 = -60, send2 = -60, feed = -60;      // dB
        float words[numWords] {};                         // where the six words start, -100 .. 100
        bool agree[numAgreements] {};                     // which agreements are on
        float rise = 0;                                   // how much louder the look makes a voice that comes in at `fitLevel`, in LU (measured)
    };
    const std::vector<Look>& looks();
    /** The loudness the looks are made for: fit to my voice brings the voice to it before the first stage. */
    constexpr float fitLevel = -18.0f;
    /** How long the voice is heard, from its first sound, before every look can be fitted to it, in seconds. */
    constexpr float hearFor = 2.5f;

    /** Integrated loudness (BS.1770: K-weighting, 400 ms blocks every 100 ms, gates at -70 LUFS and -10 LU) for fit to my voice, without the
        true peak the Utility meter also keeps: the fit needs only the loudness, and the true peak's oversampling is most of the meter's cost.
        Nothing is allocated while it listens (up to 60 s of blocks). */
    class LightLoudness
    {
    public:
        void prepare (double rate)
        {
            fs = rate; len = std::max (1, (int) std::round (fs * 0.1));
            auto set = [&] (Bq& s, bool shelf)
            {
                const double pi = 3.14159265358979323846;
                if (shelf)
                {
                    const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196, K = std::tan (pi * f0 / fs);
                    const double Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416), a0 = 1.0 + K / Q + K * K;
                    s.b0 = (Vh + Vb * K / Q + K * K) / a0; s.b1 = 2.0 * (K * K - Vh) / a0; s.b2 = (Vh - Vb * K / Q + K * K) / a0; s.a1 = 2.0 * (K * K - 1.0) / a0; s.a2 = (1.0 - K / Q + K * K) / a0;
                }
                else
                {
                    const double f0 = 38.13547087602444, Q = 0.5003270373238773, K = std::tan (pi * f0 / fs), a0 = 1.0 + K / Q + K * K;
                    s.b0 = 1.0 / a0; s.b1 = -2.0 / a0; s.b2 = 1.0 / a0; s.a1 = 2.0 * (K * K - 1.0) / a0; s.a2 = (1.0 - K / Q + K * K) / a0;
                }
            };
            for (int c = 0; c < 2; ++c) { set (f[c][0], true); set (f[c][1], false); }
            blocks.assign ((size_t) maxBlocks, 0.0);      // here, never while it listens (and off the stack: a Rack stays small)
            reset();
        }
        void reset() { for (auto& c : f) for (auto& s : c) s.z1 = s.z2 = 0; sum = 0; pos = 0; count = 0; }
        void process (const float* const* x, int chans, int n)
        {
            // each side through its two filters over the stretch up to the next 100 ms block (the filters stay in registers)
            for (int i = 0; i < n;)
            {
                const int seg = std::min (n - i, len - pos);
                for (int c = 0; c < chans; ++c)
                {
                    Bq a = f[c][0], b = f[c][1]; const float* p = x[c] + i; double s = 0;
                    for (int j = 0; j < seg; ++j) { const double v = b.run (a.run (p[j])); s += v * v; }
                    f[c][0] = a; f[c][1] = b; sum += s;
                }
                i += seg; pos += seg;
                if (pos >= len) { if (count < (int) blocks.size()) blocks[(size_t) count++] = sum / len; sum = 0; pos = 0; }
            }
        }
        /** -INFINITY until a 400 ms block has been heard over the gates. */
        float integrated() const
        {
            auto lufs = [] (double p) { return p > 1.0e-15 ? -0.691 + 10.0 * std::log10 (p) : -1000.0; };
            double s = 0; int k = 0;
            for (int b = 3; b < count; ++b) { const double p = 0.25 * (blocks[(size_t) b] + blocks[(size_t) b - 1] + blocks[(size_t) b - 2] + blocks[(size_t) b - 3]); if (lufs (p) > -70.0) { s += p; ++k; } }
            if (k == 0) return -INFINITY;
            const double gate = lufs (s / k) - 10.0; s = 0; k = 0;
            for (int b = 3; b < count; ++b) { const double p = 0.25 * (blocks[(size_t) b] + blocks[(size_t) b - 1] + blocks[(size_t) b - 2] + blocks[(size_t) b - 3]); if (lufs (p) > -70.0 && lufs (p) > gate) { s += p; ++k; } }
            return k > 0 ? (float) lufs (s / k) : -INFINITY;
        }
    private:
        struct Bq { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0; double run (double x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; } };
        static constexpr int maxBlocks = 600;
        Bq f[2][2]; std::vector<double> blocks; double fs = 48000, sum = 0; int len = 4800, pos = 0, count = 0;
    };

    /** What a stage listens to for its sidechain: its own input, the DAW's sidechain, or the input or output of a stage before it. */
    struct Listen
    {
        enum Kind { own = 0, daw = 1, inputOf = 2, outputOf = 3 };
        int kind = own, place = -1;
        bool operator== (const Listen& o) const { return kind == o.kind && (kind < inputOf || place == o.place); }
    };

    /** A slot of the DAW's list: it carries the value of one control of the stage in its place, and the stage's name and text for it. */
    class SlotParameter : public juce::AudioParameterFloat, private juce::AudioProcessorParameter::Listener
    {
    public:
        SlotParameter (int place, int k);
        ~SlotParameter() override { aim (nullptr); }
        /** Carries this control of a stage from now on (message thread); hears it when the stage moves it itself. */
        void aim (juce::RangedAudioParameter*);
        juce::String getName (int maximumLength) const override;
        juce::String getText (float v, int maximumLength) const override;
        float getValueForText (const juce::String&) const override;
        void valueChanged (float) override;
        float getValue() const override { return get(); }      // 0..1 is its own range
        std::atomic<juce::RangedAudioParameter*> target { nullptr };
    private:
        void parameterValueChanged (int, float) override;
        void parameterGestureChanged (int, bool) override {}
    public:
        std::atomic<const char*> stageName { nullptr };
        const int place, index;
    };

    /** One stage in a place: made and prepared on the message thread, then handed to the audio thread inside a Line. */
    struct Stage
    {
        explicit Stage (const juce::String& kind);
        const juce::String kind; Module m;
        std::vector<juce::RangedAudioParameter*> params;      // the stage's own controls, in its own order, its bypass among them
        juce::RangedAudioParameter* bypass = nullptr;          // its own bypass: off in the lane, the sound passes lined up
        bool off() const { return bypass != nullptr && bypass->getValue() > 0.5f; }
        int latency() const { return m.proc->getLatencySamples(); }
        void prepare (double fs, int block, int channels);
        // what the window chose; read by the audio thread from the line, changed only through a new line
        Listen listen; bool listening = false;      // listening: prepared with its sidechain input
        bool byAgreement = false;                    // what it listens to was set by an agreement, not by a hand
        float sideGain = 1.0f;                       // what it listens to, this much quieter (an agreement)
        // audio thread
        juce::AudioBuffer<float> io, tapIn, tapOut; PairDelay dry, side; float mixNow = 1, deltaNow = 0; int chans = 2; bool prepared = false;
        std::atomic<float> peakIn { 0 }, peakOut { 0 };      // since the lane last looked
    };
    using StagePtr = std::shared_ptr<Stage>;
    /** The stages in their places. Made on the message thread, handed to the audio thread as a whole. */
    struct Line
    {
        std::array<StagePtr, places> at;
        int pathLatency() const { int n = 0; for (int i = 0; i < pathPlaces; ++i) if (at[(size_t) i]) n += at[(size_t) i]->latency(); return n; }
        /** How late each send comes back, and the latest. */
        void sendLatency (int& d1, int& d2, int& most) const
        {
            const auto* a = at[(size_t) send1].get(); const auto* b = at[(size_t) send2].get();
            d1 = a ? a->latency() : 0; d2 = b ? b->latency() + d1 : 0; most = std::max (d1, d2);
        }
        int latency() const { int a, b, m; sendLatency (a, b, m); return pathLatency() + m; }
    };
}

class RackProcessor : public aemon::EffectProcessor, private juce::Timer, private juce::AudioProcessorValueTreeState::Listener
{
public:
    RackProcessor();
    ~RackProcessor() override;
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    double getTailLengthSeconds() const override { return tail.load(); }
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    // ---- the path, message thread ----
    /** Puts a stage of this kind in a place ("" empties it). In a send place the stage works on a send (only what it adds comes back). */
    bool setStage (int place, const juce::String& kind);
    /** Moves the stage of one place of the path to another; the stages between move up or down by one. Its controls move with it. */
    void moveStage (int from, int to);
    void setListen (int place, rack::Listen);
    juce::String kindAt (int place) const;
    /** The plugin in a place, for the window and the tests: its controls are reached through the slots, never set on it directly. */
    juce::AudioProcessor* stageAt (int place) const;
    rack::Listen listenOf (int place) const;
    /** How late a stage is, and the whole Rack (the path and the sends lined up), as the DAW is told. */
    int latencyOf (int place) const;
    int totalLatency() const;
    /** Sets a control of the stage in a place, by its own id and in its own units, the way the DAW would (through the slot). */
    bool setControl (int place, const juce::String& id, float value);
    rack::SlotParameter* slot (int place, int k) const { return slotParams[(size_t) place][(size_t) k]; }
    /** For tests and the window: what the timer does, at once. */
    void service();

    // ---- the lane, message thread ----
    /** The path without its values: the kind, what it listens to and the preset of each place. Undo and A/B keep it with the values. */
    juce::String pathText() const;
    /** Gives the path back as pathText said it; stages of a kind already there are kept, not made again. */
    void setPath (const juce::String&);
    /** How many places of the path hold a stage. */
    int pathCount() const;
    bool canListen (int place) const;
    aemon::PluginState* stagePresets (int place) const;
    /** The slot of a stage's control, by its own id; -1 when it has none. */
    int slotOf (int place, const juce::String& id) const;
    juce::String presetOf (int place) const;
    /** How many controls of a stage are not as its preset has them. */
    int changesFromPreset (int place) const;
    bool loadStagePreset (int place, const juce::String& name);
    void resetStage (int place);
    bool stageOn (int place) const;
    /** -1 none, -2 the path alone (the sends quiet), a place of the path (only it acts), a send (only what it adds). Never saved. */
    void setSolo (int place) { solo = place; }
    int soloOf() const { return solo.load(); }
    /** A stage's peak in or out since the last look. */
    float takePeak (int place, bool out);

    // ---- the looks and fit to my voice, message thread ----
    /** Sets the path, the sends, the words' start and the agreements of a look (inside the caller's undo step), and fits it to the voice. */
    void applyLook (int index);
    int lookChosen() const { return look; }
    /** Fits the look chosen to the voice heard (at once when the voice is known). */
    void fitLook();
    /** After a look of mine opened: fit it again to the voice heard. */
    void lookOpened (int index) { look = index; if (fitOn()) { fitPhase = voiceKnown() ? 2 : 1; refineWanted = true; } }
    bool fitOn() const { return fitParam->getValue() > 0.5f; }
    /** The voice has been heard long enough (its first seconds): every look can be fitted to it at once. */
    bool voiceKnown() const { return voiceLufs.load() > -70.0f; }
    /** 0: no fit (none asked, or switched off); 1: waiting for the voice; 2: fitted. */
    struct FitShown { int phase = 0; bool checked = false; float heard = 0, voice = -INFINITY, inDb = 0, outDb = 0, truePeak = -INFINITY; bool limiterLast = false; };
    FitShown fitNow() const;
    /** Hear the voice anew and fit the look to it again. */
    void refit();
    /** How much louder a look makes a voice that comes in at `fitLevel` (the measured table): the first guess of the gain after it. */
    float riseOf (int lookIndex) const { return riseFor (lookIndex); }
    /** A/B: the voice as it was recorded, lined up, as loud as the look (the look is fitted to it). For listening only, never saved. */
    void setHearRecorded (bool on) { recorded = on; }
    bool hearingRecorded() const { return recorded.load(); }

    // ---- the agreements: (1) the De-esser knows the EQ added air, (2) the Compressor leaves what the Rider evened, (3) the Reverb steps
    //      back when the Delay is thrown. Each its own switch; all off, the Rack is the stages one after the other. ----
    bool agreementOn (int i) const { return i >= 0 && i < rack::numAgreements && agreeParams[i]->getValue() > 0.5f; }
    /** How much quieter the Compressor hears its input under agreement 2, in dB. */
    static constexpr float evenedDb = 4.0f;
    /** How far the Reverb steps back under agreement 3, in dB. */
    static constexpr float throwDuckDb = 18.0f;

    // ---- the six words, message thread ----
    /** The controls a word reaches in this Rack now, in the path's order. */
    std::vector<rack::WordTarget> wordTargets (int word) const;
    float wordAt (int word) const;

    /** The take: every 16 ms, the Rack's input (lined up with its output), its output, and what the open stage does (its output against its
        input, lined up), in dB; stage -999 when there was nothing to tell. Also the output's air (over 7 kHz) and body (under 300 Hz), and
        whether the ear heard an S. Filled while the window listens. */
    struct TakeFrame { float in = -200, out = -200, stage = -999, air = -200, body = -200; bool s = false; };
    std::vector<TakeFrame> popTakeFrames();
    std::atomic<int> watch { -1 };
    /** The lane is open: the ear listens and the take is kept. */
    std::atomic<bool> listening { false };

    /** What the one ear says, for the lane. */
    struct EarShown
    {
        std::atomic<bool> voice { false }, minor { false }, claimed { false }, hostKnown { false };
        std::atomic<int> root { -1 }, breaths { 0 }, ss { 0 };
        std::atomic<double> bpm { 0 };
        std::atomic<float> momentary { -INFINITY }, shortTerm { -INFINITY }, integrated { -INFINITY }, truePeak { -INFINITY };
    } ear;
    double earLowest() const { return earSettings.lowest; }
    /** How much of one core the Rack takes, over the last second played. */
    std::atomic<double> cpu { 0 };

protected:
    void prepareEngine (double fs) override;
    bool wouldChangeLatency() const override { return pending.load() != nullptr || line->latency() != reported; }
    void applyParameters (bool withLatency) override;
    int engineLatency() const override { return reported; }
    void processEngine (float* L, float* R, int n) override;

private:
    void timerCallback() override { service(); }
    void publish();
    void target (int place, bool fromStage = true);      // fromStage: the slots take the stage's values
    void setListenOf (int place, rack::Listen);
    void startMix (int place, rack::Stage&) const;
    float mixTarget (int place, const rack::Stage&) const;
    static std::vector<aemon::Preset> factoryPresets();

    std::array<rack::StagePtr, rack::places> shown;      // message thread: what the window and the state see
    std::array<std::array<rack::SlotParameter*, rack::slots>, rack::places> slotParams {};
    std::array<juce::RangedAudioParameter*, rack::pathPlaces> mixParams {}, deltaParams {};
    std::array<juce::RangedAudioParameter*, rack::places> onParams {};      // the dot of each line: off, the sound passes lined up (the stage keeps working)
    juce::RangedAudioParameter *sendParams[2] {}, *feedParam = nullptr, *wordParams[rack::numWords] {};
    juce::RangedAudioParameter *fitParam = nullptr, *fitInParam = nullptr, *fitOutParam = nullptr, *agreeParams[rack::numAgreements] {};
    /** Agreements 1 and 2 are what a stage listens to: set on the message thread when a switch moves. */
    void syncAgreements(); std::atomic<bool> agreementsLate { false };
    float duckNow = 1, echoTop = 0, winPeak = 0, lastPeak = 0, sendRest = -60; bool throwHeld = false; int throwLeft = 0;
    int64_t echoFrom = -1, underFor = 0;
    // fit to my voice: the look chosen, what was heard of the voice, and the check of the fit on the look itself
    int look = -1;
    std::atomic<int> fitPhase { 0 }; std::atomic<bool> fitChecked { false }, refineWanted { false }, rehear { false }, recorded { false };
    std::atomic<float> voiceLufs { -INFINITY }, heardSec { 0 }, outPeak { -INFINITY }; std::atomic<float> riseNow { 0 };
    rack::LightLoudness hearIn, refIn, refOut;
    int64_t playedN = 0, firstSound = -1, refineFrom = -1, refineUntil = -1; int refineStage = 0; bool voiceDone = false;
    float ginNow = 1, goutNow = 1, recordedNow = 0;
    void setFitGains (float inDb, float outDb);
    float riseFor (int lookIndex) const;
    /** A word moved, on whatever thread moved it (a hand, the DAW, undo): the controls it reaches follow at once, as a slot's stage does. */
    void parameterChanged (const juce::String& id, float) override;
    void aimWords();
    void applyWords();
    void wordsRestored();
    std::array<rack::Aim, rack::maxAims> aims; int numAims = 0; juce::SpinLock aimLock;
    float wordSeen[rack::numWords] {};      // the words as they were last applied
    std::atomic<bool> wordsLate { false }, loading { false };
    std::map<juce::String, float> loadedBases;      // from a saved state, for the controls after it

    rack::Line* line = nullptr; std::atomic<rack::Line*> pending { nullptr }, garbage { nullptr };
    std::atomic<bool> started { false };
    std::atomic<double> tail { 0 };
    double fsNow = 48000; int blockNow = 4096, reported = 0, chans = 2; bool prepared = false;

    // audio thread
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> work, sendIn[2], sendOut[2];
    rack::PairDelay rackDry, pathDry, sendLate[2], feedLate;
    float sendNow[2] { 0, 0 }, feedNow = 0, bypassNow = 0;
    std::atomic<int> solo { -1 };
    float soloG[3] { 1, 1, 1 };      // the path, the echo, the space, as solo has them
    void soloTargets (float* to) const;
    // the lane's feed
    aemon::ear::Ear listener; aemon::ear::Settings earSettings; bool earOn = false; int64_t lastBreath = -1; bool wasS = false;
    juce::AudioBuffer<float> scratch;
    juce::AbstractFifo takeFifo { 2048 }; std::array<TakeFrame, 2048> takeBuf {};
    int frameLen = 768, framePos = 0, watched = -1; double sumIn = 0, sumOut = 0, sumSIn = 0, sumSOut = 0, sumAir = 0, sumBody = 0;
    float airK = 0, bodyK = 0, airZ[2] {}, bodyZ[2] {}; bool sInFrame = false;
    double busy = 0, played = 0;
};
