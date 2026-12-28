// Interior ladder package reader.
#include "SCLadderRecords.h"
#include "Dom/JsonObject.h"

namespace
{
const FJsonObject* Object(const FJsonObject& Parent, const TCHAR* Key)
{
    const TSharedPtr<FJsonObject>* Value = nullptr;
    return Parent.TryGetObjectField(Key, Value) ? Value->Get() : nullptr;
}

bool Number(const FJsonObject& Parent, const TCHAR* Key, float& Out, bool bSigned = false)
{
    double Value = 0;
    if (!Parent.TryGetNumberField(Key, Value) || !FMath::IsFinite(Value) ||
        (!bSigned && Value < 0.0) || FMath::Abs(Value) > TNumericLimits<float>::Max()) return false;
    Out = float(Value);
    return true;
}

bool ReadEnd(const FJsonObject& Definition, bool bTop, FSCLadderEnd& End)
{
    const FJsonObject* Radii = Object(Definition,
        bTop ? TEXT("autoMountableRadiusParametersAtTop") : TEXT("autoMountableRadiusParametersAtBottom"));
    float Walk = 0, Run = 0;
    if (!Radii || !Number(*Radii, TEXT("radiusWhenWalking"), Walk) ||
        !Number(*Radii, TEXT("radiusWhenRunning"), Run) || !Number(*Radii, TEXT("radiusOffset"), End.RadiusOffset, true) ||
        !Number(Definition, bTop ? TEXT("approachAngleAtTop") : TEXT("approachAngleAtBottom"), End.ApproachAngle) ||
        !Number(Definition, bTop ? TEXT("facingAngleAtTop") : TEXT("facingAngleAtBottom"), End.FacingAngle) ||
        !Number(Definition, bTop ? TEXT("remountDelayAtTop") : TEXT("remountDelayAtBottom"), End.RemountDelay)) return false;
    End.WalkRunRadius = FVector2D(Walk, Run);
    return true;
}

void ReadMidEntries(const FJsonObject& Definition, TArray<FSCLadderMidEntry>& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
    if (!Definition.TryGetArrayField(TEXT("midAccessPoints"), Points)) return;
    for (const auto& Value : *Points)
    {
        if (!Value || Value->Type != EJson::Object) continue;
        const auto Point = Value->AsObject();
        int32 Rung = 0;
        if (!Point->TryGetNumberField(TEXT("rungNumber"), Rung) || Rung <= 0) continue;
        for (const FString Side : {FString(TEXT("Front")), FString(TEXT("Left")), FString(TEXT("Right"))})
        {
            bool bEnabled = false;
            if (!Point->TryGetBoolField(TEXT("directionIncludes") + Side, bEnabled) || !bEnabled) continue;
            const FJsonObject* Params = Object(*Point, *(Side.ToLower() + TEXT("EntryParams")));
            FSCLadderMidEntry Entry;
            if (!Params || !Number(*Params, TEXT("autoMountRadius"), Entry.Radius) ||
                !Number(*Params, TEXT("autoMountRadiusOffset"), Entry.RadiusOffset, true) ||
                !Number(*Params, TEXT("approachAngle"), Entry.ApproachAngle) ||
                !Number(*Params, TEXT("facingAngle"), Entry.FacingAngle)) continue;
            // StarCitizen.exe 4.10.201.48085 sub_145be1fc0 uses these defaults for authored zeros.
            if (Entry.Radius == 0.f) Entry.Radius = 1.f;
            if (Entry.ApproachAngle == 0.f) Entry.ApproachAngle = 60.f;
            if (Entry.FacingAngle == 0.f) Entry.FacingAngle = 45.f;
            Entry.Rung = Rung;
            Entry.Direction = FName(Side);
            Out.Add(Entry);
        }
    }
}

bool IsSlideEvent(const FJsonObject& Procedure)
{
    const FJsonObject* Params = Object(Procedure, TEXT("params"));
    const TArray<TSharedPtr<FJsonValue>>* Children = nullptr;
    if (!Params || !Params->TryGetArrayField(TEXT("children"), Children)) return false;
    for (const auto& Child : *Children)
    {
        if (!Child || Child->Type != EJson::Object) continue;
        FString Name, Value;
        const auto Node = Child->AsObject();
        const FJsonObject* Attributes = Object(*Node, TEXT("attributes"));
        if (Attributes && Node->TryGetStringField(TEXT("name"), Name) && Name == TEXT("EventName") &&
            Attributes->TryGetStringField(TEXT("value"), Value) && Value == TEXT("SlideEnterFinished")) return true;
    }
    return false;
}

void ReadActions(const FJsonObject& Motion, TMap<FName, FSCLadderAction>& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
    if (!Motion.TryGetArrayField(TEXT("actions"), Records)) return;
    for (const auto& Value : *Records)
    {
        if (!Value || Value->Type != EJson::Object) continue;
        const auto Row = Value->AsObject();
        FString State, Name;
        const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
        if (!Row->TryGetStringField(TEXT("state"), State) || !Row->TryGetArrayField(TEXT("layers"), Layers) ||
            Layers->IsEmpty() || !(*Layers)[0] || (*Layers)[0]->Type != EJson::Object) continue;
        const auto Layer = (*Layers)[0]->AsObject();
        FSCLadderAction Action;
        if (!Layer->TryGetStringField(TEXT("animation"), Name) || Name.IsEmpty() ||
            !Number(*Layer, TEXT("speed"), Action.Speed) || !Number(*Layer, TEXT("blend_in"), Action.Blend))
            continue;
        Action.Clip = FName(*Name);
        Layer->TryGetBoolField(TEXT("loop"), Action.bLoop);
        const TArray<TSharedPtr<FJsonValue>>* Procedures = nullptr;
        if (Row->TryGetArrayField(TEXT("procedurals"), Procedures))
            for (const auto& Procedure : *Procedures)
                if (Procedure && Procedure->Type == EJson::Object)
                {
                    const auto Fields = Procedure->AsObject();
                    FString Type;
                    if (!Fields->TryGetStringField(TEXT("type"), Type)) continue;
                    if (Type == TEXT("PositionAdjust"))
                        Number(*Fields, TEXT("blend"), Action.PositionAdjust);
                    else if (Type == TEXT("ActionEvent") && IsSlideEvent(*Fields))
                        Number(*Fields, TEXT("exit_time"), Action.SlideEnterFinished);
                }
        Out.Add(FName(*State), Action);
    }
}
}

TOptional<FSCLadderDefinition> FSCLadderDefinition::Read(const FJsonObject& Placement)
{
    const FJsonObject* Ladder = Object(Placement, TEXT("ladder"));
    if (!Ladder) return {};
    const FJsonObject* Definition = Object(*Ladder, TEXT("definition"));
    const FJsonObject* Motion = Object(*Ladder, TEXT("motion"));
    const FJsonObject* Config = Motion ? Object(*Motion, TEXT("config")) : nullptr;
    if (!Definition || !Config) return {};
    const FJsonObject* Animation = Object(*Config, TEXT("animationParams"));
    const FJsonObject* Movement = Object(*Config, TEXT("movementParams"));
    const TArray<TSharedPtr<FJsonValue>>* Offsets = nullptr;
    if (!Animation || !Movement || !Animation->TryGetArrayField(TEXT("animationOffsets"), Offsets) ||
        Offsets->IsEmpty() || (*Offsets)[0]->Type != EJson::Object) return {};
    const auto Walk = (*Offsets)[0]->AsObject();
    FSCLadderDefinition L;
    float Back = 0, Left = 0, Right = 0, Up = 0, Down = 0;
    if (!Number(*Definition, TEXT("height"), L.Height) || !ReadEnd(*Definition, false, L.Bottom) ||
        !ReadEnd(*Definition, true, L.Top) || !Number(*Animation, TEXT("playerHorizontalOffset"), L.HorizontalOffset) ||
        !Number(*Walk, TEXT("animationTravelDistance"), L.TravelInRungs) ||
        !Number(*Walk, TEXT("mountClimbDistanceFromBottom"), L.MountBottom) ||
        !Number(*Walk, TEXT("stopClimbDistanceFromBottom"), L.StopBottom) ||
        !Number(*Walk, TEXT("stopClimbDistanceFromTopBack"), Back) ||
        !Number(*Walk, TEXT("stopClimbDistanceFromTopLeft"), Left) ||
        !Number(*Walk, TEXT("stopClimbDistanceFromTopRight"), Right) ||
        !Number(*Movement, TEXT("movementSpeedUpwards"), Up) || !Number(*Movement, TEXT("movementSpeedDownwards"), Down) ||
        !Number(*Movement, TEXT("movementAcceleration"), L.Acceleration) ||
        !Number(*Movement, TEXT("movementInertiaDecayRate"), L.InertiaDecay) ||
        !Number(*Config, TEXT("horizontalViewLimit"), L.HorizontalView) ||
        !Number(*Config, TEXT("verticalUpViewLimit"), L.UpView) || L.Height <= 0.f || L.TravelInRungs <= 0.f ||
        Up <= 0.f || Down <= 0.f || L.Acceleration <= 0.f || L.InertiaDecay <= 0.f)
        return {};
    L.StopTop = FVector(Back, Left, Right);
    L.SpeedUpDown = FVector2D(Up, Down);
    L.DownView = L.UpView;
    if (const FJsonObject* Limits = Object(*Config, TEXT("leaningViewLimits")))
    {
        double Min = 0;
        if (Limits->TryGetNumberField(TEXT("minPitch"), Min) && FMath::IsFinite(Min) && Min <= 0 && Min >= -180)
            L.DownView = float(-Min);
    }
    if (const FJsonObject* Look = Object(*Config, TEXT("lookAroundParams")))
    {
        Number(*Look, TEXT("blendBackToClimbingLimitAngle"), L.LookReturnAngle);
        Number(*Look, TEXT("blendBackToClimbingLerpSpeed"), L.LookReturnSpeed);
    }
    if (const FJsonObject* Jump = Object(*Config, TEXT("jumpParams")))
    {
        const bool bValid = Number(*Jump, TEXT("minForwardVelocity"), Left) && Number(*Jump, TEXT("maxForwardVelocity"), Right) &&
            Number(*Jump, TEXT("minUpVelocity"), Up) && Number(*Jump, TEXT("maxUpVelocity"), Down) &&
            Number(*Jump, TEXT("pitchCutoffAngle"), L.JumpPitchCutoff) && Number(*Jump, TEXT("yawCutoffAngle"), L.JumpYawCutoff);
        if (bValid && Left <= Right && Up <= Down)
        {
            L.JumpForward = FVector2D(Left, Right);
            L.JumpUp = FVector2D(Up, Down);
        }
    }
    Number(*Animation, TEXT("getOnForwardDistanceAwayMiddle"), L.MiddleForward);
    Number(*Movement, TEXT("movementSettleSpeed"), L.SettleSpeed);
    Number(*Movement, TEXT("movementSlideFriction"), L.SlideFriction);
    Number(*Movement, TEXT("movementSlideMinGravity"), L.SlideMinGravity);
    Number(*Movement, TEXT("movementSlideSpeedMaxVel"), L.SlideMaxSpeed);
    bool bBack = false, bLeft = false, bRight = false;
    Definition->TryGetBoolField(TEXT("autoMountable"), L.bAutoMount);
    Definition->TryGetBoolField(TEXT("slideable"), L.bSlideable);
    Definition->TryGetBoolField(TEXT("userIgnoreStaticCollisions"), L.bIgnoreStaticCollision);
    Definition->TryGetBoolField(TEXT("directionAtTopIncludesBack"), bBack);
    Definition->TryGetBoolField(TEXT("directionAtTopIncludesLeft"), bLeft);
    Definition->TryGetBoolField(TEXT("directionAtTopIncludesRight"), bRight);
    L.TopExits = FIntVector(bBack, bLeft, bRight);
    ReadMidEntries(*Definition, L.MidEntries);
    Definition->TryGetBoolField(TEXT("autoDismountOnHighestMidPointWhenNoTopAvailable"), L.bEndsAtHighestDeck);
    ReadActions(*Motion, L.Actions);
    for (const FName State : {FName(TEXT("mount_bottom")), FName(TEXT("mount_top")), FName(TEXT("climb")), FName(TEXT("dismount_bottom"))})
        if (!L.Actions.Contains(State)) return {};
    if (L.Actions.FindChecked(TEXT("climb")).Speed != 0.f) return {};
    return L;
}
