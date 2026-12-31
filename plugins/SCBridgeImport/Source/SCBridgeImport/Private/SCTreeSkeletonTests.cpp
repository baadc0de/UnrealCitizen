#if WITH_DEV_AUTOMATION_TESTS
#include "SCTreeSkeleton.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTreeSkeletonTest, "SCBridge.Import.TreeSkeleton", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCTreeSkeletonTest::RunTest(const FString&)
{
    using namespace SCTreeSkeleton;
    TArray<FCorner> Corners;
    TArray<FTriangle> Triangles;
    auto Strip = [&](FVector3d Base, FVector3d Tip, FVector3d Width, uint8 Phase, bool bCard) {
        const int32 At = Corners.Num();
        Corners.Append({{Base, {0, 0}, Phase}, {Base + Width, {1, 0}, Phase},
            {Tip, {0, 1}, Phase}, {Tip + Width, {1, 1}, Phase}});
        Triangles.Append({{{At, At + 1, At + 2}, int32(bCard), bCard}, {{At + 1, At + 3, At + 2}, int32(bCard), bCard}});
    };
    Strip({-5, 0, 0}, {-5, 0, 300}, {10, 0, 0}, 60, false);
    Strip({4, 0, 105}, {100, 0, 190}, {0, 2, 0}, 20, false);
    Strip({-4, 0, 175}, {-100, 0, 260}, {0, 2, 0}, 190, false);
    for (int32 Side : {-1, 1})
        for (int32 Card = 0; Card < 3; ++Card)
        {
            const double X = Side * (45. + Card * 17.);
            const double Z = Side < 0 ? 175. + (FMath::Abs(X) - 4.) * 85. / 96. : 105. + (X - 4.) * 85. / 96.;
            Strip({X, 1., Z}, {X, 15., Z + 14.}, {2., 0, 0}, Side < 0 ? 190 : 20, true);
        }

    FTree Tree;
    if (!TestTrue(TEXT("synthetic tree builds"), Build(Corners, Triangles, 16, Tree))) return false;
    if (!TestEqual(TEXT("trunk, two limbs and six card parts"), Tree.Parts.Num(), 9)) return false;
    TestTrue(TEXT("trunk uses multiple bones along its length"), Tree.Parts[0].Bones.Num() > 1);
    TestEqual(TEXT("one common root"), Tree.Bones.FilterByPredicate([](const FBone& B) { return B.Parent == INDEX_NONE; }).Num(), 1);
    TestTrue(TEXT("limbs touch the trunk"), Tree.Parts[1].Parent == 0 && Tree.Parts[2].Parent == 0);
    for (int32 Card = 3; Card < 9; ++Card)
    {
        const FPart& Part = Tree.Parts[Card];
        TestEqual(TEXT("card takes the limb it touches"), Part.Parent, Card < 6 ? 2 : 1);
        TestEqual(TEXT("the atlas foot is at the base"), Part.Foot.Y, 1.);
        const FWeights Foot = Tree.Weigh(Card, Part.Foot);
        const FWeights Tip = Tree.Weigh(Card, Part.Foot + FVector3d(0, 15, 14));
        const FWeights Branch = Tree.Weigh(Part.Parent, Part.Foot);
        for (int32 I = 0; I < 4; ++I)
        {
            TestEqual(TEXT("card takes the attachment joint"), Foot.Joints[I], Branch.Joints[I]);
            TestEqual(TEXT("card takes the attachment weight"), Foot.Values[I], Branch.Values[I]);
            TestEqual(TEXT("card holds the same joint at its tip"), Tip.Joints[I], Foot.Joints[I]);
            TestEqual(TEXT("card holds the same weight at its tip"), Tip.Values[I], Foot.Values[I]);
        }
    }
    for (int32 I = 1; I < Tree.Bones.Num(); ++I)
        TestTrue(TEXT("parents precede children"), Tree.Bones[I].Parent >= 0 && Tree.Bones[I].Parent < I);
    FTree Small;
    TestTrue(TEXT("the tree also builds under a smaller budget"), Build(Corners, Triangles, 4, Small));
    TestEqual(TEXT("eligible pivots fill the budget"), Small.Bones.Num(), 4);
    FTree Flutter;
    if (!TestTrue(TEXT("the same tree builds with sprays"), Build(Corners, Triangles, 12, Flutter, 4))) return false;
    TSet<int32> Sprays;
    for (int32 Card = 3; Card < 9; ++Card)
    {
        const auto& Part = Flutter.Parts[Card];
        const FWeights Foot = Flutter.Weigh(Card, Part.Foot);
        const FWeights Tip = Flutter.Weigh(Card, Part.Centre);
        Sprays.Add(Foot.Joints[0]);
        const FBone& Twig = Flutter.Bones[Foot.Joints[0]];
        TestTrue(TEXT("a card is rigid on one twig"), Twig.bSpray && Foot.Values[0] == 1.f && Tip.Joints[0] == Foot.Joints[0]);
        TestTrue(TEXT("the twig has a wooden parent"), !Flutter.Bones[Twig.Parent].bSpray);
    }
    TestEqual(TEXT("nearby cards share the spray budget"), Sprays.Num(), 4);
    return true;
}
#endif
