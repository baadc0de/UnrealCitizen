// The player's frame cap (USCViewerSettings::FrameCap): a wait of our own at the start of a frame, before the engine takes
// the time. It never writes the engine's own limit (t.MaxFPS) and steps back wherever that one speaks, so a sequence's
// frame lock, a limit typed at the console and a measurement with `t.MaxFPS 0` stay as they are.
#pragma once
#include "CoreMinimal.h"

namespace SCFrameCap
{
struct FState
{
    int32 Setting = 0;            // frames per second, 0 = none
    float EngineLimit = 0;        // t.MaxFPS
    bool bEngineExplicit = false; // t.MaxFPS was set by a person or a script, not by the engine's own settings
    bool bUnattended = false;     // the editor, tests, captures, measurements: never capped
    bool bLoading = false;        // a load works in slices of a frame: fewer frames would make it longer
};
/** The cap that holds in this frame; 0 = none. */
int32 Effective(const FState& State);
/** When the frame after this one may start: evenly spaced from the last due time, without making up for a long frame. */
double NextDue(double Due, double Now, double Period);
/** The next step of the button in the top bar: 30, 60, 120, none. */
int32 Following(int32 Setting);
/** At the start of a frame (FCoreDelegates::OnBeginFrame), on the game thread. */
void Wait(bool bLoading);
}
