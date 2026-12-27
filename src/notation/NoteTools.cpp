#include "NoteTools.h"
#include "notation/Groove.h"
#include <algorithm>
#include <cmath>
#include <random>

namespace daw::notation::tools
{
namespace
{
/** Calls a function with the first note of each chord and the one after its last. The list has to be sorted. */
template <class Function>
void forEachChord (NoteList& notes, Function&& use)
{
    for (auto first = notes.begin(); first != notes.end();)
    {
        const auto end = std::find_if (first, notes.end(), [&] (auto& n) { return n.start != first->start; });
        use (first, end);
        first = end;
    }
}

int scaledVelocity (int velocity, double by)        { return std::clamp ((int) std::lround (velocity * by), 1, 127); }
}

void quantize (NoteList& notes, const Quantize& q, Ticks patternLength)
{
    const auto grid = swing (q.swing, std::max<Ticks> (1, q.grid));

    const auto nearest = [&] (Ticks at)
    {
        // The nearest line may be the one before or after, as swing moves every second.
        const auto around = at / grid.length;
        Ticks best = std::llround (grid.played (around * grid.length));
        for (auto i : { around - 1, around + 1 })
            if (const auto line = i < 0 ? best : (Ticks) std::llround (grid.played (i * grid.length)); std::abs (line - at) < std::abs (best - at)) best = line;
        return best;
    };

    const auto moved = [&] (Ticks at) { return at + (Ticks) std::llround ((double) (nearest (at) - at) * q.strength); };

    for (auto& n : notes)
    {
        const auto end = n.start + n.length;
        auto start = moved (n.start);

        // A note just before the end belongs to the start of the next round, but moves back to the last line of this one.
        if (start >= patternLength) start = std::llround (grid.played ((patternLength - 1) / grid.length * grid.length));
        n.start = std::clamp<Ticks> (start, 0, patternLength - 1);
        if (q.movesEnds) n.length = std::max ({ moved (end) - n.start, (Ticks) std::llround ((double) grid.length * q.strength), Ticks (1) });
    }

    std::sort (notes.begin(), notes.end());
}

bool strum (NoteList& notes, Ticks time, Stroke stroke, double tilt)
{
    std::sort (notes.begin(), notes.end());
    bool isDown = stroke == Stroke::down, hasChords = false;

    forEachChord (notes, [&] (auto first, auto end)
    {
        const auto count = end - first;
        if (count < 2) return;
        hasChords = true;

        for (auto n = first; n != end; ++n)
        {
            const auto index = isDown ? end - n - 1 : n - first;
            const double place = (double) index / (double) (count - 1);
            const auto by = std::min ((Ticks) std::llround (place * (double) time), n->length - 1);
            n->start += by;
            n->length -= by;
            n->velocity = scaledVelocity (n->velocity, tilt > 0 ? 1.0 - tilt * (1.0 - place) : 1.0 + tilt * place);
        }

        if (stroke == Stroke::alternate) isDown = ! isDown;
    });

    std::sort (notes.begin(), notes.end());
    return hasChords;
}

void flam (NoteList& notes, Ticks apart, int count, double loudness)
{
    NoteList added;

    for (auto& n : notes)
        for (int i = 1; i <= count; ++i)
            if (auto grace = n; n.start >= i * apart)
            {
                grace.start -= i * apart;
                grace.length = apart;
                grace.velocity = scaledVelocity (n.velocity, loudness);
                added.push_back (grace);
            }

    notes.insert (notes.end(), added.begin(), added.end());
    std::sort (notes.begin(), notes.end());
}

void chop (NoteList& notes, Ticks length)
{
    NoteList pieces;
    length = std::max<Ticks> (1, length);

    for (auto& n : notes)
        for (Ticks at = 0; at < n.length; at += length)
        {
            auto piece = n;
            piece.start += at;
            piece.length = std::min (length, n.length - at);
            pieces.push_back (piece);
        }

    notes = std::move (pieces);
    std::sort (notes.begin(), notes.end());
}

bool cutAt (NoteList& notes, Ticks at)
{
    NoteList later;

    for (auto& n : notes)
        if (n.start < at && at < n.start + n.length)
        {
            auto second = n;
            second.start = at;
            second.length = n.start + n.length - at;
            n.length = at - n.start;
            later.push_back (second);
        }

    notes.insert (notes.end(), later.begin(), later.end());
    std::sort (notes.begin(), notes.end());
    return ! later.empty();
}

bool join (NoteList& notes, Ticks farthest)
{
    std::sort (notes.begin(), notes.end());
    NoteList joined;
    bool isAny = false;

    for (auto& n : notes)
    {
        const auto before = std::find_if (joined.rbegin(), joined.rend(), [&] (auto& other) { return other.pitch == n.pitch && ! other.slide; });

        if (n.slide || before == joined.rend() || before->mute != n.mute || n.start - before->start - before->length > farthest) { joined.push_back (n); continue; }
        before->length = std::max (before->length, n.start + n.length - before->start);
        isAny = true;
    }

    notes = std::move (joined);
    return isAny;
}

void flip (NoteList& notes, const std::function<bool (int)>& isInScale)
{
    if (notes.empty()) return;
    const bool isScale = isInScale && std::all_of (notes.begin(), notes.end(), [&] (auto& n) { return isInScale (n.pitch); });
    std::vector<int> pitches;
    for (int p = 0; p < 128; ++p) if (! isScale || isInScale (p)) pitches.push_back (p);

    const auto indexOf = [&] (int pitch) { return std::lower_bound (pitches.begin(), pitches.end(), pitch) - pitches.begin(); };
    const auto [low, high] = std::minmax_element (notes.begin(), notes.end(), [] (auto& a, auto& b) { return a.pitch < b.pitch; });
    const auto sum = indexOf (low->pitch) + indexOf (high->pitch);
    for (auto& n : notes) n.pitch = pitches[(std::size_t) (sum - indexOf (n.pitch))];
    std::sort (notes.begin(), notes.end());
}

void reverse (NoteList& notes)
{
    if (notes.empty()) return;
    Ticks first = notes.front().start, last = 0;
    for (auto& n : notes) { first = std::min (first, n.start); last = std::max (last, n.start + n.length); }
    for (auto& n : notes) n.start = first + last - n.start - n.length;
    std::sort (notes.begin(), notes.end());
}

bool stretch (NoteList& notes, double by, Ticks patternLength)
{
    if (notes.empty()) return true;
    const auto first = std::min_element (notes.begin(), notes.end(), [] (auto& a, auto& b) { return a.start < b.start; })->start;
    auto changed = notes;

    for (auto& n : changed)
    {
        n.start = first + std::llround ((double) (n.start - first) * by);
        n.length = std::max<Ticks> (1, std::llround ((double) n.length * by));
        if (n.start >= patternLength) return false;
    }

    notes = std::move (changed);
    std::sort (notes.begin(), notes.end());
    return true;
}

bool arpeggiate (NoteList& notes, Ticks step, Stroke stroke)
{
    std::sort (notes.begin(), notes.end());
    step = std::max<Ticks> (1, step);
    NoteList result;
    bool hasChords = false;

    forEachChord (notes, [&] (auto first, auto end)
    {
        if (end - first < 2) { result.insert (result.end(), first, end); return; }
        hasChords = true;
        std::vector<Note> order (first, end);
        std::sort (order.begin(), order.end(), [] (auto& a, auto& b) { return a.pitch < b.pitch; });
        if (stroke == Stroke::down) std::reverse (order.begin(), order.end());
        if (stroke == Stroke::alternate) for (auto i = (std::ptrdiff_t) order.size() - 2; i > 0; --i) order.push_back (order[(std::size_t) i]);

        Ticks last = 0;
        for (auto n = first; n != end; ++n) last = std::max (last, n->start + n->length);

        for (Ticks at = first->start, i = 0; at < last; at += step, ++i)
        {
            auto n = order[(std::size_t) i % order.size()];
            n.start = at;
            n.length = std::min (step, last - at);
            result.push_back (n);
        }
    });

    notes = std::move (result);
    std::sort (notes.begin(), notes.end());
    return hasChords;
}

void fitScale (NoteList& notes, const std::function<bool (int)>& isInScale)
{
    for (auto& n : notes)
        for (int by = 0; by < 12; ++by)
        {
            if (n.pitch - by >= 0 && isInScale (n.pitch - by))   { n.pitch -= by; break; }
            if (n.pitch + by < 128 && isInScale (n.pitch + by))  { n.pitch += by; break; }
        }

    std::sort (notes.begin(), notes.end());
}

void legato (NoteList& notes, Ticks gap, Ticks patternLength)
{
    std::sort (notes.begin(), notes.end());

    forEachChord (notes, [&] (auto first, auto end)
    {
        const auto next = end != notes.end() ? end->start - gap : patternLength;
        for (auto n = first; n != end; ++n) n->length = std::max<Ticks> (1, std::min (next, patternLength) - n->start);
    });
}

void addChords (NoteList& notes, const std::function<std::vector<int> (int)>& intervals)
{
    NoteList result;

    for (auto& n : notes)
        for (int interval : intervals (n.pitch))
        {
            auto added = n;
            added.pitch += interval;
            const bool isThere = std::any_of (result.begin(), result.end(), [&] (auto& other) { return other.start == added.start && other.pitch == added.pitch; });
            if (added.pitch >= 0 && added.pitch <= 127 && ! isThere) result.push_back (added);
        }

    notes = std::move (result);
    std::sort (notes.begin(), notes.end());
}

void humanize (NoteList& notes, const Humanize& h, Ticks patternLength)
{
    std::sort (notes.begin(), notes.end());
    std::mt19937 random (h.seed);

    // Two added together come close to the middle more often. The library's distributions differ between systems.
    const auto part = [&] { return (double) random() / 4294967296.0; };
    const auto next = [&] { const double first = part(); return first + part() - 1.0; };

    for (auto& n : notes)
    {
        n.start = std::clamp<Ticks> (n.start + std::llround (next() * (double) h.time), 0, patternLength - 1);
        n.velocity = std::clamp (n.velocity + (int) std::lround (next() * h.velocity), 1, 127);
        n.length = std::max<Ticks> (1, std::llround ((double) n.length * (1.0 + next() * h.length)));
    }

    std::sort (notes.begin(), notes.end());
}
}
