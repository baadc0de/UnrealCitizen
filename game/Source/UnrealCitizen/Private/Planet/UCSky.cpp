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

bool UCSky::ToSun(const FUCSkyPlace& Place, uint64 Tick, FVector& Out)
{
    UcSun Sun = UCSim::Record<UcSun>();
    if (!UCSim::HasSky() || UCSim::Call(UCSim::Api()->sun, &Place.Body, Tick, &Sun) != UC_OK) return false;
    // The body frame has Unreal's handedness (X forward, Y right, Z up), so east is Up x North there.
    const FVector S(Sun.direction[0], Sun.direction[1], Sun.direction[2]);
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
