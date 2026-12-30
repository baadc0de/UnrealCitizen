// Per-vehicle engine glow (ASCVehicle::SetEngineGlow, thruster preview, paint re-apply): iterates the vehicle's saved
// EngineGlowSlots and installs per-vehicle dynamic material instances so painted, prepared (constant-material) and
// copied (retained-asset) ships each drive their own glow alone.
#include "SCVehicle.h"
#include "SCFootSurface.h"
#include "SCMaterialBuilder.h"
#include "SCStarEngine.h"
#include "Components/MeshComponent.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInstanceEngineData.h"
#include "Materials/MaterialInterface.h"

namespace
{
const FName EmissiveStrengthParam(TEXT("EmissiveStrength"));

UMaterialInterface* GetSlotMaterial(const UMeshComponent* C, int32 Slot)
{
    if (!C || Slot < 0) return nullptr;
    if (UMaterialInterface* Material = C->GetMaterial(Slot)) return Material;
    return C->OverrideMaterials.IsValidIndex(Slot) ? C->OverrideMaterials[Slot].Get() : nullptr;
}

/** Per-vehicle dynamic copy of Source: clones a dynamic instance's parent and overrides (UE refuses a dynamic instance as
 *  a parent), or wraps a constant / base material directly so all cooked parameters are inherited. */
UMaterialInstanceDynamic* CreateVehicleGlowInstance(UMaterialInterface* Source, ASCVehicle* Owner)
{
    if (!Source) return nullptr;
    UMaterialInstanceDynamic* MID = nullptr;
    if (UMaterialInstanceDynamic* SourceMID = Cast<UMaterialInstanceDynamic>(Source))
    {
        if (!SourceMID->Parent) return nullptr;
        MID = UMaterialInstanceDynamic::Create(SourceMID->Parent.Get(), Owner);
        if (MID)
        {
            MID->CopyParameterOverrides(SourceMID);
            if (SourceMID->bOverridePhysMaterial)
                if (auto* Surface = Cast<USCFootSurface>(SourceMID->GetPartial<FMaterialInstanceEngineProperties>().PhysMaterial.Get()))
                    USCFootSurface::Bind(*MID, Surface);
        }
    }
    else MID = UMaterialInstanceDynamic::Create(Source, Owner);
    if (MID) MID->SetFlags(RF_Transient);
    return MID;
}
} // namespace

void ASCVehicle::RecordEngineGlowSlot(UMeshComponent* Component, int32 Slot, int32 Thruster)
{
    if (!Component || Slot < 0) return;
    for (FSCEngineGlowSlot& Entry : EngineGlowSlots)
        if (Entry.Component.Get() == Component && Entry.Slot == Slot)
        {
            if (Thruster != INDEX_NONE) Entry.Thruster = Thruster;
            return;
        }
    FSCEngineGlowSlot& Entry = EngineGlowSlots.AddDefaulted_GetRef();
    Entry.Component = Component;
    Entry.Slot = Slot;
    Entry.Thruster = Thruster;
}

void ASCVehicle::ApplyEngineGlowValues(TFunctionRef<float(int32)> EmissiveFor, bool bLog, float ControlStrength)
{
    if (EngineGlowSlots.IsEmpty()) return;
    TSet<const UMaterialInstanceDynamic*> OwnedSet;
    for (const TObjectPtr<UMaterialInstanceDynamic>& MID : OwnedEngineGlowMaterials)
        if (MID) OwnedSet.Add(MID.Get());

    // One per-vehicle instance per (source material, thruster index): slots of the same thruster sharing a material keep
    // sharing one instance, while different thrusters stay independent and non-glow slots / other copies stay untouched.
    TMap<TPair<UMaterialInterface*, int32>, UMaterialInstanceDynamic*> Created;
    TArray<TObjectPtr<UMaterialInstanceDynamic>> LiveOwned;
    TSet<const UMaterialInstanceDynamic*> Updated;
    for (const FSCEngineGlowSlot& Entry : EngineGlowSlots)
    {
        UMeshComponent* C = Entry.Component.Get();
        UMaterialInterface* Current = GetSlotMaterial(C, Entry.Slot);
        if (!Current) continue;
        UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Current);
        if (!MID || !OwnedSet.Contains(MID))
        {
            UMaterialInstanceDynamic*& Own = Created.FindOrAdd({Current, Entry.Thruster});
            if (!Own) Own = CreateVehicleGlowInstance(Current, this);
            if (!Own) continue;
            MID = Own;
            C->SetMaterial(Entry.Slot, MID);
        }
        const float Value = EmissiveFor(Entry.Thruster);
        if (Updated.Contains(MID)) continue;
        Updated.Add(MID);
        LiveOwned.Add(MID);
        MID->SetScalarParameterValue(EmissiveStrengthParam, Value);
        if (bLog)
        {
            float ReadBack = -1.f;
            MID->GetScalarParameterValue(FHashedMaterialParameterInfo(EmissiveStrengthParam), ReadBack);
            UE_LOG(LogTemp, Display, TEXT("ENGINE_GLOW control=%g emissive=%g instance=%s parent=%s readback=%g"), ControlStrength, Value,
                   *MID->GetName(), MID->Parent ? *MID->Parent->GetName() : TEXT("none"), ReadBack);
        }
    }
    OwnedEngineGlowMaterials = MoveTemp(LiveOwned);
}

void ASCVehicle::SetEngineGlow(float Strength)
{
    const float Value = FSCMaterialBuilder::EngineGlowToEmissive(Manifest.EngineGlow, Strength);
    EngineGlowOverride = Value;
    ApplyEngineGlowValues([Value](int32) { return Value; }, true, Strength);
}

void ASCVehicle::ApplyThrusterPreviewGlow(ESCThrusterPreviewMode Mode)
{
    const bool bOff = Mode == ESCThrusterPreviewMode::Off;
    const bool bMinimum = Mode == ESCThrusterPreviewMode::Minimum;
    const FSCEngineGlow& Glow = Manifest.EngineGlow;
    const float DefaultGlow = bOff ? 0.f : FSCMaterialBuilder::EngineGlowToEmissive(Glow, bMinimum ? Glow.MinStrength : Glow.DefaultStrength);
    ApplyEngineGlowValues([&](int32 ThrusterIndex) {
        if (bOff || !Thrusters.IsValidIndex(ThrusterIndex) || !Thrusters[ThrusterIndex].bHasGlow) return DefaultGlow;
        const FSCThrusterBinding& Thruster = Thrusters[ThrusterIndex];
        const bool bIdle = bMinimum || Thruster.bManeuvering;
        const bool bBoost = !bIdle && Mode == ESCThrusterPreviewMode::Boosted &&
            Thruster.Emitters.ContainsByPredicate([](const FSCThrusterEmitter& Emitter) { return Emitter.Source.bBoost; });
        const float Driver = float(bIdle ? Thruster.Glow.X : (bBoost ? Thruster.Glow.Z : Thruster.Glow.Y));
        return float(Driver * FSCStarEngine::Get().SceneUnitNits);
    });
}

void ASCVehicle::ReapplyEngineGlow()
{
    if (EngineGlowOverride.IsSet())
    {
        const float Value = *EngineGlowOverride;
        ApplyEngineGlowValues([Value](int32) { return Value; });
    }
    else if (bThrusterPreviewActive) ApplyThrusterPreviewGlow(ThrusterPreview);
}
