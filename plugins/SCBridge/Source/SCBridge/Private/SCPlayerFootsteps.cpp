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

FSCJumpViewSounds JumpSounds(const FJsonObject& O)
{
    auto ReadView = [&O](const TCHAR* Field) -> FSCJumpViewSounds::FSound
    {
        const TSharedPtr<FJsonObject>* View;
        if (!O.TryGetObjectField(Field, View)) return {};
        return {String(**View, TEXT("trigger")), FName(*String(**View, TEXT("bone")))};
    };
    return {ReadView(TEXT("first_person")), ReadView(TEXT("third_person"))};
}
}

FArchive& operator<<(FArchive& Ar, FSCFootstepTriggers& Triggers)
{
    return Ar << Triggers.Down << Triggers.Up;
}

FArchive& operator<<(FArchive& Ar, FSCJumpViewSounds& Sounds)
{
    return Ar << Sounds.FirstPerson.Trigger << Sounds.FirstPerson.Bone << Sounds.ThirdPerson.Trigger << Sounds.ThirdPerson.Bone;
}

FArchive& operator<<(FArchive& Ar, FSCJumpLandingSound& Landing)
{
    return Ar << Landing.MinSpeed << Landing.Sounds;
}

bool FSCFootstepDefinition::Parse(const TSharedPtr<FJsonObject>& Object, FSCFootstepDefinition& Out)
{
    Out = {};
    if (!Object) return false;
    Out.Name = String(*Object, TEXT("definition"));
    Out.DefaultSurface = FName(*String(*Object, TEXT("default_surface")));
    Out.SpeedParameter = String(*Object, TEXT("velocityRTPCName"));
    Out.ViewRotationParameter = String(*Object, TEXT("playerViewRotationRTPCName"));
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
    const TSharedPtr<FJsonObject>* Takeoff;
    if (Object->TryGetObjectField(TEXT("jump_takeoff"), Takeoff)) Out.JumpTakeoff = JumpSounds(**Takeoff);
    if (Object->TryGetArrayField(TEXT("jump_landings"), Rows))
        for (const auto& Value : *Rows)
        {
            const auto Row = Value->AsObject();
            FSCJumpLandingSound Landing;
            if (!Row || !Row->TryGetNumberField(TEXT("min_speed"), Landing.MinSpeed)) return false;
            Landing.Sounds = JumpSounds(*Row);
            Out.JumpLandings.Add(MoveTemp(Landing));
        }
    Out.JumpLandings.StableSort([](const auto& A, const auto& B) { return A.MinSpeed > B.MinSpeed; });
    return true;
}

void FSCFootstepDefinition::SetPoseParameters(TMap<FString, float>& Post, bool bLocalPlayer, bool bFirstPerson,
                                               bool bCrouched, float YawRate) const
{
    // StarCitizen.exe 4.10.201.48085 sub_14626a220 writes the local view values. Other bodies use the bank default.
    Post.Add(TEXT("SC_Local_Perspective"), bLocalPlayer ? (bFirstPerson ? 1.f : 2.f) : 0.f);
    // Actor_Stance takes the stance enum directly (sub_145af9200).
    Post.Add(TEXT("Actor_Stance"), bCrouched ? 2.f : 1.f);
    if (!ViewRotationParameter.IsEmpty())
        Post.Add(ViewRotationParameter, FMath::RadiansToDegrees(FMath::Abs(YawRate)));
}

FArchive& operator<<(FArchive& Ar, FSCFootstepDefinition& Definition)
{
    return Ar << Definition.Name << Definition.SpeedParameter << Definition.ViewRotationParameter
              << Definition.Bones << Definition.DefaultSurface
              << Definition.MovementCm << Definition.RotationRadians << Definition.RelativeSpeed << Definition.HeightCm
              << Definition.SpeedMin << Definition.SpeedMax << Definition.Footwear << Definition.Surfaces
              << Definition.Parameters << Definition.JumpTakeoff << Definition.JumpLandings;
}

ESCFootContact FSCFootContact::Advance(const FSCFootstepDefinition& D, const FTransform& Foot, const FVector& Direction, bool bWalking)
{
    const FVector Position = Foot.GetLocation();
    const double Height = Position.Z;
    if (!bWalking || !bSampled)
    {
        bSampled = bWalking;
        bSwing = false;
        Surface.Reset();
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
