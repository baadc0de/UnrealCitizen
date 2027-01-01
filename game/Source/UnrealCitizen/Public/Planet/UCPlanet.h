// WP-W9 section 5.2 (UC_CAP_PLANET): the game's thin owner of one planet handle. Every call goes through
// UCSim::Call (the default floating-point mode) and may run on any thread; the destructor closes, which cancels a
// bake and waits for the calls in flight. No component, actor or route here: those are later pull requests. The
// records' layouts and units are in ucsim.h.
#pragma once
#include "CoreMinimal.h"
#include "Planet/UCPlanetPose.h"
#include "Sim/UCSimSession.h"

/** One planet handle, opened with the corpus flag or a piece folder. Open comes before the object is shared with
 *  other threads: it writes the handle, and nothing does after it. Then every method runs on any thread, Close too,
 *  also beside each other; the destructor, as always, after the last of them. */
class UNREALCITIZEN_API FUCPlanet
{
public:
    /** Open (the config names the bodies, the pieces and the bake's threads); null with OutCode on failure.
     *  Without UC_CAP_PLANET: null with UC_UNSUPPORTED. Safe on any thread. */
    static TUniquePtr<FUCPlanet> Open(const UcPlanetConfig& Config, uint32& OutCode);
    ~FUCPlanet();
    FUCPlanet(const FUCPlanet&) = delete;
    FUCPlanet& operator=(const FUCPlanet&) = delete;
    /** The bake's progress; poll from any thread (no callback ever runs from the library). */
    uint32 Status(UcPlanetStatus& Out);
    /** Stop the bake within the current step; a no-op once everything is baked. */
    uint32 Cancel();
    /** Cancels, joins the bake, waits for the calls in flight and frees the planet. Every call that comes after it,
     *  a second Close included, answers UC_INVALID and does nothing. */
    uint32 Close();
    /** One baked body: its lattice level k and the tile levels it serves. */
    uint32 Body(uint32 Index, UcPlanetBodyInfo& Out);
    /** One tile into the record and UC_PLANET_TILE_POSTS posts (row-major, border corners zero). */
    uint32 Tile(uint32 Body, uint32 Face, uint32 Level, uint32 I, uint32 J, UcPlanetTile& OutTile, TArray<UcPlanetPost>& OutPosts);
    /** The least and greatest height of a node, in millimetres above the reference sphere. */
    uint32 Bound(uint32 Body, uint32 Face, uint32 Level, uint32 I, uint32 J, int32 (&OutMm)[2]);
    /** The ground's height under a unit direction in the body frame, at the body's finest detail. */
    uint32 Height(uint32 Body, const double (&Direction)[3], int32& OutMm, bool bRender = false);
    /** An orbit map of a face and level: OutTexels grows on UC_TOO_SMALL. */
    uint32 Map(uint32 Body, uint32 Face, uint32 Level, TArray<UcPlanetTexel>& OutTexels);

private:
    FUCPlanet(UcPlanet* In) : Planet(In) {}
    UcPlanet* const Planet;
};
