#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "SCTreeBeam.h"
#include "SCTreeWindFit.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTreeBeamTest, "SCBridge.Viewer.TreeBeam",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCTreeBeamTest::RunTest(const FString&)
{
    const SCTreeBeam::FBeam Beam{FVector::ZeroVector, 1000., FVector(.3, 0., 0.)};
    const FVector Mid(0., 0., 500.), Top(0., 0., 1000.);
    const FVector BentMid = Beam.At(Mid).TransformPosition(Mid);
    const FVector BentTop = Beam.At(Top).TransformPosition(Top);
    TestTrue(TEXT("the base stays fixed"), Beam.At(FVector::ZeroVector).GetTranslation().IsNearlyZero());
    TestTrue(TEXT("the top moves farther than the middle and comes down"), BentTop.X > BentMid.X && BentTop.Z < Top.Z);
    const double StemLength = BentMid.Length() + (BentTop - BentMid).Length();
    TestTrue(TEXT("stem length stays within two percent"), FMath::Abs(StemLength - 1000.) < 20.);
    for (double Side : {-1., 1.})
    {
        const FVector Foot(0., 0., 420.), Tip(0., Side * 390., 900.);
        const FTransform Bend = Beam.At((Foot + Tip) * .5);
        const FVector MovedFoot = Bend.TransformPosition(Foot), MovedTip = Bend.TransformPosition(Tip);
        TestTrue(TEXT("long branch tip moves farther than its foot"), MovedTip.X > MovedFoot.X);
        TestTrue(TEXT("the branch turns with the stem"), (MovedTip - MovedFoot).GetSafeNormal().X > .1);
        TestTrue(TEXT("branch length stays within two percent"),
            FMath::IsNearlyEqual((MovedTip - MovedFoot).Length(), (Tip - Foot).Length(), .02 * (Tip - Foot).Length()));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlantSizeTest, "SCBridge.Viewer.PlantSizeWind",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCPlantSizeTest::RunTest(const FString&)
{
    const double Sizes[] = {50., 180., 800., 3200.};
    int32 Previous = 0, PreviousSprays = -1;
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Sizes); ++Index)
    {
        const double Height = Sizes[Index];
        const int32 Budget = SCTreeWindFit::BoneBudget(Height, Index == 0);
        const int32 Sprays = SCTreeWindFit::SprayBudget(Height, Index == 0);
        const SCTreeBeam::FBeam Beam{FVector::ZeroVector, Height, FVector(0., .3, 0.)};
        const FVector Top(0, 0, Height), Mid(0, 0, Height * .5), Tip(Height * .42, 0, Height * .82);
        const FVector BentTop = Beam.At(Top).TransformPosition(Top);
        const FVector BentMid = Beam.At(Mid).TransformPosition(Mid);
        const FTransform Branch = Beam.At((Mid + Tip) * .5);
        const FVector BentBranch = Branch.TransformPosition(Tip) - Branch.TransformPosition(Mid);
        TestTrue(TEXT("larger plants have more supports and sprays"), Budget > Previous && Sprays > PreviousSprays);
        TestTrue(TEXT("cover has only a three-bone stem"), Index != 0 || (Budget == 3 && Sprays == 0));
        TestTrue(TEXT("a larger plant or a blade bends progressively"), BentTop.Y > BentMid.Y && BentTop.Z < Height);
        TestTrue(TEXT("the branch turns without stretching"), BentBranch.Y > 0. &&
            FMath::IsNearlyEqual(BentBranch.Length(), (Tip - Mid).Length(), Height * .001));
        Previous = Budget;
        PreviousSprays = Sprays;
    }
    return true;
}
#endif
