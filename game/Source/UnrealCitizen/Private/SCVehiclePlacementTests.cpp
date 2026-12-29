#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/BoxComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SCVehicle.h"
#include "SCVehicleInstances.h"
#include "SCViewerSubsystem.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectIterator.h"

namespace
{
void AddSolidBox(AActor* Actor, const FVector& Centre, const FVector& HalfSize)
{
    UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
    Actor->AddInstanceComponent(Box);
    if (USceneComponent* Root = Actor->GetRootComponent()) Box->SetupAttachment(Root);
    else Actor->SetRootComponent(Box);
    Box->SetRelativeLocation(Centre);
    Box->SetBoxExtent(HalfSize);
    Box->SetCollisionProfileName(TEXT("BlockAll"));
    Box->SetHiddenInGame(false);
    Box->SetVisibility(true);
    Box->SetCastShadow(true);
    Box->RegisterComponent();
}

bool SavePlacementLevel(const FString& Level, const FString& File, const FString& Entity)
{
    UPackage* Package = CreatePackage(*Level);
    UWorld* World = UWorld::CreateWorld(EWorldType::None, false, *FPackageName::GetShortName(Level), Package);
    World->SetFlags(RF_Public | RF_Standalone);
    ON_SCOPE_EXIT {
        World->ClearFlags(RF_Public | RF_Standalone);
        World->DestroyWorld(false);
    };
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    Ship->Manifest.Root.EntityName = Entity;
    AddSolidBox(Ship, FVector(0, 0, 50), FVector(100, 100, 50));
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    return UPackage::Save(Package, World, *File, Args).Result == ESavePackageResult::Success;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCVehicleExplicitPlacementTest, "SCBridge.Vehicles.ExplicitPlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCVehicleExplicitPlacementTest::RunTest(const FString&)
{
    const FString Fixture = TEXT("SCVehiclePlacement_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Mount = TEXT("/") + Fixture + TEXT("/");
    const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Tests") / Fixture) + TEXT("/");
    const FString Entity = TEXT("TestPlacementShip");
    const FString Level = Mount + Entity;
    const FString File = Directory / (Entity + FPackageName::GetMapPackageExtension());
    if (!TestTrue(TEXT("create the fixture directory"), IFileManager::Get().MakeDirectory(*Directory, true))) return false;
    FPackageName::RegisterMountPoint(Mount, Directory);
    ON_SCOPE_EXIT {
        // The editor keeps the streamed copies of a map (RF_Standalone), and stops at the next map load when it finds one.
        auto Copies = [&Mount] {
            TArray<UWorld*> Out;
            for (TObjectIterator<UWorld> It; It; ++It)
                if (It->GetPackage()->GetName().StartsWith(Mount)) Out.Add(*It);
            return Out;
        };
        for (UWorld* Copy : Copies()) Copy->ClearFlags(RF_Public | RF_Standalone);
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
        TestEqual(TEXT("no copy of the test level is left"), Copies().Num(), 0);
        IFileManager::Get().Delete(*File);
        IAssetRegistry::GetChecked().ScanModifiedAssetFiles({File});
        FPackageName::UnRegisterMountPoint(Mount, Directory);
        IFileManager::Get().DeleteDirectory(*Directory, false, false);
    };
    if (!TestTrue(TEXT("save the prepared test ship"), SavePlacementLevel(Level, File, Entity))) return false;
    IAssetRegistry::GetChecked().ScanFilesSynchronous({File}, /*bForceRescan=*/true);

    USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("headless viewer"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    Viewer->SetEnvironment(TEXT("none"));
    Viewer->SetStoredShipLevel(Entity, Level);
    UWorld* World = Viewer->GetGameInstance()->GetWorld();
    AActor* Floor = World->SpawnActor<AActor>();
    AddSolidBox(Floor, FVector(0, 0, -50), FVector(2000, 2000, 50));
    AddSolidBox(World->SpawnActor<AActor>(), FVector(800, 0, 150), FVector(10, 500, 150));
    AActor* Deck = World->SpawnActor<AActor>();
    AddSolidBox(Deck, FVector(1400, 240, 30), FVector(200, 100, 30));
    AddSolidBox(Deck, FVector(1400, -240, 30), FVector(200, 100, 30));

    auto Queue = [&](double X, double FloorZ = 0) {
        return Viewer->SpawnVehicleInstance(Entity, FTransform(FVector(X, 0, FloorZ)), true, Level);
    };
    auto Complete = [&] {
        for (int32 Step = 0; Step < 20 && Viewer->IsSpawningVehicles(); ++Step)
        {
            Viewer->GetVehicleInstanceSet()->Tick();
            World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
        }
        TestFalse(TEXT("all requests finished"), Viewer->IsSpawningVehicles());
    };
    auto Check = [&](int32 Id, ESCVehicleInstanceState State, const TCHAR* Reason) {
        const TArray<FSCVehicleInstanceInfo> Infos = Viewer->GetVehicleInstances();
        const FSCVehicleInstanceInfo* Info = Infos.FindByPredicate([Id](const FSCVehicleInstanceInfo& I) { return I.Id == Id; });
        if (!TestNotNull(TEXT("request is listed"), Info)) return;
        TestTrue(FString::Printf(TEXT("instance %d has the expected state (%s)"), Id, *Info->Error), Info->State == State);
        TestTrue(TEXT("instance reports the placement reason"), Reason ? Info->Error.Contains(Reason) : Info->Error.IsEmpty());
    };

    const int32 First = Queue(0), Simultaneous = Queue(0);
    Complete();
    Check(First, ESCVehicleInstanceState::Ready, nullptr);
    Check(Simultaneous, ESCVehicleInstanceState::Failed, TEXT("vehicle 1"));

    AddExpectedMessage(TEXT("Placement overlaps vehicle 1"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    TestTrue(TEXT("SpawnAt accepts the console command"), IConsoleManager::Get().ProcessUserConsoleInput(
        *FString::Printf(TEXT("sc.Vehicle.SpawnAt %s 0 0 0"), *Entity), *GLog, World));
    const int32 Beside = Queue(210, -1); // ten centimetres between the hulls, a centimetre into the pad
    const int32 Wall = Queue(800);
    const int32 Recess = Queue(1400);
    Complete();
    Check(Beside - 1, ESCVehicleInstanceState::Failed, TEXT("vehicle 1"));
    Check(Beside, ESCVehicleInstanceState::Ready, nullptr);
    Check(Wall, ESCVehicleInstanceState::Failed, TEXT("solid geometry"));
    Check(Recess, ESCVehicleInstanceState::Ready, nullptr);

    // The Garage can fill the loaded slot while keeping the extra ships. Its load report carries the same refusal.
    Floor->SetActorLocation(FVector(0, 0, -55)); // the map's floor datum used for retrieval without an authored bay
    TestTrue(TEXT("start a primary Garage retrieval"), Viewer->LoadGarageVehicle(Entity));
    TestFalse(TEXT("the primary Garage retrieval is refused"), Viewer->WaitForLoad(10));
    TestTrue(TEXT("the primary Garage retrieval failed"), Viewer->GetLastReport().Result == ESCLoadPhase::Failed);
    TestTrue(TEXT("the Garage can show the overlapping ship"), Viewer->GetLastReport().Error.Contains(TEXT("vehicle 1")));
    TestNull(TEXT("a refused primary did not become the loaded ship"), Viewer->GetVehicle());
    TestTrue(TEXT("clear the blocked bay"), Viewer->DestroyVehicleInstance(First));
    TestTrue(TEXT("the Garage can retrieve to the cleared bay"), Viewer->LoadGarageVehicle(Entity) && Viewer->WaitForLoad(10));
    TestNotNull(TEXT("the retrieved ship is now the primary"), Viewer->GetVehicle());
    return !HasAnyErrors();
}
#endif
