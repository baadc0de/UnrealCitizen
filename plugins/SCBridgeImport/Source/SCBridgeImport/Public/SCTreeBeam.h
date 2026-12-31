#pragma once

#include "CoreMinimal.h"

namespace SCTreeBeam
{
struct FBeam
{
    FVector Origin;
    double Height;
    FVector TipAngle; // Horizontal bend direction, with magnitude in radians.

    FTransform At(const FVector& Centre) const
    {
        const double S = FMath::Max(0., Centre.Z - Origin.Z);
        const double Tip = TipAngle.Length();
        const double Angle = Tip * S / Height;
        if (Angle < UE_SMALL_NUMBER) return FTransform::Identity;
        const FVector Direction = TipAngle / Tip;
        const FQuat Turn(FVector::CrossProduct(FVector::UpVector, Direction), Angle);
        // Integrate the unit tangent along the arc. The angle grows linearly with arc length.
        const FVector Axis = Origin + FVector(0., 0., S);
        const FVector Bent = Origin + (S / Angle) * (Direction * (2. * FMath::Square(FMath::Sin(Angle * .5)))
            + FVector(0., 0., FMath::Sin(Angle)));
        return FTransform(Turn, Bent - Turn.RotateVector(Axis));
    }
};
}
