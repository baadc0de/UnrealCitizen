// WP-W9 section 5.2 (UC_CAP_PLANET): the game's thin owner of one planet handle. Every call goes through
// UCSim::Call (the default floating-point mode) and may run on any thread; the destructor closes, which cancels a
// bake and waits for the calls in flight. No component, actor or route here: those are later pull requests. The
// records' layouts and units are in ucsim.h.
#pragma once
#include "CoreMinimal.h"
#include "Sim/UCSimSession.h"

/** One planet handle: opened with the corpus flag or a piece folder, closed once. */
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
    /** Stop the bake at the next body boundary; a no-op once it has finished. */
    uint32 Cancel();
    /** Close once: cancels, joins the bake, frees after the last call in flight has left. Idempotent: a second
     *  close reports the first's code. */
    uint32 Close();
    bool IsClosed() const { return Planet == nullptr; }
    /** One baked body: its lattice level k and the tile levels it serves. */
    uint32 Body(uint32 Index, UcPlanetBodyInfo& Out);
    /** One tile into the record and UC_PLANET_TILE_POSTS posts (row-major, border corners zero). */
    uint32 Tile(uint32 Body, uint32 Face, uint32 Level, uint32 I, uint32 J, UcPlanetTile& OutTile, TArray<UcPlanetPost>& OutPosts);
    /** The least and greatest height of a node, in millimetres above the reference sphere. */
    uint32 Bound(uint32 Body, uint32 Face, uint32 Level, uint32 I, uint32 J, int32 (&OutMm)[2]);
    /** The ground's height under a unit direction in the body frame, at the body's finest detail. */
    uint32 Height(uint32 Body, const double (&Direction)[3], int32& OutMm);
    /** An orbit map of a face and level: OutTexels grows on UC_TOO_SMALL. */
    uint32 Map(uint32 Body, uint32 Face, uint32 Level, TArray<UcPlanetTexel>& OutTexels);

private:
    FUCPlanet(UcPlanet* In) : Planet(In) {}
    UcPlanet* Planet = nullptr;
    uint32 Closed = UC_INVALID;
};
