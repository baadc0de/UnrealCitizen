#if WITH_DEV_AUTOMATION_TESTS
#include "UCValleyData.h"

#include "Misc/AutomationTest.h"
#include "Misc/SecureHash.h"
#include "SCMeshes.h"
#include "SCTerrainTile.h"
#include "StaticMeshOperations.h"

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
#endif
