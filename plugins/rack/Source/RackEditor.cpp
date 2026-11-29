// Aemon Rack: the lane (Pro). AGPL-3.0-or-later.
#include "RackEditor.h"

using namespace aemon;
using rack::pathPlaces; using rack::send1; using rack::send2; using rack::places;

namespace
{
    const juce::String dot = juce::String::charToString (0xb7), delta = juce::String::charToString (0x394), flat = juce::String::charToString (0x266d);
    juce::String keyName (int root, bool minor)
    {
        static const char* n[] { "C", "D_", "D", "E_", "E", "F", "G_", "G", "A_", "A", "B_", "B" };
        if (root < 0 || root > 11) return "no key yet";
        return juce::String (n[root]).replace ("_", flat) + (minor ? " minor" : " major");
    }
    juce::String nameOf (const juce::String& kind) { auto* k = rack::kindOf (kind); return k != nullptr ? juce::String (k->name) : kind; }
    juce::String ms (double samples, double fs) { return juce::String (1000.0 * samples / fs, 1) + " ms"; }
    float dbOf (float peak) { return peak > 1.0e-6f ? juce::Decibels::gainToDecibels (peak) : -120.0f; }
}

namespace rackui
{
// ---- the take: the last 12 seconds, in and out, and what the open stage does ------------------------------------------------------
class Take : public juce::Component, public HelpProvider
{
public:
    static constexpr int length = 750;      // frames of 16 ms
    std::vector<RackProcessor::TakeFrame> frames; bool hold = false; juce::String stage;
    void push (const std::vector<RackProcessor::TakeFrame>& f)
    {
        if (hold || f.empty()) return;
        frames.insert (frames.end(), f.begin(), f.end());
        if ((int) frames.size() > length) frames.erase (frames.begin(), frames.begin() + ((long) frames.size() - length));
        repaint();
    }
    juce::String caption() const
    {
        if (stage.isEmpty()) return "The Rack on the take: the voice as it came in, and what comes out";
        float most = 0, sum = 0; int n = 0;
        for (auto& f : frames) if (f.stage > -900.0f && f.in > -50.0f) { if (std::abs (f.stage) > std::abs (most)) most = f.stage; sum += f.stage; ++n; }
        if (n == 0) return stage + " on the take: nothing heard yet";
        const float avg = sum / (float) n;
        if (std::abs (most) < 0.05f) return stage + " on the take: 0.0 dB, it leaves the level as it is";
        return stage + " on the take: " + (most < 0 ? "takes " : "adds ") + txt::num (std::abs (most)) + " dB at most, " + txt::num (std::abs (avg)) + " on average";
    }
    void mouseDown (const juce::MouseEvent&) override { hold = ! hold; repaint(); }
    juce::String getHelpText() const override { return "The last 12 seconds: teal the voice as it came in (lined up with what comes out), amber what comes out, the line on top what the open stage does. Click to hold."; }
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat(); drawWell (g, b, 8);
        auto r = b.reduced (14, 10); auto foot = r.removeFromBottom (16); r.removeFromBottom (4);
        auto top = r.removeFromTop (r.getHeight() * 0.22f);
        const float mid = r.getCentreY(), half = r.getHeight() * 0.5f;
        auto x = [&] (int i) { return r.getX() + r.getWidth() * (float) i / (float) (length - 1); };
        auto h = [&] (float db) { return half * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f); };
        const int off = length - (int) frames.size();
        juce::Path out, in;
        for (int pass = 0; pass < 2; ++pass)
        {
            auto& p = pass == 0 ? out : in;
            for (int i = 0; i < (int) frames.size(); ++i) { const float v = h (pass == 0 ? frames[(size_t) i].out : frames[(size_t) i].in); if (i == 0) p.startNewSubPath (x (off + i), mid - v); else p.lineTo (x (off + i), mid - v); }
            for (int i = (int) frames.size() - 1; i >= 0; --i) { const float v = h (pass == 0 ? frames[(size_t) i].out : frames[(size_t) i].in); p.lineTo (x (off + i), mid + v); }
            p.closeSubPath();
        }
        g.setColour (col::ember.withAlpha (0.55f)); g.fillPath (out);
        g.setColour (col::phosphor.withAlpha (0.85f)); g.strokePath (in, juce::PathStrokeType (1.1f));
        g.setColour (col::phosphor.withAlpha (0.35f)); g.fillRect (r.getX(), mid, r.getWidth(), 1.0f);
        // what the open stage does, on top: 0 dB at the top line, down as it takes
        if (stage.isNotEmpty())
        {
            juce::Path s; bool started = false;
            for (int i = 0; i < (int) frames.size(); ++i)
            {
                const auto& f = frames[(size_t) i]; if (f.stage < -900.0f || f.in < -50.0f) { started = false; continue; }
                const float y = top.getY() + top.getHeight() * 0.5f - juce::jlimit (-1.0f, 1.0f, f.stage / 12.0f) * top.getHeight() * 0.5f;
                if (! started) s.startNewSubPath (x (off + i), y); else s.lineTo (x (off + i), y); started = true;
            }
            g.setColour (col::sigHot); g.strokePath (s, juce::PathStrokeType (1.4f));
        }
        drawEngraved (g, caption(), foot, 10.0f, col::sigHot, juce::Justification::centredLeft, 0.08f);
        drawEngraved (g, hold ? "held: click to go on" : "the last 12 s " + dot + " click to hold", foot, 10.0f, col::bone3, juce::Justification::centredRight, 0.08f);
    }
};

// ---- one line of the path, or a send -------------------------------------------------------------------------------------------------
class PathList;
class Row : public juce::Component, public HelpProvider
{
public:
    Row (RackEditor& e, int p) : ed (e), place (p) { setRepaintsOnMouseActivity (true); }
    RackEditor& ed; const int place; float inDb = -120, outDb = -120; bool chosen = false;
    bool isSend() const { return place >= send1; }
    // the columns, from the right
    juce::Rectangle<int> handle() const { return { 0, 0, 22, getHeight() }; }
    juce::Rectangle<int> dotArea() const { return { 24, 0, 18, getHeight() }; }
    juce::Rectangle<int> delayArea() const { return { getWidth() - 58, 0, 52, getHeight() }; }
    juce::Rectangle<int> mixArea() const { return { getWidth() - 120, 0, 58, getHeight() }; }
    juce::Rectangle<int> soloArea() const { return { getWidth() - 150, 0, 26, getHeight() }; }
    juce::Rectangle<int> deltaArea() const { return { getWidth() - 178, 0, 26, getHeight() }; }
    juce::Rectangle<int> meterArea() const { return { getWidth() - 204, 6, 20, getHeight() - 12 }; }

    juce::String words() const
    {
        auto& r = ed.rack; juce::String w = r.presetOf (place);
        if (w.isEmpty()) { if (auto* k = rack::kindOf (r.kindAt (place))) w = k->does; }
        const int c = r.changesFromPreset (place); if (c > 0) w << " " << dot << " " << c << (c == 1 ? " change" : " changes");
        if (r.canListen (place)) { const auto l = r.listenOf (place); if (l.kind == rack::Listen::daw) w << " " << dot << " hears the DAW"; else if (l.kind >= rack::Listen::inputOf) w << " " << dot << " hears " << nameOf (r.kindAt (l.place)) << (l.kind == rack::Listen::outputOf ? " out" : " in"); }
        return w;
    }
    juce::String levelText() const
    {
        if (! isSend()) return txt::num (ed.rack.real (("mix" + juce::String (place + 1)).toRawUTF8()), 0);
        const float v = ed.rack.real (place == send1 ? "send1" : "send2"); return v <= -60.0f ? juce::String ("off") : txt::db (v);
    }
    juce::String text() const { return nameOf (ed.rack.kindAt (place)) + " " + dot + " " + words() + " " + dot + " " + levelText() + (isSend() ? "" : " %") + " " + dot + " " + ms (ed.rack.latencyOf (place), ed.rack.getSampleRate() > 0 ? ed.rack.getSampleRate() : 48000.0); }

    juce::String getHelpText() const override
    {
        return isSend() ? "A send beside the path: fed from its end, added back lined up. Drag the level; S plays only what it adds; right-click for more."
                        : "A stage: the dot switches it off (the sound passes, lined up), " + delta + " plays only what it takes, S plays it alone, drag the mix. Drag the handle to move it; right-click for more.";
    }
    void paint (juce::Graphics& g) override
    {
        auto& r = ed.rack; auto b = getLocalBounds().toFloat().reduced (0.5f, 2.0f);
        g.setColour (isMouseOver (true) ? col::basalt3 : col::basalt2); g.fillRoundedRectangle (b, 6.0f);
        g.setColour (chosen ? col::ember : col::line); g.drawRoundedRectangle (b, 6.0f, chosen ? 1.4f : 1.0f);
        const float hgt = (float) getHeight(); const float th = juce::jlimit (10.0f, 14.0f, hgt * 0.44f);
        if (! isSend()) { g.setColour (col::bone3); for (int i = 0; i < 3; ++i) g.fillRect (8.0f, hgt * 0.5f - 4.0f + 3.5f * (float) i, 8.0f, 1.2f); }
        const bool on = r.stageOn (place);
        g.setColour (on ? col::sigOk : col::bone3.withAlpha (0.5f)); g.fillEllipse (juce::Rectangle<float> (9, 9).withCentre (dotArea().toFloat().getCentre()));
        g.setFont (Fonts::textMedium (th)); g.setColour (on ? col::bone1 : col::bone3);
        g.drawText (nameOf (r.kindAt (place)), juce::Rectangle<int> (48, 0, 108, getHeight()), juce::Justification::centredLeft);
        g.setFont (Fonts::text (th - 1.5f)); g.setColour (col::bone2);
        g.drawText (words(), juce::Rectangle<int> (158, 0, meterArea().getX() - 164, getHeight()), juce::Justification::centredLeft, true);
        // meters: in and out
        auto m = meterArea().toFloat();
        for (int side = 0; side < 2; ++side)
        {
            auto bar = m.withWidth (7).translated (side * 10.0f, 0); g.setColour (col::groove); g.fillRect (bar);
            const float v = juce::jlimit (0.0f, 1.0f, ((side == 0 ? inDb : outDb) + 60.0f) / 60.0f);
            g.setColour (side == 0 ? col::phosphor : ((side == 0 ? inDb : outDb) > -1.0f ? col::sigHot : col::ember)); g.fillRect (bar.withTop (bar.getBottom() - bar.getHeight() * v));
        }
        g.setFont (Fonts::mono (th - 1.0f));
        if (! isSend()) { const bool d = r.real (("delta" + juce::String (place + 1)).toRawUTF8()) > 0.5f; g.setColour (d ? col::emberHi : col::bone3); g.drawText (delta, deltaArea(), juce::Justification::centred); }
        g.setColour (r.soloOf() == place ? col::emberHi : col::bone3); g.drawText ("S", soloArea(), juce::Justification::centred);
        g.setColour (col::bone1); g.drawText (levelText(), mixArea(), juce::Justification::centredRight);
        g.setColour (col::bone2); g.drawText (juce::String (1000.0 * r.latencyOf (place) / (r.getSampleRate() > 0 ? r.getSampleRate() : 48000.0), 1), delayArea(), juce::Justification::centredRight);
    }
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (! mixArea().contains (e.getPosition())) return;
        if (isSend()) ed.setSendDb (place - send1, 0.0f); else ed.setMix (place, 100.0f);
    }
private:
    enum class Drag { none, move, level } drag = Drag::none;
    float startValue = 0; juce::RangedAudioParameter* levelParam = nullptr;
};

/** A line that adds a stage or a send. */
class AddRow : public juce::Component, public HelpProvider
{
public:
    explicit AddRow (RackEditor& e) : ed (e) { setRepaintsOnMouseActivity (true); }
    RackEditor& ed;
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (0.5f, 3.0f); juce::Path p; p.addRoundedRectangle (b, 6.0f);
        juce::Path dashed; const float d[] { 5, 4 }; juce::PathStrokeType (1.0f).createDashedStroke (dashed, p, d, 2);
        g.setColour (isMouseOver() ? col::bone2 : col::line); g.fillPath (dashed);
        g.setFont (Fonts::text (12.5f)); g.setColour (col::bone2);
        g.drawText ("+ add a stage or a send " + dot + " drag to reorder " + dot + " right-click for more", getLocalBounds(), juce::Justification::centred);
    }
    void mouseDown (const juce::MouseEvent&) override { ed.addMenu (*this); }
    juce::String getHelpText() const override { return "Add a stage at the end of the path, or a send beside it."; }
};

class PathList : public juce::Component
{
public:
    explicit PathList (RackEditor& e) : ed (e), add (e)
    {
        for (int p = 0; p < places; ++p) { rows.push_back (std::make_unique<Row> (e, p)); addChildComponent (*rows.back()); }
        addAndMakeVisible (add);
    }
    RackEditor& ed; std::vector<std::unique_ptr<Row>> rows; AddRow add; int dropAt = -1, dragging = -1; float pathTop = 0, sendTop = 0; int rowH = 32;
    void resized() override
    {
        int n = 0; for (int p = 0; p < pathPlaces; ++p) n += ed.rack.kindAt (p).isNotEmpty() ? 1 : 0;
        int s = 0; for (int p = send1; p < places; ++p) s += ed.rack.kindAt (p).isNotEmpty() ? 1 : 0;
        rowH = juce::jlimit (22, 34, (getHeight() - 52) / juce::jmax (1, n + s + 1));
        int y = 20; pathTop = (float) y;
        for (int p = 0; p < pathPlaces; ++p) { auto& r = *rows[(size_t) p]; r.setVisible (ed.rack.kindAt (p).isNotEmpty()); if (r.isVisible()) { r.setBounds (0, y, getWidth(), rowH); y += rowH; } }
        y += 6; sendTop = (float) y; y += 18;
        for (int p = send1; p < places; ++p) { auto& r = *rows[(size_t) p]; r.setVisible (ed.rack.kindAt (p).isNotEmpty()); if (r.isVisible()) { r.setBounds (22, y, getWidth() - 22, rowH); y += rowH; } }
        add.setBounds (0, y + 4, getWidth(), juce::jmin (30, rowH));
    }
    void paint (juce::Graphics& g) override
    {
        drawEngraved (g, "the path", { 0, 0, 200, 16 }, 10.0f, col::bone3, juce::Justification::centredLeft);
        drawEngraved (g, "in " + dot + " out " + dot + " " + delta + " " + dot + " solo " + dot + " mix " + dot + " ms", { (float) getWidth() - 260, 0, 260, 16 }, 10.0f, col::bone3, juce::Justification::centredRight, 0.1f);
        drawEngraved (g, "sends, in parallel", { 0, sendTop, 240, 16 }, 10.0f, col::bone3, juce::Justification::centredLeft);
        g.setColour (col::line); g.fillRect (8.0f, sendTop + 18.0f, 1.0f, (float) add.getY() - sendTop - 22.0f);
    }
    void paintOverChildren (juce::Graphics& g) override
    {
        if (dropAt < 0) return;
        int y = 20; for (int p = 0; p < pathPlaces && p < dropAt; ++p) if (ed.rack.kindAt (p).isNotEmpty()) y += rowH;
        if (dropAt > dragging) y += rowH;
        g.setColour (col::ember); g.fillRect (0, y - 1, getWidth(), 2);
    }
    int placeAt (float y) const
    {
        int n = 0; for (int p = 0; p < pathPlaces; ++p) n += ed.rack.kindAt (p).isNotEmpty() ? 1 : 0;
        return juce::jlimit (0, juce::jmax (0, n - 1), (int) std::floor ((y - pathTop) / (float) rowH));
    }
};

void Row::mouseDown (const juce::MouseEvent& e)
{
    const auto at = e.getPosition();
    if (e.mods.isPopupMenu()) { ed.menuFor (place, *this); return; }
    if (! isSend() && handle().contains (at)) { drag = Drag::move; if (auto* l = dynamic_cast<PathList*> (getParentComponent())) l->dragging = place; return; }
    if (dotArea().contains (at)) { ed.toggleOn (place); return; }
    if (! isSend() && deltaArea().contains (at)) { ed.toggleDelta (place); return; }
    if (soloArea().contains (at)) { ed.solo (ed.rack.soloOf() == place ? -1 : place); repaint(); return; }
    if (mixArea().contains (at))
    {
        levelParam = ed.rack.apvts.getParameter (isSend() ? (place == send1 ? "send1" : "send2") : "mix" + juce::String (place + 1));
        if (levelParam != nullptr) { drag = Drag::level; startValue = levelParam->getValue(); ed.begin(); levelParam->beginChangeGesture(); }
        return;
    }
    ed.open (place);
}

void Row::mouseDrag (const juce::MouseEvent& e)
{
    if (drag == Drag::level && levelParam != nullptr)
    {
        const float v = juce::jlimit (0.0f, 1.0f, startValue - (float) e.getDistanceFromDragStartY() * (e.mods.isShiftDown() ? 0.001f : 0.005f));
        levelParam->setValueNotifyingHost (v); repaint();
    }
    else if (drag == Drag::move)
        if (auto* l = dynamic_cast<PathList*> (getParentComponent())) { l->dropAt = l->placeAt ((float) e.getEventRelativeTo (l).getPosition().y); l->repaint(); }
}

void Row::mouseUp (const juce::MouseEvent&)
{
    if (drag == Drag::level && levelParam != nullptr) { levelParam->endChangeGesture(); ed.end(); }
    if (drag == Drag::move)
        if (auto* l = dynamic_cast<PathList*> (getParentComponent()))
        {
            const int to = l->dropAt; l->dropAt = -1; l->dragging = -1; l->repaint();
            if (to >= 0 && to != place) ed.move (place, to);
        }
    drag = Drag::none; levelParam = nullptr;
}

// ---- the open stage: all its controls, here ------------------------------------------------------------------------------------------
class Controls : public juce::Component
{
public:
    std::vector<std::unique_ptr<juce::Component>> items; std::vector<juce::String> names;
    std::vector<std::unique_ptr<juce::ParameterAttachment>> atts;
    static constexpr int cellW = 88, cellH = 96;
    void layout (int width)
    {
        const int per = juce::jmax (1, width / cellW);
        for (size_t i = 0; i < items.size(); ++i)
        {
            const int cx = (int) i % per, cy = (int) i / per; auto cell = juce::Rectangle<int> (cx * cellW, cy * cellH, cellW, cellH);
            if (dynamic_cast<Knob*> (items[i].get()) != nullptr) items[i]->setBounds (cell.withTrimmedTop (4).withHeight (76).reduced (8, 0));
            else items[i]->setBounds (cell.withTrimmedTop (22).withHeight (30).reduced (6, 0));
        }
        setSize (width, ((int) items.size() + per - 1) / per * cellH + 4);
    }
    void paint (juce::Graphics& g) override
    {
        for (size_t i = 0; i < items.size(); ++i)
        {
            auto c = items[i]->getBounds(); auto r = juce::Rectangle<int> (c.getCentreX() - cellW / 2, c.getY() - (dynamic_cast<Knob*> (items[i].get()) != nullptr ? 4 : 22) + cellH - 18, cellW, 14);
            g.setFont (Fonts::label (9.5f)); g.setColour (col::bone3); g.drawFittedText (names[i].toUpperCase(), r, juce::Justification::centred, 1, 0.7f);
        }
    }
};

class StagePanel : public juce::Component
{
public:
    explicit StagePanel (RackEditor& e) : ed (e)
    {
        for (auto* b : { &presets, &listens, &hear, &mine, &reset }) addAndMakeVisible (*b);
        addAndMakeVisible (view); view.setViewedComponent (&controls, false); view.setScrollBarsShown (true, false); view.setScrollBarThickness (8);
        presets.help = "The stage's presets, its own and yours (the same as the plugin alone has)."; listens.help = "What the stage listens to: its own input, the DAW's sidechain, or a stage before it.";
        hear.help = "Hear only what this stage takes (or adds)."; mine.help = "Save this stage's setting as your preset: the plugin alone will have it too."; reset.help = "Back to the preset.";
        presets.onClick = [this] { menu (0); }; listens.onClick = [this] { menu (1); };
        hear.onClick = [this] { ed.toggleDelta (place); }; reset.onClick = [this] { ed.resetStage (place); };
        mine.onClick = [this] { askName ("Save as my " + nameOf (ed.rack.kindAt (place)).toLowerCase(), "My " + nameOf (ed.rack.kindAt (place)).toLowerCase(), [this] (juce::String n) { ed.saveStageAs (place, n); }); };
        reset.small = true;
    }
    RackEditor& ed; int place = -1; const void* built = nullptr;
    Button presets { "Presets" }, listens { "Listens to" }, hear { delta + "  what it takes", true }, mine { "Save as mine" }, reset { "reset" };
    juce::Viewport view; Controls controls;

    void build (int p)
    {
        place = p; controls.items.clear(); controls.names.clear(); controls.atts.clear();
        auto* stage = ed.rack.stageAt (p); built = stage;
        if (stage != nullptr)
        {
            int k = 0;
            for (auto* prm : stage->getParameters())
            {
                auto* q = dynamic_cast<juce::RangedAudioParameter*> (prm); if (q == nullptr) continue;
                auto* slot = ed.rack.slot (p, k++);
                if (q->getParameterID() == "bypass") continue;      // the dot of its line
                if (dynamic_cast<juce::AudioParameterBool*> (q) != nullptr)
                {
                    auto b = std::make_unique<Button> ("on", true); b->small = true; b->setClickingTogglesState (false); b->help = q->getName (60);
                    auto* bp = b.get();
                    auto att = std::make_unique<juce::ParameterAttachment> (*slot, [bp] (float v) { bp->setToggleState (v > 0.5f, juce::dontSendNotification); }); att->sendInitialUpdate();
                    auto* a = att.get(); bp->onClick = [this, bp, a] { ed.begin(); a->setValueAsCompleteGesture (bp->getToggleState() ? 0.0f : 1.0f); ed.end(); ed.refresh(); };
                    controls.atts.push_back (std::move (att)); controls.addAndMakeVisible (*b); controls.items.push_back (std::move (b));
                }
                else
                {
                    Knob::Options o; o.style = Knob::Style::compact; o.name = q->getName (40); o.help = q->getName (60);
                    auto kn = std::make_unique<Knob> (*slot, o); kn->onGestureStart = [this] { ed.begin(); }; kn->onGestureEnd = [this] { ed.end(); ed.refresh(); };
                    controls.addAndMakeVisible (*kn); controls.items.push_back (std::move (kn));
                }
                controls.names.push_back (q->getName (40));
            }
        }
        resized(); repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16, 12); r.removeFromTop (22);
        auto bar = r.removeFromTop (30);
        // the buttons share the bar: presets, what it hears, what it takes, save as mine
        listens.setVisible (ed.rack.canListen (place)); hear.setVisible (place >= 0 && place < pathPlaces);
        std::vector<std::pair<juce::Component*, int>> parts { { &presets, 3 } };
        if (listens.isVisible()) parts.push_back ({ &listens, 4 });
        if (hear.isVisible()) parts.push_back ({ &hear, 4 });
        parts.push_back ({ &mine, 4 });
        int weight = 0; for (auto& part : parts) weight += part.second;
        const int room = bar.getWidth() - 8 * ((int) parts.size() - 1);
        for (size_t i = 0; i < parts.size(); ++i) { parts[i].first->setBounds (bar.removeFromLeft (i + 1 == parts.size() ? bar.getWidth() : room * parts[i].second / weight)); bar.removeFromLeft (8); }
        reset.setBounds (getLocalBounds().reduced (16, 10).removeFromTop (20).removeFromRight (54));
        r.removeFromTop (10); view.setBounds (r); controls.layout (r.getWidth() - 10);
    }
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat(); g.setColour (col::basalt1); g.fillRoundedRectangle (b, 10.0f); g.setColour (col::lineSoft); g.drawRoundedRectangle (b.reduced (0.5f), 10.0f, 1.0f);
        auto r = getLocalBounds().reduced (16, 10).removeFromTop (20).toFloat();
        if (ed.rack.stageAt (place) == nullptr) { drawEngraved (g, "click a line of the path to open its stage here", r, 10.5f, col::bone3, juce::Justification::centredLeft); return; }
        drawEngraved (g, nameOf (ed.rack.kindAt (place)) + " " + dot + " open in the lane", r, 11.0f, col::ember, juce::Justification::centredLeft);
        const int c = ed.rack.changesFromPreset (place);
        g.setFont (Fonts::text (12.0f)); g.setColour (col::bone2);
        g.drawText ("from \"" + ed.rack.presetOf (place) + "\" " + dot + " " + (c == 0 ? juce::String ("as it is") : juce::String (c) + (c == 1 ? " change" : " changes")), r.withTrimmedRight (62), juce::Justification::centredRight);
        listens.setButtonText (listenText());
        hear.setToggleState (place < pathPlaces && ed.rack.real (("delta" + juce::String (place + 1)).toRawUTF8()) > 0.5f, juce::dontSendNotification); hear.lamp = hear.getToggleState();
    }
    juce::String listenText() const
    {
        const auto l = ed.rack.listenOf (place);
        if (l.kind == rack::Listen::daw) return "Hears: the DAW";
        if (l.kind >= rack::Listen::inputOf) return "Hears: " + nameOf (ed.rack.kindAt (l.place)) + (l.kind == rack::Listen::outputOf ? " out" : " in");
        return "Hears: itself";
    }
    void menu (int which)
    {
        juce::PopupMenu m; auto& r = ed.rack; const int p = place;
        if (which == 0)
        {
            auto* ps = r.stagePresets (p); if (ps == nullptr) return;
            juce::PopupMenu mineM; std::map<juce::String, juce::PopupMenu> cats;
            for (auto& q : ps->factoryPresets) { const auto n = q.name; cats[q.category.isEmpty() ? juce::String ("Presets") : q.category].addItem (n, true, n == ps->current.name, [this, p, n] { ed.choosePreset (p, n); }); }
            for (auto& [c, sub] : cats) m.addSubMenu (c, sub);
            for (auto& q : ps->userPresets) { const auto n = q.name; mineM.addItem (n, true, n == ps->current.name, [this, p, n] { ed.choosePreset (p, n); }); }
            if (mineM.getNumItems() > 0) m.addSubMenu ("Mine", mineM);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presets));
        }
        else { ed.menuFor (p, listens); }
    }
    static void askName (const juce::String& title, const juce::String& start, std::function<void (juce::String)> done)
    {
        auto* w = new juce::AlertWindow (title, "A name:", juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", start); w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey)); w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([w, done] (int r) { if (r == 1 && w->getTextEditorContents ("name").trim().isNotEmpty()) done (w->getTextEditorContents ("name").trim()); }), true);
    }
};

// ---- the one ear, at the bottom ------------------------------------------------------------------------------------------------------
class EarLine : public juce::Component, public HelpProvider
{
public:
    explicit EarLine (RackEditor& e) : ed (e) {}
    RackEditor& ed; juce::String left, right; juce::Rectangle<int> keyAt;
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat(); g.setColour (col::basalt1); g.fillRoundedRectangle (b, 6.0f);
        auto r = getLocalBounds().reduced (14, 0);
        drawEngraved (g, "one ear", r.removeFromLeft (70).toFloat(), 10.0f, col::bone3, juce::Justification::centredLeft);
        g.setFont (Fonts::mono (12.5f)); g.setColour (col::bone1);
        g.drawText (right, r, juce::Justification::centredRight); g.setColour (col::phosphor); g.drawText (left, r, juce::Justification::centredLeft);
        keyAt = r.withWidth (360);
    }
    void mouseDown (const juce::MouseEvent& e) override { if (keyAt.contains (e.getPosition())) ed.lockKey (ed.rack.pluginState.ui.getProperty ("keyLock").toString().isEmpty()); }
    juce::String getHelpText() const override { return "What the one ear hears, once, before the first stage. Click the key to lock it. Tempo is the DAW's, never guessed."; }
};

class Lane : public juce::Component
{
public:
    explicit Lane (RackEditor& e) : ed (e), list (e), panel (e), ear (e) { for (auto* c : std::initializer_list<juce::Component*> { &take, &list, &panel, &ear }) addAndMakeVisible (c); }
    RackEditor& ed; Take take; PathList list; StagePanel panel; EarLine ear;
    void resized() override
    {
        auto r = getLocalBounds().reduced (16, 10);
        ear.setBounds (r.removeFromBottom (30)); r.removeFromBottom (8);
        take.setBounds (r.removeFromTop (juce::jmax (110, r.getHeight() / 5))); r.removeFromTop (10);
        list.setBounds (r.removeFromLeft (r.getWidth() * 47 / 100)); r.removeFromLeft (14);
        panel.setBounds (r);
    }
};

// ---- Simple: the voice is the window -------------------------------------------------------------------------------------------------
/** The voice large: as sung (teal) and what comes out (amber), the S marked, the air on top, the body under, the space behind (lilac).
    No modules on screen: tap a part to see what made it. A word touched lights where it acts. */
class Voice : public juce::Component, public HelpProvider
{
public:
    explicit Voice (RackEditor& e) : ed (e) {}
    static constexpr int length = 750;      // 12 s in frames of 16 ms
    RackEditor& ed; std::vector<RackProcessor::TakeFrame> frames; juce::StringArray lit; juce::String tapped;
    void push (const std::vector<RackProcessor::TakeFrame>& f)
    {
        if (f.empty()) return;
        frames.insert (frames.end(), f.begin(), f.end());
        if ((int) frames.size() > length) frames.erase (frames.begin(), frames.begin() + ((long) frames.size() - length));
        repaint();
    }
    struct Areas { juce::Rectangle<float> air, s, voice, body; };
    Areas areas() const
    {
        auto r = getLocalBounds().toFloat().reduced (16, 12); r.removeFromBottom (22);
        Areas a; a.air = r.removeFromTop (r.getHeight() * 0.13f); a.s = r.removeFromTop (18); a.body = r.removeFromBottom (r.getHeight() * 0.16f); a.voice = r;
        return a;
    }
    juce::String partAt (juce::Point<float> p) const
    {
        const auto a = areas();
        if (a.air.contains (p)) return "air";
        if (a.s.contains (p)) return "S";
        if (a.body.contains (p)) return "body";
        if (a.voice.contains (p))
        {
            // in a pause the space and the echoes are what is heard; on a word, its level
            const int i = juce::jlimit (0, length - 1, (int) ((p.x - a.voice.getX()) / a.voice.getWidth() * (float) (length - 1))) - (length - (int) frames.size());
            if (i >= 0 && i < (int) frames.size() && frames[(size_t) i].in < -50.0f) return "space";
            return "level";
        }
        return {};
    }
    void mouseDown (const juce::MouseEvent& e) override { const auto p = partAt (e.position); tapped = p == tapped ? juce::String() : p; repaint(); }
    juce::String getHelpText() const override { return "Your voice: teal as sung, amber what comes out, lilac the S and the space behind. Tap a part to see what made it."; }
    bool on (const char* part) const { return lit.contains (part) || tapped == part; }
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat(); drawWell (g, b, 10);
        const auto a = areas(); const int off = length - (int) frames.size();
        auto x = [&] (const juce::Rectangle<float>& r, int i) { return r.getX() + r.getWidth() * (float) (off + i) / (float) (length - 1); };
        auto glow = [&] (juce::Rectangle<float> r, const char* part)
        {
            if (! on (part)) return;
            g.setColour (col::ember.withAlpha (0.10f)); g.fillRoundedRectangle (r.expanded (4, 2), 6.0f);
            g.setColour (col::ember.withAlpha (0.8f)); g.drawRoundedRectangle (r.expanded (4, 2), 6.0f, 1.2f);
        };
        glow (a.air, "air"); glow (a.s, "S"); glow (a.body, "body"); glow (a.voice, "level");
        // the air on top and the body under: how much of each comes out, frame by frame
        for (int i = 0; i < (int) frames.size(); ++i)
        {
            const auto& f = frames[(size_t) i]; const float w = juce::jmax (1.0f, a.voice.getWidth() / (float) length + 0.5f);
            // against the whole voice, so that brighter or warmer shows as more, whatever the level
            const float rel = f.out > -70.0f ? 1.0f : 0.0f;
            const float ha = rel * a.air.getHeight() * juce::jlimit (0.0f, 1.0f, (f.air - f.out + 36.0f) / 36.0f), hb = rel * a.body.getHeight() * juce::jlimit (0.0f, 1.0f, (f.body - f.out + 24.0f) / 24.0f);
            g.setColour (col::ember.withAlpha (on ("air") ? 0.9f : 0.55f)); g.fillRect (x (a.air, i), a.air.getBottom() - ha, w, ha);
            g.setColour (col::ember.withAlpha (on ("body") ? 0.9f : 0.55f)); g.fillRect (x (a.body, i), a.body.getY(), w, hb);
            if (f.s) { g.setColour (col::lilac.withAlpha (on ("S") ? 1.0f : 0.75f)); g.fillRect (x (a.s, i), a.s.getY() + 4, w, a.s.getHeight() - 8); }
        }
        // the voice: as sung and what comes out, mirrored around its middle; the space behind, in the pauses
        const float mid = a.voice.getCentreY(), half = a.voice.getHeight() * 0.5f;
        auto h = [&] (float db) { return half * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f); };
        juce::Path out, in, space;
        for (int pass = 0; pass < 2; ++pass)
        {
            auto& p = pass == 0 ? out : in;
            for (int i = 0; i < (int) frames.size(); ++i) { const float v = h (pass == 0 ? frames[(size_t) i].out : frames[(size_t) i].in); if (i == 0) p.startNewSubPath (x (a.voice, i), mid - v); else p.lineTo (x (a.voice, i), mid - v); }
            for (int i = (int) frames.size() - 1; i >= 0; --i) { const float v = h (pass == 0 ? frames[(size_t) i].out : frames[(size_t) i].in); p.lineTo (x (a.voice, i), mid + v); }
            p.closeSubPath();
        }
        const bool sp = on ("space") || on ("echo");
        for (int i = 0; i < (int) frames.size(); ++i)
        {
            const auto& f = frames[(size_t) i]; if (f.in > -50.0f || f.out < -70.0f) continue;
            const float v = h (f.out); g.setColour (col::lilac.withAlpha (sp ? 0.55f : 0.3f));
            g.fillRect (x (a.voice, i), mid - v, juce::jmax (1.0f, a.voice.getWidth() / (float) length + 0.5f), 2 * v);
        }
        if (sp) { g.setColour (col::ember.withAlpha (0.8f)); g.drawRoundedRectangle (a.voice.expanded (4, 2), 6.0f, 1.2f); }
        g.setColour (col::ember.withAlpha (0.6f)); g.fillPath (out);
        g.setColour (col::phosphor.withAlpha (0.9f)); g.strokePath (in, juce::PathStrokeType (1.2f));
        // the names of the parts, on the left
        auto tag = [&] (juce::Rectangle<float> r, const juce::String& t, const char* part)
        { drawEngraved (g, t, r.withWidth (120).withHeight (14).translated (4, 2), 9.5f, on (part) ? col::emberHi : col::bone3, juce::Justification::centredLeft, 0.1f); };
        tag (a.air, "air", "air"); tag (a.s, "S", "S"); tag (a.voice, frames.empty() ? juce::String ("your voice: play the take") : juce::String ("your voice"), "level"); tag (a.body, "body", "body");
        auto foot = getLocalBounds().toFloat().reduced (16, 8).removeFromBottom (16);
        const auto said = tapped.isNotEmpty() ? ed.partText (tapped) : (lit.isEmpty() ? juce::String ("Tap a part of the voice to see what made it") : juce::String ("Lit: where the word acts"));
        drawEngraved (g, said, foot, 10.0f, tapped.isNotEmpty() || ! lit.isEmpty() ? col::emberHi : col::bone3, juce::Justification::centredLeft, 0.06f);
    }
};

/** One word: its two ends, a hand between them, the middle marked. Double-click goes back to the middle. */
class WordSlider : public juce::Component, public HelpProvider
{
public:
    WordSlider (RackEditor& e, int w) : ed (e), word (w) { setRepaintsOnMouseActivity (true); }
    RackEditor& ed; const int word; float startValue = 0; bool held = false;
    juce::Rectangle<float> track() const { return getLocalBounds().toFloat().reduced (14, 0).withTrimmedTop (22).withHeight (18); }
    float value() const { return ed.rack.wordAt (word); }
    void paint (juce::Graphics& g) override
    {
        const auto& w = rack::words()[(size_t) word]; auto t = track(); const float v = value();
        const bool can = ! ed.rack.wordTargets (word).empty();
        g.setFont (Fonts::textMedium (13.0f));
        g.setColour (v < 0 ? col::bone1 : col::bone3); g.drawText (w.left, getLocalBounds().reduced (14, 0).withHeight (20), juce::Justification::centredLeft);
        g.setColour (v > 0 ? col::bone1 : col::bone3); g.drawText (w.right, getLocalBounds().reduced (14, 0).withHeight (20), juce::Justification::centredRight);
        g.setColour (col::groove); g.fillRoundedRectangle (t.withSizeKeepingCentre (t.getWidth(), 4), 2.0f);
        g.setColour (col::bone3); g.fillRect (t.getCentreX() - 0.5f, t.getY() + 2, 1.0f, t.getHeight() - 4);
        const float px = t.getCentreX() + t.getWidth() * 0.5f * v / 100.0f;
        g.setColour (can ? col::ember : col::bone3.withAlpha (0.5f)); g.fillRect (juce::Rectangle<float>::leftTopRightBottom (std::min (px, t.getCentreX()), t.getCentreY() - 2, std::max (px, t.getCentreX()), t.getCentreY() + 2));
        g.setColour (held || isMouseOver() ? col::emberHi : (can ? col::bone1 : col::bone3)); g.fillEllipse (juce::Rectangle<float> (14, 14).withCentre ({ px, t.getCentreY() }));
        g.setFont (Fonts::text (11.0f)); g.setColour (col::bone3);
        g.drawText (ed.wordText (word).fromFirstOccurrenceOf (": ", false, false), getLocalBounds().reduced (14, 0).withTrimmedTop (42), juce::Justification::centredTop);
    }
    void mouseDown (const juce::MouseEvent&) override { held = true; startValue = value(); ed.touchWord (word, true); ed.begin(); if (auto* p = param()) p->beginChangeGesture(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float scale = (e.mods.isShiftDown() ? 0.2f : 1.0f) * 200.0f / track().getWidth();
        if (auto* p = param()) p->setValueNotifyingHost (p->convertTo0to1 (juce::jlimit (-100.0f, 100.0f, startValue + (float) e.getDistanceFromDragStartX() * scale)));
        repaint();
    }
    void mouseUp (const juce::MouseEvent&) override { if (auto* p = param()) p->endChangeGesture(); ed.end(); held = false; ed.touchWord (word, false); repaint(); }
    void mouseDoubleClick (const juce::MouseEvent&) override { ed.setWord (word, 0.0f); }
    juce::String getHelpText() const override
    {
        const auto& w = rack::words()[(size_t) word];
        return juce::String ("From ") + w.left + " to " + w.right + ". In the middle it moves nothing; touch it and the voice lights where it acts. Double-click for the middle.";
    }
private:
    juce::RangedAudioParameter* param() const { return ed.rack.apvts.getParameter (rack::wordId (word)); }
};

class Simple : public juce::Component
{
public:
    explicit Simple (RackEditor& e) : ed (e), voice (e), ear (e)
    {
        addAndMakeVisible (voice); addAndMakeVisible (ear);
        for (int i = 0; i < rack::numWords; ++i) { sliders.push_back (std::make_unique<WordSlider> (e, i)); addAndMakeVisible (*sliders.back()); }
    }
    RackEditor& ed; Voice voice; EarLine ear; std::vector<std::unique_ptr<WordSlider>> sliders;
    void resized() override
    {
        auto r = getLocalBounds().reduced (16, 10);
        auto words = r.removeFromBottom (juce::jmax (150, r.getHeight() / 4));
        ear.setBounds (r.removeFromBottom (30)); r.removeFromBottom (8);
        voice.setBounds (r);
        words.removeFromTop (6);
        const int cw = words.getWidth() / 3, ch = words.getHeight() / 2;
        for (int i = 0; i < rack::numWords; ++i) sliders[(size_t) i]->setBounds (words.getX() + (i % 3) * cw, words.getY() + (i / 3) * ch, cw, ch);
    }
};

// ---- Looks: which sound do I want? --------------------------------------------------------------------------------------------------
/** A card of the grid: one look, played on your voice when clicked. Before the voice is heard it waits. */
class Card : public juce::Component, public HelpProvider
{
public:
    Card (RackEditor& e, int i, juce::String mineName = {}) : ed (e), index (i), mine (std::move (mineName)) { setRepaintsOnMouseActivity (true); }
    RackEditor& ed; const int index; const juce::String mine;
    juce::String name() const { return mine.isNotEmpty() ? mine : rack::looks()[(size_t) index].name; }
    bool chosen() const { return mine.isEmpty() && ed.rack.lookChosen() == index; }
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (3); const bool ready = mine.isNotEmpty() || ed.cardsReady() == rack::numLooks;
        g.setColour (chosen() ? col::basalt3 : col::basalt1); g.fillRoundedRectangle (b, 8.0f);
        g.setColour (chosen() ? col::ember : (isMouseOver() ? col::line : col::lineSoft)); g.drawRoundedRectangle (b, 8.0f, chosen() ? 1.6f : 1.0f);
        auto r = b.reduced (12, 8);
        g.setFont (Fonts::textMedium (14.0f)); g.setColour (ready ? col::bone1 : col::bone3); g.drawText (name(), r.removeFromTop (20), juce::Justification::centredLeft);
        g.setFont (Fonts::text (11.0f)); g.setColour (col::bone3);
        const juce::String line = mine.isNotEmpty() ? juce::String ("mine") : (ready ? rack::looks()[(size_t) index].sentence.upToFirstOccurrenceOf (",", false, false) : juce::String ("listening to your voice..."));
        g.drawFittedText (line, r.toNearestInt(), juce::Justification::topLeft, 2);
    }
    void mouseUp (const juce::MouseEvent& e) override { if (! e.mouseWasDraggedSinceMouseDown()) { if (mine.isNotEmpty()) ed.chooseMine (mine); else ed.chooseLook (index); } }
    juce::String getHelpText() const override { return mine.isNotEmpty() ? "One of your looks. Click to hear your voice through it." : rack::looks()[(size_t) index].sentence + " Click to hear your voice through it, as loud as it came in."; }
};

/** The pad: darker / brighter across, closer / further up and down. It moves the words "bright" and "wide space". */
class Pad : public juce::Component, public HelpProvider
{
public:
    explicit Pad (RackEditor& e) : ed (e) {}
    RackEditor& ed;
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (2); g.setColour (col::groove); g.fillRoundedRectangle (b, 8.0f);
        g.setColour (col::lineSoft); g.drawLine (b.getCentreX(), b.getY() + 6, b.getCentreX(), b.getBottom() - 6); g.drawLine (b.getX() + 6, b.getCentreY(), b.getRight() - 6, b.getCentreY());
        g.setFont (Fonts::text (10.5f)); g.setColour (col::bone3);
        g.drawText ("darker", b.reduced (8), juce::Justification::centredLeft); g.drawText ("brighter", b.reduced (8), juce::Justification::centredRight);
        g.drawText ("further", b.reduced (8), juce::Justification::centredTop); g.drawText ("closer", b.reduced (8), juce::Justification::centredBottom);
        const float x = b.getCentreX() + b.getWidth() * 0.45f * ed.rack.wordAt (2) / 100.0f, y = b.getCentreY() - b.getHeight() * 0.45f * ed.rack.wordAt (4) / 100.0f;
        g.setColour (col::emberHi); g.fillEllipse (juce::Rectangle<float> (16, 16).withCentre ({ x, y }));
    }
    void mouseDown (const juce::MouseEvent& e) override { set (e); }
    void mouseDrag (const juce::MouseEvent& e) override { set (e); }
    void mouseDoubleClick (const juce::MouseEvent&) override { ed.setPad (0, 0); }
    juce::String getHelpText() const override { return "Across: darker or brighter. Up: further away, more space; down: closer, drier. Double-click: the look as it is made."; }
private:
    void set (const juce::MouseEvent& e)
    {
        auto b = getLocalBounds().toFloat().reduced (2);
        ed.setPad (juce::jlimit (-100.0f, 100.0f, ((float) e.x - b.getCentreX()) / (b.getWidth() * 0.45f) * 100.0f), juce::jlimit (-100.0f, 100.0f, (b.getCentreY() - (float) e.y) / (b.getHeight() * 0.45f) * 100.0f));
        repaint();
    }
};

class Looks : public juce::Component, public HelpProvider
{
public:
    explicit Looks (RackEditor& e) : ed (e), pad (e), held (e, 1), thrown (e, 5)
    {
        for (int i = 0; i < rack::numLooks; ++i) { cards.push_back (std::make_unique<Card> (e, i)); addAndMakeVisible (*cards.back()); }
        addAndMakeVisible (pad); addAndMakeVisible (held); addAndMakeVisible (thrown);
        for (auto* b : { &abButton, &fitButton, &againButton, &saveButton }) { addAndMakeVisible (*b); b->setColour (juce::TextButton::buttonColourId, col::basalt2); b->setColour (juce::TextButton::textColourOffId, col::bone1); }
        abButton.setClickingTogglesState (true); abButton.onClick = [this] { ed.hearRecorded (abButton.getToggleState()); };
        fitButton.onClick = [this] { ed.setFit (! ed.rack.fitOn()); refresh(); };
        againButton.onClick = [this] { ed.fitAgain(); };
        saveButton.onClick = [this] { StagePanel::askName ("Save the look", "My look", [this] (juce::String n) { ed.saveLook (n); refresh(); }); };
        refresh();
    }
    RackEditor& ed; std::vector<std::unique_ptr<Card>> cards, mine; Pad pad; WordSlider held, thrown;
    juce::TextButton abButton { "A/B: as recorded" }, fitButton, againButton { "fit again" }, saveButton { "save as mine" };
    juce::Rectangle<int> sentenceAt, fitAt, mineAt;
    void refresh()
    {
        const auto names = ed.mineNames();
        bool same = (int) names.size() == (int) mine.size(); for (int i = 0; same && i < names.size(); ++i) same = mine[(size_t) i]->mine == names[i];
        if (! same) { mine.clear(); for (auto& n : names) { mine.push_back (std::make_unique<Card> (ed, -1, n)); addAndMakeVisible (*mine.back()); } resized(); }
        fitButton.setButtonText (ed.rack.fitOn() ? "fit to my voice: on" : "fit to my voice: off");
        abButton.setToggleState (ed.rack.hearingRecorded(), juce::dontSendNotification);
        repaint(); for (auto& c : cards) c->repaint(); pad.repaint(); held.repaint(); thrown.repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16, 10);
        auto side = r.removeFromRight (juce::jmax (300, r.getWidth() * 3 / 10)); r.removeFromRight (14);
        mineAt = r.removeFromBottom (74); r.removeFromBottom (6);
        const int cw = r.getWidth() / 4, ch = r.getHeight() / 3;
        for (int i = 0; i < rack::numLooks; ++i) cards[(size_t) i]->setBounds (r.getX() + (i % 4) * cw, r.getY() + (i / 4) * ch, cw, ch);
        auto m = mineAt.withTrimmedTop (18); saveButton.setBounds (m.removeFromRight (120).reduced (4, 14));
        const int mw = mine.empty() ? 0 : juce::jmin (cw, m.getWidth() / (int) mine.size());
        for (size_t i = 0; i < mine.size(); ++i) mine[i]->setBounds (m.getX() + (int) i * mw, m.getY(), mw, m.getHeight());
        sentenceAt = side.removeFromTop (96);
        pad.setBounds (side.removeFromTop (juce::jmin (220, side.getHeight() / 2)).reduced (0, 4));
        held.setBounds (side.removeFromTop (66)); thrown.setBounds (side.removeFromTop (66));
        auto row = side.removeFromTop (34); abButton.setBounds (row.reduced (2, 3));
        row = side.removeFromTop (34); fitButton.setBounds (row.removeFromLeft (row.getWidth() * 3 / 5).reduced (2, 3)); againButton.setBounds (row.reduced (2, 3));
        fitAt = side.removeFromTop (54);
    }
    void paint (juce::Graphics& g) override
    {
        drawEngraved (g, "your looks", mineAt.removeFromTop (18).toFloat(), 10.0f, col::bone3, juce::Justification::centredLeft);
        mineAt = mineAt.withTop (mineAt.getY() - 18);
        if (mine.empty()) { g.setFont (Fonts::text (11.5f)); g.setColour (col::bone3); g.drawText ("None yet: shape a look, then save it as yours.", mineAt.withTrimmedTop (18).withTrimmedRight (124), juce::Justification::centredLeft); }
        auto s = sentenceAt.toFloat();
        drawEngraved (g, "the look", s.removeFromTop (18), 10.0f, col::bone3, juce::Justification::centredLeft);
        g.setFont (Fonts::textMedium (14.5f)); g.setColour (col::bone1); g.drawFittedText (ed.lookSentence(), s.toNearestInt(), juce::Justification::topLeft, 4);
        g.setFont (Fonts::text (11.5f)); g.setColour (ed.fitText().contains ("hot") ? col::sigHot : col::phosphor); g.drawFittedText (ed.fitText(), fitAt.reduced (2, 4), juce::Justification::topLeft, 3);
    }
    juce::String getHelpText() const override { return "Every card plays your own voice through that look, as loud as it came in, so nothing wins by being louder. A/B: your voice as recorded."; }
};

/** The simple side of the window: the looks (first) or the voice and six words, as the mode says. */
class SimpleSide : public juce::Component
{
public:
    SimpleSide (RackEditor& e) : ed (e), looks (e), voice (e)
    {
        addAndMakeVisible (looks); addChildComponent (voice);
        for (auto* b : { &toLooks, &toVoice }) { addAndMakeVisible (*b); b->setColour (juce::TextButton::buttonColourId, col::basalt2); b->setColour (juce::TextButton::buttonOnColourId, col::basalt4); b->setColour (juce::TextButton::textColourOffId, col::bone2); b->setColour (juce::TextButton::textColourOnId, col::emberHi); }
        toLooks.onClick = [this] { ed.rack.pluginState.ui.setProperty ("mode", "looks", nullptr); show(); };
        toVoice.onClick = [this] { ed.rack.pluginState.ui.setProperty ("mode", "simple", nullptr); show(); };
        show();
    }
    RackEditor& ed; Looks looks; Simple voice; juce::TextButton toLooks { "Looks" }, toVoice { "The voice and six words" };
    bool onLooks() const { return ed.rack.pluginState.ui.getProperty ("mode").toString() == "looks"; }
    void show()
    {
        const bool l = onLooks(); looks.setVisible (l); voice.setVisible (! l);
        toLooks.setToggleState (l, juce::dontSendNotification); toVoice.setToggleState (! l, juce::dontSendNotification);
        if (l) looks.refresh();
    }
    void resized() override
    {
        auto r = getLocalBounds(); auto top = r.removeFromTop (30).reduced (16, 2);
        toLooks.setBounds (top.removeFromLeft (110)); top.removeFromLeft (6); toVoice.setBounds (top.removeFromLeft (210));
        looks.setBounds (r); voice.setBounds (r);
    }
};
} // namespace rackui

// ---- the window ----------------------------------------------------------------------------------------------------------------------
RackEditor::RackEditor (RackProcessor& p) : EffectEditor (p, 1120, 700), rack (p)
{
    getShell().deckless = true;
    auto l = std::make_unique<rackui::Lane> (*this); lane = l.get(); proBody = std::move (l);
    auto sv = std::make_unique<rackui::SimpleSide> (*this); side = sv.get(); simple = &sv->voice; looks = &sv->looks; simpleBody = std::move (sv);
    getShell().setDefaultHint ("Simple: your voice and six words. Pro: every stage of the path and all its controls. Every control can be automated from your DAW.");
    rack.listening = true;
    for (int i = 0; i < pathPlaces; ++i) if (rack.kindAt (i).isNotEmpty()) { openPlace = i; break; }
    rack.watch = openPlace;
    lastPath = rack.pathText();
    start();
    refresh();
}

RackEditor::~RackEditor() { rack.listening = false; rack.watch = -1; }

// ---- Simple ---------------------------------------------------------------------------------------------------------------------------
void RackEditor::setWord (int word, float percent)
{
    if (word < 0 || word >= rack::numWords) return;
    if (auto* p = rack.apvts.getParameter (rack::wordId (word)))
    {
        begin(); p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (juce::jlimit (-100.0f, 100.0f, percent))); p->endChangeGesture(); end();
    }
    if (simple != nullptr) simple->sliders[(size_t) word]->repaint();
    if (lane != nullptr) lane->panel.repaint();
}

void RackEditor::touchWord (int word, bool down)
{
    touched = down ? word : -1;
    if (simple != nullptr) { simple->voice.lit = litParts(); simple->voice.repaint(); }
}

juce::StringArray RackEditor::litParts() const
{
    juce::StringArray s;
    if (touched < 0 || rack.wordTargets (touched).empty()) return s;
    s.add (rack::words()[(size_t) touched].part);
    return s;
}

juce::String RackEditor::partText (const juce::String& part) const
{
    // the stages that make each part of the picture
    static const std::map<juce::String, juce::StringArray> makers {
        { "S", { "deesser" } }, { "level", { "rider", "comp", "multiband", "clipper", "limiter" } }, { "air", { "eq", "saturation", "deesser" } },
        { "body", { "eq", "saturation", "lowend" } }, { "space", { "reverb" } }, { "echo", { "delay" } } };
    static const std::map<juce::String, juce::String> names { { "S", "The S" }, { "level", "The level of the words" }, { "air", "The air" }, { "body", "The body" }, { "space", "The space behind" }, { "echo", "The echoes" } };
    const auto it = makers.find (part); if (it == makers.end()) return {};
    juce::StringArray who;
    for (int p = 0; p < places; ++p)
        if (it->second.contains (rack.kindAt (p)))
            who.add (nameOf (rack.kindAt (p)) + (p >= send1 ? juce::String (p == send1 ? " on the echo send" : " on the space send") : juce::String()) + (rack.stageOn (p) ? "" : " (off)"));
    const auto head = names.at (part) + ": ";
    if (who.isEmpty()) return head + "nothing here makes it; the voice as it came in";
    return head + "made by " + who.joinIntoString (", ");
}

juce::String RackEditor::wordText (int word) const
{
    if (word < 0 || word >= rack::numWords) return {};
    const auto& w = rack::words()[(size_t) word]; const float v = rack.wordAt (word);
    const juce::String head = juce::String (w.left) + " / " + w.right + ": ";
    if (rack.wordTargets (word).empty()) return head + "nothing to move here (it needs " + w.needs + ")";
    const int n = juce::roundToInt (std::abs (v));
    return head + (n == 0 ? juce::String ("middle, it moves nothing") : juce::String (n) + " % " + (v < 0 ? w.left : w.right));
}

bool RackEditor::simpleShown() const { return simple != nullptr && simple->isVisible() && simple->getParentComponent() != nullptr; }

// ---- Looks ---------------------------------------------------------------------------------------------------------------------------
void RackEditor::chooseLook (int index)
{
    if (index < 0 || index >= rack::numLooks) return;
    begin(); rack.applyLook (index); end(); rack.service();
    rack.pluginState.current = {}; rack.pluginState.current.name = rack::looks()[(size_t) index].name;
    getShell().refreshHeader(); refresh(); if (looks != nullptr) looks->refresh();
}
bool RackEditor::chooseMine (const juce::String& name)
{
    if (! openPath (name)) return false;
    rack.lookOpened (rack.lookChosen()); if (looks != nullptr) looks->refresh();
    return true;
}
bool RackEditor::saveLook (const juce::String& name) { const bool ok = savePath (name); if (looks != nullptr) looks->refresh(); return ok; }
juce::StringArray RackEditor::mineNames() const
{
    rack.pluginState.rescanUserPresets(); juce::StringArray s;
    for (auto& p : rack.pluginState.userPresets) s.add (p.name);
    return s;
}
juce::String RackEditor::lookSentence() const
{
    if (rack.pluginState.current.user) return rack.pluginState.current.name + ": one of your looks.";
    if (rack.lookChosen() >= 0) return rack::looks()[(size_t) rack.lookChosen()].sentence;
    return "No look yet: play your voice and pick one. Every card plays your voice through it, as loud as it came in.";
}
juce::String RackEditor::fitText() const
{
    const auto f = rack.fitNow();
    if (! rack.fitOn()) return "Fit to my voice is off: the look is exactly as it is made, at your voice's own level.";
    if (rack.lookChosen() < 0 && ! rack.pluginState.current.user) return rack.voiceKnown() ? "Your voice is heard: every look can be played on it." : "Listening to your voice (" + txt::num (f.heard) + " s of " + txt::num (rack::hearFor) + ").";
    if (f.phase == 1) return "Fit to my voice: listening to your voice (" + txt::num (f.heard) + " s of " + txt::num (rack::hearFor) + ").";
    auto sign = [] (float v) { return (v >= 0 ? "+" : "") + txt::num (v); };
    juce::String s = "Fitted to your voice: " + sign (f.inDb) + " dB into the look, " + sign (f.outDb) + " dB after it, as loud as it came in" + (f.checked ? " (checked on the look)." : " (checking on the look).");
    if (f.truePeak > -1.0f && ! f.limiterLast) s << " Your voice is hot here: its peaks reach " << txt::num (f.truePeak) << " dB, put a limiter at the end.";
    else if (f.truePeak > 0.0f) s << " Your voice is hot here: its peaks reach " << txt::num (f.truePeak) << " dB even after the limiter.";
    return s;
}
void RackEditor::setFit (bool on)
{
    begin();
    if (auto* p = rack.apvts.getParameter ("fit")) p->setValueNotifyingHost (on ? 1.0f : 0.0f);
    if (on) rack.fitLook();
    else for (const char* id : { "fitIn", "fitOut" }) if (auto* p = rack.apvts.getParameter (id)) p->setValueNotifyingHost (p->convertTo0to1 (0.0f));
    end(); if (looks != nullptr) looks->refresh();
}
void RackEditor::fitAgain() { rack.refit(); if (looks != nullptr) looks->refresh(); }
void RackEditor::setPad (float brighter, float further)
{
    auto* b = rack.apvts.getParameter (rack::wordId (2)); auto* f = rack.apvts.getParameter (rack::wordId (4));
    begin(); b->setValueNotifyingHost (b->convertTo0to1 (juce::jlimit (-100.0f, 100.0f, brighter))); f->setValueNotifyingHost (f->convertTo0to1 (juce::jlimit (-100.0f, 100.0f, further))); end();
    if (looks != nullptr) looks->pad.repaint();
}
void RackEditor::setHeld (float percent) { setWord (1, percent); if (looks != nullptr) looks->held.repaint(); }
void RackEditor::setThrown (float percent) { setWord (5, percent); if (looks != nullptr) looks->thrown.repaint(); }
void RackEditor::hearRecorded (bool on) { rack.setHearRecorded (on); if (looks != nullptr) looks->abButton.setToggleState (on, juce::dontSendNotification); }
bool RackEditor::looksShown() const { return looks != nullptr && looks->isVisible() && side != nullptr && side->isVisible(); }
int RackEditor::cardsReady() const { return rack.voiceKnown() ? rack::numLooks : 0; }
void RackEditor::setAgreement (int index, bool on)
{
    auto* p = rack.apvts.getParameter ("agree" + juce::String (index + 1)); if (p == nullptr) return;
    begin(); p->beginChangeGesture(); p->setValueNotifyingHost (on ? 1.0f : 0.0f); p->endChangeGesture(); end(); rack.service(); refresh();
}

namespace
{
    template <typename F> void act (RackEditor& e, F&& f) { e.begin(); f(); e.end(); e.rack.service(); e.refresh(); }
}

int RackEditor::addStage (const juce::String& kind)
{
    const int at = rack.pathCount(); if (at >= pathPlaces) return -1;
    act (*this, [&] { rack.setStage (at, kind); }); open (at); return at;
}
void RackEditor::addSend (int which, const juce::String& kind) { act (*this, [&] { rack.setStage (send1 + juce::jlimit (0, 1, which), kind); }); }
void RackEditor::removeStage (int place)
{
    if (rack.kindAt (place).isEmpty()) return;
    const int n = rack.pathCount();
    act (*this, [&] { rack.setStage (place, ""); if (place < pathPlaces && place < n - 1) rack.moveStage (place, n - 1); });
    if (openPlace == place || rack.kindAt (openPlace).isEmpty()) open (rack.pathCount() > 0 ? juce::jmin (place, rack.pathCount() - 1) : -1);
}
void RackEditor::replaceStage (int place, const juce::String& kind) { act (*this, [&] { rack.setStage (place, kind); }); }
void RackEditor::move (int from, int to)
{
    act (*this, [&] { rack.moveStage (from, to); });
    if (openPlace == from) open (to);
}
void RackEditor::listen (int place, rack::Listen l) { act (*this, [&] { rack.setListen (place, l); }); }
void RackEditor::setMix (int place, float pct) { if (auto* p = rack.apvts.getParameter ("mix" + juce::String (place + 1))) act (*this, [&] { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (pct)); p->endChangeGesture(); }); }
void RackEditor::toggleDelta (int place) { if (auto* p = rack.apvts.getParameter ("delta" + juce::String (place + 1))) act (*this, [&] { p->beginChangeGesture(); p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.0f : 1.0f); p->endChangeGesture(); }); }
void RackEditor::toggleOn (int place)
{
    if (rack.kindAt (place).isEmpty()) return;
    if (auto* p = rack.apvts.getParameter ("on" + juce::String (place + 1))) act (*this, [&] { p->beginChangeGesture(); p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.0f : 1.0f); p->endChangeGesture(); });
}
void RackEditor::setSendDb (int which, float db)
{
    if (auto* p = rack.apvts.getParameter (which == 0 ? "send1" : (which == 1 ? "send2" : "feed"))) act (*this, [&] { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (db)); p->endChangeGesture(); });
}
void RackEditor::choosePreset (int place, const juce::String& name) { act (*this, [&] { rack.loadStagePreset (place, name); }); }
void RackEditor::resetStage (int place) { act (*this, [&] { rack.resetStage (place); }); }
void RackEditor::setSlot (int place, int k, float v)
{
    if (place < 0 || place >= places || k < 0 || k >= rack::slots) return;
    auto* s = rack.slot (place, k); act (*this, [&] { s->beginChangeGesture(); s->setValueNotifyingHost (v); s->endChangeGesture(); });
}
void RackEditor::switchAB (int to) { rack.pluginState.switchAB (to); getShell().refreshHeader(); rack.service(); refresh(); }
void RackEditor::undo() { rack.pluginState.history.undo (rack.apvts); getShell().refreshHeader(); rack.service(); refresh(); }
void RackEditor::redo() { rack.pluginState.history.redo (rack.apvts); getShell().refreshHeader(); rack.service(); refresh(); }
bool RackEditor::savePath (const juce::String& name) { const bool ok = rack.pluginState.saveUserPreset (name); getShell().refreshHeader(); return ok; }
bool RackEditor::openPath (const juce::String& name)
{
    rack.pluginState.rescanUserPresets();
    for (auto& p : rack.pluginState.userPresets) if (p.name == name) { const auto q = p; rack.pluginState.loadPreset (q); getShell().refreshHeader(); rack.service(); refresh(); return true; }
    return false;
}
bool RackEditor::saveStageAs (int place, const juce::String& name)
{
    auto* ps = rack.stagePresets (place); if (ps == nullptr) return false;
    begin(); const bool ok = ps->saveUserPreset (name); end();      // the stage now says it is that preset
    refresh(); return ok;
}
void RackEditor::solo (int place) { rack.setSolo (place); if (lane != nullptr) lane->list.repaint(); }
void RackEditor::open (int place)
{
    openPlace = rack.kindAt (place).isNotEmpty() ? place : -1; rack.watch = openPlace;
    if (lane != nullptr) { lane->take.frames.clear(); lane->take.stage = openPlace >= 0 ? nameOf (rack.kindAt (openPlace)) : juce::String(); lane->panel.build (openPlace); }
    refresh();
}
void RackEditor::lockKey (bool on)
{
    rack.pluginState.ui.setProperty ("keyLock", on && rack.ear.root.load() >= 0 ? juce::String (rack.ear.root.load()) + (rack.ear.minor.load() ? ":minor" : ":major") : juce::String(), nullptr);
}

void RackEditor::refresh()
{
    if (lane == nullptr) return;
    lastPath = rack.pathText();
    if (openPlace >= 0 && rack.kindAt (openPlace).isEmpty()) openPlace = -1;
    if (openPlace < 0) for (int i = 0; i < pathPlaces; ++i) if (rack.kindAt (i).isNotEmpty()) { openPlace = i; break; }
    rack.watch = openPlace;
    if (lane->panel.built != rack.stageAt (openPlace) || lane->panel.place != openPlace) { lane->take.stage = openPlace >= 0 ? nameOf (rack.kindAt (openPlace)) : juce::String(); lane->panel.build (openPlace); }
    for (auto& r : lane->list.rows) r->chosen = r->place == openPlace;
    lane->list.resized(); lane->list.repaint(); lane->panel.repaint();
}

// ---- what it shows -------------------------------------------------------------------------------------------------------------------
juce::String RackEditor::earLine() const
{
    auto& e = rack.ear; juce::String s;
    s << (e.voice.load() ? "voice" : "no voice") << "   ";
    const auto lock = rack.pluginState.ui.getProperty ("keyLock").toString();
    if (lock.isNotEmpty()) s << keyName (lock.upToFirstOccurrenceOf (":", false, false).getIntValue(), lock.endsWith ("minor")) << " (locked)";
    else if (e.root.load() >= 0) s << keyName (e.root.load(), e.minor.load()) << (e.claimed.load() ? "" : " (not sure yet)");
    else s << "no key yet";
    s << "   " << (e.hostKnown.load() ? juce::String (e.bpm.load(), 0) + " BPM from the DAW" : juce::String ("no tempo from the DAW"));
    s << "   breath " << e.breaths.load() << "   S " << e.ss.load();
    const float lu = e.shortTerm.load(); s << "   " << (std::isfinite (lu) ? txt::num (lu) : juce::String ("-")) << " LUFS";
    return s;
}

juce::String RackEditor::delayText() const
{
    const double fs = rack.getSampleRate() > 0 ? rack.getSampleRate() : 48000.0;
    return "delay " + ms (rack.getLatencySamples(), fs) + "  " + dot + "  CPU " + juce::String (juce::roundToInt (rack.cpu.load())) + " %";
}

juce::String RackEditor::takeCaption() const { return lane != nullptr ? lane->take.caption() : juce::String(); }
juce::String RackEditor::rowText (int place) const { return lane != nullptr && place >= 0 && place < places && rack.kindAt (place).isNotEmpty() ? lane->list.rows[(size_t) place]->text() : juce::String(); }
int RackEditor::controlsShown() const { return lane != nullptr ? (int) lane->panel.controls.items.size() : 0; }

// ---- menus ---------------------------------------------------------------------------------------------------------------------------
void RackEditor::menuFor (int place, juce::Component& at)
{
    juce::PopupMenu m, replace, hears, mine;
    const bool send = place >= send1;
    for (auto& k : rack::kinds()) { const juce::String id = k.id; replace.addItem (k.name, id != rack.kindAt (place), false, [this, place, id] { replaceStage (place, id); }); }
    if (rack.canListen (place))
    {
        const auto l = rack.listenOf (place);
        hears.addItem ("Itself", true, l.kind == rack::Listen::own, [this, place] { listen (place, {}); });
        hears.addItem ("The DAW's sidechain", true, l.kind == rack::Listen::daw, [this, place] { listen (place, { rack::Listen::daw, -1 }); });
        for (int j = 0; j < juce::jmin (place, pathPlaces); ++j) if (rack.kindAt (j).isNotEmpty())
        {
            hears.addItem (nameOf (rack.kindAt (j)) + ", what goes in", true, l.kind == rack::Listen::inputOf && l.place == j, [this, place, j] { listen (place, { rack::Listen::inputOf, j }); });
            hears.addItem (nameOf (rack.kindAt (j)) + ", what comes out", true, l.kind == rack::Listen::outputOf && l.place == j, [this, place, j] { listen (place, { rack::Listen::outputOf, j }); });
        }
        m.addSubMenu ("Listens to", hears);
    }
    m.addItem ("Open it here", [this, place] { open (place); });
    m.addSubMenu ("Put instead", replace);
    m.addItem (send ? "Take the send away" : "Take it out of the path", [this, place] { removeStage (place); });
    m.addSeparator();
    m.addItem ("Save the path as mine...", [this] { rackui::StagePanel::askName ("Save the path", "My path", [this] (juce::String n) { savePath (n); }); });
    rack.pluginState.rescanUserPresets();
    for (auto& p : rack.pluginState.userPresets) { const auto n = p.name; mine.addItem (n, [this, n] { openPath (n); }); }
    if (mine.getNumItems() > 0) m.addSubMenu ("Open one of my paths", mine);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (at));
}

void RackEditor::addMenu (juce::Component& at)
{
    juce::PopupMenu m, echo, space;
    if (rack.pathCount() < pathPlaces) for (auto& k : rack::kinds()) { const juce::String id = k.id; m.addItem (juce::String (k.name) + "  " + dot + "  " + k.does, [this, id] { addStage (id); }); }
    else m.addItem ("The path is full (twelve stages)", false, false, [] {});
    m.addSeparator();
    for (const char* id : { "delay", "reverb" })
    {
        const juce::String k (id);
        echo.addItem (nameOf (k), [this, k] { addSend (0, k); }); space.addItem (nameOf (k), [this, k] { addSend (1, k); });
    }
    m.addSubMenu (rack.kindAt (send1).isEmpty() ? "The echo send" : "The echo send, instead", echo);
    m.addSubMenu (rack.kindAt (send2).isEmpty() ? "The space send" : "The space send, instead", space);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (at));
}

// ---- every frame ---------------------------------------------------------------------------------------------------------------------
void RackEditor::tick (bool simple, int frame)
{
    if (lane == nullptr) return;
    if (frame % 6 == 0 && rack.pathText() != lastPath) refresh();      // undo from the header, a preset, the DAW loading a session
    const auto frames = rack.popTakeFrames();
    lane->take.push (frames);
    if (this->simple != nullptr) this->simple->voice.push (frames);
    if (simple)
    {
        if (side != nullptr && side->onLooks() != looks->isVisible()) side->show();      // the header's switch, or a session loaded
        if (looks != nullptr && looks->isVisible() && frame % 10 == 0)
        {
            looks->repaint(); for (auto& c : looks->cards) c->repaint(); looks->pad.repaint(); looks->held.repaint(); looks->thrown.repaint();
            looks->fitButton.setButtonText (rack.fitOn() ? "fit to my voice: on" : "fit to my voice: off");
        }
        if (this->simple != nullptr && frame % 10 == 0) { this->simple->ear.left = earLine(); this->simple->ear.right = delayText(); this->simple->ear.repaint(); for (auto& s : this->simple->sliders) s->repaint(); }
        return;
    }
    for (auto& r : lane->list.rows)
    {
        if (! r->isVisible()) continue;
        const float i = dbOf (rack.takePeak (r->place, false)), o = dbOf (rack.takePeak (r->place, true));
        r->inDb = std::max (i, r->inDb - 1.2f); r->outDb = std::max (o, r->outDb - 1.2f);
        if (frame % 2 == 0) r->repaint();
    }
    if (frame % 10 == 0)
    {
        lane->ear.left = earLine(); lane->ear.right = delayText(); lane->ear.repaint();
        lane->panel.repaint (0, 0, lane->panel.getWidth(), 34);
    }
}

juce::AudioProcessorEditor* RackProcessor::createEditor() { return new RackEditor (*this); }
