// FSCImportMaterials: material phase of FSCImporter (describe -> decode textures -> textures + MIDs).
#include "SCImportMaterials.h"
#include "SCFootSurface.h"
#include "SCVehicle.h"
#include "Async/ParallelFor.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Misc/Paths.h"

const FSCSubmaterial* FSCImportMaterials::Resolve(const FSCMaterialSet* Set, const TArray<FString>& SourceNames, int32 Slot)
{
    if (!Set) return nullptr;
    const FSCSubmaterial* Sub = Set->Submaterials.IsValidIndex(Slot) ? &Set->Submaterials[Slot] : nullptr;
    const FString SourceName = SourceNames.IsValidIndex(Slot) ? SourceNames[Slot] : FString();
    if (!SourceName.IsEmpty() && (!Sub || Sub->Name != SourceName))
        if (const auto* Named = Set->Submaterials.FindByPredicate([&](const FSCSubmaterial& M) { return M.Name == SourceName; })) Sub = Named;
    return Sub;
}

void FSCImportMaterials::Describe(const FSCSceneManifest& Manifest)
{
    const double Start = FPlatformTime::Seconds();
    TSet<TPair<FString, FString>> Pairs;
    auto Collect = [&](const FSCSceneInstance& I)
    {
        if (!I.MaterialSidecar.IsEmpty()) Pairs.Add({I.MaterialSidecar, I.PaletteId});
        // Every paint the vehicle can wear is built now, so putting one on only swaps instances.
        FString Sidecar, Palette;
        for (int32 Paint = 0; Paint < Manifest.Paints.Num(); ++Paint)
            if (Manifest.PaintTarget(I, Paint, Sidecar, Palette) && !Sidecar.IsEmpty()) Pairs.Add({Sidecar, Palette});
    };
    Collect(Manifest.Root); for (const auto& I : Manifest.Children) Collect(I);
    for (const auto& Interior : Manifest.Interiors) for (const auto& P : Interior.Placements) Collect(P);
    TSet<FSCTextureKey> Unique;
    for (const auto& Pair : Pairs)
    {
        const FSCMaterialSet* Set = Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == Pair.Key; });
        if (!Set) continue;
        const FSCPalette* Palette = Manifest.Palettes.FindByPredicate([&](const FSCPalette& P) { return P.Id == Pair.Value; });
        SetBySidecarAndPalette.FindOrAdd(Pair.Key).Add(Pair.Value, Sets.Num());
        FSet& Out = Sets.AddDefaulted_GetRef(); Out.Sidecar = Pair.Key; Out.Palette = Palette;
        for (const FSCSubmaterial& Sub : Set->Submaterials)
        {
            FSCMaterialDesc Desc = FSCMaterialBuilder::Describe(Sub, Palette);
            TSet<FString> GlowMeshes;
            for (const FSCEngineGlowTarget& T : Manifest.EngineGlow.Targets)
                if (T.MaterialSidecar == Pair.Key && T.SourceMaterialIndex == Sub.SourceIndex) GlowMeshes.Add(T.MeshAsset);
            if (!GlowMeshes.IsEmpty())
            {
                FSet::FGlow& Glow = Out.EngineGlow.Add(Out.Descs.Num(), {Desc, MoveTemp(GlowMeshes)});
                Glow.Desc.Name += TEXT("__engine");
                FSCMaterialBuilder::ApplyEngineGlow(Glow.Desc, FSCMaterialBuilder::EngineGlowToEmissive(Manifest.EngineGlow, Manifest.EngineGlow.DefaultStrength));
            }
            for (const auto& Tex : Desc.Textures) { Unique.Add(Tex.Value); SampledKeys.Add(Tex.Value); }
            for (const auto& Mean : Desc.VectorMeans) { Unique.Add(Mean.Value); MeanKeys.Add(Mean.Value); }
            Out.Descs.Add(MoveTemp(Desc));
            Out.FootSurfaces.Add(Sub.FootSurface);
        }
    }
    for (const FSCInterior& Interior : Manifest.Interiors)
        for (const FSCProjectedDecal& Projector : Interior.Projectors)
        {
            const FString& Sidecar = Projector.MaterialSidecar;
            if (ProjectorSets.Contains(Sidecar)) continue;
            ProjectorSets.Add(Sidecar, Sets.Num());
            FSet& Out = Sets.AddDefaulted_GetRef();
            Out.Sidecar = Sidecar;
            TArray<FString> Warnings;
            const FSCMaterialSet* Set = Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == Sidecar; });
            if (Set && Set->Submaterials.Num() == 1) Out.Descs = FSCMaterialBuilder::DescribeProjectedDecal(Set->Submaterials[0], Warnings);
            else Warnings.Add(TEXT("Projected decal requires one unambiguous submaterial"));
            for (const FString& Warning : Warnings) ProjectorWarnings.Add(Sidecar + TEXT(": ") + Warning);
            Out.FootSurfaces.Init(NAME_None, Out.Descs.Num());
            for (const FSCMaterialDesc& Desc : Out.Descs)
                for (const auto& Tex : Desc.Textures) { Unique.Add(Tex.Value); SampledKeys.Add(Tex.Value); }
        }
    // WP-I1: the operating panels' images (door, lift and light panels, kiosks), decoded once each with the material
    // textures; display-item bindings (MFDs, HUDs, signage) stay unbound (owner decision: the viewer's own UI). Which
    // face shows which image is decided per slot at assembly (FSCSceneInstance::ScreenSlotImage).
    auto Panel = [&](const FSCSceneInstance& I)
    {
        TSet<FString> Images;
        I.PanelImages(Images, &SkippedVehicleScreens, &UnclassifiedBindings);
        if (I.MaterialSidecar.IsEmpty()) return;
        for (const FString& Image : Images)
        {
            PanelImages.Add(Image);
            const FSCTextureKey Key{Image, ESCTextureRole::Color};
            Unique.Add(Key); SampledKeys.Add(Key);
        }
    };
    Panel(Manifest.Root);
    for (const auto& I : Manifest.Children) Panel(I);
    for (const auto& Interior : Manifest.Interiors) for (const auto& P : Interior.Placements) Panel(P);
    // WP-P5 floor panel: the lifts' stop label masks (white glyphs in the door pads' font), drawn by the viewer.
    for (const auto& Interior : Manifest.Interiors)
        for (const FSCLiftRecord& Lift : Interior.Lifts)
            for (const FSCLiftStopLabel& Label : Lift.PanelStyle.Labels)
            {
                const FSCTextureKey Key{Label.Image, ESCTextureRole::Color};
                Unique.Add(Key); SampledKeys.Add(Key); LabelKeys.Add(Key);
            }
    Keys = Unique.Array();
    Keys.Sort([](const FSCTextureKey& A, const FSCTextureKey& B) { return A.Path == B.Path ? A.Role < B.Role : A.Path < B.Path; });
    SetCount = Sets.Num();
    DescribeSeconds = FPlatformTime::Seconds() - Start;
}

void FSCImportMaterials::Decode(const FSCPackageSource& Source, const FSCTextureCacheRequest* Cache)
{
    const double Start = FPlatformTime::Seconds();
    Decoded = FSCTextureImporter::DecodeAll(Source, Keys, FSCTextureLimits::FromHost(), Cache, {MeanKeys.Difference(SampledKeys), LabelKeys});
    for (const FSCDecodedTexture& Texture : Decoded) TextureStats.Cached += Texture.bFromCache;
    TextureStats.Requested = Keys.Num();
    TArray<FLinearColor> Mean; Mean.SetNum(Decoded.Num());
    TArray<bool> HasMean; HasMean.Init(false, Decoded.Num());
    ParallelFor(Decoded.Num(), [&](int32 I)
    {
        if (!MeanKeys.Contains(Decoded[I].Key)) return;
        HasMean[I] = FSCTextureImporter::MeanColor(Decoded[I], Mean[I]);
        if (!SampledKeys.Contains(Decoded[I].Key)) { Decoded[I].Mips.Empty(); Decoded[I].Dds.Empty(); } // mean only: never a texture
    });
    TMap<FSCTextureKey, FLinearColor> Means;
    for (int32 I = 0; I < Decoded.Num(); ++I) if (HasMean[I]) Means.Add(Decoded[I].Key, Mean[I]);
    for (FSet& Set : Sets)
    {
        for (FSCMaterialDesc& Desc : Set.Descs) FSCMaterialBuilder::ApplyTextureMeans(Desc, Means);
        for (auto& [Ordinal, Glow] : Set.EngineGlow) FSCMaterialBuilder::ApplyTextureMeans(Glow.Desc, Means);
    }
    TextureStats.DecodeSeconds = FPlatformTime::Seconds() - Start;
}

bool FSCImportMaterials::Instantiate(ASCVehicle* Vehicle, TArray<FString>& Warnings, double Deadline)
{
    check(IsInGameThread());
    Warnings.Append(MoveTemp(ProjectorWarnings));
    double Start = FPlatformTime::Seconds();
    auto OutOfTime = [Deadline, bFirst = true]() mutable { // one object at least in every call, however late it is
        const bool bStop = !bFirst && Deadline > 0 && FPlatformTime::Seconds() >= Deadline;
        bFirst = false;
        return bStop;
    };
    Owner = Vehicle;
    while (NextTexture < Decoded.Num())
    {
        if (OutOfTime())
        {
            TextureStats.CreateSeconds += FPlatformTime::Seconds() - Start;
            return false;
        }
        FSCDecodedTexture& D = Decoded[NextTexture++];
        if (!D.Error.IsEmpty())
        {
            ++TextureStats.Failed;
            Warnings.Add(D.Key.Role == ESCTextureRole::Lookup ? TEXT("HueLUT unavailable; hue shift disabled: ") + D.Error
                                                            : D.Key.Path + TEXT(": ") + D.Error);
            continue;
        }
        if (!SampledKeys.Contains(D.Key)) continue; // mean-only: resolved in Decode
        TextureStats.Bytes += D.UploadBytes();
        TextureStats.Reduced += D.SkipMips > 0;
        const FSCTextureKey Key = D.Key;
        if (UTexture2D* T = FSCTextureImporter::Create(MoveTemp(D), Vehicle))
        {
            Textures.Add(Key, T);
            Vehicle->Textures.Add(T);
            Vehicle->SourcePaths.Add(T, FString::Printf(TEXT("%s#%d"), *Key.Path, int32(Key.Role)));
            ++TextureStats.Created;
        }
    }
    if (!Decoded.IsEmpty()) TextureStats.CreateSeconds += FPlatformTime::Seconds() - Start;
    Decoded.Empty();
    NextTexture = 0;
    Start = FPlatformTime::Seconds();
    for (; NextSet < Sets.Num(); ++NextSet, NextDesc = 0)
        for (FSet& Set = Sets[NextSet]; NextDesc < Set.Descs.Num();)
        {
            if (OutOfTime())
            {
                MaterialSeconds += FPlatformTime::Seconds() - Start;
                return false;
            }
            const int32 I = NextDesc++;
            const FSCMaterialDesc& Desc = Set.Descs[I];
            for (const FString& W : Desc.Warnings) Warnings.Add(FString::Printf(TEXT("%s[%d] %s: %s"), *Set.Sidecar, I, *Desc.Name, *W));
            UMaterialInstanceDynamic* MID = FSCMaterialBuilder::Create(Desc, Textures, Vehicle, Warnings);
            Set.Instances.Add(MID);
            if (!MID) continue;
            BindSurface(MID, Set.FootSurfaces[I]);
            Vehicle->Materials.Add(MID); ++MaterialCount; ++MasterCounts.FindOrAdd(Desc.Master);
            if (FSet::FGlow* Glow = Set.EngineGlow.Find(I))
            {
                TArray<FString> Ignored; // reported for the base instance
                UMaterialInstanceDynamic* Lit = FSCMaterialBuilder::Create(Glow->Desc, Textures, Vehicle, Ignored);
                Glow->Instance = Lit;
                if (!Lit) continue;
                BindSurface(Lit, Set.FootSurfaces[I]);
                Vehicle->Materials.Add(Lit); ++MaterialCount;
                GlowInstances.Add(Lit); ++EngineGlowCount;
            }
        }
    MaterialSeconds += FPlatformTime::Seconds() - Start;
    return true;
}

int32 FSCImportMaterials::SetIndex(const FString& Sidecar, const FString& PaletteId) const
{
    const auto* Palettes = SetBySidecarAndPalette.Find(Sidecar);
    const int32* Index = Palettes ? Palettes->Find(PaletteId) : nullptr;
    return Index ? *Index : INDEX_NONE;
}

TConstArrayView<UMaterialInterface*> FSCImportMaterials::Projector(const FString& Sidecar) const
{
    const int32* Index = ProjectorSets.Find(Sidecar);
    return Index ? TConstArrayView<UMaterialInterface*>(Sets[*Index].Instances) : TConstArrayView<UMaterialInterface*>();
}

UMaterialInterface* FSCImportMaterials::Find(const FString& Sidecar, const FString& PaletteId, int32 Ordinal, const FString& MeshAsset,
    const FString& HostChannel, bool bCut)
{
    const int32 Index = SetIndex(Sidecar, PaletteId);
    if (Index == INDEX_NONE || !Sets[Index].Instances.IsValidIndex(Ordinal)) return nullptr;
    FSet* Set = &Sets[Index];
    if (const FSet::FGlow* Glow = Set->EngineGlow.Find(Ordinal); Glow && Glow->Instance && (Glow->Meshes.Contains(MeshAsset) || Glow->Meshes.Contains(FString()))) return Glow->Instance;
    FLinearColor Host;
    const bool bHost = Set->Descs[Ordinal].bHostTinted && FSCMaterialBuilder::PaletteColor(Set->Palette, HostChannel, Host);
    const bool bSolid = bCut && Set->Descs[Ordinal].Blend == ESCBlend::Masked;
    if (!(bHost || bSolid) || !Owner) return Set->Instances[Ordinal];
    const FString Variant = (bHost ? TEXT("__host_") + HostChannel : FString()) + (bSolid ? TEXT("__cut") : TEXT(""));
    if (UMaterialInterface** Existing = Set->Variants.Find({Ordinal, Variant})) return *Existing;
    FSCMaterialDesc Desc = Set->Descs[Ordinal];
    Desc.Name += Variant;
    if (bHost) Desc.Vectors.Add(TEXT("HostTint"), Host);
    if (bSolid) Desc.Blend = ESCBlend::Opaque;
    TArray<FString> Ignored; // texture warnings were reported for the base instance
    UMaterialInstanceDynamic* MID = FSCMaterialBuilder::Create(Desc, Textures, Owner, Ignored);
    if (MID) { BindSurface(MID, Set->FootSurfaces[Ordinal]); Owner->Materials.Add(MID); ++MaterialCount; }
    Set->Variants.Add({Ordinal, Variant}, MID);
    return MID ? MID : Set->Instances[Ordinal];
}

UMaterialInterface* FSCImportMaterials::FindScreen(const FString& Sidecar, const FString& PaletteId, int32 Ordinal, const FString& Image)
{
    const TTuple<FString, int32, FString> CacheKey(Sidecar, Ordinal, Image);
    if (UMaterialInterface** Existing = ScreenInstances.Find(CacheKey)) return *Existing;
    const int32 Index = SetIndex(Sidecar, PaletteId);
    const FSet* Set = Index != INDEX_NONE ? &Sets[Index] : nullptr;
    const FSCTextureKey Key{Image, ESCTextureRole::Color};
    if (!Set || !Set->Descs.IsValidIndex(Ordinal) || !Set->Descs[Ordinal].bLiveScreen || !Owner) return nullptr;
    UMaterialInstanceDynamic* MID = nullptr;
    if (Textures.FindRef(Key)) // a panel image that failed to decode leaves the screen dark (reported by Instantiate)
    {
        // The description does not depend on the palette (a screen routes no palette channel): one instance per image.
        FSCMaterialDesc Desc = Set->Descs[Ordinal];
        Desc.Name += TEXT("__") + FPaths::GetBaseFilename(Image);
        Desc.Textures.Add(FSCMaterialBuilder::ScreenImageParam, Key);
        Desc.Scalars.Add(TEXT("EmissiveStrength"), Desc.ScreenGlow); // the authored glow lights the bound image only
        TArray<FString> Ignored; // description warnings were reported for the base instance
        MID = FSCMaterialBuilder::Create(Desc, Textures, Owner, Ignored);
        if (MID) { BindSurface(MID, Set->FootSurfaces[Ordinal]); Owner->Materials.Add(MID); ++MaterialCount; }
    }
    ScreenInstances.Add(CacheKey, MID);
    return MID;
}

UMaterialInstanceDynamic* FSCImportMaterials::CreateScreen(const FString& Sidecar, const FString& PaletteId, int32 Ordinal, UTexture* Image)
{
    const int32 Index = SetIndex(Sidecar, PaletteId);
    const FSet* Set = Index != INDEX_NONE ? &Sets[Index] : nullptr;
    if (!Set || !Set->Descs.IsValidIndex(Ordinal) || !Set->Descs[Ordinal].bLiveScreen || !Owner) return nullptr;
    FSCMaterialDesc Desc = Set->Descs[Ordinal];
    Desc.Name += TEXT("__viewer");
    Desc.Scalars.Add(TEXT("EmissiveStrength"), Desc.ScreenGlow); // the authored glow lights the image (FindScreen's rule)
    TArray<FString> Ignored; // description warnings were reported for the base instance
    UMaterialInstanceDynamic* MID = FSCMaterialBuilder::Create(Desc, Textures, Owner, Ignored);
    if (!MID) return nullptr;
    BindSurface(MID, Set->FootSurfaces[Ordinal]);
    MID->SetTextureParameterValue(FSCMaterialBuilder::ScreenImageParam, Image);
    ++MaterialCount;
    return MID; // the caller owns it (an actor's own image: not in Owner->Materials, which retained imports share)
}

bool FSCImportMaterials::IsScreen(const FString& Sidecar, const FString& PaletteId, int32 Ordinal) const
{
    const int32 Index = SetIndex(Sidecar, PaletteId);
    const FSet* Set = Index != INDEX_NONE ? &Sets[Index] : nullptr;
    return Set && Set->Descs.IsValidIndex(Ordinal) && Set->Descs[Ordinal].bLiveScreen;
}

void FSCImportMaterials::BindSurface(UMaterialInstanceDynamic* Material, FName Surface)
{
    if (Surface.IsNone()) return;
    auto& Cached = FootSurfaces.FindOrAdd(Surface);
    if (!Cached.IsValid())
    {
        USCFootSurface* Value = NewObject<USCFootSurface>(Owner);
        Value->Surface = Surface;
        Cached = Value;
    }
    USCFootSurface::Bind(*Material, Cached.Get());
}

UMaterialInterface* FSCImportMaterials::SurfaceOnly(FName Surface)
{
    if (Surface.IsNone() || !Owner) return nullptr;
    auto& Cached = SurfaceMaterials.FindOrAdd(Surface);
    if (UMaterialInstanceDynamic* Existing = Cached.Get()) return Existing;
    auto* Material = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), Owner);
    BindSurface(Material, Surface);
    Owner->Materials.Add(Material);
    Cached = Material;
    return Material;
}

UMaterialInterface* FSCImportMaterials::Invisible()
{
    if (!InvisibleMaterial && Owner)
    {
        FSCMaterialDesc Desc; Desc.Name = TEXT("Invisible"); Desc.Master = ESCMaster::EmissiveUnlit; Desc.Blend = ESCBlend::Translucent;
        Desc.bHidden = true; Desc.Scalars.Add(TEXT("EmissiveStrength"), 0.f);
        TArray<FString> Ignored;
        if (UMaterialInstanceDynamic* MID = FSCMaterialBuilder::Create(Desc, Textures, Owner, Ignored)) { Owner->Materials.Add(MID); InvisibleMaterial = MID; }
    }
    return InvisibleMaterial;
}

FString FSCImportMaterials::HostChannel(const FSCMaterialSet* Set, const TArray<FString>& SourceNames, const TArray<int32>& SlotTriangles)
{
    static const TCHAR* Priority[] = {TEXT("primary"), TEXT("secondary"), TEXT("tertiary")};
    TMap<FString, int64> Weight;
    for (int32 Slot = 0; Slot < SlotTriangles.Num(); ++Slot)
        if (const FSCSubmaterial* Sub = SlotTriangles[Slot] > 0 ? Resolve(Set, SourceNames, Slot) : nullptr) // empty slots weigh nothing
        {
            const FString* Channel = SubmaterialChannels.Find(Sub);
            if (!Channel) Channel = &SubmaterialChannels.Add(Sub, FSCMaterialBuilder::HostChannel(*Sub));
            if (!Channel->IsEmpty()) Weight.FindOrAdd(*Channel) += SlotTriangles[Slot];
        }
    FString Best; int64 BestWeight = -1;
    for (const TCHAR* Channel : Priority) if (const int64* W = Weight.Find(Channel); W && *W > BestWeight) { Best = Channel; BestWeight = *W; }
    return Best;
}
