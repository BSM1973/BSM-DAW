#pragma once
#include "LibertyMusesKitBridge.h"
#include "PolyphonicStepGridMidiBridge.h"
namespace liberty::muses {
// This is a read-only projection of the SAME mapped MIDI notes used for
// ARRANGER insertion. The native Step Sequencer bridge rejects any lossy
// projection, including humanized timing not representable at this resolution.
struct GridNote {
    std::int64_t startTick=0,lengthTicks=0;
    int pitch=0,velocity=0,channel=10,probability=100;
    bool muted=false;
};
inline bool projectMusesStepGrid(const PreparedGroove& plan,std::int64_t stepTicks,
                                 LibertyPolyphonicGrid& out) {
    constexpr std::int64_t cycle=16*960;
    if(!plan||stepTicks<1||cycle%stepTicks!=0||cycle/stepTicks>LibertyPolyphonicGrid::maxSteps)return false;
    std::vector<GridNote> notes;notes.reserve(plan.notes.size());
    for(const auto& n:plan.notes)notes.push_back({n.start960,n.length960,n.pitch,n.velocity,10,100,false});
    LibertyPolyphonicGrid candidate;
    if(!LibertyPolyGridMidi::importPianoRoll(notes,candidate,int(cycle/stepTicks),stepTicks)||
       !LibertyPolyGridMidi::matchesPianoRoll(candidate,notes))return false;
    out=std::move(candidate);return true;
}
}
