#include "Controls.h"

namespace selecta::ui
{
using juce::Colour; using juce::String;

juce::Font mono (float h, bool bold) { return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), h, bold ? juce::Font::bold : juce::Font::plain)); }

Look::Look (const Theme& t) : theme (t)
{
    setColour (juce::ResizableWindow::backgroundColourId, colour (t.background));
    setColour (juce::Label::textColourId, colour (t.text));
    setColour (juce::ComboBox::textColourId, colour (t.text));
    setColour (juce::ComboBox::backgroundColourId, colour (t.track));
    setColour (juce::PopupMenu::backgroundColourId, colour (t.panel));
    setColour (juce::PopupMenu::textColourId, colour (t.text));
    setColour (juce::PopupMenu::highlightedBackgroundColourId, colour (t.faint));
    setColour (juce::PopupMenu::highlightedTextColourId, colour (t.accent));
    setColour (juce::TooltipWindow::backgroundColourId, colour (t.panel));
    setColour (juce::TooltipWindow::textColourId, colour (t.text));
    setColour (juce::TextButton::textColourOffId, colour (t.idle));
    setColour (juce::TextButton::textColourOnId, colour (t.accent));
    setColour (juce::Slider::trackColourId, colour (t.accent));
}
void Look::drawButtonBackground (juce::Graphics& g, juce::Button& b, const Colour&, bool over, bool down)
{
    if (over || down) { g.setColour (colour (theme.faint)); g.fillRoundedRectangle (b.getLocalBounds().toFloat(), 3); }
    if (b.hasKeyboardFocus (false)) { g.setColour (colour (theme.accent)); g.drawRoundedRectangle (b.getLocalBounds().toFloat().reduced (0.5f), 3, 1); }
}
void Look::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool down)
{
    g.setFont (mono (13, b.getToggleState()));
    g.setColour (! b.isEnabled() ? colour (theme.hint) : b.getToggleState() || down ? b.findColour (juce::TextButton::textColourOnId) : b.findColour (juce::TextButton::textColourOffId));
    g.drawText ("[" + b.getButtonText() + "]", b.getLocalBounds(), juce::Justification::centred, false);
}
void Look::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider::SliderStyle, juce::Slider& s)
{
    const auto r = juce::Rectangle<float> ((float) x, (float) y + (float) h * 0.5f - 3, (float) w, 6);
    g.setColour (colour (theme.track).brighter (0.1f)); g.fillRoundedRectangle (r, 3);
    g.setColour (s.findColour (juce::Slider::trackColourId)); g.fillRoundedRectangle (r.withRight (juce::jmax (r.getX() + 6, pos)), 3);
    g.setColour (colour (theme.text)); g.fillRoundedRectangle (pos - 2, r.getY() - 5, 4, 16, 2);
}
void Look::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox&)
{
    g.setColour (colour (theme.track)); g.fillRoundedRectangle (0, 0, (float) w, (float) h, 3);
    juce::Path p; p.addTriangle ((float) w - 16, (float) h * 0.42f, (float) w - 8, (float) h * 0.42f, (float) w - 12, (float) h * 0.62f);
    g.setColour (colour (theme.idle)); g.fillPath (p);
}

static int widthOf (const juce::Component& c)
{
    if (auto* b = dynamic_cast<const juce::TextButton*> (&c)) return juce::GlyphArrangement::getStringWidthInt (mono (13, true), "[" + b->getButtonText() + "]") + 10;
    return juce::jmax (40, c.getWidth());
}
int flow (std::span<juce::Component* const> items, juce::Rectangle<int> area, int rowH, int gap)
{
    int x = area.getX(), y = area.getY();
    for (auto* c : items)
    {
        const int w = juce::jmin (widthOf (*c), area.getWidth());
        if (x > area.getX() && x + w > area.getRight()) { x = area.getX(); y += rowH + gap; }
        c->setBounds (x, y, w, rowH); x += w + gap;
    }
    return items.empty() ? 0 : y + rowH - area.getY();
}

// ---------------------------------------------------------------------------------------------------------------
ActionStrip::ActionStrip (const std::vector<Action>& a) : actions (a)
{
    for (const auto& act : actions)
    {
        auto* b = buttons.add (new juce::TextButton (String::fromUTF8 (act.label.c_str())));
        b->setTooltip (String::fromUTF8 (act.tooltip.c_str()) + (act.shortcut.empty() ? String() : "  (" + String (act.shortcut) + ")"));
        b->onClick = [this, id = act.id] { if (onAction) onAction (id); refresh(); };
        addAndMakeVisible (b);
    }
}
void ActionStrip::refresh() { for (int i = 0; i < buttons.size(); ++i) if (actions[(size_t) i].toggles) buttons[i]->setToggleState (isOn && isOn (actions[(size_t) i].id), juce::dontSendNotification); }
void ActionStrip::showMenu (juce::Component& target)
{
    juce::PopupMenu m;
    for (size_t i = 0; i < actions.size(); ++i)
    {
        juce::PopupMenu::Item it (String::fromUTF8 (actions[i].label.c_str()));
        it.itemID = (int) i + 1; it.isTicked = actions[i].toggles && isOn && isOn (actions[i].id); it.shortcutKeyDescription = String (actions[i].shortcut);
        m.addItem (it);
    }
    m.setLookAndFeel (&getLookAndFeel());
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target), [safe = juce::Component::SafePointer (this)] (int r)
    {
        if (r > 0 && safe != nullptr && safe->onAction) { safe->onAction (safe->actions[(size_t) r - 1].id); if (safe != nullptr) safe->refresh(); }
    });
}
void ActionStrip::resized() { std::vector<juce::Component*> v (buttons.begin(), buttons.end()); flow (v, getLocalBounds()); }
int ActionStrip::heightFor (int width) const
{
    int x = 0, y = 0;
    for (auto* b : buttons) { const int w = widthOf (*b); if (x > 0 && x + w > width) { x = 0; y += 30; } x += w + 6; }
    return y + 24;
}

// ---------------------------------------------------------------------------------------------------------------
/** While MIDI learn is on, a click on a control picks it instead of using it. */
struct PerformRow::LearnClick : juce::Component
{
    LearnClick (PerformRow& r, juce::Component& t, String i, MidiLearn::Mode m) : row (r), target (t), id (std::move (i)), mode (m) { setMouseCursor (juce::MouseCursor::PointingHandCursor); row.addChildComponent (this); }
    void paint (juce::Graphics& g) override
    {
        const bool armed = row.learn != nullptr && row.learn->learning() == id;
        const auto c = findColour (juce::Slider::trackColourId);
        g.setColour (c.withAlpha (armed ? 0.35f : 0.12f)); g.fillRoundedRectangle (getLocalBounds().toFloat(), 3);
        g.setColour (c); g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 3, armed ? 2.f : 1.f);
    }
    void mouseDown (const juce::MouseEvent&) override { row.learn->learn (id, mode); row.repaint(); }
    PerformRow& row; juce::Component& target; String id; MidiLearn::Mode mode;
};

PerformRow::PerformRow (juce::AudioProcessorValueTreeState& s, host::LearnBridge* l) : state (s), learn (l)
{
    const auto param = [this] (const char* id) { return state.getParameter (id); };
    for (int i = 0; i < 8; ++i)
    {
        auto* b = snaps.add (new juce::TextButton (String (i + 1)));
        b->setTooltip ("Snapshot " + String (i + 1) + ". Turn on Store and click to save here; click again later to bring it back.");
        b->onClick = [this, i, param]
        {
            if (store.getToggleState()) { if (onStore) onStore (i); store.setToggleState (false, juce::dontSendNotification); return; }
            auto* p = param ("snapshot"); const bool isCurrent = (int) std::lround (p->convertFrom0to1 (p->getValue())) == i + 1;
            p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (isCurrent ? 0.f : (float) (i + 1))); p->endChangeGesture();
        };
        addAndMakeVisible (b);
    }
    store.setClickingTogglesState (true); store.setTooltip ("Then click a number to save how things sound now."); addAndMakeVisible (store);
    hold.setTooltip ("Hold for a temporary change. Let go and it returns on the next bar.");
    hold.onStateChange = [this, param] { auto* p = param ("hold"); const float v = hold.isDown() ? 1.f : 0.f; if ((p->getValue() > 0.5f) != hold.isDown()) { p->beginChangeGesture(); p->setValueNotifyingHost (v); p->endChangeGesture(); } };
    addAndMakeVisible (hold);
    keep.setClickingTogglesState (true); keep.setTooltip ("Turn on while holding to keep the change after you let go."); addAndMakeVisible (keep);
    learnB.setClickingTogglesState (true); learnB.setTooltip ("Click a highlighted control, then move a knob, fader or pad on your controller."); addAndMakeVisible (learnB);
    learnB.onClick = [this] { const bool on = learnB.getToggleState(); for (auto* c : clicks) { c->setVisible (on); c->toFront (false); } if (! on && learn != nullptr) learn->cancel(); };
    learnB.setEnabled (learn != nullptr);
    morph.setSliderStyle (juce::Slider::LinearHorizontal); morph.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    morph.setTooltip ("Moves from pattern A to B. The quietest hits go first, and the kick stays until a bar line."); addAndMakeVisible (morph);
    const std::pair<juce::ComboBox*, const char*> boxes[] { { &length, "phraseLength" }, { &landing, "landing" }, { &when, "changeAt" } };
    for (auto [box, id] : boxes) { if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (param (id))) box->addItemList (c->choices, 1); addAndMakeVisible (box); }
    length.setTooltip ("Every lane, cycle and flip comes back together after this many bars.");
    landing.setTooltip ("What a loop that doesn't fit the phrase does at the end of it.");
    when.setTooltip ("When a new pattern or snapshot takes over.");
    using A = juce::AudioProcessorValueTreeState;
    morphA = std::make_unique<A::SliderAttachment> (state, "morph", morph);
    lengthA = std::make_unique<A::ComboBoxAttachment> (state, "phraseLength", length);
    landingA = std::make_unique<A::ComboBoxAttachment> (state, "landing", landing);
    whenA = std::make_unique<A::ComboBoxAttachment> (state, "changeAt", when);
    keepA = std::make_unique<A::ButtonAttachment> (state, "latch", keep);
    if (learn != nullptr) { addLearn (morph, "morph", MidiLearn::Mode::Knob); addLearn (hold, "hold", MidiLearn::Mode::Momentary); addLearn (keep, "latch", MidiLearn::Mode::Toggle); }
    startTimerHz (15);
}
PerformRow::~PerformRow() { stopTimer(); }
void PerformRow::addLearn (juce::Component& c, const String& id, MidiLearn::Mode m) { clicks.add (new LearnClick (*this, c, id, m)); }
void PerformRow::timerCallback()
{
    auto* p = state.getParameter ("snapshot"); const int now = (int) std::lround (p->convertFrom0to1 (p->getValue()));
    for (int i = 0; i < 8; ++i)
    {
        snaps[i]->setToggleState (now == i + 1, juce::dontSendNotification);
        const bool filled = isFilled && isFilled (i);
        if (auto* look = dynamic_cast<Look*> (&getLookAndFeel())) snaps[i]->setColour (juce::TextButton::textColourOffId, colour (filled || store.getToggleState() ? look->theme.text : look->theme.hint));
    }
    if (learnB.getToggleState()) for (auto* c : clicks) c->repaint();
}
void PerformRow::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (24);
    captions[0] = top.removeFromLeft (92);
    std::vector<juce::Component*> v (snaps.begin(), snaps.end()); v.push_back (&store); v.push_back (&hold); v.push_back (&keep); v.push_back (&learnB);
    flow (v, top.withHeight (24));
    r.removeFromTop (10);
    auto mid = r.removeFromTop (28); captions[1] = mid.removeFromLeft (92); morph.setBounds (mid);
    r.removeFromTop (10);
    auto low = r.removeFromTop (44);
    const int w = low.getWidth() / 3;
    captions[2] = low.removeFromTop (18);
    for (auto* b : { &length, &landing, &when }) b->setBounds (low.removeFromLeft (w).withTrimmedRight (10));
    for (auto* c : clicks) c->setBounds (c->target.getBounds());
}
void PerformRow::paint (juce::Graphics& g)
{
    auto* look = dynamic_cast<Look*> (&getLookAndFeel());
    g.setColour (colour (look != nullptr ? look->theme.hint : Theme {}.hint)); g.setFont (mono (12));
    g.drawText ("SNAPSHOTS", captions[0], juce::Justification::centredLeft);
    g.drawText ("MORPH A-B", captions[1], juce::Justification::centredLeft);
    auto c = captions[2]; const int w = c.getWidth() / 3;
    for (auto* t : { "PHRASE LENGTH", "UNEVEN LOOPS", "CHANGES HAPPEN" }) g.drawText (t, c.removeFromLeft (w), juce::Justification::centredLeft);
}

// ---------------------------------------------------------------------------------------------------------------
void FloorView::setBar (int b, int bars, const FloorReading& r)
{
    if ((int) scores.size() != bars) scores.assign ((size_t) juce::jmax (1, bars), -1);
    bar = juce::jlimit (0, (int) scores.size() - 1, b); now = r;
    scores[(size_t) bar] = r.beatless ? -2 : r.score;
    advice = String (adviceFor (r));
    repaint();
}
void FloorView::paint (juce::Graphics& g)
{
    auto* look = dynamic_cast<Look*> (&getLookAndFeel()); const Theme t = look != nullptr ? look->theme : Theme {};
    auto r = getLocalBounds();
    g.setFont (mono (12)); g.setColour (colour (t.hint));
    auto head = r.removeFromTop (18);
    g.drawText ("FLOOR METER", head.removeFromLeft (100), juce::Justification::centredLeft);
    g.setColour (colour (t.secondary));
    g.drawText ("beat " + String (juce::roundToInt (now.pulse * 100)) + "%   syncopation " + String (now.syncopation, 0) + "   hats " + String (now.hatsPerBeat, 1) + " a beat", head, juce::Justification::centredLeft);
    auto foot = r.removeFromBottom (18); r.reduce (0, 4);
    const float w = scores.empty() ? 0 : (float) r.getWidth() / (float) scores.size();
    for (size_t i = 0; i < scores.size(); ++i)
    {
        const auto cell = juce::Rectangle<float> ((float) r.getX() + (float) i * w, (float) r.getY(), w - 3, (float) r.getHeight());
        g.setColour (colour (t.track).brighter (0.06f)); g.fillRect (cell);
        if (scores[i] >= 0) { g.setColour (scores[i] >= 50 ? colour (t.accent) : colour (0xF09A86)); g.fillRect (cell.withTop (cell.getBottom() - cell.getHeight() * (float) juce::jmax (6, scores[i]) / 100.f)); }
        if ((int) i == bar) { g.setColour (colour (t.text)); g.drawRect (cell, 1.f); }
    }
    g.setColour (colour (t.faint).brighter (0.5f)); g.drawHorizontalLine (r.getCentreY(), (float) r.getX(), (float) r.getRight()); // under this line = off the floor
    g.setColour (now.offFloor ? colour (0xF09A86) : colour (t.secondary));
    g.drawText (advice.isEmpty() ? String ("In range for club grooves.") : advice, foot, juce::Justification::centredLeft);
}

void StartHereList::set (std::span<const PresetFacts> all, const std::vector<int>& indices)
{
    buttons.clear();
    for (int i : indices)
        for (const auto& p : all)
            if (p.index == i)
            {
                auto* b = buttons.add (new juce::TextButton (String::fromUTF8 (p.name.c_str())));
                b->setTooltip (String::fromUTF8 (p.family.c_str()) + ", " + String (juce::roundToInt (p.bpm)) + " BPM");
                b->onClick = [this, i] { if (onPick) onPick (i); };
                addAndMakeVisible (b);
            }
    resized();
}
void StartHereList::resized() { std::vector<juce::Component*> v (buttons.begin(), buttons.end()); flow (v, getLocalBounds()); }
} // namespace selecta::ui
