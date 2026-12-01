// SCPrepareTerrain (SCPrepareTerrain.h): the terrain level's mesh, stamp and deep checks (WP-F10 PR 2).
#include "SCPrepareTerrain.h"
#include "SCPrepareDeep.h"
#include "SCMeshImporter.h"
#include "SCMeshes.h"
#include "SCPackageSource.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCPrepareTerrain, Log, All);

FString SCPrepareTerrain::StampLines(const FStamp& S)
{
    return FString::Printf(TEXT("mesh=%s\nbundle=%s\nframe=%s\ntexels=%d\nwriter=%s"), *S.Mesh, *S.Bundle, *S.Frame, S.Texels, *S.Writer);
}

bool SCPrepareTerrain::ReadStamp(const FString& Level, FStamp& Out)
{
    Out = FStamp();
    TArray<FString> Lines;
    if (Level.IsEmpty() || !FFileHelper::LoadFileToStringArray(Lines, *FUCPrepared::StampFile(Level)) || Lines.Num() < 3) return false;
    TMap<FString, FString> Values;
    for (int32 I = 3; I < Lines.Num(); ++I)
    {
        FString Key, Value;
        if (Lines[I].Split(TEXT("="), &Key, &Value)) Values.Add(Key.TrimStartAndEnd(), Value.TrimStartAndEnd());
    }
    const FString* Texels = Values.Find(TEXT("texels"));
    if (!Values.Contains(TEXT("mesh")) || !Values.Contains(TEXT("bundle")) || !Values.Contains(TEXT("frame")) || !Values.Contains(TEXT("writer")) || !Texels ||
        !Texels->IsNumeric())
        return false;
    Out.Mesh = Values[TEXT("mesh")];
    Out.Bundle = Values[TEXT("bundle")];
    Out.Frame = Values[TEXT("frame")];
    Out.Writer = Values[TEXT("writer")];
    Out.Texels = FCString::Atoi(**Texels);
    return true;
}

FString SCPrepareTerrain::QuoteArg(const FString& Arg)
{
    FString Out = TEXT("\"");
    int32 Backslashes = 0;
    for (const TCHAR C : Arg)
    {
        if (C == TEXT('\\'))
        {
            ++Backslashes;
            continue;
        }
        if (C == TEXT('"'))
        {
            Out += FString::ChrN(Backslashes * 2 + 1, TEXT('\\'));
            Out += TEXT('"');
        }
        else
        {
            Out += FString::ChrN(Backslashes, TEXT('\\'));
            Out += C;
        }
        Backslashes = 0;
    }
    Out += FString::ChrN(Backslashes * 2, TEXT('\\'));
    return Out + TEXT("\"");
}

bool SCPrepareTerrain::WriteMesh(const FString& Writer, const FString& BundleFile, const TArray<FUCScenario::FFrameSegment>& Frame, int32 Texels,
                                 const FString& OutGlb, FString& OutDigest, FString& OutBundle, FString& OutLast, FString& Error)
{
    IFileManager::Get().Delete(*OutGlb, false, true, true);
    const FString Args = FString::Printf(TEXT("terrain-mesh --pack %s --frame %s --texels %d %s"), *QuoteArg(BundleFile), *QuoteArg(FUCScenario::FrameJson(Frame)),
                                         Texels, *QuoteArg(OutGlb));
    FString Out;
    double Seconds = 0, PeakMb = 0;
    if (!SCPrepareDeep::RunWriter(Writer, Args, Out, Seconds, Error, &PeakMb)) return false;
    // "terrain body=… centre=… …" then "<path> <bytes> bytes <blake3> vertices=<n> triangles=<n> bundle=<digest>".
    OutLast = SCPrepareDeep::LastLine(Out);
    FString Left, Right, Printed;
    if (!OutLast.Split(TEXT(" bytes "), &Left, &Right) || !Right.Split(TEXT(" "), &Printed, &Right))
    {
        Error = TEXT("terrain-mesh: unexpected writer output: ") + Out.Right(500);
        return false;
    }
    OutBundle = SCPrepareDeep::Token(OutLast, TEXT("bundle"));
    if (!SCPrepareDeep::FileDigest(OutGlb, OutDigest, Error)) return false;
    if (OutDigest != Printed)
    {
        Error = FString::Printf(TEXT("terrain-mesh printed %s, the file holds %s"), *Printed, *OutDigest);
        return false;
    }
    TArray<FString> Lines;
    Out.ParseIntoArrayLines(Lines);
    UE_LOG(LogSCPrepareTerrain, Display, TEXT("SC_PREPARE terrain_mesh %s | %s seconds=%.1f peak_child_mb=%.0f"),
           Lines.Num() >= 2 ? *Lines[Lines.Num() - 2] : TEXT(""), *OutLast, Seconds, PeakMb);
    return true;
}

UStaticMesh* SCPrepareTerrain::ImportMesh(const FString& GlbFile, const FString& PackagePath, FString& Error)
{
    // The environments' importer: the glb's scene through FSCMeshes::Position into a mesh description, then the static mesh
    // the importer builds from it (its source model kept, so the saved asset is a real one).
    const FSCFolderPackageSource Source(FPaths::GetPath(GlbFile));
    FSCDerivedMesh Data;
    if (!FSCMeshImporter::Derive(Source, FPaths::GetCleanFilename(GlbFile), Data, Error)) return nullptr;
    if (Data.Description.Triangles().Num() == 0)
    {
        Error = GlbFile + TEXT(": no triangles");
        return nullptr;
    }
    const FString File = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension()));
    if (FindPackage(nullptr, *PackagePath))
    {
        Error = FString::Printf(TEXT("%s is loaded: it cannot be replaced in this process"), *PackagePath);
        return nullptr;
    }
    UPackage* Package = CreatePackage(*PackagePath);
    FSCMeshBuildStats Stats;
    UStaticMesh* Mesh = FSCMeshes::Instantiate(Data, Package, FName(*FPackageName::GetShortName(PackagePath)), /*bBuildCollision*/ false, nullptr, Stats, Error);
    if (!Mesh) return nullptr;
    Mesh->ClearFlags(RF_Transient);
    Mesh->SetFlags(RF_Public | RF_Standalone);
    ForEachObjectWithOuter(Mesh, [](UObject* Inner) { Inner->ClearFlags(RF_Transient); });
    Package->MarkPackageDirty();
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    Args.SaveFlags = SAVE_NoError;
    const FSavePackageResultStruct Saved = UPackage::Save(Package, Mesh, *File, Args);
    if (Saved.Result != ESavePackageResult::Success)
    {
        Error = FString::Printf(TEXT("cannot save %s (result %d)"), *PackagePath, int32(Saved.Result));
        return nullptr;
    }
    UE_LOG(LogSCPrepareTerrain, Display, TEXT("SC_PREPARE terrain mesh %s triangles=%d vertices=%d nanite=%d build_seconds=%.1f bounds_cm=%s"), *PackagePath,
           Stats.Triangles, Data.Description.Vertices().Num(), Stats.bNaniteEnabled, Stats.BuildSeconds, *Mesh->GetBoundingBox().ToString());
    return Mesh;
}

bool SCPrepareTerrain::PlaceMesh(UWorld* World, UStaticMesh* Mesh, const FString& Label, FString& Error)
{
    AStaticMeshActor* Actor = World ? World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator) : nullptr;
    if (!Actor)
    {
        Error = TEXT("cannot place the terrain mesh");
        return false;
    }
    Actor->SetActorLabel(Label);
    UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
    Component->SetMobility(EComponentMobility::Static);
    Component->SetStaticMesh(Mesh);
    // Presentation only (§7): F7's clearance samples the terrain section, never this mesh.
    Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Actor->SetActorEnableCollision(false);
    return true;
}

FString SCPrepareTerrain::WriterProblem(const FUCPrepared& Record, const FString& Writer)
{
    if (!Record.TerrainLevel) return FString();
    const FString Fix = TEXT(": run ") + FUCPrepared::PrepareCommand(Record.Scenario);
    // A rebuilt writer is another identity whatever its output would be: refused before anything runs it.
    FString WriterDigest, Error;
    if (!SCPrepareDeep::FileDigest(Writer, WriterDigest, Error)) return FString::Printf(TEXT("scenario %s: %s%s"), *Record.Scenario, *Error, *Fix);
    if (WriterDigest != Record.ProvenanceWriter)
        return FString::Printf(TEXT("scenario %s: the writer changed (%s is %s, the record's provenance.writer %s): prepare again%s"), *Record.Scenario, *Writer,
                               *WriterDigest, *Record.ProvenanceWriter, *Fix);
    return FString();
}

FString SCPrepareTerrain::StampProblem(const FUCPrepared& Record, const FUCScenario& Source)
{
    if (!Record.TerrainLevel) return FString();
    const FString Fix = TEXT(": run ") + FUCPrepared::PrepareCommand(Record.Scenario);
    FStamp Stamp;
    if (!ReadStamp(Record.TerrainLevel->Level, Stamp))
        return FString::Printf(TEXT("scenario %s: the terrain level %s has no terrain stamp%s"), *Record.Scenario, *Record.TerrainLevel->Level, *Fix);
    const FStamp Want{Record.TerrainLevel->MeshDigest, Record.Bundle ? Record.Bundle->Digest : FString(), FUCScenario::FrameJson(Record.TerrainLevel->Frame),
                      Record.ProvenanceWriter, Source.TerrainMesh ? Source.TerrainMesh->Texels : 0};
    auto Stale = [&](const TCHAR* What, const FString& Has, const FString& Wanted) {
        return FString::Printf(TEXT("scenario %s: the terrain level %s was made from %s %s, the record's is %s%s"), *Record.Scenario, *Record.TerrainLevel->Level,
                               What, *Has, *Wanted, *Fix);
    };
    if (Stamp.Mesh != Want.Mesh) return Stale(TEXT("the glb"), Stamp.Mesh, Want.Mesh);
    if (Stamp.Bundle != Want.Bundle) return Stale(TEXT("the bundle"), Stamp.Bundle, Want.Bundle);
    if (!Stamp.Frame.Equals(Want.Frame, ESearchCase::CaseSensitive)) return Stale(TEXT("the frame"), Stamp.Frame, Want.Frame);
    if (Stamp.Texels != Want.Texels) return Stale(TEXT("texels"), FString::FromInt(Stamp.Texels), FString::FromInt(Want.Texels));
    if (Stamp.Writer != Want.Writer) return Stale(TEXT("the writer"), Stamp.Writer, Want.Writer);
    return FString();
}

FString SCPrepareTerrain::RegenerationProblem(const FUCPrepared& Record, const FUCScenario& Source, const FString& Writer)
{
    if (!Record.TerrainLevel || !Record.Bundle || !Source.TerrainMesh) return FString();
    const FString Fix = TEXT(": run ") + FUCPrepared::PrepareCommand(Record.Scenario);
    const FString Glb = FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("out/terrain-check"), Record.Scenario + TEXT(".glb"));
    const FString Bundle = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()), Record.Bundle->Pack);
    FString Digest, Read, Last, Error;
    const bool bWritten = WriteMesh(Writer, Bundle, Record.TerrainLevel->Frame, Source.TerrainMesh->Texels, Glb, Digest, Read, Last, Error);
    IFileManager::Get().Delete(*Glb, false, true, true);
    if (!bWritten) return FString::Printf(TEXT("scenario %s: the terrain mesh does not regenerate: %s%s"), *Record.Scenario, *Error, *Fix);
    if (Read != Record.Bundle->Digest)
        return FString::Printf(TEXT("scenario %s: terrain-mesh read the bundle %s, the record's is %s%s"), *Record.Scenario, *Read, *Record.Bundle->Digest, *Fix);
    if (Digest != Record.TerrainLevel->MeshDigest)
        return FString::Printf(TEXT("scenario %s: the terrain mesh regenerates to %s, the record's mesh_digest is %s%s"), *Record.Scenario, *Digest,
                               *Record.TerrainLevel->MeshDigest, *Fix);
    UE_LOG(LogSCPrepareTerrain, Display, TEXT("SC_PREPARE terrain regenerated %s = mesh_digest"), *Digest);
    return FString();
}
