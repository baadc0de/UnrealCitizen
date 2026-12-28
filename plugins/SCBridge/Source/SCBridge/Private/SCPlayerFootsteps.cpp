#include "SCPlayerFootsteps.h"
#include "Dom/JsonObject.h"
#include "Serialization/Archive.h"

namespace
{
FString String(const FJsonObject& O, const TCHAR* Key)
{
    FString Result;
    O.TryGetStringField(Key, Result);
    return Result;
}

FSCFootstepTriggers Triggers(const FJsonObject& O)
{
    return {String(O, TEXT("heelLandAudioTrigger")), String(O, TEXT("footLiftAudioTrigger"))};
}
}

FArchive& operator<<(FArchive& Ar, FSCFootstepTriggers& Triggers)
{
    return Ar << Triggers.Down << Triggers.Up;
}

FArchive& operator<<(FArchive& Ar, FSCJumpLandingSound& Landing)
{
    return Ar << Landing.MinSpeed << Landing.FirstPerson.Trigger << Landing.FirstPerson.Bone
              << Landing.ThirdPerson.Trigger << Landing.ThirdPerson.Bone;
}

bool FSCFootstepDefinition::Parse(const TSharedPtr<FJsonObject>& Object, FSCFootstepDefinition& Out)
{
    Out = {};
    if (!Object) return false;
    Out.Name = String(*Object, TEXT("definition"));
    Out.DefaultSurface = FName(*String(*Object, TEXT("default_surface")));
    Out.SpeedParameter = String(*Object, TEXT("velocityRTPCName"));
    if (Out.Name.IsEmpty() || Out.DefaultSurface.IsNone() ||
        !Object->TryGetNumberField(TEXT("footMovementThreshold"), Out.MovementCm) || Out.MovementCm <= 0 ||
        !Object->TryGetNumberField(TEXT("footRotationThreshold"), Out.RotationRadians) || Out.RotationRadians < 0 ||
        !Object->TryGetNumberField(TEXT("relativeSpeedThreshold"), Out.RelativeSpeed) || Out.RelativeSpeed < 0 ||
        !Object->TryGetNumberField(TEXT("heightThreshold"), Out.HeightCm) || Out.HeightCm <= 0 ||
        !Object->TryGetNumberField(TEXT("velocityRTPCMinimum"), Out.SpeedMin) ||
        !Object->TryGetNumberField(TEXT("velocityRTPCMaximum"), Out.SpeedMax) || Out.SpeedMax < Out.SpeedMin)
        return false;
    Out.MovementCm *= 100.;
    Out.HeightCm *= 100.;
    Out.RotationRadians = FMath::DegreesToRadians(Out.RotationRadians);

    const TArray<TSharedPtr<FJsonValue>>* Bones;
    if (!Object->TryGetArrayField(TEXT("footBones"), Bones) || Bones->Num() != 2) return false;
    for (const auto& Value : *Bones)
    {
        const FName Bone(*Value->AsString());
        if (Bone.IsNone() || Out.Bones.Contains(Bone)) return false;
        Out.Bones.Add(Bone);
    }

    const TSharedPtr<FJsonObject>* Map;
    const TArray<TSharedPtr<FJsonValue>>* Rows;
    if (!Object->TryGetObjectField(TEXT("surfaceMap"), Map) || !(*Map)->TryGetArrayField(TEXT("audioSurfaces"), Rows)) return false;
    for (const auto& Value : *Rows)
    {
        const auto Row = Value->AsObject();
        if (!Row) return false;
        const FName Surface(*String(*Row, TEXT("surfaceType")));
        if (Surface.IsNone() || Out.Surfaces.Contains(Surface)) return false;
        Out.Surfaces.Add(Surface, Triggers(*Row));
    }
    if (Object->TryGetArrayField(TEXT("userRTPCs"), Rows))
        for (const auto& Value : *Rows)
        {
            const auto Row = Value->AsObject();
            if (!Row) return false;
            const FString Name = String(*Row, TEXT("userRTPCName"));
            float ValueAtPost;
            if (!Name.IsEmpty() && Row->TryGetNumberField(TEXT("userRTPCValue"), ValueAtPost))
                Out.Parameters.Add(Name, ValueAtPost);
        }
    Out.Footwear = Triggers(*Object);
    if (Object->TryGetArrayField(TEXT("jump_landings"), Rows))
        for (const auto& Value : *Rows)
        {
            const auto Row = Value->AsObject();
            FSCJumpLandingSound Landing;
            if (!Row || !Row->TryGetNumberField(TEXT("min_speed"), Landing.MinSpeed)) return false;
            auto ReadSound = [&](const TCHAR* Field, FSCJumpLandingSound::FSound& Sound)
            {
                const TSharedPtr<FJsonObject>* View;
                if (!Row->TryGetObjectField(Field, View)) return;
                Sound.Trigger = String(**View, TEXT("trigger"));
                Sound.Bone = FName(*String(**View, TEXT("bone")));
            };
            ReadSound(TEXT("first_person"), Landing.FirstPerson);
            ReadSound(TEXT("third_person"), Landing.ThirdPerson);
            Out.JumpLandings.Add(MoveTemp(Landing));
        }
    Out.JumpLandings.StableSort([](const auto& A, const auto& B) { return A.MinSpeed > B.MinSpeed; });
    return true;
}

FArchive& operator<<(FArchive& Ar, FSCFootstepDefinition& Definition)
{
    return Ar << Definition.Name << Definition.SpeedParameter << Definition.Bones << Definition.DefaultSurface
              << Definition.MovementCm << Definition.RotationRadians << Definition.RelativeSpeed << Definition.HeightCm
              << Definition.SpeedMin << Definition.SpeedMax << Definition.Footwear << Definition.Surfaces
              << Definition.Parameters << Definition.JumpLandings;
}

ESCFootContact FSCFootContact::Advance(const FSCFootstepDefinition& D, const FTransform& Foot, const FVector& Direction, bool bWalking)
{
    const FVector Position = Foot.GetLocation();
    const double Height = Position.Z;
    if (!bWalking || !bSampled)
    {
        bSampled = bWalking;
        bSwing = false;
        Surface = NAME_None;
        Low = Foot;
        return ESCFootContact::None;
    }

    if (!bSwing)
    {
        const FVector Displacement = Position - Low.GetLocation();
        const double Advance = Displacement.Dot(Direction);
        if (Displacement.Z < 0 || (Advance < 0 && Displacement.Z <= D.MovementCm)) Low = Foot;
        if (Displacement.Z >= D.MovementCm && Advance > 0 && (Advance >= D.MovementCm ||
            Foot.GetRotation().AngularDistance(Low.GetRotation()) >= D.RotationRadians))
        {
            bSwing = true;
            PeakHeight = Height;
            Front = Position;
            return ESCFootContact::Lift;
        }
    }
    else
    {
        // The planted foot starts moving against the body. An ankle bob during its forward swing is not contact.
        const double Retreat = (Front - Position).Dot(Direction);
        if (PeakHeight - Height >= D.MovementCm && Height <= D.HeightCm && Retreat >= D.MovementCm)
        {
            bSwing = false;
            Low = Foot;
            return ESCFootContact::Plant;
        }
        PeakHeight = FMath::Max(PeakHeight, Height);
        if (Retreat < 0) Front = Position;
    }
    return ESCFootContact::None;
}
