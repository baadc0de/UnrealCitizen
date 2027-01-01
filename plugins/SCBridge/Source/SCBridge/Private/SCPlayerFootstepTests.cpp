#if WITH_DEV_AUTOMATION_TESTS
#include "SCPlayerFootsteps.h"
#include "SCFootSurface.h"
#include "SCMeshes.h"
#include "SCPlayerKitData.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MaterialDomain.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ReferenceSkeleton.h"
#if WITH_EDITOR // for the test that saves a level
#include "Engine/Level.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Materials/MaterialInterfaceEngineData.h"
#include "Misc/PackageName.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerFootstepSurfaces, "SCBridge.Audio.StepSurfaces",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCPlayerFootstepSurfaces::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AActor* Floor = World->SpawnActor<AActor>();
    auto* Component = NewObject<UStaticMeshComponent>(Floor);
    Floor->SetRootComponent(Component);
    Floor->AddInstanceComponent(Component);

    FSCDerivedMesh Source;
    Source.PhysicsPositions = {{-90, -100, 0}, {-90, 100, 0}, {-1, -100, 0},
                               {1, -100, 0}, {1, 100, 0}, {90, -100, 0}};
    Source.PhysicsTriangles = {{0, 1, 2}, {3, 4, 5}};
    Source.PhysicsTriangleNodes = {0, 0};
    FSCDerivedMesh Untyped = FSCMeshes::SelectPhysics(Source, 0);
    Source.PhysicsMaterialSlots = {{4, NAME_None}, {9, NAME_None}}; // sparse source slots, in the same body
    Source.PhysicsTriangleMaterials = {0, 1};
    FSCDerivedMesh Mesh = FSCMeshes::SelectPhysics(Source, 0);
    if (!TestEqual(TEXT("one dense collision slot per source material"), Mesh.PhysicsMaterialSlots.Num(), 2)) return false;
    TestEqual(TEXT("first source slot"), Mesh.PhysicsMaterialSlots[0].SourceSlot, 4);
    TestEqual(TEXT("second source slot"), Mesh.PhysicsMaterialSlots[1].SourceSlot, 9);
    FString Error;
    if (!TestTrue(TEXT("derive exact collision: ") + Error, FSCMeshes::DeriveCollision(Mesh, Error))) return false;
    if (!TestTrue(TEXT("derive untyped collision: ") + Error, FSCMeshes::DeriveCollision(Untyped, Error))) return false;
    TestEqual(TEXT("surface slots add no bytes to the serialized triangle BVH"), Mesh.CollisionBytes.Num(), Untyped.CollisionBytes.Num());
    AddInfo(FString::Printf(TEXT("Collision BVH uses %d bytes with either one or two materials. Each extra static slot is %d bytes before allocation overhead."),
        Mesh.CollisionBytes.Num(), int32(sizeof(FStaticMaterial))));
    FSCMeshBuildStats Stats;
    UStaticMesh* Asset = FSCMeshes::Instantiate(Mesh, Floor, NAME_None, true, nullptr, Stats, Error);
    if (!TestNotNull(TEXT("instantiate collision: ") + Error, Asset)) return false;
    Component->SetStaticMesh(Asset);
    Component->SetCollisionProfileName(TEXT("BlockAll"));

    const FName Types[2] = {TEXT("synthetic_left"), TEXT("synthetic_right")};
    for (int32 I = 0; I < UE_ARRAY_COUNT(Types); ++I)
    {
        auto* Physical = NewObject<USCFootSurface>(Floor);
        Physical->Surface = Types[I];
        auto* Material = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), Floor);
        USCFootSurface::Bind(*Material, Physical);
        Component->SetMaterial(I, Material);
    }
    Component->RegisterComponent();
    const TArray<UPhysicalMaterial*> Bound = Component->GetBodyInstance()->GetComplexPhysicalMaterials();
    if (!TestEqual(TEXT("collision uses two physical materials"), Bound.Num(), 2)) return false;
    for (int32 I = 0; I < Bound.Num(); ++I)
    {
        const auto* Material = Cast<USCFootSurface>(Bound[I]);
        if (!TestNotNull(TEXT("mesh material slot has an authored physical material"), Material)) return false;
        TestEqual(TEXT("material assignment is in source slot order"), Material->Surface, Types[I]);
    }
    World->Tick(LEVELTICK_All, 1.f / 60.f); // publish the newly created materials to Chaos scene queries

    FSCFootstepDefinition D;
    D.MovementCm = 2.; D.RotationRadians = 0.1; D.HeightCm = 20.;
    D.Bones = {TEXT("a"), TEXT("b")};
    D.DefaultSurface = TEXT("synthetic_default");
    D.Surfaces.Add(Types[0], {TEXT("left_down"), TEXT("left_up")});
    D.Surfaces.Add(Types[1], {TEXT("right_down"), TEXT("right_up")});

    const double Height[] = {5., 5., 8., 13., 11., 14., 13., 6., 5., 5., 5.};
    const double Advance[] = {0., 0., 4., 8., 12., 16., 20., 22., 19., 16., 14.};
    FSCFootContact Feet[2];
    TArray<FString> Posted;
    int32 Traces = 0;
    auto Cycle = [&](bool bWalking)
    {
        for (int32 Frame = 0; Frame < UE_ARRAY_COUNT(Height); ++Frame)
            for (int32 Foot = 0; Foot < UE_ARRAY_COUNT(Feet); ++Foot)
            {
                const FVector At(Foot == 0 ? -70. : 20., -50. + Advance[Frame], Height[Frame]);
                if (Feet[Foot].Advance(D, FTransform(At), FVector::YAxisVector, bWalking) != ESCFootContact::Plant) continue;
                ++Traces;
                TestEqual(TEXT("plant comes after the forward swing"), Frame, 8);
                FCollisionQueryParams Query(SCENE_QUERY_STAT(SCFootstepTest), true);
                Query.bReturnPhysicalMaterial = true;
                FHitResult Hit;
                const FVector Ray(0, 0, D.HeightCm);
                if (!TestTrue(TEXT("foot hits the exact collider"), World->LineTraceSingleByChannel(Hit, At + Ray, At - Ray, ECC_Pawn, Query)))
                    continue;
                const FName Surface = USCFootSurface::FromHit(Hit, D.DefaultSurface);
                TestEqual(FString::Printf(TEXT("face returns its own surface (physical material %s)"), *GetNameSafe(Hit.PhysMaterial.Get())), Surface, Types[Foot]);
                if (const auto* Trigger = D.Surfaces.Find(Surface)) Posted.Add(Trigger->Down);
            }
    };
    Cycle(true);
    Cycle(false); // moving pose but no ground travel, as when turning in place
    TestEqual(TEXT("one trace per contact"), Traces, 2);
    TestEqual(TEXT("one heel sound per foot from the right surface"), Posted, TArray<FString>({TEXT("left_down"), TEXT("right_down")}));
    AActor* Crate = World->SpawnActor<AActor>();
    auto* Box = NewObject<UBoxComponent>(Crate);
    Crate->SetRootComponent(Box);
    Box->SetBoxExtent(FVector(40, 40, 5));
    Box->SetCollisionProfileName(TEXT("BlockAll"));
    Box->RegisterComponent();
    Crate->SetActorLocation(FVector(150, -50, -5));
    World->Tick(LEVELTICK_All, 1.f / 60.f);

    D.Surfaces.Add(D.DefaultSurface, {TEXT("default_down"), TEXT("default_up")});
    const FName Unmapped = TEXT("synthetic_unmapped");
    const auto CheckFallback = [&](double X, FName ExpectedType)
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(SCFootstepTest), true);
        Query.bReturnPhysicalMaterial = true;
        FHitResult Hit;
        if (!TestTrue(TEXT("hit a real fallback collider"), World->LineTraceSingleByChannel(
            Hit, FVector(X, -50, 20), FVector(X, -50, -20), ECC_Pawn, Query))) return;
        const FName Detected = USCFootSurface::FromHit(Hit, NAME_None);
        TestEqual(TEXT("raw floor surface"), Detected, ExpectedType);
        const FName Surface = D.ResolveSurface(Detected);
        TestEqual(TEXT("floor uses the foley fallback row"), Surface, D.DefaultSurface);
        const auto* Cues = D.Surfaces.Find(Surface);
        if (TestNotNull(TEXT("fallback row has a cue pair"), Cues))
        {
            TestEqual(TEXT("fallback heel sound"), Cues->Down, FString(TEXT("default_down")));
            TestEqual(TEXT("fallback lift sound"), Cues->Up, FString(TEXT("default_up")));
        }
    };
    CheckFallback(150, NAME_None);
    CastChecked<USCFootSurface>(Bound[1])->Surface = Unmapped;
    CheckFallback(20, Unmapped);
    CastChecked<USCFootSurface>(Bound[1])->Surface = Types[1];

    FSCPlayerKit Kit;
    Kit.Footsteps = D;
    TArray<uint8> Bytes;
    USCPlayerKitData::WritePayload(Kit, {}, Bytes);
    TSharedPtr<const FSCPlayerKit> Read;
    TSharedPtr<const FSCPlayerClipMap> Clips;
    if (TestTrue(TEXT("prepared kit round trip"), USCPlayerKitData::ReadPayload(USCPlayerKitData::Version, Bytes, Read, Clips)))
        TestEqual(TEXT("prepared kit keeps the surface trigger"), Read->Footsteps.Surfaces.FindChecked(Types[1]).Down, FString(TEXT("right_down")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerFootstepParameters, "SCBridge.Audio.StepParameters",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCPlayerFootstepParameters::RunTest(const FString&)
{
    const auto Object = MakeShared<FJsonObject>();
    Object->SetStringField(TEXT("definition"), TEXT("test_footwear"));
    Object->SetStringField(TEXT("default_surface"), TEXT("test_default"));
    Object->SetStringField(TEXT("playerViewRotationRTPCName"), TEXT("authored_yaw_rate"));
    Object->SetNumberField(TEXT("footMovementThreshold"), 0.01);
    Object->SetNumberField(TEXT("footRotationThreshold"), 10.);
    Object->SetNumberField(TEXT("relativeSpeedThreshold"), 0.01);
    Object->SetNumberField(TEXT("heightThreshold"), 0.3);
    Object->SetNumberField(TEXT("velocityRTPCMinimum"), 0.);
    Object->SetNumberField(TEXT("velocityRTPCMaximum"), 5.);
    Object->SetArrayField(TEXT("footBones"), {MakeShared<FJsonValueString>(TEXT("a")), MakeShared<FJsonValueString>(TEXT("b"))});
    const auto SurfaceMap = MakeShared<FJsonObject>();
    SurfaceMap->SetArrayField(TEXT("audioSurfaces"), {});
    Object->SetObjectField(TEXT("surfaceMap"), SurfaceMap);
    const auto Takeoff = MakeShared<FJsonObject>();
    const auto TakeoffSound = MakeShared<FJsonObject>();
    TakeoffSound->SetStringField(TEXT("trigger"), TEXT("authored_jump"));
    TakeoffSound->SetStringField(TEXT("bone"), TEXT("spine"));
    Takeoff->SetObjectField(TEXT("first_person"), TakeoffSound);
    Object->SetObjectField(TEXT("jump_takeoff"), Takeoff);

    FSCPlayerKit Kit;
    if (!TestTrue(TEXT("parse authored pose parameter"), FSCFootstepDefinition::Parse(Object, Kit.Footsteps))) return false;
    TArray<uint8> Bytes;
    USCPlayerKitData::WritePayload(Kit, {}, Bytes);
    TSharedPtr<const FSCPlayerKit> Read;
    TSharedPtr<const FSCPlayerClipMap> Clips;
    if (!TestTrue(TEXT("prepared kit round trip"), USCPlayerKitData::ReadPayload(USCPlayerKitData::Version, Bytes, Read, Clips))) return false;
    TestEqual(TEXT("prepared kit retains the authored rotation parameter name"), Read->Footsteps.ViewRotationParameter, FString(TEXT("authored_yaw_rate")));
    TestEqual(TEXT("prepared kit retains the jump cue"), Read->Footsteps.JumpTakeoff.FirstPerson.Trigger, FString(TEXT("authored_jump")));

    const auto CheckPost = [&](bool bLocal, bool bFirstPerson, bool bCrouched, float YawRate, float Perspective, float Stance, float Rotation)
    {
        TMap<FString, float> Parameters{{TEXT("other"), 0.5f}};
        Read->Footsteps.SetPoseParameters(Parameters, bLocal, bFirstPerson, bCrouched, YawRate);
        TestEqual(TEXT("post carries the perspective"), Parameters.FindRef(TEXT("SC_Local_Perspective")), Perspective);
        TestEqual(TEXT("post carries the stance"), Parameters.FindRef(TEXT("Actor_Stance")), Stance);
        const float* ActualRotation = Parameters.Find(TEXT("authored_yaw_rate"));
        TestTrue(TEXT("post carries the absolute view yaw rate in degrees per second"), ActualRotation && FMath::IsNearlyEqual(*ActualRotation, Rotation));
        TestEqual(TEXT("other post parameters retain their values"), Parameters.FindRef(TEXT("other")), 0.5f);
    };
    CheckPost(true, true, false, 0.f, 1.f, 1.f, 0.f);
    CheckPost(true, false, true, -UE_HALF_PI, 2.f, 2.f, 90.f);
    CheckPost(false, true, false, UE_HALF_PI, 0.f, 1.f, 90.f);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerLadderFootsteps, "SCBridge.Audio.LadderFootsteps",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCPlayerLadderFootsteps::RunTest(const FString&)
{
    FSCFootstepDefinition D;
    D.MovementCm = 1.;
    D.HeightCm = 30.;
    D.RotationRadians = FMath::DegreesToRadians(10.);
    // Approximate a climb swing in rung coordinates. The ankle rises, reaches toward the ladder, then settles.
    const FVector ClimbPose[] = {{0, 0, 15}, {0, -1, 14}, {0, 7, 21}, {0, 33, 26},
                                 {0, 38, 18}, {0, 34, 14}, {0, 20, 12}, {0, 0, 15}};
    auto Plants = [&](bool bActionPose, bool bOnGround)
    {
        FSCFootContact Foot;
        int32 Count = 0;
        const bool bTracking = FSCFootContact::CanTrack(bActionPose, bOnGround);
        for (const FVector& Sample : ClimbPose)
            if (Foot.Advance(D, FTransform(Sample), FVector::YAxisVector, bTracking) == ESCFootContact::Plant) ++Count;
        return Count;
    };
    TestEqual(TEXT("the motion can produce a plant in the walking detector"), Plants(false, true), 1);
    TestEqual(TEXT("a climb action emits no walking contact"), Plants(true, false), 0);
    TestEqual(TEXT("a mount action with a ground base emits no walking contact"), Plants(true, true), 0);
    TestEqual(TEXT("an airborne locomotion pose emits no walking contact"), Plants(false, false), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerStepTravelTest, "SCBridge.Audio.StepTravel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerStepTravelTest::RunTest(const FString&)
{
    FSCPlayerKit Kit;
    Kit.RootMotionBone = TEXT("Root");
    Kit.CameraBone = TEXT("Eye");
    FReferenceSkeleton Ref;
    {
        FReferenceSkeletonModifier Bones(Ref, nullptr);
        Bones.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform(FRotator(-90, 0, 0)));
        Bones.Add(FMeshBoneInfo(TEXT("Eye"), TEXT("Eye"), 0), FTransform::Identity);
    }
    auto& State = Kit.States.AddDefaulted_GetRef();
    State.Stance = FSCPlayerAnimator::StandTag;
    State.bFirstPerson = true;
    auto& Motion = State.Fragments.AddDefaulted_GetRef();
    Motion.Fragment = FSCPlayerAnimator::MoveFragment;
    Motion.Layers.AddDefaulted_GetRef().BlendSpace = TEXT("reverse");
    auto& Space = Kit.BlendSpaces.Add(TEXT("reverse"));
    Space.Dimensions = {{TEXT("MoveSpeed"), 1, 3}, {TEXT("TravelAngle"), -UE_PI, UE_PI}};
    Space.Examples = {{TEXT("walk"), {1, UE_PI}}, {TEXT("walk"), {3, UE_PI}}};
    Space.Faces = {{0, 1}};
    auto Clip = MakeShared<FSCPlayerClip>();
    Clip->Duration = 1.f;
    FSCPlayerAnimator Animator;
    FString Error;
    if (!TestTrue(TEXT("initialize the synthetic animator"), Animator.Init(Kit, Ref, {{TEXT("walk"), Clip}}, Error))) return false;
    FSCAnimatorInput Input;
    Input.Speed = 2.f;
    Input.TravelAngle = UE_HALF_PI; // the space can only play its authored backward examples
    Animator.Tick(Input);
    TestTrue(TEXT("step contact uses the backward clip direction"), Animator.FootTravelDirection().Dot(Animator.Forward()) < -.99);
    return !HasAnyErrors();
}

#if WITH_EDITOR // only the editor can give a material constant its parent and save it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPreparedFootstepSurfaces, "SCBridge.Audio.PreparedStepSurfaces",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCPreparedFootstepSurfaces::RunTest(const FString&)
{
    const FString Name = TEXT("StepSurfaces_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString LongName = TEXT("/Game/SCTests/") + Name;
    const FString File = FPackageName::LongPackageNameToFilename(LongName, FPackageName::GetMapPackageExtension());
    UPackage* Package = CreatePackage(*LongName);
    UPackage* Loaded = nullptr;
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*Name), Package);
    if (!TestNotNull(TEXT("create test level"), World)) return false;
    World->SetFlags(RF_Public | RF_Standalone);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        ResetLoaders(Package);
        if (Loaded) ResetLoaders(Loaded);
        // The editor starts a loaded level's subsystems: stop them here, not in the next garbage collection of another test.
        if (UWorld* Read = Loaded ? UWorld::FindWorldInPackage(Loaded) : nullptr; Read && Read->IsInitialized()) Read->CleanupWorld();
        IFileManager::Get().Delete(*File, false, true, true);
    };

    AActor* Floor = World->SpawnActor<AActor>();
    auto* Component = NewObject<UStaticMeshComponent>(Floor, TEXT("TestFootFloor"));
    Floor->SetRootComponent(Component);
    Floor->AddInstanceComponent(Component);
    auto* Surface = NewObject<USCFootSurface>(Package, TEXT("FloorSurface"), RF_Public | RF_Standalone);
    Surface->Surface = TEXT("synthetic_felt");
    auto* Material = NewObject<UMaterialInstanceConstant>(Package, TEXT("FloorMaterial"), RF_Public | RF_Standalone);
    Material->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(UMaterial::GetDefaultMaterial(MD_Surface));
    USCFootSurface::Bind(*Material, Surface);
    Component->SetMaterial(0, Material);
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (!TestTrue(TEXT("save level with its surface material"), UPackage::SavePackage(Package, World, *File, Args))) return false;
    ResetLoaders(Package);
    Package->Rename(*FString::Printf(TEXT("/Temp/%s_Original"), *Name), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);

    Loaded = LoadPackage(nullptr, *LongName, LOAD_None);
    if (!TestNotNull(TEXT("reload test level"), Loaded)) return false;
    UWorld* ReadWorld = UWorld::FindWorldInPackage(Loaded);
    if (!TestNotNull(TEXT("loaded world"), ReadWorld)) return false;
    for (AActor* Actor : ReadWorld->PersistentLevel->Actors)
        if (const auto* Read = Actor ? Cast<UStaticMeshComponent>(Actor->GetRootComponent()) : nullptr;
            Read && Read->GetFName() == TEXT("TestFootFloor"))
        {
            const auto* SavedMaterial = Cast<UMaterialInstanceConstant>(Read->GetMaterial(0));
            if (!TestNotNull(TEXT("cooked material in the reloaded slot"), SavedMaterial)) return false;
            const auto* SavedSurface = Cast<USCFootSurface>(SavedMaterial->GetPartial<FMaterialInterfaceEngineData>().GetPhysicalMaterial());
            if (!TestNotNull(TEXT("reloaded physical material"), SavedSurface)) return false;
            TestTrue(TEXT("physical material came from disk"), SavedSurface != Surface);
            return TestEqual(TEXT("level kept the surface name"), SavedSurface->Surface, Surface->Surface);
        }
    AddError(TEXT("floor component not found in the reloaded level"));
    return false;
}
#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
