// SCBridge.Viewer.EngineGlow.*: per-vehicle engine glow across custom paint colours (both orders + paint removal),
// prepared ships (saved EngineGlowSlots surviving instancing + duplication with constant materials on static, skeletal
// and instanced components) and copied ships (retained imports sharing material instances).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCInstancing.h"
#include "SCMaterialBuilder.h"
#include "SCRigComponent.h"
#include "SCStarEngine.h"
#include "SCVehicle.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#if WITH_EDITOR
#include "Materials/MaterialInstanceConstantBuildData.h"
#endif
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

namespace
{
const FName EmissiveParam(TEXT("EmissiveStrength"));
const FName DiffuseParam(TEXT("DiffuseColor"));
const FLinearColor BaseColor(0.2f, 0.4f, 0.6f, 1.f);
const FLinearColor Paint0Color(0.1f, 0.7f, 0.3f, 1.f);
const FLinearColor CustomRed(0.9f, 0.1f, 0.2f, 1.f);
const FLinearColor CustomBlue(0.1f, 0.2f, 0.9f, 1.f);

UMaterialInterface* IllumMaster()
{
    return FSCMaterialBuilder::LoadMaster(*FSCMaterialBuilder::ParentPath(ESCMaster::Illum, ESCBlend::Opaque, false));
}

float EmissiveOf(const UMaterialInterface* Material)
{
    float Value = -1.f;
    if (Material) Material->GetScalarParameterValue(FHashedMaterialParameterInfo(EmissiveParam), Value);
    return Value;
}

FLinearColor DiffuseOf(const UMaterialInterface* Material)
{
    FLinearColor Color = FLinearColor::Black;
    if (Material) Material->GetVectorParameterValue(FHashedMaterialParameterInfo(DiffuseParam), Color);
    return Color;
}

FString PaletteJson(const FLinearColor& Primary)
{
    return FString::Printf(TEXT(R"({"primary":[%.6g,%.6g,%.6g]})"), Primary.R, Primary.G, Primary.B);
}

FString TintedSubJson(int32 SourceIndex, const TCHAR* Name)
{
    return FString::Printf(
        TEXT(R"({"index":%d,"submaterial_name":"%s","shader_family":"Illum","shader":"Illum",)"
             R"("authored_attributes":[{"name":"Diffuse","value":"1,1,1"}],)"
             R"("palette_routing":{"layer_channels":[],"material_channel":{"name":"primary"}},)"
             R"("decoded_feature_flags":{"tokens":[]},"texture_slots":[],"derived_textures":[],"layer_manifest":[]})"),
        SourceIndex, Name);
}

UMaterialInstanceDynamic* MakeDynamic(UMaterialInterface* Parent, UObject* Outer, const FLinearColor& Color, float Glow)
{
    UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(Parent, Outer);
    MID->SetFlags(RF_Transient);
    MID->SetVectorParameterValue(DiffuseParam, Color);
    MID->SetScalarParameterValue(EmissiveParam, Glow);
    return MID;
}

UMaterialInstanceConstant* MakeConstant(UMaterialInterface* Parent, const FLinearColor& Color, float Glow)
{
    auto* MIC = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient);
#if WITH_EDITOR
    FMaterialInstanceConstantBuildData& Edit = MIC->GetPartial<FMaterialInstanceConstantBuildData>();
    Edit.SetParentEditorOnly(Parent);
    Edit.SetVectorParameterValueEditorOnly(FMaterialParameterInfo(DiffuseParam), Color);
    Edit.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(EmissiveParam), Glow);
    MIC->PostEditChange();
#else
    MIC->Parent = Parent;
    MIC->VectorParameterValues.Emplace(FMaterialParameterInfo(DiffuseParam), Color);
    MIC->ScalarParameterValues.Emplace(FMaterialParameterInfo(EmissiveParam), Glow);
#endif
    return MIC;
}

void PopulateManifest(ASCVehicle* Ship)
{
    const FString Sidecar = TEXT("Data/ship.materials.json");
    FSCSceneManifest& M = Ship->Manifest;
    M.Root.EntityName = TEXT("Ship");
    M.Root.MeshAsset = TEXT("Data/hull.glb");
    M.Root.MaterialSidecar = Sidecar;
    M.Root.PaletteId = TEXT("palette/base");

    FSCMaterialSet& Set = M.Materials.AddDefaulted_GetRef();
    Set.Path = Sidecar;
    FSCSubmaterial& GlowSub = Set.Submaterials.AddDefaulted_GetRef();
    GlowSub.Index = 0;
    GlowSub.SourceIndex = 13;
    GlowSub.Name = TEXT("thruster");
    GlowSub.ShaderFamily = TEXT("Illum");
    GlowSub.Json = TintedSubJson(13, TEXT("thruster"));
    FSCSubmaterial& HullSub = Set.Submaterials.AddDefaulted_GetRef();
    HullSub.Index = 1;
    HullSub.SourceIndex = 2;
    HullSub.Name = TEXT("hull");
    HullSub.ShaderFamily = TEXT("Illum");
    HullSub.Json = TintedSubJson(2, TEXT("hull"));

    FSCPalette& Base = M.Palettes.AddDefaulted_GetRef();
    Base.Id = TEXT("palette/base");
    Base.Json = PaletteJson(BaseColor);
    FSCPalette& Paint0 = M.Palettes.AddDefaulted_GetRef();
    Paint0.Id = TEXT("palette/paint0");
    Paint0.Json = PaletteJson(Paint0Color);

    FSCPaintVariant& Variant = M.Paints.AddDefaulted_GetRef();
    Variant.DisplayName = TEXT("Paint 0");
    Variant.SubgeometryTag = TEXT("Paint_0");
    Variant.PaletteId = TEXT("palette/paint0");

    M.EngineGlow.MinStrength = 10.f;
    M.EngineGlow.MaxStrength = 100.f;
    M.EngineGlow.DefaultStrength = 50.f;
}

USceneComponent* AddAnchor(ASCVehicle* Ship, const TCHAR* Name)
{
    auto* Anchor = NewObject<USceneComponent>(Ship, MakeUniqueObjectName(Ship, USceneComponent::StaticClass(), FName(Name)), RF_Transient);
    Ship->AddInstanceComponent(Anchor);
    Anchor->SetupAttachment(Ship->GetRootComponent());
    return Anchor;
}

UStaticMeshComponent* AddStatic(ASCVehicle* Ship, USceneComponent* Parent, const TCHAR* Asset, UMaterialInterface* Slot0,
                                UMaterialInterface* Slot1 = nullptr)
{
    auto* C = NewObject<UStaticMeshComponent>(Ship, MakeUniqueObjectName(Ship, UStaticMeshComponent::StaticClass(), TEXT("Mesh")), RF_Transient);
    Ship->AddInstanceComponent(C);
    C->SetupAttachment(Parent);
    C->ComponentTags.Add(FName(Asset));
    C->SetMaterial(0, Slot0);
    if (Slot1) C->SetMaterial(1, Slot1);
    return C;
}

USCRigComponent* AddRig(ASCVehicle* Ship, USceneComponent* Parent, const TCHAR* Asset, UMaterialInterface* Slot0)
{
    auto* Rig = NewObject<USCRigComponent>(Ship, MakeUniqueObjectName(Ship, USCRigComponent::StaticClass(), TEXT("Rig")), RF_Transient);
    Ship->AddInstanceComponent(Rig);
    Ship->Rigs.Add(Rig);
    Rig->SetupAttachment(Parent);
    Rig->MeshAsset = Asset;
    Rig->OwnerEntity = TEXT("Nozzle");
    Rig->SetMaterial(0, Slot0);
    return Rig;
}

void AddPaintSlot(ASCVehicle* Ship, UMeshComponent* C, int32 Slot, UMaterialInterface* DefaultMat, UMaterialInterface* Paint0Mat, int32 Ordinal)
{
    FSCPaintSlot& Entry = Ship->PaintSlots.AddDefaulted_GetRef();
    Entry.Component = C;
    Entry.Slot = Slot;
    Entry.Default = DefaultMat;
    Entry.DefaultSource = {TEXT("Data/ship.materials.json"), TEXT("palette/base"), FString(), Ordinal};
    if (Paint0Mat)
    {
        Entry.Paints.Add(Paint0Mat);
        Entry.Sources.Add({TEXT("Data/ship.materials.json"), TEXT("palette/paint0"), FString(), Ordinal});
    }
}

struct FLiveShipFixture
{
    ASCVehicle* Ship = nullptr;
    UStaticMeshComponent* Engine = nullptr;
    UStaticMeshComponent* Hull = nullptr;
    USCRigComponent* Rig = nullptr;
    UMaterialInstanceDynamic* BaseGlow = nullptr;
    UMaterialInstanceDynamic* BaseHull = nullptr;
    UMaterialInstanceDynamic* Paint0Glow = nullptr;
    UMaterialInstanceDynamic* Paint0Hull = nullptr;
};

FLiveShipFixture MakeLiveShip(UWorld* World, UMaterialInterface* Master)
{
    FLiveShipFixture F;
    F.Ship = World->SpawnActor<ASCVehicle>();
    PopulateManifest(F.Ship);
    F.BaseGlow = MakeDynamic(Master, F.Ship, BaseColor, 50.f);
    F.BaseHull = MakeDynamic(Master, F.Ship, BaseColor, 0.f);
    F.Paint0Glow = MakeDynamic(Master, F.Ship, Paint0Color, 50.f);
    F.Paint0Hull = MakeDynamic(Master, F.Ship, Paint0Color, 0.f);
    F.Ship->Materials = {F.BaseGlow, F.BaseHull, F.Paint0Glow, F.Paint0Hull};

    F.Hull = AddStatic(F.Ship, AddAnchor(F.Ship, TEXT("HullAnchor")), TEXT("Data/hull.glb"), F.BaseHull);
    F.Engine = AddStatic(F.Ship, AddAnchor(F.Ship, TEXT("EngineAnchor")), TEXT("Data/engine.glb"), F.BaseGlow, F.BaseHull);
    F.Rig = AddRig(F.Ship, AddAnchor(F.Ship, TEXT("NozzleAnchor")), TEXT("Data/nozzle.glb"), F.BaseGlow);

    AddPaintSlot(F.Ship, F.Hull, 0, F.BaseHull, F.Paint0Hull, 1);
    AddPaintSlot(F.Ship, F.Engine, 0, F.BaseGlow, F.Paint0Glow, 0);
    AddPaintSlot(F.Ship, F.Engine, 1, F.BaseHull, F.Paint0Hull, 1);
    AddPaintSlot(F.Ship, F.Rig, 0, F.BaseGlow, F.Paint0Glow, 0);

    FSCThrusterBinding& Thruster = F.Ship->Thrusters.AddDefaulted_GetRef();
    Thruster.Rig = F.Rig;
    Thruster.bHasGlow = true;
    Thruster.Glow = FVector(10.0, 40.0, 80.0);

    // Record glow slots via the same helper SCImportJob::Place uses.
    F.Ship->RecordEngineGlowSlot(F.Engine, 0);
    F.Ship->RecordEngineGlowSlot(F.Rig, 0, 0);
    return F;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCEngineGlowPaintThenGlow, "SCBridge.Viewer.EngineGlow.PaintThenGlow",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCEngineGlowPaintThenGlow::RunTest(const FString&)
{
    UMaterialInterface* Master = IllumMaster();
    if (!TestNotNull(TEXT("SC Illum master asset"), Master)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    const FLiveShipFixture F = MakeLiveShip(World, Master);
    TestTrue(TEXT("custom paint colours apply"), F.Ship->SetPaintColors({{TEXT("primary"), CustomRed}}));
    TestTrue(TEXT("custom paint reaches the glow slot before the control is used"),
        DiffuseOf(F.Engine->GetMaterial(0)).Equals(CustomRed, 1e-4f) && EmissiveOf(F.Engine->GetMaterial(0)) == 50.f);

    F.Ship->SetEngineGlow(100.f);
    TestEqual(TEXT("static glow slot takes the new strength after custom paint"), EmissiveOf(F.Engine->GetMaterial(0)), 100.f);
    TestTrue(TEXT("static glow slot keeps the custom paint colour"), DiffuseOf(F.Engine->GetMaterial(0)).Equals(CustomRed, 1e-4f));
    TestEqual(TEXT("skeletal glow slot takes the new strength after custom paint"), EmissiveOf(F.Rig->GetMaterial(0)), 100.f);
    TestTrue(TEXT("skeletal glow slot keeps the custom paint colour"), DiffuseOf(F.Rig->GetMaterial(0)).Equals(CustomRed, 1e-4f));
    TestEqual(TEXT("non-glow slot on the same mesh stays unlit"), EmissiveOf(F.Engine->GetMaterial(1)), 0.f);
    TestEqual(TEXT("non-glow hull mesh stays unlit"), EmissiveOf(F.Hull->GetMaterial(0)), 0.f);
    TestEqual(TEXT("base glow material stays untouched"), EmissiveOf(F.BaseGlow), 50.f);

    // Taking custom paint off restores the base colour while keeping the chosen glow strength and leaving non-glow shared.
    TestTrue(TEXT("custom paint colours clear"), F.Ship->SetPaintColors({}));
    TestTrue(TEXT("static glow slot restores base colour"), DiffuseOf(F.Engine->GetMaterial(0)).Equals(BaseColor, 1e-4f));
    TestEqual(TEXT("static glow slot keeps strength after paint removal"), EmissiveOf(F.Engine->GetMaterial(0)), 100.f);
    TestTrue(TEXT("skeletal glow slot restores base colour"), DiffuseOf(F.Rig->GetMaterial(0)).Equals(BaseColor, 1e-4f));
    TestEqual(TEXT("skeletal glow slot keeps strength after paint removal"), EmissiveOf(F.Rig->GetMaterial(0)), 100.f);
    TestEqual(TEXT("non-glow slot returns to shared base hull"), F.Engine->GetMaterial(1), static_cast<UMaterialInterface*>(F.BaseHull));
    TestEqual(TEXT("hull returns to shared base hull"), F.Hull->GetMaterial(0), static_cast<UMaterialInterface*>(F.BaseHull));

    UMaterialInterface* OwnedBefore = F.Engine->GetMaterial(0);
    F.Ship->SetEngineGlow(25.f);
    TestEqual(TEXT("later control call reuses the owned glow instance"), F.Engine->GetMaterial(0), OwnedBefore);
    TestEqual(TEXT("later control call updates strength"), EmissiveOf(F.Engine->GetMaterial(0)), 25.f);
    TestEqual(TEXT("base glow material still untouched"), EmissiveOf(F.BaseGlow), 50.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCEngineGlowGlowThenPaint, "SCBridge.Viewer.EngineGlow.GlowThenPaint",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCEngineGlowGlowThenPaint::RunTest(const FString&)
{
    UMaterialInterface* Master = IllumMaster();
    if (!TestNotNull(TEXT("SC Illum master asset"), Master)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    const FLiveShipFixture F = MakeLiveShip(World, Master);
    F.Ship->SetEngineGlow(80.f);
    TestEqual(TEXT("initial glow applied"), EmissiveOf(F.Engine->GetMaterial(0)), 80.f);
    TestEqual(TEXT("base glow material stays untouched"), EmissiveOf(F.BaseGlow), 50.f);

    TestTrue(TEXT("custom paint applied after glow"), F.Ship->SetPaintColors({{TEXT("primary"), CustomRed}}));
    TestTrue(TEXT("static glow slot takes custom colour"), DiffuseOf(F.Engine->GetMaterial(0)).Equals(CustomRed, 1e-4f));
    TestEqual(TEXT("static glow slot keeps strength set before paint"), EmissiveOf(F.Engine->GetMaterial(0)), 80.f);
    TestTrue(TEXT("skeletal glow slot takes custom colour"), DiffuseOf(F.Rig->GetMaterial(0)).Equals(CustomRed, 1e-4f));
    TestEqual(TEXT("skeletal glow slot keeps strength set before paint"), EmissiveOf(F.Rig->GetMaterial(0)), 80.f);
    TestEqual(TEXT("non-glow slot keeps custom colour without glow"), EmissiveOf(F.Engine->GetMaterial(1)), 0.f);

    F.Ship->SetEngineGlow(20.f);
    TestEqual(TEXT("control still drives painted glow slot"), EmissiveOf(F.Engine->GetMaterial(0)), 20.f);
    TestTrue(TEXT("painted glow slot keeps custom colour after update"), DiffuseOf(F.Engine->GetMaterial(0)).Equals(CustomRed, 1e-4f));

    TestTrue(TEXT("custom paint removed"), F.Ship->SetPaintColors({}));
    TestTrue(TEXT("base colour restored"), DiffuseOf(F.Engine->GetMaterial(0)).Equals(BaseColor, 1e-4f));
    TestEqual(TEXT("strength survives paint removal"), EmissiveOf(F.Engine->GetMaterial(0)), 20.f);

    TestTrue(TEXT("switching paint succeeds"), F.Ship->SetPaint(0));
    TestTrue(TEXT("new paint colour applied to glow slot"), DiffuseOf(F.Engine->GetMaterial(0)).Equals(Paint0Color, 1e-4f));
    TestEqual(TEXT("strength survives paint switch"), EmissiveOf(F.Engine->GetMaterial(0)), 20.f);
    TestEqual(TEXT("new paint's base glow material stays untouched"), EmissiveOf(F.Paint0Glow), 50.f);
    TestEqual(TEXT("non-glow slot uses new paint's shared hull"), F.Engine->GetMaterial(1), static_cast<UMaterialInterface*>(F.Paint0Hull));

    // Thruster preview set before custom paint also survives custom paint colours.
    TestTrue(TEXT("thruster preview runs"), F.Ship->SetThrusterPreview(ESCThrusterPreviewMode::Full));
    const float ExpectedRig = float(40.0 * FSCStarEngine::Get().SceneUnitNits);
    TestEqual(TEXT("thruster preview drives rig thruster glow"), EmissiveOf(F.Rig->GetMaterial(0)), ExpectedRig);
    TestTrue(TEXT("custom paint over thruster preview"), F.Ship->SetPaintColors({{TEXT("primary"), CustomBlue}}));
    TestTrue(TEXT("rig takes custom colour"), DiffuseOf(F.Rig->GetMaterial(0)).Equals(CustomBlue, 1e-4f));
    TestEqual(TEXT("rig keeps thruster preview glow"), EmissiveOf(F.Rig->GetMaterial(0)), ExpectedRig);
    TestEqual(TEXT("non-thruster glow slot keeps preview default glow"), EmissiveOf(F.Engine->GetMaterial(0)), 50.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCEngineGlowPrepared, "SCBridge.Viewer.EngineGlow.Prepared",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCEngineGlowPrepared::RunTest(const FString&)
{
    UMaterialInterface* Master = IllumMaster();
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("SC Illum master asset"), Master) || !TestNotNull(TEXT("Cube mesh"), Cube)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    const FProperty* SlotsProp = ASCVehicle::StaticClass()->FindPropertyByName(TEXT("EngineGlowSlots"));
    TestTrue(TEXT("EngineGlowSlots is a saved UPROPERTY"), SlotsProp && !SlotsProp->HasAnyPropertyFlags(CPF_Transient));

    // Build a ship with constant materials, consolidate two dark rigid glow parts into an ISM (as cook does), then
    // duplicate the actor to exercise persistent serialization of EngineGlowSlots.
    ASCVehicle* Source = World->SpawnActor<ASCVehicle>();
    PopulateManifest(Source);
    UMaterialInstanceConstant* GlowMIC = MakeConstant(Master, BaseColor, 50.f);
    UMaterialInstanceConstant* DarkGlowMIC = MakeConstant(Master, BaseColor, 0.f);
    UMaterialInstanceConstant* HullMIC = MakeConstant(Master, BaseColor, 0.f);

    UStaticMeshComponent* SourceEngine = AddStatic(Source, AddAnchor(Source, TEXT("EngineAnchor")), TEXT("Data/engine.glb"), GlowMIC, HullMIC);
    USCRigComponent* SourceRig = AddRig(Source, AddAnchor(Source, TEXT("NozzleAnchor")), TEXT("Data/nozzle.glb"), GlowMIC);
    AddStatic(Source, AddAnchor(Source, TEXT("HullAnchor")), TEXT("Data/hull.glb"), HullMIC);
    UStaticMeshComponent* SourceCollision = AddStatic(Source, AddAnchor(Source, TEXT("ColliderAnchor")), TEXT("Data/engine.glb"), GlowMIC);
    SourceCollision->ComponentTags.Add(TEXT("SCGameCollision"));

    // Two identical rigid glow parts starting dark (0 nits): FSCInstancing::Consolidate merges them into one ISM and
    // must remap their EngineGlowSlots entries onto that ISM.
    auto AddVent = [&]() {
        UStaticMeshComponent* C = AddStatic(Source, Source->GetRootComponent(), TEXT("Data/vent.glb"), DarkGlowMIC);
        C->SetStaticMesh(Cube);
        C->RegisterComponent();
        Source->RecordEngineGlowSlot(C, 0);
        return C;
    };
    AddVent();
    AddVent();

    FSCThrusterBinding& Thruster = Source->Thrusters.AddDefaulted_GetRef();
    Thruster.Rig = SourceRig;
    Thruster.bHasGlow = true;
    Thruster.Glow = FVector(10.0, 40.0, 80.0);

    Source->RecordEngineGlowSlot(SourceEngine, 0);
    Source->RecordEngineGlowSlot(SourceRig, 0, 0);

    const FSCInstancingStats Instancing = FSCInstancing::Consolidate(Source);
    TestEqual(TEXT("two rigid dark glow parts consolidated into one ISM"), Instancing.Instanced, 1);
    TestEqual(TEXT("EngineGlowSlots remapped and deduplicated after instancing"), Source->EngineGlowSlots.Num(), 3);

    Source->ClearFlags(RF_Transient);
    for (UActorComponent* C : Source->GetComponents()) C->ClearFlags(RF_Transient);
    ASCVehicle* Ship = DuplicateObject<ASCVehicle>(Source, Source->GetOuter());
    if (!TestNotNull(TEXT("duplicated prepared ship"), Ship)) return false;
    TestEqual(TEXT("saved EngineGlowSlots survives duplication"), Ship->EngineGlowSlots.Num(), 3);

    UStaticMeshComponent* Engine = nullptr;
    USCRigComponent* Rig = nullptr;
    UInstancedStaticMeshComponent* Vent = nullptr;
    for (const FSCEngineGlowSlot& Entry : Ship->EngineGlowSlots)
    {
        UMeshComponent* C = Entry.Component.Get();
        if (!TestNotNull(TEXT("duplicated glow slot component is valid"), C)) return false;
        TestEqual(TEXT("duplicated glow slot points to the duplicated actor's component"), C->GetOwner(), static_cast<AActor*>(Ship));
        if (auto* R = Cast<USCRigComponent>(C))
        {
            Rig = R;
            TestEqual(TEXT("duplicated rig slot keeps its thruster index"), Entry.Thruster, 0);
        }
        else if (auto* I = Cast<UInstancedStaticMeshComponent>(C)) Vent = I;
        else if (auto* S = Cast<UStaticMeshComponent>(C)) Engine = S;
    }
    UStaticMeshComponent *Hull = nullptr, *Collision = nullptr;
    TArray<UStaticMeshComponent*> Statics;
    Ship->GetComponents(Statics);
    for (UStaticMeshComponent* C : Statics)
    {
        if (C->ComponentHasTag(TEXT("Data/hull.glb"))) Hull = C;
        else if (C->ComponentHasTag(TEXT("SCGameCollision"))) Collision = C;
    }
    if (!TestTrue(TEXT("all duplicated components resolved"), Engine && Rig && Vent && Hull && Collision)) return false;

    // Nothing happens before the control is used.
    TestEqual(TEXT("static glow slot starts as constant"), Engine->GetMaterial(0), static_cast<UMaterialInterface*>(GlowMIC));
    TestEqual(TEXT("skeletal glow slot starts as constant"), Rig->GetMaterial(0), static_cast<UMaterialInterface*>(GlowMIC));
    TestEqual(TEXT("instanced glow slot starts as constant"), Vent->GetMaterial(0), static_cast<UMaterialInterface*>(DarkGlowMIC));

    Ship->SetEngineGlow(100.f);
    TestNotNull(TEXT("static glow slot gets a dynamic instance"), Cast<UMaterialInstanceDynamic>(Engine->GetMaterial(0)));
    TestNotNull(TEXT("skeletal glow slot gets a dynamic instance"), Cast<UMaterialInstanceDynamic>(Rig->GetMaterial(0)));
    TestNotNull(TEXT("instanced glow slot gets a dynamic instance"), Cast<UMaterialInstanceDynamic>(Vent->GetMaterial(0)));
    TestEqual(TEXT("static glow strength updated"), EmissiveOf(Engine->GetMaterial(0)), 100.f);
    TestEqual(TEXT("skeletal glow strength updated"), EmissiveOf(Rig->GetMaterial(0)), 100.f);
    TestEqual(TEXT("instanced glow strength updated"), EmissiveOf(Vent->GetMaterial(0)), 100.f);
    TestTrue(TEXT("dynamic instance inherits cooked colour"), DiffuseOf(Engine->GetMaterial(0)).Equals(BaseColor, 1e-4f));
    TestEqual(TEXT("cooked constant material stays untouched"), EmissiveOf(GlowMIC), 50.f);
    TestEqual(TEXT("dark cooked constant material stays untouched"), EmissiveOf(DarkGlowMIC), 0.f);
    TestEqual(TEXT("source actor stays untouched"), SourceEngine->GetMaterial(0), static_cast<UMaterialInterface*>(GlowMIC));
    TestEqual(TEXT("static non-glow slot stays shared constant"), Engine->GetMaterial(1), static_cast<UMaterialInterface*>(HullMIC));
    TestEqual(TEXT("hull slot stays shared constant"), Hull->GetMaterial(0), static_cast<UMaterialInterface*>(HullMIC));
    TestEqual(TEXT("collision-only component stays untouched"), Collision->GetMaterial(0), static_cast<UMaterialInterface*>(GlowMIC));

    // Thruster preview drives the duplicated rig thruster's slot from its saved thruster index.
    TestTrue(TEXT("thruster preview runs on prepared ship"), Ship->SetThrusterPreview(ESCThrusterPreviewMode::Full));
    TestEqual(TEXT("prepared rig thruster takes its per-thruster glow"), EmissiveOf(Rig->GetMaterial(0)),
        float(40.0 * FSCStarEngine::Get().SceneUnitNits));
    TestEqual(TEXT("prepared static glow slot takes default preview glow"), EmissiveOf(Engine->GetMaterial(0)), 50.f);
    TestEqual(TEXT("prepared instanced glow slot takes default preview glow"), EmissiveOf(Vent->GetMaterial(0)), 50.f);
    TestEqual(TEXT("non-glow slots still untouched after preview"), Engine->GetMaterial(1), static_cast<UMaterialInterface*>(HullMIC));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCEngineGlowTwoCopies, "SCBridge.Viewer.EngineGlow.TwoCopies",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCEngineGlowTwoCopies::RunTest(const FString&)
{
    UMaterialInterface* Master = IllumMaster();
    if (!TestNotNull(TEXT("SC Illum master asset"), Master)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    // Two retained copies sharing the same dynamic material instances, each recording its own EngineGlowSlots via Place.
    UPackage* Shared = GetTransientPackage();
    UMaterialInstanceDynamic* SharedGlow = MakeDynamic(Master, Shared, BaseColor, 50.f);
    UMaterialInstanceDynamic* SharedHull = MakeDynamic(Master, Shared, BaseColor, 0.f);
    auto MakeCopy = [&](UStaticMeshComponent*& OutEngine, UStaticMeshComponent*& OutHull, USCRigComponent*& OutRig) {
        ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
        PopulateManifest(Ship);
        Ship->Materials = {SharedGlow, SharedHull};
        OutHull = AddStatic(Ship, AddAnchor(Ship, TEXT("HullAnchor")), TEXT("Data/hull.glb"), SharedHull);
        OutEngine = AddStatic(Ship, AddAnchor(Ship, TEXT("EngineAnchor")), TEXT("Data/engine.glb"), SharedGlow, SharedHull);
        OutRig = AddRig(Ship, AddAnchor(Ship, TEXT("NozzleAnchor")), TEXT("Data/nozzle.glb"), SharedGlow);
        FSCThrusterBinding& Thruster = Ship->Thrusters.AddDefaulted_GetRef();
        Thruster.Rig = OutRig;
        Thruster.bHasGlow = true;
        Thruster.Glow = FVector(10.0, 40.0, 80.0);
        Ship->RecordEngineGlowSlot(OutEngine, 0);
        Ship->RecordEngineGlowSlot(OutRig, 0, 0);
        return Ship;
    };
    UStaticMeshComponent *EngineA = nullptr, *HullA = nullptr, *EngineB = nullptr, *HullB = nullptr;
    USCRigComponent *RigA = nullptr, *RigB = nullptr;
    ASCVehicle* ShipA = MakeCopy(EngineA, HullA, RigA);
    ASCVehicle* ShipB = MakeCopy(EngineB, HullB, RigB);

    ShipA->SetEngineGlow(100.f);
    TestEqual(TEXT("ship A static glow updated"), EmissiveOf(EngineA->GetMaterial(0)), 100.f);
    TestEqual(TEXT("ship A rig glow updated"), EmissiveOf(RigA->GetMaterial(0)), 100.f);
    TestEqual(TEXT("ship B static glow untouched"), EngineB->GetMaterial(0), static_cast<UMaterialInterface*>(SharedGlow));
    TestEqual(TEXT("ship B rig glow untouched"), EmissiveOf(RigB->GetMaterial(0)), 50.f);
    TestEqual(TEXT("shared glow instance untouched"), EmissiveOf(SharedGlow), 50.f);
    TestEqual(TEXT("ship A non-glow stays shared"), EngineA->GetMaterial(1), static_cast<UMaterialInterface*>(SharedHull));
    TestEqual(TEXT("ship B non-glow stays shared"), EngineB->GetMaterial(1), static_cast<UMaterialInterface*>(SharedHull));
    TestEqual(TEXT("hulls stay shared"), HullA->GetMaterial(0), HullB->GetMaterial(0));

    // Thruster preview on ship A must not touch ship B; preview off on ship B must not touch ship A.
    const float ExpectedRig = float(40.0 * FSCStarEngine::Get().SceneUnitNits);
    TestTrue(TEXT("ship A thruster preview full"), ShipA->SetThrusterPreview(ESCThrusterPreviewMode::Full));
    TestEqual(TEXT("ship A rig takes thruster preview glow"), EmissiveOf(RigA->GetMaterial(0)), ExpectedRig);
    TestEqual(TEXT("ship B rig untouched by ship A preview"), EmissiveOf(RigB->GetMaterial(0)), 50.f);
    TestEqual(TEXT("ship B engine untouched by ship A preview"), EmissiveOf(EngineB->GetMaterial(0)), 50.f);

    TestTrue(TEXT("ship B thruster preview off"), ShipB->SetThrusterPreview(ESCThrusterPreviewMode::Off));
    TestEqual(TEXT("ship B rig goes dark"), EmissiveOf(RigB->GetMaterial(0)), 0.f);
    TestEqual(TEXT("ship B engine goes dark"), EmissiveOf(EngineB->GetMaterial(0)), 0.f);
    TestEqual(TEXT("ship A rig keeps its preview glow"), EmissiveOf(RigA->GetMaterial(0)), ExpectedRig);
    TestEqual(TEXT("ship A engine keeps its preview glow"), EmissiveOf(EngineA->GetMaterial(0)), 50.f);

    const FProperty* OwnedProp = ASCVehicle::StaticClass()->FindPropertyByName(TEXT("OwnedEngineGlowMaterials"));
    TestTrue(TEXT("per-vehicle glow instances are held in a transient UPROPERTY for GC"),
        OwnedProp && OwnedProp->HasAnyPropertyFlags(CPF_Transient));
    return true;
}
#endif
