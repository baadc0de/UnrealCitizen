// WP-W9 §5.9 (J2): /planet/* RPC extension behind uc.Planet.Enable (-UCPlanet).
#include "Planet/UCPlanetRpc.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Planet/UCPlanetHost.h"
#include "SCRpcExtension.h"
#include "SCRpcJson.h"

namespace
{
TAutoConsoleVariable<int32> CVarUCPlanetEnable(TEXT("uc.Planet.Enable"), 0,
    TEXT("Allow the planet RPC routes (-UCPlanet also enables them)."));

bool IsPlanetEnabled()
{
    return CVarUCPlanetEnable.GetValueOnGameThread() == 1 || FParse::Param(FCommandLine::Get(), TEXT("UCPlanet"));
}

TSharedRef<FJsonObject> ErrorObj(const FString& Message)
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("ok"), false);
    O->SetStringField(TEXT("error"), Message);
    return O;
}

bool TryGetNum(const TSharedPtr<FJsonObject>& B, const TCHAR* Key, double& Out)
{
    if (!B.IsValid() || !B->HasField(Key)) return false;
    double Val = 0.0;
    if (!B->TryGetNumberField(Key, Val) || !FMath::IsFinite(Val)) return false;
    Out = Val;
    return true;
}

bool ReadSeed(const TSharedPtr<FJsonObject>& B, uint64& OutSeed, FString& OutError)
{
    if (!B.IsValid() || !B->HasField(TEXT("seed"))) return true;
    FString StrVal;
    if (B->TryGetStringField(TEXT("seed"), StrVal))
    {
        if (StrVal.IsEmpty())
        {
            OutError = TEXT("seed must be a non-negative integer.");
            return false;
        }
        uint64 Parsed = 0;
        if (StrVal.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase))
        {
            Parsed = FCString::Strtoui64(*StrVal + 2, nullptr, 16);
        }
        else
        {
            for (const TCHAR C : StrVal)
                if (!FChar::IsDigit(C)) { OutError = TEXT("seed must be a non-negative integer."); return false; }
            Parsed = FCString::Strtoui64(*StrVal, nullptr, 10);
        }
        OutSeed = Parsed;
        return true;
    }
    double NumVal = 0.0;
    if (!B->TryGetNumberField(TEXT("seed"), NumVal) || !FMath::IsFinite(NumVal) || NumVal < 0.0 || FMath::FloorToDouble(NumVal) != NumVal)
    {
        OutError = TEXT("seed must be a non-negative integer.");
        return false;
    }
    OutSeed = uint64(NumVal);
    return true;
}

bool ReadKey(const TSharedPtr<FJsonObject>& Obj, FUCPlanetKey& OutKey, FString& OutError)
{
    if (!Obj.IsValid())
    {
        OutError = TEXT("pose key must be a JSON object.");
        return false;
    }
    auto NumAny = [&Obj](std::initializer_list<const TCHAR*> Keys, double DefaultVal, bool& bBad) -> double {
        for (const TCHAR* K : Keys)
        {
            if (!Obj->HasField(K)) continue;
            double V = 0.0;
            if (!Obj->TryGetNumberField(K, V) || !FMath::IsFinite(V)) { bBad = true; return DefaultVal; }
            return V;
        }
        return DefaultVal;
    };
    bool bBad = false;
    OutKey.LatitudeDeg = NumAny({TEXT("latitude"), TEXT("lat")}, 0.0, bBad);
    OutKey.LongitudeDeg = NumAny({TEXT("longitude"), TEXT("lon")}, 0.0, bBad);
    OutKey.AltitudeM = NumAny({TEXT("height"), TEXT("altitude"), TEXT("altitude_m")}, 1000000.0, bBad);
    OutKey.HeadingDeg = NumAny({TEXT("heading"), TEXT("heading_deg")}, 0.0, bBad);
    OutKey.PitchDeg = NumAny({TEXT("pitch"), TEXT("pitch_deg")}, -20.0, bBad);
    OutKey.RollDeg = NumAny({TEXT("roll"), TEXT("roll_deg")}, 0.0, bBad);
    OutKey.TimeS = NumAny({TEXT("t"), TEXT("time_s")}, 0.0, bBad);
    if (bBad)
    {
        OutError = TEXT("pose angles and height must be finite numbers.");
        return false;
    }
    if (OutKey.LatitudeDeg < -90.0 || OutKey.LatitudeDeg > 90.0)
    {
        OutError = TEXT("latitude must be between -90 and 90 degrees.");
        return false;
    }
    return true;
}

TSharedRef<FJsonObject> HandleLoad(UWorld* World, const TSharedPtr<FJsonObject>& Body)
{
    if (AUCPlanetHost::Find(World))
        return ErrorObj(TEXT("Unload the current planet (/planet/unload) before loading another."));

    FUCPlanetLoadParams P;
    const TSharedPtr<FJsonObject>* BodyObj = nullptr;
    const TSharedPtr<FJsonObject> SrcBody = (Body.IsValid() && Body->TryGetObjectField(TEXT("body"), BodyObj) && BodyObj && BodyObj->IsValid())
                                                ? *BodyObj
                                                : Body;

    double Tmp = 0.0;
    if (Body.IsValid() && Body->HasField(TEXT("body")) && !BodyObj)
    {
        if (!TryGetNum(Body, TEXT("body"), Tmp) || Tmp < 0.0 || Tmp > 255.0 || FMath::FloorToDouble(Tmp) != Tmp)
            return ErrorObj(TEXT("body must be an integer id (0..255) or an object."));
        P.BodyId = uint32(Tmp);
    }
    else if (TryGetNum(SrcBody, TEXT("id"), Tmp))
    {
        if (Tmp < 0.0 || Tmp > 255.0 || FMath::FloorToDouble(Tmp) != Tmp)
            return ErrorObj(TEXT("body.id must be an integer between 0 and 255."));
        P.BodyId = uint32(Tmp);
    }

    if (SrcBody.IsValid() && SrcBody->HasField(TEXT("radius_m")))
    {
        if (!TryGetNum(SrcBody, TEXT("radius_m"), Tmp) || Tmp <= 0.0 || Tmp > double(MAX_uint32))
            return ErrorObj(TEXT("radius_m must be a positive integer."));
        P.RadiusM = uint32(FMath::RoundToInt64(Tmp));
    }
    else if (TryGetNum(Body, TEXT("radius_m"), Tmp))
    {
        P.RadiusM = uint32(FMath::RoundToInt64(Tmp));
    }

    if (TryGetNum(SrcBody, TEXT("sea_mm"), Tmp)) P.SeaMm = int32(FMath::RoundToInt64(Tmp));
    else if (TryGetNum(SrcBody, TEXT("sea_m"), Tmp)) P.SeaMm = int32(FMath::RoundToInt64(Tmp * 1000.0));

    if (SrcBody.IsValid() && SrcBody->HasField(TEXT("relief")))
    {
        if (!TryGetNum(SrcBody, TEXT("relief"), P.Relief))
            return ErrorObj(TEXT("relief must be a finite number between 0 and 1."));
    }
    else if (Body.IsValid() && Body->HasField(TEXT("relief")))
    {
        if (!TryGetNum(Body, TEXT("relief"), P.Relief))
            return ErrorObj(TEXT("relief must be a finite number between 0 and 1."));
    }

    FString SeedErr;
    if (!ReadSeed(Body, P.Seed, SeedErr)) return ErrorObj(SeedErr);

    if (Body.IsValid() && Body->HasField(TEXT("threads")))
    {
        if (!TryGetNum(Body, TEXT("threads"), Tmp) || Tmp < 1.0 || Tmp > double(UC_PLANET_THREADS_MAX) || FMath::FloorToDouble(Tmp) != Tmp)
            return ErrorObj(TEXT("threads must be an integer between 1 and 128."));
        P.Threads = uint32(Tmp);
    }

    P.bCorpus = SCRpcArgs::Flag(Body, TEXT("corpus"), false);
    P.bAirless = SCRpcArgs::Flag(SrcBody, TEXT("airless"), SCRpcArgs::Flag(Body, TEXT("airless"), false));
    P.bDrawSea = SCRpcArgs::Flag(SrcBody, TEXT("draw_sea"), SCRpcArgs::Flag(Body, TEXT("draw_sea"), true));
    if (Body.IsValid() && Body->HasField(TEXT("check_launch_settings")))
    {
        P.CheckLaunchSettings = SCRpcArgs::Flag(Body, TEXT("check_launch_settings"), true);
    }
    if (Body.IsValid() && Body->HasField(TEXT("plain_workers")))
    {
        if (!TryGetNum(Body, TEXT("plain_workers"), Tmp) || Tmp < 1.0 || Tmp > 64.0 || FMath::FloorToDouble(Tmp) != Tmp)
            return ErrorObj(TEXT("plain_workers must be an integer between 1 and 64."));
        P.PlainWorkers = int32(Tmp);
    }
    if (Body.IsValid() && Body->HasField(TEXT("nanite_workers")))
    {
        if (!TryGetNum(Body, TEXT("nanite_workers"), Tmp) || Tmp < 0.0 || Tmp > 64.0 || FMath::FloorToDouble(Tmp) != Tmp)
            return ErrorObj(TEXT("nanite_workers must be an integer between 0 and 64."));
        P.NaniteWorkers = int32(Tmp);
    }
    P.PiecesDir = SCRpcArgs::Str(Body, TEXT("pieces"));
    if (Body.IsValid() && Body->HasField(TEXT("cache")))
    {
        P.CacheDir = SCRpcArgs::Str(Body, TEXT("cache"));
        if (P.CacheDir.IsEmpty()) P.CacheDir = TEXT("none");
    }

    const TSharedPtr<FJsonObject>* WindObj = nullptr;
    const TSharedPtr<FJsonObject> WindSrc = (Body.IsValid() && Body->TryGetObjectField(TEXT("wind"), WindObj) && WindObj && WindObj->IsValid())
                                                ? *WindObj
                                                : Body;
    if (WindSrc.IsValid())
    {
        for (const TCHAR* Key : {TEXT("wind_speed"), TEXT("wind_mps"), TEXT("speed"), TEXT("speed_mps")})
        {
            if (WindSrc != Body && (FCString::Strcmp(Key, TEXT("wind_speed")) == 0 || FCString::Strcmp(Key, TEXT("wind_mps")) == 0))
                continue;
            if (WindSrc == Body && (FCString::Strcmp(Key, TEXT("speed")) == 0 || FCString::Strcmp(Key, TEXT("speed_mps")) == 0))
                continue;
            if (WindSrc->HasField(Key))
            {
                if (!TryGetNum(WindSrc, Key, Tmp)) return ErrorObj(TEXT("wind speed must be a finite number."));
                P.bHasWindSpeed = true;
                P.WindSpeedMps = float(Tmp);
                break;
            }
        }
        const TCHAR* DirKey = (WindSrc == Body) ? TEXT("wind_direction") : TEXT("direction");
        if (WindSrc->HasField(DirKey))
        {
            if (!SCRpcArgs::Vec(WindSrc, DirKey, P.WindDirection, 1.0))
                return ErrorObj(TEXT("wind direction must be a [x, y, z] vector."));
            P.bHasWindDirection = true;
        }
        const TCHAR* AzKey = nullptr;
        if (WindSrc == Body)
            AzKey = WindSrc->HasField(TEXT("wind_azimuth_deg")) ? TEXT("wind_azimuth_deg")
                  : (WindSrc->HasField(TEXT("wind_azimuth")) ? TEXT("wind_azimuth") : nullptr);
        else
            AzKey = WindSrc->HasField(TEXT("azimuth_deg")) ? TEXT("azimuth_deg")
                  : (WindSrc->HasField(TEXT("azimuth")) ? TEXT("azimuth") : nullptr);
        if (AzKey)
        {
            if (!TryGetNum(WindSrc, AzKey, P.WindAzimuthDeg)) return ErrorObj(TEXT("wind azimuth must be a finite number."));
            P.bHasWindAzimuth = true;
        }
        if (WindSrc->HasField(TEXT("rain")))
        {
            if (!TryGetNum(WindSrc, TEXT("rain"), Tmp)) return ErrorObj(TEXT("rain must be a finite number."));
            P.RainIntensity = float(Tmp);
        }
    }

    FActorSpawnParameters SpawnParams;
    SpawnParams.ObjectFlags |= RF_Transient;
    AUCPlanetHost* Host = World->SpawnActor<AUCPlanetHost>(SpawnParams);
    if (!Host) return ErrorObj(TEXT("Cannot spawn the planet host actor."));

    FString Err;
    if (!Host->Load(P, Err))
    {
        Host->Destroy();
        return ErrorObj(Err);
    }
    return Host->StatusJson();
}

TSharedRef<FJsonObject> HandlePose(UWorld* World, const TSharedPtr<FJsonObject>& Body, bool& OutApplied)
{
    OutApplied = false;
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!Host || !Host->IsLoaded())
        return ErrorObj(TEXT("No planet is loaded; call /planet/load first."));

    FUCPlanetLeg Leg;
    double TimeS = 0.0;
    FUCPlanetKey DisplayKey;
    FString Err;

    const bool bPlay = SCRpcArgs::Flag(Body, TEXT("play"), false);
    const bool bResetStats = SCRpcArgs::Flag(Body, TEXT("reset_stats"), false);
    const bool bRideSea = SCRpcArgs::Flag(Body, TEXT("ride_sea"), false);
    Leg.bLinear = SCRpcArgs::Flag(Body, TEXT("linear"), false);

    const TArray<TSharedPtr<FJsonValue>>* LegArr = nullptr;
    if (Body.IsValid() && Body->TryGetArrayField(TEXT("leg"), LegArr) && LegArr)
    {
        if (LegArr->IsEmpty()) return ErrorObj(TEXT("leg must contain at least one pose key."));
        for (const TSharedPtr<FJsonValue>& Val : *LegArr)
        {
            FUCPlanetKey K;
            if (!ReadKey(Val.IsValid() ? Val->AsObject() : nullptr, K, Err)) return ErrorObj(Err);
            Leg.Keys.Add(K);
        }
        TimeS = Leg.Keys[0].TimeS;
        if (Body->HasField(TEXT("t")) && !TryGetNum(Body, TEXT("t"), TimeS))
            return ErrorObj(TEXT("t must be a finite number."));
        DisplayKey = Leg.Keys[0];
        for (const FUCPlanetKey& K : Leg.Keys)
            if (TimeS >= K.TimeS) DisplayKey = K;
    }
    else
    {
        if (!ReadKey(Body, DisplayKey, Err)) return ErrorObj(Err);
        Leg.Keys.Add(DisplayKey);
        TimeS = DisplayKey.TimeS;
    }

    TOptional<float> Fov;
    if (Body.IsValid() && Body->HasField(TEXT("fov")))
    {
        double FovVal = 0.0;
        if (!TryGetNum(Body, TEXT("fov"), FovVal)) return ErrorObj(TEXT("fov must be a finite number."));
        Fov = float(FovVal);
    }

    if (!Host->SetPoseLeg(Leg, TimeS, DisplayKey.LatitudeDeg, DisplayKey.LongitudeDeg, DisplayKey.HeadingDeg,
                          DisplayKey.PitchDeg, DisplayKey.RollDeg, Fov, Err, bPlay, bResetStats, bRideSea))
    {
        return ErrorObj(Err);
    }
    OutApplied = true;
    return Host->StatusJson();
}

TSharedRef<FJsonObject> HandleSun(UWorld* World, const TSharedPtr<FJsonObject>& Body)
{
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!Host || !Host->IsLoaded())
        return ErrorObj(TEXT("No planet is loaded; call /planet/load first."));

    FUCPlanetSunParams P;
    if (Body.IsValid())
    {
        if (Body->HasField(TEXT("direction")))
        {
            FVector Dir;
            if (!SCRpcArgs::Vec(Body, TEXT("direction"), Dir, 1.0))
                return ErrorObj(TEXT("direction must be a [x, y, z] vector."));
            P.bHasDirection = true;
            P.Direction = Dir;
        }
        if (Body->HasField(TEXT("elevation")) || Body->HasField(TEXT("elevation_deg")))
        {
            const TCHAR* Key = Body->HasField(TEXT("elevation_deg")) ? TEXT("elevation_deg") : TEXT("elevation");
            if (!TryGetNum(Body, Key, P.ElevationDeg)) return ErrorObj(TEXT("elevation must be a finite number."));
            P.bHasElevation = true;
        }
        if (Body->HasField(TEXT("azimuth")) || Body->HasField(TEXT("azimuth_deg")))
        {
            const TCHAR* Key = Body->HasField(TEXT("azimuth_deg")) ? TEXT("azimuth_deg") : TEXT("azimuth");
            if (!TryGetNum(Body, Key, P.AzimuthDeg)) return ErrorObj(TEXT("azimuth must be a finite number."));
            P.bHasAzimuth = true;
        }
        if (Body->HasField(TEXT("lux")))
        {
            double LuxVal = 0.0;
            if (!TryGetNum(Body, TEXT("lux"), LuxVal)) return ErrorObj(TEXT("lux must be a finite number."));
            P.bHasLux = true;
            P.Lux = float(LuxVal);
        }
        if (Body->HasField(TEXT("airless")))
        {
            P.bHasAirless = true;
            P.bAirless = SCRpcArgs::Flag(Body, TEXT("airless"), false);
        }
    }

    FString Err;
    if (!Host->SetSun(P, Err)) return ErrorObj(Err);
    return Host->StatusJson();
}

TSharedRef<FJsonObject> HandleWind(UWorld* World, const TSharedPtr<FJsonObject>& Body)
{
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!Host || !Host->IsLoaded())
        return ErrorObj(TEXT("No planet is loaded; call /planet/load first."));

    FUCPlanetWindParams P;
    if (Body.IsValid())
    {
        P.bReset = SCRpcArgs::Flag(Body, TEXT("reset"), false);
        double Tmp = 0.0;
        for (const TCHAR* Key : {TEXT("speed"), TEXT("speed_mps"), TEXT("wind_speed"), TEXT("wind_mps")})
        {
            if (Body->HasField(Key))
            {
                if (!TryGetNum(Body, Key, Tmp)) return ErrorObj(TEXT("wind speed must be a finite number."));
                P.bHasSpeed = true;
                P.SpeedMps = float(Tmp);
                break;
            }
        }
        const TCHAR* DirKey = Body->HasField(TEXT("direction")) ? TEXT("direction")
                            : (Body->HasField(TEXT("wind_direction")) ? TEXT("wind_direction") : nullptr);
        if (DirKey)
        {
            if (!SCRpcArgs::Vec(Body, DirKey, P.Direction, 1.0))
                return ErrorObj(TEXT("direction must be a [x, y, z] vector."));
            P.bHasDirection = true;
        }
        for (const TCHAR* Key : {TEXT("azimuth_deg"), TEXT("azimuth"), TEXT("wind_azimuth_deg"), TEXT("wind_azimuth")})
        {
            if (Body->HasField(Key))
            {
                if (!TryGetNum(Body, Key, P.AzimuthDeg)) return ErrorObj(TEXT("azimuth must be a finite number."));
                P.bHasAzimuth = true;
                break;
            }
        }
        const TCHAR* RainKey = Body->HasField(TEXT("rain")) ? TEXT("rain")
                             : (Body->HasField(TEXT("rain_intensity")) ? TEXT("rain_intensity") : nullptr);
        if (RainKey)
        {
            if (!TryGetNum(Body, RainKey, Tmp)) return ErrorObj(TEXT("rain must be a finite number."));
            P.bHasRain = true;
            P.RainIntensity = float(Tmp);
        }
    }

    FString Err;
    if (!Host->SetWind(P, Err)) return ErrorObj(Err);
    return Host->StatusJson();
}

TSharedRef<FJsonObject> HandleUnload(UWorld* World)
{
    if (AUCPlanetHost* Host = AUCPlanetHost::Find(World))
    {
        Host->Unload();
        Host->Destroy();
    }
    return AUCPlanetHost::UnloadedStatusJson();
}

TSharedRef<FJsonObject> HandleStatus(UWorld* World)
{
    if (AUCPlanetHost* Host = AUCPlanetHost::Find(World)) return Host->StatusJson();
    return AUCPlanetHost::UnloadedStatusJson();
}

#if SC_WITH_RPC
class FUCPlanetRpcExtension final : public ISCRpcExtension
{
public:
    void Routes(TMap<FString, FRoute>& Out) override
    {
        for (const TCHAR* Path : {TEXT("/planet/load"), TEXT("/planet/status"), TEXT("/planet/sun"), TEXT("/planet/wind"), TEXT("/planet/unload")})
        {
            Out.Add(Path, [Route = FString(Path)](const TSharedPtr<FJsonObject>& Body, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
                Reply(UCPlanetRpc::Dispatch(Host.World(), Route, Body));
            });
        }
        Out.Add(TEXT("/planet/pose"), [](const TSharedPtr<FJsonObject>& Body, ISCRpcHost& RpcHost, const ISCRpcHost::FReply& Reply) {
            if (!IsPlanetEnabled())
                return Reply(ErrorObj(TEXT("Set uc.Planet.Enable 1 (or -UCPlanet) to use the planet routes.")));
            UWorld* World = RpcHost.World();
            if (!World || !World->IsGameWorld())
                return Reply(ErrorObj(TEXT("The planet host needs a game world.")));

            bool bApplied = false;
            TSharedRef<FJsonObject> Immediate = HandlePose(World, Body, bApplied);
            if (!bApplied || !SCRpcArgs::Flag(Body, TEXT("wait"), false))
                return Reply(Immediate);

            const double TimeoutS = FMath::Max(1.0, SCRpcArgs::Num(Body, TEXT("timeout_s"), 120.0));
            const double Started = FPlatformTime::Seconds();
            const bool bWaitForLegEnd = SCRpcArgs::Flag(Body, TEXT("play"), false);
            AUCPlanetHost* Host = AUCPlanetHost::Find(World);
            const uint64 ExpectedLoadId = Host ? Host->GetLoadId() : 0;
            const uint64 ExpectedPoseId = Host ? Host->GetPoseId() : 0;
            TWeakObjectPtr<UWorld> WeakWorld = World;
            RpcHost.Defer(TEXT("/planet/pose"), TimeoutS,
                          [WeakWorld, ExpectedLoadId, ExpectedPoseId, Started, bWaitForLegEnd](bool bTimedOut) -> TSharedPtr<FJsonObject> {
                              return UCPlanetRpc::PollPoseWait(WeakWorld.Get(), ExpectedLoadId, ExpectedPoseId, Started, bTimedOut, bWaitForLegEnd);
                          });
        });
    }

    void Snapshot(UWorld* World, FJsonObject& State) const override
    {
        if (const AUCPlanetHost* Host = AUCPlanetHost::Find(World); Host && Host->IsLoaded())
            State.SetObjectField(TEXT("planet"), Host->StatusJson());
    }

    void Activity(UWorld* World, TArray<FString>& Reasons, double&) const override
    {
        if (const AUCPlanetHost* Host = AUCPlanetHost::Find(World); Host && Host->IsBusy())
            Reasons.Add(TEXT("planet"));
    }
};
#endif
} // namespace

namespace UCPlanetRpc
{
TSharedRef<FJsonObject> Dispatch(UWorld* World, const FString& Path, const TSharedPtr<FJsonObject>& Body)
{
    if (!IsPlanetEnabled())
        return ErrorObj(TEXT("Set uc.Planet.Enable 1 (or -UCPlanet) to use the planet routes."));
    if (!World || !World->IsGameWorld())
        return ErrorObj(TEXT("The planet host needs a game world."));

    if (Path == TEXT("/planet/load")) return HandleLoad(World, Body);
    if (Path == TEXT("/planet/status")) return HandleStatus(World);
    if (Path == TEXT("/planet/sun")) return HandleSun(World, Body);
    if (Path == TEXT("/planet/wind")) return HandleWind(World, Body);
    if (Path == TEXT("/planet/unload")) return HandleUnload(World);
    if (Path == TEXT("/planet/pose"))
    {
        bool bApplied = false;
        return HandlePose(World, Body, bApplied);
    }
    return ErrorObj(FString::Printf(TEXT("Unknown planet route: %s"), *Path));
}

TSharedPtr<FJsonObject> PollPoseWait(UWorld* World, uint64 ExpectedLoadId, uint64 ExpectedPoseId,
                                     double StartedWallS, bool bTimedOut, bool bWaitForLegEnd)
{
    AUCPlanetHost* Host = AUCPlanetHost::Find(World);
    if (!Host || !Host->IsLoaded())
        return ErrorObj(TEXT("The planet was unloaded while waiting for /planet/pose."));
    if (Host->GetLoadId() != ExpectedLoadId)
        return ErrorObj(TEXT("A new planet was loaded while waiting for /planet/pose."));
    if (Host->GetPoseId() != ExpectedPoseId)
        return ErrorObj(TEXT("The /planet/pose wait was superseded by a newer pose."));
    if (Host->HasBakeFailed())
        return ErrorObj(Host->BakeError());
    const bool bDone = bWaitForLegEnd ? (Host->IsBakeReady() && !Host->IsPlayingLeg()) : Host->IsSettled();
    if (bDone)
    {
        TSharedRef<FJsonObject> O = Host->StatusJson();
        O->SetNumberField(TEXT("waited_s"), FPlatformTime::Seconds() - StartedWallS);
        return O;
    }
    if (bTimedOut)
    {
        TSharedRef<FJsonObject> O = Host->StatusJson();
        O->SetBoolField(TEXT("ok"), false);
        O->SetStringField(TEXT("error"), bWaitForLegEnd
            ? TEXT("Timed out waiting for scripted /planet/pose leg playback to finish.")
            : TEXT("Timed out waiting for drawn tiles to equal wanted tiles."));
        O->SetNumberField(TEXT("waited_s"), FPlatformTime::Seconds() - StartedWallS);
        return O;
    }
    return nullptr;
}

void Register()
{
#if SC_WITH_RPC
    SCRpcExtensions::Add(TEXT("Planet"), MakeShared<FUCPlanetRpcExtension>());
#endif
}

void Unregister()
{
#if SC_WITH_RPC
    SCRpcExtensions::Remove(TEXT("Planet"));
#endif
}
} // namespace UCPlanetRpc
