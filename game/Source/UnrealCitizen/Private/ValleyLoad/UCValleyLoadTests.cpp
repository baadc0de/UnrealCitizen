#if WITH_DEV_AUTOMATION_TESTS
#include "UCValleyData.h"
#include "UCValleyLoad.h"

#include "Misc/AutomationTest.h"
#include "Misc/SecureHash.h"
#include "SCMeshes.h"
#include "SCTerrainTile.h"
#include "StaticMeshOperations.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCValleyReposeLegTest, "UnrealCitizen.ValleyLoad.ReposeLeg",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCValleyReposeLegTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("three re-poses at five-second intervals"), UCValleyLoad::LegDuration(TEXT("repose")), 20.0);
    TestEqual(TEXT("unknown leg is refused"), UCValleyLoad::LegDuration(TEXT("reposed")), 0.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCValleyFlightContentTest, "UnrealCitizen.ValleyLoad.FlightContent",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUCValleyFlightContentTest::RunTest(const FString&)
{
    FSCTerrainTile Base;
    Base.Quads = FUCValleyData::FlightQuads;
    Base.StepMm = FUCValleyData::FlightStepMm;
    Base.Heights.Init(0, FMath::Square(Base.Stride()));
    Base.Weights.Init(FColor(255, 0, 0, 0), Base.Heights.Num());
    FSHAHash Hashes[3];
    for (int32 I = 0; I < 3; ++I)
    {
        FSCTerrainTile Tile = Base;
        FUCValleyData::SaltFlightBorder(Tile, FGuid(1 + I / 2, 2, 3, 4), 2 + I % 2);
        for (int32 Y = 1; Y < Tile.Stride() - 1; ++Y)
            for (int32 X = 1; X < Tile.Stride() - 1; ++X)
                if (Tile.Heights[Y * Tile.Stride() + X] != 0)
                    return TestTrue(TEXT("The visible posts are unchanged"), false);
        FSCDerivedMesh Mesh;
        FString Error;
        if (!TestTrue(TEXT("The salted tile builds a description"), SCTerrainTile::Describe(Tile, Mesh, Error))) return false;
        Hashes[I] = FStaticMeshOperations::ComputeSHAHash(Mesh.Description);
    }
    TestTrue(TEXT("Two passes have different mesh content"), Hashes[0] != Hashes[1]);
    TestTrue(TEXT("Two sessions have different mesh content"), Hashes[0] != Hashes[2]);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCValleyCameraPathTest, "UnrealCitizen.ValleyLoad.CameraPath",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUCValleyCameraPathTest::RunTest(const FString&)
{
    const FVector2D Start(120, -400);
    const FVector2D Middle(1500, 1000);
    const FVector2D Step = FUCValleyData::WalkPoint(Start, Middle, 500);
    TestTrue(TEXT("The walk heads toward the middle in both axes"), Step.X > Start.X && Step.Y > Start.Y);
    TestEqual(TEXT("The walk stops in the scene"), FUCValleyData::WalkPoint(Start, Middle, 10000), Middle);
    TestEqual(TEXT("Far and edge use a middle complete row"), FUCValleyData::MiddleRowY(13, 4, 1000), 1000.0);
    TestEqual(TEXT("A partial first row still uses its centre line"), FUCValleyData::MiddleRowY(1, 1, 1000), 0.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCValleyFullCopiesTest, "UnrealCitizen.ValleyLoad.FullCopies",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUCValleyFullCopiesTest::RunTest(const FString&)
{
    const auto CountFull = [](int32 Copies, int32 Across, int32 FullCopies) {
        int32 Count = 0;
        for (int32 K = 0; K < Copies; ++K)
            Count += FUCValleyData::IsFullCopy(K, Copies, Across, FullCopies);
        return Count;
    };

    const int32 MiddleRow = FMath::RoundToInt(FUCValleyData::MiddleRowY(156, 13, 1));
    TestTrue(TEXT("The first copy is full"), FUCValleyData::IsFullCopy(0, 156, 13, 47));
    TestTrue(TEXT("The middle row starts with a full copy"), FUCValleyData::IsFullCopy(MiddleRow * 13, 156, 13, 47));
    TestEqual(TEXT("The million-plant layout keeps exactly 47 full copies"), CountFull(156, 13, 47), 47);

    TestTrue(TEXT("The partial last row keeps its first copy full"), FUCValleyData::IsFullCopy(12, 14, 4, 12));
    TestTrue(TEXT("The fourth column starts with a full copy after skipping the missing cell"), FUCValleyData::IsFullCopy(3, 14, 4, 12));
    TestEqual(TEXT("A partial last row keeps exactly the requested number of full copies"), CountFull(14, 4, 12), 12);
    return true;
}
#endif
