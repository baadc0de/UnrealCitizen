// FSCCargoFx: the tractor's and the box contacts' effects resolved from the data at run time (header: SCCargoFx.h).
#include "SCCargoFx.h"
#include "Cargo/SCCargoFxMapping.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformProcess.h"
#include "Serialization/JsonWriter.h"
#include "Cargo/SCCargoContainer.h"
#include "Cargo/SCCargoSubsystem.h"
#include "SCArchive.h"
#include "SCCargoState.h"
#include "SCFxNames.h"
#include "SCVehicle.h"
#include "SCVehicleInstances.h"
#include "SCViewerSubsystem.h"
#include "Components/BoxComponent.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NiagaraSystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "XmlFile.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCCargoFx, Log, All);

namespace
{
using FObj = TSharedPtr<FJsonObject>;
FObj ParseObject(const FString& Json)
{
    TSharedPtr<FJsonValue> V;
    return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), V) && V && V->Type == EJson::Object ? V->AsObject() : nullptr;
}
/** Depth-first: the first object whose `__type` (or `_Type_`) is Type. */
FObj FindType(const TSharedPtr<FJsonValue>& V, const FString& Type)
{
    if (!V) return nullptr;
    if (V->Type == EJson::Array)
    {
        for (const TSharedPtr<FJsonValue>& E : V->AsArray())
            if (FObj F = FindType(E, Type)) return F;
        return nullptr;
    }
    if (V->Type != EJson::Object) return nullptr;
    const FObj O = V->AsObject();
    FString T;
    if (!O->TryGetStringField(TEXT("__type"), T)) O->TryGetStringField(TEXT("_Type_"), T);
    if (T == Type) return O;
    for (const auto& Pair : O->Values)
        if (FObj F = FindType(Pair.Value, Type)) return F;
    return nullptr;
}
/** The record name of a ship or obstacle entity. */
FString EntityRecord(const FString& Entity)
{
    return Entity.Contains(TEXT(".")) ? Entity : TEXT("EntityClassDefinition.") + Entity;
}
/** A callback answer of the client, waited for on the game thread (a commandlet: its answers are posted there). */
FSCTextResult WaitForAnswer(TFunctionRef<void(TFunction<void(const FSCTextResult&)>)> Ask)
{
    const TSharedRef<TOptional<FSCTextResult>> Answer = MakeShared<TOptional<FSCTextResult>>();
    Ask([Answer](const FSCTextResult& R) { *Answer = R; });
    while (!Answer->IsSet())
    {
        FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
        FPlatformProcess::Sleep(0.005f);
    }
    return Answer->GetValue();
}
} // namespace

// ---------------------------------------------------------------------------------------------------- the mapping (WP-O1-4b-3b)

bool FSCCargoFxMapping::ParseCustomEffects(const FString& Xml, TMap<FString, TMap<FString, FString>>& Out)
{
    Out.Reset();
    FXmlFile File(Xml, EConstructMethod::ConstructFromBuffer);
    const FXmlNode* Root = File.IsValid() ? File.GetRootNode() : nullptr;
    const FXmlNode* Customs = Root ? Root->FindChildNode(TEXT("CustomEffects")) : nullptr;
    if (!Customs) return false;
    for (const FXmlNode* C : Customs->GetChildrenNodes())
    {
        TMap<FString, FString>& Groups = Out.FindOrAdd(C->GetAttribute(TEXT("name")).ToLower());
        for (const FXmlNode* G : C->GetChildrenNodes())
            if (G->GetTag() == TEXT("SurfaceTypeGroup")) Groups.Add(G->GetAttribute(TEXT("name")).ToLower(), G->GetAttribute(TEXT("fx")));
    }
    return true;
}
FString FSCCargoFxMapping::EntryFor(const TMap<FString, TMap<FString, FString>>& Custom, const FString& CustomName, const FString& Group)
{
    const TMap<FString, FString>* Groups = Custom.Find(CustomName.ToLower());
    if (!Groups) return FString();
    if (const FString* Fx = Groups->Find(Group.ToLower())) return *Fx;
    const FString* Default = Groups->Find(TEXT("default"));
    return Default ? *Default : FString();
}
FSCCargoFxMapping::FEffect FSCCargoFxMapping::ParseEntry(const FString& EntryJson)
{
    FEffect Out;
    const FObj O = ParseObject(EntryJson);
    const TArray<TSharedPtr<FJsonValue>>* Particles;
    if (O && O->TryGetArrayField(TEXT("particles"), Particles) && !Particles->IsEmpty())
        if (const FObj P = (*Particles)[0]->AsObject())
        {
            P->TryGetStringField(TEXT("reference"), Out.Reference);
            const TSharedPtr<FJsonObject>* Attributes;
            if (P->TryGetObjectField(TEXT("attributes"), Attributes))
            {
                FString S;
                if ((*Attributes)->TryGetStringField(TEXT("minscale"), S)) Out.MinScale = FCString::Atof(*S);
                if ((*Attributes)->TryGetStringField(TEXT("maxscale"), S)) Out.MaxScale = FCString::Atof(*S);
            }
        }
    Out.MaxScale = FMath::Max(Out.MinScale, Out.MaxScale);
    return Out;
}
FString FSCCargoFxMapping::ContactCustomEffect(const FString& RecordJson)
{
    TSharedPtr<FJsonValue> V;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RecordJson), V);
    FString CustomName;
    if (const FObj Params = FindType(V, TEXT("CollisionMFXEntityParams"))) Params->TryGetStringField(TEXT("customEffect"), CustomName);
    return CustomName;
}
FString FSCCargoFxMapping::ToJson() const
{
    auto Effect = [](const FEffect& E) {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("reference"), E.Reference);
        O->SetNumberField(TEXT("min_scale"), E.MinScale);
        O->SetNumberField(TEXT("max_scale"), E.MaxScale);
        return O;
    };
    const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>(), All = MakeShared<FJsonObject>();
    for (const auto& [Name, G] : Groups)
    {
        const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>(), Ships = MakeShared<FJsonObject>();
        O->SetObjectField(TEXT("hit"), Effect(G.Hit));
        for (const auto& [Entity, E] : G.Contacts) Ships->SetObjectField(Entity, Effect(E));
        O->SetObjectField(TEXT("contacts"), Ships);
        All->SetObjectField(Name, O);
    }
    Root->SetObjectField(TEXT("groups"), All);
    FString Out;
    FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Out));
    return Out;
}
bool FSCCargoFxMapping::Parse(const FString& Json, FSCCargoFxMapping& Out)
{
    Out = FSCCargoFxMapping();
    const FObj Root = ParseObject(Json);
    const TSharedPtr<FJsonObject>* All = nullptr;
    if (!Root || !Root->TryGetObjectField(TEXT("groups"), All)) return false;
    auto Effect = [](const FObj& O, FEffect& E) {
        if (!O) return;
        O->TryGetStringField(TEXT("reference"), E.Reference);
        double Min = 1, Max = 1;
        O->TryGetNumberField(TEXT("min_scale"), Min);
        O->TryGetNumberField(TEXT("max_scale"), Max);
        E.MinScale = float(Min);
        E.MaxScale = float(Max);
    };
    for (const auto& [Name, Value] : (*All)->Values)
    {
        if (!Value || Value->Type != EJson::Object) return false;
        FGroup& G = Out.Groups.Add(FString(Name));
        const FObj O = Value->AsObject();
        const TSharedPtr<FJsonObject>* Hit = nullptr;
        if (O->TryGetObjectField(TEXT("hit"), Hit)) Effect(*Hit, G.Hit);
        const TSharedPtr<FJsonObject>* Ships = nullptr;
        if (O->TryGetObjectField(TEXT("contacts"), Ships))
            for (const auto& [Entity, E] : (*Ships)->Values)
                if (E && E->Type == EJson::Object) Effect(E->AsObject(), G.Contacts.Add(FString(Entity)));
    }
    return true;
}
bool FSCCargoFxMapping::Resolve(ISCArchive& Client, const FSCCargoDroneDefinition& Drone, const TArray<FString>& Entities, const TArray<FString>& BoxGroups,
                                FSCCargoFxMapping& Out, FString& Error)
{
    Out = FSCCargoFxMapping();
    const FSCTextResult Xml = WaitForAnswer([&](TFunction<void(const FSCTextResult&)> Done) {
        Client.P4kReadXml(TEXT("Data/Libs/MaterialEffects/MaterialEffects.xml"), MoveTemp(Done));
    });
    TMap<FString, TMap<FString, FString>> Custom;
    if (!Xml.bOK || !ParseCustomEffects(Xml.Json, Custom))
    {
        Error = TEXT("MaterialEffects.xml: ") + (Xml.bOK ? FString(TEXT("no CustomEffects")) : Xml.Error.ToString());
        return false;
    }
    // A read that fails is an error, not "no effect": kept as none, a prepared run would never look again.
    TMap<FString, FEffect> Entries; // each read once
    auto Resolved = [&](const FString& CustomName, const FString& Group, FEffect& Effect) {
        const FString Entry = CustomName.IsEmpty() ? FString() : EntryFor(Custom, CustomName, Group);
        if (Entry.IsEmpty()) return true; // the data names none for this surface group
        if (const FEffect* Known = Entries.Find(Entry)) { Effect = *Known; return true; }
        const FSCTextResult R = WaitForAnswer([&](TFunction<void(const FSCTextResult&)> Done) { Client.MaterialEffect(Entry, MoveTemp(Done)); });
        if (!R.bOK)
        {
            Error = FString::Printf(TEXT("the FXLib entry %s (%s): %s"), *Entry, *CustomName, *R.Error.ToString());
            return false;
        }
        Effect = Entries.Add(Entry, ParseEntry(R.Json));
        return true;
    };
    for (const FString& Group : BoxGroups)
        if (!Resolved(Drone.HitEffectName, Group, Out.Groups.FindOrAdd(Group).Hit)) return false;
    TSet<FString> Seen;
    for (const FString& Entity : Entities)
    {
        bool bSeen = false;
        if (Entity.IsEmpty() || (Seen.Add(Entity, &bSeen), bSeen)) continue;
        UE::Tasks::TTask<FSCTextResult> Record = Client.DataCoreRecord(EntityRecord(Entity));
        Record.Wait();
        if (!Record.GetResult().bOK)
        {
            Error = FString::Printf(TEXT("the record of %s: %s"), *Entity, *Record.GetResult().Error.ToString());
            return false;
        }
        const FString CustomName = ContactCustomEffect(Record.GetResult().Json);
        for (auto& [Group, G] : Out.Groups)
            if (!Resolved(CustomName, Group, G.Contacts.Add(Entity))) return false;
    }
    return true;
}

const FSCCargoFx::FRuntime& FSCCargoFx::Runtime()
{
    static const FRuntime R = [] {
        FRuntime Out;
        const FString File = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("FX"), TEXT("effects.json"));
        FString Text;
        const FObj Root = FFileHelper::LoadFileToString(Text, *File) ? ParseObject(Text) : nullptr;
        const TSharedPtr<FJsonObject>* Run = nullptr;
        if (Root && Root->TryGetObjectField(TEXT("runtime"), Run))
        {
            (*Run)->TryGetNumberField(TEXT("contact_min_speed_cm_s"), Out.ContactMinSpeedCmS);
            (*Run)->TryGetNumberField(TEXT("contact_full_speed_cm_s"), Out.ContactFullSpeedCmS);
            (*Run)->TryGetNumberField(TEXT("contact_min_interval_s"), Out.ContactMinIntervalS);
            Out.bLoaded = true;
        }
        UE_LOG(LogSCCargoFx, Display, TEXT("CARGO_FX runtime=%s contact_min_cm_s=%.0f full_cm_s=%.0f interval_s=%.2f"), Out.bLoaded ? *File : TEXT("(none)"),
               Out.ContactMinSpeedCmS, Out.ContactFullSpeedCmS, Out.ContactMinIntervalS);
        return Out;
    }();
    return R;
}

UNiagaraSystem* FSCCargoFx::Load(const FString& Reference, const TCHAR* What)
{
    if (Reference.IsEmpty()) return nullptr;
    const FString Path = SCFxNames::SystemPathForReference(Reference);
    UNiagaraSystem* System = Path.IsEmpty() ? nullptr : LoadObject<UNiagaraSystem>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
    static TSet<FString> Logged;
    if (!Logged.Contains(Reference))
    {
        Logged.Add(Reference);
        if (System)
        {
            UE_LOG(LogSCCargoFx, Display, TEXT("CARGO_FX %s %s -> %s"), What, *Reference, *Path);
        }
        else
        {
            UE_LOG(LogSCCargoFx, Warning, TEXT("CARGO_FX %s %s: no system %s (run -run=SCFxBuild with it in Config/FX/effects.json)"), What, *Reference,
                   Path.IsEmpty() ? TEXT("(not an effect reference)") : *Path);
        }
    }
    return System;
}

void FSCCargoFx::Start(const TSharedPtr<ISCArchive, ESPMode::ThreadSafe>& InClient, const FSCCargoDroneDefinition& Drone)
{
    const FString Key = Drone.BeamEffect + Drone.MuzzleEffect + Drone.HitEffectName;
    if (Key == StartedFor && !Key.IsEmpty()) return;
    StartedFor = Key;
    Client = InClient;
    HitName = Drone.HitEffectName;
    StrengthValues = Drone.Strengths;
    if (Drone.BeamEffect.IsEmpty())
    {
        Why = Client ? TEXT("the tractor record names no beam effect") : TEXT("no archive (FFI): the effects come from the tractor record");
        UE_LOG(LogSCCargoFx, Display, TEXT("CARGO_FX tractor effects unavailable: %s"), *Why);
        return;
    }
    BeamSystem.Reset(Load(Drone.BeamEffect, TEXT("beam")));
    MuzzleSystem.Reset(Load(Drone.MuzzleEffect, TEXT("muzzle")));
    Why = BeamSystem ? FString() : TEXT("the beam system is not built");
    UE_LOG(LogSCCargoFx, Display, TEXT("CARGO_FX tractor beam=%s muzzle=%s hit=%s strengths stable=%.2f unstable=%.2f no_target=%.2f impact=%.2f/%.2f blend=%.2f"),
           *Drone.BeamEffect, *Drone.MuzzleEffect, *Drone.HitEffectName, StrengthValues.Stable, StrengthValues.Unstable, StrengthValues.NoTarget,
           StrengthValues.ImpactControlling, StrengthValues.ImpactInvalid, StrengthValues.BlendCoeff);
}

void FSCCargoFx::StartPrepared(const TSharedPtr<ISCArchive, ESPMode::ThreadSafe>& InClient, const FSCCargoDroneDefinition& Drone,
                               const FSCCargoFxMapping& Mapping)
{
    // The beam and the muzzle as Start sets them (the tractor record's references), the hits and the contacts from the
    // mapping; nothing is asked of the archive. What the mapping does not cover asks it later (Hit, Contact), when it is open.
    Start(InClient, Drone);
    auto Played = [](const FSCCargoFxMapping::FEffect& E, const TCHAR* What) {
        FPlayed P;
        P.System.Reset(Load(E.Reference, What));
        P.MinScale = E.MinScale;
        P.MaxScale = E.MaxScale;
        return P;
    };
    for (const auto& [Group, G] : Mapping.Groups)
    {
        Hits.Add(Group, Played(G.Hit, TEXT("hit")));
        for (const auto& [Entity, E] : G.Contacts) Contacts.Add(TPair<FString, FString>(Entity, Group), Played(E, TEXT("contact")));
        UE_LOG(LogSCCargoFx, Display, TEXT("CARGO_FX source=prepared surface=%s hit=%s contacts=%d"), *Group,
               G.Hit.Reference.IsEmpty() ? TEXT("none") : *G.Hit.Reference, G.Contacts.Num());
    }
}

void FSCCargoFx::Expect(const FString& ShipEntity)
{
    if (!Client || ShipEntity.IsEmpty()) return;
    WithMaterialEffects([] {});
    WithShipEffect(ShipEntity, [](FSCCargoFx&, const FString&) {});
}

void FSCCargoFx::Want(const FString& ShipEntity, const FString& Group)
{
    Hit(Group);
    float MinScale, MaxScale;
    Contact(ShipEntity, Group, MinScale, MaxScale);
}

bool FSCCargoFx::IsPending(const FString& ShipEntity, const FString& Group) const
{
    const FPlayed* OnBox = Hits.Find(Group);
    const FPlayed* OnShip = Contacts.Find(TPair<FString, FString>(ShipEntity, Group));
    return (OnBox && OnBox->bPending) || (OnShip && OnShip->bPending);
}

UNiagaraSystem* FSCCargoFx::Hit(const FString& Group)
{
    if (HitName.IsEmpty() || Group.IsEmpty()) return nullptr;
    // Known first: a prepared mapping answers without the archive.
    if (const FPlayed* Known = Hits.Find(Group)) return Known->System.Get();
    if (!Client) return nullptr;
    Hits.Add(Group).bPending = true;
    ResolvePlayed(HitName, Group, TEXT("hit"), [Group](FSCCargoFx& Self, FPlayed&& P) { Self.Hits.Add(Group, MoveTemp(P)); });
    return nullptr;
}

UNiagaraSystem* FSCCargoFx::Contact(const FString& ShipEntity, const FString& Group, float& OutMinScale, float& OutMaxScale)
{
    if (ShipEntity.IsEmpty() || Group.IsEmpty()) return nullptr;
    const TPair<FString, FString> Key(ShipEntity, Group);
    if (const FPlayed* Known = Contacts.Find(Key))
    {
        OutMinScale = Known->MinScale;
        OutMaxScale = Known->MaxScale;
        return Known->System.Get();
    }
    if (!Client) return nullptr;
    Contacts.Add(Key).bPending = true;
    WithShipEffect(ShipEntity, [Key](FSCCargoFx& Self, const FString& CustomName) {
        if (CustomName.IsEmpty())
        {
            Self.Contacts.Add(Key, FPlayed()); // the ship plays none
            return;
        }
        Self.ResolvePlayed(CustomName, Key.Value, *(TEXT("contact ship=") + Key.Key), [Key](FSCCargoFx& S, FPlayed&& P) { S.Contacts.Add(Key, MoveTemp(P)); });
    });
    return nullptr;
}

void FSCCargoFx::WithShipEffect(const FString& ShipEntity, TFunction<void(FSCCargoFx&, const FString&)> Then)
{
    FShipEffect& Ship = Ships.FindOrAdd(ShipEntity);
    if (Ship.bKnown)
    {
        const FString CustomName = Ship.CustomName;
        Then(*this, CustomName);
        return;
    }
    Ship.Waiting.Add(MoveTemp(Then));
    if (Ship.Waiting.Num() > 1) return; // its record is being read
    TWeakPtr<FSCCargoFx> Weak = AsShared();
    Client->DataCoreRecord(EntityRecord(ShipEntity), [Weak, ShipEntity](const FSCTextResult& R) {
        TSharedPtr<FSCCargoFx> Self = Weak.Pin();
        if (!Self) return;
        const FString CustomName = R.bOK ? FSCCargoFxMapping::ContactCustomEffect(R.Json) : FString();
        if (CustomName.IsEmpty())
            UE_LOG(LogSCCargoFx, Display, TEXT("CARGO_FX contact ship=%s: no CollisionMFXEntityParams.customEffect (%s)"), *ShipEntity, R.bOK ? TEXT("record") : *R.Error.ToString());
        FShipEffect& Known = Self->Ships.FindOrAdd(ShipEntity);
        Known.bKnown = true;
        Known.CustomName = CustomName;
        const TArray<TFunction<void(FSCCargoFx&, const FString&)>> Run = MoveTemp(Known.Waiting);
        for (const TFunction<void(FSCCargoFx&, const FString&)>& F : Run) F(*Self, CustomName);
    });
}

void FSCCargoFx::ResolvePlayed(const FString& CustomName, const FString& Group, const TCHAR* What, TFunction<void(FSCCargoFx&, FPlayed&&)> Done)
{
    TWeakPtr<FSCCargoFx> Weak = AsShared();
    WithMaterialEffects([Weak, CustomName, Group, What = FString(What), Done = MoveTemp(Done)] {
        TSharedPtr<FSCCargoFx> Self = Weak.Pin();
        if (!Self) return;
        const FString Entry = FSCCargoFxMapping::EntryFor(Self->Custom, CustomName, Group);
        if (Entry.IsEmpty())
        {
            UE_LOG(LogSCCargoFx, Display, TEXT("CARGO_FX %s custom=%s: no entry for surface group %s"), *What, *CustomName, *Group);
            Done(*Self, FPlayed());
            return;
        }
        Self->Client->MaterialEffect(Entry, [Weak, CustomName, Group, What, Entry, Done](const FSCTextResult& R) {
            TSharedPtr<FSCCargoFx> S = Weak.Pin();
            if (!S) return;
            if (!R.bOK) UE_LOG(LogSCCargoFx, Warning, TEXT("CARGO_FX entry %s: %s"), *Entry, *R.Error.ToString());
            const FSCCargoFxMapping::FEffect E = R.bOK ? FSCCargoFxMapping::ParseEntry(R.Json) : FSCCargoFxMapping::FEffect();
            FPlayed P;
            P.System.Reset(Load(E.Reference, *What));
            P.MinScale = E.MinScale;
            P.MaxScale = E.MaxScale;
            UE_LOG(LogSCCargoFx, Display, TEXT("CARGO_FX %s custom=%s surface=%s entry=%s particle=%s scale=%.2f..%.2f"), *What, *CustomName, *Group, *Entry,
                   E.Reference.IsEmpty() ? TEXT("none") : *E.Reference, E.MinScale, E.MaxScale);
            Done(*S, MoveTemp(P));
        });
    });
}

void FSCCargoFx::WithMaterialEffects(TFunction<void()> Then)
{
    if (Xml == EXml::Ready || Xml == EXml::Failed) { Then(); return; }
    AfterXml.Add(MoveTemp(Then));
    if (Xml == EXml::Loading) return;
    Xml = EXml::Loading;
    TWeakPtr<FSCCargoFx> Weak = AsShared();
    Client->P4kReadXml(TEXT("Data/Libs/MaterialEffects/MaterialEffects.xml"), [Weak](const FSCTextResult& R) {
        TSharedPtr<FSCCargoFx> Self = Weak.Pin();
        if (!Self) return;
        const bool bCustoms = R.bOK && FSCCargoFxMapping::ParseCustomEffects(R.Json, Self->Custom);
        Self->Xml = bCustoms ? EXml::Ready : EXml::Failed;
        if (!R.bOK)
        {
            UE_LOG(LogSCCargoFx, Warning, TEXT("CARGO_FX MaterialEffects.xml: %s"), *R.Error.ToString());
        }
        else
        {
            UE_LOG(LogSCCargoFx, Display, TEXT("CARGO_FX MaterialEffects.xml custom_effects=%d%s"), Self->Custom.Num(), bCustoms ? TEXT("") : TEXT(" (no CustomEffects)"));
        }
        TArray<TFunction<void()>> Run = MoveTemp(Self->AfterXml);
        for (TFunction<void()>& F : Run) F();
    });
}

// ---------------------------------------------------------------------------------------------------- subsystem hooks

void FSCCargoState::WantBoxEffects()
{
    if (!Fx || FxPackages == Library.ReadyCount()) return;
    FxPackages = Library.ReadyCount();
    for (const FString& Entity : Library.Entities())
        if (const FSCCargoBoxLibrary::FEntry* E = Library.Find(Entity); E && E->State == FSCCargoBoxLibrary::EState::Ready)
            Fx->Want(Scenario.Ship, E->Occupancy.SurfaceGroup);
    for (const auto& [Id, Box] : Boxes) Fx->Want(Scenario.Ship, Box.Occupancy.SurfaceGroup); // one whose package is gone since
}

bool FSCCargoState::AwaitsBoxEffects(const FString& SurfaceGroup)
{
    if (!Fx) return Scenario.IsSet(); // they start once its tractor record is read and the archive has opened, or neither can
    Fx->Want(Scenario.Ship, SurfaceGroup);
    return Fx->IsPending(Scenario.Ship, SurfaceGroup);
}

FSCCargoFx* USCCargoSubsystem::GetFx() const
{
    return State ? State->Fx.Get() : nullptr;
}

void USCCargoSubsystem::OnBoxContact(ASCCargoContainer* Box, AActor* Other, const FHitResult& Hit, const FVector& NormalImpulse)
{
    FSCCargoFx* Fx = GetFx();
    const ASCVehicle* Ship = Cast<ASCVehicle>(Other);
    USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(GetWorld());
    if (!Fx || !Box || !Box->Body || !Ship || !Viewer) return;
    const FSCCargoFx::FRuntime& Run = FSCCargoFx::Runtime();
    // The speed change along the contact normal (NormalImpulse is kg cm/s), and one effect per box per interval.
    const double Mass = FMath::Max<double>(Box->Body->GetMass(), 1e-3);
    const double Dv = NormalImpulse.Size() / Mass;
    if (!Run.bLoaded || Dv < Run.ContactMinSpeedCmS) return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (const double* Last = State->ContactAt.Find(Box->BoxId); Last && Now - *Last < Run.ContactMinIntervalS) return;
    // A ship of the set (the loaded one or an instance; scenario obstacles too): the hangar, other boxes and the
    // drones are not (the data plays no particles for a box on the hangar floor or on another box).
    const int32 Instance = Viewer->GetVehicleInstanceId(Ship);
    if (Instance == INDEX_NONE) return;
    FString Entity = Instance == 0 ? Viewer->GetLoadedEntity() : FString();
    for (const FSCVehicleInstanceInfo& I : Viewer->GetVehicleInstances())
        if (I.Id == Instance) Entity = I.Entity;
    float MinScale = 1, MaxScale = 1;
    const FString& Surface = State->SurfaceOf(Box->BoxId);
    UNiagaraSystem* System = Fx->Contact(Entity, Surface, MinScale, MaxScale);
    if (!System) return;
    State->ContactAt.Add(Box->BoxId, Now);
    // The entry's scale range over the contact's speed change (threshold .. full); the data gives no rule between.
    const double Full = FMath::Max(Run.ContactFullSpeedCmS, Run.ContactMinSpeedCmS + 1.0);
    const float Scale = FMath::Lerp(MinScale, MaxScale, float(FMath::Clamp((Dv - Run.ContactMinSpeedCmS) / (Full - Run.ContactMinSpeedCmS), 0.0, 1.0)));
    // The effect's +X is the emit axis: out of the ship's surface, towards the box.
    const FVector Normal = (Hit.ImpactNormal.IsNearlyZero() ? -NormalImpulse : FVector(Hit.ImpactNormal)).GetSafeNormal();
    const FVector Out = FVector::DotProduct(Normal, Box->GetActorLocation() - Hit.ImpactPoint) >= 0 ? Normal : -Normal;
    // The scale: the component's (positions and speeds of local-space emitters and, in the built systems, sprite sizes).
    if (UNiagaraComponent* C = UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(), System, Hit.ImpactPoint, Out.Rotation(), FVector(Scale), true, false, ENCPoolMethod::AutoRelease))
        C->Activate(true);
    UE_LOG(LogSCCargoFx, Display, TEXT("CARGO_FX_CONTACT box=%d surface=%s ship=%s at=%s dv_cm_s=%.0f scale=%.2f"), Box->BoxId, *Surface, *Entity, *Hit.ImpactPoint.ToCompactString(), Dv, Scale);
}
