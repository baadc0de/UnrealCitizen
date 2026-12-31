#include "SCFogVolumeImporter.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SCLightJson.h"
#include "SCLights.h"
#include "SCVehicle.h"
#include "SCVolumetricFog.h"
#include "Serialization/JsonSerializer.h"

namespace
{
// The volume material takes extinction per metre. Voxelization converts it to centimetres.
constexpr float FogExtinctionScale = 0.25f;
}

void SCFogVolumeImporter::Build(const TArray<FString>& Records, ASCVehicle& Vehicle, USceneComponent& Parent,
                                bool bHelperFrame, TArray<FString>& Warnings)
{
    using namespace SCLightJson;
    if (Records.IsEmpty()) return;
    auto* Master = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_FogVolume.M_SC_FogVolume"));
    if (!Master)
    {
        Warnings.AddUnique(TEXT("Fog volumes require M_SC_FogVolume"));
        return;
    }
    auto Basis = [bHelperFrame](FVector Value) { return FSCLights::ContainerBasis(Value, bHelperFrame); };
    for (const FString& Text : Records)
    {
        FLightJson Record;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Record) || !Record) continue;
        const FLightJson* Params = nullptr;
        if (!Record->TryGetObjectField(TEXT("params"), Params)) continue;
        bool bActive = true;
        if ((*Params)->TryGetBoolField(TEXT("active"), bActive) && !bActive) continue;
        const float Density = LightNumber(*Params, TEXT("globalDensity"));
        if (Density <= 0.f) continue;
        const FString Name = LightString(Record, TEXT("name"));
        const double Shape = LightNumber(*Params, TEXT("volumeType"), -1);
        const FLightJson* Size = nullptr;
        if ((Shape != 0 && Shape != 1) || !(*Params)->TryGetObjectField(TEXT("size"), Size) ||
            LightString(Record, TEXT("transform_basis")) != TEXT("cryengine_z_up"))
        {
            Warnings.Add(Name + TEXT(": unsupported fog volume shape, size or basis"));
            continue;
        }
        const FVector Dimensions(LightNumber(*Size, TEXT("x")), LightNumber(*Size, TEXT("y")), LightNumber(*Size, TEXT("z")));
        const FVector DimensionsCm = 100. * Dimensions * LightVector(Record, TEXT("scale"), FVector::OneVector);
        if (Dimensions.GetMin() <= 0 || DimensionsCm.GetAbsMin() <= UE_SMALL_NUMBER) continue;

        const bool bEllipsoid = Shape == 0;
        auto* Mesh = LoadObject<UStaticMesh>(nullptr, bEllipsoid ? TEXT("/Engine/BasicShapes/Sphere.Sphere") : TEXT("/Engine/BasicShapes/Cube.Cube"));
        if (!Mesh) continue;
        const FVector HalfExtent = Mesh->GetBounds().BoxExtent;
        const FQuat Rotation = LightRotation(Record, TEXT("rotation"));
        const FQuat Orientation = FRotationMatrix::MakeFromXZ(Basis(Rotation.GetForwardVector()), Basis(Rotation.GetUpVector())).ToQuat();
        const FVector PositionCm = 100. * Basis(LightVector(Record, TEXT("position"), FVector::ZeroVector));
        const double Lng = FMath::DegreesToRadians(LightNumber(*Params, TEXT("fallOffDirLong")));
        const double Lat = FMath::DegreesToRadians(LightNumber(*Params, TEXT("fallOffDirLati")));
        const FVector Falloff(FMath::Cos(Lat) * FMath::Cos(Lng), FMath::Cos(Lat) * FMath::Sin(Lng), FMath::Sin(Lat));
        const FVector LocalFalloff = Orientation.UnrotateVector(Basis(Rotation.RotateVector(Falloff)));

        auto* Volume = NewObject<USCFogVolumeComponent>(&Vehicle);
        Vehicle.AddInstanceComponent(Volume);
        Volume->SetupAttachment(&Parent);
        Volume->SetMobility(EComponentMobility::Movable);
        Volume->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Volume->SetGenerateOverlapEvents(false);
        Volume->SetCastShadow(false);
        Volume->bVisibleInRayTracing = false;
        // The engine's basic shapes have Nanite data, but volume materials use the mesh voxelization path.
        Volume->bDisallowNanite = true;
        Volume->bAffectDistanceFieldLighting = false;
        Volume->bAffectDynamicIndirectLighting = false;
        Volume->SetStaticMesh(Mesh);
        Volume->SetRelativeTransform(FTransform(Orientation, PositionCm, DimensionsCm / (2. * HalfExtent)));

        auto* Material = UMaterialInstanceDynamic::Create(Master, Volume);
        Material->SetScalarParameterValue(TEXT("Extinction"), FogExtinctionScale * Density);
        Material->SetScalarParameterValue(TEXT("Ellipsoid"), bEllipsoid ? 1.f : 0.f);
        Material->SetScalarParameterValue(TEXT("SoftEdges"), LightNumber(*Params, TEXT("softEdges")));
        Material->SetScalarParameterValue(TEXT("FalloffScale"), LightNumber(*Params, TEXT("fallOffScale")));
        Material->SetScalarParameterValue(TEXT("FalloffShift"), LightNumber(*Params, TEXT("fallOffShift")));
        Material->SetVectorParameterValue(TEXT("HalfExtent"), FLinearColor(HalfExtent.X, HalfExtent.Y, HalfExtent.Z));
        Material->SetVectorParameterValue(TEXT("FalloffDirection"), FLinearColor(LocalFalloff.X, LocalFalloff.Y, LocalFalloff.Z));
        if (const FLightJson* Color; (*Params)->TryGetObjectField(TEXT("color"), Color))
            Material->SetVectorParameterValue(TEXT("FogColor"), FLinearColor(
                LightNumber(*Color, TEXT("r"), 1), LightNumber(*Color, TEXT("g"), 1), LightNumber(*Color, TEXT("b"), 1)));
        Volume->SetMaterial(0, Material);
        Volume->RegisterComponent();
    }
}
