// GLB hierarchy, bind-pose validation, and CPU geometry derivation in the UE basis.
#include "SCMeshImporter.h"
#include "SCPackageReader.h"
#include "SCGlbReader.h"
#include "SCImportMaterials.h"
#include "SCLeafOutline.h"
#include "SCLeafWind.h"
#include "SCTreeBoneGeometry.h"
#include "SCTreeSkeleton.h"
#include "HAL/IConsoleManager.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "Util/ColorConstants.h"

namespace
{
TAutoConsoleVariable<int32> CVarCutLeaves(
    TEXT("sc.Import.CutLeaves"), 1, TEXT("Cut leaf cards to their alpha-tested silhouette when importing plants."));
TAutoConsoleVariable<float> CVarLeafError(
    TEXT("sc.Import.LeafErrorTexels"), SCLeafOutline::ErrorTexels, TEXT("Leaf outline simplification error in texels of the reference mip."));

struct FPlantLayout
{
    bool bPlant = false;
    bool bPacked = false;
};

FPlantLayout PlantLayout(const FObject& Extras, FString Family)
{
    bool bOrganicWind = false, bWind = false;
    double PackedVertexData = 0;
    const FObject* Semantic;
    if (Extras->TryGetObjectField(TEXT("semantic"), Semantic))
    {
        FString SemanticFamily;
        if ((*Semantic)->TryGetStringField(TEXT("shader_family"), SemanticFamily) && !SemanticFamily.IsEmpty())
            Family = MoveTemp(SemanticFamily);
        const FObject* GenMask;
        if ((*Semantic)->TryGetObjectField(TEXT("decoded_string_gen_mask"), GenMask))
        {
            for (const auto& Token : Array(*GenMask, TEXT("tokens")))
            {
                const FString Name = Token->AsString();
                bOrganicWind |= Name.Equals(TEXT("ORGANIC_WIND_BENDING"), ESearchCase::IgnoreCase);
                bWind |= Name.Equals(TEXT("WIND_BENDING_VEGETATION"), ESearchCase::IgnoreCase) ||
                         Name.Equals(TEXT("WIND_BENDING_MAIN"), ESearchCase::IgnoreCase);
            }
        }
        const FObject* Params;
        if ((*Semantic)->TryGetObjectField(TEXT("public_params"), Params))
            (*Params)->TryGetNumberField(TEXT("PackedVertexData"), PackedVertexData);
    }
    const bool bVegetation = Family.Equals(TEXT("Vegetation"), ESearchCase::IgnoreCase);
    const bool bOrganic = Family.Equals(TEXT("Organic"), ESearchCase::IgnoreCase);
    return {bVegetation || bOrganicWind || bWind, (bOrganic && bOrganicWind) || (bVegetation && PackedVertexData == 1)};
}

void UnpackPlantVertex(FVector4f& Color, FVector2f& Wind, FVector2f& FlutterAO, bool bPacked)
{
    if (bPacked)
    {
        const FColor Bytes = FLinearColor(Color.X, Color.Y, Color.Z, Color.W).QuantizeRound();
        Wind = FVector2f((Bytes.R >> 1) / 127.0f, ((Bytes.G & 0xE0) + (Bytes.A & 0x1F)) / 224.0f);
        FlutterAO = FVector2f((Bytes.B >> 6) / 3.0f, (Bytes.A >> 5) / 7.0f);
        Color = FVector4f(((Bytes.B >> 2) & 15) / 15.0f, ((Bytes.G >> 1) & 15) / 15.0f, (Bytes.B >> 1) & 1, 1);
    }
    else
    {
        Wind = FVector2f(Color.X, Color.Y);
        FlutterAO = FVector2f(Color.Z, Color.W);
        Color = FVector4f(1, 1, 1, 1);
    }
}

struct FLeafMask
{
    uint8 Limit = 0;
    FString Path;
    bool bVegetation = false;
    bool bRootBend = false;
    bool operator==(const FLeafMask& Other) const { return Limit == Other.Limit && Path == Other.Path; }
};

FLeafMask ReadLeafMask(const FSCSubmaterial& Material)
{
    FObject Json;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Material.Json), Json) || !Json) return {};
    double Limit = 0;
    const FObject* Alpha;
    if (Json->TryGetObjectField(TEXT("alpha_config"), Alpha))
        (*Alpha)->TryGetNumberField(TEXT("alpha_test"), Limit);
    else
        for (const auto& Value : Array(Json, TEXT("authored_attributes")))
        {
            const FObject Attribute = Value->AsObject();
            FString Name, Parameter;
            if (Attribute && Attribute->TryGetStringField(TEXT("name"), Name) && Name == TEXT("AlphaTest") &&
                Attribute->TryGetStringField(TEXT("value"), Parameter))
                Limit = FCString::Atod(*Parameter);
        }
    if (!FMath::IsFinite(Limit) || Limit <= 0.0) return {};
    FLeafMask Mask{uint8(FMath::Clamp(FMath::RoundToInt(FMath::Min(1.0, Limit) * 255), 1, 255)), FString()};
    Mask.bVegetation = Material.ShaderFamily.Equals(TEXT("Vegetation"), ESearchCase::IgnoreCase);
    const FObject* Params;
    double Pivot = 0.;
    Mask.bRootBend = Json->TryGetObjectField(TEXT("public_params"), Params)
        && (*Params)->TryGetNumberField(TEXT("Wind_PivotRotationInfluence"), Pivot) && Pivot >= 1.;
    const FString Slot = Mask.bVegetation ? TEXT("TexSlot3") : TEXT("TexSlot1");
    for (const auto& Value : Array(Json, TEXT("texture_slots")))
    {
        const FObject Texture = Value->AsObject();
        FString Name;
        if (Texture && Texture->TryGetStringField(TEXT("slot"), Name) && Name == Slot)
        {
            Texture->TryGetStringField(TEXT("export_path"), Mask.Path);
            break;
        }
    }
    return Mask;
}

void CutLeaves(const FSCPackageSource& Source, TConstArrayView<const FSCMaterialSet*> Sidecars,
    const TSet<int32>& MaskedSlots, FSCDerivedMesh& Out, SCLeafOutline::FCache* LeafCache,
    TConstArrayView<FIntPoint> LeafWindTags, const SCTreeSkeleton::FTree* Tree, FSCMeshImporter::ELeafTurn LeafTurn)
{
    struct FDecodedMask { FSCCoverage Fine, Coarse; FString Hash, Error; bool bReady = false; };
    TMap<FString, FDecodedMask> Decoded;
    const float Error = FMath::Clamp(CVarLeafError.GetValueOnAnyThread(), 0.0f, SCLeafOutline::MaxErrorTexels);
    FString Key;
    int32 Masked = 0;
    for (const FPolygonGroupID Group : Out.Description.PolygonGroups().GetElementIDs())
    {
        if (Out.Description.GetPolygonGroupTriangles(Group).IsEmpty()) continue;
        const int32 Slot = Group.GetValue();
        bool bMasked = MaskedSlots.Contains(Slot);
        bool bUnresolved = Sidecars.IsEmpty(), bConflict = false, bVegetation = true, bRootBend = false;
        TOptional<FLeafMask> Mask;
        for (const FSCMaterialSet* Set : Sidecars)
        {
            const FSCSubmaterial* Sub = FSCImportMaterials::Resolve(Set, Out.MaterialSourceNames, Slot);
            if (!Sub) { bUnresolved = true; continue; }
            FLeafMask Candidate = ReadLeafMask(*Sub);
            bVegetation &= Candidate.bVegetation;
            bRootBend |= Candidate.bRootBend;
            bMasked |= Candidate.Limit > 0;
            bConflict |= Mask.IsSet() && Mask.GetValue() != Candidate;
            Mask = MoveTemp(Candidate);
        }
        if (!bMasked) continue;
        ++Masked;
        FString Problem;
        if (bUnresolved || !Mask.IsSet() || Mask->Limit == 0 || Mask->Path.IsEmpty() || bConflict)
            Problem = bConflict ? TEXT("material variants disagree on coverage") : TEXT("missing exported coverage");
        else if (Out.bHasSkins)
            Problem = TEXT("skinned mesh");
        else
        {
            FDecodedMask* Image = Decoded.Find(Mask->Path);
            if (!Image)
            {
                Image = &Decoded.Add(Mask->Path);
                Image->bReady = SCLeafOutline::ReadCoverage(Source, Mask->Path, Image->Fine, Image->Coarse, Image->Hash, Image->Error);
            }
            Key += FString::Printf(TEXT("|slot=%d:%d:%s"), Slot, Mask->Limit, *Image->Hash);
            if (!Image->bReady) Problem = Image->Error;
            else
            {
                int32 Cut;
                const bool bStalkOnly = LeafTurn == FSCMeshImporter::ELeafTurn::Stalk || LeafTurn == FSCMeshImporter::ELeafTurn::LegacyStalk;
                const bool bPatch = LeafTurn == FSCMeshImporter::ELeafTurn::Patch;
                if ((!Tree && !bPatch) || LeafWindTags.IsEmpty() || !bVegetation || LeafTurn == FSCMeshImporter::ELeafTurn::None ||
                    ((bStalkOnly || bPatch) && bRootBend))
                    Cut = SCLeafOutline::Cut(Out.Description, Slot, Image->Fine, Mask->Limit, Error,
                        &Image->Coarse, Out.TriangleNodes, LeafCache, Image->Hash);
                else
                {
                    const SCLeafWind::FAtlas Atlas = SCLeafWind::Split(Image->Fine, Mask->Limit);
                    TMap<FTriangleID, int32> Owners;
                    const bool bLegacy = LeafTurn == FSCMeshImporter::ELeafTurn::Legacy || LeafTurn == FSCMeshImporter::ELeafTurn::LegacyStalk;
                    Cut = bLegacy ? SCLeafOutline::Cut(Out.Description, Slot, Atlas.Separated, Mask->Limit, .5f, nullptr,
                        Out.TriangleNodes, nullptr, {}) : SCLeafOutline::CutPartitioned(Out.Description, Slot, Atlas.Separated,
                        Mask->Limit, .5f, Atlas.Labels, Out.TriangleNodes, Owners);
                    if (Cut != INDEX_NONE)
                    {
                        const int32 Blades = SCLeafWind::Apply(Out.Description, Group, Atlas, Out.TriangleNodes, Owners, LeafWindTags,
                            Tree, bStalkOnly, bLegacy, Out.bUnsafeLeafTurn);
                        if (Blades)
                        {
                            Out.RigidLeafSlots.Add(Slot);
                            Out.RigidLeafCount += Blades;
                        }
                    }
                }
                if (Cut != INDEX_NONE)
                {
                    Out.CutLeafSlots.Add(Slot);
                    continue;
                }
                Problem = TEXT("could not trace and triangulate the UV domain");
            }
        }
        Out.Warnings.Add(FString::Printf(TEXT("Leaf slot %d keeps its alpha test (%s)"), Slot, *Problem));
        Key += FString::Printf(TEXT("|uncut=%d"), Slot);
    }
    Out.bVoxelizePlant = Masked > 0 && Out.CutLeafSlots.Num() == Masked;
    if (Masked > 0)
    {
        Key = Out.ContentHash + FString::Printf(TEXT("|leaf=%d:%.9g|voxel=%d"), SCLeafOutline::Version, Error, Out.bVoxelizePlant) + Key;
        FTCHARToUTF8 Utf8(*Key);
        TArray<uint8> HashBytes;
        HashBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
        Out.ContentHash = FSCPackageReader::Hash(HashBytes);
    }
}
}

int32 FSCMeshImporter::LeafOutlineVersion()
{
    return SCLeafOutline::Version;
}

bool FSCMeshImporter::Derive(const FSCPackageSource& Source, const FString& Path, FSCDerivedMesh& Out, FString& Error,
    TConstArrayView<const FSCMaterialSet*> Sidecars, SCLeafOutline::FCache* LeafCache, double* ReadSeconds,
    SCTreeSkeleton::FTree* Tree, int32 TreeBudget, int32 SprayBudget, ELeafTurn LeafTurn)
{
    Out = FSCDerivedMesh();
    TArray<uint8> Bytes;
    const double ReadStart = ReadSeconds ? FPlatformTime::Seconds() : 0.;
    const bool bRead = Source.ReadBytes(Path, Bytes, Error);
    if (ReadSeconds) *ReadSeconds = FPlatformTime::Seconds() - ReadStart;
    if (!bRead) return false;
    Out.ContentHash = FSCPackageReader::Hash(Bytes);
    FGlb G;
    if (!G.Parse(Bytes))
    {
        Error = Path + TEXT(": ") + G.Error;
        return false;
    }
    Out.bHasSkins = !Array(G.Json, TEXT("skins")).IsEmpty();
    TArray<FPlantLayout> PlantLayouts;
    TSet<int32> MaskedSlots;
    for (const auto& M : Array(G.Json, TEXT("materials")))
    {
        FPlantLayout& Layout = PlantLayouts.AddDefaulted_GetRef();
        FString Name, SourceName, Family, Alpha;
        const auto O = M->AsObject();
        if (O)
        {
            O->TryGetStringField(TEXT("name"), Name);
            O->TryGetStringField(TEXT("alphaMode"), Alpha);
            const FObject* Extras;
            if (O->TryGetObjectField(TEXT("extras"), Extras))
            {
                (*Extras)->TryGetStringField(TEXT("source_name"), SourceName);
                (*Extras)->TryGetStringField(TEXT("shader"), Family);
                Layout = PlantLayout(*Extras, Family);
            }
        }
        if (Alpha.Equals(TEXT("BLEND"), ESearchCase::IgnoreCase)) Out.BlendedSlots.Add(Out.MaterialNames.Num());
        if (Alpha.Equals(TEXT("MASK"), ESearchCase::IgnoreCase)) MaskedSlots.Add(Out.MaterialNames.Num());
        Out.MaterialNames.Add(Name);
        Out.MaterialSourceNames.Add(SourceName);
        Out.MaterialFamilies.Add(Family);
    }
    int32 DefaultSlot = INDEX_NONE;
    FStaticMeshAttributes A(Out.Description);
    A.Register();
    auto Positions = A.GetVertexPositions();
    auto Normals = A.GetVertexInstanceNormals();
    auto Tangents = A.GetVertexInstanceTangents();
    auto Signs = A.GetVertexInstanceBinormalSigns();
    auto UVs = A.GetVertexInstanceUVs();
    auto Colors = A.GetVertexInstanceColors();
    UVs.SetNumChannels(2);
    TArray<FPolygonGroupID> Groups;
    for (int32 I = 0; I < Out.MaterialNames.Num(); ++I)
    {
        auto Group = Out.Description.CreatePolygonGroup();
        Groups.Add(Group);
        A.GetPolygonGroupMaterialSlotNames()[Group] = FName(*FString::Printf(TEXT("Slot_%d"), I));
    }
    struct FBindCheck
    {
        int32 Joint;
        FMatrix InverseBind;
        FMatrix MeshWorld;
    };
    TArray<FBindCheck> BindChecks;
    // WP-P3: the node's CryPhysics colliders, through the render vertices' transform. Default colliders (part >= 1)
    // become collision triangles; part 0 (filtered / raycast-only in the game) and the damage-physics kinds do not.
    TMap<FVector3f, int32> PhysicsVertices;
    TArray<int32> TriangleMaterials;
    TMap<int32, int32> ShapeMaterialSlots;
    int32 ShapeMaterial = INDEX_NONE;
    const TArray<TSharedPtr<FJsonValue>>* AttachmentSurfaces = nullptr;
    FString AttachmentSurface;
    bool bAttachmentMaterial = false;
    auto MaterialSlot = [&](int32 SourceSlot)
    {
        if (const int32* Found = ShapeMaterialSlots.Find(SourceSlot)) return *Found;
        FSCPhysicsMaterialSlot Slot{SourceSlot, NAME_None};
        if (bAttachmentMaterial)
        {
            Slot.SourceSlot = INDEX_NONE;
            if (SourceSlot >= 0)
                Slot.AttachmentSurface = FName(AttachmentSurfaces && AttachmentSurfaces->IsValidIndex(SourceSlot)
                    ? *(*AttachmentSurfaces)[SourceSlot]->AsString() : *AttachmentSurface);
        }
        const int32 Index = Out.PhysicsMaterialSlots.AddUnique(Slot);
        ShapeMaterialSlots.Add(SourceSlot, Index);
        return Index;
    };
    auto MeshTriangles = [&](int32 MeshIndex, TArray<FVector>& Tris) {
        const auto Mesh = ObjectAt(G.Json, TEXT("meshes"), MeshIndex);
        if (!Mesh) return false;
        for (const auto& Value : Array(Mesh, TEXT("primitives")))
        {
            const auto Primitive = Value->AsObject();
            const FObject* Attributes;
            FAccessor P, I;
            if (!Primitive || Int(Primitive, TEXT("mode"), 4) != 4 || !Primitive->TryGetObjectField(TEXT("attributes"), Attributes) ||
                !G.Accessor(Int(*Attributes, TEXT("POSITION"), -1), P) || P.Components != 3 || !G.Accessor(Int(Primitive, TEXT("indices"), -1), I) ||
                I.Components != 1 || I.Count % 3)
                return false;
            const FObject* Extras;
            FAccessor Slots;
            const bool bHasSlots = Primitive->TryGetObjectField(TEXT("extras"), Extras) && (*Extras)->HasField(TEXT("sc_material_slots"));
            if (bHasSlots && (!G.Accessor(Int(*Extras, TEXT("sc_material_slots"), -1), Slots) ||
                              Slots.Count != I.Count / 3 || Slots.Type != 5121 || Slots.Components != 1 || Slots.Normalized))
                return false;
            for (int32 K = 0; K < I.Count / 3; ++K)
            {
                const int32 Authored = bHasSlots ? int32(Slots.Get(K, 0)) : 255;
                TriangleMaterials.Add(MaterialSlot(Authored == 255 ? ShapeMaterial : Authored));
            }
            for (int32 K = 0; K < I.Count; ++K)
            {
                const double Raw = I.Get(K, 0);
                if (Raw < 0 || Raw >= P.Count) return false;
                Tris.Add(P.Vector(int32(Raw)));
            }
        }
        return true;
    };
    auto AddGamePhysics = [&](const FObject& Node, const FString& NodeName, const FMatrix& World, int32 RigIndex, bool bDegenerate) {
        const FObject* NodeExtras;
        const TArray<TSharedPtr<FJsonValue>>* Records;
        if (!Node->TryGetObjectField(TEXT("extras"), NodeExtras) || !(*NodeExtras)->TryGetArrayField(TEXT("sc_physics"), Records)) return true;
        Out.bHasGamePhysics = true;
        for (const auto& Value : *Records)
        {
            const FObject Shape = Value->AsObject();
            double Part = -1;
            FString Kind;
            if (!Shape || !Shape->TryGetNumberField(TEXT("part"), Part) || !Shape->TryGetStringField(TEXT("kind"), Kind))
            {
                Error = TEXT("Invalid sc_physics record on ") + NodeName;
                return false;
            }
            if (Kind == TEXT("damage_mesh") || Kind == TEXT("sdf")) continue; // damage physics, not a collider
            // Every part collides (`part` is a per-node index), except the classes that are no obstacle for an actor.
            if (!FSCMeshes::PhysicsBlocksActor(Shape))
            {
                ++Out.PhysicsFilteredShapes;
                if (!FSCMeshes::PhysicsExtendsGrid(Shape)) continue;
                // A volume of the vehicle's physics grid is no obstacle, but where it stands counts.
                FSCDerivedMesh::FGridVolume Volume;
                Volume.Node = RigIndex;
                TArray<FVector> Tris;
                FString ShapeError = TEXT("degenerate node");
                if (bDegenerate || !FSCMeshes::PhysicsShapeTriangles(Shape, Tris, MeshTriangles, ShapeError))
                {
                    Out.Warnings.Add(NodeName + TEXT(": grid volume skipped: ") + ShapeError);
                    continue;
                }
                for (const FVector& P : Tris) Volume.Triangles.Add(FSCMeshes::Position(World.TransformPosition(P)));
                if (Volume.Triangles.ContainsByPredicate([](const FVector& P) { return P.ContainsNaN(); })) { Error = TEXT("Non-finite collider on ") + NodeName; return false; }
                Out.GridVolumes.Add(MoveTemp(Volume));
                continue;
            }
            if (bDegenerate) { Out.Warnings.Add(TEXT("Degenerate node: collider skipped: ") + NodeName); ++Out.PhysicsFailedShapes; continue; }
            TArray<FVector> Tris;
            FString ShapeError;
            ShapeMaterial = Int(Shape, TEXT("material_slot"), INDEX_NONE);
            ShapeMaterialSlots.Reset();
            AttachmentSurfaces = nullptr;
            AttachmentSurface.Reset();
            bAttachmentMaterial = Shape->TryGetArrayField(TEXT("attachment_surfaces"), AttachmentSurfaces) ||
                                  Shape->TryGetStringField(TEXT("attachment_surfaces"), AttachmentSurface);
            const int32 DefaultSlot = MaterialSlot(ShapeMaterial);
            TriangleMaterials.Reset();
            if (!FSCMeshes::PhysicsShapeTriangles(Shape, Tris, MeshTriangles, ShapeError))
            {
                Out.Warnings.Add(NodeName + TEXT(": collider skipped: ") + ShapeError);
                ++Out.PhysicsFailedShapes;
                continue;
            }
            ++Out.PhysicsShapes;
            for (int32 T = 0; T + 2 < Tris.Num(); T += 3)
            {
                FVector3f P[3];
                for (int32 K = 0; K < 3; ++K) P[K] = FVector3f(FSCMeshes::Position(World.TransformPosition(Tris[T + K])));
                if (World.Determinant() < 0) Swap(P[1], P[2]);
                if (P[0].ContainsNaN() || P[1].ContainsNaN() || P[2].ContainsNaN()) { Error = TEXT("Non-finite collider on ") + NodeName; return false; }
                if (FVector3f::CrossProduct(P[2] - P[0], P[1] - P[0]).IsNearlyZero()) continue;
                int32 V[3];
                for (int32 K = 0; K < 3; ++K) // weld exact duplicates: unwelded seams would catch the character's sweeps
                {
                    if (const int32* Found = PhysicsVertices.Find(P[K])) V[K] = *Found;
                    else V[K] = PhysicsVertices.Add(P[K], Out.PhysicsPositions.Add(P[K]));
                }
                Out.PhysicsTriangles.Add(FIntVector(V[0], V[1], V[2]));
                Out.PhysicsTriangleNodes.Add(RigIndex);
                Out.PhysicsTriangleMaterials.Add(TriangleMaterials.IsValidIndex(T / 3) ? TriangleMaterials[T / 3] : DefaultSlot);
            }
        }
        return true;
    };
    TSet<int32> CheckedSkins;
    TSet<int32> Active, Visited;
    TFunction<bool(int32, const FMatrix&, int32)> Visit;
    Visit = [&](int32 Index, const FMatrix& Parent, int32 ParentRig) {
        const auto Node = ObjectAt(G.Json, TEXT("nodes"), Index);
        if (!Node || Active.Contains(Index) || Visited.Contains(Index))
        {
            Error = TEXT("Invalid/cyclic/multiply-parented GLB node");
            return false;
        }
        Active.Add(Index);
        Visited.Add(Index);
        FMatrix Local;
        if (!G.NodeMatrix(Node, Local))
        {
            Error = TEXT("Invalid node matrix");
            return false;
        }
        const FMatrix World = Local * Parent;
        FString NodeName;
        if (Node->TryGetStringField(TEXT("name"), NodeName) && !NodeName.IsEmpty()) Out.Nodes.FindOrAdd(NodeName) = World;
        FSCRigNode RigNode;
        RigNode.SourceName = NodeName.IsEmpty() ? FString::Printf(TEXT("Node_%d"), Index) : NodeName;
        RigNode.Parent = ParentRig;
        RigNode.GltfIndex = Index;
        RigNode.Local = FTransform(FSCMeshes::Transform(Local));
        RigNode.World = World;
        // Exported skin helper aliases are identity children of an identically named owner.
        // Only that owner receives channels; driving both would apply the rotation twice.
        for (int32 Ancestor = ParentRig; Ancestor != INDEX_NONE; Ancestor = Out.RigNodes[Ancestor].Parent)
            if (Out.RigNodes[Ancestor].SourceName.Equals(RigNode.SourceName, ESearchCase::IgnoreCase)) RigNode.bAnimate = false;
        const int32 RigIndex = Out.RigNodes.Add(RigNode);
        Out.GltfToRig.Add(Index, RigIndex);
        const int32 MeshIndex = Int(Node, TEXT("mesh"), -1);
        const FVector Scale = World.GetScaleVector();
        const double ScaleProduct = Scale.X * Scale.Y * Scale.Z;
        const bool bDegenerate = ScaleProduct == 0 || FMath::Abs(World.Determinant() / ScaleProduct) <= 1.e-8;
        if (!AddGamePhysics(Node, NodeName, World, RigIndex, bDegenerate)) return false;
        if (MeshIndex >= 0 && bDegenerate) Out.Warnings.Add(TEXT("Degenerate node: geometry skipped, transform retained: ") + NodeName);
        if (MeshIndex >= 0 && !bDegenerate)
        {
            const auto Mesh = ObjectAt(G.Json, TEXT("meshes"), MeshIndex);
            if (!Mesh)
            {
                Error = TEXT("Invalid mesh index");
                return false;
            }
            const FMatrix NormalMatrix = World.Inverse().GetTransposed();
            for (const auto& Value : Array(Mesh, TEXT("primitives")))
            {
                const auto Primitive = Value->AsObject();
                const FObject* Attributes;
                if (!Primitive || Int(Primitive, TEXT("mode"), 4) != 4 || !Primitive->TryGetObjectField(TEXT("attributes"), Attributes))
                {
                    Error = TEXT("Only triangle primitives are supported");
                    return false;
                }
                FAccessor P, N, T, C, U0, U1, Indices, Joints, Weights;
                if (!G.Accessor(Int(*Attributes, TEXT("POSITION"), -1), P) || P.Components != 3)
                {
                    Error = G.Error;
                    return false;
                }
                auto Optional = [&](const TCHAR* Key, FAccessor& Access, int32 Min, int32 Max) {
                    if (!(*Attributes)->HasField(Key)) return true;
                    if (!G.Accessor(Int(*Attributes, Key), Access) || Access.Count != P.Count || Access.Components < Min ||
                        Access.Components > Max)
                    {
                        Error = TEXT("Invalid vertex attribute: ") + FString(Key) + TEXT(" ") + G.Error;
                        return false;
                    }
                    return true;
                };
                if (!Optional(TEXT("NORMAL"), N, 3, 3) || !Optional(TEXT("TANGENT"), T, 4, 4) || !Optional(TEXT("COLOR_0"), C, 3, 4) ||
                    !Optional(TEXT("TEXCOORD_0"), U0, 2, 2) || !Optional(TEXT("TEXCOORD_1"), U1, 2, 2))
                    return false;
                const int32 SkinIndex = Int(Node, TEXT("skin"), -1);
                const FObject Skin = ObjectAt(G.Json, TEXT("skins"), SkinIndex);
                const auto& JointNodes = Array(Skin, TEXT("joints"));
                if (SkinIndex >= 0 && (!Skin || !Optional(TEXT("JOINTS_0"), Joints, 4, 4) || !Optional(TEXT("WEIGHTS_0"), Weights, 4, 4) ||
                                       !Joints.Data || !Weights.Data || Joints.Normalized || (Joints.Type != 5121 && Joints.Type != 5123)))
                {
                    Error = TEXT("Invalid skin joints/weights");
                    return false;
                }
                // Validate inverse-bind accessors. The exporter rebases each skin into its mesh node frame.
                if (Skin && Skin->HasField(TEXT("inverseBindMatrices")))
                {
                    FAccessor IBM;
                    if (!G.Accessor(Int(Skin, TEXT("inverseBindMatrices")), IBM) || IBM.Components != 16 || IBM.Count != JointNodes.Num())
                    {
                        Error = TEXT("Invalid inverse bind matrices");
                        return false;
                    }
                    if (!CheckedSkins.Contains(SkinIndex))
                    {
                        CheckedSkins.Add(SkinIndex);
                        for (int32 Joint = 0; Joint < IBM.Count; ++Joint)
                        {
                            FBindCheck Check;
                            Check.Joint = int32(JointNodes[Joint]->AsNumber());
                            Check.MeshWorld = World;
                            for (int32 K = 0; K < 16; ++K)
                                Check.InverseBind.M[K / 4][K % 4] = IBM.Get(Joint, K);
                            if (Check.InverseBind.ContainsNaN())
                            {
                                Error = TEXT("Non-finite inverse bind");
                                return false;
                            }
                            BindChecks.Add(Check);
                        }
                    }
                }
                Out.bHasTangents &= T.Data != nullptr;
                const bool bIndexed = Primitive->HasField(TEXT("indices"));
                if (bIndexed && (!G.Accessor(Int(Primitive, TEXT("indices")), Indices) || Indices.Components != 1 || Indices.Normalized ||
                                 (Indices.Type != 5121 && Indices.Type != 5123 && Indices.Type != 5125)))
                {
                    Error = TEXT("Invalid triangle indices");
                    return false;
                }
                const int32 Count = bIndexed ? Indices.Count : P.Count;
                int32 Material = Int(Primitive, TEXT("material"), INDEX_NONE);
                if (Material == INDEX_NONE)
                {
                    if (DefaultSlot == INDEX_NONE)
                    {
                        DefaultSlot = Out.MaterialNames.Add(TEXT("Default"));
                        Out.MaterialSourceNames.Add(TEXT(""));
                        Out.MaterialFamilies.Add(TEXT(""));
                        PlantLayouts.AddDefaulted();
                        auto Group = Out.Description.CreatePolygonGroup();
                        Groups.Add(Group);
                        A.GetPolygonGroupMaterialSlotNames()[Group] = FName(*FString::Printf(TEXT("Slot_%d"), DefaultSlot));
                        Out.Warnings.Add(FString::Printf(TEXT("Primitive has no material; using default slot %d"), DefaultSlot));
                    }
                    Material = DefaultSlot;
                }
                if (Count % 3 || !Groups.IsValidIndex(Material))
                {
                    Error = TEXT("Invalid triangle/material count");
                    return false;
                }
                TMap<int32, FVertexID> Vertices;
                for (int32 I = 0; I < Count; I += 3)
                {
                    int32 Id[3];
                    FVector Pos[3];
                    for (int32 K = 0; K < 3; ++K)
                    {
                        const double Raw = bIndexed ? Indices.Get(I + K, 0) : I + K;
                        if (Raw < 0 || Raw >= P.Count)
                        {
                            Error = TEXT("Index outside POSITION accessor");
                            return false;
                        }
                        Id[K] = int32(Raw);
                        Pos[K] = FSCMeshes::Position(World.TransformPosition(P.Vector(Id[K])));
                        if (Pos[K].ContainsNaN())
                        {
                            Error = TEXT("Non-finite vertex");
                            return false;
                        }
                    }
                    // UE uses clockwise front faces. The host basis already reflects handedness;
                    // only an additional mirrored node reverses corners (Interchange baseline).
                    if (World.Determinant() < 0)
                    {
                        Swap(Id[1], Id[2]);
                        Swap(Pos[1], Pos[2]);
                    }
                    const FVector FaceNormal = FVector::CrossProduct(Pos[2] - Pos[0], Pos[1] - Pos[0]).GetSafeNormal();
                    if (FaceNormal.IsNearlyZero())
                    {
                        ++Out.DegenerateTriangles;
                        continue;
                    }
                    TArray<FVertexInstanceID, TInlineAllocator<3>> Corners;
                    for (int32 K = 0; K < 3; ++K)
                    {
                        const int32 J = Id[K];
                        FVertexID* Existing = Vertices.Find(J);
                        FVertexID Vertex;
                        if (Existing)
                            Vertex = *Existing;
                        else
                        {
                            Vertex = Out.Description.CreateVertex();
                            Positions[Vertex] = FVector3f(Pos[K]);
                            Vertices.Add(J, Vertex);
                            if (Skin)
                            {
                                FSCVertexWeights W;
                                double Sum = 0;
                                for (int32 L = 0; L < 4; ++L)
                                {
                                    const double Joint = Joints.Get(J, L), Weight = Weights.Get(J, L);
                                    if (!FMath::IsFinite(Joint) || Joint != FMath::FloorToDouble(Joint) ||
                                        !JointNodes.IsValidIndex(int32(Joint)) || !FMath::IsFinite(Weight) || Weight < 0)
                                    {
                                        Error = TEXT("Invalid skin influence");
                                        return false;
                                    }
                                    W.Joints[L] = int32(JointNodes[int32(Joint)]->AsNumber());
                                    W.Weights[L] = Weight;
                                    Sum += Weight;
                                }
                                if (Sum <= SMALL_NUMBER)
                                {
                                    Error = TEXT("Zero skin weight sum");
                                    return false;
                                }
                                for (float& Weight : W.Weights)
                                    Weight /= Sum;
                                Out.SkinWeights.Add(Vertex, W);
                            }
                        }
                        const FVertexInstanceID VI = Out.Description.CreateVertexInstance(Vertex);
                        Corners.Add(VI);
                        const FVector Normal = N.Data ? FSCMeshes::Position(NormalMatrix.TransformVector(N.Vector(J))).GetSafeNormal() : FaceNormal;
                        Normals[VI] = FVector3f(Normal);
                        Tangents[VI] =
                            T.Data ? FVector3f(FSCMeshes::Position(World.TransformVector(T.Vector(J))).GetSafeNormal()) : FVector3f::ZeroVector;
                        Signs[VI] = T.Data ? float(FMath::Sign(World.Determinant()) * T.Get(J, 3)) : 1;
                        Colors[VI] = C.Data ? FVector4f(C.Get(J, 0), C.Get(J, 1), C.Get(J, 2), C.Components == 4 ? C.Get(J, 3) : 1)
                                            : FVector4f(1, 1, 1, 1);
                        UVs.Set(VI, 0, U0.Data ? FVector2f(U0.Get(J, 0), U0.Get(J, 1)) : FVector2f::ZeroVector);
                        UVs.Set(VI, 1, U1.Data ? FVector2f(U1.Get(J, 0), U1.Get(J, 1)) : FVector2f::ZeroVector);
                    }
                    Out.TriangleNodes.Add(Out.Description.CreateTriangle(Groups[Material], Corners), RigIndex);
                    Out.bPlant |= PlantLayouts[Material].bPlant;
                }
            }
        }
        for (const auto& Child : Array(Node, TEXT("children")))
            if (!Visit(int32(Child->AsNumber()), World, RigIndex)) return false;
        Active.Remove(Index);
        return true;
    };
    const auto Scene = ObjectAt(G.Json, TEXT("scenes"), Int(G.Json, TEXT("scene")));
    const auto& Roots = Array(Scene, TEXT("nodes"));
    if (Roots.IsEmpty())
    {
        Error = TEXT("GLB has no scene roots");
        return false;
    }
    if (Roots.Num() == 1)
    {
        const auto Root = ObjectAt(G.Json, TEXT("nodes"), int32(Roots[0]->AsNumber()));
        // Capture the external coordinate wrapper structurally, never by asset/node name.
        if (Root && !Root->HasField(TEXT("mesh")) && !G.NodeMatrix(Root, Out.RootMatrix))
        {
            Error = TEXT("Invalid root matrix");
            return false;
        }
    }
    for (const auto& Root : Roots)
        if (!Visit(int32(Root->AsNumber()), FMatrix::Identity, INDEX_NONE)) return false;
    if (Out.bPlant)
    {
        UVs.SetNumChannels(Tree ? 5 : 4);
        for (const FPolygonGroupID Group : Groups)
        {
            const bool bPacked = PlantLayouts[Group.GetValue()].bPacked;
            for (const FTriangleID Triangle : Out.Description.GetPolygonGroupTriangles(Group))
            {
                for (const FVertexInstanceID Corner : Out.Description.GetTriangleVertexInstances(Triangle))
                {
                    FVector2f Wind, FlutterAO;
                    if (Tree) UVs.Set(Corner, 4, FVector2f(FMath::RoundToInt(Colors[Corner].Y * 255.f), 0));
                    UnpackPlantVertex(Colors[Corner], Wind, FlutterAO, bPacked);
                    UVs.Set(Corner, 2, Wind);
                    UVs.Set(Corner, 3, FlutterAO);
                }
            }
        }
    }
    // Match Interchange: counter the static-mesh builder's linear-to-sRGB vertex-colour packing.
    for (const FVertexInstanceID Corner : Out.Description.VertexInstances().GetElementIDs())
        UE::Geometry::LinearColors::SRGBToLinear(Colors[Corner]);
    for (const auto& Check : BindChecks)
    {
        const int32* Joint = Out.GltfToRig.Find(Check.Joint);
        if (!Joint || !(Check.InverseBind * Out.RigNodes[*Joint].World).Equals(Check.MeshWorld, 0.002))
        {
            Error = TEXT("Skin inverse bind disagrees with node reference pose; skeleton sidecar required (WP-R6)");
            return false;
        }
    }
    Out.AttachmentRootMatrix = Out.RootMatrix;
    if (Roots.Num() == 1)
    {
        const auto Root = ObjectAt(G.Json, TEXT("nodes"), int32(Roots[0]->AsNumber()));
        const auto& Children = Array(Root, TEXT("children"));
        if (!Root->HasField(TEXT("mesh")) && Children.Num() == 1)
        {
            FMatrix Content;
            if (G.NodeMatrix(ObjectAt(G.Json, TEXT("nodes"), int32(Children[0]->AsNumber())), Content))
                Out.AttachmentRootMatrix = Content * Out.RootMatrix;
        }
    }
    if (!Out.bHasTangents && Out.Description.Triangles().Num() > 0)
    {
        TMap<FVertexInstanceID, FVector4f> Authored;
        for (auto VI : Out.Description.VertexInstances().GetElementIDs())
            if (!Tangents[VI].IsNearlyZero()) Authored.Add(VI, FVector4f(Tangents[VI], Signs[VI]));
        FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Out.Description);
        FStaticMeshOperations::ComputeMikktTangents(Out.Description, true);
        for (const auto& P : Authored)
        {
            Tangents[P.Key] = FVector3f(P.Value);
            Signs[P.Key] = P.Value.W;
        }
        Out.bHasTangents = true;
    }
    if (Tree && !SCTreeBoneGeometry::Prepare(Out, MaskedSlots, *Tree, TreeBudget, SprayBudget, Error)) return false;
    const bool bPatchPlant = Out.bPlant && LeafTurn == ELeafTurn::Patch;
    if (Out.bPlant && CVarCutLeaves.GetValueOnAnyThread() != 0)
    {
        // The cutter copies one tag per face. Carry both the rig node and part through that tag for the proof.
        TArray<FIntPoint> Tags;
        if (Tree || bPatchPlant)
            for (auto& Pair : Out.TriangleNodes)
                Pair.Value = Tags.Add({Pair.Value, Tree ? Tree->RenderParts.FindRef(Pair.Key) : INDEX_NONE});
        CutLeaves(Source, Sidecars, MaskedSlots, Out, LeafCache, Tags, Tree, LeafTurn);
        if (Tree)
        {
            Tree->RenderParts.Reset();
            for (auto& Pair : Out.TriangleNodes)
            {
                const FIntPoint Tag = Tags[Pair.Value];
                Tree->RenderParts.Add(Pair.Key, Tag.Y);
                Pair.Value = Tag.X;
            }
        }
        else if (bPatchPlant)
            for (auto& Pair : Out.TriangleNodes) Pair.Value = Tags.IsValidIndex(Pair.Value) ? Tags[Pair.Value].X : INDEX_NONE;
    }
    if (bPatchPlant)
    {
        // A common height curve keeps the feet anchored even when a mesh's authored flexibility is uniform.
        FStaticMeshAttributes PatchAttrs(Out.Description);
        const auto PatchPositions = PatchAttrs.GetVertexPositions();
        auto PatchUVs = PatchAttrs.GetVertexInstanceUVs();
        FBox Bounds(ForceInit);
        for (const FVertexID Vertex : Out.Description.Vertices().GetElementIDs()) Bounds += FVector(PatchPositions[Vertex]);
        const double Height = FMath::Max(Bounds.GetSize().Z, 1.0);
        for (const FPolygonGroupID Group : Out.Description.PolygonGroups().GetElementIDs())
            if (!Out.RigidLeafSlots.Contains(Group.GetValue()))
                for (const FTriangleID Face : Out.Description.GetPolygonGroupTriangles(Group))
                    for (const FVertexInstanceID Corner : Out.Description.GetTriangleVertexInstances(Face))
                    {
                        const float Flex = float(FMath::Clamp((PatchPositions[Out.Description.GetVertexInstanceVertex(Corner)].Z - Bounds.Min.Z) / Height, 0.0, 1.0));
                        PatchUVs.Set(Corner, 2, FVector2f(Flex, 0.f));
                        const FVector2f Detail = PatchUVs.Get(Corner, 3);
                        PatchUVs.Set(Corner, 3, FVector2f(FMath::Min(Detail.X, Flex), Detail.Y));
                    }
    }
    if (Tree) SCTreeBoneGeometry::ReadWeights(Out, *Tree, SprayBudget > 0 && !Tree->Parts.IsEmpty());
    Out.bHasGeometry = Out.Description.Triangles().Num() > 0;
    // Hierarchy-only assets are valid attachments; retain their helper nodes.
    return true;
}
