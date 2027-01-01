#include "Planet/UCSky.h"

const FUCSkyPlace& UCSky::ValleyStandIn()
{
    static const FUCSkyPlace Place = [] {
        FUCSkyPlace P;
        P.Body.period_ms = 7 * 3'600'000;
        P.Body.star[0] = 1 << 30; // over the equator
        P.RadiusM = 1'000'000;
        P.Up[0] = 879'557'810; // cos and sin of 35 degrees: written out, so every machine asks the same
        P.Up[1] = 0;
        P.Up[2] = 615'873'009;
        P.HeadingDeg = 344.44;
        return P;
    }();
    return Place;
}

FUCSkyWind UCSky::DefaultWind()
{
    FUCSkyWind Wind;
    Wind.Direction = FVector(0.453, 0.731, -0.511).GetSafeNormal();
    Wind.SpeedMps = 7.f;
    return Wind;
}

FUCSkyWind UCSky::SampleWind(const FVector& BodyPositionM, uint64 Tick)
{
    // Single hook for uc-planet::sky::v1 wind_low once ucsim exposes the sky sample call on a planet handle.
    (void)BodyPositionM;
    (void)Tick;
    return DefaultWind();
}

FSCSkyBody UCSky::GeneratedAir(double RadiusM, int32 SeaMm, bool bAirless)
{
    FSCSkyBody Air;
    Air.BottomRadiusKm = float(FMath::Max(0.1, RadiusM * 0.001 + SeaMm * 1e-6 - AirBelowGroundM * 0.001));
    Air.GroundAboveBottomKm = float(AirBelowGroundM * 0.001);
    Air.HeightKm = float(FMath::Clamp(RadiusM * 0.00006, 10.0, 60.0));
    Air.GroundAlbedo = FColor(48, 46, 43);
    Air.Rayleigh = FLinearColor(0.1753f, 0.4096f, 1.f);
    Air.RayleighScale = 0.0331f;
    Air.MieScale = 0.003996f;
    Air.MieAbsorption = 0.000444f;
    Air.OtherAbsorption = 0.00065f;
    Air.RayleighHeightKm = 8.f;
    Air.MieHeightKm = 1.2f;
    Air.bAirless = bAirless;
    return Air;
}

UcSkyBody UCSky::GeneratedSpin(double SunLatitudeRad)
{
    UcSkyBody Body = ValleyStandIn().Body;
    Body.star[0] = FMath::RoundToInt32(FMath::Cos(SunLatitudeRad) * (1 << 30));
    Body.star[2] = FMath::RoundToInt32(FMath::Sin(SunLatitudeRad) * (1 << 30));
    return Body;
}

bool UCSky::BodyToSun(const UcSkyBody& Body, uint64 Tick, FVector& Out)
{
    UcSun Sun = UCSim::Record<UcSun>();
    if (!UCSim::HasSky() || UCSim::Call(UCSim::Api()->sun, &Body, Tick, &Sun) != UC_OK) return false;
    Out = FVector(Sun.direction[0], Sun.direction[1], Sun.direction[2]).GetSafeNormal();
    return true;
}

bool UCSky::ToSun(const FUCSkyPlace& Place, uint64 Tick, FVector& Out)
{
    FVector S;
    if (!BodyToSun(Place.Body, Tick, S)) return false;
    // The body frame has Unreal's handedness (X forward, Y right, Z up), so east is Up x North there.
    const FVector Up = FVector(Place.Up[0], Place.Up[1], Place.Up[2]).GetSafeNormal();
    const FVector North = FVector::VectorPlaneProject(FVector::UpVector, Up).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::ForwardVector);
    const FVector East = FVector::CrossProduct(Up, North);
    const FVector Compass = FVector(S | North, S | East, S | Up).GetSafeNormal();
    Out = FRotator(0, -Place.HeadingDeg, 0).RotateVector(Compass);
    return true;
}

bool UCSky::Clock(const FUCSkyPlace& Place, uint64 Tick, UcLocalSun& Out)
{
    Out = UCSim::Record<UcLocalSun>();
    return UCSim::HasSky() && UCSim::Call(UCSim::Api()->local_sun, &Place.Body, &Place.Up[0], Tick, &Out) == UC_OK;
}
