// WP-F10 PR 2 (docs/work-packages/WP-F10-scenario.md §7, §8): the terrain level's import path and the editor check.
//   UnrealCitizen.Prepare.TerrainBasis  the basis witness: three markers written by terrain-mesh's own glTF writer at pack
//                                       +X, +Y, +Z (1 m) imported by SCPrepareTerrain::ImportMesh (the environments'
//                                       importer path) land at (100, 0, 0), (0, 100, 0), (0, 0, 100) cm; the stamp lines
//                                       and the argument quoting round-trip
//   UnrealCitizen.Prepare.TerrainView   -UCTerrainView=<png> [-UCTerrainViewScenario=<id>, default phase1_route]: the
//                                       record's terrain level loaded with every environment level whose world frame lies
//                                       below the terrain frame placed through the world links (terrain-mesh's library,
//                                       `scviewer world-link`) and then the inverse of that level's level_from_authored;
//                                       a scene capture of it saved as PNG (needs a renderer: run without -nullrhi)
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCPrepareDeep.h"
#include "SCPrepareTerrain.h"
#include "UCScenario.h"
#include "AssetCompilingManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "SCSkyShelter.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "ContentStreaming.h"
#include "Dom/JsonObject.h"
#include "EditorLevelUtils.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "LevelEditorSubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshEditorData.h"
#include "UObject/Package.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

FString Writer()
{
    return FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("target/debug/scviewer.exe"));
}
/** A writer child's last line as a JSON object. */
TSharedPtr<FJsonObject> JsonOf(const FString& Args, FString& Error)
{
    FString Out;
    double Seconds = 0;
    TSharedPtr<FJsonObject> Root;
    if (!SCPrepareDeep::RunWriter(Writer(), Args, Out, Seconds, Error)) return nullptr;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(SCPrepareDeep::LastLine(Out)), Root) || !Root) Error = TEXT("no JSON from ") + Args;
    return Root;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainBasisTest, "UnrealCitizen.Prepare.TerrainBasis", Flags)
bool FSCTerrainBasisTest::RunTest(const FString&)
{
    // The stamp's lines and the argument quoting (the frame's JSON goes to the child whole).
    const SCPrepareTerrain::FStamp Stamp{TEXT("aa"), TEXT("bb"), TEXT("[{\"kind\":\"Container\",\"name\":\"A B\",\"occurrence\":0}]"), TEXT("cc"), 16};
    TestEqual(TEXT("the stamp lines"), SCPrepareTerrain::StampLines(Stamp),
              FString(TEXT("mesh=aa\nbundle=bb\nframe=[{\"kind\":\"Container\",\"name\":\"A B\",\"occurrence\":0}]\ntexels=16\nwriter=cc")));
    TestEqual(TEXT("an argument with quotes"), SCPrepareTerrain::QuoteArg(TEXT("[{\"a\":\"b c\"}]")), FString(TEXT("\"[{\\\"a\\\":\\\"b c\\\"}]\"")));
    TestEqual(TEXT("an argument ending in a backslash"), SCPrepareTerrain::QuoteArg(TEXT("C:\\a b\\")), FString(TEXT("\"C:\\a b\\\\\"")));
    TestEqual(TEXT("backslashes before a quote"), SCPrepareTerrain::QuoteArg(TEXT("a\\\"b")), FString(TEXT("\"a\\\\\\\"b\"")));
    if (!FPaths::FileExists(Writer()))
    {
        AddWarning(TEXT("UCTERRAIN basis witness skipped: no ") + Writer());
        return true;
    }
    // The frame's JSON passes through the child's command line whole: --frame with a name holding a space and quotes reaches
    // the parser (it is refused there as no world frame, not as a broken argument list).
    {
        FString Out, Error;
        double Seconds = 0;
        const FString Frame = SCPrepareTerrain::QuoteArg(TEXT("[{\"kind\":\"Container\",\"name\":\"a \\\"b\\\" c\",\"occurrence\":0}]"));
        SCPrepareDeep::RunWriter(Writer(), TEXT("terrain-mesh --pack nowhere.ucpack --frame ") + Frame + TEXT(" --texels 1 out/f10pr2/tests/none.glb"), Out, Seconds, Error);
        TestTrue(TEXT("the quoted frame reaches the command (it fails reading the pack, not parsing arguments): ") + Error, Error.Contains(TEXT("nowhere.ucpack")));
    }
    const FString Glb = FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("out/f10pr2/tests/basis.glb"));
    FString Out, Error;
    double Seconds = 0;
    if (!TestTrue(TEXT("terrain-mesh --basis-witness: ") + Error,
                  SCPrepareDeep::RunWriter(Writer(), TEXT("terrain-mesh --basis-witness ") + SCPrepareTerrain::QuoteArg(Glb), Out, Seconds, Error)))
        return false;
    const FString Package = TEXT("/Game/SC/Tests/F10Terrain/BasisWitness_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    UStaticMesh* Mesh = SCPrepareTerrain::ImportMesh(Glb, Package, Error);
    const FString File = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Package, FPackageName::GetAssetPackageExtension()));
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*File, false, true, true); };
    if (!TestNotNull(TEXT("the witness imported: ") + Error, Mesh)) return false;
    // The saved asset's source description: three triangles, each centroid at a marker.
    const FMeshDescription* Description = Mesh->GetPartial<FStaticMeshEditorData>().GetMeshDescription(0);
    if (!TestNotNull(TEXT("its source description"), Description)) return false;
    const FStaticMeshConstAttributes Attributes(*Description);
    const auto Positions = Attributes.GetVertexPositions();
    TArray<FVector> Centroids;
    for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
    {
        FVector Sum = FVector::ZeroVector;
        for (const FVertexID Vertex : Description->GetTriangleVertices(Triangle)) Sum += FVector(Positions[Vertex]);
        Centroids.Add(Sum / 3.0);
    }
    TestEqual(TEXT("three markers"), Centroids.Num(), 3);
    const FVector Expected[] = {FVector(100, 0, 0), FVector(0, 100, 0), FVector(0, 0, 100)};
    const TCHAR* Names[] = {TEXT("+X"), TEXT("+Y"), TEXT("+Z")};
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        double Best = TNumericLimits<double>::Max();
        FVector At = FVector::ZeroVector;
        for (const FVector& C : Centroids)
            if (FVector::Dist(C, Expected[Axis]) < Best)
            {
                Best = FVector::Dist(C, Expected[Axis]);
                At = C;
            }
        AddInfo(FString::Printf(TEXT("UCTERRAIN basis pack %s 1 m imported at %s cm (%.4f cm from %s)"), Names[Axis], *At.ToString(), Best, *Expected[Axis].ToString()));
        TestTrue(FString::Printf(TEXT("the pack %s marker at %s cm"), Names[Axis], *Expected[Axis].ToString()), Best < 0.01);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainViewTest, "UnrealCitizen.Prepare.TerrainView", Flags)
bool FSCTerrainViewTest::RunTest(const FString&)
{
    FString Png, Id = TEXT("phase1_route");
    FParse::Value(FCommandLine::Get(), TEXT("UCTerrainViewScenario="), Id);
    FUCPrepared Record;
    FString Error;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UCTerrainView="), Png) || !FUCPrepared::Load(Id, Record, Error) || !Record.TerrainLevel || !Record.Bundle ||
        !Record.World || !FPaths::FileExists(Writer()))
    {
        AddWarning(FString::Printf(TEXT("UCTERRAIN view skipped: no -UCTerrainView=<png>, or %s has no terrain level, or no writer (%s)"), *Id, *Error));
        return true;
    }
    const FString Content = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
    // The world section: the environment frames below the terrain frame (by structured path, the root segment first).
    const TSharedPtr<FJsonObject> World = JsonOf(FString::Printf(TEXT("pack-json \"%s\" --part world"), *FPaths::Combine(Content, Record.World->Pack)), Error);
    if (!TestTrue(TEXT("the world section: ") + Error, World.IsValid())) return false;
    const TArray<TSharedPtr<FJsonValue>>& Frames = World->GetObjectField(TEXT("world"))->GetArrayField(TEXT("frames"));
    TArray<FUCScenario::FFrameSegment> Terrain = Record.TerrainLevel->Frame;
    ULevelEditorSubsystem* Levels = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>();
    if (!TestTrue(TEXT("the terrain level loads"), Levels->LoadLevel(Record.TerrainLevel->Level))) return false;
    UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
    int32 Placed = 0;
    FVector Focus = FVector::ZeroVector;
    for (const TSharedPtr<FJsonValue>& Value : Frames)
    {
        const TSharedPtr<FJsonObject> Frame = Value->AsObject();
        FString Environment;
        if (!Frame->TryGetStringField(TEXT("environment"), Environment)) continue;
        TArray<FUCScenario::FFrameSegment> Path;
        FString PathError;
        if (!FUCScenario::ReadFrame(Frame->TryGetField(TEXT("path")), Path, PathError) || Path.Num() <= Terrain.Num() + 1) continue;
        const TArray<FUCScenario::FFrameSegment> Below(Path.GetData() + 1, Path.Num() - 1);
        if (TArray<FUCScenario::FFrameSegment>(Below.GetData(), Terrain.Num()) != Terrain) continue;
        const FUCPrepared::FEnvironmentEntry* Entry =
            Record.Environments.FindByPredicate([&](const FUCPrepared::FEnvironmentEntry& E) { return FUCScenario::SameContainer(E.Source, Environment); });
        if (!TestNotNull(TEXT("a record environment for ") + Environment, Entry)) continue;
        // p_terrain = t + R p_frame (µm, pack axes = the levels' axes), and a pack point p_mm sits in its level at
        // level_from_authored (p_mm / 10): so the environment level goes in at R (L − t_level) + t / 10⁴ (cm).
        const TSharedPtr<FJsonObject> Link =
            JsonOf(FString::Printf(TEXT("world-link --pack \"%s\" --from %s --to %s"), *FPaths::Combine(Content, Record.Bundle->Pack),
                                   *SCPrepareTerrain::QuoteArg(FUCScenario::FrameJson(Terrain)), *SCPrepareTerrain::QuoteArg(FUCScenario::FrameJson(Below))),
                   Error);
        if (!TestTrue(TEXT("the world link: ") + Error, Link.IsValid())) continue;
        const TArray<TSharedPtr<FJsonValue>>& T = Link->GetArrayField(TEXT("translation_um"));
        const TArray<TSharedPtr<FJsonValue>>& R = Link->GetArrayField(TEXT("rotation"));
        FMatrix M = FMatrix::Identity;
        for (int32 I = 0; I < 3; ++I)
            for (int32 J = 0; J < 3; ++J) M.M[J][I] = R[I]->AsArray()[J]->AsNumber(); // UE rows are the images of the basis vectors
        const FQuat Q(M);
        const FVector Translation(T[0]->AsNumber() / 1.0e4, T[1]->AsNumber() / 1.0e4, T[2]->AsNumber() / 1.0e4);
        const FTransform Placement(Q, Translation - Q.RotateVector(Entry->TranslationCm));
        AddInfo(FString::Printf(TEXT("UCTERRAIN place %s (%s) link_t_cm=%s link_q=%s level_from_authored_cm=%s level_transform=%s"), *Entry->Level, *Environment,
                                *Translation.ToString(), *Q.ToString(), *Entry->TranslationCm.ToString(), *Placement.ToHumanReadableString()));
        ULevelStreaming* Streaming = UEditorLevelUtils::AddLevelToWorld(EditorWorld, *Entry->Level, ULevelStreamingAlwaysLoaded::StaticClass(), Placement);
        if (!TestNotNull(TEXT("the environment level streamed in: ") + Entry->Level, Streaming)) continue;
        ++Placed;
        Focus = Translation;
    }
    TestTrue(TEXT("at least one environment below the terrain frame"), Placed > 0);
    // The terrain under the placed environment: the mesh vertex nearest its origin's horizontal position (the levels share
    // the pack axes, Z up in the city frame).
    for (AActor* Actor : EditorWorld->PersistentLevel->Actors)
        if (const AStaticMeshActor* Ground = Cast<AStaticMeshActor>(Actor); Ground && Ground->GetStaticMeshComponent()->GetStaticMesh())
            if (const FMeshDescription* Description = Ground->GetStaticMeshComponent()->GetStaticMesh()->GetPartial<FStaticMeshEditorData>().GetMeshDescription(0))
            {
                const auto Positions = FStaticMeshConstAttributes(*Description).GetVertexPositions();
                FVector Nearest = FVector::ZeroVector;
                double Best = TNumericLimits<double>::Max();
                for (const FVertexID V : Description->Vertices().GetElementIDs())
                {
                    const FVector P(Positions[V]);
                    if (const double D = FVector::DistSquared2D(P, Focus); D < Best)
                    {
                        Best = D;
                        Nearest = P;
                    }
                }
                AddInfo(FString::Printf(TEXT("UCTERRAIN under the environment origin %s: the nearest terrain vertex %s (%.1f m away horizontally, %.1f m below)"),
                                        *Focus.ToString(), *Nearest.ToString(), FMath::Sqrt(Best) / 100.0, (Focus.Z - Nearest.Z) / 100.0));
            }
    // Light and a capture: transient actors, the levels never saved.
    FActorSpawnParameters Transient;
    Transient.ObjectFlags = RF_Transient;
    ADirectionalLight* Sun = EditorWorld->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-35.0, 135.0, 0.0), Transient);
    UDirectionalLightComponent* SunLight = Cast<UDirectionalLightComponent>(Sun->GetLightComponent());
    SunLight->SetAtmosphereSunLight(true);
    SunLight->SetIntensity(8.0f);
    AActor* Sky = EditorWorld->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Transient);
    USkyAtmosphereComponent* Atmosphere = NewObject<USkyAtmosphereComponent>(Sky);
    Sky->SetRootComponent(Atmosphere);
    Atmosphere->RegisterComponent();
    ASkyLight* SkyLight = EditorWorld->SpawnActor<ASkyLight>(FVector::ZeroVector, FRotator::ZeroRotator, Transient);
    SkyLight->GetLightComponent()->bRealTimeCapture = true;
    SkyLight->GetLightComponent()->SetMobility(EComponentMobility::Movable);
    SkyLight->GetLightComponent()->RecaptureSky();
    FAssetCompilingManager::Get().FinishAllCompilation();
    IStreamingManager::Get().StreamAllResources(10.0f);
    int32 Saved = 0;
    // A wide view from above the environment, and one closer: the environment on the surface around it.
    const TPair<FVector, const TCHAR*> Views[] = {{FVector(-2000000.0, -1500000.0, 600000.0), TEXT("wide")}, {FVector(-250000.0, -180000.0, 90000.0), TEXT("near")}};
    for (const auto& [Offset, Name] : Views)
    {
        UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
        Target->RenderTargetFormat = RTF_RGBA8_SRGB;
        Target->InitAutoFormat(1920, 1080);
        Target->UpdateResourceImmediate(true);
        const FVector Eye = Focus + Offset;
        ASceneCapture2D* Camera = EditorWorld->SpawnActor<ASceneCapture2D>(Eye, (Focus - Eye).Rotation(), Transient);
        USceneCaptureComponent2D* Capture = Camera->GetCaptureComponent2D();
        Capture->TextureTarget = Target;
        Capture->CaptureSource = SCS_FinalColorLDR;
        Capture->FOVAngle = 60.0f;
        Capture->bCaptureEveryFrame = false;
        Capture->bCaptureOnMovement = false;
        Capture->PostProcessSettings.bOverride_AutoExposureMethod = true;
        Capture->PostProcessSettings.AutoExposureMethod = AEM_Manual;
        Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
        Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
        Capture->PostProcessSettings.bOverride_AutoExposureBias = true;
        Capture->PostProcessSettings.AutoExposureBias = 0.0f;
        FSCSkyShelter::ExcludeProxies(Capture);
        for (int32 Pass = 0; Pass < 4; ++Pass)
        {
            Capture->CaptureScene();
            FlushRenderingCommands();
        }
        const FString File = Png.Replace(TEXT(".png"), *FString::Printf(TEXT("-%s.png"), Name));
        FArchive* Ar = IFileManager::Get().CreateFileWriter(*File);
        const bool bOk = Ar && FImageUtils::ExportRenderTarget2DAsPNG(Target, *Ar);
        delete Ar;
        AddInfo(FString::Printf(TEXT("UCTERRAIN view %s eye=%s focus=%s png=%s ok=%d"), Name, *Eye.ToString(), *Focus.ToString(), *File, bOk));
        Saved += bOk;
    }
    TestEqual(TEXT("both views saved"), Saved, 2);
    // Leave without saving anything: an empty editor world in place of the changed one.
    GEditor->NewMap(/*bIsPartitionedWorld*/ false);
    return true;
}
#endif
