// Full world poses for the RPC and its precision witness.
#pragma once

#include "SCRpcJson.h"

namespace SCRpcPose
{
inline bool Read(const TSharedPtr<FJsonObject>& Object, FTransform& Pose)
{
    auto Triple = [&Object](const TCHAR* Key, FVector& V) {
        const TArray<TSharedPtr<FJsonValue>>* A;
        return Object && Object->TryGetArrayField(Key, A) && A->Num() == 3 &&
            (*A)[0]->Type == EJson::Number && (*A)[1]->Type == EJson::Number && (*A)[2]->Type == EJson::Number &&
            (*A)[0]->TryGetNumber(V.X) && (*A)[1]->TryGetNumber(V.Y) && (*A)[2]->TryGetNumber(V.Z) && !V.ContainsNaN();
    };
    FVector At, Rot;
    if (!Triple(TEXT("at"), At) || !Triple(TEXT("rot"), Rot) || (At * 100).ContainsNaN()) return false;
    Pose = FTransform(FRotator(Rot.X, Rot.Y, Rot.Z), At * 100);
    return !Pose.ContainsNaN();
}

inline SCRpcJson::FObj Write(const FTransform& Pose)
{
    auto Out = MakeShared<FJsonObject>();
    const FRotator Rot = Pose.Rotator();
    Out->SetField(TEXT("at"), SCRpcJson::Vector(Pose.GetTranslation() / 100, 0.000001));
    Out->SetField(TEXT("rot"), SCRpcJson::Vector(FVector(Rot.Pitch, Rot.Yaw, Rot.Roll), 0.000001));
    return Out;
}
}
