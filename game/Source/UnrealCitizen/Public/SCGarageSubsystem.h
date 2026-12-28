// WP-M2 fleet lifecycle. Live configuration goes through the viewer and the paired vehicle.
#pragma once

#include "CoreMinimal.h"
#include "SCSceneManifest.h"
#include "SCArchive.h"
#include "SCGrants.h"
#include "Subsystems/WorldSubsystem.h"

#include "SCGarageSubsystem.generated.h"

class ASCVehicle;
class UPrimitiveComponent;
class USCViewerSubsystem;
struct FSCUiBinding;

enum class ESCGarageStatus : uint8 { Stored, Retrieving, InHangar, Unavailable };
enum class ESCGaragePlacement : uint8 { Bay, Floor };

/** A ship's Garage details (the fleet table's columns), from its EntityClassDefinition and manufacturer records. */
struct UNREALCITIZEN_API FSCGarageShipDetails
{
    FString Manufacturer, Role, Size;
    /** A ship of the fleet (a scenario's vehicle); false: prepared only as something else (a cargo setup's obstacle, e.g. an
     *  asteroid), so its prepared level is no Garage ship. */
    bool bFleet = true;
    /** The archive build the row was read from (the ship's prepared level's, at prep); empty: unknown. */
    FString Build;
};

struct FSCGarageRow
{
    FString Entity, DisplayName, Manufacturer, Role, Size, Paint, Error;
    TArray<FString> PaintOptions;
    ESCGarageStatus Status = ESCGarageStatus::Stored;
    int32 Ship = INDEX_NONE;
    float Progress = 0;
    double DistanceM = 0;
    /** WP-N5b: the actor holding this fleet ship's grant in another session (0: none). */
    uint64 HeldBy = 0;
};

struct FSCGarageOrder
{
    int32 Ship = INDEX_NONE;
    int32 Occupant = INDEX_NONE;
    FString Refusal;
    bool bConfirmStore = false;
    /** WP-N5b: waiting for the grants (no refusal yet; the row shows Retrieving). */
    bool bGrantPending = false;
};

struct FSCGaragePolicy
{
    static FString StoreRefusal(bool bOwned, bool bAboard, bool bTransfer);
    /** The player (feet and head of his capsule, the component he stands on or null) is aboard this ship. */
    static bool IsAboard(const ASCVehicle& Ship, const UPrimitiveComponent* Floor, const FVector& Feet, const FVector& Head);
    static FString BayRefusal(bool bOwned, bool bConfirmed, bool& bNeedsConfirmation);
    /** GAME-3: Retrieve and Store are refused ("The hangar is still loading") while a scenario's scene is loading or
     *  starting (UUCScenarioSubsystem::IsSceneLoading); empty otherwise. Checked before any grant is asked for. */
    static FString SceneLoadingRefusal(bool bScenarioSceneLoading);
    static bool IsFleetCandidate(const FSCEntityHit& Entity);
    static bool IsVehicleKiosk(const FSCUiBinding& Binding);
    static const TCHAR* StatusName(ESCGarageStatus Status);
};

UCLASS()
class UNREALCITIZEN_API USCGarageSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    static USCGarageSubsystem* Get(const UObject* WorldContext);
    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;

    void RequestCatalog();
    void RequestDetails(const FString& Entity);
    TArray<FSCGarageRow> Rows(const FString& EntityFilter = {}, bool bIncludeDefaultStored = true) const;
    bool AddToFleet(const FString& Entity);
    const TArray<FSCEntityHit>& GetCatalog() const { return Catalog; }
    FSCGarageOrder Retrieve(const FString& Entity, ESCGaragePlacement At, bool bConfirmStore, int32 ConfirmedOccupant = INDEX_NONE);
    FString Store(int32 Ship);
    FString Paint(int32 Ship, const FString& Palette);
    FString PaintEntity(const FString& Entity, const FString& Palette);
    /** WP-N5b: a retrieval asks for the fleet ship's grant (and the bay's pad reservation for a bay placement, and the
     *  occupant's fleet grant when it is to be stored) and acts on the outcomes: inside the call with the immediate arbiter,
     *  one round trip later with a shared one (the call then answers with no refusal and bGrantPending; the row shows
     *  Retrieving meanwhile, and a refusal lands in its Error). The grants are held while the ship is out; storing it
     *  releases them. */
    FSCGrantKey FleetKey(const FString& Entity) const;
    bool BayKey(FSCGrantKey& Out) const;
    bool IsAwaitingGrants() const { return GrantWait.IsSet(); }
    /** The grant keys this Garage holds for a ship it placed (entity, lower case). */
    TArray<FSCGrantKey> HeldGrants(const FString& Entity) const { return ShipGrants.FindRef(Canonical(Entity).ToLower()); }

    /** The details in an EntityClassDefinition record (role, size) and the reference of its manufacturer record (empty:
     *  none). False when the record does not read. */
    static bool ReadClassDetails(const FString& ClassJson, FSCGarageShipDetails& Out, FString& OutManufacturerRef);
    /** A manufacturer record's code (empty when it has none or does not read). */
    static FString ReadManufacturerCode(const FString& Json);
    /** WP-O1-4b-3c: the prepared ships' details, read at prep (Content/SCPrepared/Shared/garage_details.json, entity ->
     *  details; beside the records, apart from them: no scenario name can be it):
     *  a ship listed there needs no archive for its row. */
    static FString PreparedDetailsFile();
    static bool LoadPreparedDetails(TMap<FString, FSCGarageShipDetails>& Out, const FString& File = PreparedDetailsFile());
    static bool SavePreparedDetails(const TMap<FString, FSCGarageShipDetails>& Details, FString& Error, const FString& File = PreparedDetailsFile());

private:
    USCViewerSubsystem* Viewer() const;
    static FString Canonical(FString Entity);
    bool Available(const FString& Entity) const;
    void FinishRetrieve(const FString& Error, ASCVehicle* Ship);
    /** The retrieval itself (bDryRun: its checks only, no store, load or spawn). */
    FSCGarageOrder RetrieveGranted(const FString& Entity, ESCGaragePlacement At, bool bConfirmStore, int32 ConfirmedOccupant, bool bDryRun,
                                   int32 ExpectedOccupant = -2);
    /** WP-N5b: the instance standing on the bay (INDEX_NONE: none): the ship this Garage put there under the bay's grant, else
     *  the one whose occupied bounds meet the bay's top. */
    int32 BayOccupant(const FBox& Bay) const;
    void OnGrantLost(const FSCGrantKey& Key);
    /** Each key read back from the registrar: still this game instance's under its fence (OutWhy: which is not). */
    bool VerifyGrants(const TArray<FSCGrantKey>& Keys, FString& OutWhy) const;
    FString StoreGranted(int32 Ship, bool bDryRun);
    /** FSCGaragePolicy::SceneLoadingRefusal for this game instance's scenario (none: empty). */
    FString SceneLoadingRefusal() const;
    /** Claims each key not held yet; Then("") once all are granted, else Then(why) after releasing those it got. */
    void WithGrants(TArray<FSCGrantKey> Keys, TFunction<void(const FString& Denied)> Then);
    void ReleaseShipGrants(const FString& Entity);
    FString EntityOfShip(int32 Ship) const;
    struct FGrantWait
    {
        FString Entity;
        int32 Store = INDEX_NONE; // a store waiting for its fleet grant
    };
    TOptional<FGrantWait> GrantWait;
    TMap<FString, TArray<FSCGrantKey>> ShipGrants; // entity (lower case) -> the grants held while it is out
    struct FPending
    {
        FString Entity;
        int32 Id = INDEX_NONE;
        /** WP-N5b: a grant it placed under was lost while it loaded: rolled back when it completes. */
        bool bLost = false;
    };
    TOptional<FPending> Pending;
    TArray<FSCEntityHit> Catalog;
    TArray<FString> Cooked;
    TMap<FString, FString> Failures;
    int32 RequestedGeneration = INDEX_NONE;
    bool bScannedCooked = false;
    using FDetails = FSCGarageShipDetails;
    TMap<FName, FDetails> Details;
    TMap<FString, FSCGarageShipDetails> PreparedDetails; // read once with the prepared ships (RequestCatalog)
    TMap<FString, FString> ManufacturerCodes;
    TArray<FString> DetailsQueue;
    bool bDetailsReading = false;
    void ReadNextDetail();
};
