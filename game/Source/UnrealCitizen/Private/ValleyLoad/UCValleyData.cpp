#include "UCValleyData.h"

#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "EngineUtils.h"
#include "Misc/FileHelper.h"
#include "SCRpcJson.h"
#include "SCPlantWind.h"
#include "SCTerrainTile.h"
#include "SCVehicle.h"

namespace
{
// The prepared level names the components it creates for each tile and draw part.
FString TileName(int32 X, int32 Y) { return FString::Printf(TEXT("core_%d_%d"), X, Y); }

bool ReadBytes(const FString& Folder, const TCHAR* Name, TArray<uint8>& Bytes, FString& Error, int64 Size = -1)
{
    if (FFileHelper::LoadFileToArray(Bytes, *(Folder / Name)) && (Size < 0 || Bytes.Num() == Size)) return true;
    Error = FString::Printf(TEXT("Cannot read %s with the expected size."), Name);
    return false;
}

uint16 ReadU16(const uint8* At) { return uint16(At[0]) | (uint16(At[1]) << 8); }

int32 ReadI32(const uint8* At)
{
    return int32(uint32(ReadU16(At)) | (uint32(ReadU16(At + 2)) << 16));
}
}

bool FUCValleyData::Read(UWorld& World, const FString& Folder, FString& Error, TMap<FIntVector, int32>* SkinnedTreesByTile)
{
    FString Json;
    const TSharedPtr<FJsonObject> Root = FFileHelper::LoadFileToString(Json, *(Folder / TEXT("valley.json"))) ? SCRpcJson::Parse(Json) : nullptr;
    const TSharedPtr<FJsonObject>* Core = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Tiles = nullptr;
    int32 Version = 0, Quads = 0;
    if (!Root || !Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 || !Root->TryGetObjectField(TEXT("core"), Core) ||
        !(*Core)->TryGetNumberField(TEXT("posts"), Posts) || !(*Core)->TryGetNumberField(TEXT("step_mm"), StepMm) ||
        !(*Core)->TryGetNumberField(TEXT("tile_quads"), Quads) || Posts < 3 || Posts > 8193 || StepMm <= 0 ||
        Quads <= 0 || (Posts - 1) % Quads || !Root->TryGetArrayField(TEXT("tiles"), Tiles))
    {
        Error = TEXT("Cannot read the core grid and tiles from valley.json.");
        return false;
    }

    TArray<uint8> Bytes;
    const int32 NumPosts = Posts * Posts;
    if (!ReadBytes(Folder, TEXT("height_core.bin"), Bytes, Error, int64(NumPosts) * 4) ||
        !ReadBytes(Folder, TEXT("ground_core.bin"), Weights, Error, int64(NumPosts) * 4)) return false;
    const TSharedPtr<FJsonObject>* Files = nullptr;
    Cover.Reset();
    if (Root->TryGetObjectField(TEXT("files"), Files) && (*Files)->HasField(TEXT("cover_core.bin")) &&
        !ReadBytes(Folder, TEXT("cover_core.bin"), Cover, Error, int64(NumPosts) * 2)) return false;
    Heights.SetNumUninitialized(NumPosts);
    for (int32 I = 0; I < NumPosts; ++I) Heights[I] = ReadI32(Bytes.GetData() + 4 * I);
    if (!ReadBytes(Folder, TEXT("instances.bin"), Bytes, Error)) return false;
    constexpr int32 Stride = 32;
    if (Bytes.Num() % Stride)
    {
        Error = TEXT("instances.bin ends inside an instance.");
        return false;
    }

    TMap<FName, UStaticMeshComponent*> Components;
    TMap<FName, UInstancedSkinnedMeshComponent*> Skinned;
    const FName FirstGround(*(TEXT("Ground_") + TileName(0, 0)));
    for (TActorIterator<ASCVehicle> It(&World); It; ++It)
    {
        TInlineComponentArray<UStaticMeshComponent*> Of(*It);
        if (!Of.ContainsByPredicate([&](const auto* C) { return C->GetFName() == FirstGround && C->bLumenHeightfield; })) continue;
        if (Source)
        {
            Error = TEXT("More than one prepared valley is loaded.");
            return false;
        }
        Source = *It;
        for (auto* C : Of) Components.Add(C->GetFName(), C);
        for (auto* C : TInlineComponentArray<UInstancedSkinnedMeshComponent*>(*It))
            if (C->ComponentHasTag(SCPlantWind::Tag))
                Skinned.Add(C->GetFName(), C);
    }
    if (!Source)
    {
        Error = TEXT("Load the prepared map that belongs to the valley files.");
        return false;
    }

    const int32 Along = (Posts - 1) / Quads;
    TSet<FIntPoint> Seen;
    TMap<const UInstancedSkinnedMeshComponent*, int32> Consumed;
    if (SkinnedTreesByTile) SkinnedTreesByTile->Reset();
    int32 Next = 0;
    for (const auto& Value : *Tiles)
    {
        const auto Tile = Value->AsObject();
        int32 First = 0, Count = 0, X = 0, Y = 0;
        FString Grid;
        if (!Tile || !Tile->TryGetStringField(TEXT("grid"), Grid) ||
            !Tile->TryGetNumberField(TEXT("first"), First) || !Tile->TryGetNumberField(TEXT("count"), Count) ||
            First != Next || Count < 0 || Count > Bytes.Num() / Stride - First)
        {
            Error = TEXT("A valley tile's instance range does not fit instances.bin.");
            return false;
        }
        Next += Count;
        const bool bRing = Grid == TEXT("ring");
        if ((!bRing && Grid != TEXT("core")) || !Tile->TryGetNumberField(TEXT("ix"), X) || !Tile->TryGetNumberField(TEXT("iy"), Y) ||
            X < 0 || Y < 0 || (!bRing && (X >= Along || Y >= Along || Seen.Contains({X, Y}))))
        {
            Error = TEXT("A core tile does not fit the grid.");
            return false;
        }
        const FString Name = bRing ? FString::Printf(TEXT("ring_%d_%d"), X, Y) : TileName(X, Y);
        if (!bRing)
        {
            Seen.Add({X, Y});
            UStaticMeshComponent* Base = Components.FindRef(FName(*(TEXT("Ground_") + Name)));
            if (!Base || !Base->GetStaticMesh() || !Base->GetMaterial(0))
            {
                Error = TEXT("The prepared map has no ground material or mesh for ") + Name;
                return false;
            }
            Ground.Add(Base);
        }

        TMap<FIntPoint, TBitArray<>> Groups;
        TSet<int32> Rocks;
        for (int32 I = First; I < Next; ++I)
        {
            const uint8* B = Bytes.GetData() + I * Stride;
            const int32 Mesh = ReadU16(B);
            const uint16 Flags = ReadU16(B + 2);
            const bool bCover = (Flags & 2) != 0;
            Groups.FindOrAdd({Mesh, int32(bCover)}).Add((Flags & 5) != 0);
            if (bRing) continue;
            if (Flags & 4)
            {
                Rocks.Add(Mesh);
                ++Counts.Rocks;
            }
            else if (Flags & 1)
            {
                ++Counts.Blocking;
                const FVector Point(ReadI32(B + 4) / 10.0, ReadI32(B + 8) / 10.0, 0);
                if (Point.SizeSquared2D() > ForestPoint.SizeSquared2D()) ForestPoint = Point;
            }
            else if (bCover) ++Counts.Cover;
            else ++Counts.OtherPlants;
        }

        for (const auto& [Key, Members] : Groups)
        {
            int32 Part = 0;
            for (;; ++Part)
            {
                const auto* From = Cast<UInstancedStaticMeshComponent>(
                    Components.FindRef(FName(*FString::Printf(TEXT("Kit_%s_%d_%d_%d"), *Name, Key.X, Key.Y, Part))));
                const auto* Skin = Skinned.FindRef(FName(*FString::Printf(TEXT("Wind_%d_%d_%d"), Key.X, Part, Key.Y)));
                if (!From && !Skin) break;
                int32 Offset = 0;
                if (Skin)
                {
                    // Prep appends each tile's group in manifest order, including the ring.
                    int32& Used = Consumed.FindOrAdd(Skin);
                    Offset = Used;
                    Used += Members.Num();
                    if (From || !Skin->GetSkinnedAsset() || Used > Skin->GetInstanceCount() ||
                        Skin->GetNumCustomDataFloats() != 4 || Skin->GetInstanceCustomData().Num() != Skin->GetInstanceCount() * 4)
                    {
                        Error = TEXT("Prepared skinned instances do not match the valley files in ") + Name;
                        return false;
                    }
                    if (SkinnedTreesByTile && Part == 0 && !Skin->ComponentHasTag(SCPlantWind::CoverTag))
                        SkinnedTreesByTile->FindOrAdd(FIntVector(X, Y, int32(bRing))) += Members.Num();
                }
                if (bRing) continue; // H2 repeats only the core.
                if (From && (!From->GetStaticMesh() || From->GetInstanceCount() != Members.Num() || From->NumCustomDataFloats != 4 ||
                    From->PerInstanceSMCustomData.Num() != Members.Num() * 4))
                {
                    Error = TEXT("Prepared instances do not match the valley files in ") + Name;
                    return false;
                }
                FPart& Draw = Parts.FindOrAdd({Key.X, Key.Y, Part});
                Draw.Source = From;
                Draw.Skinned = Skin;
                Draw.bPlant = !Rocks.Contains(Key.X);
                const USceneComponent* Component = Skin ? static_cast<const USceneComponent*>(Skin) : From;
                const FTransform ToCore = Component->GetComponentTransform().GetRelativeTransform(Source->GetActorTransform());
                const auto& Custom = Skin ? Skin->GetInstanceCustomData() : From->PerInstanceSMCustomData;
                for (int32 I = 0; I < Members.Num(); ++I)
                {
                    FTransform Instance;
                    const int32 Index = Offset + I;
                    if (!(Skin ? Skin->GetInstanceTransform(Skin->GetInstanceId(Index), Instance) : From->GetInstanceTransform(Index, Instance)))
                    {
                        Error = TEXT("Cannot read a prepared instance transform in ") + Name;
                        return false;
                    }
                    Instance *= ToCore;
                    Draw.Full.Transforms.Add(Instance);
                    if (Members[I])
                    {
                        Draw.BlockersAndRocks.Transforms.Add(Instance);
                        Draw.BlockersAndRocks.Custom.Append(Custom.GetData() + 4 * Index, 4);
                    }
                }
                Draw.Full.Custom.Append(Custom.GetData() + 4 * Offset, Members.Num() * 4);
            }
            if (!bRing && Part == 0)
            {
                Error = TEXT("Prepared instances are missing in ") + Name;
                return false;
            }
        }
    }
    for (const auto& [Name, Component] : Skinned)
        if (Consumed.FindRef(Component) != Component->GetInstanceCount())
        {
            Error = FString::Printf(TEXT("Prepared component %s has instances outside the valley file's tile groups."), *Name.ToString());
            return false;
        }
    if (Seen.Num() != Along * Along || Next != Bytes.Num() / Stride || !Counts.Blocking)
    {
        Error = TEXT("The valley has an incomplete core or no blocking plants in it.");
        return false;
    }
    return true;
}

double FUCValleyData::MirrorPost(double Mm) const
{
    const double Edge = Posts - 1;
    double P = FMath::Fmod(Mm / StepMm + Edge / 2, Edge * 2);
    if (P < 0) P += Edge * 2;
    return FMath::Min(P, Edge * 2 - P);
}

double FUCValleyData::SampleHeight(double X, double Y) const
{
    const int32 IX = FMath::Min(FMath::FloorToInt32(X), Posts - 2), IY = FMath::Min(FMath::FloorToInt32(Y), Posts - 2);
    const double FX = X - IX, FY = Y - IY;
    const int32 Index = IY * Posts + IX;
    const double A = Heights[Index], C = Heights[Index + Posts + 1];
    const double B = Heights[Index + (FX >= FY ? 1 : Posts)];
    const double High = FMath::Max(FX, FY), Low = FMath::Min(FX, FY);
    return (1 - High) * A + (High - Low) * B + Low * C;
}

double FUCValleyData::HeightCm(double X, double Y) const
{
    return SampleHeight(MirrorPost(X * 10), MirrorPost(Y * 10)) / 10;
}

FSCTerrainTile FUCValleyData::FlightTile(int32 X, int32 Y) const
{
    FSCTerrainTile Tile;
    Tile.Quads = FlightQuads;
    Tile.StepMm = FlightStepMm;
    Tile.CentreMm = FIntVector(X + FlightTileMm / 2, Y + FlightTileMm / 2, 0);
    // Sample one extra post along each edge so neighbouring tiles share their normals.
    for (int32 IY = -1; IY <= FlightQuads + 1; ++IY)
        for (int32 IX = -1; IX <= FlightQuads + 1; ++IX)
        {
            const double PX = MirrorPost(X + IX * FlightStepMm), PY = MirrorPost(Y + IY * FlightStepMm);
            Tile.Heights.Add(FMath::RoundToInt(SampleHeight(PX, PY)));
            const int32 At = FMath::RoundToInt(PY) * Posts + FMath::RoundToInt(PX);
            const uint8* W = Weights.GetData() + 4 * At;
            Tile.Weights.Emplace(W[0], W[1], W[2], W[3]);
            if (!Cover.IsEmpty()) Tile.Cover.Emplace(Cover[2 * At] / 255.f, Cover[2 * At + 1] / 255.f);
        }
    return Tile;
}

void FUCValleyData::SaltFlightBorder(FSCTerrainTile& Tile, const FGuid& Session, uint32 Pass)
{
    // The outer posts contribute to normals without moving the drawn vertices.
    const uint32 Words[] = {Pass, Session.A, Session.B, Session.C, Session.D};
    const int32 Stride = Tile.Stride();
    int32 Bit = 0;
    for (int32 Y = 0; Y < Stride && Bit < 160; ++Y)
        for (int32 X = 0; X < Stride && Bit < 160; ++X)
            if ((Y == 0 || Y == Stride - 1) != (X == 0 || X == Stride - 1))
            {
                Tile.Heights[Y * Stride + X] += (Words[Bit / 32] & (1u << (Bit % 32))) ? 2 : -2;
                ++Bit;
            }
}

FVector2D FUCValleyData::WalkPoint(const FVector2D& Start, const FVector2D& Middle, double Distance)
{
    const FVector2D ToMiddle = Middle - Start;
    return Distance >= ToMiddle.Size() ? Middle : Start + Distance * ToMiddle.GetSafeNormal();
}

double FUCValleyData::MiddleRowY(int32 Copies, int32 Across, double Span)
{
    // Use a full row so the edge and far views span the whole forest.
    return (Copies / Across / 2) * Span;
}

bool FUCValleyData::IsFullCopy(int32 Copy, int32 Copies, int32 Across, int32 FullCopies)
{
    const int32 Column = Copy % Across;
    const int32 Row = Copy / Across;
    // Earlier columns have one copy per complete row, plus any occupied cells in the last row.
    const int32 EarlierCopies = Column * (Copies / Across) + FMath::Min(Column, Copies % Across);
    return EarlierCopies + Row < FullCopies;
}
