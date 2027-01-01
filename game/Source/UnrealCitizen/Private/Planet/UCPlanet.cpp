// WP-W9 section 5.2: FUCPlanet, the owner of one planet handle (Planet/UCPlanet.h). Each method is one UCSim::Call
// on the negotiated table's slot; the library owns the threads and the bake.
#include "Planet/UCPlanet.h"

TUniquePtr<FUCPlanet> FUCPlanet::Open(const UcPlanetConfig& Config, uint32& OutCode)
{
    if (!UCSim::HasPlanet())
    {
        OutCode = UCSim::Api() ? uint32(UC_UNSUPPORTED) : UCSim::ApiCode();
        return nullptr;
    }
    UcPlanet* Planet = nullptr;
    OutCode = UCSim::Call(UCSim::Api()->planet_open, &Config, &Planet);
    if (OutCode != UC_OK || !Planet) return nullptr;
    return TUniquePtr<FUCPlanet>(new FUCPlanet(Planet));
}

FUCPlanet::~FUCPlanet()
{
    Close();
}

uint32 FUCPlanet::Status(UcPlanetStatus& Out)
{
    Out = UCSim::Record<UcPlanetStatus>();
    return UCSim::Call(UCSim::Api()->planet_status, Planet, &Out);
}

uint32 FUCPlanet::Cancel()
{
    return UCSim::Call(UCSim::Api()->planet_cancel, Planet);
}

uint32 FUCPlanet::Close()
{
    // Nothing is written here: a second close (the destructor's after an explicit one) is UC_INVALID from the library.
    return UCSim::Call(UCSim::Api()->planet_close, Planet);
}

uint32 FUCPlanet::Body(uint32 Index, UcPlanetBodyInfo& Out)
{
    Out = UCSim::Record<UcPlanetBodyInfo>();
    return UCSim::Call(UCSim::Api()->planet_body, Planet, Index, &Out);
}

uint32 FUCPlanet::Tile(uint32 Body, uint32 Face, uint32 Level, uint32 I, uint32 J, UcPlanetTile& OutTile, TArray<UcPlanetPost>& OutPosts)
{
    OutTile = UCSim::Record<UcPlanetTile>();
    OutPosts.SetNumUninitialized(int32(UC_PLANET_TILE_POSTS));
    return UCSim::Call(UCSim::Api()->planet_tile, Planet, Body, Face, Level, I, J, &OutTile, OutPosts.GetData());
}

uint32 FUCPlanet::Bound(uint32 Body, uint32 Face, uint32 Level, uint32 I, uint32 J, int32 (&OutMm)[2])
{
    return UCSim::Call(UCSim::Api()->planet_bound, Planet, Body, Face, Level, I, J, &OutMm[0]);
}

uint32 FUCPlanet::Height(uint32 Body, const double (&Direction)[3], int32& OutMm, bool bRender)
{
    const UcApi* Api = UCSim::Api();
    const bool bHasRenderHeight = Api->size >= offsetof(UcApi, planet_render_height) + sizeof(Api->planet_render_height);
    const auto Query = bRender && bHasRenderHeight ? Api->planet_render_height : Api->planet_height;
    return UCSim::Call(Query, Planet, Body, &Direction[0], &OutMm);
}

uint32 FUCPlanet::Map(uint32 Body, uint32 Face, uint32 Level, TArray<UcPlanetTexel>& OutTexels)
{
    uint32 Required = 0;
    uint32 Rc = UCSim::Call(UCSim::Api()->planet_map, Planet, Body, Face, Level, (UcPlanetTexel*)nullptr, 0u, &Required);
    if (Rc != UC_TOO_SMALL && Rc != UC_OK) return Rc;
    OutTexels.SetNumUninitialized(int32(Required));
    return UCSim::Call(UCSim::Api()->planet_map, Planet, Body, Face, Level, OutTexels.GetData(), Required, &Required);
}
