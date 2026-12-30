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
MobiusView::MobiusView (MobiusProcessor& p) : proc (p)
{
    setLookAndFeel (&lnf);
    addAndMakeVisible (presetBox);
    presetBox.setLookAndFeel (&lnf);
    presetBox.onChange = [this] {
        const int id = presetBox.getSelectedId();
        if (id > 0 && id - 1 != proc.presetIndex()) { proc.loadPreset (id - 1); say ("Loaded " + utf8 (proc.pattern().name.c_str()) + "."); }
    };
    rebuildPresetBox();
    startTimerHz (30);
}
MobiusView::~MobiusView() { presetBox.setLookAndFeel (nullptr); setLookAndFeel (nullptr); }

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

void MobiusView::resized() { presetBox.setBounds (70, 46, 380, 26); }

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
    g.setColour (! enabled ? MCol::mute.withAlpha (0.4f) : on ? MCol::acc : MCol::mute);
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
        v.kind = pa.kind; v.seg = pa.seg; v.barOff = pa.offset / g.len; v.nBars = (int) std::max<int64_t> (1, (seg.len + g.len / 2) / g.len);
    }
    else if (showB)
        for (size_t i = 0; i < cyc.segs.size(); ++i)
            if (cyc.segs[i].kind != Kind::P) { v.kind = cyc.segs[i].kind; v.seg = (int) i; v.nBars = (int) std::max<int64_t> (1, (cyc.segs[i].len + g.len / 2) / g.len); break; }
    if (v.kind != Kind::P)
    {   // does this bar of the pass differ from pass A at all?
        const auto A = baseHits (p, li);
        const auto& seg = cyc.segs[(size_t) v.seg];
        const int64_t off = v.barOff * g.len;
        std::vector<Hit> B;
        for (auto h : seg.hits) if (h.t >= off && h.t < off + g.len) { h.t -= off; B.push_back (h); }
        v.changed = B.size() != A.size();
        for (size_t i = 0; ! v.changed && i < B.size(); ++i)
            v.changed = B[i].t != A[i].t || B[i].sound != li || B[i].velocity != A[i].velocity || B[i].accent != A[i].accent || B[i].gate != A[i].gate || B[i].layer;
    }
    return v;
}

void MobiusView::updateViews()
{
    const int64_t T = (int64_t) std::floor (proc.displayTick());
    const double now = juce::Time::getMillisecondCounterHiRes();
    for (int li = 0; li < kLanes; ++li)
    {
        const View v = viewFor (li, T);
        if (proc.isRunning() && v.kind != views[(size_t) li].kind && (v.changed || views[(size_t) li].changed)) flashAt[(size_t) li] = now;
        views[(size_t) li] = v;
    }
}

void MobiusView::timerCallback() { updateViews(); repaint(); }

// ---------------------------------------------------------------- paint
void MobiusView::paint (juce::Graphics& g)
{
    hots.clear();
    g.fillAll (MCol::bg);
    paintTop (g);
    paintGrid (g);
    // tabs
    const float ty = 520;
    float x = 34;
    const char* names[] = { "M\xC3\xB6" "BIUS", "MACROS", "KIT" };
    for (int i = 0; i < 3; ++i) x = chip (g, x, ty, utf8 (names[i]), tab == i, "Show the " + utf8 (names[i]).toLowerCase() + " controls", [this, i] { tab = i; repaint(); });
    g.setColour (MCol::faint); g.drawHorizontalLine ((int) ty + 24, 34.f, (float) W - 34);
    const juce::Rectangle<float> area (34, ty + 34, W - 68, H - ty - 44);
    if (tab == 0) paintMobiusTab (g, area); else if (tab == 1) paintMacrosTab (g, area); else paintKitTab (g, area);
    if (hoverTip.isNotEmpty())
    {
        g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
        g.drawText (hoverTip, juce::Rectangle<float> (34, H - 18, W - 68, 14), juce::Justification::centredLeft, true);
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
    if (onB.size()) st << "ON B " << onB.joinIntoString (", ") << "   ";
    st << utf8 (describe (p).c_str());
    if (msg.isNotEmpty()) st << "   " << msg;
    g.setColour (MCol::ink2); g.setFont (MCol::font (11.f));
    g.drawText (st, juce::Rectangle<float> (34, 80, W - 68, 16), juce::Justification::centredLeft, true);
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
            proc.setParam ("anchor_" + MobiusProcessor::laneKey (li), anchor ? 0.f : 1.f); say (String (kRoles[li]) + (anchor ? " flips again." : " is anchored: it never flips.")); });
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
        const auto pa = passAt (p, ref, (int64_t) std::floor (proc.displayTick()), proc.cycles());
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
        const auto& seg = proc.cycles()[(size_t) li].segs[(size_t) v.seg];
        const int64_t off = v.barOff * gm.len;
        std::map<int64_t, const Hit*> aAt; for (auto& h : A) aAt[h.t] = &h;
        std::set<int64_t> bAt;
        for (auto hc : seg.hits)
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
    for (int i = 0; i < 6; ++i) x = chip (g, x, y, utf8 (cycleName ((Cycle) i)), ch ("cycle") == i, utf8 (tips[i]), [this, i] { proc.setParam ("cycle", (float) i); });
    y += 24;
    g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
    g.drawText ("TWIST EVERY", juce::Rectangle<float> (a.getX(), y, 100, 18), juce::Justification::centredLeft);
    const char* ev[] = { "1 pass", "2 passes", "4 passes", "last of 4", "last of 8" };
    x = a.getX() + 110;
    for (int i = 0; i < 5; ++i) x = chip (g, x, y, ev[i], ch ("every") == i, i < 3 ? "Each pass of the cycle plays this many times" : "The flip plays only on the last pass, like a turnaround bar (A A A B)", [this, i] { proc.setParam ("every", (float) i); });
    g.setFont (MCol::font (11.f)); g.setColour (MCol::mute);
    g.drawText ("LANE PAIRS", juce::Rectangle<float> (x + 30, y, 90, 18), juce::Justification::centredLeft);
    x += 120;
    x = chip (g, x, y, utf8 ("kick\xE2\x86\x94hat"), ch ("laneTable") == 0, utf8 ("Lane flip pairs: Kick\xE2\x86\x94Hat, Snare\xE2\x86\x94Rim, Tom/Bell\xE2\x86\x94Shaker"), [this] { proc.setParam ("laneTable", 0); });
    chip (g, x, y, utf8 ("kick\xE2\x86\x94tom"), ch ("laneTable") == 1, utf8 ("Lane flip pairs: Kick\xE2\x86\x94Tom/Bell, Snare\xE2\x86\x94Rim, Hat\xE2\x86\x94Shaker"), [this] { proc.setParam ("laneTable", 1); });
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
        chip (g, x, y, L.anchor ? "on" : "off", L.anchor, "An anchored lane never flips and keeps its lane partner in place", [this, k, a = L.anchor] { proc.setParam ("anchor_" + k, a ? 0.f : 1.f); }); x += cw[1];
        const int vi = ch ("vel_" + k);
        chip (g, x, y, velN[vi], vi != 3, "Velocity flip: range = loud becomes soft within the lane, axis = mirror about VEL AXIS, rank = mirror the lane's own levels. Click to change.",
              [this, k, vi] { proc.setParam ("vel_" + k, (float) ((vi + 1) % 4)); }, en); x += cw[2];
        const int partner = (ch ("laneTable") == 1 ? std::array<int, 7> { 4, 3, 5, 1, 0, 2, 6 } : std::array<int, 7> { 2, 3, 0, 1, 5, 4, 6 })[(size_t) li];
        chip (g, x, y, L.lane ? utf8 ("\xE2\x86\x92 ") + String (kRoles[partner]).toLowerCase() : String ("off"), L.lane, "Pass B plays this lane on its partner's sound", [this, k, on = L.lane] { proc.setParam ("lane_" + k, on ? 0.f : 1.f); }, en); x += cw[3];
        chip (g, x, y, L.rests ? "on" : "off", L.rests, "Pass B plays in this lane's gaps instead of its hits, never more hits than written", [this, li, on = L.rests] { proc.setLaneFlag (li, "rests", ! on); }, en); x += cw[4];
        chip (g, x, y, L.back ? "on @" + String (L.backAt + 1) : String ("off"), L.back, "Backwards in cycles that include back. Click: on/off. Shift-click: move the mirror step (on step 15, son clave 3-2 becomes 2-3).",
              [this, li, k, on = L.back, at = L.backAt] {
                  if (juce::ModifierKeys::currentModifiers.isShiftDown() && on) proc.setLaneBackAt (li, (at + 1) % laneGeom (proc.pattern(), li).n);
                  else proc.setParam ("back_" + k, on ? 0.f : 1.f); }, en); x += cw[5];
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
        hot ({ x, y, w, 40 }, String (ms[i].tip) + " Drag left or right; double-click to reset.",
             [this, prm, start] (const juce::MouseEvent&) { *start = prm->getValue(); prm->beginChangeGesture(); gestureParam = prm; },
             [prm, start, w] (const juce::MouseEvent& e) { prm->setValueNotifyingHost (juce::jlimit (0.f, 1.f, *start + e.getDistanceFromDragStartX() / w * (e.mods.isShiftDown() ? 0.25f : 1.f))); },
             [this, id, def] (const juce::MouseEvent&) { proc.setParam (id, def); });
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
    active = hotAt (e.position);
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
    // end any open macro gesture
    if (gestureParam != nullptr) { gestureParam->endChangeGesture(); gestureParam = nullptr; }
    active = nullptr;
    juce::ignoreUnused (e);
}
void MobiusView::mouseDoubleClick (const juce::MouseEvent& e) { if (auto* h = hotAt (e.position); h && h->dbl) h->dbl (e); repaint(); }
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
