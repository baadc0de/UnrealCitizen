#include "SCLeafWindStrain.h"

#include "SCImportMaterials.h"
#include "SCMeshImporter.h"
#include "SCPackageReader.h"
#include "SCTreeSkeleton.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"

namespace SCLeafWind
{
namespace
{
struct FNoise
{
    double Frequency = 1.;
    double Intensity = 1.;
};

FNoise ReadNoise(const FSCMaterialSet* Materials, const TArray<FString>& Names, int32 Slot)
{
    FNoise Result;
    if (const auto* Sub = FSCImportMaterials::Resolve(Materials, Names, Slot))
    {
        TSharedPtr<FJsonObject> Json;
        const TSharedPtr<FJsonObject>* Params = nullptr;
        if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Sub->Json), Json)
            && Json && Json->TryGetObjectField(TEXT("public_params"), Params))
        {
            (*Params)->TryGetNumberField(TEXT("Wind_AssetNoiseFreq"), Result.Frequency);
            (*Params)->TryGetNumberField(TEXT("Wind_AssetNoiseIntensity"), Result.Intensity);
        }
    }
    return Result;
}

// CPU witness for LEAF_TURN in create_materials.py at 10 m/s.
FVector Turn(FVector Arm, float Encoded, FVector Air, double Time, FNoise Noise, double LookGain)
{
    const int32 Id = FMath::RoundToInt(Encoded) - 1;
    const int32 Blade = Id % 32, Place = (Id / 32) % 8;
    const double Phase = FMath::Frac(Blade * .61803399);
    const double Size = double(Id / 256) / 7.;
    const double Rate = FMath::RoundHalfToEven(8. * FMath::Clamp(
        FMath::Lerp(2., 5., Size) * FMath::Lerp(.7, 1.3, FMath::Frac(Blade * .414214)) * Noise.Frequency, 2., 5.)) / 8.;
    const double Tau = 2. * UE_DOUBLE_PI;
    const double Gust = .68 + .32 * FMath::Sin(Tau * (Time * .5 + Place / 8.));
    const double Gain = Gust * FMath::Lerp(1., .8, Size) * FMath::Clamp(Noise.Intensity, 0., 1.35);
    const FVector Wave = Time * FVector(Rate, FMath::RoundHalfToEven(Rate * 6.) / 8., FMath::RoundHalfToEven(Rate * 5.) / 8.)
        + Phase * FVector(1., 1.73, 2.19);
    const FVector Degrees = Gain * FVector(45. * LookGain * FMath::Sin(Tau * Wave.X),
        20. * LookGain * FMath::Sin(Tau * Wave.Y) - 6. * Air.X, 10. * LookGain * FMath::Sin(Tau * Wave.Z) + 2. * Air.Y);
    return (FQuat(FVector::UpVector, FMath::DegreesToRadians(Degrees.Z))
        * FQuat(FVector::RightVector, FMath::DegreesToRadians(Degrees.Y))
        * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(Degrees.X))).RotateVector(Arm);
}
}

FStrain MeasureStrain(const FSCDerivedMesh& Mesh, const FSCMaterialSet* Materials, FVector Wind, double LookGain)
{
    const FMeshDescription& D = Mesh.Description;
    const FStaticMeshConstAttributes Attr(D);
    const auto UVs = Attr.GetVertexInstanceUVs();
    const auto Positions = Attr.GetVertexPositions();
    const auto Normals = Attr.GetVertexInstanceNormals();
    const auto Tangents = Attr.GetVertexInstanceTangents();
    const auto Signs = Attr.GetVertexInstanceBinormalSigns();
    FStrain Result;
    for (const FPolygonGroupID Group : D.PolygonGroups().GetElementIDs())
    {
        const auto Triangles = D.GetPolygonGroupTriangles(Group);
        Result.Triangles += Triangles.Num();
        if (!Mesh.RigidLeafSlots.Contains(Group.GetValue())) continue;
        const FNoise Noise = ReadNoise(Materials, Mesh.MaterialSourceNames, Group.GetValue());
        for (const FTriangleID Triangle : Triangles)
        {
            const auto Corners = D.GetTriangleVertexInstances(Triangle);
            const float Codes[] = {UVs.Get(Corners[0], 3).X, UVs.Get(Corners[1], 3).X, UVs.Get(Corners[2], 3).X};
            if (Codes[0] < .5f && Codes[1] < .5f && Codes[2] < .5f) continue;
            if (!Mesh.SkinWeights.IsEmpty())
            {
                const auto* Skin = Mesh.SkinWeights.Find(D.GetVertexInstanceVertex(Corners[0]));
                auto SameSkin = [&](FVertexInstanceID Corner) {
                    const auto* Other = Mesh.SkinWeights.Find(D.GetVertexInstanceVertex(Corner));
                    if (!Skin || !Other) return false;
                    for (int32 I = 0; I < 4; ++I)
                        if (!FMath::IsNearlyEqual(Skin->Weights[I], Other->Weights[I]) ||
                            (Skin->Weights[I] > 0.f && Skin->Joints[I] != Other->Joints[I])) return false;
                    return true;
                };
                if (!SameSkin(Corners[1]) || !SameSkin(Corners[2])) ++Result.MixedSkin;
            }
            FVector P[3], X[3], Y[3], Z[3], Air[3], Arm[3];
            double Length[3];
            for (int32 I = 0; I < 3; ++I)
            {
                const auto V = Corners[I];
                P[I] = FVector(Positions[D.GetVertexInstanceVertex(V)]);
                Z[I] = FVector(Normals[V]).GetSafeNormal();
                const FVector T = FVector(Tangents[V]);
                X[I] = (T - Z[I] * FVector::DotProduct(T, Z[I])).GetSafeNormal();
                Y[I] = FVector::CrossProduct(Z[I], X[I]) * Signs[V];
                Air[I] = FVector(FVector::DotProduct(Wind, X[I]), FVector::DotProduct(Wind, Y[I]), FVector::DotProduct(Wind, Z[I]));
                const FVector2f Offset = UVs.Get(V, 2);
                Arm[I] = FVector(Offset.X, Offset.Y, UVs.Get(V, 3).Y);
            }
            for (int32 I = 0; I < 3; ++I) Length[I] = FVector::Distance(P[I], P[(I + 1) % 3]);
            double Worst = 0.;
            for (int32 Sample = 0; Sample < 10; ++Sample)
            {
                FVector Offset[3];
                const double Time = Sample * (8. / 10.);
                for (int32 I = 0; I < 3; ++I)
                {
                    if (Codes[I] < .5f) { Offset[I] = FVector::ZeroVector; continue; }
                    const FVector Delta = Turn(Arm[I], Codes[I], Air[I], Time, Noise, LookGain) - Arm[I];
                    Offset[I] = Delta.X * X[I] + Delta.Y * Y[I] + Delta.Z * Z[I];
                }
                for (int32 I = 0; I < 3; ++I)
                {
                    if (Length[I] <= UE_DOUBLE_SMALL_NUMBER) continue;
                    const int32 J = (I + 1) % 3;
                    const double Moved = ((P[I] - P[J]) + (Offset[I] - Offset[J])).Length();
                    const double Change = FMath::Abs(Moved / Length[I] - 1.);
                    Worst = FMath::Max(Worst, Change);
                }
            }
            Result.MaxRelativeChange = FMath::Max(Result.MaxRelativeChange, Worst);
            if (Worst > .02) ++Result.Torn;
        }
    }
    return Result;
}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLeafWindStrainTest, "SCBridge.Viewer.LeafWindStrain",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCLeafWindStrainTest::RunTest(const FString&)
{
    FString Path, Error;
    if (!FParse::Value(FCommandLine::Get(), TEXT("-SCLeafWindKit="), Path))
    {
        FSCDerivedMesh Sample;
        FStaticMeshAttributes Attr(Sample.Description);
        Attr.Register();
        auto UVs = Attr.GetVertexInstanceUVs();
        UVs.SetNumChannels(4);
        const FPolygonGroupID Group = Sample.Description.CreatePolygonGroup();
        Sample.RigidLeafSlots.Add(Group.GetValue());
        const FVector3f P[] = {FVector3f(0, 0, 0), FVector3f(12, 0, 0), FVector3f(12, 6, 0)};
        TArray<FVertexInstanceID> Corners;
        for (const auto& Point : P)
        {
            const FVertexID Vertex = Sample.Description.CreateVertex();
            Attr.GetVertexPositions()[Vertex] = Point;
            const auto Corner = Corners.Add_GetRef(Sample.Description.CreateVertexInstance(Vertex));
            UVs.Set(Corner, 2, FVector2f(Point.X, Point.Y));
            UVs.Set(Corner, 3, FVector2f(67, 0));
            Attr.GetVertexInstanceNormals()[Corner] = FVector3f(0, 0, 1);
            Attr.GetVertexInstanceTangents()[Corner] = FVector3f(1, 0, 0);
            Attr.GetVertexInstanceBinormalSigns()[Corner] = 1;
        }
        Sample.Description.CreateTriangle(Group, Corners);
        TestEqual(TEXT("a single blade keeps all edge lengths"), SCLeafWind::MeasureStrain(Sample, nullptr, FVector::ForwardVector, 1.).Torn, 0);
        UVs.Set(Corners[1], 3, FVector2f(0, 1));
        TestEqual(TEXT("a corner on the twig tears the triangle"), SCLeafWind::MeasureStrain(Sample, nullptr, FVector::ForwardVector, 1.).Torn, 1);
        return true;
    }

    FSCFolderPackageSource Source(Path);
    FSCSceneManifest Manifest;
    if (!TestTrue(Error, FSCPackageReader::Read(Source, Manifest, Error))) return false;
    const auto* MPC = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/SCBridge/Materials/MPC_SCWind.MPC_SCWind"));
    if (!TestNotNull(TEXT("wind collection"), MPC)) return false;
    bool bFound = false;
    const FLinearColor Value = MPC->GetVectorParameterDefaultValue(TEXT("Wind"), bFound);
    if (!TestTrue(TEXT("wind direction"), bFound)) return false;
    const FVector Wind = FVector(Value.R, Value.G, Value.B).GetSafeNormal();
    const auto* Master = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_Vegetation_LeafTurn.M_SC_Vegetation_LeafTurn"));
    float LookGain = 0.f;
    if (!TestTrue(TEXT("leaf material supplies its flutter gain"), Master &&
            Master->GetScalarParameterValue(FName(TEXT("LeafFlutterLookGain")), LookGain))) return false;
    int32 Checked = 0;
    const bool bAudit = FParse::Param(FCommandLine::Get(), TEXT("SCLeafWindAudit"));
    const bool bGround = FParse::Param(FCommandLine::Get(), TEXT("SCLeafWindGround"));
    for (const auto& Interior : Manifest.Interiors)
        for (const auto& Placement : Interior.Placements)
        {
            const auto* Materials = Manifest.Materials.FindByPredicate([&](const auto& Set) { return Set.Path == Placement.MaterialSidecar; });
            FSCDerivedMesh Derived;
            SCTreeSkeleton::FTree Tree;
            if (!TestTrue(Error, FSCMeshImporter::Derive(Source, Placement.MeshAsset, Derived, Error,
                    MakeArrayView(&Materials, 1), nullptr, nullptr, &Tree, bGround ? 3 : 64, bGround ? 0 : 160,
                    bGround ? FSCMeshImporter::ELeafTurn::Stalk : FSCMeshImporter::ELeafTurn::Crown))) return false;
            const auto Result = SCLeafWind::MeasureStrain(Derived, Materials, Wind, LookGain);
            UE_LOGF(LogTemp, Display, "LEAF_STRAIN triangles=%d torn=%d max_percent=%.5f",
                Result.Triangles, Result.Torn, Result.MaxRelativeChange * 100.);
            if (bAudit)
            {
                int32 Before = 0;
                if (Derived.RigidLeafCount)
                {
                    FSCDerivedMesh Old;
                    SCTreeSkeleton::FTree OldTree;
                    if (!TestTrue(Error, FSCMeshImporter::Derive(Source, Placement.MeshAsset, Old, Error, MakeArrayView(&Materials, 1),
                        nullptr, nullptr, &OldTree, bGround ? 3 : 64, bGround ? 0 : 160,
                        bGround ? FSCMeshImporter::ELeafTurn::LegacyStalk : FSCMeshImporter::ELeafTurn::Legacy))) return false;
                    Before = SCLeafWind::MeasureStrain(Old, Materials, Wind, LookGain).Torn;
                }
                UE_LOGF(LogTemp, Display, "LEAF_AUDIT mesh=%ls blades=%d before=%d after=%d worst_percent=%.5f unsafe=%d mixed_skin=%d",
                    *Placement.MeshAsset, Derived.RigidLeafCount, Before, Result.Torn, Result.MaxRelativeChange * 100., Derived.bUnsafeLeafTurn,
                    Result.MixedSkin);
            }
            else
            {
                TestEqual(TEXT("no triangle changes edge length by more than 2 percent"), Result.Torn, 0);
                TestEqual(TEXT("each turning triangle uses a single skin transform"), Result.MixedSkin, 0);
            }
            ++Checked;
        }
    return TestTrue(TEXT("kit contained a plant to check"), Checked > 0);
}
#endif
