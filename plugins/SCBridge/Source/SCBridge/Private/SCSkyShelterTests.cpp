// SCBridge.Weather.Shelter: sky-openness basis/snap/border/far-origin LWC arithmetic, recapture rate-limit and
// 2 s refresh rules, isolated canopy depth proxies, MPC_SCWeather reset and debug view (WP-Y6 PR 1). Stand-in geometry only.
#include "SCOutdoors.h"
#include "SCRigComponent.h"
#include "SCSky.h"
#include "SCSkyShelter.h"
#include "SCVehicle.h"
#include "Components/PostProcessComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
struct FShelterTestWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("SCShelterTest"));
    FShelterTestWorld()
    {
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->InitializeActorsForPlay(FURL());
    }
    ~FShelterTestWorld()
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }
};

UStaticMeshComponent* AddBox(AActor* Owner, USceneComponent* Parent, const FVector& RelLoc, const FVector& SizeCm,
                             UMaterialInterface* Mat = nullptr, bool bExteriorChannel = true)
{
    auto* Comp = NewObject<UStaticMeshComponent>(Owner, NAME_None, RF_Transient);
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    Comp->SetStaticMesh(Cube);
    Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Comp->SetLightingChannels(bExteriorChannel, !bExteriorChannel, false);
    if (Mat) Comp->SetMaterial(0, Mat);
    if (Parent) Comp->SetupAttachment(Parent);
    Comp->SetRelativeLocation(RelLoc);
    // BasicShapes/Cube is 100 cm on a side.
    Comp->SetRelativeScale3D(SizeCm / 100.0);
    Comp->RegisterComponent();
    Owner->AddInstanceComponent(Comp);
    return Comp;
}

bool MpcAllZero(UWorld* World)
{
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Mpc) return true;
    auto* Inst = World->GetParameterCollectionInstance(Mpc);
    if (!Inst) return false;
    for (const FCollectionScalarParameter& P : Mpc->ScalarParameters)
    {
        float V = 1.f;
        if (!Inst->GetScalarParameterValue(P.ParameterName, V) || !FMath::IsNearlyZero(V)) return false;
    }
    for (const FCollectionVectorParameter& P : Mpc->VectorParameters)
    {
        FLinearColor C(1.f, 1.f, 1.f, 1.f);
        if (!Inst->GetVectorParameterValue(P.ParameterName, C) || !C.Equals(FLinearColor(0.f, 0.f, 0.f, 0.f), 1e-5f))
            return false;
    }
    return true;
}

float MpcScalar(UWorld* World, const TCHAR* Name)
{
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    auto* Inst = World && Mpc ? World->GetParameterCollectionInstance(Mpc) : nullptr;
    float V = -999.f;
    if (Inst) Inst->GetScalarParameterValue(Name, V);
    return V;
}

FLinearColor MpcVector(UWorld* World, const TCHAR* Name)
{
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    auto* Inst = World && Mpc ? World->GetParameterCollectionInstance(Mpc) : nullptr;
    FLinearColor V(0, 0, 0, 0);
    if (Inst) Inst->GetVectorParameterValue(Name, V);
    return V;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCWeatherShelterTest, "SCBridge.Weather.Shelter",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCWeatherShelterTest::RunTest(const FString&)
{
    // 1. Cooked plugin assets under /SCBridge/Materials.
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath);
    auto* RT = LoadObject<UTextureRenderTarget2D>(nullptr, FSCSkyShelter::RenderTargetPath);
    auto* DebugMat = LoadObject<UMaterialInterface>(nullptr, FSCSkyShelter::DebugMaterialPath);
    TestNotNull(TEXT("MPC_SCWeather asset exists"), Mpc);
    TestNotNull(TEXT("RT_SC_SkyShelter asset exists"), RT);
    TestNotNull(TEXT("M_SC_ShelterDebug asset exists"), DebugMat);
    if (RT)
    {
        TestEqual(TEXT("RT_SC_SkyShelter uses R32f format"), int32(RT->GetFormat()), int32(PF_R32_FLOAT));
    }

    // 2. Basis, whole-texel snap, border, and float32 material arithmetic at 1e9 cm in a rotated basis.
    {
        TestNearlyEqual(TEXT("snap step is exactly 16 texels (2.5 m)"), FSCSkyShelter::SnapStepCm, 250.0, 1e-9);
        const FVector RotUp = FVector(1.0, 2.0, 3.0).GetSafeNormal();
        const FSCSkyShelterBasis RefFrame = FSCSkyShelterBasis::Make(RotUp, FVector::ZeroVector, FSCSkyShelter::DefaultWidthCm,
                                                                     FSCSkyShelter::DefaultTopOffsetCm, FSCSkyShelter::DefaultSpanCm,
                                                                     FSCSkyShelter::DefaultBiasCm);
        TestNearlyEqual(TEXT("Right perpendicular to Up"), RefFrame.Right | RefFrame.Up, 0.0, 1e-6);
        TestNearlyEqual(TEXT("Forward perpendicular to Up"), RefFrame.Forward | RefFrame.Up, 0.0, 1e-6);
        TestNearlyEqual(TEXT("Right perpendicular to Forward"), RefFrame.Right | RefFrame.Forward, 0.0, 1e-6);
        TestTrue(TEXT("capture camera looks along -Up"), RefFrame.CameraRotation().Vector().Equals(-RefFrame.Up, 1e-4));

        // Whole-texel snap invariance: crossing a snap boundary shifts a fixed point by exactly 16.0 texels.
        const FVector BaseOrigin = FSCSkyShelterBasis::Snap(FVector(100, -100, 50), RefFrame.Right, RefFrame.Forward, RefFrame.Up,
                                                            FSCSkyShelter::SnapStepCm, FSCSkyShelter::VerticalSnapCm);
        const FVector NextOrigin = FSCSkyShelterBasis::Snap(BaseOrigin + RefFrame.Right * 260.0 + RefFrame.Forward * 260.0,
                                                            RefFrame.Right, RefFrame.Forward, RefFrame.Up,
                                                            FSCSkyShelter::SnapStepCm, FSCSkyShelter::VerticalSnapCm);
        const FSCSkyShelterBasis B0 = FSCSkyShelterBasis::Make(RotUp, BaseOrigin, FSCSkyShelter::DefaultWidthCm,
                                                               FSCSkyShelter::DefaultTopOffsetCm, FSCSkyShelter::DefaultSpanCm,
                                                               FSCSkyShelter::DefaultBiasCm);
        const FSCSkyShelterBasis B1 = FSCSkyShelterBasis::Make(RotUp, NextOrigin, FSCSkyShelter::DefaultWidthCm,
                                                               FSCSkyShelter::DefaultTopOffsetCm, FSCSkyShelter::DefaultSpanCm,
                                                               FSCSkyShelter::DefaultBiasCm);
        const FVector FixedPt = BaseOrigin + RefFrame.Right * 513.7 + RefFrame.Forward * (-211.3) + RefFrame.Up * 120.0;
        FVector2D UV0, UV1;
        double H0 = 0.0, H1 = 0.0;
        TestTrue(TEXT("fixed point inside B0"), B0.Project(FixedPt, UV0, H0));
        TestTrue(TEXT("fixed point inside B1"), B1.Project(FixedPt, UV1, H1));
        const FVector2D TexelDelta = (UV0 - UV1) * double(FSCSkyShelter::Resolution);
        TestNearlyEqual(TEXT("snap shifts U by whole texels (16)"), TexelDelta.X, double(FSCSkyShelter::SnapTexels), 1e-6);
        TestNearlyEqual(TEXT("snap shifts V by whole texels (16)"), TexelDelta.Y, double(FSCSkyShelter::SnapTexels), 1e-6);

        // Border checks.
        FVector2D UVBorder;
        double HBorder = 0.0;
        TestTrue(TEXT("point just inside 80 m border projects"),
                 B0.Project(BaseOrigin + B0.Right * 3990.0 - B0.Forward * 3990.0, UVBorder, HBorder));
        TestFalse(TEXT("point outside 80 m border rejected"),
                  B0.Project(BaseOrigin + B0.Right * 4010.0, UVBorder, HBorder));

        // Far-origin test at 1e9 cm (10,000 km) in rotated basis: replicate exact float32 material WSSubtract arithmetic.
        const FVector FarCam(1.0e9 + 12345.67, -1.0e9 - 54321.12, 0.7e9 + 9876.54);
        const FVector FarOrigin = FSCSkyShelterBasis::Snap(FarCam, RefFrame.Right, RefFrame.Forward, RefFrame.Up,
                                                           FSCSkyShelter::SnapStepCm, FSCSkyShelter::VerticalSnapCm);
        const FSCSkyShelterBasis FarBasis = FSCSkyShelterBasis::Make(RotUp, FarOrigin, FSCSkyShelter::DefaultWidthCm,
                                                                     FSCSkyShelter::DefaultTopOffsetCm, FSCSkyShelter::DefaultSpanCm,
                                                                     FSCSkyShelter::DefaultBiasCm);
        FVector3f OriginHi, OriginLo;
        FSCSkyShelterBasis::SplitOrigin(FarOrigin, OriginHi, OriginLo);
        // Coarse part is an exact multiple of 65536 cm (zero float32 rounding); both halves reconstruct FarOrigin to < 0.01 cm.
        TestTrue(TEXT("two-part origin reconstructs 1e9 cm origin to sub-mm"),
                 (FVector(OriginHi) + FVector(OriginLo)).Equals(FarOrigin, 0.01));

        const FVector FarPt = FarOrigin + FarBasis.Right * 1234.56 - FarBasis.Forward * 2345.67 + FarBasis.Up * 345.67;
        FVector2D ExpectedUV;
        double ExpectedH = 0.0;
        TestTrue(TEXT("far point inside window"), FarBasis.Project(FarPt, ExpectedUV, ExpectedH));

        // Mirror UE6 LWC WorldPos (FDFVector3 high+low) followed by WSSubtract(WSSubtract(Pos, OriginHi), OriginLo) in float32.
        const FVector3f PosHi(float(FarPt.X), float(FarPt.Y), float(FarPt.Z));
        const FVector3f PosLo(float(FarPt.X - double(PosHi.X)), float(FarPt.Y - double(PosHi.Y)), float(FarPt.Z - double(PosHi.Z)));
        const FVector3f Step1 = (PosHi - OriginHi) + PosLo;
        const FVector3f RelF = Step1 - OriginLo;
        const FVector3f RightF(float(FarBasis.Right.X), float(FarBasis.Right.Y), float(FarBasis.Right.Z));
        const FVector3f ForwardF(float(FarBasis.Forward.X), float(FarBasis.Forward.Y), float(FarBasis.Forward.Z));
        const FVector3f UpF(float(FarBasis.Up.X), float(FarBasis.Up.Y), float(FarBasis.Up.Z));
        const float InvWidthF = 1.f / FarBasis.WidthCm;
        const float ShaderU = FVector3f::DotProduct(RelF, RightF) * InvWidthF + 0.5f;
        const float ShaderV = FVector3f::DotProduct(RelF, ForwardF) * InvWidthF + 0.5f;
        const float ShaderH = FVector3f::DotProduct(RelF, UpF);
        TestNearlyEqual(TEXT("float32 shader U matches double at 1e9 cm"), double(ShaderU), ExpectedUV.X, 1e-4);
        TestNearlyEqual(TEXT("float32 shader V matches double at 1e9 cm"), double(ShaderV), ExpectedUV.Y, 1e-4);
        TestNearlyEqual(TEXT("float32 shader H matches double at 1e9 cm"), double(ShaderH), ExpectedH, 0.1);
    }

    IConsoleVariable* DebugVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Weather.ShelterView"));
    if (DebugVar) DebugVar->Set(0, ECVF_SetByConsole);

    FShelterTestWorld Env;
    UWorld* World = Env.World;

    // Stand-in ship inside the capture window, plus a far ship outside the 80 m window.
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    USceneComponent* ShipRoot = Ship->GetRootComponent();
    if (!ShipRoot)
    {
        ShipRoot = NewObject<USceneComponent>(Ship, TEXT("ShipRoot"), RF_Transient);
        Ship->SetRootComponent(ShipRoot);
        ShipRoot->RegisterComponent();
    }
    UMaterialInterface* GlassMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_Glass.M_SC_Glass"));
    TestNotNull(TEXT("M_SC_Glass master loads"), GlassMat);

    UStaticMeshComponent* Hull = AddBox(Ship, ShipRoot, FVector(0, 0, 300), FVector(600, 400, 40));
    UStaticMeshComponent* Canopy = AddBox(Ship, ShipRoot, FVector(450, 0, 300), FVector(300, 300, 15), GlassMat, /*bExterior=*/true);
    AddBox(Ship, ShipRoot, FVector(-100, 0, 150), FVector(100, 100, 10), GlassMat, /*bExterior=*/false); // interior non-canopy
    UMaterialInstanceDynamic* CanopyMid = UMaterialInstanceDynamic::Create(GlassMat, Ship);
    CanopyMid->SetVectorParameterValue(TEXT("SpecularColor"), FLinearColor(0.f, 0.f, 0.f, 1.f));
    AddBox(Ship, ShipRoot, FVector(650, 0, 290), FVector(120, 200, 10), CanopyMid, /*bExterior=*/false); // channel-1 authored canopy

    ASCVehicle* FarShip = World->SpawnActor<ASCVehicle>();
    USceneComponent* FarRoot = FarShip->GetRootComponent();
    if (!FarRoot)
    {
        FarRoot = NewObject<USceneComponent>(FarShip, TEXT("FarRoot"), RF_Transient);
        FarShip->SetRootComponent(FarRoot);
        FarRoot->RegisterComponent();
    }
    FarShip->SetActorLocation(FVector(15000, 0, 0)); // 150 m away (outside 80 m window)
    AddBox(FarShip, FarRoot, FVector(0, 0, 300), FVector(600, 400, 40));

    // Helper: 3-bone rig whose outer bone dominates bounds while an inner door bone can move with unchanged bounds.
    auto AddTestRig = [](ASCVehicle* Owner, USceneComponent* Parent, const FVector& RelLoc) -> USCRigComponent* {
        FReferenceSkeleton Ref;
        {
            FReferenceSkeletonModifier Edit(Ref, nullptr);
            Edit.Add({TEXT("Root"), TEXT("Root"), INDEX_NONE}, FTransform::Identity);
            Edit.Add({TEXT("Outer"), TEXT("Outer"), 0}, FTransform(FVector(500, 0, 0)));
            Edit.Add({TEXT("InnerDoor"), TEXT("InnerDoor"), 0}, FTransform(FVector(50, 0, 0)));
        }
        auto* Mesh = NewObject<USkeletalMesh>(GetTransientPackage());
        Mesh->SetRefSkeleton(Ref);
        Mesh->SetImportedBounds(FBoxSphereBounds(FBox(FVector(-500, -200, -200), FVector(500, 200, 200))));
        auto* Rig = NewObject<USCRigComponent>(Owner, NAME_None, RF_Transient);
        Rig->SetupAttachment(Parent);
        Rig->SetRelativeLocation(RelLoc);
        Rig->SetSkeletalMeshAsset(Mesh);
        Rig->RegisterComponent();
        Owner->AddInstanceComponent(Rig);
        Rig->ResetPose();
        // Extend the outer bone so its union dominates the rig's bounds while InnerDoor moves inside them.
        Rig->LocalPose[1].SetLocation(FVector(600, 100, 0));
        Rig->RefreshBoneTransforms();
        return Rig;
    };
    USCRigComponent* DoorRig = AddTestRig(Ship, ShipRoot, FVector(0, 0, 250));
    USCRigComponent* FarRig = AddTestRig(FarShip, FarRoot, FVector(0, 0, 250));

    // 3. Dry weathers: no capture, no proxies, MPC_SCWeather zero.
    FSCOutdoors Outdoors;
    Outdoors.Enter(*World, 0.0);
    const FSCSkyShelter& Shelter = Outdoors.GetSky().GetShelter();
    auto TickView = [&](const FVector& Pos, double TimeSec) {
        World->TimeSeconds = TimeSec;
        Outdoors.UpdateView(Pos);
    };
    for (ESCSkyWeather Dry : {ESCSkyWeather::Clear, ESCSkyWeather::Broken, ESCSkyWeather::Deck})
    {
        Outdoors.SetWeather(Dry, false);
        TickView(FVector(0, 0, 180), 0.0);
        TestFalse(TEXT("dry weather leaves shelter inactive"), Shelter.IsActive());
        TestNull(TEXT("dry weather spawns no scene capture"), Shelter.GetCapture());
        TestEqual(TEXT("dry weather spawns no glass proxies"), Shelter.GetGlassProxyCount(), 0);
        TestTrue(TEXT("dry weather keeps MPC_SCWeather zero"), MpcAllZero(World));
    }
    TestEqual(TEXT("dry weathers trigger zero captures"), Shelter.GetCaptureCount(), 0);

    // 4. Storm activation, capture config, and proxy isolation.
    World->TimeSeconds = 10.0;
    Outdoors.SetWeather(ESCSkyWeather::Storm, false);
    TickView(FVector(50, 50, 180), 10.0);
    TestTrue(TEXT("storm activates shelter"), Shelter.IsActive());
    if (TestNotNull(TEXT("storm spawns scene capture"), Shelter.GetCapture()))
    {
        TestFalse(TEXT("uses standalone capture (bRenderInMainRenderer=false)"), Shelter.GetCapture()->bRenderInMainRenderer);
        TestEqual(TEXT("uses orthographic projection"), int32(Shelter.GetCapture()->ProjectionType),
                  int32(ECameraProjectionMode::Orthographic));
        TestEqual(TEXT("uses linear SceneDepth source"), int32(Shelter.GetCapture()->CaptureSource),
                  int32(ESceneCaptureSource::SCS_SceneDepth));
        TestNearlyEqual(TEXT("capture ceiling is 500 m above camera"), Shelter.GetBasis().TopOffsetCm, 50000.f, 1e-3f);
        TestNearlyEqual(TEXT("capture span is 1000 m"), Shelter.GetBasis().SpanCm, 100000.f, 1e-3f);
        TestFalse(TEXT("never captures every frame by default"), Shelter.GetCapture()->bCaptureEveryFrame);
        TestTrue(TEXT("targets RT_SC_SkyShelter"), Shelter.GetCapture()->TextureTarget == RT);
    }
    TestEqual(TEXT("exterior + channel-1 canopy glass get proxies (interior non-canopy excluded)"),
              Shelter.GetGlassProxyCount(), 2);
    TestEqual(TEXT("initial activation captures once"), Shelter.GetCaptureCount(), 1);
    TestNearlyEqual(TEXT("MPC ShelterActive is 1"), MpcScalar(World, TEXT("ShelterActive")), 1.f, 1e-4f);
    TestNearlyEqual(TEXT("MPC ShelterTopOffset is 500 m"), MpcScalar(World, TEXT("ShelterTopOffset")), 50000.f, 1e-3f);
    TestTrue(TEXT("MPC ShelterUp is +Z on flat Outdoors"),
             MpcVector(World, TEXT("ShelterUp")).Equals(FLinearColor(0, 0, 1, 0), 1e-4f));

    // Verify every proxy is isolated from Lumen, distance fields, ray tracing, reflections, shadows and other captures.
    int32 CheckedProxies = 0;
    auto* OtherCap = NewObject<USceneCaptureComponent2D>(World);
    OtherCap->RegisterComponentWithWorld(World);
    FSCSkyShelter::ExcludeProxies(OtherCap);
    TInlineComponentArray<UStaticMeshComponent*> ShipMeshes(Ship);
    for (UStaticMeshComponent* M : ShipMeshes)
    {
        if (!M || !M->bVisibleInSceneCaptureOnly) continue;
        ++CheckedProxies;
        TestFalse(TEXT("proxy casts no dynamic shadow"), bool(M->bCastDynamicShadow));
        TestFalse(TEXT("proxy casts no static shadow"), bool(M->bCastStaticShadow));
        TestFalse(TEXT("proxy casts no contact shadow"), bool(M->bCastContactShadow));
        TestFalse(TEXT("proxy does not affect dynamic indirect lighting (Lumen)"), bool(M->bAffectDynamicIndirectLighting));
        TestFalse(TEXT("proxy does not affect indirect lighting while hidden"), bool(M->bAffectIndirectLightingWhileHidden));
        TestFalse(TEXT("proxy does not affect distance field lighting"), bool(M->bAffectDistanceFieldLighting));
        TestFalse(TEXT("proxy invisible to ray tracing"), bool(M->bVisibleInRayTracing));
        TestFalse(TEXT("proxy invisible to reflection captures"), bool(M->bVisibleInReflectionCaptures));
        TestFalse(TEXT("proxy invisible to real-time sky captures"), bool(M->bVisibleInRealTimeSkyCaptures));
        TestTrue(TEXT("ExcludeProxies hides proxy from other scene captures"), OtherCap->HiddenComponents.Contains(M));
    }
    TestEqual(TEXT("verified all 2 glass proxies"), CheckedProxies, 2);
    OtherCap->DestroyComponent();

    // 5. Recapture rules: nothing moves, 2 s periodic refresh, sub-texel, far ship, hovering ship rate limit, camera snap.
    const int32 BaseCount = Shelter.GetCaptureCount();
    // Nothing moves for 1.9 s inside the (0,0,0) 2.5 m snap cell -> zero recaptures.
    TickView(FVector(80, 60, 190), 10.5);
    TickView(FVector(90, 70, 190), 11.9);
    TestEqual(TEXT("idle within 2 s triggers no recapture"), Shelter.GetCaptureCount(), BaseCount);

    // Sub-texel jitter (< 15.625 cm) and PoseEvaluations increment trigger zero recaptures.
    Hull->SetRelativeLocation(FVector(4, 0, 300));
    ++Ship->PoseEvaluations;
    TickView(FVector(90, 70, 190), 11.95);
    TestEqual(TEXT("sub-texel move and idle PoseEvaluations trigger no recapture"), Shelter.GetCaptureCount(), BaseCount);

    // Far ship (150 m away) moving 5 m or refreshing its rig pose triggers zero recaptures.
    FarShip->SetActorLocation(FVector(15500, 300, 0));
    FarRig->LocalPose[2].SetLocation(FVector(80, 0, 0));
    FarRig->RefreshBoneTransforms();
    TickView(FVector(90, 70, 190), 11.98);
    TestEqual(TEXT("far ship and far rig outside window trigger no recapture"), Shelter.GetCaptureCount(), BaseCount);

    // 2 s periodic refresh while wet (catches non-vehicle movers like place doors / removed roofs).
    TickView(FVector(90, 70, 190), 12.05);
    TestEqual(TEXT("2 s elapsed while wet triggers periodic refresh"), Shelter.GetCaptureCount(), BaseCount + 1);
    TickView(FVector(90, 70, 190), 12.5);
    TestEqual(TEXT("immediately after 2 s refresh stays idle"), Shelter.GetCaptureCount(), BaseCount + 1);

    // In-window rig whose inner bone pose changes while its bounds stay identical: triggers recapture (held back by 0.25 s).
    const FBoxSphereBounds RigBoundsBefore = DoorRig->Bounds;
    const int32 BeforeRigPose = Shelter.GetCaptureCount();
    DoorRig->LocalPose[2].SetLocation(FVector(60, 10, 0));
    DoorRig->RefreshBoneTransforms();
    TestTrue(TEXT("inner bone pose change keeps rig bounds identical"),
             DoorRig->Bounds.Origin.Equals(RigBoundsBefore.Origin, 1e-3) &&
                 DoorRig->Bounds.BoxExtent.Equals(RigBoundsBefore.BoxExtent, 1e-3));
    TickView(FVector(90, 70, 190), 12.55); // >= 0.25 s since 12.05 refresh -> captures
    TestEqual(TEXT("in-window rig pose change with unchanged bounds triggers recapture"), Shelter.GetCaptureCount(), BeforeRigPose + 1);
    // Repeated rig pose updates within the 0.25 s cooldown are held back until 0.25 s elapses.
    DoorRig->LocalPose[2].SetLocation(FVector(70, 10, 0));
    DoorRig->RefreshBoneTransforms();
    TickView(FVector(90, 70, 190), 12.65);
    TestEqual(TEXT("rig pose change within 0.25 s cooldown is held back"), Shelter.GetCaptureCount(), BeforeRigPose + 1);
    TickView(FVector(90, 70, 190), 12.82);
    TestEqual(TEXT("pending rig pose change captures once 0.25 s elapses"), Shelter.GetCaptureCount(), BeforeRigPose + 2);

    // Hovering / continuously moving ship inside window: 20 frames at 50 Hz (0.40 s) must NOT capture every frame (0.25 s limit).
    const int32 BeforeHover = Shelter.GetCaptureCount();
    for (int32 Frame = 1; Frame <= 20; ++Frame)
    {
        Hull->SetRelativeLocation(FVector(Frame * 50.0, 0, 300)); // > 3 texels per frame
        TickView(FVector(90, 70, 190), 12.85 + Frame * 0.02);
    }
    const int32 HoverCaptures = Shelter.GetCaptureCount() - BeforeHover;
    TestTrue(TEXT("continuously moving ship captures at least once"), HoverCaptures >= 1);
    TestTrue(TEXT("continuously moving ship is rate-limited to <= 2 captures in 0.40 s (never every frame)"), HoverCaptures <= 2);

    // Canopy opens -> attached proxy moves in lockstep and triggers recapture after cooldown.
    const int32 BeforeCanopy = Shelter.GetCaptureCount();
    Canopy->SetRelativeLocation(FVector(450, 500, 320));
    TickView(FVector(90, 70, 190), 13.6);
    TestEqual(TEXT("opening canopy triggers recapture after cooldown"), Shelter.GetCaptureCount(), BeforeCanopy + 1);
    bool bProxyMovedWithCanopy = false;
    for (UStaticMeshComponent* M : ShipMeshes)
        if (M && M->bVisibleInSceneCaptureOnly && M->GetAttachParent() == Canopy)
            bProxyMovedWithCanopy = M->GetComponentLocation().Equals(Canopy->GetComponentLocation(), 1.0);
    TestTrue(TEXT("canopy depth proxy moves in lockstep with canopy"), bProxyMovedWithCanopy);

    // Crossing 2.5 m snap boundary triggers immediate recapture.
    const int32 BeforeSnap = Shelter.GetCaptureCount();
    TickView(FVector(260, 0, 180), 13.65);
    TestEqual(TEXT("crossing 2.5 m snap step triggers immediate recapture"), Shelter.GetCaptureCount(), BeforeSnap + 1);
    TestTrue(TEXT("origin snapped to 2.5 m grid"), Shelter.GetBasis().Origin.Equals(FVector(250, 0, 0), 1.0));

    // 10 abrupt camera cuts recapture cleanly.
    const int32 BeforeCuts = Shelter.GetCaptureCount();
    for (int32 Cut = 0; Cut < 10; ++Cut)
    {
        const FVector CutPos((Cut % 2 == 0 ? 1.0 : -1.0) * (Cut + 1) * 500.0, (Cut - 5) * 500.0, 180.0);
        TickView(CutPos, 14.0 + Cut * 0.05);
    }
    TestEqual(TEXT("10 distant camera cuts recapture 10 times cleanly"), Shelter.GetCaptureCount(), BeforeCuts + 10);

    // 6. Low quality, ShelterView toggle, and leaving Outdoors.
    Outdoors.SetWeather(ESCSkyWeather::Storm, /*bLow=*/true);
    TickView(FVector(0, 0, 180), 15.0);
    TestFalse(TEXT("low quality disables depth capture"), Shelter.IsActive());
    TestNearlyEqual(TEXT("low quality sets ShelterActive to 0"), MpcScalar(World, TEXT("ShelterActive")), 0.f, 1e-4f);
    TestNearlyEqual(TEXT("low quality raises puddle roughness floor"), MpcScalar(World, TEXT("PuddleRoughnessFloor")),
                    FSCSkyShelter::DegradedPuddleRoughness, 1e-4f);

    if (DebugVar)
    {
        // Let the ship dry fully before testing ShelterView 1 -> 0 on dry Clear weather.
        Outdoors.SetWeather(ESCSkyWeather::Clear, false);
        TickView(FVector(0, 0, 180), 200.0);
        TestNearlyEqual(TEXT("dried out to 0"), Outdoors.GetWetness(), 0.f, 1e-4f);
        DebugVar->Set(1, ECVF_SetByConsole);
        TestTrue(TEXT("ShelterView 1 activates shelter on clear weather"), Shelter.IsActive());
        TestNotNull(TEXT("ShelterView 1 installs post-process debug overlay"), Shelter.GetDebugPostProcess());
        DebugVar->Set(0, ECVF_SetByConsole);
        TestFalse(TEXT("ShelterView 0 restores dry weather inactivity"), Shelter.IsActive());
        TestNull(TEXT("ShelterView 0 removes debug overlay"), Shelter.GetDebugPostProcess());
        TestTrue(TEXT("ShelterView 0 re-zeroes MPC_SCWeather on clear weather"), MpcAllZero(World));
    }

    Outdoors.SetWeather(ESCSkyWeather::Storm, false);
    TickView(FVector(0, 0, 180), 201.0);
    TestTrue(TEXT("storm active before leave"), Shelter.IsActive());
    Outdoors.Leave();
    TestFalse(TEXT("leaving Outdoors deactivates shelter"), Shelter.IsActive());
    TestNull(TEXT("leaving Outdoors destroys capture"), Shelter.GetCapture());
    TestEqual(TEXT("leaving Outdoors destroys glass proxies"), Shelter.GetGlassProxyCount(), 0);
    TestTrue(TEXT("leaving Outdoors zeroes MPC_SCWeather"), MpcAllZero(World));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCWeatherWetnessTest, "SCBridge.Weather.Wetness",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCWeatherWetnessTest::RunTest(const FString&)
{
    // Restore wetness override and reflection quality on exit.
    struct FRestoreState
    {
        TOptional<float> PrevOverride = FSCSkyShelter::GetWetnessOverride();
        IConsoleVariable* ReflVar = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.ReflectionQuality"));
        int32 PrevRefl = ReflVar ? ReflVar->GetInt() : 3;
        ~FRestoreState()
        {
            FSCSkyShelter::SetWetnessOverride(PrevOverride);
            if (ReflVar) ReflVar->Set(PrevRefl, ECVF_SetByConsole);
        }
    } Restore;
    FSCSkyShelter::SetWetnessOverride({});

    // 1. One shared master function asset MF_SC_WeatherSurface exists and MPC_SCWeather carries PuddleRoughnessFloor.
    UObject* WeatherFn = LoadObject<UObject>(nullptr, TEXT("/SCBridge/Materials/MF_SC_WeatherSurface.MF_SC_WeatherSurface"));
    TestNotNull(TEXT("MF_SC_WeatherSurface asset exists"), WeatherFn);
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath);
    if (TestNotNull(TEXT("MPC_SCWeather exists"), Mpc))
    {
        const bool bHasFloor = Mpc->ScalarParameters.ContainsByPredicate(
            [](const FCollectionScalarParameter& P) { return P.ParameterName == TEXT("PuddleRoughnessFloor"); });
        TestTrue(TEXT("MPC_SCWeather has PuddleRoughnessFloor"), bHasFloor);
    }

    // 2. Pure wetting/drying ramp arithmetic (time dilation / clock speed scales DeltaSec).
    TestNearlyEqual(TEXT("half wetting duration reaches 0.5"),
                    FSCOutdoors::AdvanceWetness(0.f, true, FSCOutdoors::WetDurationSec * 0.5), 0.5f, 1e-4f);
    TestNearlyEqual(TEXT("full wetting clamps at 1.0"),
                    FSCOutdoors::AdvanceWetness(0.5f, true, FSCOutdoors::WetDurationSec * 2.0), 1.f, 1e-4f);
    TestNearlyEqual(TEXT("half drying duration reaches 0.5"),
                    FSCOutdoors::AdvanceWetness(1.f, false, FSCOutdoors::DryDurationSec * 0.5), 0.5f, 1e-4f);
    TestNearlyEqual(TEXT("full drying clamps at 0.0"),
                    FSCOutdoors::AdvanceWetness(0.2f, false, FSCOutdoors::DryDurationSec), 0.f, 1e-4f);

    // 3. Puddle reflection degradation below top quality (Epic = 3).
    TestNearlyEqual(TEXT("Epic reflections keep mirror puddles"),
                    FSCSkyShelter::ComputePuddleRoughnessFloor(3, false), FSCSkyShelter::MirrorPuddleRoughness, 1e-4f);
    TestNearlyEqual(TEXT("Cinematic reflections keep mirror puddles"),
                    FSCSkyShelter::ComputePuddleRoughnessFloor(4, false), FSCSkyShelter::MirrorPuddleRoughness, 1e-4f);
    TestNearlyEqual(TEXT("High reflections (below top) degrade puddle reflections"),
                    FSCSkyShelter::ComputePuddleRoughnessFloor(2, false), FSCSkyShelter::DegradedPuddleRoughness, 1e-4f);
    TestNearlyEqual(TEXT("Low weather degrades puddle reflections"),
                    FSCSkyShelter::ComputePuddleRoughnessFloor(3, true), FSCSkyShelter::DegradedPuddleRoughness, 1e-4f);

    // 4. World-clock wetting and drying in Outdoors, sc.Weather.Wetness override, and hangar isolation.
    FShelterTestWorld Env;
    UWorld* World = Env.World;
    FSCOutdoors Outdoors;
    Outdoors.Enter(*World, 0.0);
    const FSCSkyShelter& Shelter = Outdoors.GetSky().GetShelter();
    auto TickView = [&](double TimeSec) {
        World->TimeSeconds = TimeSec;
        Outdoors.UpdateView(FVector(0, 0, 180));
    };

    // Dry entry stays dry and zeroed.
    Outdoors.SetWeather(ESCSkyWeather::Clear, false);
    TickView(0.0);
    TickView(30.0);
    TestNearlyEqual(TEXT("Clear entry stays at 0 wetness"), Outdoors.GetWetness(), 0.f, 1e-5f);
    TestTrue(TEXT("Clear keeps MPC_SCWeather zero"), MpcAllZero(World));

    // Storm wets smoothly with world clock (advancing 22.5 s -> 0.5 wetness; faster clock reaches 1.0 proportionally faster).
    World->TimeSeconds = 30.0;
    Outdoors.SetWeather(ESCSkyWeather::Storm, false);
    TickView(30.0);
    TickView(30.0 + FSCOutdoors::WetDurationSec * 0.5);
    TestNearlyEqual(TEXT("Storm halfway wet"), Outdoors.GetWetness(), 0.5f, 1e-3f);
    TestNearlyEqual(TEXT("MPC Wetness matches halfway"), MpcScalar(World, TEXT("Wetness")), 0.5f, 1e-3f);
    TestNearlyEqual(TEXT("MPC RainIntensity is 1 in storm"), MpcScalar(World, TEXT("RainIntensity")), 1.f, 1e-4f);
    TestTrue(TEXT("MPC WeatherTime advances with clock"), MpcScalar(World, TEXT("WeatherTime")) > 20.f);

    TickView(30.0 + FSCOutdoors::WetDurationSec);
    TestNearlyEqual(TEXT("Storm reaches full wetness"), Outdoors.GetWetness(), 1.f, 1e-3f);

    // Reflection quality CVar drives MPC PuddleRoughnessFloor live.
    if (Restore.ReflVar)
    {
        Restore.ReflVar->Set(3, ECVF_SetByConsole);
        TickView(30.0 + FSCOutdoors::WetDurationSec + 0.1);
        TestNearlyEqual(TEXT("MPC PuddleRoughnessFloor at Epic"), MpcScalar(World, TEXT("PuddleRoughnessFloor")),
                        FSCSkyShelter::MirrorPuddleRoughness, 1e-4f);
        Restore.ReflVar->Set(2, ECVF_SetByConsole);
        TickView(30.0 + FSCOutdoors::WetDurationSec + 0.2);
        TestNearlyEqual(TEXT("MPC PuddleRoughnessFloor degrades at High"), MpcScalar(World, TEXT("PuddleRoughnessFloor")),
                        FSCSkyShelter::DegradedPuddleRoughness, 1e-4f);
        Restore.ReflVar->Set(3, ECVF_SetByConsole);
    }

    // Switching Storm -> Clear keeps wetness and dries over time; shelter stays active until dry, then shuts off cleanly.
    const double DryStart = 30.0 + FSCOutdoors::WetDurationSec + 0.5;
    World->TimeSeconds = DryStart;
    Outdoors.SetWeather(ESCSkyWeather::Clear, false);
    TickView(DryStart + FSCOutdoors::DryDurationSec * 0.5);
    TestNearlyEqual(TEXT("Clear drying halfway"), Outdoors.GetWetness(), 0.5f, 1e-2f);
    TestNearlyEqual(TEXT("RainIntensity drops to 0 while drying"), MpcScalar(World, TEXT("RainIntensity")), 0.f, 1e-4f);
    TestTrue(TEXT("shelter stays active while ground is still drying"), Shelter.IsActive());

    TickView(DryStart + FSCOutdoors::DryDurationSec + 1.0);
    TestNearlyEqual(TEXT("Clear dries completely to 0"), Outdoors.GetWetness(), 0.f, 1e-4f);
    TestFalse(TEXT("shelter deactivates once dry"), Shelter.IsActive());
    TestTrue(TEXT("MPC_SCWeather returns to zero once dry"), MpcAllZero(World));

    // sc.Weather.Wetness override forces wetness in Clear and clears cleanly with auto.
    FSCSkyShelter::SetWetnessOverride(0.75f);
    TestNearlyEqual(TEXT("Wetness override pushes 0.75"), MpcScalar(World, TEXT("Wetness")), 0.75f, 1e-4f);
    TestTrue(TEXT("Wetness override activates shelter"), Shelter.IsActive());
    FSCSkyShelter::SetWetnessOverride({});
    TestFalse(TEXT("clearing override restores dry inactivity"), Shelter.IsActive());
    TestTrue(TEXT("clearing override re-zeroes MPC_SCWeather"), MpcAllZero(World));

    // Leaving Outdoors (e.g. entering a hangar) keeps MPC_SCWeather zero even if override is set.
    FSCSkyShelter::SetWetnessOverride(1.f);
    Outdoors.Leave();
    TestTrue(TEXT("leaving Outdoors zeroes MPC_SCWeather"), MpcAllZero(World));
    FSCSkyShelter::SetWetnessOverride({});

    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
