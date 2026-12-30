#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "SCTreeBeam.h"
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
#endif
