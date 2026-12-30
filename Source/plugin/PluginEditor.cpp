// Copyright (c) 2026 Omnico Audio. All rights reserved.
// The interface follows the sketch (prototype/): a lane grid with a ghost row for the other
// pass, the playing pass drawn with what changed marked, and the Möbius controls below.
#include "PluginEditor.h"
#include <cmath>
#include <map>
#include <set>

using namespace mobius;
using juce::String;

static String utf8 (const char* s) { return String::fromUTF8 (s); }
static const char* const kShortRole[kLanes] = { "K", "Sn", "H", "R", "T", "Sh", "Tx" };

// ---------------------------------------------------------------- look and feel
MobiusLookAndFeel::MobiusLookAndFeel()
{
    setDefaultSansSerifTypefaceName (juce::Font::getDefaultMonospacedFontName());
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff0d0e0b));
    setColour (juce::PopupMenu::highlightedBackgroundColourId, MCol::acc.withAlpha (0.25f));
    setColour (juce::PopupMenu::textColourId, MCol::ink);
    setColour (juce::PopupMenu::headerTextColourId, MCol::mute);
    setColour (juce::PopupMenu::highlightedTextColourId, MCol::ink);
    setColour (juce::ComboBox::textColourId, MCol::ink);
    setColour (juce::ComboBox::backgroundColourId, MCol::bg);
    setColour (juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
    setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xff111411));
    setColour (juce::TooltipWindow::textColourId, MCol::ink);
}
void MobiusLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox&)
{
    g.setColour (MCol::faint); g.drawHorizontalLine (h - 1, 0.f, (float) w);
}
void MobiusLookAndFeel::positionComboBoxText (juce::ComboBox& b, juce::Label& l)
{
    l.setBounds (0, 0, b.getWidth(), b.getHeight()); l.setFont (MCol::font (13.f));
}

// ---------------------------------------------------------------- view
/** The shared action lists, less what Mobius has no use for, in Mobius's words. */
static std::vector<selecta::Action> stepList()
{
    std::vector<selecta::Action> v;
    for (auto a : selecta::stepActions()) if (a.id == "step.velocity" || a.id == "step.accent" || a.id == "step.probability" || a.id == "step.ratchet" || a.id == "step.clear")
    {
        a.shortcut = a.id == "step.accent" ? "right-click" : a.id == "step.velocity" ? "drag" : "";
        if (a.id == "step.clear") v.push_back ({ "step.length", "Note length", "How long this step rings. RINGS in the M\xC3\xB6" "bius tab swaps long and short on pass B.", "", false });
        v.push_back (a);
    }
    return v;
}
static std::vector<selecta::Action> laneList()
{
    std::vector<selecta::Action> v;
    for (auto a : selecta::laneActions()) if (a.id != "lane.length" && a.id != "lane.resolution" && a.id != "lane.output" && a.id != "lane.midi")
    {
        a.shortcut = "";
        if (a.id == "lane.lock") { a.label = "Anchor"; a.tooltip = "An anchored lane never flips. The kick starts anchored."; }
        v.push_back (a);
    }
    v.push_back ({ "lane.route", "Output and MIDI", "Where this lane's sound and notes go.", "", false });
    return v;
}

MobiusView::MobiusView (MobiusProcessor& p) : proc (p), perform (p.apvts, p.learn.get())
{
    setLookAndFeel (&lnf);
    stepStrip = std::make_unique<selecta::ui::ActionStrip> (stepList());
    laneStrip = std::make_unique<selecta::ui::ActionStrip> (laneList());
    for (auto* c : std::initializer_list<juce::Component*> { &undoB, &redoB, &dragPhrase, &dragPlayed, stepStrip.get(), laneStrip.get() }) { c->setLookAndFeel (&look); addAndMakeVisible (c); }
    for (auto* c : std::initializer_list<juce::Component*> { &perform, &floor, &startList }) { c->setLookAndFeel (&look); addChildComponent (c); }
    undoB.onClick = [this] { const auto t = proc.undoText(); proc.undo(); say (t + "."); refreshShared(); };
    redoB.onClick = [this] { const auto t = proc.redoText(); proc.redo(); say (t + "."); refreshShared(); };
    dragPhrase.makeFile = [this] { return proc.makeClip (false); };
    dragPhrase.setTooltip ("Drag onto a MIDI track: one phrase as it plays now, flips written out.");
    dragPlayed.makeFile = [this] { const auto f = proc.makeClip (true); if (! f.existsAsFile()) say ("Play a bar first: this drops what you heard."); return f; };
    dragPlayed.setTooltip ("Drag onto a MIDI track: the last 8 bars you heard, with every change you made.");
    stepStrip->onAction = [this] (const std::string& id) { stepAction (id); };
    stepStrip->isOn = [this] (const std::string& id) { const auto& st = proc.pattern().rows[(size_t) selLane].steps; const auto it = st.find (selStep); return id == "step.accent" && it != st.end() && it->second.accent; };
    laneStrip->onAction = [this] (const std::string& id) { laneAction (id); };
    laneStrip->isOn = [this] (const std::string& id) {
        return id == "lane.lock" ? proc.pattern().mobius.lanes[(size_t) selLane].anchor : id == "lane.mute" ? proc.muted (selLane) : id == "lane.solo" && proc.soloed (selLane); };
    // the shared Perform row, in Mobius's words: side B is the flip
    for (auto* c : perform.getChildren())
    {
        if (auto* b = dynamic_cast<juce::TextButton*> (c))
        {
            if (b->getButtonText() == "Hold to change")  { b->setButtonText ("Flip now (hold)"); b->setTooltip ("Hold to hear every lane that isn't anchored flipped, right away. Let go and it returns on the next bar."); }
            if (b->getButtonText() == "Keep the change") { b->setButtonText ("Keep it flipped"); b->setTooltip ("Turn on while holding to stay flipped after you let go."); }
        }
        if (auto* sl = dynamic_cast<juce::Slider*> (c)) sl->setTooltip ("Brings the flip in hit by hit: A is the loop as written, B is all flipped. Quiet hits change first, and the kick changes only on a bar line.");
    }
    perform.onStore = [this] (int i) { proc.storeSnapshot (i); say ("Saved to snapshot " + String (i + 1) + ": pattern, flips, sounds and mutes."); };
    perform.isFilled = [this] (int i) { return proc.snapshotFilled (i); };
    {
        std::vector<selecta::PresetFacts> facts;
        const auto& ps = proc.presets();
        for (size_t i = 0; i < ps.size(); ++i)
        {
            const auto bar = barTicks (ps[i]); std::vector<selecta::Hit> h;
            for (auto& e : render (ps[i], 0, 4 * bar, allCycles (ps[i]))) h.push_back (toHit (e));
            const auto rd = selecta::readFloor (h, kSelectaRoles, 4, bar);
            int used = 0; for (auto& row : ps[i].rows) used += ! row.steps.empty();
            facts.push_back ({ (int) i, ps[i].name, presetFunction (ps[i]), ps[i].bpm, (double) h.size() / 4, used, rd.score, rd.kicks > 0, rd.backbeats > 0 });
        }
        startList.set (facts, selecta::startHere (facts));
        startList.onPick = [this] (int i) { proc.loadPreset (i); presetBox.setSelectedId (i + 1, juce::dontSendNotification); say ("Loaded " + utf8 (proc.pattern().name.c_str()) + "."); };
    }
    addAndMakeVisible (presetBox);
    presetBox.setLookAndFeel (&lnf);
    presetBox.onChange = [this] {
        const int id = presetBox.getSelectedId();
        if (id > 0 && id - 1 != proc.presetIndex()) { proc.loadPreset (id - 1); say ("Loaded " + utf8 (proc.pattern().name.c_str()) + "."); }
    };
    rebuildPresetBox();
    showTab (tMobius);
    refreshShared();
    startTimerHz (30);
}
MobiusView::~MobiusView()
{
    stopTimer();
    for (auto* c : std::initializer_list<juce::Component*> { &undoB, &redoB, &dragPhrase, &dragPlayed, stepStrip.get(), laneStrip.get(), &perform, &floor, &startList }) c->setLookAndFeel (nullptr);
    presetBox.setLookAndFeel (nullptr); setLookAndFeel (nullptr); }

void MobiusView::rebuildPresetBox()
{
    presetBox.clear (juce::dontSendNotification);
    const auto& ps = proc.presets();
    for (auto* fn : kFunctions)
    {
        bool heading = false;
        for (size_t i = 0; i < ps.size(); ++i)
        {
            if (presetFunction (ps[i]) != fn) continue;
            if (! heading) { presetBox.addSectionHeading (utf8 (fn)); heading = true; }
            const auto& c = ps[i].category;
            String style = c.rfind ("Start here", 0) == 0 ? "demo" : utf8 (c.c_str()).fromLastOccurrenceOf (utf8 ("\xE2\x80\xBA"), false, false).trim();
            presetBox.addItem (utf8 (ps[i].name.c_str()) + utf8 (" \xC2\xB7 ") + style, (int) i + 1);
        }
    }
    presetBox.setSelectedId (proc.presetIndex() + 1, juce::dontSendNotification);
}

void MobiusView::resized()
{
    presetBox.setBounds (70, 46, 380, 26);
    juce::Component* top[] { &undoB, &redoB, &dragPhrase, &dragPlayed };
    selecta::ui::flow (top, { W - 34 - 500, 76, 500, 22 }, 22);
    stepStrip->setBounds (160, 494, W - 194, 24);
    laneStrip->setBounds (160, 520, W - 194, 24);
    perform.setBounds (34, 594, W - 68, selecta::ui::PerformRow::kHeight);
    floor.setBounds (34, 726, W - 68 - 130, 74);
    startList.setBounds (34, 624, W - 68, 100);
}

void MobiusView::showTab (int t)
{
    tab = t;
    perform.setVisible (t == tPerform); floor.setVisible (t == tPerform); startList.setVisible (t == tStart);
    repaint();
}
void MobiusView::refreshShared()
{
    undoB.setEnabled (proc.canUndo()); undoB.setTooltip (proc.undoText());
    redoB.setEnabled (proc.canRedo()); redoB.setTooltip (proc.redoText());
    stepStrip->setEnabled (proc.pattern().rows[(size_t) selLane].steps.count (selStep) > 0);
    stepStrip->refresh(); laneStrip->refresh();
    if (presetBox.getSelectedId() != proc.presetIndex() + 1) presetBox.setSelectedId (proc.presetIndex() + 1, juce::dontSendNotification);
    if (const auto s = proc.floorSerial(); s != floorSeen) { floorSeen = s; floor.setBar (proc.barInPhrase(), proc.barsInPhrase(), proc.floorResult().after); }
}
void MobiusView::select (int lane, int step) { selLane = lane; selStep = step; refreshShared(); }

void MobiusView::stepAction (const std::string& id)
{
    const int li = selLane, s = selStep;
    const auto& steps = proc.pattern().rows[(size_t) li].steps; const auto it = steps.find (s);
    if (it == steps.end()) { say ("Click a hit in the grid first."); return; }
    Step st = it->second; const String who = String (kRoles[li]) + " step " + String (s + 1);
    if (id == "step.clear") { proc.clearStep (li, s); say (who + " removed." + explainLane (li)); return; }
    if (id == "step.accent") { st.accent = ! st.accent; proc.setStep (li, s, st); say (who + (st.accent ? " accented." : ": accent off.") + explainLane (li)); return; }
    std::vector<std::pair<int, String>> items; int now = 0;
    if (id == "step.velocity") { now = (int) st.velocity; for (int v : { 127, 110, 100, 85, 70, 55, 40, 25 }) items.push_back ({ v, String (v) }); }
    else if (id == "step.probability") { now = (int) st.probability; for (int v : { 100, 75, 50, 33, 25, 10 }) items.push_back ({ v, String (v) + "%" }); }
    else if (id == "step.ratchet") { now = st.ratchet; for (int v = 1; v <= 8; ++v) items.push_back ({ v, v == 1 ? String ("Once") : String (v) + " times" }); }
    else if (id == "step.length") { now = (int) st.gate; for (int v : { 100, 75, 50, 30, 15 }) items.push_back ({ v, v == 100 ? String ("Full sound") : String (v) + "%" }); }
    juce::PopupMenu m; m.setLookAndFeel (&lnf);
    for (auto& [v, label] : items) m.addItem (v, label, true, v == now);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (stepStrip.get()).withMousePosition(), [safe = juce::Component::SafePointer (this), li, s, id, who] (int v)
    {
        if (v <= 0 || safe == nullptr) return;
        const auto& now2 = safe->proc.pattern().rows[(size_t) li].steps; const auto at = now2.find (s);
        if (at == now2.end()) return;
        Step n = at->second;
        if (id == "step.velocity") n.velocity = v; else if (id == "step.probability") n.probability = v; else if (id == "step.ratchet") n.ratchet = v; else n.gate = v;
        safe->proc.setStep (li, s, n); safe->say (who + " changed." + safe->explainLane (li));
    });
}

void MobiusView::laneAction (const std::string& id)
{
    const int li = selLane; const String who (kRoles[li]);
    if (id == "lane.prevSound" || id == "lane.nextSound") { proc.setSound (li, (proc.sound (li) + (id == "lane.nextSound" ? 1 : kSoundsPerLane - 1)) % kSoundsPerLane); proc.audition (li); }
    else if (id == "lane.lock") { const bool a = proc.pattern().mobius.lanes[(size_t) li].anchor; proc.editParam ("anchor_" + MobiusProcessor::laneKey (li), a ? 0.f : 1.f, who + " anchor"); say (who + (a ? " flips again." : " is anchored: it never flips.")); }
    else if (id == "lane.mute") proc.toggleMute (li);
    else if (id == "lane.solo") proc.toggleSolo (li);
    else if (id == "lane.clear") { proc.clearLane (li); say (who + " cleared. Undo brings it back."); }
    else if (id == "lane.route") showTab (tOutput);
    repaint();
}

void MobiusView::hot (juce::Rectangle<float> r, String tip, std::function<void (const juce::MouseEvent&)> click,
                      std::function<void (const juce::MouseEvent&)> dragFn, std::function<void (const juce::MouseEvent&)> dbl)
{
    hots.push_back ({ r, std::move (click), std::move (dragFn), std::move (dbl), std::move (tip) });
}
const MobiusView::Hot* MobiusView::hotAt (juce::Point<float> p) const
{
    for (auto it = hots.rbegin(); it != hots.rend(); ++it) if (it->r.contains (p)) return &*it;
    return nullptr;
}

float MobiusView::chip (juce::Graphics& g, float x, float y, const String& label, bool on, const String& tip, std::function<void()> fn, bool enabled)
{
    const String t = "[" + label + "]";
    g.setFont (MCol::font (12.f));
    const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), t) + 2;
    g.setColour (! enabled ? MCol::mute.withAlpha (0.4f) : on ? MCol::acc : MCol::ink2);
    g.drawText (t, juce::Rectangle<float> (x, y, w, 18), juce::Justification::centredLeft, false);
    if (enabled) hot ({ x, y, w, 18 }, tip, [fn] (const juce::MouseEvent&) { fn(); });
    return x + w + 10;
}

// ---------------------------------------------------------------- pass views
MobiusView::View MobiusView::viewFor (int li, int64_t T) const
{
    const auto& p = proc.pattern(); const auto& cyc = proc.cycles()[(size_t) li];
    const auto& L = p.mobius.lanes[(size_t) li];
    View v;
    if (L.anchor || p.rows[(size_t) li].steps.empty() || cyc.segs.empty()) return v;
    const auto g = laneGeom (p, li);
    if (proc.isRunning())
    {
        const auto pa = passAt (p, li, T, proc.cycles());
        const auto& seg = cyc.segs[(size_t) pa.seg];
        v.morph = proc.displayMorph();
        v.kind = pa.kind; v.seg = pa.seg; v.barOff = pa.offset / g.len; v.nBars = (int) std::max<int64_t> (1, (seg.len + g.len / 2) / g.len);
    }
    else if (showB)
        for (size_t i = 0; i < cyc.segs.size(); ++i)
            if (cyc.segs[i].kind != Kind::P) { v.kind = cyc.segs[i].kind; v.seg = (int) i; v.nBars = (int) std::max<int64_t> (1, (cyc.segs[i].len + g.len / 2) / g.len); break; }
    if (proc.displayMorph() > 0 && ! proc.isRunning()) { v.morph = proc.displayMorph(); if (v.seg < 0) v.seg = 0; }
    if (v.morph > 0 && v.kind == Kind::P) v.kind = flipKind (p.mobius.cycle);    // "flip now" or the morph is bringing the flip in
    if (proc.isRunning() && v.kind != Kind::P && (guardPart (li) & proc.floorResult().restored) != 0) { v = {}; v.guarded = true; return v; }
    if (v.kind != Kind::P)
    {   // does this bar of the pass differ from pass A at all?
        const auto A = baseHits (p, li);
        const int64_t off = v.barOff * g.len;
        std::vector<Hit> B;
        for (auto h : passHits (proc.shown(), li, v.seg, v.morph)) if (h.t >= off && h.t < off + g.len) { h.t -= off; B.push_back (h); }
        v.changed = B.size() != A.size();
        for (size_t i = 0; ! v.changed && i < B.size(); ++i)
            v.changed = B[i].t != A[i].t || B[i].sound != li || B[i].velocity != A[i].velocity || B[i].accent != A[i].accent || B[i].gate != A[i].gate || B[i].layer;
    }
    return v;
}

void MobiusView::updateViews()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    for (int li = 0; li < kLanes; ++li)
    {
        const View v = viewFor (li, proc.displayLaneTick (li));
        if (proc.isRunning() && v.kind != views[(size_t) li].kind && (v.changed || views[(size_t) li].changed)) flashAt[(size_t) li] = now;
        views[(size_t) li] = v;
    }
}

void MobiusView::timerCallback() { updateViews(); refreshShared(); repaint(); }

// ---------------------------------------------------------------- paint
void MobiusView::paint (juce::Graphics& g)
{
    hots.clear();
    const auto& p0 = proc.pattern();
    g.fillAll (MCol::bg);
    paintTop (g);
    paintGrid (g);
    // tabs
    const float ty = 552;
    float x = 34;
    const char* names[] = { "M\xC3\xB6" "BIUS", "PERFORM", "MACROS", "KIT", "OUTPUT", "START HERE" };
    for (int i = 0; i < tCount; ++i) x = chip (g, x, ty, utf8 (names[i]), tab == i, "Show the " + utf8 (names[i]).toLowerCase() + " controls", [this, i] { showTab (i); });
    g.setColour (MCol::faint); g.drawHorizontalLine ((int) ty + 24, 34.f, (float) W - 34);
    const juce::Rectangle<float> area (34, ty + 34, W - 68, H - ty - 44);
    if (tab == tMobius) paintMobiusTab (g, area); else if (tab == tMacros) paintMacrosTab (g, area); else if (tab == tKit) paintKitTab (g, area); else if (tab == tOutput) paintOutputTab (g, area);
    else if (tab == tPerform)
    {
        const bool on = proc.param ("floorGuard") > 0.5f;
        chip (g, W - 150, 730, on ? "guard: on" : "guard: off", on, "When a flipped bar loses the beat, the floor guard plays its kick, backbeat or hats as written. Off, every flip plays as you set it.",
              [this, on] { proc.setParam ("floorGuard", on ? 0.f : 1.f); });
    }
    else
    {
        g.setFont (MCol::font (12.f)); g.setColour (MCol::ink2);
        g.drawText ("One preset for each thing the flip can do. Press play, wait for pass B, and watch the grid mark what changed.", area.withHeight (18), juce::Justification::centredLeft);
        g.drawText (utf8 ("Then try: click L beside a lane to anchor it  \xC2\xB7  PERFORM > Flip now  \xC2\xB7  drag the MIDI into your DAW"), area.withY (area.getY() + 90).withHeight (18), juce::Justification::centredLeft);
    }
    // what the two button rows act on
    g.setFont (MCol::font (12.f)); g.setColour (MCol::ink2);
    const bool hasStep = p0.rows[(size_t) selLane].steps.count (selStep) > 0;
    g.drawText (hasStep ? String (kRoles[selLane]) + " step " + String (selStep + 1) : String ("Click a hit"), juce::Rectangle<float> (34, 494, 124, 24), juce::Justification::centredLeft);
    g.drawText (String (kRoles[selLane]) + " lane", juce::Rectangle<float> (34, 520, 124, 24), juce::Justification::centredLeft);
    if (hoverTip.isNotEmpty())
    {
        g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
        g.drawText (hoverTip, juce::Rectangle<float> (34, H - 17, W - 68, 14), juce::Justification::centredLeft, true);
    }
}

void MobiusView::paintTop (juce::Graphics& g)
{
    const auto& p = proc.pattern();
    g.setColour (MCol::ink); g.setFont (MCol::font (15.f, true));
    g.drawText (utf8 ("M\xC3\x96" "BIUS_SELECTA"), juce::Rectangle<float> (34, 14, 170, 22), juce::Justification::centredLeft);
    g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
    g.drawText (String (JucePlugin_VersionString), juce::Rectangle<float> (196, 14, 50, 22), juce::Justification::centredLeft);
    float x = 250;
    const bool host = proc.hostIsDriving();
    const bool playOn = proc.apvts.getRawParameterValue ("play")->load() > 0.5f;
    x = chip (g, x, 16, playOn ? " STOP " : " PLAY ", playOn, "Play or stop Mobius's own transport (when the host isn't playing it)", [this, playOn] { proc.setParam ("play", playOn ? 0.f : 1.f); });
    const bool follow = proc.apvts.getRawParameterValue ("follow")->load() > 0.5f;
    x = chip (g, x, 16, "FOLLOW", follow, "On: follow your DAW's tempo and play/stop. Off: run at Mobius's own tempo.", [this, follow] { proc.setParam ("follow", follow ? 0.f : 1.f); });
    // tempo: drag up or down
    const double bpm = host ? proc.displayBpm() : (double) proc.apvts.getRawParameterValue ("bpm")->load();
    g.setFont (MCol::font (20.f)); g.setColour (host ? MCol::mute : MCol::ink);
    const juce::Rectangle<float> br (x, 12, 64, 26);
    g.drawText (String (bpm, 1), br, juce::Justification::centredLeft);
    g.setFont (MCol::font (11.f)); g.setColour (MCol::mute); g.drawText ("BPM", juce::Rectangle<float> (x + 64, 16, 30, 18), juce::Justification::centredLeft);
    if (! host)
    {
        auto start = std::make_shared<double> (bpm);
        hot (br, "Tempo: drag up or down (Shift for fine steps)", [start, this] (const juce::MouseEvent&) { *start = proc.apvts.getRawParameterValue ("bpm")->load(); },
             [start, this] (const juce::MouseEvent& e) { proc.setParam ("bpm", (float) juce::jlimit (60.0, 200.0, *start - e.getDistanceFromDragStartY() * (e.mods.isShiftDown() ? 0.1 : 0.5))); });
    }
    x += 110;
    g.setColour (MCol::mute); g.setFont (MCol::font (12.f));
    g.drawText ("SEED " + String (p.seed), juce::Rectangle<float> (x, 16, 110, 18), juce::Justification::centredLeft);
    x = chip (g, x + 110, 16, "Random", false, "A new seed: different hits flip when TWIST is under 100%, and rests land elsewhere",
              [this] { proc.setSeed ((uint32_t) juce::Random::getSystemRandom().nextInt (1000000)); say ("New seed " + String (proc.pattern().seed) + "."); });
    // pass lamp
    const auto& v = views[2].kind != Kind::P ? views[2] : views[1].kind != Kind::P ? views[1] : views[3];
    Kind lampKind = Kind::P;
    for (auto& vv : views) if (vv.kind != Kind::P && vv.changed) { lampKind = vv.kind; break; }
    juce::ignoreUnused (v);
    g.setFont (MCol::font (12.f)); g.setColour (lampKind == Kind::P ? MCol::mute : MCol::acc);
    g.drawText (lampKind == Kind::P ? utf8 ("pass \xE2\x96\xB2 A") : utf8 ("pass \xE2\x96\xBC B \xC2\xB7 ") + kindWords (lampKind),
                juce::Rectangle<float> (W - 250, 16, 216, 18), juce::Justification::centredRight);

    // preset row
    chip (g, 34, 50, utf8 ("\xE2\x80\xB9"), false, "Previous preset", [this] { const int i = presetBox.getSelectedItemIndex(); presetBox.setSelectedItemIndex ((i + presetBox.getNumItems() - 1) % presetBox.getNumItems()); });
    chip (g, 454, 50, utf8 ("\xE2\x80\xBA"), false, "Next preset", [this] { const int i = presetBox.getSelectedItemIndex(); presetBox.setSelectedItemIndex ((i + 1) % presetBox.getNumItems()); });
    const String sub = utf8 (p.category.c_str()).fromLastOccurrenceOf (utf8 ("\xE2\x80\xBA"), false, false).trim();
    g.setColour (MCol::mute); g.setFont (MCol::font (12.f));
    g.drawText (sub + (p.origin.empty() ? "" : utf8 (" \xC2\xB7 ") + utf8 (p.origin.c_str())), juce::Rectangle<float> (490, 50, W - 490 - 210, 18), juce::Justification::centredLeft, true);
    hot ({ 490, 50, (float) W - 490 - 210, 18 }, utf8 (p.utility.empty() ? p.origin.c_str() : ("Pass B: " + p.utility).c_str()), [] (const juce::MouseEvent&) {});
    float rx = W - 200;
    rx = chip (g, rx, 50, "Reset", false, "Load this preset again, losing your edits", [this] { proc.loadPreset (proc.presetIndex()); say ("Reloaded."); });
    chip (g, rx, 50, "Clear", false, "Clear every step in every lane", [this] { proc.clearAll(); say ("Cleared every lane."); });

    // status line
    String st;
    if (proc.isRunning())
    {
        const auto T = (int64_t) std::floor (proc.displayTick()); const auto bar = barTicks (p);
        st << "BAR " << (int) (T / bar + 1) << "   STEP " << (int) ((T % bar) / kStep16 + 1) << "   ";
    }
    else st << (proc.hostIsDriving() ? "" : "Press [ PLAY ] or play your DAW.   ");
    juce::StringArray onB;
    for (int i = 0; i < kLanes; ++i) if (views[(size_t) i].kind != Kind::P && views[(size_t) i].changed) onB.add (kRoles[i]);
    if (const int sn = proc.playingSnapshot(); sn >= 0) st << "SNAPSHOT " << (sn + 1) << "   ";
    if (proc.isRunning()) st << utf8 (selecta::guardNote (proc.floorResult()).c_str()) << (proc.floorResult().restored ? "   " : "");
    if (onB.size()) st << "ON B " << onB.joinIntoString (", ") << "   ";
    if (msg.isNotEmpty()) st << msg << "   ";
    st << utf8 (describe (p).c_str());
    g.setColour (MCol::ink2); g.setFont (MCol::font (11.f));
    g.drawText (st, juce::Rectangle<float> (34, 80, W - 68 - 510, 16), juce::Justification::centredLeft, true);
}

int MobiusView::laneAt (float y) const
{
    const float y0 = gridArea.getY();
    const int li = (int) std::floor ((y - y0) / (laneH + ghostH));
    if (li < 0 || li >= kLanes) return -1;
    return (y - y0 - li * (laneH + ghostH)) <= laneH ? li : -1;
}
int MobiusView::stepAt (int li, float x) const
{
    const int n = laneGeom (proc.pattern(), li).n;
    return juce::jlimit (0, n - 1, (int) std::floor ((x - gridArea.getX()) / gridArea.getWidth() * n));
}

void MobiusView::paintGrid (juce::Graphics& g)
{
    const auto& p = proc.pattern();
    nameArea = { 34, 120, 270, kLanes * (laneH + ghostH) };
    gridArea = { 304, 120, (float) W - 304 - 34, kLanes * (laneH + ghostH) };
    // step numbers
    g.setFont (MCol::font (10.f));
    for (int i = 0; i < p.length16; ++i)
    {
        g.setColour (i % 4 == 0 ? MCol::ink2 : MCol::mute);
        const float x = gridArea.getX() + (i + 0.5f) / p.length16 * gridArea.getWidth();
        g.drawText (String (i + 1), juce::Rectangle<float> (x - 12, 102, 24, 14), juce::Justification::centred);
    }
    for (int li = 0; li < kLanes; ++li)
    {
        const float y = gridArea.getY() + li * (laneH + ghostH);
        const auto& L = p.mobius.lanes[(size_t) li]; const auto& v = views[(size_t) li];
        const bool onB = v.kind != Kind::P;
        // name column
        g.setColour (MCol::lane (li)); g.fillRect (juce::Rectangle<float> (34, y + laneH / 2 - 3, 6, 6));
        g.setColour (MCol::ink2); g.setFont (MCol::font (13.f));
        g.drawText (String (kRoles[li]) + (L.anchor ? utf8 (" \xE2\x9A\x93") : ""), juce::Rectangle<float> (48, y, 110, laneH), juce::Justification::centredLeft);
        g.setFont (MCol::font (11.f));
        String info = onB ? utf8 ("B \xC2\xB7 ") + kindWords (v.kind) + (v.nBars > 1 ? " " + String (v.barOff + 1) + "/" + String (v.nBars) : "") + (v.changed ? "" : utf8 (" \xC2\xB7 same"))
                          : utf8 (p.rows[(size_t) li].res.c_str()) + utf8 (" \xC2\xB7 ") + (li == 6 && proc.sound (6) == 0 && proc.hasRecordedTexture() ? String ("rec") : "s" + String (proc.sound (li) + 1));
        g.setColour (onB ? MCol::acc : MCol::mute);
        g.drawText (info, juce::Rectangle<float> (150, y, 92, laneH), juce::Justification::centredLeft, true);
        float bx = 244;
        auto lb = [&] (const char* t, bool on, const String& tip, std::function<void()> fn) {
            g.setColour (on ? MCol::acc : MCol::mute); g.setFont (MCol::font (11.f));
            g.drawText (utf8 (t), juce::Rectangle<float> (bx, y, 12, laneH), juce::Justification::centred);
            hot ({ bx - 1, y + 6, 13, laneH - 12 }, tip, [fn] (const juce::MouseEvent&) { fn(); });
            bx += 12;
        };
        lb ("\xE2\x80\xB9", false, "Previous sound for this lane", [this, li] { proc.setSound (li, (proc.sound (li) + 5) % 6); proc.audition (li); });
        lb ("\xE2\x80\xBA", false, "Next sound for this lane", [this, li] { proc.setSound (li, (proc.sound (li) + 1) % 6); proc.audition (li); });
        lb ("L", L.anchor, "Anchor: this lane never flips (L = lock against changes)", [this, li, anchor = L.anchor] {
            proc.editParam ("anchor_" + MobiusProcessor::laneKey (li), anchor ? 0.f : 1.f, String (kRoles[li]) + " anchor"); say (String (kRoles[li]) + (anchor ? " flips again." : " is anchored: it never flips.")); });
        lb ("M", proc.muted (li), "Mute this lane", [this, li] { proc.toggleMute (li); });
        lb ("S", proc.soloed (li), "Solo this lane", [this, li] { proc.toggleSolo (li); });
        // tracks
        const juce::Rectangle<float> tr (gridArea.getX(), y, gridArea.getWidth(), laneH), gh (gridArea.getX(), y + laneH, gridArea.getWidth(), ghostH);
        const double since = juce::Time::getMillisecondCounterHiRes() - flashAt[(size_t) li];
        if (onB) g.setColour (MCol::acc.withAlpha (0.07f)), g.fillRect (tr);
        if (since < 600) g.setColour (MCol::acc.withAlpha ((float) (0.3 * (1 - since / 600)))), g.fillRect (tr);
        paintLane (g, li, tr, gh);
    }
    // playhead
    if (proc.isRunning())
    {
        int ref = 0;
        for (int i = 0; i < kLanes; ++i) if (! p.mobius.lanes[(size_t) i].anchor && ! p.rows[(size_t) i].steps.empty()) { ref = i; break; }
        const auto gm = laneGeom (p, ref);
        const auto pa = passAt (p, ref, proc.displayLaneTick (ref), proc.cycles());
        const float x = gridArea.getX() + (float) ((double) (pa.offset % gm.len) / (double) gm.len) * gridArea.getWidth();
        g.setColour (MCol::acc); g.drawVerticalLine ((int) x, gridArea.getY(), gridArea.getBottom());
    }
    g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
    g.drawText (utf8 ("diamond = velocity \xC2\xB7 hollow row = the other pass \xC2\xB7 on pass B: ring = new hit, \xC3\x97 = moved away, dashed = old loudness, letter = another lane's sound"),
                juce::Rectangle<float> (34, gridArea.getBottom() + 4, W - 200, 16), juce::Justification::centredLeft, true);
    chip (g, W - 120, gridArea.getBottom() + 3, "show B", showB, "Show pass B in the grid while stopped, with what changed marked", [this] { showB = ! showB; updateViews(); repaint(); });
    // grid editing: click = hit on/off, drag = velocity, right-click = accent
    hot (gridArea, "Click: hit on/off. Drag up or down: velocity (Shift = fine). Right-click: accent.", [this] (const juce::MouseEvent& e) {
        const int li = laneAt (e.position.y);
        if (li < 0) return;
        const int s = stepAt (li, e.position.x);
        proc.beginGesture();
        select (li, s);
        auto& steps = proc.pattern().rows[(size_t) li].steps;
        if (e.mods.isPopupMenu())
        {
            auto it = steps.find (s);
            if (it == steps.end()) return;
            Step st = it->second; st.accent = ! st.accent; proc.setStep (li, s, st);
            say (String (kRoles[li]) + " step " + String (s + 1) + (st.accent ? " accented." : ": accent off.") + explainLane (li));
            return;
        }
        if (views[(size_t) li].kind != Kind::P) say (String (kRoles[li]) + " is showing pass B: edits change pass A, the written pattern, and pass B follows.");
        drag = { li, s, e.position.y, 100, false, steps.count (s) > 0 };
        if (! drag.existed) proc.setStep (li, s, Step {});
        drag.v0 = proc.pattern().rows[(size_t) li].steps.at (s).velocity;
    }, [this] (const juce::MouseEvent& e) {
        if (drag.lane < 0) return;
        const float dy = drag.y0 - e.position.y;
        if (std::abs (dy) > 3) drag.moved = true;
        if (! drag.moved) return;
        Step st = proc.pattern().rows[(size_t) drag.lane].steps.at (drag.step);
        st.velocity = juce::jlimit (1.0, 127.0, std::round (drag.v0 + dy * (e.mods.isShiftDown() ? 0.25 : 1.0)));
        proc.setStep (drag.lane, drag.step, st);
        say (String (kRoles[drag.lane]) + " step " + String (drag.step + 1) + ": velocity " + String ((int) st.velocity) + ".");
    });
}

void MobiusView::paintLane (juce::Graphics& g, int li, juce::Rectangle<float> tr, juce::Rectangle<float> gh)
{
    const auto& p = proc.pattern(); const auto gm = laneGeom (p, li); const int n = gm.n;
    const auto& v = views[(size_t) li]; const bool onB = v.kind != Kind::P;
    auto xOf = [&] (int64_t t) { return tr.getX() + ((float) t / gm.res + 0.5f) / n * tr.getWidth(); };
    auto diamond = [&] (float cx, float cy, float size, juce::Colour c, bool filled, bool dashed = false) {
        const float r = size * 0.5f;
        juce::Path d; d.startNewSubPath (cx, cy - r); d.lineTo (cx + r, cy); d.lineTo (cx, cy + r); d.lineTo (cx - r, cy); d.closeSubPath();
        g.setColour (c);
        if (filled) g.fillPath (d);
        else if (dashed) { juce::Path o; const float dl[] = { 2.f, 2.f }; juce::PathStrokeType (1.f).createDashedStroke (o, d, dl, 2); g.fillPath (o); }
        else g.strokePath (d, juce::PathStrokeType (1.f));
    };
    const float cy = tr.getCentreY();
    for (int i = 0; i < n; ++i) { g.setColour (i % 4 == 0 ? MCol::beat : MCol::faint); g.fillRect (juce::Rectangle<float> (xOf ((int64_t) i * gm.res) - 1.5f, cy - 1.5f, 3, 3)); }
    const auto A = baseHits (p, li);
    auto eff = [] (const Hit& h) { return std::min (127.0, h.velocity + (h.accent ? 20 : 0)); };
    auto sz = [&] (const Hit& h) { return 7.f + (float) eff (h) / 127.f * 9.f; };
    if (! onB)
    {
        for (auto& h : A)
        {
            diamond (xOf (h.t), cy, sz (h), MCol::lane (li), true);
            if (h.accent) diamond (xOf (h.t), cy, sz (h) + 6, MCol::lane (li), false);
        }
    }
    else
    {
        const int64_t off = v.barOff * gm.len;
        std::map<int64_t, const Hit*> aAt; for (auto& h : A) aAt[h.t] = &h;
        std::set<int64_t> bAt;
        for (auto hc : passHits (proc.shown(), li, v.seg, v.morph))
        {
            if (hc.t < off || hc.t >= off + gm.len) continue;
            hc.t -= off; bAt.insert (hc.t);
            const auto it = aAt.find (hc.t);
            const float x = xOf (hc.t);
            if (it != aAt.end() && std::abs (eff (*it->second) - eff (hc)) >= 6) diamond (x, cy, sz (*it->second), MCol::lane (li), false, true);
            diamond (x, cy, sz (hc), MCol::lane (hc.sound), true);
            if (it == aAt.end() || hc.layer) diamond (x, cy, sz (hc) + 7, MCol::acc, false);
            if (hc.sound != li) { g.setColour (MCol::lane (hc.sound)); g.setFont (MCol::font (9.f)); g.drawText (kShortRole[hc.sound], juce::Rectangle<float> (x - 10, tr.getY(), 20, 10), juce::Justification::centred); }
        }
        g.setFont (MCol::font (13.f)); g.setColour (MCol::mute);
        for (auto& h : A) if (! bAt.count (h.t)) g.drawText (utf8 ("\xC3\x97"), juce::Rectangle<float> (xOf (h.t) - 8, cy - 8, 16, 16), juce::Justification::centred);
    }
    // ghost row: the other side of the strip
    const float gy = gh.getCentreY();
    const auto& L = p.mobius.lanes[(size_t) li];
    String lab;
    if (onB)
    {
        for (auto& h : A) diamond (xOf (h.t), gy, 5.f + (float) h.velocity / 127.f * 7.f, MCol::lane (li), false);
        lab = "A as written";
    }
    else if (! L.anchor && ! A.empty())
    {
        const auto& cyc = proc.cycles()[(size_t) li];
        for (auto& s : cyc.segs)
            if (s.kind != Kind::P)
            {
                for (auto& h : s.hits) if (h.t < gm.len) diamond (xOf (h.t), gy, 5.f + (float) h.velocity / 127.f * 7.f, MCol::lane (h.sound), false);
                lab = utf8 ("B \xC2\xB7 ") + kindWords (s.kind) + (s.len != gm.len ? utf8 (" \xC2\xB7 ") + String ((double) s.len / (double) barTicks (p), 2) + " bars" : "");
                break;
            }
    }
    else if (L.anchor && ! A.empty()) lab = "anchored";
    if (v.guarded) lab = "held by the floor guard";
    g.setFont (MCol::font (10.f)); g.setColour (MCol::mute);
    g.drawText (lab, juce::Rectangle<float> (150, gh.getY(), 140, gh.getHeight()), juce::Justification::centredLeft, true);
}

void MobiusView::paintMobiusTab (juce::Graphics& g, juce::Rectangle<float> a)
{
    auto& ap = proc.apvts;
    auto ch = [&] (const String& id) { return (int) std::lround (ap.getRawParameterValue (id)->load()); };
    g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
    float y = a.getY();
    g.drawText ("CYCLE", juce::Rectangle<float> (a.getX(), y, 100, 18), juce::Justification::centredLeft);
    const char* tips[] = { "The loop repeats as written: M\xC3\xB6" "bius off", "Pass A as written, pass B flipped: the M\xC3\xB6" "bius loop", "Pass A as written, pass B backwards (like Bach's Crab Canon)",
                           "Pass A as written, pass B flipped and backwards", "Four passes: as written, backwards, flipped, then flipped and backwards", "Every pass plays the phrase and its flip together" };
    float x = a.getX() + 110;
    for (int i = 0; i < 6; ++i) x = chip (g, x, y, utf8 (cycleName ((Cycle) i)), ch ("cycle") == i, utf8 (tips[i]), [this, i] { proc.editParam ("cycle", (float) i, "cycle"); });
    y += 24;
    g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
    g.drawText ("TWIST EVERY", juce::Rectangle<float> (a.getX(), y, 100, 18), juce::Justification::centredLeft);
    const char* ev[] = { "1 pass", "2 passes", "4 passes", "last of 4", "last of 8" };
    x = a.getX() + 110;
    for (int i = 0; i < 5; ++i) x = chip (g, x, y, ev[i], ch ("every") == i, i < 3 ? "Each pass of the cycle plays this many times" : "The flip plays only on the last pass, like a turnaround bar (A A A B)", [this, i] { proc.editParam ("every", (float) i, "twist every"); });
    g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
    g.drawText ("LANE PAIRS", juce::Rectangle<float> (x + 30, y, 90, 18), juce::Justification::centredLeft);
    x += 120;
    x = chip (g, x, y, utf8 ("kick\xE2\x86\x94hat"), ch ("laneTable") == 0, utf8 ("Lane flip pairs: Kick\xE2\x86\x94Hat, Snare\xE2\x86\x94Rim, Tom/Bell\xE2\x86\x94Shaker"), [this] { proc.editParam ("laneTable", 0, "lane pairs"); });
    chip (g, x, y, utf8 ("kick\xE2\x86\x94tom"), ch ("laneTable") == 1, utf8 ("Lane flip pairs: Kick\xE2\x86\x94Tom/Bell, Snare\xE2\x86\x94Rim, Hat\xE2\x86\x94Shaker"), [this] { proc.editParam ("laneTable", 1, "lane pairs"); });
    y += 28;
    // the lane table
    const float cw[] = { 110, 74, 90, 110, 70, 86, 70, 80 };
    const char* hd[] = { "LANE", "ANCHOR", "VELOCITY", "LANE FLIP", "RESTS", "BACK", "RINGS", "GAPS" };
    x = a.getX();
    g.setFont (MCol::font (10.f)); g.setColour (MCol::mute);
    for (int c = 0; c < 8; ++c) { g.drawText (hd[c], juce::Rectangle<float> (x, y, cw[c], 14), juce::Justification::centredLeft); x += cw[c]; }
    y += 16;
    const auto& p = proc.pattern();
    const char* velN[] = { "range", "axis", "rank", "off" };
    const char* gapN[] = { "bars", "run", "fit" };
    for (int li = 0; li < kLanes; ++li, y += 17)
    {
        const auto& L = p.mobius.lanes[(size_t) li]; const String k = MobiusProcessor::laneKey (li);
        x = a.getX();
        g.setColour (MCol::lane (li)); g.fillRect (juce::Rectangle<float> (x, y + 6, 6, 6));
        g.setColour (MCol::ink2); g.setFont (MCol::font (12.f)); g.drawText (kRoles[li], juce::Rectangle<float> (x + 12, y, 100, 17), juce::Justification::centredLeft);
        x += cw[0];
        const bool en = ! L.anchor;
        chip (g, x, y, L.anchor ? "on" : "off", L.anchor, "An anchored lane never flips and keeps its lane partner in place", [this, k, a = L.anchor] { proc.editParam ("anchor_" + k, a ? 0.f : 1.f, k + " anchor"); }); x += cw[1];
        const int vi = ch ("vel_" + k);
        chip (g, x, y, velN[vi], vi != 3, "Velocity flip: range = loud becomes soft within the lane, axis = mirror about VEL AXIS, rank = mirror the lane's own levels. Click to change.",
              [this, k, vi] { proc.editParam ("vel_" + k, (float) ((vi + 1) % 4), k + " velocity flip"); }, en); x += cw[2];
        const int partner = (ch ("laneTable") == 1 ? std::array<int, 7> { 4, 3, 5, 1, 0, 2, 6 } : std::array<int, 7> { 2, 3, 0, 1, 5, 4, 6 })[(size_t) li];
        chip (g, x, y, L.lane ? utf8 ("\xE2\x86\x92 ") + String (kRoles[partner]).toLowerCase() : String ("off"), L.lane, "Pass B plays this lane on its partner's sound", [this, k, on = L.lane] { proc.editParam ("lane_" + k, on ? 0.f : 1.f, k + " lane flip"); }, en); x += cw[3];
        chip (g, x, y, L.rests ? "on" : "off", L.rests, "Pass B plays in this lane's gaps instead of its hits, never more hits than written", [this, li, on = L.rests] { proc.setLaneFlag (li, "rests", ! on); }, en); x += cw[4];
        chip (g, x, y, L.back ? "on @" + String (L.backAt + 1) : String ("off"), L.back, "Backwards in cycles that include back. Click: on/off. Shift-click: move the mirror step (on step 15, son clave 3-2 becomes 2-3).",
              [this, li, k, on = L.back, at = L.backAt] {
                  if (juce::ModifierKeys::currentModifiers.isShiftDown() && on) proc.setLaneBackAt (li, (at + 1) % laneGeom (proc.pattern(), li).n);
                  else proc.editParam ("back_" + k, on ? 0.f : 1.f, k + " back"); }, en); x += cw[5];
        chip (g, x, y, L.rings ? "on" : "off", L.rings, "Long notes become short and short become long", [this, li, on = L.rings] { proc.setLaneFlag (li, "rings", ! on); }, en); x += cw[6];
        chip (g, x, y, L.gaps ? gapN[(int) L.gapLen] : "off", L.gaps, "Gaps mirrored on the note-value ladder. bars: pass B padded to whole bars; run: its own length; fit: squeezed into the loop. Click to change.",
              [this, li, on = L.gaps, gl = (int) L.gapLen] {
                  if (! on) { proc.setLaneFlag (li, "gaps", true); proc.setLaneGapLen (li, GapLen::Bars); }
                  else if (gl < 2) proc.setLaneGapLen (li, (GapLen) (gl + 1));
                  else proc.setLaneFlag (li, "gaps", false); }, en);
    }
}

void MobiusView::paintMacrosTab (juce::Graphics& g, juce::Rectangle<float> a)
{
    struct M { const char* id; const char* name; const char* tip; float def; };
    const M ms[] = { { "twist", "TWIST", "How many hits flip on pass B. The seed decides which, and the same hits flip every time.", 100 },
                     { "blend", "BLEND", "Plays the flipped hits on top of pass A too, quieter.", 0 },
                     { "density", "REST DENSITY", "For lanes with RESTS on: how much of the gap space pass B fills.", 50 },
                     { "velAxis", "VEL AXIS", "The level that stays put when velocity flips about an axis (and for lanes whose hits share one level).", 64 },
                     { "gapAxis", "GAP AXIS", "For lanes with GAPS on: the note value that stays put.", 7 },
                     { "level", "LEVEL", "Output level.", 0 } };
    const float w = (a.getWidth() - 5 * 28) / 6;
    for (int i = 0; i < 6; ++i)
    {
        auto* prm = proc.apvts.getParameter (ms[i].id);
        const float x = a.getX() + i * (w + 28), y = a.getY() + 10;
        g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
        g.drawText (ms[i].name, juce::Rectangle<float> (x, y, w, 16), juce::Justification::centredLeft);
        g.setFont (MCol::font (14.f)); g.setColour (MCol::ink);
        g.drawText (prm->getCurrentValueAsText(), juce::Rectangle<float> (x, y, w, 16), juce::Justification::centredRight);
        const juce::Rectangle<float> bar (x, y + 26, w, 6);
        g.setColour (MCol::track); g.fillRoundedRectangle (bar, 3);
        g.setColour (MCol::acc); g.fillRoundedRectangle (bar.withWidth (w * prm->getValue()), 3);
        const String id = ms[i].id; const float def = ms[i].def;
        auto start = std::make_shared<float> (0.f);
        const String nm = String (ms[i].name).toLowerCase();
        hot ({ x, y, w, 40 }, String (ms[i].tip) + " Drag left or right; double-click to reset.",
             [this, prm, start] (const juce::MouseEvent&) { proc.beginGesture(); *start = prm->getValue(); },
             [this, prm, start, w, id, nm] (const juce::MouseEvent& e) { proc.editParam (id, prm->convertFrom0to1 (juce::jlimit (0.f, 1.f, *start + e.getDistanceFromDragStartX() / w * (e.mods.isShiftDown() ? 0.25f : 1.f))), nm); },
             [this, id, def, nm] (const juce::MouseEvent&) { proc.editParam (id, def, nm); });
        const bool armed = proc.learn->learning() == id;
        chip (g, x, y + 46, armed ? "move a knob..." : "MIDI learn", armed, "Click, then move a knob on your controller. Click again to cancel.",
              [this, id, armed] { if (armed) proc.learn->cancel(); else proc.learn->learn (id, selecta::MidiLearn::Mode::Knob); });
    }
}

void MobiusView::number (juce::Graphics& g, juce::Rectangle<float> r, const String& text, const String& tip, double value, double lo, double hi, double per, std::function<void (double)> set, double reset)
{
    g.setFont (MCol::font (12.f)); g.setColour (MCol::ink);
    g.drawText (text, r, juce::Justification::centredLeft);
    hot (r, tip + " Drag up or down (Shift for fine), double-click to reset.", [] (const juce::MouseEvent&) {},
         [value, lo, hi, per, set] (const juce::MouseEvent& e) { set (juce::jlimit (lo, hi, value - e.getDistanceFromDragStartY() * per * (e.mods.isShiftDown() ? 0.2 : 1.0))); },
         [set, reset] (const juce::MouseEvent&) { set (reset); });
}
void MobiusView::paramNumber (juce::Graphics& g, juce::Rectangle<float> r, const String& id, const String& text, const String& tip, double per)
{
    auto* prm = proc.apvts.getParameter (id); const auto& range = prm->getNormalisableRange();
    number (g, r, text, tip, proc.param (id), range.start, range.end, per, [this, id] (double v) { proc.setParam (id, (float) v); }, prm->convertFrom0to1 (prm->getDefaultValue()));
}

void MobiusView::paintOutputTab (juce::Graphics& g, juce::Rectangle<float> a)
{
    using namespace selecta;
    const auto& r = proc.routing(); float x = a.getX(), y = a.getY();
    const auto label = [&] (const char* t, float w) { g.setFont (MCol::font (11.f)); g.setColour (MCol::mute); g.drawText (t, juce::Rectangle<float> (x, y, w, 18), juce::Justification::centredLeft); x += w; };
    const auto put = [this] (auto change) { auto n = proc.routing(); change (n); proc.setRouting (n); repaint(); };
    label ("PLAY", 44);
    x = chip (g, x, y, "Mobius notes", false, "The notes Mobius has always sent, on channel 10.", [this, put] { put ([] (auto& n) { n.routes = MobiusProcessor::defaultRouting().routes; }); say ("Sending Mobius's own notes on channel 10."); });
    for (int d = 0; d < (int) Device::Count; ++d)
        x = chip (g, x, y, deviceName ((Device) d), false, deviceSetup ((Device) d), [this, put, d] { put ([d] (auto& n) { applyDevice ((Device) d, kSelectaRoles, n.routes); }); say (deviceSetup ((Device) d)); });
    const bool midi = proc.param ("midiOut") > 0.5f, in = proc.param ("internal") > 0.5f;
    x += 14;
    x = chip (g, x, y, "MIDI out", midi, "Send every hit as a MIDI note.", [this, midi] { proc.setParam ("midiOut", midi ? 0.f : 1.f); });
    x = chip (g, x, y, "Mobius's sounds", in, "Off: Mobius only sends MIDI, for driving another drum kit.", [this, in] { proc.setParam ("internal", in ? 0.f : 1.f); });
    y += 22; x = a.getX();
    label ("OUTPUTS", 70);
    x = chip (g, x, y, "All on Main", false, "Every lane on the main output.", [put] { put ([] (auto& n) { n.outs.allToMain(); }); });
    x = chip (g, x, y, "One each", false, "Kick stays on Main; every other lane gets its own output. Turn the outputs on in your DAW first.", [put] { put ([] (auto& n) { n.outs.oneEach (kLanes); }); });
    x += 14;
    const bool dk = r.outs.duckOutput > 0;
    x = chip (g, x, y, dk ? "Kick key on out 8" : "Kick key: off", dk, "Out 8 carries a short burst on every kick, even a muted one: feed it to a compressor's sidechain.", [put, dk] { put ([dk] (auto& n) { n.outs.duckOutput = dk ? 0 : 7; }); });
    if (dk) chip (g, x, y, r.duck == DuckSettings::Signal::Key ? "burst" : "envelope", true, "burst: for any compressor's sidechain. envelope: a 0-1 control signal, for DAWs that modulate from audio.",
                  [put] { put ([] (auto& n) { n.duck = n.duck == DuckSettings::Signal::Key ? DuckSettings::Signal::Envelope : DuckSettings::Signal::Key; }); });
    y += 22;
    const float cw[] = { 110, 90, 90, 100, 120, 110, 90, 90, 110 };
    const char* hd[] = { "LANE", "NOTE", "CHANNEL", "SENDS MIDI", "OUTPUT", "LEVEL", "TUNE", "PAN", "MUTE" };
    x = a.getX(); g.setFont (MCol::font (10.f)); g.setColour (MCol::mute);
    for (int c = 0; c < 9; ++c) { g.drawText (hd[c], juce::Rectangle<float> (x, y, cw[c], 14), juce::Justification::centredLeft); x += cw[c]; }
    y += 15;
    for (int li = 0; li < kLanes; ++li, y += 19)
    {
        const auto& t = r.routes[(size_t) li]; x = a.getX(); int c = 0;
        const auto cell = [&] { const juce::Rectangle<float> q (x, y, cw[c] - 8, 18); x += cw[c++]; return q; };
        g.setColour (MCol::lane (li)); g.fillRect (juce::Rectangle<float> (x, y + 6, 6, 6));
        g.setColour (MCol::ink2); g.setFont (MCol::font (12.f)); g.drawText (kRoles[li], cell().withTrimmedLeft (12), juce::Justification::centredLeft);
        number (g, cell(), String (t.note) + " " + juce::MidiMessage::getMidiNoteName (t.note, true, true, 3), "The note this sound sends.", t.note, 0, 127, 0.25, [put, li] (double v) { put ([=] (auto& n) { n.routes[(size_t) li].note = (int) std::lround (v); }); }, MobiusProcessor::midiNoteFor (li));
        number (g, cell(), String (t.channel), "MIDI channel.", t.channel, 1, 16, 0.1, [put, li] (double v) { put ([=] (auto& n) { n.routes[(size_t) li].channel = (int) std::lround (v); }); }, 10);
        { const auto q = cell(); chip (g, q.getX(), y, t.send ? "yes" : "no", t.send, "Send this sound's hits as MIDI.", [put, li] { put ([=] (auto& n) { n.routes[(size_t) li].send = ! n.routes[(size_t) li].send; }); }); }
        { const auto q = cell(); const int o = r.outs.out[(size_t) li]; chip (g, q.getX(), y, o == 0 ? String ("Main") : "Out " + String (o + 1), o > 0, "Which plugin output this sound plays on. An output your DAW has off plays on Main.", [put, li, o] { put ([=] (auto& n) { n.outs.out[(size_t) li] = (uint8_t) ((o + 1) % kOutputs); }); }); }
        const String lv = MobiusProcessor::mixKey (li, "level"), tu = MobiusProcessor::mixKey (li, "tune"), pn = MobiusProcessor::mixKey (li, "pan"), mu = MobiusProcessor::mixKey (li, "mute");
        const float db = juce::Decibels::gainToDecibels (proc.param (lv) / 0.8f, -60.f), pan = proc.param (pn);
        paramNumber (g, cell(), lv, db <= -60.f ? String ("silent") : String (db, 1) + " dB", "Level. 0 dB is the kit as built.", 0.006);
        paramNumber (g, cell(), tu, String (proc.param (tu), 1) + " st", "Tune, in semitones.", 0.1);
        paramNumber (g, cell(), pn, std::abs (pan) < 0.01f ? String ("centre") : String ((int) std::lround (std::abs (pan) * 100)) + (pan < 0 ? " L" : " R"), "Pan.", 0.01);
        const auto q = cell(); const bool armed = proc.learn->learning() == mu;
        chip (g, q.getX(), y, armed ? "press a pad..." : "MIDI learn", armed, "Click, then press a pad on your controller: it mutes and unmutes this lane.",
              [this, mu, armed] { if (armed) proc.learn->cancel(); else proc.learn->learn (mu, selecta::MidiLearn::Mode::Toggle); });
    }
}

void MobiusView::paintKitTab (juce::Graphics& g, juce::Rectangle<float> a)
{
    g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
    g.drawText (utf8 ("Synth kit, 6 sounds per lane \xC2\xB7 Texture's rec is a recorded sample \xC2\xB7 loading your own recordings comes next"),
                juce::Rectangle<float> (a.getX(), a.getY(), a.getWidth(), 16), juce::Justification::centredLeft);
    for (int li = 0; li < kLanes; ++li)
    {
        const float y = a.getY() + 22 + li * 22;
        g.setColour (MCol::lane (li)); g.fillRect (juce::Rectangle<float> (a.getX(), y + 6, 6, 6));
        g.setColour (MCol::ink2); g.setFont (MCol::font (12.f));
        g.drawText (kRoles[li], juce::Rectangle<float> (a.getX() + 12, y, 90, 18), juce::Justification::centredLeft);
        float x = a.getX() + 110;
        for (int v = 0; v < kSoundsPerLane; ++v)
        {
            const bool rec = li == 6 && v == 0 && proc.hasRecordedTexture();
            x = chip (g, x, y, rec ? "rec" : "s" + String (v + 1), proc.sound (li) == v, rec ? "Use the recorded texture sample (click to hear it)" : "Use synth sound " + String (v + 1) + " (click to hear it)",
                      [this, li, v] { proc.setSound (li, v); proc.audition (li); });
        }
    }
    // Club Pass, from the shared library
    const auto& c = proc.club(); const float x0 = a.getX() + 560; float y = a.getY() + 22;
    chip (g, x0, y, c.on ? "Club Pass: on" : "Club Pass: off", c.on, "Punch, balance and an optional sub over the whole kit. Off is the kit as built.", [this, c] { auto n = c; n.on = ! n.on; proc.setClub (n); say (n.on ? "Working the kit over: a second or two." : "Back to the kit as built."); });
    if (proc.kitIsBuilding()) { g.setFont (MCol::font (11.f)); g.setColour (MCol::mute); g.drawText ("working...", juce::Rectangle<float> (x0 + 150, y, 100, 18), juce::Justification::centredLeft); }
    if (! c.on) return;
    y += 28;
    number (g, { x0, y, 200, 18 }, "Punch  " + String ((int) std::lround (c.punch * 100)) + "%", "How hard the start of each sound hits.", c.punch, 0, 1, 0.005, [this] (double v) { auto n = proc.club(); n.punch = (float) v; proc.setClub (n); }, 0.5);
    y += 22;
    number (g, { x0, y, 200, 18 }, "Kick sub  " + String ((int) std::lround (c.sub * 100)) + "%", "A sine under the kick.", c.sub, 0, 1, 0.005, [this] (double v) { auto n = proc.club(); n.sub = (float) v; proc.setClub (n); }, 0);
    y += 22;
    number (g, { x0, y, 260, 18 }, "Tune to  " + (c.key < 0 ? String ("off") : String (selecta::keyName (c.key))), "Tunes the kick and other pitched drums to your track's key.", c.key, -1, 23, 0.1, [this] (double v) { auto n = proc.club(); n.key = (int) std::lround (v); proc.setClub (n); }, -1);
}

juce::String MobiusView::explainLane (int li) const
{
    const auto& p = proc.pattern();
    if (p.rows[(size_t) li].steps.empty() || p.mobius.cycle == Cycle::Same) return {};
    const auto& c = proc.cycles()[(size_t) li];
    const Seg* a = nullptr; for (auto& s : c.segs) if (s.kind == Kind::P) { a = &s; break; }
    bool changes = false;
    for (auto& s : c.segs)
        if (s.kind != Kind::P && a)
        {
            if (s.len != a->len || s.hits.size() != a->hits.size()) { changes = true; break; }
            for (size_t i = 0; i < s.hits.size(); ++i)
                if (s.hits[i].t != a->hits[i].t || s.hits[i].sound != a->hits[i].sound || s.hits[i].velocity != a->hits[i].velocity || s.hits[i].accent != a->hits[i].accent || s.hits[i].gate != a->hits[i].gate) { changes = true; break; }
        }
    if (changes) return {};
    const auto& L = p.mobius.lanes[(size_t) li];
    if (L.anchor) return " " + String (kRoles[li]) + " is anchored, so it never flips: press L on the lane to let it.";
    return " " + String (kRoles[li]) + " sounds the same on pass B with these settings: try another flip in the M\xC3\xB6" "bius tab.";
}

// ---------------------------------------------------------------- mouse
void MobiusView::mouseDown (const juce::MouseEvent& e)
{
    const auto* h = hotAt (e.position);
    active = h ? std::optional<Hot> (*h) : std::nullopt;
    if (active && active->click) active->click (e);
    repaint();
}
void MobiusView::mouseDrag (const juce::MouseEvent& e) { if (active && active->drag) active->drag (e); repaint(); }
void MobiusView::mouseUp (const juce::MouseEvent& e)
{
    if (drag.lane >= 0)
    {
        const int li = drag.lane, s = drag.step;
        if (! drag.moved && drag.existed) { proc.clearStep (li, s); say (String (kRoles[li]) + " step " + String (s + 1) + " removed." + explainLane (li)); }
        else if (! drag.moved) say (String (kRoles[li]) + " step " + String (s + 1) + " added." + explainLane (li));
        else if (msg.isNotEmpty()) say (msg + explainLane (li));
        drag = {};
    }
    proc.endGesture();
    active.reset();
    juce::ignoreUnused (e);
}
void MobiusView::mouseDoubleClick (const juce::MouseEvent& e) { if (auto* h = hotAt (e.position); h && h->dbl) { const auto f = h->dbl; f (e); } repaint(); }
void MobiusView::mouseMove (const juce::MouseEvent& e)
{
    const auto* h = hotAt (e.position);
    const String t = h ? h->tip : String();
    if (t != hoverTip) { hoverTip = t; repaint(); }
}

// ---------------------------------------------------------------- editor
MobiusEditor::MobiusEditor (MobiusProcessor& p) : AudioProcessorEditor (p), view (p)
{
    addAndMakeVisible (view);
    view.setBounds (0, 0, MobiusView::W, MobiusView::H);
    constrainer.setFixedAspectRatio ((double) MobiusView::W / MobiusView::H);
    constrainer.setSizeLimits (MobiusView::W * 6 / 10, MobiusView::H * 6 / 10, MobiusView::W * 3 / 2, MobiusView::H * 3 / 2);
    setConstrainer (&constrainer);
    setResizable (true, true);
    setSize (MobiusView::W, MobiusView::H);
}
void MobiusEditor::resized()
{
    const float s = (float) getWidth() / MobiusView::W;
    view.setTransform (juce::AffineTransform::scale (s));
}
