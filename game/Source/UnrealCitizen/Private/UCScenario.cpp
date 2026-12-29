// FUCScenario and FUCPrepared (UCScenario.h): reading scenario definitions and the prep step's records.
#include "UCScenario.h"
#include "SCMusicSubsystem.h"
#include "SCGarageSubsystem.h"
#include "Cargo/SCCargoScenario.h"
#include "SCSceneManifest.h"
#include "SCViewerSubsystem.h"
#include "Algo/Find.h"
#include "Dom/JsonObject.h"
#include "Hash/Blake3.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
FString Str(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
    FString Value;
    if (Object) Object->TryGetStringField(Field, Value);
    return Value.TrimStartAndEnd();
}
FString NormalPath(const FString& Path)
{
    return Path.Replace(TEXT("\\"), TEXT("/")).TrimStartAndEnd();
}
/** A definition's text as compared for staleness: every character, case included, but line ends as LF (a checkout can turn
 *  a file's LF into CRLF without changing it). */
FString Comparable(const FString& Text)
{
    return Text.Replace(TEXT("\r\n"), TEXT("\n"), ESearchCase::CaseSensitive);
}
/** A JSON number that is a whole, non-negative int32. */
bool WholeIndex(const TSharedPtr<FJsonValue>& Value, int32& Out)
{
    if (!Value || Value->Type != EJson::Number) return false;
    const double D = Value->AsNumber();
    if (!(D >= 0.0) || D > double(MAX_int32) || D != FMath::FloorToDouble(D)) return false;
    Out = int32(D);
    return true;
}
/** The whole numbers of a definition's "valley", in the key's order, with their limits (the same as in scenario_verify.rs):
 *  soils and regions are bits of a species' 64-bit masks. */
struct FValleyNumber
{
    const TCHAR* Key;
    int32 FUCScenario::FValley::*Value;
    int32 Min, Max;
};
const FValleyNumber ValleyNumbers[] = {
    {TEXT("seed"), &FUCScenario::FValley::Seed, 0, MAX_int32},
    {TEXT("geology"), &FUCScenario::FValley::Geology, 0, MAX_int32},
    {TEXT("soil"), &FUCScenario::FValley::Soil, 0, 63},
    {TEXT("region"), &FUCScenario::FValley::Region, 0, 63},
    {TEXT("height_mm"), &FUCScenario::FValley::HeightMm, MIN_int32, MAX_int32},
    {TEXT("temperature_mc"), &FUCScenario::FValley::TemperatureMc, MIN_int32, MAX_int32},
    {TEXT("rain_mm"), &FUCScenario::FValley::RainMm, 0, MAX_int32},
    {TEXT("soil_mm"), &FUCScenario::FValley::SoilMm, 0, MAX_int32},
    {TEXT("season_ppm"), &FUCScenario::FValley::SeasonPpm, 0, 1000000},
};
/** A definition's "valley": every value there and in its limits, no other key. */
bool ReadValley(const TSharedPtr<FJsonValue>& Value, FUCScenario::FValley& Out, FString& Error)
{
    if (Value->Type != EJson::Object)
    {
        Error = TEXT("\"valley\" is no object");
        return false;
    }
    int32 Read = 0;
    for (const auto& [SharedKey, Field] : Value->AsObject()->Values)
    {
        const FString Key(SharedKey);
        ++Read;
        if (Key.Equals(TEXT("body"), ESearchCase::CaseSensitive))
        {
            Out.Body = Field && Field->Type == EJson::String ? NormalPath(Field->AsString()) : FString();
            if (Out.Body.EndsWith(TEXT(".socpak"), ESearchCase::IgnoreCase)) continue;
            Error = TEXT("\"valley.body\" is no object container path (*.socpak)");
            return false;
        }
        const FValleyNumber* Number =
            Algo::FindByPredicate(ValleyNumbers, [&Key](const FValleyNumber& N) { return Key.Equals(N.Key, ESearchCase::CaseSensitive); });
        if (!Number)
        {
            Error = FString::Printf(TEXT("\"valley\" has the unknown key \"%s\""), *Key);
            return false;
        }
        const double D = Field && Field->Type == EJson::Number ? Field->AsNumber() : 0.5;
        if (D != FMath::FloorToDouble(D) || D < Number->Min || D > Number->Max)
        {
            Error = FString::Printf(TEXT("\"valley.%s\" is no whole number from %d to %d"), Number->Key, Number->Min, Number->Max);
            return false;
        }
        Out.*Number->Value = int32(D);
    }
    if (Read != UE_ARRAY_COUNT(ValleyNumbers) + 1)
    {
        Error = TEXT("\"valley\" names body, seed, geology, soil, region, height_mm, temperature_mc, rain_mm, soil_mm and season_ppm: one is missing");
        return false;
    }
    return true;
}
/** A BLAKE3 digest as the record writes it: 64 lowercase hex digits. */
bool IsDigest(const FString& Text)
{
    if (Text.Len() != 64) return false;
    for (const TCHAR C : Text)
        if (!((C >= TEXT('0') && C <= TEXT('9')) || (C >= TEXT('a') && C <= TEXT('f')))) return false;
    return true;
}
/** WP-F3's same_container key (crates/scviewer-core/src/world_pack.rs). */
FString ContainerKey(const FString& Path)
{
    FString Key = Path.TrimStartAndEnd().Replace(TEXT("\\"), TEXT("/")).ToLower();
    if (Key.StartsWith(TEXT("data/"), ESearchCase::CaseSensitive)) Key.RightChopInline(5);
    return Key;
}
} // namespace

bool FUCScenario::SameContainer(const FString& A, const FString& B)
{
    return ContainerKey(A).Equals(ContainerKey(B), ESearchCase::CaseSensitive);
}

FString FUCScenario::FValley::KeyJson() const
{
    FString Out;
    const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
    Writer->WriteObjectStart();
    for (const FValleyNumber& N : ValleyNumbers)
    {
        Writer->WriteValue(N.Key, this->*N.Value);
        if (N.Value == &FValley::Seed) Writer->WriteValue(TEXT("body"), Body);
    }
    Writer->WriteObjectEnd();
    Writer->Close();
    return Out;
}

FString FUCScenario::FrameJson(const TArray<FFrameSegment>& Frame)
{
    TArray<TSharedPtr<FJsonValue>> Items;
    for (const FFrameSegment& S : Frame)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("kind"), S.Kind);
        O->SetStringField(TEXT("name"), S.Name);
        O->SetNumberField(TEXT("occurrence"), S.Occurrence);
        Items.Add(MakeShared<FJsonValueObject>(O));
    }
    FString Out;
    const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
    FJsonSerializer::Serialize(Items, Writer);
    return Out;
}

FString FUCScenario::FrameId(const TArray<FFrameSegment>& Frame)
{
    FString Out;
    for (const FFrameSegment& S : Frame)
    {
        const FTCHARToUTF8 Utf8(*S.Name);
        Out += FString::Printf(TEXT("%s%d:%s@%d;"), S.Kind == TEXT("Entity") ? TEXT("e") : TEXT("c"), Utf8.Length(), *S.Name, S.Occurrence);
    }
    return Out;
}

bool FUCScenario::ReadFrame(const TSharedPtr<FJsonValue>& Value, TArray<FFrameSegment>& Out, FString& Error)
{
    Out.Reset();
    if (!Value || Value->Type != EJson::Array || Value->AsArray().IsEmpty())
    {
        Error = TEXT("a frame is no non-empty list of segments");
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
    {
        const TSharedPtr<FJsonObject> Object = Item && Item->Type == EJson::Object ? Item->AsObject() : nullptr;
        if (!Object)
        {
            Error = TEXT("a frame segment is no object");
            return false;
        }
        FFrameSegment S;
        bool bKind = false, bName = false, bOccurrence = false;
        for (const auto& [SharedKey, Field] : Object->Values)
        {
            const FString Key(SharedKey);
            if (Key.Equals(TEXT("kind"), ESearchCase::CaseSensitive) && Field && Field->Type == EJson::String &&
                (Field->AsString() == TEXT("Container") || Field->AsString() == TEXT("Entity")))
            {
                S.Kind = Field->AsString();
                bKind = true;
            }
            else if (Key.Equals(TEXT("name"), ESearchCase::CaseSensitive) && Field && Field->Type == EJson::String && !Field->AsString().IsEmpty())
            {
                S.Name = Field->AsString();
                bName = true;
            }
            else if (Key.Equals(TEXT("occurrence"), ESearchCase::CaseSensitive) && WholeIndex(Field, S.Occurrence))
            {
                bOccurrence = true;
            }
            else
            {
                Error = FString::Printf(TEXT("a frame segment's \"%s\" is unknown or of the wrong type (kind: Container or Entity, name: a non-empty string, occurrence: a whole number from 0)"), *Key);
                return false;
            }
        }
        if (!bKind || !bName || !bOccurrence)
        {
            Error = TEXT("a frame segment without \"kind\", \"name\" or \"occurrence\"");
            return false;
        }
        Out.Add(S);
    }
    return true;
}

bool FUCScenario::HasDefaultSkin() const
{
    const FString S = Skin.TrimStartAndEnd();
    return S.IsEmpty() || S.Equals(TEXT("default"), ESearchCase::IgnoreCase);
}

TArray<FString> FUCScenario::VehicleClasses() const
{
    TArray<FString> Classes;
    auto Add = [&Classes](const FString& Class) {
        if (!Classes.ContainsByPredicate([&](const FString& C) { return C.Equals(Class, ESearchCase::IgnoreCase); })) Classes.Add(Class);
    };
    Add(Vehicle);
    for (const FPlacement& P : Placements) Add(P.Vehicle);
    return Classes;
}

int32 FUCScenario::PilotPlacement() const
{
    return Placements.IndexOfByPredicate([](const FPlacement& P) { return P.bPilot; });
}

FString FUCScenario::WorldFile(const FString& InWorld)
{
    return FPaths::Combine(FPaths::ProjectConfigDir(), InWorld);
}

bool FUCScenario::CheckWorld(const FString& RouteJson, FString& Error) const
{
    TSharedPtr<FJsonObject> Route;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RouteJson), Route) || !Route)
    {
        Error = FString::Printf(TEXT("the route %s is no JSON object"), *World);
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
    if (!Route->TryGetArrayField(TEXT("frames"), Frames))
    {
        Error = FString::Printf(TEXT("the route %s has no \"frames\" list"), *World);
        return false;
    }
    // The environments the route's frames bind.
    TArray<FString> Bound;
    for (const TSharedPtr<FJsonValue>& Value : *Frames)
    {
        const TSharedPtr<FJsonObject> Frame = Value && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
        if (!Frame)
        {
            Error = FString::Printf(TEXT("the route %s has a frame that is no object"), *World);
            return false;
        }
        if (const TSharedPtr<FJsonValue> Env = Frame->TryGetField(TEXT("environment")))
        {
            if (Env->Type != EJson::String)
            {
                Error = FString::Printf(TEXT("the route %s has a frame whose \"environment\" is no string"), *World);
                return false;
            }
            Bound.Add(Env->AsString());
        }
    }
    for (const FString& Env : Bound)
        if (!Environments.ContainsByPredicate([&](const FString& E) { return SameContainer(E, Env); }))
        {
            Error = FString::Printf(TEXT("the route %s binds the environment %s, which \"environments\" does not list"), *World, *Env);
            return false;
        }
    for (const FString& Env : Environments)
        if (!Bound.ContainsByPredicate([&](const FString& B) { return SameContainer(B, Env); }))
        {
            Error = FString::Printf(TEXT("\"environments\" lists %s, which no frame of the route %s binds"), *Env, *World);
            return false;
        }
    // The terrain mesh's frame (PR 2): a kept route frame whose parent chain (itself included) holds a body frame the route
    // lists under "terrain" (segment by segment, exactly; the mesh command checks the same against the world section).
    if (TerrainMesh)
    {
        TArray<TPair<TArray<FFrameSegment>, FString>> Kept; // path, kind
        for (const TSharedPtr<FJsonValue>& Value : *Frames)
        {
            const TSharedPtr<FJsonObject> Frame = Value->AsObject();
            TArray<FFrameSegment> Path;
            FString Kind, PathError;
            if (!ReadFrame(Frame->TryGetField(TEXT("path")), Path, PathError) || !Frame->TryGetStringField(TEXT("kind"), Kind))
            {
                Error = FString::Printf(TEXT("the route %s has a frame without a readable path or kind (%s)"), *World, *PathError);
                return false;
            }
            Kept.Emplace(MoveTemp(Path), Kind);
        }
        TArray<TArray<FFrameSegment>> Terrain;
        if (const TSharedPtr<FJsonValue> List = Route->TryGetField(TEXT("terrain")))
        {
            if (List->Type != EJson::Array)
            {
                Error = FString::Printf(TEXT("the route %s's \"terrain\" is no list"), *World);
                return false;
            }
            for (const TSharedPtr<FJsonValue>& Body : List->AsArray())
            {
                TArray<FFrameSegment> Path;
                FString PathError;
                if (!ReadFrame(Body, Path, PathError))
                {
                    Error = FString::Printf(TEXT("the route %s's \"terrain\": %s"), *World, *PathError);
                    return false;
                }
                Terrain.Add(MoveTemp(Path));
            }
        }
        const TArray<FFrameSegment>& Wanted = TerrainMesh->Frame;
        if (!Kept.ContainsByPredicate([&](const auto& K) { return K.Key == Wanted; }))
        {
            Error = FString::Printf(TEXT("\"terrain_mesh.frame\" %s is no frame of the route %s"), *FrameId(Wanted), *World);
            return false;
        }
        int32 Bodies = 0;
        for (int32 Length = Wanted.Num(); Length >= 1; --Length)
        {
            const TArray<FFrameSegment> Prefix(Wanted.GetData(), Length);
            const bool bBody = Kept.ContainsByPredicate([&](const auto& K) { return K.Key == Prefix && K.Value == TEXT("Body"); });
            if (bBody && Terrain.Contains(Prefix)) ++Bodies;
        }
        if (Bodies != 1)
        {
            Error = FString::Printf(TEXT("\"terrain_mesh.frame\" %s has %d body frames with a route \"terrain\" entry on its parent chain, not one"),
                                    *FrameId(Wanted), Bodies);
            return false;
        }
    }
    // Each placement's landing area: exactly one of the route's, in a listed environment; the pilot's in the start one.
    const TArray<TSharedPtr<FJsonValue>>* Areas = nullptr;
    Route->TryGetArrayField(TEXT("landing_areas"), Areas);
    for (const FPlacement& P : Placements)
    {
        TArray<FString> Found;
        if (Areas)
            for (const TSharedPtr<FJsonValue>& Value : *Areas)
            {
                const TSharedPtr<FJsonObject> Area = Value && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
                FString Guid, Env;
                if (Area && Area->TryGetStringField(TEXT("guid"), Guid) && Guid.TrimStartAndEnd().Equals(P.LandingArea, ESearchCase::IgnoreCase))
                {
                    Area->TryGetStringField(TEXT("environment"), Env);
                    Found.Add(Env);
                }
            }
        if (Found.Num() != 1)
        {
            Error = FString::Printf(TEXT("the placement on %s: the route %s has %d landing areas with that id, not one"), *P.LandingArea, *World, Found.Num());
            return false;
        }
        const int32 Index = Environments.IndexOfByPredicate([&](const FString& E) { return SameContainer(E, Found[0]); });
        if (Index == INDEX_NONE)
        {
            Error = FString::Printf(TEXT("the placement on %s: its landing area is in %s, which \"environments\" does not list"), *P.LandingArea,
                                    Found[0].IsEmpty() ? TEXT("no environment") : *Found[0]);
            return false;
        }
        if (P.bPilot && Index != StartEnvironment)
        {
            Error = FString::Printf(TEXT("the pilot's landing area %s is in %s, not the start environment %s"), *P.LandingArea, *Environments[Index],
                                    *Environments[StartEnvironment]);
            return false;
        }
    }
    return true;
}

FString FUCScenario::Directory()
{
    return FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("Scenarios"));
}

bool FUCScenario::Parse(const FString& Id, const FString& Json, const FString& CargoJson, FUCScenario& Out, FString& Error)
{
    Out = FUCScenario();
    Out.Id = Id;
    Out.Json = Json;
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root)
    {
        Error = TEXT("invalid JSON");
        return false;
    }
    // The singular fields typed as written (strict types, WP-F10 §2): the reader's TryGetStringField would read an object or a
    // list as empty (a definition without the environment its author meant) and convert a number or a boolean.
    for (const TCHAR* Field : {TEXT("name"), TEXT("environment"), TEXT("vehicle"), TEXT("skin"), TEXT("cargo"), TEXT("music")})
        if (const TSharedPtr<FJsonValue> Value = Root->TryGetField(Field); Value && Value->Type != EJson::String)
        {
            Error = FString::Printf(TEXT("\"%s\" is no string"), Field);
            return false;
        }
    Out.Title = Str(Root, TEXT("name"));
    Out.Environment = NormalPath(Str(Root, TEXT("environment")));
    Out.Vehicle = Str(Root, TEXT("vehicle"));
    Out.Skin = Str(Root, TEXT("skin"));
    Out.Cargo = Str(Root, TEXT("cargo"));
    Out.Music = Str(Root, TEXT("music"));
    // The player block typed as written: the JSON reader's conversions would take a list for no block, a number for a name or a
    // string for true, and prepare another body than the definition names.
    bool bHasStartMode = false;
    const TSharedPtr<FJsonValue> PlayerValue = Root->TryGetField(TEXT("player"));
    if (PlayerValue && PlayerValue->Type != EJson::Object)
    {
        Error = TEXT("\"player\" is no object");
        return false;
    }
    if (PlayerValue)
    {
        const TSharedPtr<FJsonObject> Player = PlayerValue->AsObject();
        for (const TCHAR* Field : {TEXT("camera"), TEXT("start"), TEXT("start_seat"), TEXT("start_mode"), TEXT("gender"), TEXT("loadout")})
            if (const TSharedPtr<FJsonValue> Value = Player->TryGetField(Field); Value && Value->Type != EJson::String)
            {
                Error = FString::Printf(TEXT("\"player.%s\" is no string"), Field);
                return false;
            }
        if (const FString Camera = Str(Player, TEXT("camera")).ToLower(); !Camera.IsEmpty()) Out.Camera = Camera;
        Out.Start = Str(Player, TEXT("start"));
        Out.StartSeat = Str(Player, TEXT("start_seat"));
        // WP-F8 §8 (note i29): the start's mode and the exit witness, typed as written.
        bHasStartMode = Player->HasField(TEXT("start_mode"));
        if (bHasStartMode) Out.StartMode = Str(Player, TEXT("start_mode"));
        if (const TSharedPtr<FJsonValue> Witness = Player->TryGetField(TEXT("exit_witness")))
        {
            if (Witness->Type != EJson::Boolean)
            {
                Error = TEXT("\"player.exit_witness\" is no true or false");
                return false;
            }
            Out.bExitWitness = Witness->AsBool();
        }
        Out.PlayerGender = Str(Player, TEXT("gender"));
        Out.PlayerLoadout = NormalPath(Str(Player, TEXT("loadout")));
        const TSharedPtr<FJsonValue> WeaponsValue = Player->TryGetField(TEXT("weapons"));
        if (WeaponsValue && WeaponsValue->Type != EJson::Array)
        {
            Error = TEXT("\"player.weapons\" is no list of entity class names");
            return false;
        }
        if (WeaponsValue)
            for (const TSharedPtr<FJsonValue>& Weapon : WeaponsValue->AsArray())
            {
                const FString Name = Weapon && Weapon->Type == EJson::String ? Weapon->AsString() : FString();
                // One class name per entry: a list in one string ("a,b") names no class, and would share a body level's key
                // with the two entries it stands for (USCViewerSubsystem::PlayerLevelPath).
                if (Name.TrimStartAndEnd().IsEmpty() || Name.Contains(TEXT(",")) || Name.Contains(TEXT("|")))
                {
                    Error = TEXT("\"player.weapons\" holds something other than one entity class name per entry");
                    return false;
                }
                Out.PlayerWeapons.Add(Name.TrimStartAndEnd());
            }
        if (const TSharedPtr<FJsonValue> Spares = Player->TryGetField(TEXT("spares")))
        {
            if (Spares->Type != EJson::Boolean)
            {
                Error = TEXT("\"player.spares\" is no true or false");
                return false;
            }
            Out.bPlayerSpares = Spares->AsBool();
        }
    }
    if (Out.Title.IsEmpty()) Out.Title = Id;
    if (Out.Vehicle.IsEmpty())
    {
        Error = TEXT("no \"vehicle\" (an entity class name)");
        return false;
    }
    if (!Out.Environment.IsEmpty() && !Out.Environment.EndsWith(TEXT(".socpak"), ESearchCase::IgnoreCase))
    {
        Error = FString::Printf(TEXT("\"environment\" %s is no object container path (*.socpak)"), *Out.Environment);
        return false;
    }
    if (Out.Camera != TEXT("first") && Out.Camera != TEXT("orbit") && Out.Camera != TEXT("fly"))
    {
        Error = FString::Printf(TEXT("\"player.camera\" %s is none of first, orbit, fly"), *Out.Camera);
        return false;
    }
    if (!Out.Start.IsEmpty() && Out.Camera != TEXT("first"))
    {
        Error = TEXT("\"player.start\" needs the first-person camera");
        return false;
    }
    // WP-F10 definition v2: the environments, the one the game loads, the route and the placements on it.
    if (!Out.Environment.IsEmpty()) Out.Environments.Add(Out.Environment);
    if (const TSharedPtr<FJsonValue> List = Root->TryGetField(TEXT("environments")))
    {
        if (Root->HasField(TEXT("environment")))
        {
            Error = TEXT("\"environment\" and \"environments\" together (\"environment\" is a one-item list)");
            return false;
        }
        // An empty list is no environment, as neither field is (the map's own hangar, or space for a cargo setup).
        if (List->Type != EJson::Array)
        {
            Error = TEXT("\"environments\" is no list of object container paths");
            return false;
        }
        for (const TSharedPtr<FJsonValue>& Item : List->AsArray())
        {
            const FString Path = Item && Item->Type == EJson::String ? NormalPath(Item->AsString()) : FString();
            if (!Path.EndsWith(TEXT(".socpak"), ESearchCase::IgnoreCase))
            {
                Error = TEXT("\"environments\" holds something other than an object container path (*.socpak)");
                return false;
            }
            if (Out.Environments.ContainsByPredicate([&](const FString& E) { return SameContainer(E, Path); }))
            {
                Error = FString::Printf(TEXT("\"environments\" lists %s twice"), *Path);
                return false;
            }
            Out.Environments.Add(Path);
        }
    }
    // WP-W6: the valley is the scenario's one environment, named after the scenario (nothing of it is in the archive).
    if (const TSharedPtr<FJsonValue> ValleyValue = Root->TryGetField(TEXT("valley")))
    {
        for (const TCHAR* Other : {TEXT("environment"), TEXT("environments"), TEXT("world")})
            if (Root->HasField(Other))
            {
                Error = FString::Printf(TEXT("\"valley\" and \"%s\" together (the valley is the scenario's place)"), Other);
                return false;
            }
        FValley Valley;
        if (!ReadValley(ValleyValue, Valley, Error)) return false;
        Out.Valley = Valley;
        Out.Environments.Add(Id + TEXT(".valley"));
    }
    if (const TSharedPtr<FJsonValue> StartValue = Root->TryGetField(TEXT("start_environment")))
    {
        if (!WholeIndex(StartValue, Out.StartEnvironment))
        {
            Error = TEXT("\"start_environment\" is no index (a whole number from 0)");
            return false;
        }
        if (!Out.Environments.IsValidIndex(Out.StartEnvironment))
        {
            Error = Out.Environments.IsEmpty() ? FString(TEXT("\"start_environment\" without environments"))
                                               : FString::Printf(TEXT("\"start_environment\" %d is past the %d environments"), Out.StartEnvironment,
                                                                 Out.Environments.Num());
            return false;
        }
    }
    Out.Environment = Out.Environments.IsValidIndex(Out.StartEnvironment) ? Out.Environments[Out.StartEnvironment] : FString();
    if (const TSharedPtr<FJsonValue> WorldValue = Root->TryGetField(TEXT("world")))
    {
        Out.World = WorldValue->Type == EJson::String ? NormalPath(WorldValue->AsString()) : FString();
        if (Out.World.IsEmpty() || !FPaths::IsRelative(Out.World) || Out.World.StartsWith(TEXT("/")) || Out.World.Contains(TEXT("..")) ||
            Out.World.Contains(TEXT(":")))
        {
            Error = TEXT("\"world\" is no route file under Config (a relative path, e.g. World/phase1-route.json)");
            return false;
        }
    }
    // WP-F10 PR 2: the surface mesh around a route frame (its body and terrain are CheckWorld's, against the route).
    if (const TSharedPtr<FJsonValue> MeshValue = Root->TryGetField(TEXT("terrain_mesh")))
    {
        if (Out.World.IsEmpty())
        {
            Error = TEXT("\"terrain_mesh\" without \"world\" (its frame and terrain are the route's)");
            return false;
        }
        if (MeshValue->Type != EJson::Object)
        {
            Error = TEXT("\"terrain_mesh\" is no object");
            return false;
        }
        FTerrainMesh Mesh;
        bool bFrame = false, bTexels = false;
        for (const auto& [SharedKey, Value] : MeshValue->AsObject()->Values)
        {
            const FString Key(SharedKey);
            if (Key.Equals(TEXT("frame"), ESearchCase::CaseSensitive))
            {
                FString FrameError;
                if (!ReadFrame(Value, Mesh.Frame, FrameError))
                {
                    Error = TEXT("\"terrain_mesh.frame\": ") + FrameError;
                    return false;
                }
                bFrame = true;
            }
            else if (Key.Equals(TEXT("texels"), ESearchCase::CaseSensitive))
            {
                if (!WholeIndex(Value, Mesh.Texels) || Mesh.Texels < 1 || Mesh.Texels > 64)
                {
                    Error = TEXT("\"terrain_mesh.texels\" is no whole number from 1 to 64");
                    return false;
                }
                bTexels = true;
            }
            else
            {
                Error = FString::Printf(TEXT("\"terrain_mesh\" has the unknown key \"%s\" (frame, texels)"), *Key);
                return false;
            }
        }
        if (!bFrame || !bTexels)
        {
            Error = TEXT("\"terrain_mesh\" without \"frame\" or \"texels\"");
            return false;
        }
        Out.TerrainMesh = Mesh;
    }
    if (const TSharedPtr<FJsonValue> List = Root->TryGetField(TEXT("placements")))
    {
        if (Out.World.IsEmpty())
        {
            Error = TEXT("\"placements\" without \"world\" (landing areas are the route's)");
            return false;
        }
        if (List->Type != EJson::Array)
        {
            Error = TEXT("\"placements\" is no list");
            return false;
        }
        for (const TSharedPtr<FJsonValue>& Item : List->AsArray())
        {
            const TSharedPtr<FJsonObject> Object = Item && Item->Type == EJson::Object ? Item->AsObject() : nullptr;
            if (!Object)
            {
                Error = TEXT("\"placements\" holds something other than an object");
                return false;
            }
            FPlacement P;
            for (const auto& [SharedKey, Value] : Object->Values)
            {
                const FString Key(SharedKey);
                if (Key.Equals(TEXT("vehicle"), ESearchCase::CaseSensitive) && Value && Value->Type == EJson::String) P.Vehicle = Value->AsString().TrimStartAndEnd();
                else if (Key.Equals(TEXT("landing_area"), ESearchCase::CaseSensitive) && Value && Value->Type == EJson::String) P.LandingArea = Value->AsString().TrimStartAndEnd();
                else if (Key.Equals(TEXT("pilot"), ESearchCase::CaseSensitive) && Value && Value->Type == EJson::Boolean) P.bPilot = Value->AsBool();
                else
                {
                    Error = FString::Printf(TEXT("a placement's \"%s\" is unknown or of the wrong type (vehicle: string, landing_area: string, pilot: true or false)"), *Key);
                    return false;
                }
            }
            if (P.Vehicle.IsEmpty() || P.LandingArea.IsEmpty())
            {
                Error = TEXT("a placement without \"vehicle\" or \"landing_area\"");
                return false;
            }
            if (Out.Placements.ContainsByPredicate([&](const FPlacement& Q) { return Q.LandingArea.Equals(P.LandingArea, ESearchCase::IgnoreCase); }))
            {
                Error = FString::Printf(TEXT("the landing area %s is placed twice"), *P.LandingArea);
                return false;
            }
            Out.Placements.Add(P);
        }
        const int32 Pilots = Out.Placements.FilterByPredicate([](const FPlacement& P) { return P.bPilot; }).Num();
        if (Pilots != 1)
        {
            Error = FString::Printf(TEXT("%d placements are the pilot's, not exactly one"), Pilots);
            return false;
        }
        if (const FPlacement& Pilot = Out.Placements[Out.PilotPlacement()]; !Pilot.Vehicle.Equals(Out.Vehicle, ESearchCase::IgnoreCase))
        {
            Error = FString::Printf(TEXT("the pilot's placement is a %s, not the scenario's vehicle %s"), *Pilot.Vehicle, *Out.Vehicle);
            return false;
        }
    }
    // WP-F8 §8 (finding r10-13, note i29): every first-person scenario has a prepared start — the effective camera (first,
    // the default) needs a nonempty start_seat (a string check: a clean first prep has no vehicle content yet); the mode is
    // seated or standing, and the exit witness belongs to a seated start.
    if (Out.Camera == TEXT("first") && Out.StartSeat.IsEmpty())
    {
        Error = TEXT("a first-person scenario names \"player.start_seat\" (the full id of a pilot seat of its vehicle)");
        return false;
    }
    if ((bHasStartMode || Out.bExitWitness) && Out.StartSeat.IsEmpty())
    {
        Error = TEXT("\"player.start_mode\" and \"player.exit_witness\" need \"player.start_seat\"");
        return false;
    }
    if (Out.StartMode != TEXT("seated") && Out.StartMode != TEXT("standing"))
    {
        Error = FString::Printf(TEXT("\"player.start_mode\" %s is neither seated nor standing"), *Out.StartMode);
        return false;
    }
    if (Out.bExitWitness && Out.StartMode == TEXT("standing"))
    {
        Error = TEXT("\"player.exit_witness\" belongs to a seated start (a standing start derives its exit)");
        return false;
    }
    if (Out.Cargo.IsEmpty()) return true;
    Out.CargoJson = CargoJson;
    FSCCargoScenario Cargo;
    FString CargoError;
    if (!FSCCargoScenario::Parse(CargoJson, Cargo, CargoError))
    {
        Error = FString::Printf(TEXT("cargo setup %s: %s"), *Out.Cargo, *CargoError);
        return false;
    }
    // A cargo setup's grids and docks are chosen for its ship and environment: the scenario's must be those.
    if (!Cargo.Ship.IsEmpty() && !Cargo.Ship.Equals(Out.Vehicle, ESearchCase::IgnoreCase))
    {
        Error = FString::Printf(TEXT("cargo setup %s is for the ship %s, not %s"), *Out.Cargo, *Cargo.Ship, *Out.Vehicle);
        return false;
    }
    if (Cargo.bSpace && !Out.Environment.IsEmpty())
    {
        Error = FString::Printf(TEXT("cargo setup %s is in space: the scenario takes no environment"), *Out.Cargo);
        return false;
    }
    if (!Cargo.bSpace && !Cargo.Environment.IsEmpty() && !NormalPath(Cargo.Environment).Equals(Out.Environment, ESearchCase::IgnoreCase))
    {
        Error = FString::Printf(TEXT("cargo setup %s is for the environment %s, not %s"), *Out.Cargo, *Cargo.Environment,
                                Out.Environment.IsEmpty() ? TEXT("the map's own hangar") : *Out.Environment);
        return false;
    }
    return true;
}

FString FUCScenario::PlayerLevel() const
{
    return USCViewerSubsystem::PlayerLevelPath(PlayerGender, PlayerLoadout, PlayerWeapons, bPlayerSpares);
}

bool FUCScenario::Exists(const FString& Id)
{
    return !Id.IsEmpty() && FPaths::FileExists(FPaths::Combine(Directory(), Id + TEXT(".json")));
}

bool FUCScenario::Load(const FString& Id, FUCScenario& Out, FString& Error)
{
    if (Id.IsEmpty() || Id.Contains(TEXT("/")) || Id.Contains(TEXT("\\")) || Id.Contains(TEXT("..")))
    {
        Error = FString::Printf(TEXT("\"%s\" is no scenario name (a file name under Config/Scenarios, without .json)"), *Id);
        return false;
    }
    const FString File = FPaths::Combine(Directory(), Id + TEXT(".json"));
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *File))
    {
        Error = TEXT("no scenario ") + File;
        return false;
    }
    // The cargo setup it names, read the way UUCSettings resolves a bare name (Config/Cargo/<name>.json).
    FString CargoJson;
    TSharedPtr<FJsonObject> Root;
    if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) && Root)
        if (const FString Cargo = Str(Root, TEXT("cargo")); !Cargo.IsEmpty())
        {
            const FString CargoFile = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("Cargo"), Cargo + TEXT(".json"));
            if (Cargo.Contains(TEXT("/")) || Cargo.Contains(TEXT("\\")) || !FFileHelper::LoadFileToString(CargoJson, *CargoFile))
            {
                Error = FString::Printf(TEXT("%s: no cargo setup %s"), *File, *CargoFile);
                return false;
            }
        }
    if (!Parse(Id, Json, CargoJson, Out, Error))
    {
        Error = File + TEXT(": ") + Error;
        return false;
    }
    // WP-F10: the route it names, checked at source load (and so at prep), never at runtime (a packaged game has no Config).
    if (!Out.World.IsEmpty())
    {
        FString RouteJson;
        if (!FFileHelper::LoadFileToString(RouteJson, *WorldFile(Out.World)))
        {
            Error = FString::Printf(TEXT("%s: no route %s"), *File, *WorldFile(Out.World));
            return false;
        }
        if (!Out.CheckWorld(RouteJson, Error))
        {
            Error = File + TEXT(": ") + Error;
            return false;
        }
    }
    return true;
}

FString FUCPrepared::StampFile(const FString& Level)
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / Level.RightChop(FString(TEXT("/Game/")).Len()) + TEXT(".cookformat"));
}
FString FUCPrepared::SimPackFile(const FString& Level)
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / Level.RightChop(FString(TEXT("/Game/")).Len()) + TEXT(".ucpack"));
}
bool FUCPrepared::SimPackDigest(const FString& File, FString& OutDigest, FString& Error)
{
    // The v2 wire contract (docs/pu/simulation-pack.md): the magic `UCPACK\0\x02` (container version 2), the sections, and
    // BLAKE3 over all preceding bytes. A v1 pack is refused: prep writes it again.
    static const uint8 Magic[8] = {'U', 'C', 'P', 'A', 'C', 'K', 0, 2};
    TArray64<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *File))
    {
        Error = TEXT("cannot read ") + File;
        return false;
    }
    if (Bytes.Num() < int64(sizeof(Magic)) + 32 || FMemory::Memcmp(Bytes.GetData(), Magic, sizeof(Magic)) != 0)
    {
        Error = File + TEXT(": not a simulation pack v2 (an older pack: prepare the scenario again)");
        return false;
    }
    const int64 Body = Bytes.Num() - 32;
    const FBlake3Hash Hash = FBlake3::HashBuffer(Bytes.GetData(), uint64(Body));
    if (FMemory::Memcmp(Hash.GetBytes(), Bytes.GetData() + Body, 32) != 0)
    {
        Error = File + TEXT(": the content digest does not match the pack");
        return false;
    }
    OutDigest = BytesToHexLower(Hash.GetBytes(), 32);
    return true;
}
bool FUCPrepared::IsLevelCurrent(const FString& Level)
{
    if (Level.IsEmpty() || !FPackageName::DoesPackageExist(Level)) return false;
    if (FPlatformProperties::RequiresCookedData()) return true;
    // A complete stamp: the format on its first line, the archive build on its second and the save's id on its third.
    TArray<FString> Lines;
    return FFileHelper::LoadFileToStringArray(Lines, *StampFile(Level)) && Lines.Num() >= 3 && Lines[0].TrimStartAndEnd().IsNumeric() &&
           FCString::Atoi(*Lines[0]) == StampFormat && !Lines[1].TrimStartAndEnd().IsEmpty() && !Lines[2].TrimStartAndEnd().IsEmpty();
}
bool FUCPrepared::IsLevelBuiltFrom(const FString& Level, const FString& Build)
{
    // Archive builds are compared as the stamp writes them (the viewer's build id, exactly).
    return !Build.TrimStartAndEnd().IsEmpty() && IsLevelCurrent(Level) &&
           LevelBuild(Level).Equals(Build.TrimStartAndEnd(), ESearchCase::CaseSensitive);
}
FString FUCPrepared::EnvironmentPackPath(const FString& Scenario, int32 Index)
{
    return FString::Printf(TEXT("SCPacks/%s/env-%d.ucpack"), *Scenario, Index);
}
FString FUCPrepared::VehiclePackPath(const FString& Scenario, int32 Index)
{
    return FString::Printf(TEXT("SCPacks/%s/vehicle-%d.ucpack"), *Scenario, Index);
}
FString FUCPrepared::WorldPackPath(const FString& Scenario)
{
    return FString::Printf(TEXT("SCPacks/%s/world.ucpack"), *Scenario);
}
FString FUCPrepared::ActorPackPath(const FString& Scenario)
{
    return FString::Printf(TEXT("SCPacks/%s/actor.ucpack"), *Scenario);
}
FString FUCPrepared::BundlePackPath(const FString& Scenario)
{
    return FString::Printf(TEXT("SCPacks/%s/bundle.ucpack"), *Scenario);
}
TArray<TPair<FString, FString>> FUCPrepared::BundleInputPacks() const
{
    // WP-F8 §3.5: [world] + environments + vehicles + actor, as scenario_verify::bundle_inputs orders them.
    TArray<TPair<FString, FString>> Out;
    if (World) Out.Emplace(World->Pack, World->PackDigest);
    for (const FEnvironmentEntry& E : Environments) Out.Emplace(E.Pack, E.PackDigest);
    for (const FVehicleEntry& V : Vehicles) Out.Emplace(V.Pack, V.PackDigest);
    if (Actor) Out.Emplace(Actor->Pack, Actor->PackDigest);
    return Out;
}
TArray<FString> FUCPrepared::BundleInputs() const
{
    TArray<FString> Out;
    for (const auto& [Pack, Digest] : BundleInputPacks()) Out.Add(Digest);
    return Out;
}
FString FUCPrepared::PaintKey(const FSCPaintVariant& Paint)
{
    // Readable from the palette id (else the subgeometry tag, else the name), told apart by a hash of all three, so variants
    // whose names differ only in characters a level name drops stay apart (USCViewerSubsystem::ShipLevelPath).
    const FString Name = !Paint.PaletteId.IsEmpty() ? Paint.PaletteId : !Paint.SubgeometryTag.IsEmpty() ? Paint.SubgeometryTag : Paint.DisplayName;
    const uint32 Hash = FCrc::StrCrc32(*(Paint.PaletteId + TEXT("|") + Paint.SubgeometryTag + TEXT("|") + Paint.DisplayName));
    return FString::Printf(TEXT("%s_%08x"), *Name, Hash);
}
FString FUCPrepared::VehicleLevelPath(const FString& Class, const FString& Key)
{
    return USCViewerSubsystem::ShipLevelPath(Class, Key);
}
TArray<FString> FUCPrepared::NamedLevels() const
{
    TArray<FString> Levels;
    auto Add = [&Levels](const FString& Level) {
        if (!Level.IsEmpty()) Levels.AddUnique(Level);
    };
    for (const FEnvironmentEntry& E : Environments) Add(E.Level);
    for (const FVehicleEntry& V : Vehicles) Add(V.Level);
    Add(VehicleLevel);
    Add(EnvironmentLevel);
    Add(PlayerLevel);
    for (const auto& [Entity, Level] : CargoLevels) Add(Level);
    for (const auto& [Entity, Level] : ObstacleLevels) Add(Level);
    if (TerrainLevel) Add(TerrainLevel->Level);
    return Levels;
}
FString FUCPrepared::TerrainLevelPath(const FString& Scenario, const TArray<FUCScenario::FFrameSegment>& Frame, int32 Texels)
{
    // WP-F8 §8 (finding r11-1): scoped by scenario — under the scenario's own directory, the scenario id in the hashed key —
    // so two scenarios naming one frame and window keep their own level and stamp (each stamp its own bundle digest).
    // Readable from the frame's last segment, told apart by a hash of the scenario, the frame's canonical form and the window.
    FString Name = Frame.IsEmpty() ? FString() : Frame.Last().Name.TrimStartAndEnd();
    for (TCHAR& C : Name)
        if (!FChar::IsAlnum(C) && C != TEXT('_')) C = TEXT('_');
    const FString Key = FString::Printf(TEXT("%s|%s|%d"), *Scenario, *FUCScenario::FrameId(Frame), Texels);
    return Name.IsEmpty() || Scenario.IsEmpty()
               ? FString()
               : FString::Printf(TEXT("/Game/SC/Terrain/Maps/%s/%s_t%d_%08x"), *Scenario, *Name.Left(60), Texels, FCrc::StrCrc32(*Key));
}
FString FUCPrepared::LevelBuild(const FString& Level)
{
    TArray<FString> Lines;
    if (Level.IsEmpty() || !FFileHelper::LoadFileToStringArray(Lines, *StampFile(Level)) || Lines.Num() < 2) return FString();
    return Lines[1].TrimStartAndEnd();
}
FString FUCPrepared::LevelId(const FString& Level)
{
    TArray<FString> Lines;
    if (Level.IsEmpty() || !FFileHelper::LoadFileToStringArray(Lines, *StampFile(Level)) || Lines.Num() < 3) return FString();
    return Lines[2].TrimStartAndEnd();
}
FString FUCPrepared::TraversalSources() const
{
    // Every level the record names has an id (only an absent environment leaves its field empty); else there are none.
    const FString Body = LevelId(PlayerLevel), Vehicle = LevelId(VehicleLevel), Environment = LevelId(EnvironmentLevel);
    if (Body.IsEmpty() || Vehicle.IsEmpty() || (!EnvironmentLevel.IsEmpty() && Environment.IsEmpty())) return FString();
    return FString::Printf(TEXT("%s|%s|%s"), *Body, *Vehicle, *Environment);
}
FString FUCPrepared::CargoLevelPath(const FString& Entity)
{
    // Readable from the entity, told apart by a hash of the name exactly as the setup writes it and the export is asked for
    // (entity classes ignore case): names that differ only in characters a level name drops, spaces included, are other
    // levels.
    FString Name = Entity.TrimStartAndEnd();
    for (TCHAR& C : Name)
        if (!FChar::IsAlnum(C) && C != TEXT('_')) C = TEXT('_');
    return Name.IsEmpty() ? FString() : FString::Printf(TEXT("/Game/SC/Cargo/Maps/%s_%08x"), *Name, FCrc::StrCrc32(*Entity.ToLower()));
}
FString FUCPrepared::MusicWavePath(const FString& CueId)
{
    // Readable from the cue id (<bank>:<segment>), told apart by a hash of it as the archive names it.
    FString Name = CueId.TrimStartAndEnd();
    for (TCHAR& C : Name)
        if (!FChar::IsAlnum(C) && C != TEXT('_')) C = TEXT('_');
    return Name.IsEmpty() ? FString() : FString::Printf(TEXT("/Game/SC/Music/M_%s_%08x"), *Name, FCrc::StrCrc32(*CueId));
}
FString FUCPrepared::ResolveMusicCue(const FString& CatalogueJson, const FString& Music)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    if (Music.IsEmpty() || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(CatalogueJson), Rows)) return FString();
    // Only a row the player takes (USCMusicSubsystem::ReadCue): one it leaves out could never play.
    for (const TSharedPtr<FJsonValue>& Value : Rows)
    {
        const TSharedPtr<FJsonObject>* Row = nullptr;
        FSCMusicCue Cue;
        if (!Value || !Value->TryGetObject(Row) || !Row || !*Row || !USCMusicSubsystem::ReadCue(**Row, Cue)) continue;
        if (Cue.Id == Music || Cue.Title.Equals(Music, ESearchCase::IgnoreCase)) return Cue.Id;
    }
    return FString();
}
FString FUCPrepared::RecordedSources(const FString& TraversalClips)
{
    TArray<FString> Lines;
    if (TraversalClips.IsEmpty() || !FFileHelper::LoadFileToStringArray(Lines, *StampFile(TraversalClips)) || Lines.Num() < 4) return FString();
    return Lines[3].TrimStartAndEnd();
}
FString FUCPrepared::Directory()
{
    return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), TEXT("SCPrepared")));
}
FString FUCPrepared::File(const FString& Id)
{
    return FPaths::Combine(Directory(), Id + TEXT(".json"));
}
FString FUCPrepared::PrepareCommand(const FString& Id)
{
    return FString::Printf(TEXT("UnrealEditor-Cmd \"%s\" -run=SCPrepare -Scenario=%s -AllowCommandletRendering -unattended"),
                           *FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()), *Id);
}

namespace
{
/** A strict reader of one object of the record's format-35 fields: a required field missing, or any field of another type,
 *  fails with Error naming it. */
struct FEntryReader
{
    const FJsonObject& Object;
    FString What;
    FString& Error;

    bool Fail(const TCHAR* Field, const TCHAR* Expected) const
    {
        Error = FString::Printf(TEXT("%s.%s is no %s"), *What, Field, Expected);
        return false;
    }
    bool String(const TCHAR* Field, FString& Out) const
    {
        const TSharedPtr<FJsonValue> V = Object.TryGetField(Field);
        if (!V || V->Type != EJson::String) return Fail(Field, TEXT("string"));
        Out = V->AsString();
        return true;
    }
    bool Index(const TCHAR* Field, int32& Out) const
    {
        return WholeIndex(Object.TryGetField(Field), Out) || Fail(Field, TEXT("index (a whole number from 0)"));
    }
    bool OptionalBool(const TCHAR* Field, bool& Out) const
    {
        const TSharedPtr<FJsonValue> V = Object.TryGetField(Field);
        if (!V) return true;
        if (V->Type != EJson::Boolean) return Fail(Field, TEXT("true or false"));
        Out = V->AsBool();
        return true;
    }
    TSharedPtr<FJsonObject> Child(const TCHAR* Field) const
    {
        const TSharedPtr<FJsonValue> V = Object.TryGetField(Field);
        if (!V || V->Type != EJson::Object)
        {
            Fail(Field, TEXT("object"));
            return nullptr;
        }
        return V->AsObject();
    }
};
/** A list of objects (absent: none), each read by Read(reader, index). */
template <typename FRead>
bool ReadList(const FJsonObject& Root, const TCHAR* Field, FString& Error, FRead&& Read)
{
    const TSharedPtr<FJsonValue> V = Root.TryGetField(Field);
    if (!V) return true;
    if (V->Type != EJson::Array)
    {
        Error = FString::Printf(TEXT("%s is no list"), Field);
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>& Items = V->AsArray();
    for (int32 I = 0; I < Items.Num(); ++I)
    {
        const FString What = FString::Printf(TEXT("%s[%d]"), Field, I);
        if (!Items[I] || Items[I]->Type != EJson::Object)
        {
            Error = What + TEXT(" is no object");
            return false;
        }
        if (!Read(FEntryReader{*Items[I]->AsObject(), What, Error})) return false;
    }
    return true;
}
/** An object present and not null (an absent or null "world" / "bundle" is none). */
TSharedPtr<FJsonObject> PresentObject(const FJsonObject& Root, const TCHAR* Field, bool& bBad)
{
    const TSharedPtr<FJsonValue> V = Root.TryGetField(Field);
    if (!V || V->Type == EJson::Null) return nullptr;
    if (V->Type != EJson::Object) bBad = true;
    return V->Type == EJson::Object ? V->AsObject() : nullptr;
}

bool ParseFormat35(const FJsonObject& Root, FUCPrepared& Out, FString& Error)
{
    if (!ReadList(Root, TEXT("environments"), Error, [&](const FEntryReader& R) {
            FUCPrepared::FEnvironmentEntry E;
            if (!R.String(TEXT("source"), E.Source) || !R.String(TEXT("level"), E.Level) || !R.String(TEXT("pack"), E.Pack) ||
                !R.String(TEXT("pack_digest"), E.PackDigest))
                return false;
            const TSharedPtr<FJsonObject> Presentation = R.Child(TEXT("presentation"));
            if (!Presentation) return false;
            const FEntryReader P{*Presentation, R.What + TEXT(".presentation"), Error};
            const TSharedPtr<FJsonObject> FromAuthored = P.Child(TEXT("level_from_authored"));
            if (!FromAuthored || !P.String(TEXT("rigs"), E.Rigs) || !P.String(TEXT("ship_bay"), E.ShipBay)) return false;
            const TSharedPtr<FJsonValue> T = FromAuthored->TryGetField(TEXT("translation_cm"));
            if (!T || T->Type != EJson::Array || T->AsArray().Num() != 3 ||
                T->AsArray().ContainsByPredicate([](const TSharedPtr<FJsonValue>& C) { return !C || C->Type != EJson::Number; }))
            {
                Error = R.What + TEXT(".presentation.level_from_authored.translation_cm is no list of three numbers");
                return false;
            }
            E.TranslationCm = FVector(T->AsArray()[0]->AsNumber(), T->AsArray()[1]->AsNumber(), T->AsArray()[2]->AsNumber());
            Out.Environments.Add(E);
            return true;
        }))
        return false;
    if (!ReadList(Root, TEXT("vehicles"), Error, [&](const FEntryReader& R) {
            FUCPrepared::FVehicleEntry V;
            if (!R.String(TEXT("record"), V.Record) || !R.String(TEXT("paint_key"), V.PaintKey) || !R.String(TEXT("level"), V.Level) ||
                !R.String(TEXT("pack"), V.Pack) || !R.String(TEXT("pack_digest"), V.PackDigest))
                return false;
            Out.Vehicles.Add(V);
            return true;
        }))
        return false;
    if (!ReadList(Root, TEXT("placements"), Error, [&](const FEntryReader& R) {
            FUCPrepared::FPlacementEntry P;
            if (!R.Index(TEXT("id"), P.Id) || !R.String(TEXT("vehicle"), P.Vehicle) || !R.Index(TEXT("vehicle_index"), P.VehicleIndex) ||
                !R.String(TEXT("landing_area"), P.LandingArea) || !R.String(TEXT("environment"), P.Environment) ||
                !R.Index(TEXT("environment_index"), P.EnvironmentIndex) || !R.String(TEXT("pad"), P.Pad) || !R.OptionalBool(TEXT("pilot"), P.bPilot))
                return false;
            Out.Placements.Add(P);
            return true;
        }))
        return false;
    bool bBad = false;
    if (const TSharedPtr<FJsonObject> World = PresentObject(Root, TEXT("world"), bBad))
    {
        const FEntryReader R{*World, TEXT("world"), Error};
        FUCPrepared::FWorldEntry W;
        if (!R.String(TEXT("route"), W.Route) || !R.String(TEXT("route_digest"), W.RouteDigest) || !R.String(TEXT("pack"), W.Pack) ||
            !R.String(TEXT("pack_digest"), W.PackDigest))
            return false;
        Out.World = W;
    }
    // WP-F8 §3.5: the actor pack (absent in a record from before it: read as none, refused by Problem).
    if (const TSharedPtr<FJsonObject> Actor = PresentObject(Root, TEXT("actor"), bBad))
    {
        const FEntryReader R{*Actor, TEXT("actor"), Error};
        FUCPrepared::FActorEntry A;
        if (!R.String(TEXT("pack"), A.Pack) || !R.String(TEXT("pack_digest"), A.PackDigest)) return false;
        Out.Actor = A;
    }
    if (const TSharedPtr<FJsonObject> Bundle = PresentObject(Root, TEXT("bundle"), bBad))
    {
        const FEntryReader R{*Bundle, TEXT("bundle"), Error};
        FUCPrepared::FBundleEntry B;
        if (!R.String(TEXT("pack"), B.Pack) || !R.String(TEXT("digest"), B.Digest)) return false;
        const TSharedPtr<FJsonValue> Inputs = Bundle->TryGetField(TEXT("inputs"));
        if (!Inputs || Inputs->Type != EJson::Array)
        {
            Error = TEXT("bundle.inputs is no list");
            return false;
        }
        for (const TSharedPtr<FJsonValue>& Input : Inputs->AsArray())
        {
            if (!Input || Input->Type != EJson::String)
            {
                Error = TEXT("bundle.inputs holds something other than a digest");
                return false;
            }
            B.Inputs.Add(Input->AsString());
        }
        Out.Bundle = B;
    }
    // WP-F8 §8 (note i29): the prepared start — its seat and mode, and the exit's feet and facing when recorded.
    if (const TSharedPtr<FJsonObject> Start = PresentObject(Root, TEXT("player_start"), bBad))
    {
        const FEntryReader R{*Start, TEXT("player_start"), Error};
        FUCPrepared::FPlayerStartEntry P;
        if (!R.Index(TEXT("vehicle_index"), P.VehicleIndex) || !R.String(TEXT("seat"), P.Seat) || !R.String(TEXT("mode"), P.Mode)) return false;
        const TSharedPtr<FJsonValue> Feet = Start->TryGetField(TEXT("feet_mm"));
        const TSharedPtr<FJsonValue> Facing = Start->TryGetField(TEXT("facing_udeg"));
        if (Feet.IsValid() != Facing.IsValid())
        {
            Error = TEXT("player_start has feet_mm without facing_udeg or the reverse");
            return false;
        }
        P.bExit = Feet.IsValid();
        if (P.bExit && (Feet->Type != EJson::Array || Feet->AsArray().Num() != 3 || Facing->Type != EJson::Number))
        {
            Error = TEXT("player_start has no feet_mm triple or facing_udeg");
            return false;
        }
        for (int32 K = 0; P.bExit && K < 3; ++K)
        {
            const TSharedPtr<FJsonValue>& C = Feet->AsArray()[K];
            if (!C || C->Type != EJson::Number || C->AsNumber() != FMath::RoundToDouble(C->AsNumber()) || FMath::Abs(C->AsNumber()) > 4194304.0)
            {
                Error = TEXT("player_start.feet_mm holds something other than whole millimetres within 2^22");
                return false;
            }
            P.FeetMm[K] = static_cast<int32>(C->AsNumber());
        }
        if (P.bExit)
        {
            P.FacingUdeg = static_cast<int64>(Facing->AsNumber());
            if (static_cast<double>(P.FacingUdeg) != Facing->AsNumber() || P.FacingUdeg < 0 || P.FacingUdeg >= 360000000)
            {
                Error = TEXT("player_start.facing_udeg is no whole µdeg in [0, 360°)");
                return false;
            }
        }
        Out.PlayerStart = P;
    }
    if (const TSharedPtr<FJsonObject> Terrain = PresentObject(Root, TEXT("terrain_level"), bBad))
    {
        const FEntryReader R{*Terrain, TEXT("terrain_level"), Error};
        FUCPrepared::FTerrainLevelEntry T;
        if (!R.String(TEXT("level"), T.Level) || !R.String(TEXT("mesh_digest"), T.MeshDigest)) return false;
        FString FrameError;
        if (!FUCScenario::ReadFrame(Terrain->TryGetField(TEXT("frame")), T.Frame, FrameError))
        {
            Error = TEXT("terrain_level.frame: ") + FrameError;
            return false;
        }
        Out.TerrainLevel = T;
    }
    if (bBad)
    {
        Error = TEXT("world, actor, bundle or terrain_level is no object");
        return false;
    }
    if (const TSharedPtr<FJsonValue> Digests = Root.TryGetField(TEXT("level_digests")))
    {
        if (Digests->Type != EJson::Object)
        {
            Error = TEXT("level_digests is no object");
            return false;
        }
        for (const auto& [SharedLevel, Value] : Digests->AsObject()->Values)
        {
            const FString Level(SharedLevel);
            if (!Value || Value->Type != EJson::String)
            {
                Error = FString::Printf(TEXT("level_digests[%s] is no string"), *Level);
                return false;
            }
            Out.LevelDigests.Add(Level, Value->AsString());
        }
    }
    if (const TSharedPtr<FJsonValue> Provenance = Root.TryGetField(TEXT("provenance")))
    {
        if (Provenance->Type != EJson::Object)
        {
            Error = TEXT("provenance is no object");
            return false;
        }
        const FEntryReader R{*Provenance->AsObject(), TEXT("provenance"), Error};
        if (!R.String(TEXT("archive"), Out.ProvenanceArchive) || !R.String(TEXT("writer"), Out.ProvenanceWriter) ||
            !R.Index(TEXT("stamp_format"), Out.ProvenanceStampFormat))
            return false;
    }
    return true;
}

void WriteFormat35(const FUCPrepared& In, FJsonObject& Root)
{
    TArray<TSharedPtr<FJsonValue>> Environments;
    for (const FUCPrepared::FEnvironmentEntry& E : In.Environments)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("source"), E.Source);
        O->SetStringField(TEXT("level"), E.Level);
        O->SetStringField(TEXT("pack"), E.Pack);
        O->SetStringField(TEXT("pack_digest"), E.PackDigest);
        const TSharedRef<FJsonObject> FromAuthored = MakeShared<FJsonObject>();
        TArray<TSharedPtr<FJsonValue>> Translation;
        for (int32 Axis = 0; Axis < 3; ++Axis) Translation.Add(MakeShared<FJsonValueNumber>(E.TranslationCm[Axis]));
        FromAuthored->SetArrayField(TEXT("translation_cm"), Translation);
        const TSharedRef<FJsonObject> Presentation = MakeShared<FJsonObject>();
        Presentation->SetObjectField(TEXT("level_from_authored"), FromAuthored);
        Presentation->SetStringField(TEXT("rigs"), E.Rigs);
        Presentation->SetStringField(TEXT("ship_bay"), E.ShipBay);
        O->SetObjectField(TEXT("presentation"), Presentation);
        Environments.Add(MakeShared<FJsonValueObject>(O));
    }
    Root.SetArrayField(TEXT("environments"), Environments);
    TArray<TSharedPtr<FJsonValue>> Vehicles;
    for (const FUCPrepared::FVehicleEntry& V : In.Vehicles)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("record"), V.Record);
        O->SetStringField(TEXT("paint_key"), V.PaintKey);
        O->SetStringField(TEXT("level"), V.Level);
        O->SetStringField(TEXT("pack"), V.Pack);
        O->SetStringField(TEXT("pack_digest"), V.PackDigest);
        Vehicles.Add(MakeShared<FJsonValueObject>(O));
    }
    Root.SetArrayField(TEXT("vehicles"), Vehicles);
    if (In.World)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("route"), In.World->Route);
        O->SetStringField(TEXT("route_digest"), In.World->RouteDigest);
        O->SetStringField(TEXT("pack"), In.World->Pack);
        O->SetStringField(TEXT("pack_digest"), In.World->PackDigest);
        Root.SetObjectField(TEXT("world"), O);
    }
    if (In.Actor)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("pack"), In.Actor->Pack);
        O->SetStringField(TEXT("pack_digest"), In.Actor->PackDigest);
        Root.SetObjectField(TEXT("actor"), O);
    }
    if (In.Bundle)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("pack"), In.Bundle->Pack);
        O->SetStringField(TEXT("digest"), In.Bundle->Digest);
        TArray<TSharedPtr<FJsonValue>> Inputs;
        for (const FString& Input : In.Bundle->Inputs) Inputs.Add(MakeShared<FJsonValueString>(Input));
        O->SetArrayField(TEXT("inputs"), Inputs);
        Root.SetObjectField(TEXT("bundle"), O);
    }
    if (In.PlayerStart)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetNumberField(TEXT("vehicle_index"), In.PlayerStart->VehicleIndex);
        O->SetStringField(TEXT("seat"), In.PlayerStart->Seat);
        O->SetStringField(TEXT("mode"), In.PlayerStart->Mode);
        if (In.PlayerStart->bExit)
        {
            TArray<TSharedPtr<FJsonValue>> Feet;
            for (int32 K = 0; K < 3; ++K) Feet.Add(MakeShared<FJsonValueNumber>(In.PlayerStart->FeetMm[K]));
            O->SetArrayField(TEXT("feet_mm"), Feet);
            O->SetNumberField(TEXT("facing_udeg"), static_cast<double>(In.PlayerStart->FacingUdeg));
        }
        Root.SetObjectField(TEXT("player_start"), O);
    }
    if (In.TerrainLevel)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("level"), In.TerrainLevel->Level);
        TArray<TSharedPtr<FJsonValue>> Frame;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FUCScenario::FrameJson(In.TerrainLevel->Frame)), Frame);
        O->SetArrayField(TEXT("frame"), Frame);
        O->SetStringField(TEXT("mesh_digest"), In.TerrainLevel->MeshDigest);
        Root.SetObjectField(TEXT("terrain_level"), O);
    }
    TArray<TSharedPtr<FJsonValue>> Placements;
    for (const FUCPrepared::FPlacementEntry& P : In.Placements)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetNumberField(TEXT("id"), P.Id);
        O->SetStringField(TEXT("vehicle"), P.Vehicle);
        O->SetNumberField(TEXT("vehicle_index"), P.VehicleIndex);
        O->SetStringField(TEXT("landing_area"), P.LandingArea);
        O->SetStringField(TEXT("environment"), P.Environment);
        O->SetNumberField(TEXT("environment_index"), P.EnvironmentIndex);
        O->SetStringField(TEXT("pad"), P.Pad);
        O->SetBoolField(TEXT("pilot"), P.bPilot);
        Placements.Add(MakeShared<FJsonValueObject>(O));
    }
    Root.SetArrayField(TEXT("placements"), Placements);
    const TSharedRef<FJsonObject> Digests = MakeShared<FJsonObject>();
    for (const FString& Level : In.NamedLevels())
        if (const FString* Digest = In.LevelDigests.Find(Level)) Digests->SetStringField(Level, *Digest);
    for (const auto& [Level, Digest] : In.LevelDigests)
        if (!Digests->HasField(Level)) Digests->SetStringField(Level, Digest); // kept as recorded, also a key no level names
    Root.SetObjectField(TEXT("level_digests"), Digests);
    const TSharedRef<FJsonObject> Provenance = MakeShared<FJsonObject>();
    Provenance->SetStringField(TEXT("archive"), In.ProvenanceArchive);
    Provenance->SetStringField(TEXT("writer"), In.ProvenanceWriter);
    Provenance->SetNumberField(TEXT("stamp_format"), In.ProvenanceStampFormat);
    Root.SetObjectField(TEXT("provenance"), Provenance);
}
} // namespace

bool FUCPrepared::Parse(const FString& Json, FUCPrepared& Out, FString& Error)
{
    Out = FUCPrepared();
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root)
    {
        Error = TEXT("invalid JSON");
        return false;
    }
    double Format = 0;
    Root->TryGetNumberField(TEXT("format"), Format);
    Out.Format = int32(Format);
    Out.Scenario = Str(Root, TEXT("scenario"));
    Root->TryGetStringField(TEXT("definition"), Out.Definition); // as written: compared with the file byte for byte
    Root->TryGetStringField(TEXT("cargo_definition"), Out.CargoDefinition);
    Out.EnvironmentLevel = Str(Root, TEXT("environment_level"));
    Out.VehicleLevel = Str(Root, TEXT("vehicle_level"));
    Out.PlayerLevel = Str(Root, TEXT("player_level"));
    Out.TraversalClips = Str(Root, TEXT("traversal_clips"));
    const TSharedPtr<FJsonObject>* Cargo = nullptr;
    if (Root->TryGetObjectField(TEXT("cargo_levels"), Cargo))
        for (const auto& [Entity, Value] : (*Cargo)->Values)
            if (FString Level; Value && Value->TryGetString(Level)) Out.CargoLevels.Add(FString(Entity), Level);
    const TSharedPtr<FJsonObject>* Obstacles = nullptr;
    if (Root->TryGetObjectField(TEXT("obstacle_levels"), Obstacles))
        for (const auto& [Entity, Value] : (*Obstacles)->Values)
            if (FString Level; Value && Value->TryGetString(Level)) Out.ObstacleLevels.Add(FString(Entity), Level);
    Root->TryGetStringField(TEXT("music_catalogue"), Out.MusicCatalogueJson);
    const TSharedPtr<FJsonObject>* Waves = nullptr;
    if (Root->TryGetObjectField(TEXT("music_waves"), Waves))
        for (const auto& [Cue, Value] : (*Waves)->Values)
            if (FString Wave; Value && Value->TryGetString(Wave)) Out.MusicWaves.Add(FString(Cue), Wave);
    const TSharedPtr<FJsonObject>* WaveIds = nullptr;
    if (Root->TryGetObjectField(TEXT("music_wave_ids"), WaveIds))
        for (const auto& [Cue, Value] : (*WaveIds)->Values)
            if (FString SaveId; Value && Value->TryGetString(SaveId)) Out.MusicWaveIds.Add(FString(Cue), SaveId);
    Root->TryGetStringField(TEXT("tractor_record"), Out.TractorRecordJson);
    Root->TryGetStringField(TEXT("cargo_fx"), Out.CargoFxJson);
    Out.VehiclePackDigest = Str(Root, TEXT("vehicle_pack_digest"));
    Out.EnvironmentPackDigest = Str(Root, TEXT("environment_pack_digest"));
    Out.Archive = Str(Root, TEXT("archive"));
    Out.PreparedAt = Str(Root, TEXT("prepared_at"));
    if (Out.Scenario.IsEmpty() || Out.Definition.IsEmpty() || Out.VehicleLevel.IsEmpty())
    {
        Error = TEXT("not a prepared-scenario record (no scenario, definition or vehicle level)");
        return false;
    }
    if (!ParseFormat35(*Root, Out, Error))
    {
        Error = TEXT("the record's format-35 fields do not read: ") + Error;
        return false;
    }
    return true;
}

FString FUCPrepared::ToJson() const
{
    const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("format"), Format);
    Root->SetStringField(TEXT("scenario"), Scenario);
    Root->SetStringField(TEXT("environment_level"), EnvironmentLevel);
    Root->SetStringField(TEXT("vehicle_level"), VehicleLevel);
    Root->SetStringField(TEXT("player_level"), PlayerLevel);
    Root->SetStringField(TEXT("traversal_clips"), TraversalClips);
    const TSharedRef<FJsonObject> Cargo = MakeShared<FJsonObject>();
    for (const auto& [Entity, Level] : CargoLevels) Cargo->SetStringField(Entity, Level);
    Root->SetObjectField(TEXT("cargo_levels"), Cargo);
    const TSharedRef<FJsonObject> Obstacles = MakeShared<FJsonObject>();
    for (const auto& [Entity, Level] : ObstacleLevels) Obstacles->SetStringField(Entity, Level);
    Root->SetObjectField(TEXT("obstacle_levels"), Obstacles);
    Root->SetStringField(TEXT("music_catalogue"), MusicCatalogueJson);
    const TSharedRef<FJsonObject> Waves = MakeShared<FJsonObject>();
    for (const auto& [Cue, Wave] : MusicWaves) Waves->SetStringField(Cue, Wave);
    Root->SetObjectField(TEXT("music_waves"), Waves);
    const TSharedRef<FJsonObject> WaveIds = MakeShared<FJsonObject>();
    for (const auto& [Cue, SaveId] : MusicWaveIds) WaveIds->SetStringField(Cue, SaveId);
    Root->SetObjectField(TEXT("music_wave_ids"), WaveIds);
    Root->SetStringField(TEXT("tractor_record"), TractorRecordJson);
    Root->SetStringField(TEXT("cargo_fx"), CargoFxJson);
    Root->SetStringField(TEXT("vehicle_pack_digest"), VehiclePackDigest);
    Root->SetStringField(TEXT("environment_pack_digest"), EnvironmentPackDigest);
    Root->SetStringField(TEXT("archive"), Archive);
    Root->SetStringField(TEXT("prepared_at"), PreparedAt);
    Root->SetStringField(TEXT("definition"), Definition);
    Root->SetStringField(TEXT("cargo_definition"), CargoDefinition);
    WriteFormat35(*this, *Root);
    FString Out;
    const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
    FJsonSerializer::Serialize(Root, Writer);
    return Out;
}

bool FUCPrepared::Load(const FString& Id, FUCPrepared& Out, FString& Error)
{
    return LoadFrom(Id, File(Id), Out, Error);
}

bool FUCPrepared::LoadFrom(const FString& Id, const FString& RecordFile, FUCPrepared& Out, FString& Error)
{
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *RecordFile))
    {
        Error = FString::Printf(TEXT("scenario %s is not prepared (no %s): run %s"), *Id, *RecordFile, *PrepareCommand(Id));
        return false;
    }
    if (!Parse(Json, Out, Error))
    {
        Error = FString::Printf(TEXT("%s: %s: run %s"), *RecordFile, *Error, *PrepareCommand(Id));
        return false;
    }
    // WP-F10 §3: the record must be this scenario's (a record copied from another scenario, even with an identical
    // definition, is refused before any path in it is checked).
    if (!Out.Scenario.Equals(Id, ESearchCase::CaseSensitive))
    {
        Error = FString::Printf(TEXT("%s is the record of scenario %s, not %s: run %s"), *RecordFile, *Out.Scenario, *Id, *PrepareCommand(Id));
        return false;
    }
    return true;
}

bool FUCPrepared::Save(FString& Error) const
{
    if (!FFileHelper::SaveStringToFile(ToJson(), *File(Scenario), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Error = TEXT("cannot write ") + File(Scenario);
        return false;
    }
    return true;
}

FString FUCPrepared::Problem(const FUCScenario* Source, TFunctionRef<bool(const FString& Level)> LevelCurrent) const
{
    return Problem(Source, LevelCurrent, [](const FString&, bool) { return true; });
}
FString FUCPrepared::Problem(const FUCScenario* Source, TFunctionRef<bool(const FString& Level)> LevelCurrent,
                             TFunctionRef<bool(const FString& Ship, bool bFleetShip)> HasGarageDetails) const
{
    const FString Fix = TEXT(": run ") + PrepareCommand(Scenario);
    if (Format != RecordFormat)
        return FString::Printf(TEXT("scenario %s was prepared with format %d, the game reads %d%s"), *Scenario, Format, RecordFormat, *Fix);
    // WP-F10 §3/§4, the shallow check: every list exactly what the record's definition copy requires (so it holds without
    // Config), its paths those its place determines, the singular fields its start environment's and pilot ship's.
    FUCScenario Defined;
    {
        FString DefinitionError;
        if (!FUCScenario::Parse(Scenario, Definition, CargoDefinition, Defined, DefinitionError))
            return FString::Printf(TEXT("scenario %s: the prepared definition does not read (%s)%s"), *Scenario, *DefinitionError, *Fix);
    }
    auto Bad = [&](const FString& Why) { return FString::Printf(TEXT("scenario %s: the record %s%s"), *Scenario, *Why, *Fix); };
    if (Environments.Num() != Defined.Environments.Num())
        return Bad(FString::Printf(TEXT("lists %d environments, its definition %d"), Environments.Num(), Defined.Environments.Num()));
    for (int32 I = 0; I < Environments.Num(); ++I)
    {
        const FEnvironmentEntry& E = Environments[I];
        if (!E.Source.Equals(Defined.Environments[I], ESearchCase::CaseSensitive))
            return Bad(FString::Printf(TEXT("lists the environment %s at %d, its definition %s"), *E.Source, I, *Defined.Environments[I]));
        if (E.Level != USCViewerSubsystem::EnvironmentLevelPath(E.Source))
            return Bad(FString::Printf(TEXT("names %s for the environment %s, not its level %s"), *E.Level, *E.Source,
                                       *USCViewerSubsystem::EnvironmentLevelPath(E.Source)));
        if (!E.Pack.Equals(EnvironmentPackPath(Scenario, I), ESearchCase::CaseSensitive))
            return Bad(FString::Printf(TEXT("names the pack %s for environments[%d], not %s"), *E.Pack, I, *EnvironmentPackPath(Scenario, I)));
        if (!IsDigest(E.PackDigest)) return Bad(FString::Printf(TEXT("has no pack digest for environments[%d]"), I));
    }
    const TArray<FString> Classes = Defined.VehicleClasses();
    if (Vehicles.Num() != Classes.Num())
        return Bad(FString::Printf(TEXT("lists %d vehicles, its definition %d"), Vehicles.Num(), Classes.Num()));
    for (int32 I = 0; I < Vehicles.Num(); ++I)
    {
        const FVehicleEntry& V = Vehicles[I];
        if (V.Record.IsEmpty() || !V.Record.Equals(Classes[I], ESearchCase::IgnoreCase))
            return Bad(FString::Printf(TEXT("lists the vehicle %s at %d, its definition %s"), *V.Record, I, *Classes[I]));
        // The scenario's skin for its own vehicle (the default paint: no key), the default paint for every other class.
        if (V.PaintKey.IsEmpty() != (I > 0 || Defined.HasDefaultSkin()))
            return Bad(FString::Printf(TEXT("gives the vehicle %s the paint key \"%s\", not the one its skin \"%s\" resolves to"), *V.Record, *V.PaintKey,
                                       I > 0 ? TEXT("default") : *Defined.Skin));
        if (V.Level != VehicleLevelPath(V.Record, V.PaintKey))
            return Bad(FString::Printf(TEXT("names %s for the vehicle %s with paint key \"%s\", not its level %s"), *V.Level, *V.Record, *V.PaintKey,
                                       *VehicleLevelPath(V.Record, V.PaintKey)));
        if (!V.Pack.Equals(VehiclePackPath(Scenario, I), ESearchCase::CaseSensitive))
            return Bad(FString::Printf(TEXT("names the pack %s for vehicles[%d], not %s"), *V.Pack, I, *VehiclePackPath(Scenario, I)));
        if (!IsDigest(V.PackDigest)) return Bad(FString::Printf(TEXT("has no pack digest for vehicles[%d]"), I));
    }
    // A world exactly when the definition names one (WP-F8 §3.5 amends WP-F10 §3: the bundle no longer goes with it).
    const bool bWorld = !Defined.World.IsEmpty();
    if (World.IsSet() != bWorld)
        return Bad(bWorld ? TEXT("has no world, though its definition names one") : TEXT("has a world its definition does not name"));
    if (bWorld)
    {
        if (!World->Route.Equals(Defined.World, ESearchCase::CaseSensitive))
            return Bad(FString::Printf(TEXT("names the route %s, its definition %s"), *World->Route, *Defined.World));
        if (!World->Pack.Equals(WorldPackPath(Scenario), ESearchCase::CaseSensitive))
            return Bad(FString::Printf(TEXT("names the world pack %s, not %s"), *World->Pack, *WorldPackPath(Scenario)));
        if (!IsDigest(World->PackDigest) || !IsDigest(World->RouteDigest)) return Bad(TEXT("has no world pack or route digest"));
    }
    // Placements are the route's landing areas: none without a world (the definition refuses them too; scenario-verify
    // checks them against the world section only when there is one).
    if (!bWorld && !Placements.IsEmpty()) return Bad(FString::Printf(TEXT("lists %d placements without a world"), Placements.Num()));
    // WP-F8 §3.5: the actor pack and a bundle in every record, worldless ones included.
    if (!Actor) return Bad(TEXT("has no actor pack (every record has one, WP-F8 §3.5)"));
    if (!Actor->Pack.Equals(ActorPackPath(Scenario), ESearchCase::CaseSensitive))
        return Bad(FString::Printf(TEXT("names the actor pack %s, not %s"), *Actor->Pack, *ActorPackPath(Scenario)));
    if (!IsDigest(Actor->PackDigest)) return Bad(TEXT("has no actor pack digest"));
    if (!Bundle) return Bad(TEXT("has no bundle (every record has one, WP-F8 §3.5)"));
    if (!Bundle->Pack.Equals(BundlePackPath(Scenario), ESearchCase::CaseSensitive))
        return Bad(FString::Printf(TEXT("names the bundle %s, not %s"), *Bundle->Pack, *BundlePackPath(Scenario)));
    if (!IsDigest(Bundle->Digest)) return Bad(TEXT("has no bundle digest"));
    // The bundle's inputs: the world pack (when there is one), each environment pack, each vehicle pack, the actor pack, in
    // that order (BundleInputs, the rule the prep step merges by).
    if (Bundle->Inputs != BundleInputs())
        return Bad(bWorld ? TEXT("merges other inputs than its world, environment, vehicle and actor packs, in order")
                          : TEXT("merges other inputs than its environment, vehicle and actor packs, in order"));
    // WP-F8 §8 (note i29), the shallow record check: player_start exactly when the definition names start_seat, on the primary
    // vehicle, its seat and mode the definition's, the exit's feet and facing exactly for a standing start or an exit witness
    // (identities only; the deep check re-derives them through scenario-verify).
    if (PlayerStart.IsSet() != !Defined.StartSeat.IsEmpty())
        return Bad(Defined.StartSeat.IsEmpty() ? TEXT("has a player_start, though its definition names no player.start_seat")
                                               : TEXT("has no player_start, though its definition names player.start_seat"));
    if (PlayerStart)
    {
        if (PlayerStart->VehicleIndex != 0)
            return Bad(FString::Printf(TEXT("starts the player on vehicles[%d], not the primary vehicle"), PlayerStart->VehicleIndex));
        if (!PlayerStart->Seat.Equals(Defined.StartSeat, ESearchCase::CaseSensitive))
            return Bad(FString::Printf(TEXT("starts the player at seat %s, its definition at %s"), *PlayerStart->Seat, *Defined.StartSeat));
        if (!PlayerStart->Mode.Equals(Defined.StartMode, ESearchCase::CaseSensitive))
            return Bad(FString::Printf(TEXT("starts the player %s, its definition %s"), *PlayerStart->Mode, *Defined.StartMode));
        const bool bDerives = Defined.StartMode == TEXT("standing") || Defined.bExitWitness;
        if (PlayerStart->bExit != bDerives)
            return Bad(bDerives ? TEXT("has no exit feet and facing in player_start, though its start derives them")
                                : TEXT("has exit feet and facing in player_start, though a seated start without exit_witness derives none"));
    }
    // The terrain level (PR 2): exactly with "terrain_mesh", for its frame, at the level its frame and window determine.
    if (TerrainLevel.IsSet() != Defined.TerrainMesh.IsSet())
        return Bad(Defined.TerrainMesh ? TEXT("has no terrain_level, though its definition names a terrain_mesh")
                                       : TEXT("has a terrain_level its definition does not name"));
    if (TerrainLevel)
    {
        if (TerrainLevel->Frame != Defined.TerrainMesh->Frame)
            return Bad(FString::Printf(TEXT("names the terrain frame %s, its definition %s"), *FUCScenario::FrameId(TerrainLevel->Frame),
                                       *FUCScenario::FrameId(Defined.TerrainMesh->Frame)));
        const FString Want = TerrainLevelPath(Scenario, Defined.TerrainMesh->Frame, Defined.TerrainMesh->Texels);
        if (TerrainLevel->Level != Want) return Bad(FString::Printf(TEXT("names the terrain level %s, not %s"), *TerrainLevel->Level, *Want));
        if (!IsDigest(TerrainLevel->MeshDigest)) return Bad(TEXT("has no terrain mesh digest"));
    }
    if (Placements.Num() != Defined.Placements.Num())
        return Bad(FString::Printf(TEXT("lists %d placements, its definition %d"), Placements.Num(), Defined.Placements.Num()));
    for (int32 I = 0; I < Placements.Num(); ++I)
    {
        const FPlacementEntry& P = Placements[I];
        const FUCScenario::FPlacement& D = Defined.Placements[I];
        const FString What = FString::Printf(TEXT("placements[%d]"), I);
        if (P.Id != I) return Bad(FString::Printf(TEXT("numbers %s %d"), *What, P.Id));
        if (!P.Vehicle.Equals(D.Vehicle, ESearchCase::IgnoreCase) || !P.LandingArea.Equals(D.LandingArea, ESearchCase::IgnoreCase) || P.bPilot != D.bPilot)
            return Bad(FString::Printf(TEXT("places %s on %s%s, its definition %s on %s%s"), *P.Vehicle, *P.LandingArea, P.bPilot ? TEXT(" (pilot)") : TEXT(""),
                                       *D.Vehicle, *D.LandingArea, D.bPilot ? TEXT(" (pilot)") : TEXT("")));
        if (!Vehicles.IsValidIndex(P.VehicleIndex) || !Vehicles[P.VehicleIndex].Record.Equals(P.Vehicle, ESearchCase::IgnoreCase))
            return Bad(FString::Printf(TEXT("gives %s the vehicle_index %d, which is not its vehicle %s"), *What, P.VehicleIndex, *P.Vehicle));
        if (!Environments.IsValidIndex(P.EnvironmentIndex) || !FUCScenario::SameContainer(Environments[P.EnvironmentIndex].Source, P.Environment))
            return Bad(FString::Printf(TEXT("gives %s the environment_index %d, which is not its environment %s"), *What, P.EnvironmentIndex, *P.Environment));
        if (P.bPilot && P.EnvironmentIndex != Defined.StartEnvironment)
            return Bad(FString::Printf(TEXT("puts the pilot's %s in environments[%d], not the start environment %d"), *What, P.EnvironmentIndex,
                                       Defined.StartEnvironment));
        if (!P.Pad.EndsWith(TEXT("/") + P.LandingArea, ESearchCase::IgnoreCase) || P.Pad.Len() <= P.LandingArea.Len() + 1)
            return Bad(FString::Printf(TEXT("gives %s the pad %s, which is not <mount>/%s"), *What, *P.Pad, *P.LandingArea));
    }
    // The singular fields: the start environment's entry (none without environments) and the pilot ship's (the scenario's
    // vehicle, vehicles[0]).
    const FEnvironmentEntry* Start = Environments.IsValidIndex(Defined.StartEnvironment) ? &Environments[Defined.StartEnvironment] : nullptr;
    if (EnvironmentLevel != (Start ? Start->Level : FString()))
        return Bad(FString::Printf(TEXT("names the environment level %s, not its start environment's %s"),
                                   EnvironmentLevel.IsEmpty() ? TEXT("(none)") : *EnvironmentLevel, Start ? *Start->Level : TEXT("(none)")));
    if (EnvironmentPackDigest != (Start ? Start->PackDigest : FString()))
        return Bad(TEXT("names another environment pack digest than its start environment's"));
    if (VehicleLevel != Vehicles[0].Level)
        return Bad(FString::Printf(TEXT("names the vehicle level %s, not its pilot ship's %s"), *VehicleLevel, *Vehicles[0].Level));
    if (VehiclePackDigest != Vehicles[0].PackDigest) return Bad(TEXT("names another vehicle pack digest than its pilot ship's"));
    // The player body the definition names (another scenario's body, with its own valid digest, cannot stand in), and the
    // traversal clips read for that body, the pilot ship and the start environment.
    if (PlayerLevel != Defined.PlayerLevel())
        return FString::Printf(TEXT("scenario %s: the prepared player body level %s is not its definition's %s%s"), *Scenario,
                               PlayerLevel.IsEmpty() ? TEXT("(none named)") : *PlayerLevel, *Defined.PlayerLevel(), *Fix);
    if (const FString Clips = USCViewerSubsystem::TraversalClipsPath(PlayerLevel, VehicleLevel, EnvironmentLevel); TraversalClips != Clips)
        return FString::Printf(TEXT("scenario %s: the prepared traversal clips %s are not those of its body, ship and environment (%s)%s"), *Scenario,
                               TraversalClips.IsEmpty() ? TEXT("(none named)") : *TraversalClips, *Clips, *Fix);
    if (ProvenanceStampFormat != StampFormat || ProvenanceArchive.IsEmpty() || ProvenanceWriter.IsEmpty())
        return Bad(FString::Printf(TEXT("has no provenance in stamp format %d (archive, writer)"), StampFormat));

    for (const FEnvironmentEntry& E : Environments)
        if (!LevelCurrent(E.Level))
            return FString::Printf(TEXT("scenario %s: the prepared environment level %s is missing or not finished%s"), *Scenario, *E.Level, *Fix);
    for (const FVehicleEntry& V : Vehicles)
        if (!LevelCurrent(V.Level))
            return FString::Printf(TEXT("scenario %s: the prepared vehicle level %s is missing or not finished%s"), *Scenario, *V.Level, *Fix);
    if (!LevelCurrent(VehicleLevel))
        return FString::Printf(TEXT("scenario %s: the prepared vehicle level %s is missing or not finished%s"), *Scenario, *VehicleLevel, *Fix);
    if (!EnvironmentLevel.IsEmpty() && !LevelCurrent(EnvironmentLevel))
        return FString::Printf(TEXT("scenario %s: the prepared environment level %s is missing or not finished%s"), *Scenario, *EnvironmentLevel, *Fix);
    if (PlayerLevel.IsEmpty() || !LevelCurrent(PlayerLevel))
        return FString::Printf(TEXT("scenario %s: the prepared player body level %s is missing or not finished%s"), *Scenario,
                               PlayerLevel.IsEmpty() ? TEXT("(none named)") : *PlayerLevel, *Fix);
    if (TerrainLevel && !LevelCurrent(TerrainLevel->Level))
        return FString::Printf(TEXT("scenario %s: the prepared terrain level %s is missing or not finished%s"), *Scenario, *TerrainLevel->Level, *Fix);
    // Every box entity of the prepared cargo setup has its level (a record missing one would send those boxes to the archive).
    if (!CargoDefinition.IsEmpty())
    {
        FSCCargoScenario Cargo;
        FString CargoError;
        if (!FSCCargoScenario::Parse(CargoDefinition, Cargo, CargoError))
            return FString::Printf(TEXT("scenario %s: the prepared cargo setup does not read (%s)%s"), *Scenario, *CargoError, *Fix);
        const TArray<FString> Entities = Cargo.Entities();
        for (const FString& Entity : Entities)
            if (CargoLevels.FindRef(Entity) != CargoLevelPath(Entity))
                return FString::Printf(TEXT("scenario %s: the cargo box %s has no prepared level in the record%s"), *Scenario, *Entity, *Fix);
        // And nothing else: a mapping the setup does not name would serve a live spawn of that entity another box.
        for (const auto& [Entity, Level] : CargoLevels)
            if (!Entities.Contains(Entity))
                return FString::Printf(TEXT("scenario %s: the record maps a cargo box %s its setup does not name%s"), *Scenario, *Entity, *Fix);
        // Every obstacle entity has its level (WP-O1-4b-3c; a record from before has none: prepare again).
        for (const FSCCargoScenario::FObstacle& O : Cargo.Obstacles)
            if (ObstacleLevels.FindRef(O.Entity) != USCViewerSubsystem::ShipLevelPath(O.Entity))
                return FString::Printf(TEXT("scenario %s: the obstacle %s has no prepared level in the record%s"), *Scenario, *O.Entity, *Fix);
        // And nothing else (packaging would cook it).
        for (const auto& [Entity, Level] : ObstacleLevels)
            if (!Cargo.Obstacles.ContainsByPredicate([&](const FSCCargoScenario::FObstacle& O) { return O.Entity == Entity; }))
                return FString::Printf(TEXT("scenario %s: the record maps an obstacle %s its setup does not name%s"), *Scenario, *Entity, *Fix);
        // The drones' lift: the tractor record its setup names, which has to apply (its values have no other source).
        if (!Cargo.Drone.ApplyTractorRecord(TractorRecordJson, CargoError))
            return FString::Printf(TEXT("scenario %s: %s%s"), *Scenario, *CargoError, *Fix);
    }
    else if (!CargoLevels.IsEmpty() || !ObstacleLevels.IsEmpty() || !TractorRecordJson.IsEmpty())
    {
        return FString::Printf(TEXT("scenario %s: the record maps cargo boxes or obstacles, or has a tractor record, without a cargo setup%s"), *Scenario, *Fix);
    }
    for (const auto& [Entity, Level] : CargoLevels)
        if (!LevelCurrent(Level))
            return FString::Printf(TEXT("scenario %s: the prepared cargo box level %s (%s) is missing or not finished%s"), *Scenario, *Level, *Entity, *Fix);
    for (const auto& [Entity, Level] : ObstacleLevels)
        if (!LevelCurrent(Level))
            return FString::Printf(TEXT("scenario %s: the prepared obstacle level %s (%s) is missing or not finished%s"), *Scenario, *Level, *Entity, *Fix);
    // The scenario's music (WP-O1-4b-3c): named in the definition, its cue saved (a record from before has none). And its
    // ships' Garage details in the shared table (the vehicle's, the obstacles').
    {
        const bool bMusic = !Defined.Music.IsEmpty();
        // The vehicle's row a fleet ship's (another scenario's obstacle row for it would leave it out of the Garage).
        if (!HasGarageDetails(Defined.Vehicle, true))
            return FString::Printf(TEXT("scenario %s: the Garage details of %s are not prepared%s"), *Scenario, *Defined.Vehicle, *Fix);
        for (const auto& [Entity, Level] : ObstacleLevels)
            if (!HasGarageDetails(Entity, false))
                return FString::Printf(TEXT("scenario %s: the Garage details of %s are not prepared%s"), *Scenario, *Entity, *Fix);
        // Its cue, as the run resolves it in the kept catalogue, with the wave the prep step saves for it.
        const FString Named = bMusic ? ResolveMusicCue(MusicCatalogueJson, Defined.Music) : FString();
        if (bMusic && (Named.IsEmpty() || MusicWaves.FindRef(Named) != MusicWavePath(Named)))
            return FString::Printf(TEXT("scenario %s: its music %s is not prepared in the record%s"), *Scenario, *Defined.Music, *Fix);
        for (const auto& [Cue, Wave] : MusicWaves)
            if (Wave != MusicWavePath(Cue) || ResolveMusicCue(MusicCatalogueJson, Cue) != Cue)
                return FString::Printf(TEXT("scenario %s: the record maps the music %s to %s, not its own prepared cue%s"), *Scenario, *Cue, *Wave, *Fix);
        // The wave this prep saved (its save id), not one another scenario's prep saved again since (a packaged game has no
        // stamps: the packaging checked it).
        if (!FPlatformProperties::RequiresCookedData())
            for (const auto& [Cue, Wave] : MusicWaves)
                if (const FString Saved = LevelId(Wave); !Saved.IsEmpty() && Saved != MusicWaveIds.FindRef(Cue))
                    return FString::Printf(TEXT("scenario %s: the music %s was saved again since it was prepared%s"), *Scenario, *Cue, *Fix);
        for (const auto& [Cue, Wave] : MusicWaves)
            if (!LevelCurrent(Wave))
                return FString::Printf(TEXT("scenario %s: the prepared music %s (%s) is missing or not finished%s"), *Scenario, *Wave, *Cue, *Fix);
    }
    // A digest for exactly the levels the record names (its deep check recomputes them; packaging cooks these).
    {
        const TArray<FString> Named = NamedLevels();
        for (const FString& Level : Named)
            if (!IsDigest(LevelDigests.FindRef(Level)))
                return Bad(FString::Printf(TEXT("has no level digest for %s"), *Level));
        for (const auto& [Level, Digest] : LevelDigests)
            if (!Named.Contains(Level))
                return Bad(FString::Printf(TEXT("has a level digest for %s, which it does not name"), *Level));
    }
    if (TraversalClips.IsEmpty() || !LevelCurrent(TraversalClips))
        return FString::Printf(TEXT("scenario %s: the prepared traversal clips %s are missing or not finished%s"), *Scenario,
                               TraversalClips.IsEmpty() ? TEXT("(none named)") : *TraversalClips, *Fix);
    // Character for character (FString's == ignores case), line ends aside: any edit since prep makes the record stale.
    if (Source && !Comparable(Source->Json).Equals(Comparable(Definition), ESearchCase::CaseSensitive))
        return FString::Printf(TEXT("scenario %s changed since it was prepared%s"), *Scenario, *Fix);
    if (Source && !Comparable(Source->CargoJson).Equals(Comparable(CargoDefinition), ESearchCase::CaseSensitive))
        return FString::Printf(TEXT("the cargo setup of scenario %s changed since it was prepared%s"), *Scenario, *Fix);
    return FString();
}
FString FUCPrepared::Problem(const FUCScenario* Source) const
{
    // The traversal clips also follow the levels they were read from (a packaged game has no stamps: packaging checks it).
    TMap<FString, FSCGarageShipDetails> Details;
    USCGarageSubsystem::LoadPreparedDetails(Details);
    return Problem(
        Source,
        [this](const FString& Level) {
            if (!IsLevelCurrent(Level)) return false;
            if (Level != TraversalClips || FPlatformProperties::RequiresCookedData()) return true;
            const FString Sources = TraversalSources();
            return !Sources.IsEmpty() && RecordedSources(Level) == Sources;
        },
        [&Details](const FString& Ship, bool bFleetShip) {
            const FSCGarageShipDetails* Row = Details.Find(Ship);
            return Row && (!bFleetShip || Row->bFleet);
        });
}
