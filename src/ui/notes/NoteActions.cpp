#include "NoteActions.h"
#include "ui/support/NoteDrag.h"
#include "notation/NoteTools.h"
#include "ui/support/Snap.h"

namespace daw::ui
{
namespace tools = notation::tools;

bool NoteActions::canPerform (Action a) const
{
    switch (a)
    {
        case Action::paste:         return ! clipboard.empty() && pattern() != nullptr;
        case Action::selectAll:
        case Action::split:
        case Action::joinNotes:
        case Action::chopNotes:
        case Action::legato:
        case Action::gridLengths:
        case Action::flipNotes:
        case Action::reverseNotes:
        case Action::halfTime:
        case Action::doubleTime:
        case Action::invertSelection:
        case Action::quantize:      return ! notes().empty();

        case Action::slideNotes:
        {
            const auto* t = workspace.scene.track (state.shown.track());
            return t != nullptr && ! t->isDrums && ! selected().empty();
        }

        case Action::cut:
        case Action::copy:
        case Action::duplicate:
        case Action::remove:
        case Action::selectNone:
        case Action::muteSelection:
        case Action::nudgeLeft:
        case Action::nudgeRight:
        case Action::nudgeUp:
        case Action::nudgeDown:
        case Action::octaveUp:
        case Action::octaveDown:
        case Action::shorter:
        case Action::nudgeFineLeft:
        case Action::nudgeFineRight:
        case Action::louder:
        case Action::softer:
        case Action::selectPitch:
        case Action::longer:        return ! selected().empty();

        default:                    return false;
    }
}

void NoteActions::change (const juce::String& label, const std::function<void (NoteList&)>& edit)
{
    const auto* p = pattern();
    if (p == nullptr) return;
    auto parts = edits::take (notes(), selected());
    const bool hadSelection = ! parts.chosen.empty();
    if (! hadSelection) std::swap (parts.chosen, parts.others);
    const auto before = parts.chosen;
    edit (parts.chosen);
    auto keys = state.shown.keysOf (parts.chosen);

    // What quantizing did is worth seeing, and takes a little longer than a step to the side.
    const auto expected = state.motion.expect (actBetween (before, parts.chosen, label == "Quantize" ? motion::time::appear : motion::time::snap));
    if (setNotes (workspace, p->number, label, { { state.shown.track(), edits::join (std::move (parts)) } }) && hadSelection) workspace.selection.setNotes (std::move (keys));
}

void NoteActions::add (const juce::String& label, NoteList added, const std::optional<Growth>& growth)
{
    const auto* p = pattern();
    if (p == nullptr) return;
    NoteDrag change (workspace, p->number, label);
    if (growth) change.grow (*growth);
    std::erase_if (added, [&] (auto& n) { return n.start >= change.patternLength(); });
    if (added.empty()) return workspace.report ({ "there is no room for the notes before the end of the pattern" });

    auto keys = state.shown.keysOf (added);
    const int track = state.shown.track();
    if (const auto done = change.update ({ { track, edits::join ({ std::move (added), change.notesBefore (track) }) } }); ! done) return workspace.report (done.error());
    change.commit();
    workspace.selection.setNotes (std::move (keys));
}

void NoteActions::paste()
{
    // In the bar of the playhead if it is in the pattern or close behind it, which makes the clip longer,
    // and otherwise where the notes came from.
    auto at = workspace.positionInPattern (pattern()->number);
    std::optional<Growth> growth;

    if (const auto* clip = workspace.scene.clip (state.shown.clip()); ! at && clip != nullptr)
        if (const auto behind = workspace.transport.position() - clip->start + clip->offset; behind >= state.shown.end() && behind < 2 * state.shown.end())
        {
            auto longer = state.shown.growthTo (behind);
            if (! longer) return workspace.report (longer.error());
            growth = std::move (*longer);
            at = behind;
        }

    auto pasted = clipboard;
    for (auto& n : pasted) n.start += snap::down (at.value_or (0), state.shown.bar());
    add ("Paste notes", std::move (pasted), growth);
}

void NoteActions::selectPitches (const std::set<int>& pitches)
{
    NoteList found;
    for (auto& n : notes()) if (pitches.count (n.pitch) > 0) found.push_back (n);
    workspace.selection.setNotes (state.shown.keysOf (found));
}

void NoteActions::changeVelocity (int by)
{
    change ("Note velocity", [&] (NoteList& list)
    {
        for (auto& n : list) n.velocity = std::clamp (n.velocity + by, 1, 127);
        if (! list.empty()) state.nextVelocity = list.front().velocity;
    });
}

/** The next note counts also if it isn't selected. */
void NoteActions::legato (Ticks gap)
{
    auto all = notes();
    tools::legato (all, gap, pattern()->length);
    change ("Legato", [&] (NoteList& list)
    {
        for (auto& n : list)
            if (const auto same = std::ranges::find_if (all, [&] (auto& other) { return other.start == n.start && other.pitch == n.pitch; }); same != all.end()) n.length = same->length;
    });
}

void NoteActions::cutAtPlayhead()
{
    const auto at = workspace.positionInPattern (pattern()->number);
    auto cut = edits::take (notes(), selected()).chosen;
    if (cut.empty()) cut = notes();
    if (! at || ! tools::cutAt (cut, *at)) return workspace.report ({ "there is no note under the playhead to cut" });
    change ("Slice notes", [&] (NoteList& list) { tools::cutAt (list, *at); });
}

/** A whole pattern that gets slower gets longer too. */
void NoteActions::stretch (double by)
{
    const auto* p = pattern();
    const juce::String label = by < 1.0 ? "Twice as fast" : "Half as fast";
    auto changed = selected().empty() ? notes() : edits::take (notes(), selected()).chosen;
    if (tools::stretch (changed, by, p->length)) return change (label, [&] (NoteList& list) { tools::stretch (list, by, p->length); });
    if (! selected().empty()) return workspace.report ({ "there is no room for the notes before the end of the pattern" });

    const auto longer = state.shown.growthTo (2 * p->length - 1);
    if (! longer) return workspace.report (longer.error());
    NoteDrag drag (workspace, p->number, label);
    drag.grow (*longer);
    tools::stretch (changed, by, std::numeric_limits<Ticks>::max());
    std::erase_if (changed, [&] (auto& n) { return n.start >= drag.patternLength(); });
    if (const auto done = drag.update ({ { state.shown.track(), std::move (changed) } }); ! done) return workspace.report (done.error());
    drag.commit();
}

void NoteActions::perform (Action a)
{
    const auto* p = pattern();
    if (p == nullptr) return;
    const auto step = juce::jmax<Ticks> (state.step (state.shown.bar()), notation::ticksPerBeat / 16), length = p->length;
    const auto chosen = [&] { return edits::take (notes(), selected()).chosen; };

    const auto hearHighest = [&]
    {
        const auto now = chosen();
        const auto highest = std::max_element (now.begin(), now.end(), [] (auto& a, auto& b) { return a.pitch < b.pitch; });
        if (highest != now.end() && state.playsNotes && ! workspace.transport.isPlaying()) workspace.transport.audition (state.shown.track(), highest->pitch, highest->velocity);
    };

    // Folded to the key, up and down go to the next pitch of the scale.
    const auto shiftRows = [&] (int rows) { change ("Move notes", [&] (NoteList& list) { state.rows.raise (list, rows); }); hearHighest(); };
    const auto shiftOctave = [&] (int by) { change (by > 0 ? "Octave up" : "Octave down", [&] (NoteList& list) { edits::move (list, 0, 12 * by, length, step); }); hearHighest(); };
    const auto nudge = [&] (Ticks by) { change ("Move notes", [=] (NoteList& list) { edits::move (list, by, 0, length, step); }); };

    switch (a)
    {
        case Action::cut:
        case Action::copy:
        {
            clipboard = chosen();
            const auto bar = snap::down (clipboard.front().start, state.shown.bar());
            for (auto& n : clipboard) n.start -= bar;
            if (a == Action::cut) perform (Action::remove);
            break;
        }

        case Action::duplicate:
        {
            auto copies = chosen();
            Ticks first = copies.front().start, last = 0;
            for (auto& n : copies) last = std::max (last, n.start + n.length);
            const auto unit = last - first <= notation::ticksPerBeat ? notation::ticksPerBeat : state.shown.bar();
            for (auto& n : copies) n.start += snap::up (last - first, unit);
            add ("Duplicate notes", std::move (copies));
            break;
        }

        case Action::remove:
        {
            auto kept = edits::take (notes(), selected()).others;
            if (setNotes (workspace, p->number, "Delete notes", { { state.shown.track(), std::move (kept) } }))
                workspace.selection.setNotes ({});

            break;
        }

        case Action::muteSelection:
        {
            const auto now = chosen();
            const bool mute = std::any_of (now.begin(), now.end(), [] (auto& n) { return ! n.mute; });
            change (mute ? "Mute notes" : "Unmute notes", [=] (NoteList& list) { for (auto& n : list) n.mute = mute; });
            break;
        }

        case Action::slideNotes:
        {
            const auto now = chosen();
            const bool shouldSlide = std::any_of (now.begin(), now.end(), [] (auto& n) { return ! n.slide; });
            auto all = notes();
            const int left = edits::setSlide (all, selected(), shouldSlide);
            if (left == (int) now.size()) return workspace.report ({ "a slide bends the note before it, and there is none close enough" });
            const auto keys = selected();
            if (setNotes (workspace, p->number, shouldSlide ? "Slide notes" : "Notes instead of slides", { { state.shown.track(), std::move (all) } })) workspace.selection.setNotes (keys);
            break;
        }

        case Action::paste:         paste(); break;
        case Action::selectAll:     workspace.selection.setNotes (state.shown.keysOf (notes())); break;
        case Action::selectNone:    workspace.selection.setNotes ({}); break;
        case Action::nudgeLeft:     nudge (-step); break;
        case Action::nudgeRight:    nudge (step); break;
        case Action::nudgeFineLeft:     nudge (-notation::ticksPerBeat / 32); break;
        case Action::nudgeFineRight:    nudge (notation::ticksPerBeat / 32); break;
        case Action::louder:        changeVelocity (5); break;
        case Action::softer:        changeVelocity (-5); break;
        case Action::split:         cutAtPlayhead(); break;

        case Action::joinNotes:
            // Those that were picked are joined whatever is between them, and otherwise only those that touch.
            change ("Join notes", [&] (NoteList& list)
            {
                if (! tools::join (list, selected().empty() ? notation::ticksPerBeat / 64 : length)) workspace.report ({ "there are no notes of the same pitch to join" });
            });
            break;

        case Action::chopNotes:     change ("Chop", [=] (NoteList& list) { tools::chop (list, step); }); break;
        case Action::legato:        legato (0); break;
        case Action::gridLengths:   change ("Note length", [=] (NoteList& list) { for (auto& n : list) n.length = step; }); break;
        case Action::reverseNotes:  change ("Reverse notes", [] (NoteList& list) { tools::reverse (list); }); break;
        case Action::flipNotes:     change ("Flip notes", [this] (NoteList& list) { tools::flip (list, [this] (int pitch) { return state.key && state.key->contains (pitch); }); }); break;
        case Action::halfTime:      stretch (0.5); break;
        case Action::doubleTime:    stretch (2.0); break;
        case Action::invertSelection:   workspace.selection.setNotes (state.shown.keysOf (edits::take (notes(), selected()).others)); break;

        case Action::selectPitch:
        {
            std::set<int> pitches;
            for (auto& n : chosen()) pitches.insert (n.pitch);
            selectPitches (pitches);
            break;
        }

        case Action::nudgeUp:       shiftRows (1); break;
        case Action::nudgeDown:     shiftRows (-1); break;
        case Action::octaveUp:      shiftOctave (1); break;
        case Action::octaveDown:    shiftOctave (-1); break;
        case Action::shorter:       change ("Note length", [=] (NoteList& list) { edits::resize (list, -step, true, step, length); }); break;
        case Action::longer:        change ("Note length", [=] (NoteList& list) { edits::resize (list, step, true, step, length); }); break;
        case Action::quantize:      change ("Quantize", [=] (NoteList& list) { edits::quantize (list, step, length); }); break;
        default: break;
    }
}
}
