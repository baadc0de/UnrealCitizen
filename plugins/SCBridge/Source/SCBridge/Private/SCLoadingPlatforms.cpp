// WP-P5-3: the loading platforms of a hangar (SCLoadingPlatform.h): the order of their doors, their light group, and the
// console commands of the route viewer/scripts/rpc/hangar-platforms.ps1.
#include "SCLoadingPlatform.h"
#include "SCFirstPersonCharacter.h"
#include "SCRigComponent.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Components/CapsuleComponent.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCPlatform, Log, All);

FSCPlatformStep FSCPlatformStep::Next(bool bOpen, ESCPlatformPartState LoadingGate, ESCPlatformPartState Platform, ESCPlatformPartState FrontGate)
{
    using EState = ESCPlatformPartState;
    // Done: the part is where it has to be.
    auto Need = [](ESCPlatformPart Part, EState State, bool bWant) -> FSCPlatformStep {
        if (State == EState::Absent || State == (bWant ? EState::Open : EState::Closed)) return {};
        return {State == (bWant ? EState::Opening : EState::Closing) ? EKind::Wait : EKind::Move, Part, bWant};
    };
    const bool bThere = Platform == (bOpen ? EState::Open : EState::Closed);
    const FSCPlatformStep Front = Need(ESCPlatformPart::FrontGate, FrontGate, bThere && bOpen);
    const FSCPlatformStep Loading = Need(ESCPlatformPart::LoadingGate, LoadingGate, !bThere || bOpen);
    const FSCPlatformStep& First = bThere && bOpen ? Loading : Front;
    const FSCPlatformStep& Second = bThere && bOpen ? Front : Loading;
    if (First.Kind != EKind::Done) return First;
    if (Second.Kind != EKind::Done) return Second;
    return Need(ESCPlatformPart::Platform, Platform, bOpen);
}

namespace
{
USCRigComponent* RigOf(const FSCLoadingPlatform& L, ESCPlatformPart Part)
{
    return Part == ESCPlatformPart::Platform ? L.Platform : Part == ESCPlatformPart::LoadingGate ? L.LoadingGate : L.FrontGate;
}
const TCHAR* NameOf(ESCPlatformPart Part)
{
    return Part == ESCPlatformPart::Platform ? TEXT("platform") : Part == ESCPlatformPart::LoadingGate ? TEXT("loading_gate") : TEXT("front_gate");
}
}

int32 ASCVehicle::LoadingPlatformOf(int32 Door) const
{
    if (LoadingPlatforms.IsEmpty() || !Doors.IsValidIndex(Door) || !Doors[Door].Rig) return INDEX_NONE;
    const USCRigComponent* Rig = Doors[Door].Rig;
    return LoadingPlatforms.IndexOfByPredicate([Rig](const FSCLoadingPlatform& L) { return L.Platform == Rig || L.LoadingGate == Rig || L.FrontGate == Rig; });
}

int32 ASCVehicle::OrderedDoor(int32 Door) const
{
    const int32 Platform = LoadingPlatformOf(Door);
    const int32 Carrier = Platform == INDEX_NONE ? INDEX_NONE : DoorForRig(LoadingPlatforms[Platform].Platform);
    return Carrier == INDEX_NONE ? Door : Carrier;
}

TArray<int32, TInlineAllocator<4>> ASCVehicle::DoorsTogether(int32 Door) const
{
    TArray<int32, TInlineAllocator<4>> Out = {Door};
    if (const int32 Platform = LoadingPlatformOf(Door); Platform != INDEX_NONE)
        for (const ESCPlatformPart Part : {ESCPlatformPart::Platform, ESCPlatformPart::LoadingGate, ESCPlatformPart::FrontGate})
            if (const int32 Other = DoorForRig(RigOf(LoadingPlatforms[Platform], Part)); Other != INDEX_NONE) Out.AddUnique(Other);
    return Out;
}

bool ASCVehicle::IsLiftControlled(int32 Door) const
{
    return DoorsTogether(Door).ContainsByPredicate([&](int32 D) { return Doors.IsValidIndex(D) && IsLiftDriven(Doors[D].Rig.Get()); });
}

bool ASCVehicle::IsAnyDoorwayOccupied(int32 Door) const
{
    return DoorsTogether(Door).ContainsByPredicate([&](int32 D) { return DoorwayOccupied(D); });
}

FSCPlatformStep ASCVehicle::NextPlatformStep(const FSCLoadingPlatform& L, bool bOpen) const
{
    auto State = [&](ESCPlatformPart Part) {
        const int32 Door = DoorForRig(RigOf(L, Part));
        if (Door == INDEX_NONE) return ESCPlatformPartState::Absent;
        if (!IsDoorStateKnown(Door)) return ESCPlatformPartState::Between;
        const bool bMoves = DoorMotions.ContainsByPredicate([Door](const FDoorMotion& M) { return M.Door == Door; });
        return IsDoorRecordedOpen(Door) ? (bMoves ? ESCPlatformPartState::Opening : ESCPlatformPartState::Open)
                                        : (bMoves ? ESCPlatformPartState::Closing : ESCPlatformPartState::Closed);
    };
    return FSCPlatformStep::Next(bOpen, State(ESCPlatformPart::LoadingGate), State(ESCPlatformPart::Platform), State(ESCPlatformPart::FrontGate));
}

bool ASCVehicle::IsDoorOrderMet(int32 Door, bool bOpen) const
{
    const int32 Platform = LoadingPlatformOf(Door);
    if (Platform == INDEX_NONE) return IsDoorStateKnown(Door) && IsDoorOpen(Door) == bOpen;
    const FSCLoadingPlatform& L = LoadingPlatforms[Platform];
    return IsPlatformOrdered(L) ? L.bOpen == bOpen : NextPlatformStep(L, bOpen).Kind == FSCPlatformStep::EKind::Done;
}

bool ASCVehicle::IsPlatformOrdered(const FSCLoadingPlatform& L) const { return L.bMoving && (!L.Serial || Grants(L.Serial)); }

void ASCVehicle::SetPlatformLight(const FSCLoadingPlatform& L, const FString& LightState)
{
    if (!LightGroups.IsValidIndex(L.LightGroup) || LightState.IsEmpty() || LightGroups[L.LightGroup].LightState == LightState) return;
    const FSCLightGroupInteraction* I = LightGroups[L.LightGroup].Interactions.FindByPredicate(
        [&](const FSCLightGroupInteraction& X) { return X.LightState == LightState && !X.LinkingTag.IsEmpty(); });
    if (I) DeliverLightGroupTag(L.LightGroup, FString(I->LinkingTag));
}

bool ASCVehicle::OrderLoadingPlatform(int32 Index, bool bOpen, float Speed)
{
    // The moves of a shared order are its session's: they end with it (StepLoadingPlatform).
    const uint64 Serial = ArbiterGeneration() ? GrantsForNew() : 0;
    FSCLoadingPlatform& L = LoadingPlatforms[Index];
    if (IsLiftControlled(DoorForRig(L.Platform))) return false; // the lift moves its door itself
    if (L.bMoving && L.bOpen == bOpen)
    {
        L.Serial = Serial; // on its way there already: this order's from here
        return true;
    }
    if (!L.bMoving && NextPlatformStep(L, bOpen).Kind == FSCPlatformStep::EKind::Done) return true;
    L.bMoving = true;
    L.bOpen = bOpen;
    L.Speed = Speed;
    L.Played = 0;
    L.Serial = Serial;
    UE_LOGF(LogSCPlatform, Display, "PLATFORM_ORDER index=%d open=%d", Index, bOpen);
    // The client's group is in transit from the first move until the platform and its gates rest (sub_1452355b0).
    SetPlatformLight(L, L.InTransitLight);
    const bool bStarted = StepLoadingPlatform(Index);
    UpdateTickEnabled();
    return bStarted;
}

bool ASCVehicle::StepLoadingPlatform(int32 Index)
{
    for (;;)
    {
        FSCLoadingPlatform& L = LoadingPlatforms[Index];
        if (!IsPlatformOrdered(L))
        {
            // I2: what is left of a shared order ends with the session that granted it. A part on its way finishes its move.
            UE_LOGF(LogSCPlatform, Display, "PLATFORM_STOPPED index=%d open=%d: its order's session ended", Index, L.bOpen);
            StopLoadingPlatform(L);
            return false;
        }
        const FSCPlatformStep Step = NextPlatformStep(L, L.bOpen);
        if (Step.Kind == FSCPlatformStep::EKind::Wait) return true;
        if (Step.Kind == FSCPlatformStep::EKind::Done)
        {
            L.bMoving = false;
            SetPlatformLight(L, L.bOpen ? L.IdleOpenLight : L.IdleClosedLight);
            UE_LOGF(LogSCPlatform, Display, "PLATFORM_REST index=%d open=%d", Index, L.bOpen);
            if (!ScreenFaces.IsEmpty()) RefreshPanelScreens();
            return true;
        }
        const uint8 Move = uint8(1 << (int32(Step.Part) * 2 + Step.bOpen));
        const bool bAgain = (L.Played & Move) != 0; // it moved there in this order and something else stopped it
        L.Played |= Move;
        TGuardValue<bool> Guard(bSteppingPlatform, true);
        if (!bAgain && PlayDoor(DoorForRig(RigOf(L, Step.Part)), Step.bOpen, L.Speed))
        {
            UE_LOGF(LogSCPlatform, Display, "PLATFORM_STEP index=%d part=%ls open=%d", Index, NameOf(Step.Part), Step.bOpen);
            continue;
        }
        StopLoadingPlatform(LoadingPlatforms[Index]);
        UE_LOGF(LogSCPlatform, Warning, "PLATFORM_STOPPED index=%d open=%d: its %ls %ls", Index, LoadingPlatforms[Index].bOpen, NameOf(Step.Part),
               bAgain ? TEXT("was stopped on its way") : TEXT("cannot move"));
        return false;
    }
}

void ASCVehicle::TickLoadingPlatforms()
{
    for (int32 I = 0; I < LoadingPlatforms.Num(); ++I)
        if (LoadingPlatforms[I].bMoving) StepLoadingPlatform(I);
}

void ASCVehicle::StopLoadingPlatform(FSCLoadingPlatform& L)
{
    L.bMoving = false;
    SetPlatformLight(L, IsDoorRecordedOpen(DoorForRig(L.Platform)) ? L.IdleOpenLight : L.IdleClosedLight); // the light of its place
    if (!ScreenFaces.IsEmpty()) RefreshPanelScreens();
}

void ASCVehicle::StopLoadingPlatforms()
{
    // The doors were posed anew: nothing is on its way.
    for (FSCLoadingPlatform& L : LoadingPlatforms)
        if (L.bMoving) StopLoadingPlatform(L);
}

namespace
{
/** Every loading platform of the world, in a steady order: Index counts over the vehicles. */
void ForPlatform(UWorld* World, const TArray<FString>& Args, TFunctionRef<void(ASCVehicle&, int32 Index, const FSCLoadingPlatform&)> Do)
{
    const int32 Only = Args.IsEmpty() ? INDEX_NONE : FCString::Atoi(*Args[0]);
    int32 Index = 0;
    for (TActorIterator<ASCVehicle> It(World); It; ++It)
        for (const FSCLoadingPlatform& L : It->LoadingPlatforms)
            if (const int32 I = Index++; Only == INDEX_NONE || I == Only) Do(**It, I, L);
}
ASCFirstPersonCharacter* PlayerOf(UWorld* World)
{
    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(World);
    return Viewer ? Viewer->GetFirstPerson() : nullptr;
}
}

static FAutoConsoleCommandWithWorldAndArgs GSCPlatformWhere(
    TEXT("sc.Platform.Where"),
    TEXT("sc.Platform.Where [index]: log loading platforms: their doors, state, light group, and the player's feet over the platform (PLATFORM_WHERE)"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        const ASCFirstPersonCharacter* C = PlayerOf(World);
        const double Feet = C ? C->GetActorLocation().Z - C->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 0;
        const UPrimitiveComponent* Base = C ? Cast<UPrimitiveComponent>(C->GetMovementBaseObject()) : nullptr;
        ForPlatform(World, Args, [&](ASCVehicle& V, int32 Index, const FSCLoadingPlatform& L) {
            auto Door = [&](const USCRigComponent* Rig) { return Rig ? V.DoorForRig(Rig) : INDEX_NONE; };
            const int32 Carrier = Door(L.Platform);
            if (Carrier == INDEX_NONE) return;
            const double Z = L.Platform->GetSocketLocation(V.Doors[Carrier].Joint).Z;
            UE_LOGF(LogSCPlatform, Display,
                   "PLATFORM_WHERE index=%d moving=%d open=%d platform=%d loading_gate=%d front_gate=%d gate_open=%d,%d light=%ls owner=%ls z=%.2f feet_over=%.2f on_it=%d floor=%d recover=%d",
                   Index, L.bMoving, V.IsDoorOpen(Carrier), Carrier, Door(L.LoadingGate), Door(L.FrontGate), V.IsDoorRecordedOpen(Door(L.LoadingGate)),
                   V.IsDoorRecordedOpen(Door(L.FrontGate)),
                   V.LightGroups.IsValidIndex(L.LightGroup) && !V.LightGroups[L.LightGroup].LightState.IsEmpty() ? *V.LightGroups[L.LightGroup].LightState : TEXT("-"),
                   *L.Platform->OwnerEntity, Z, C ? Feet - Z : 0, Base && Base->IsAttachedTo(L.Platform),
                   C && C->GetCharacterMovement()->CurrentFloor.IsWalkableFloor(), C ? C->RecoveryCount : 0);
        });
    }));

static FAutoConsoleCommandWithWorldAndArgs GSCPlatformStand(
    TEXT("sc.Platform.Stand"),
    TEXT("sc.Platform.Stand <index> [x y]: put the player on a loading platform, at x, y of its half width from the middle (0.5 0.5)"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        ASCFirstPersonCharacter* C = PlayerOf(World);
        if (!C || Args.IsEmpty()) return;
        ForPlatform(World, Args, [&](ASCVehicle&, int32 Index, const FSCLoadingPlatform& L) {
            FBox Box(ForceInit);
            TArray<USceneComponent*> Parts;
            L.Platform->GetChildrenComponents(true, Parts);
            for (const USceneComponent* P : Parts)
                if (const UPrimitiveComponent* Solid = Cast<UPrimitiveComponent>(P); Solid && Solid->IsCollisionEnabled()) Box += Solid->Bounds.GetBox();
            if (!Box.IsValid) return;
            const FVector2D At(Args.Num() >= 3 ? FCString::Atod(*Args[1]) : 0.5, Args.Num() >= 3 ? FCString::Atod(*Args[2]) : 0.5);
            const FVector Hint = Box.GetCenter() + Box.GetExtent() * FVector(At.X, At.Y, 1);
            UE_LOGF(LogSCPlatform, Display, "PLATFORM_STAND index=%d ok=%d", Index, C->TeleportToFloor(Hint));
        });
    }));
