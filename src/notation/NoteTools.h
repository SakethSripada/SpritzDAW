#pragma once

#include "notation/Notes.h"
#include <functional>

/** Changes to the notes of one lane, for commands and the note editor alike. They change only what
    they are given; notes stay inside the pattern. */
namespace daw::notation::tools
{
using NoteList = std::vector<Note>;

struct Quantize
{
    Ticks grid = ticksPerBeat / 4;
    double strength = 1;                // 0.5 halves the distance to the grid
    double swing = 0;                   // of the grid's second steps; see notation::swing
    bool movesEnds = false;             // also puts the ends on the grid, and otherwise keeps the lengths
};

void quantize (NoteList&, const Quantize&, Ticks patternLength);

enum class Stroke { up, down, alternate };      // up starts with the lowest note

/** Spreads the notes of each chord over some time. Their ends stay. `tilt` from -1 to 1 makes the
    first notes softer or, below 0, the last. False if no notes start together, as after a strum. */
bool strum (NoteList&, Ticks time, Stroke, double tilt);

/** Puts softer notes before each one: 1 is a flam, 2 a drag. Those that would be before the start
    of the pattern are left out. */
void flam (NoteList&, Ticks apart, int count, double loudness);

/** Cuts notes into pieces of a length. */
void chop (NoteList&, Ticks length);

/** Cuts the notes that sound at a time. False if there are none. */
bool cutAt (NoteList&, Ticks at);

/** Makes one note out of those of a pitch that follow each other with at most this much silence between them. False if
    there are none. Slides stay as they are. */
bool join (NoteList&, Ticks farthest);

/** Turns the highest notes into the lowest. It goes by the steps of a scale if all of them are in it, and otherwise by
    semitones. */
void flip (NoteList&, const std::function<bool (int pitch)>& isInScale);

/** Plays the notes from the last to the first. */
void reverse (NoteList&);

/** Makes everything longer or shorter from the first note on, also the time between notes. False, and nothing changes, if
    that would take notes out of the pattern. */
bool stretch (NoteList&, double by, Ticks patternLength);

/** Plays the notes of each chord one after the other for as long as it lasts. `alternate` goes up and down again. False
    if no notes start together. */
bool arpeggiate (NoteList&, Ticks step, Stroke);

/** Moves the notes that aren't in a scale to the nearest one that is. */
void fitScale (NoteList&, const std::function<bool (int pitch)>& isInScale);

/** Lengthens or shortens notes up to the next one, or the end of the pattern. `gap` is left between
    them; below 0 they overlap. */
void legato (NoteList&, Ticks gap, Ticks patternLength);

/** Adds notes to each one. The function gives their distances in semitones; 0 is the note itself. */
void addChords (NoteList&, const std::function<std::vector<int> (int pitch)>& intervals);

struct Humanize
{
    Ticks time = ticksPerBeat / 48;     // the most a note moves, either way
    int velocity = 8;
    double length = 0;                  // the most a length changes, as a part of it
    unsigned seed = 1;                  // the same number does the same again
};

void humanize (NoteList&, const Humanize&, Ticks patternLength);
}
