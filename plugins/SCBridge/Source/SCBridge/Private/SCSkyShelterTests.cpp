// SCBridge.Weather.Shelter: sky-openness basis/snap/border/far-origin LWC arithmetic, recapture rate-limit and
// 2 s refresh rules, isolated canopy depth proxies, MPC_SCWeather reset and debug view (WP-Y6 PR 1). Stand-in geometry only.
#include "SCDirt.h"
#include "SCOutdoors.h"
#include "SCRigComponent.h"
#include "SCSky.h"
#include "SCSkyShelter.h"
#include "SCVehicle.h"
#include "Components/PostProcessComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "UObject/LinkerLoad.h"
#include "UObject/SavePackage.h"
#if WITH_EDITOR
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionOneMinus.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionSubstrateEngineTypes.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionBuildData.h"
#endif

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
    TestEqual(TEXT("game path move asks for deferred capture"), int32(Shelter.GetLastCaptureRequest()),
              int32(FSCSkyShelter::ECaptureRequest::Deferred));

    // Capture path vs ordinary game path: a pending deferred request is flushed immediately on the capture path
    // even without a move, a repeat with no move asks for nothing, moving > 1 cell captures immediately, and the game path stays deferred.
    const int32 BeforeCapturePath = Shelter.GetCaptureCount();
    World->TimeSeconds = 13.70;
    Outdoors.UpdateView(FVector(260, 0, 180), /*bImmediateShelter=*/true);
    TestEqual(TEXT("capture path after deferred request without move recaptures once"), Shelter.GetCaptureCount(), BeforeCapturePath + 1);
    TestEqual(TEXT("capture path after deferred request without move asks for immediate capture"), int32(Shelter.GetLastCaptureRequest()),
              int32(FSCSkyShelter::ECaptureRequest::Immediate));
    World->TimeSeconds = 13.72;
    Outdoors.UpdateView(FVector(260, 0, 180), /*bImmediateShelter=*/true);
    TestEqual(TEXT("capture path without move after flush does not recapture"), Shelter.GetCaptureCount(), BeforeCapturePath + 1);
    TestEqual(TEXT("capture path without move after flush asks for nothing"), int32(Shelter.GetLastCaptureRequest()),
              int32(FSCSkyShelter::ECaptureRequest::None));
    World->TimeSeconds = 13.75;
    Outdoors.UpdateView(FVector(820, 0, 180), /*bImmediateShelter=*/true); // > 2 snap cells (560 cm)
    TestEqual(TEXT("capture path move of > 1 cell recaptures once"), Shelter.GetCaptureCount(), BeforeCapturePath + 2);
    TestEqual(TEXT("capture path move of > 1 cell asks for immediate capture"), int32(Shelter.GetLastCaptureRequest()),
              int32(FSCSkyShelter::ECaptureRequest::Immediate));
    World->TimeSeconds = 13.77;
    Outdoors.UpdateView(FVector(820, 0, 180), /*bImmediateShelter=*/true);
    TestEqual(TEXT("capture path repeat at same cell does not recapture"), Shelter.GetCaptureCount(), BeforeCapturePath + 2);
    TestEqual(TEXT("capture path repeat at same cell asks for nothing"), int32(Shelter.GetLastCaptureRequest()),
              int32(FSCSkyShelter::ECaptureRequest::None));
    TickView(FVector(1380, 0, 180), 13.80); // game path move of > 2 cells
    TestEqual(TEXT("game path move of > 1 cell recaptures once"), Shelter.GetCaptureCount(), BeforeCapturePath + 3);
    TestEqual(TEXT("game path move of > 1 cell stays deferred"), int32(Shelter.GetLastCaptureRequest()),
              int32(FSCSkyShelter::ECaptureRequest::Deferred));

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

    // 1. One shared master function asset MF_SC_WeatherSurface exists, is non-empty, and all 13 masters have every pin
    //    connected to live input/output GUIDs (catches empty functions, disconnected calls, and broken single-master rebuilds).
    UObject* WeatherFnObj = LoadObject<UObject>(nullptr, TEXT("/SCBridge/Materials/MF_SC_WeatherSurface.MF_SC_WeatherSurface"));
    TestNotNull(TEXT("MF_SC_WeatherSurface asset exists"), WeatherFnObj);
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath);
    if (TestNotNull(TEXT("MPC_SCWeather exists"), Mpc))
    {
        auto HasScalar = [Mpc](const TCHAR* Name) {
            return Mpc->ScalarParameters.ContainsByPredicate(
                [Name](const FCollectionScalarParameter& P) { return P.ParameterName == Name; });
        };
        TestTrue(TEXT("MPC_SCWeather has PuddleRoughnessFloor"), HasScalar(TEXT("PuddleRoughnessFloor")));
        TestTrue(TEXT("MPC_SCWeather has Drying"), HasScalar(TEXT("Drying")));
    }
#if WITH_EDITOR
    if (auto* WeatherFn = Cast<UMaterialFunction>(WeatherFnObj))
    {
        const TArray<TObjectPtr<UMaterialExpression>>& FnExprs =
            WeatherFn->GetPartial<FMaterialFunctionBuildData>().GetExpressionCollection().Expressions;
        TestTrue(TEXT("MF_SC_WeatherSurface is non-empty"), FnExprs.Num() >= 10);
        TMap<FName, FGuid> LiveInIds, LiveOutIds;
        bool bHasCustomCode = false;
        bool bFiltersGroundCover = false;
        const UMaterialExpressionCustom* WeatherCode = nullptr;
        int32 WiredOutputs = 0;
        for (const UMaterialExpression* E : FnExprs)
        {
            if (const auto* In = Cast<UMaterialExpressionFunctionInput>(E); In && In->Id.IsValid())
                LiveInIds.Add(In->InputName, In->Id);
            if (const auto* Out = Cast<UMaterialExpressionFunctionOutput>(E); Out && Out->Id.IsValid())
            {
                LiveOutIds.Add(Out->OutputName, Out->Id);
                if (Out->A.Expression != nullptr) ++WiredOutputs;
            }
            if (const auto* Custom = Cast<UMaterialExpressionCustom>(E);
                Custom && Custom->Code.Contains(TEXT("Drying")) && Custom->Code.Contains(TEXT("noise2p")))
            {
                bHasCustomCode = true;
                WeatherCode = Custom;
                bFiltersGroundCover = Custom->Code.Contains(TEXT("groundSnowCoverage")) &&
                    Custom->Code.Contains(TEXT("unresolvedVariance"));
            }
        }
        TestTrue(TEXT("MF_SC_WeatherSurface custom HLSL is populated"), bHasCustomCode);
        TestTrue(TEXT("The saved weather function filters ground cover after thresholding"), bFiltersGroundCover);
        if (TestNotNull(TEXT("the saved weather shader"), WeatherCode))
        {
            const FString& Code = WeatherCode->Code;
            const int32 DryGate = Code.Find(TEXT("|| Exterior <= 0.001 ||"));
            TestTrue(TEXT("DirtExterior zero returns before sampling shelter, even on a ship"),
                DryGate >= 0 && DryGate < Code.Find(TEXT("return Albedo;")) && !Code.Contains(TEXT("float surfaceGate")));
            TestTrue(TEXT("hull filtering caps the extrapolation and uses fixed-height taps on steep faces"),
                Code.Contains(TEXT("min(1.0, 0.5 / max(length(delta), 0.5))")) &&
                Code.Contains(TEXT("float tilt = smoothstep(0.35, 0.65, slope);")) &&
                Code.Contains(TEXT("dot(faceDelta * texelCm, gradient) * tilt")) &&
                Code.Contains(TEXT("depthOpen(planeDepth, h, topOff, bias)), planeBlend")) &&
                Code.Contains(TEXT("continuous * exposedFace")));
            TestTrue(TEXT("weather evaluates the visible face and returns the original normal convention"),
                Code.Contains(TEXT("float side = Parameters.TwoSidedSign;")) &&
                Code.Contains(TEXT("normalize(Parameters.TangentToWorld[2]) * side")) &&
                Code.Contains(TEXT("normalize(lerp(nW, snowN, OutSnowBlend)) * side")) &&
                Code.Contains(TEXT("normalize(lerp(wetN, snowN, OutSnowBlend)) * side")));
            TestTrue(TEXT("ground shelter grid uses integer world-tile gradients on both axes"),
                Code.Contains(TEXT("round(windAlong * (65536.0 / spacing.x))")) &&
                Code.Contains(TEXT("round(windAcross * (65536.0 / spacing.y))")));
        }
        const auto GridPhase = [](FVector2D Position, FVector2D Axis, double Spacing) {
            const double Coarse = FSCSkyShelterBasis::OriginGridCm;
            const FVector2D Periods(FMath::RoundToDouble(Axis.X * Coarse / Spacing), FMath::RoundToDouble(Axis.Y * Coarse / Spacing));
            const double Grid = FVector2D::DotProduct(Position / Coarse, Periods);
            return Grid - FMath::FloorToDouble(Grid + 0.5);
        };
        const FVector2D Position(-130., 77.);
        const FVector2D TileShift(FSCSkyShelterBasis::OriginGridCm, -FSCSkyShelterBasis::OriginGridCm);
        TestNearlyEqual(TEXT("wind-aligned shelter samples keep phase when both origin cells change"),
            GridPhase(Position, {0.91, 0.41}, 66.), GridPhase(Position + TileShift, {0.91, 0.41}, 66.), 1e-10);
        const auto SampleRoof = [](double Degrees, double Bias) {
            const double Radians = FMath::DegreesToRadians(Degrees);
            const double Slope = FMath::Cos(Radians);
            const double Tilt = FMath::SmoothStep(0.35, 0.65, Slope);
            const double Rise = FSCSkyShelter::TexelCm * 0.5 * Tilt * FMath::Sin(Radians) / FMath::Max(0.30, Slope);
            // Highest offset a face 40 cm under the roof could contribute to any tap.
            return FMath::SmoothStep(-Bias - 4.0, -Bias + 2.0, -40.0 + Rise);
        };
        TestEqual(TEXT("a vertical (1,0,0) wall 40 cm below a roof gets no slope correction"), SampleRoof(90., 8.), 0.);
        TestEqual(TEXT("70-degree wall 40 cm below a roof blocks snow at every tap"), SampleRoof(70., 12.), 0.);
        TestEqual(TEXT("the 70-degree wall also blocks rain at every tap with its full wetting bias"), SampleRoof(70., 28.), 0.);
        for (const double Winding : {-1., 1.})
        {
            const auto Slope = [Winding](double Side) { return Winding * Side; };
            TestEqual(TEXT("visible tops take snow under either winding"), FMath::SmoothStep(0.08, 0.71, Slope(Winding)), 1.);
            TestEqual(TEXT("visible undersides never take snow under either winding"), FMath::SmoothStep(0.08, 0.71, Slope(-Winding)), 0.);
        }
        for (const TCHAR* InName : {TEXT("Albedo"), TEXT("Roughness"), TEXT("Normal"), TEXT("Exterior"), TEXT("Ship")})
            TestTrue(FString::Printf(TEXT("MF_SC_WeatherSurface has input %ls"), InName), LiveInIds.Contains(InName));
        for (const TCHAR* OutName : {TEXT("Albedo"), TEXT("Roughness"), TEXT("Normal"), TEXT("Snow")})
            TestTrue(FString::Printf(TEXT("MF_SC_WeatherSurface has output %ls"), OutName), LiveOutIds.Contains(OutName));
        TestEqual(TEXT("all MF_SC_WeatherSurface outputs are wired"), WiredOutputs, 4);

        struct FMasterExpect { const TCHAR* Name; bool bHasAlbedo; };
        constexpr FMasterExpect Masters[] = {
            {TEXT("M_SC_Outdoors"), true},           {TEXT("M_SC_Ground"), true},
            {TEXT("M_SC_Vegetation"), true},         {TEXT("M_SC_Vegetation_LeafTurn"), true},
            {TEXT("M_SC_Organic"), true},            {TEXT("M_SC_Organic_Wind"), true},
            {TEXT("M_SC_Layered"), true},            {TEXT("M_SC_HardSurface"), true},
            {TEXT("M_SC_Illum"), true},              {TEXT("M_SC_Illum_Blend"), true},
            {TEXT("M_SC_Fallback"), true},           {TEXT("M_SC_MeshDecal"), true},
            {TEXT("M_SC_MeshDecal_Relief"), false},
        };
        for (const FMasterExpect& M : Masters)
        {
            const FString Path = FString::Printf(TEXT("/SCBridge/Materials/%ls.%ls"), M.Name, M.Name);
            UMaterial* Mat = LoadObject<UMaterial>(nullptr, *Path);
            if (!TestNotNull(FString::Printf(TEXT("%ls loads"), M.Name), Mat)) continue;
            const UMaterialEditorOnlyData* Ed = Mat->GetEditorOnlyData();
            const UMaterialExpressionMaterialFunctionCall* Call = nullptr;
            const UMaterialExpressionSubstrateSlabBSDF* Slab = nullptr;
            const UMaterialExpressionSubstrateConvertToDecal* Decal = nullptr;
            for (const UMaterialExpression* E : Ed->ExpressionCollection.Expressions)
            {
                if (const auto* C = Cast<UMaterialExpressionMaterialFunctionCall>(E); C && C->MaterialFunction == WeatherFn)
                    Call = C;
                if (const auto* S = Cast<UMaterialExpressionSubstrateSlabBSDF>(E))
                    Slab = S;
                if (const auto* D = Cast<UMaterialExpressionSubstrateConvertToDecal>(E))
                    Decal = D;
            }
            if (!TestNotNull(FString::Printf(TEXT("%ls calls MF_SC_WeatherSurface"), M.Name), Call)) continue;
            int32 ConnectedInputs = 0;
            for (const FFunctionExpressionInput& FI : Call->FunctionInputs)
            {
                const FGuid* Live = LiveInIds.Find(FI.ExpressionInput ? FI.ExpressionInput->InputName : NAME_None);
                const bool bIdMatches = Live && *Live == FI.ExpressionInputId;
                if (bIdMatches && FI.Input.Expression != nullptr) ++ConnectedInputs;
            }
            TestEqual(FString::Printf(TEXT("%ls has all 5 weather inputs bound to live GUIDs"), M.Name), ConnectedInputs, 5);
            int32 MatchedOutputs = 0;
            for (const FFunctionExpressionOutput& FO : Call->FunctionOutputs)
            {
                const FGuid* Live = LiveOutIds.Find(FO.ExpressionOutput ? FO.ExpressionOutput->OutputName : NAME_None);
                if (Live && *Live == FO.ExpressionOutputId) ++MatchedOutputs;
            }
            TestEqual(FString::Printf(TEXT("%ls has all weather outputs bound to live GUIDs"), M.Name), MatchedOutputs, 4);
            if (FStringView(M.Name).StartsWith(TEXT("M_SC_MeshDecal")) && TestNotNull(TEXT("mesh decal conversion"), Decal))
            {
                const auto* Multiply = Cast<UMaterialExpressionMultiply>(Decal->Coverage.Expression);
                const auto* Invert = Multiply ? Cast<UMaterialExpressionOneMinus>(Multiply->B.Expression) : nullptr;
                const int32 SnowIndex = Call->FunctionOutputs.IndexOfByPredicate([](const FFunctionExpressionOutput& Out) {
                    return Out.ExpressionOutput && Out.ExpressionOutput->OutputName == TEXT("Snow");
                });
                TestTrue(FString::Printf(TEXT("%ls Coverage fades through one minus the saved Snow output"), M.Name),
                    SnowIndex != INDEX_NONE && Invert && Invert->Input.Expression == Call && Invert->Input.OutputIndex == SnowIndex);
            }
            if (TestNotNull(FString::Printf(TEXT("%ls has Substrate slab"), M.Name), Slab))
            {
                // The ground alone has the planet's shore between the weather and the slab, behind a static switch: off,
                // the weather passes through; on, the shore takes the same weather output and wets it further.
                const bool bGround = FStringView(M.Name) == TEXT("M_SC_Ground");
                const auto ReadsWeather = [&](const FExpressionInput& Input, const TCHAR* Output, const TCHAR* ShoreInput) {
                    const int32 Index = Call->FunctionOutputs.IndexOfByPredicate([Output](const FFunctionExpressionOutput& Out) {
                        return Out.ExpressionOutput && Out.ExpressionOutput->OutputName == Output;
                    });
                    const auto IsWeather = [&](const FExpressionInput& In) {
                        return Index != INDEX_NONE && In.Expression == Call && In.OutputIndex == Index;
                    };
                    if (!bGround) return IsWeather(Input);
                    const auto* Switch = Cast<UMaterialExpressionStaticSwitchParameter>(Input.Expression);
                    const auto* Shore = Switch ? Cast<UMaterialExpressionCustom>(Switch->A.Expression) : nullptr;
                    const FCustomInput* Wetted = Shore ? Shore->Inputs.FindByPredicate([ShoreInput](const FCustomInput& In) {
                        return In.InputName == ShoreInput;
                    }) : nullptr;
                    return Switch && !Switch->DefaultValue && IsWeather(Switch->B) && Wetted && IsWeather(Wetted->Input);
                };
                TestTrue(FString::Printf(TEXT("%ls slab Roughness reads the weather"), M.Name),
                    ReadsWeather(Slab->Roughness, TEXT("Roughness"), TEXT("Rough")));
                TestTrue(FString::Printf(TEXT("%ls slab Normal reads the weather"), M.Name),
                    ReadsWeather(Slab->Normal, TEXT("Normal"), TEXT("Normal")));
                if (M.bHasAlbedo)
                    TestTrue(FString::Printf(TEXT("%ls slab Albedo reads the weather"), M.Name),
                        ReadsWeather(Slab->DiffuseAlbedo, TEXT("Albedo"), TEXT("Dry")));
            }
        }
    }
    auto* Fog = LoadObject<UMaterial>(nullptr, TEXT("/SCBridge/Materials/M_SC_FogVolume.M_SC_FogVolume"));
    if (TestNotNull(TEXT("the saved fog master"), Fog))
    {
        const UMaterialExpressionCustom* Veil = nullptr;
        for (const UMaterialExpression* E : Fog->GetEditorOnlyData()->ExpressionCollection.Expressions)
            if (const auto* Custom = Cast<UMaterialExpressionCustom>(E); Custom && Custom->Code.Contains(TEXT("if (SnowVeil > 0.5)")))
                Veil = Custom;
        if (TestNotNull(TEXT("fog master includes the snow veil"), Veil))
        {
            for (const FVector2D Wave : {FVector2D(10, 3), FVector2D(-3, 15), FVector2D(18, -40)})
            {
                const FString Term = FString::Printf(TEXT("dot(q, float2(%d, %d))"), int32(Wave.X), int32(Wave.Y));
                TestTrue(TEXT("veil bank uses a whole number of periods per coarse cell"), Veil->Code.Contains(Term));
                const FVector2D Before(-130., 77.);
                const auto Phase = [Wave](FVector2D At) {
                    return FMath::Sin(2. * UE_DOUBLE_PI * FVector2D::DotProduct(At, Wave) / FSCSkyShelterBasis::OriginGridCm);
                };
                TestNearlyEqual(TEXT("veil phase is invariant at a coarse X rebase"), Phase(Before),
                    Phase(Before + FVector2D(FSCSkyShelterBasis::OriginGridCm, 0.)), 1e-10);
                TestNearlyEqual(TEXT("veil phase is invariant at a coarse Y rebase"), Phase(Before),
                    Phase(Before + FVector2D(0., FSCSkyShelterBasis::OriginGridCm)), 1e-10);
            }
            TestTrue(TEXT("veil waves use the same coarse cell as the shelter"), Veil->Code.Contains(TEXT("/ 65536.0")));
        }
    }
#endif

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

    // Leaving Outdoors (e.g. entering a hangar) keeps MPC_SCWeather zero and reports 0 wetness even if override is set.
    FSCSkyShelter::SetWetnessOverride(1.f);
    Outdoors.Leave();
    TestTrue(TEXT("leaving Outdoors zeroes MPC_SCWeather"), MpcAllZero(World));
    TestNearlyEqual(TEXT("sc.Weather.Wetness reports 0 in hangar even with override"),
                    FSCSkyShelter::GetReportedWetness(), 0.f, 1e-5f);
    FSCSkyShelter::SetWetnessOverride({});

    // 5. Weather-switch continuity at 60 Hz around wetness 0.5: no material output jumps > 0.02 in one frame.
    {
        Outdoors.Enter(*World, 0.0);
        World->TimeSeconds = 0.0;
        Outdoors.SetWeather(ESCSkyWeather::Storm, false);
        TickView(0.0);
        double T = FSCOutdoors::WetDurationSec * 0.5; // wetness = 0.5
        TickView(T);
        TestNearlyEqual(TEXT("pre-switch wetness is 0.5"), Outdoors.GetWetness(), 0.5f, 1e-3f);

        float PrevGround = 0.f, PrevPuddle = 0.f, PrevRough = 0.f;
        FSCSkyShelter::EvaluateGroundCurves(MpcScalar(World, TEXT("Wetness")), MpcScalar(World, TEXT("Drying")), 0.95f,
                                            PrevGround, PrevPuddle, PrevRough);
        float PrevRain = MpcScalar(World, TEXT("RainIntensity"));
        float MaxGroundStep = 0.f, MaxPuddleStep = 0.f, MaxRoughStep = 0.f, MaxRainStep = 0.f;

        constexpr double Dt60 = 1.0 / 60.0;
        Outdoors.SetWeather(ESCSkyWeather::Clear, false);
        for (int32 Frame = 0; Frame < 120; ++Frame)
        {
            T += Dt60;
            TickView(T);
            float G = 0.f, P = 0.f, R = 0.f;
            FSCSkyShelter::EvaluateGroundCurves(MpcScalar(World, TEXT("Wetness")), MpcScalar(World, TEXT("Drying")), 0.95f, G, P, R);
            const float Rain = MpcScalar(World, TEXT("RainIntensity"));
            MaxGroundStep = FMath::Max(MaxGroundStep, FMath::Abs(G - PrevGround));
            MaxPuddleStep = FMath::Max(MaxPuddleStep, FMath::Abs(P - PrevPuddle));
            MaxRoughStep = FMath::Max(MaxRoughStep, FMath::Abs(R - PrevRough));
            MaxRainStep = FMath::Max(MaxRainStep, FMath::Abs(Rain - PrevRain));
            PrevGround = G; PrevPuddle = P; PrevRough = R; PrevRain = Rain;
        }
        Outdoors.SetWeather(ESCSkyWeather::Storm, false);
        for (int32 Frame = 0; Frame < 120; ++Frame)
        {
            T += Dt60;
            TickView(T);
            float G = 0.f, P = 0.f, R = 0.f;
            FSCSkyShelter::EvaluateGroundCurves(MpcScalar(World, TEXT("Wetness")), MpcScalar(World, TEXT("Drying")), 0.95f, G, P, R);
            const float Rain = MpcScalar(World, TEXT("RainIntensity"));
            MaxGroundStep = FMath::Max(MaxGroundStep, FMath::Abs(G - PrevGround));
            MaxPuddleStep = FMath::Max(MaxPuddleStep, FMath::Abs(P - PrevPuddle));
            MaxRoughStep = FMath::Max(MaxRoughStep, FMath::Abs(R - PrevRough));
            MaxRainStep = FMath::Max(MaxRainStep, FMath::Abs(Rain - PrevRain));
            PrevGround = G; PrevPuddle = P; PrevRough = R; PrevRain = Rain;
        }
        TestTrue(TEXT("ground blend step <= 0.02 at 60 Hz across Storm->Clear->Storm"), MaxGroundStep <= 0.02f);
        TestTrue(TEXT("puddle fill step <= 0.02 at 60 Hz across Storm->Clear->Storm"), MaxPuddleStep <= 0.02f);
        TestTrue(TEXT("roughness/gloss step <= 0.02 at 60 Hz across Storm->Clear->Storm"), MaxRoughStep <= 0.02f);
        TestTrue(TEXT("rain ripple intensity step <= 0.02 at 60 Hz across Storm->Clear->Storm"), MaxRainStep <= 0.02f);
        Outdoors.Leave();
    }

    // 6. Steep-side runoff noise repeats identically across 65,536 cm coarse origin boundaries in X, Y and Z.
    {
        const FVector WorldPt(65540.25, 65521.75, 65549.5);
        const FVector3f Right(1.f, 0.f, 0.f), Forward(0.f, 1.f, 0.f), Up(0.f, 0.f, 1.f);
        auto SampleForOrigin = [&](const FVector& CamOrigin) -> float {
            FVector3f Hi, Lo;
            FSCSkyShelterBasis::SplitOrigin(CamOrigin, Hi, Lo);
            const FVector3f TilePos(float(WorldPt.X - double(Hi.X)), float(WorldPt.Y - double(Hi.Y)), float(WorldPt.Z - double(Hi.Z)));
            return FSCSkyShelter::EvaluateRunoffNoise(TilePos, Right, Forward, Up, 17.3f);
        };
        const float Base = SampleForOrigin(FVector(65000.0, 65000.0, 65000.0));
        TestNearlyEqual(TEXT("runoff invariant across X 65536 cm origin boundary"),
                        SampleForOrigin(FVector(66000.0, 65000.0, 65000.0)), Base, 1e-3f);
        TestNearlyEqual(TEXT("runoff invariant across Y 65536 cm origin boundary"),
                        SampleForOrigin(FVector(65000.0, 66000.0, 65000.0)), Base, 1e-3f);
        TestNearlyEqual(TEXT("runoff invariant across Z 65536 cm origin boundary"),
                        SampleForOrigin(FVector(65000.0, 65000.0, 66000.0)), Base, 1e-3f);
    }

    // 7. Prepared ship loaded from a saved level restores transient DirtExterior CPD slot 0 from saved LightingChannels.
    {
        const FString Name = TEXT("PreparedExterior_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
        const FString LongName = TEXT("/Game/SCTests/") + Name;
        const FString Map = FPackageName::LongPackageNameToFilename(LongName, FPackageName::GetMapPackageExtension());
        UPackage* Package = CreatePackage(*LongName);
        UPackage* Loaded = nullptr;
        UWorld* SaveWorld = UWorld::CreateWorld(EWorldType::Editor, false, FName(*Name), Package);
        SaveWorld->SetFlags(RF_Public | RF_Standalone);
        ON_SCOPE_EXIT
        {
            SaveWorld->DestroyWorld(false);
            ResetLoaders(Package);
            if (Loaded) ResetLoaders(Loaded);
            if (UWorld* Read = Loaded ? UWorld::FindWorldInPackage(Loaded) : nullptr; Read && Read->IsInitialized()) Read->CleanupWorld();
            IFileManager::Get().Delete(*Map, false, true, true);
        };
        ASCVehicle* SavedShip = SaveWorld->SpawnActor<ASCVehicle>();
        UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        auto AddPart = [&](const TCHAR* PartName, bool C0, bool C1) {
            auto* C = NewObject<UStaticMeshComponent>(SavedShip, PartName);
            C->SetStaticMesh(Cube);
            C->SetupAttachment(SavedShip->GetRootComponent());
            C->SetLightingChannels(C0, C1, false);
            C->RegisterComponent();
            SavedShip->AddInstanceComponent(C);
            return C;
        };
        AddPart(TEXT("ExteriorHull"), true, false);
        AddPart(TEXT("InteriorHold"), false, true);
        // Intentionally do NOT write DefaultCustomPrimitiveData: matches existing cooked levels where CPD was transient.
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        if (TestTrue(TEXT("save prepared ship test level"), UPackage::SavePackage(Package, SaveWorld, *Map, Args)))
        {
            ResetLoaders(Package);
            Package->Rename(*FString::Printf(TEXT("/Temp/%s_Orig"), *Name), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
            Loaded = LoadPackage(nullptr, *LongName, LOAD_None);
            UWorld* ReadWorld = Loaded ? UWorld::FindWorldInPackage(Loaded) : nullptr;
            if (TestNotNull(TEXT("reloaded prepared ship level"), ReadWorld))
            {
                ASCVehicle* ReadShip = nullptr;
                for (AActor* A : ReadWorld->PersistentLevel->Actors)
                    if ((ReadShip = Cast<ASCVehicle>(A)) != nullptr) break;
                if (TestNotNull(TEXT("reloaded prepared vehicle actor"), ReadShip))
                {
                    ReadShip->DispatchBeginPlay();
                    float ExtVal = -1.f, IntVal = -1.f, ExtShipVal = -1.f, IntShipVal = -1.f;
                    TInlineComponentArray<UStaticMeshComponent*> Meshes(ReadShip);
                    for (const UStaticMeshComponent* M : Meshes)
                    {
                        const TArray<float>& D = M->GetCustomPrimitiveData().Data;
                        const float V = D.IsValidIndex(FSCDirt::ExteriorDataIndex) ? D[FSCDirt::ExteriorDataIndex] : -1.f;
                        const float S = D.IsValidIndex(FSCDirt::WeatherShipDataIndex) ? D[FSCDirt::WeatherShipDataIndex] : -1.f;
                        if (M->GetFName() == TEXT("ExteriorHull")) { ExtVal = V; ExtShipVal = S; }
                        if (M->GetFName() == TEXT("InteriorHold")) { IntVal = V; IntShipVal = S; }
                    }
                    TestNearlyEqual(TEXT("prepared ship exterior hull gets DirtExterior=1 on load"), ExtVal, 1.f, 1e-4f);
                    TestNearlyEqual(TEXT("prepared ship interior hold gets DirtExterior=0 on load"), IntVal, 0.f, 1e-4f);
                    TestNearlyEqual(TEXT("prepared ship exterior hull gets WeatherShip=1 on load"), ExtShipVal, 1.f, 1e-4f);
                    TestNearlyEqual(TEXT("prepared ship interior hold gets WeatherShip=1 on load"), IntShipVal, 1.f, 1e-4f);
                }
            }
        }
    }

    // 8. Boundary-spanning ship component gating (a part inside a room by majority is always dry; an outside part follows the map;
    //    no map / Low quality: ships stay dry, only ground gets wet; non-ship actors stay dry/unchanged; thin roofs stay dry).
    {
        for (float ExtFlag : {0.f, 1.f})
        {
            const FString Tag = ExtFlag > 0.5f ? TEXT("flag=1") : TEXT("flag=0");
            // Inside shelter map, under the open sky: wet when the part counts as outside.
            TestNearlyEqual(FString::Printf(TEXT("boundary ship %ls inside map, open sky -> follows flag"), *Tag),
                            FSCSkyShelter::EvaluateSurfaceOpenness(ExtFlag, 1.f, /*bShelterActive=*/true, /*bInMap=*/true,
                                                                   /*HeightBelowRoofCm=*/0.f, /*UpDot=*/1.f),
                            ExtFlag, 1e-4f);
            // Inside shelter map: point inside under a roof is dry regardless of majority DirtExterior flag.
            TestNearlyEqual(FString::Printf(TEXT("boundary ship %ls inside map, under roof -> dry"), *Tag),
                            FSCSkyShelter::EvaluateSurfaceOpenness(ExtFlag, 1.f, /*bShelterActive=*/true, /*bInMap=*/true,
                                                                   /*HeightBelowRoofCm=*/180.f, /*UpDot=*/1.f),
                            0.f, 1e-4f);
            // Floor right under a thin roof (15 cm below roof) stays dry.
            TestNearlyEqual(FString::Printf(TEXT("boundary ship %ls inside map, under 15 cm thin roof -> dry"), *Tag),
                            FSCSkyShelter::EvaluateSurfaceOpenness(ExtFlag, 1.f, /*bShelterActive=*/true, /*bInMap=*/true,
                                                                   /*HeightBelowRoofCm=*/15.f, /*UpDot=*/1.f),
                            0.f, 1e-4f);
            // Downward-facing ceiling underside stays dry even at 0 cm clearance.
            TestNearlyEqual(FString::Printf(TEXT("boundary ship %ls inside map, downward ceiling -> dry"), *Tag),
                            FSCSkyShelter::EvaluateSurfaceOpenness(ExtFlag, 1.f, /*bShelterActive=*/true, /*bInMap=*/true,
                                                                   /*HeightBelowRoofCm=*/0.f, /*UpDot=*/-1.f),
                            0.f, 1e-4f);
            // Outside shelter map: DirtExterior decides as before.
            TestNearlyEqual(FString::Printf(TEXT("boundary ship %ls outside map -> follows flag"), *Tag),
                            FSCSkyShelter::EvaluateSurfaceOpenness(ExtFlag, 1.f, /*bShelterActive=*/true, /*bInMap=*/false,
                                                                   /*HeightBelowRoofCm=*/0.f, /*UpDot=*/1.f),
                            ExtFlag, 1e-4f);
            // Without a map (Low quality): ships stay dry both outside and inside regardless of flag.
            TestNearlyEqual(FString::Printf(TEXT("boundary ship %ls without map (Low), open -> dry"), *Tag),
                            FSCSkyShelter::EvaluateSurfaceOpenness(ExtFlag, 1.f, /*bShelterActive=*/false, /*bInMap=*/false,
                                                                   /*HeightBelowRoofCm=*/0.f, /*UpDot=*/1.f),
                            0.f, 1e-4f);
            TestNearlyEqual(FString::Printf(TEXT("boundary ship %ls without map (Low), inside -> dry"), *Tag),
                            FSCSkyShelter::EvaluateSurfaceOpenness(ExtFlag, 1.f, /*bShelterActive=*/false, /*bInMap=*/false,
                                                                   /*HeightBelowRoofCm=*/180.f, /*UpDot=*/1.f),
                            0.f, 1e-4f);
        }
        // A sloped cockpit panel 15 cm under a thin roof: its slope bias passes the map's test, the room's flag keeps it dry.
        TestNearlyEqual(TEXT("sloped interior panel under a thin roof -> dry"),
                        FSCSkyShelter::EvaluateSurfaceOpenness(0.f, 1.f, true, true, 15.f, 0.707f), 0.f, 1e-4f);
        // Ground (Exterior=1, Ship=0) still gets wet without a map (Low quality) and respects the map when active.
        TestNearlyEqual(TEXT("ground without map (Low) -> wet"),
                        FSCSkyShelter::EvaluateSurfaceOpenness(1.f, 0.f, false, false, 0.f, 1.f), 1.f, 1e-4f);
        TestNearlyEqual(TEXT("ground inside map under roof -> dry"),
                        FSCSkyShelter::EvaluateSurfaceOpenness(1.f, 0.f, true, true, 180.f, 1.f), 0.f, 1e-4f);

        // Non-ship component (hands, weapon, character, loose prop: Exterior=0, Ship=0) is never wetted.
        AActor* LooseProp = World->SpawnActor<AActor>();
        auto* PropMesh = NewObject<UStaticMeshComponent>(LooseProp, TEXT("LoosePropMesh"), RF_Transient);
        PropMesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
        PropMesh->SetLightingChannels(true, false, false);
        LooseProp->SetRootComponent(PropMesh);
        PropMesh->RegisterComponent();
        const TArray<float>& PropCpd = PropMesh->GetCustomPrimitiveData().Data;
        const float PropExt = PropCpd.IsValidIndex(FSCDirt::ExteriorDataIndex) ? PropCpd[FSCDirt::ExteriorDataIndex] : 0.f;
        const float PropShip = PropCpd.IsValidIndex(FSCDirt::WeatherShipDataIndex) ? PropCpd[FSCDirt::WeatherShipDataIndex] : 0.f;
        TestNearlyEqual(TEXT("non-ship prop has DirtExterior=0"), PropExt, 0.f, 1e-4f);
        TestNearlyEqual(TEXT("non-ship prop has WeatherShip=0"), PropShip, 0.f, 1e-4f);
        TestNearlyEqual(TEXT("non-ship prop inside map open sky -> unchanged (0)"),
                        FSCSkyShelter::EvaluateSurfaceOpenness(PropExt, PropShip, true, true, 0.f, 1.f), 0.f, 1e-4f);
        TestNearlyEqual(TEXT("non-ship prop outside map -> unchanged (0)"),
                        FSCSkyShelter::EvaluateSurfaceOpenness(PropExt, PropShip, true, false, 0.f, 1.f), 0.f, 1e-4f);
        TestNearlyEqual(TEXT("non-ship prop without map -> unchanged (0)"),
                        FSCSkyShelter::EvaluateSurfaceOpenness(PropExt, PropShip, false, false, 0.f, 1.f), 0.f, 1e-4f);
        LooseProp->Destroy();
    }

    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
