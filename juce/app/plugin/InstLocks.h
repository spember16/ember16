// [instlocks] INSTRUMENT step locks (TrackData sp16xEngineLocks: lines "<pattern>:<step>:<param id>=<value>") follow their
// steps: cleared, copied, pasted and undone with them, as every other step lock. The Sequencer calls these where it does the
// same with the motion lanes. Plain text on the project tree, UI thread.
#pragma once
#include <JuceHeader.h>
#include <functional>

namespace instlocks
{
inline const juce::Identifier& prop() { static const juce::Identifier id ("sp16xEngineLocks"); return id; }
inline juce::ValueTree track (const juce::ValueTree& root, int s, int t)
{ return root.getChildWithName ("SceneData" + juce::String (s)).getChildWithName ("TrackData" + juce::String (t)); }
inline juce::StringArray lines (const juce::ValueTree& td)
{ juce::StringArray l; if (td.hasProperty (prop())) { l.addLines (td.getProperty (prop()).toString()); l.removeEmptyStrings(); } return l; }
inline void write (juce::ValueTree td, const juce::StringArray& l)
{ if (l.isEmpty()) td.removeProperty (prop(), nullptr); else td.setProperty (prop(), l.joinIntoString ("\n"), nullptr); }
inline int patOf (const juce::String& x) { return x.getIntValue(); }
inline int stepOf (const juce::String& x) { return x.fromFirstOccurrenceOf (":", false, false).getIntValue(); }
inline juce::String restOf (const juce::String& x) { return x.fromFirstOccurrenceOf (":", false, false).fromFirstOccurrenceOf (":", false, false); }   // "<id>=<value>"

// the locks of steps [a, a + n) of pattern k go; true = something went
inline bool clear (juce::ValueTree td, int k, int a, int n)
{
    if (! td.hasProperty (prop())) return false;
    auto l = lines (td); const int was = l.size();
    for (int j = l.size(); --j >= 0;) if (patOf (l[j]) == k && stepOf (l[j]) >= a && stepOf (l[j]) < a + n) l.remove (j);
    if (l.size() == was) return false;
    write (td, l); return true;
}
// the locks of steps [a, a + n), as "<step - a>:<id>=<value>"
inline juce::StringArray take (const juce::ValueTree& td, int k, int a, int n)
{
    juce::StringArray o;
    for (auto& x : lines (td)) if (patOf (x) == k && stepOf (x) >= a && stepOf (x) < a + n) o.add (juce::String (stepOf (x) - a) + ":" + restOf (x));
    return o;
}
// what take() gave onto the steps from a (the range is replaced)
inline bool put (juce::ValueTree td, const juce::StringArray& what, int k, int a, int n)
{
    if (! td.isValid()) return false;
    const bool gone = clear (td, k, a, n);
    if (what.isEmpty()) return gone;
    auto l = lines (td);
    for (auto& x : what) if (x.getIntValue() < n) l.add (juce::String (k) + ":" + juce::String (a + x.getIntValue()) + ":" + x.fromFirstOccurrenceOf (":", false, false));
    write (td, l); return true;
}
inline juce::String engine (const juce::ValueTree& td) { return td.getProperty ("sp16xEngine").toString(); }
}
