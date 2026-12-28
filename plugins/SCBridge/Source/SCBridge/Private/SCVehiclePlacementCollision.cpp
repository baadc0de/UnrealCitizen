#include "SCVehiclePlacementCollision.h"

#include "Chaos/GeometryQueries.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Intersection/IntrTriangle3Triangle3.h"
#include "Physics/PhysicsInterfaceCore.h"
#include "PhysicsEngine/BodyInstance.h"
#include "SCPlacement.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"

namespace
{
// Numerical contact tolerance, in cm. The floor datum is below the Viewer map's pad and its markings.
constexpr double ContactEpsilon = 0.01;
constexpr double SupportContact = 3.0 + ContactEpsilon;

using FTriangle = UE::Geometry::FTriangle3d;
using FTransformedShape = Chaos::TImplicitObjectTransformed<Chaos::FReal, 3>;

struct FPlacementShape
{
    Chaos::FConstImplicitObjectPtr Geometry;
    Chaos::FRigidTransform3 World;
    FBox Bounds;
};

struct FPlacementMesh
{
    const Chaos::FTriangleMeshImplicitObject* Mesh = nullptr;
    FTransform World;
};

FPlacementMesh AsMesh(const FPlacementShape& Shape)
{
    using FMesh = Chaos::FTriangleMeshImplicitObject;
    if (const auto* Scaled = Shape.Geometry->GetObject<Chaos::TImplicitObjectScaled<FMesh>>())
    {
        FTransform Transform = Shape.World;
        Transform.SetScale3D(Scaled->GetScale());
        return {Scaled->GetUnscaledObject(), Transform};
    }
    if (const auto* Instanced = Shape.Geometry->GetObject<Chaos::TImplicitObjectInstanced<FMesh>>())
        return {Instanced->GetInstancedObject(), Shape.World};
    return {Shape.Geometry->GetObject<FMesh>(), Shape.World};
}

void AddShapes(const UPrimitiveComponent& Part, const FVector& Offset, TArray<FPlacementShape>& Out)
{
    if (!Part.IsRegistered() || !Part.IsQueryCollisionEnabled() || Part.GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block)
        return;
    const auto* Instances = Cast<UInstancedStaticMeshComponent>(&Part);
    const int32 Count = Instances ? Instances->GetInstanceCount() : 1;
    for (int32 Index = 0; Index < Count; ++Index)
    {
        const FBodyInstance* Body = Part.GetBodyInstance(NAME_None, false, Instances ? Index : INDEX_NONE);
        if (!Body || !Body->IsValidBodyInstance()) continue;
        FPhysicsCommand::ExecuteRead(Body->GetPhysicsActor(), [&](const FPhysicsActorHandle&) {
            TArray<FPhysicsShapeHandle> Shapes;
            Body->GetAllShapes_AssumesLocked(Shapes);
            const auto IsMesh = [](const Chaos::FImplicitObject* Geometry) {
                return Geometry && Chaos::GetInnerType(Geometry->GetNestedType()) == Chaos::ImplicitObjectType::TriangleMesh;
            };
            const bool bHasMesh = Shapes.ContainsByPredicate([&](const FPhysicsShapeHandle& Shape) {
                return Shape.Shape->GetQueryEnabled() && IsMesh(Shape.Shape->GetGeometry());
            });
            FTransform BodyWorld = Body->GetUnrealWorldTransform_AssumesLocked(false);
            BodyWorld.AddToTranslation(Offset);
            for (const FPhysicsShapeHandle& Shape : Shapes)
            {
                if (!Shape.Shape->GetQueryEnabled()) continue;
                const Chaos::FImplicitObject* Geometry = Shape.Shape->GetGeometry();
                if (!Geometry || !Geometry->HasBoundingBox() || (bHasMesh && !IsMesh(Geometry))) continue;
                FTransform World = BodyWorld;
                while (const FTransformedShape* Transformed = Geometry->GetObject<FTransformedShape>())
                {
                    World = Transformed->GetTransform() * World;
                    Geometry = Transformed->GetTransformedObject();
                }
                const Chaos::FAABB3 Bounds = Geometry->CalculateTransformedBounds(World);
                Out.Add({Chaos::FConstImplicitObjectPtr(Geometry), World, FBox(Bounds.Min(), Bounds.Max())});
            }
        });
    }
}

FBox TriangleBounds(const FTriangle& Tri)
{
    return FBox(Tri.V, 3);
}

FTriangle ReadTriangle(const FPlacementMesh& Mesh, int32 Face)
{
    Chaos::FTriangle Tri;
    int32 A, B, C;
    Mesh.Mesh->GetTransformedTriangle(Face, Mesh.World, Tri, A, B, C);
    return Mesh.World.GetDeterminant() >= 0 ? FTriangle(Tri[0], Tri[1], Tri[2]) : FTriangle(Tri[0], Tri[2], Tri[1]);
}

void FindFaces(const FPlacementMesh& Mesh, const FBox& Bounds, TArray<int32>& Out)
{
    const FBox Local = Bounds.InverseTransformBy(Mesh.World);
    Mesh.Mesh->FindOverlappingTriangles(Chaos::FAABB3(Local.Min, Local.Max), Out);
}

bool Straddles(const FTriangle& Tri, const FVector& OnPlane, const FVector& Normal)
{
    const double A = FVector::DotProduct(Tri.V[0] - OnPlane, Normal);
    const double B = FVector::DotProduct(Tri.V[1] - OnPlane, Normal);
    const double C = FVector::DotProduct(Tri.V[2] - OnPlane, Normal);
    return FMath::Min3(A, B, C) < -ContactEpsilon && FMath::Max3(A, B, C) > ContactEpsilon;
}

// Two closed surfaces can overlap without their faces crossing, for example a ship fully inside a rock.
bool InsideMesh(const FPlacementMesh& Mesh, const FVector& Point)
{
    const FVector Local = Mesh.World.InverseTransformPosition(Point);
    const Chaos::FAABB3 Bounds = Mesh.Mesh->BoundingBox();
    if (!Bounds.Contains(Local)) return false;
    const double Reach = Bounds.Extents().Size();
    // Rays in both directions along each axis must leave solid material. A single open panel cannot enclose the point.
    for (const FVector& Direction : {FVector::ForwardVector, -FVector::ForwardVector,
                                     FVector::RightVector, -FVector::RightVector, FVector::UpVector, -FVector::UpVector})
    {
        Chaos::FReal Distance;
        Chaos::FVec3 Position, Normal;
        int32 Face = INDEX_NONE;
        if (!Mesh.Mesh->Raycast(Local, Direction, Reach, 0, Distance, Position, Normal, Face) ||
            Distance <= ContactEpsilon || Face == INDEX_NONE ||
            FVector::DotProduct(Mesh.Mesh->GetFaceNormal(Face), Direction) <= 0)
            return false;
    }
    return true;
}

bool MeshesOverlap(const FPlacementShape& A, const FPlacementMesh& AMesh, const FPlacementShape& B, const FPlacementMesh& BMesh,
                   TOptional<double> Floor)
{
    TArray<int32> AFaces, BFaces;
    FindFaces(AMesh, B.Bounds, AFaces);
    for (int32 AI : AFaces)
    {
        const FTriangle ATri = ReadTriangle(AMesh, AI);
        const FVector ANormal = ATri.Normal();
        const FBox ABox = TriangleBounds(ATri);
        FindFaces(BMesh, ABox, BFaces);
        for (int32 BI : BFaces)
        {
            const FTriangle BTri = ReadTriangle(BMesh, BI);
            const FVector BNormal = BTri.Normal();
            const double BTop = FMath::Max3(BTri.V[0].Z, BTri.V[1].Z, BTri.V[2].Z);
            if (Floor && A.Bounds.Min.Z >= *Floor - SupportContact && BTop <= *Floor + SupportContact &&
                FMath::Abs(BNormal.Z) > 0.9 && ABox.Min.Z >= BTop - SupportContact)
                continue;

            UE::Geometry::FIntrTriangle3Triangle3d Intersection(ATri, BTri);
            if (Straddles(ATri, BTri.V[0], BNormal) && Straddles(BTri, ATri.V[0], ANormal))
            {
                if (Intersection.Test()) return true;
            }
            else if (FVector::DotProduct(ANormal, BNormal) > 1.0 - UE_DOUBLE_SMALL_NUMBER &&
                     FMath::Abs(FVector::DotProduct(ATri.V[0] - BTri.V[0], BNormal)) < ContactEpsilon)
            {
                // Same-side coplanar faces overlap. Opposing faces can touch at the boundary of both solids.
                Intersection.SetReportCoplanarIntersection(true);
                if (Intersection.Find() && Intersection.Quantity >= 3) return true;
            }
        }
    }
    return (B.Bounds.IsInsideOrOn(A.Bounds) && InsideMesh(BMesh, ReadTriangle(AMesh, 0).V[0])) ||
           (A.Bounds.IsInsideOrOn(B.Bounds) && InsideMesh(AMesh, ReadTriangle(BMesh, 0).V[0]));
}

bool ShapesOverlap(const FPlacementShape& Ship, const FPlacementShape& Obstacle, TOptional<double> Floor)
{
    const FPlacementMesh A = AsMesh(Ship);
    const FPlacementMesh B = AsMesh(Obstacle);
    if (A.Mesh && B.Mesh) return MeshesOverlap(Ship, A, Obstacle, B, Floor);
    const FPlacementShape& Convex = A.Mesh ? Obstacle : Ship;
    const FPlacementShape& Target = A.Mesh ? Ship : Obstacle;
    if (!Convex.Geometry->IsConvex()) return false;
    const bool bSupportedTarget = Target.Geometry->IsConvex() || AsMesh(Target).Mesh ||
                                  Target.Geometry->GetType() == Chaos::ImplicitObjectType::HeightField;
    if (!bSupportedTarget) return false;

    Chaos::FMTDInfo MTD{};
    const bool bHit = Chaos::Utilities::CastHelper(*Convex.Geometry, Convex.World,
        [&](const auto& Shape, const auto& Transform) {
            return Chaos::OverlapQuery(*Target.Geometry, Target.World, Shape, Transform, 0, &MTD);
        });
    if (bHit && MTD.Penetration > ContactEpsilon)
    {
        const double Up = A.Mesh ? -MTD.Normal.Z : MTD.Normal.Z;
        return !Floor || Up <= 0.9 || MTD.Penetration > SupportContact || Ship.Bounds.Min.Z < *Floor - SupportContact;
    }
    const FPlacementMesh& Mesh = A.Mesh ? A : B;
    return Mesh.Mesh && Target.Bounds.IsInsideOrOn(Convex.Bounds) && InsideMesh(Mesh, Convex.Bounds.GetCenter());
}

FString Refusal(const ASCVehicle& Vehicle, const USCViewerSubsystem& Viewer, const FVector& Offset, TOptional<double> Floor)
{
    TArray<FPlacementShape> ShipShapes;
    Vehicle.ForEachComponent<UPrimitiveComponent>(false, [&](const UPrimitiveComponent* Part) { AddShapes(*Part, Offset, ShipShapes); });
    FBox ShipBounds(ForceInit);
    for (const FPlacementShape& Shape : ShipShapes) ShipBounds += Shape.Bounds;
    if (!ShipBounds.IsValid) return TEXT("The vehicle has no placement collision geometry");

    for (TActorIterator<AActor> It(Vehicle.GetWorld()); It; ++It)
    {
        const AActor* Other = *It;
        if (Other == &Vehicle || !Other->GetActorEnableCollision()) continue;
        const auto* OtherVehicle = Cast<ASCVehicle>(Other);
        const int32 Id = Viewer.GetVehicleInstanceId(OtherVehicle);
        FString Error;
        Other->ForEachComponent<UPrimitiveComponent>(false, [&](const UPrimitiveComponent* Part) {
            if (!Error.IsEmpty() || (!OtherVehicle && Part->GetCollisionObjectType() != ECC_WorldStatic) ||
                !ShipBounds.Intersect(Part->Bounds.GetBox()))
                return;
            TArray<FPlacementShape> Shapes;
            AddShapes(*Part, FVector::ZeroVector, Shapes);
            for (const FPlacementShape& Shape : Shapes)
                for (const FPlacementShape& Ship : ShipShapes)
                    if (Ship.Bounds.Intersect(Shape.Bounds) && ShapesOverlap(Ship, Shape, Id == INDEX_NONE ? Floor : TOptional<double>()))
                    {
                        Error = Id == INDEX_NONE
                            ? FString::Printf(TEXT("Placement overlaps solid geometry (%s)"), *Part->GetName())
                            : FString::Printf(TEXT("Placement overlaps vehicle %d (%s)"), Id, *OtherVehicle->Manifest.Root.EntityName);
                        return;
                    }
        });
        if (!Error.IsEmpty()) return Error;
    }
    return {};
}
}

FTransform SCVehiclePlacementCollision::Stage(const FTransform& Requested)
{
    FTransform Staged = Requested;
    Staged.SetLocation(FVector(2e6, 0, 0));
    return Staged;
}

FString SCVehiclePlacementCollision::PlaceAt(ASCVehicle& Vehicle, const USCViewerSubsystem& Viewer, const FTransform& Requested, bool bRest)
{
    if (!Requested.IsValid()) return TEXT("Invalid vehicle placement transform");
    const FTransform Staged = Stage(Requested);
    Vehicle.SetActorTransform(Staged, false, nullptr, ETeleportType::TeleportPhysics);
    if (bRest) USCPlacementLibrary::RestOnFloor(&Vehicle, Staged.GetLocation().Z);
    const FVector Offset = Requested.GetLocation() - Staged.GetLocation();
    FString Error = Refusal(Vehicle, Viewer, Offset, bRest ? TOptional<double>(Requested.GetLocation().Z) : TOptional<double>());
    if (Error.IsEmpty()) Vehicle.AddActorWorldOffset(Offset, false, nullptr, ETeleportType::TeleportPhysics);
    return Error;
}
