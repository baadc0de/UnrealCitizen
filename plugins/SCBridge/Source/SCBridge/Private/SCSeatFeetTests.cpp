#include "Misc/AutomationTest.h"
#include "SCPoseLayers.h"
#include "SCRigComponent.h"
#include "SCSeatFeet.h"
#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeatFeetTest, "SCBridge.Seat.Feet",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSeatFeetTest::RunTest(const FString&)
{
    const TArray<int32> Parents = {INDEX_NONE, 0, 1, 2, 3};
    const FSCSeatLeg Leg{1, 2, 3, 4};
    const TArray<FTransform> Animated = {
        FTransform::Identity, FTransform(FVector(0, 0, 75)), FTransform(FVector(30, 0, -30)),
        FTransform(FVector(-15, 0, -40)), FTransform(FVector(-4, 0, -5))
    };
    const FTransform Contact(FQuat(FVector::RightVector, 0.4), FVector(35, 7, 9));
    auto At = [&](const TArray<FTransform>& Pose, int32 Joint) { return FSCPoseLayers::ComponentSpace(Parents, Pose, Joint); };
    auto Error = [&](const TArray<FTransform>& Pose) { return FVector::Dist(At(Pose, Leg.Contact).GetLocation(), Contact.GetLocation()); };
    auto SamePose = [&](const TArray<FTransform>& Pose) {
        for (int32 I = 0; I < Pose.Num(); ++I)
            if (!Pose[I].Equals(Animated[I])) return false;
        return true;
    };

    TArray<FTransform> Pose = Animated;
    TestTrue(TEXT("A reachable sole target is accepted"), Leg.Solve(Parents, Contact, true, 1.f, FVector::ForwardVector, Pose));
    TestTrue(TEXT("The heel meets the target"), Error(Pose) < 0.01);
    TestTrue(TEXT("The shoe aligns to the target"), At(Pose, Leg.Contact).GetRotation().Equals(Contact.GetRotation(), 1.e-5));
    for (int32 Joint : {Leg.Knee, Leg.Ankle, Leg.Contact})
        TestTrue(TEXT("No segment stretches"), Pose[Joint].GetTranslation().Equals(Animated[Joint].GetTranslation()));
    TestTrue(TEXT("The knee remains on the forward side"), At(Pose, Leg.Knee).GetLocation().X > At(Pose, Leg.Ankle).GetLocation().X / 2);

    Pose = Animated;
    const FTransform TooFar(FVector(200, 0, 0));
    TestFalse(TEXT("An unreachable target is refused"), Leg.Solve(Parents, TooFar, true, 1.f, FVector::ForwardVector, Pose));
    TestTrue(TEXT("A refused target keeps the authored pose"), SamePose(Pose));
    TestTrue(TEXT("An unbound seat has no feet to solve"), FSCSeatFeet().IsEmpty());
    TestTrue(TEXT("Zero blend keeps the authored pose"), Leg.Solve(Parents, Contact, true, 0.f, FVector::ForwardVector, Pose) && SamePose(Pose));

    float Weight = FSCSeatFeet::AdvanceWeight(0.f, true, 0.1f, 0.2f);
    TestEqual(TEXT("Halfway in"), Weight, 0.5f);
    TestTrue(TEXT("The heel moves partway in"), Leg.Solve(Parents, Contact, true, Weight, FVector::ForwardVector, Pose) &&
        Error(Pose) > 0.01 && Error(Pose) < Error(Animated));
    Weight = FSCSeatFeet::AdvanceWeight(Weight, true, 0.1f, 0.2f);
    TestEqual(TEXT("All the way in"), Weight, 1.f);
    Weight = FSCSeatFeet::AdvanceWeight(Weight, false, 0.1f, 0.2f);
    TestEqual(TEXT("Halfway out"), Weight, 0.5f);
    Weight = FSCSeatFeet::AdvanceWeight(Weight, false, 0.1f, 0.2f);
    Pose = Animated;
    TestTrue(TEXT("Leaving restores the animation"), Leg.Solve(Parents, Contact, true, Weight, FVector::ForwardVector, Pose) && SamePose(Pose));

    auto* Body = NewObject<USCRigComponent>();
    auto* Mesh = NewObject<USkeletalMesh>(Body);
    FReferenceSkeleton Ref;
    const TCHAR* Names[] = {TEXT("BodyRoot"), TEXT("Hip"), TEXT("Knee"), TEXT("Ankle"), TEXT("Sole")};
    {
        FReferenceSkeletonModifier Edit(Ref, nullptr);
        for (int32 I = 0; I < Parents.Num(); ++I) Edit.Add({FName(Names[I]), Names[I], Parents[I]}, Animated[I]);
    }
    Mesh->SetRefSkeleton(Ref);
    Body->SetSkeletalMeshAsset(Mesh);
    Body->LocalPose = Animated;
    auto* Anchor = NewObject<USceneComponent>();
    FSCSeatFootMount Mount;
    Mount.Anchor = Anchor;
    Mount.Targets.Add({{FName(TEXT("TestHeel")), FName(TEXT("SeatFoot")), 0.2f, true}, INDEX_NONE, Contact});
    FSCPoseRig Definition;
    Definition.Limbs = {{FName(TEXT("TestHeel")), FName(TEXT("3BIK")), FName(TEXT("Hip")), FName(TEXT("Sole"))},
        {FName(TEXT("TestAnkle")), FName(TEXT("2BIK")), FName(TEXT("Hip")), FName(TEXT("Ankle"))}};
    FSCSeatFeet Seat;
    Seat.Begin(TEXT("Fixture"), Mount, {});
    Seat.Apply(*Body, Definition, FVector::ForwardVector, FVector::ZeroVector, true, 0.2f, 0.2f);
    TestTrue(TEXT("The synthetic seat resolves its body limb"), Error(Body->LocalPose) < 0.01);
    const FVector Shift(0, 9, 0);
    Anchor->SetWorldLocation(Shift);
    Body->LocalPose = Animated;
    Seat.Apply(*Body, Definition, FVector::ForwardVector, FVector::ZeroVector, true, 0.2f, 0.2f);
    TestTrue(TEXT("The sole follows the moved seat"), At(Body->LocalPose, Leg.Contact).GetLocation().Equals(Contact.GetLocation() + Shift, 0.01));
    Seat.Clear();
    Body->LocalPose = Animated;
    Seat.Apply(*Body, Definition, FVector::ForwardVector, FVector::ZeroVector, false, 0.2f, 0.2f);
    TestTrue(TEXT("Clearing the seat leaves the new pose alone"), SamePose(Body->LocalPose));
    return true;
}
#endif
