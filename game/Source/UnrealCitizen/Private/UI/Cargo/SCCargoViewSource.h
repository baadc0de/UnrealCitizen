// Where the mobiGlas and the callouts read cargo views from (WP-K1c): the world's USCCargoSubsystem, or — only when
// `sc.MobiGlas.Preview 1` is on — a synthetic UI-preview source for layout work without cargo in the scene. Both
// speak the subsystem's API and view structs (SCCargoTypes.h); the UI never touches cargo actors or components.
#pragma once
#include "CoreMinimal.h"
#include "Cargo/SCCargoTypes.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "SCViewerShell.h" // the viewer world and the menu (mobiGlas) open state

class UWorld;
class USCViewerSubsystem;

class ISCCargoViewSource
{
public:
    virtual ~ISCCargoViewSource() = default;
    /** Synthetic data for UI previews, not game data (the UI says so on screen). */
    virtual bool IsPreview() const = 0;
    virtual int32 GetRevision() const = 0;
    virtual TArray<FSCCargoGridView> GetGrids(const FVector& Viewer, float RadiusM) const = 0;
    virtual float GetNearbyRadiusM() const = 0;
    /** Beacons (loose cargo, WP-K2) within RadiusM of Viewer, nearest first. */
    virtual TArray<FSCCargoBeaconView> GetBeacons(const FVector& Viewer, float RadiusM) const { return {}; }
    virtual TArray<FSCCargoCommodityView> GetCommodities(const TArray<int32>& Grids) const = 0;
    virtual TArray<FSCCargoDroneView> GetDrones() const = 0;
    virtual TArray<FSCCargoJobView> GetJobs() const = 0;
    /** Boxes off their grids (lifted, in transit, being placed) with live world bounds. */
    virtual TArray<FSCCargoBoxView> GetMovingBoxes() const = 0;
    /** Something the callouts follow may be moving: an active job or a drone off its dock. False lets the model skip the
     *  per-frame drone and moving-box views while the mobiGlas is closed; a source that cannot tell says true. */
    virtual bool HasActivity() const { return true; }
    virtual FSCCargoTransferPreview Preview(const FSCCargoTransferRequest& Request) const = 0;
    virtual int32 Submit(const FSCCargoTransferRequest& Request, FText& OutError) = 0;
    virtual bool Cancel(int32 JobId) = 0;
    /** Extend (bOpen) / retract a grid; false with OutError when refused. */
    virtual bool RequestGridAccess(int32 GridId, bool bOpen, FText& OutError) = 0;
    /** Advance a simulated source (the preview); the subsystem ticks itself. */
    virtual void Advance(float DeltaSeconds) {}
};

namespace SCCargoUI
{
/** The active source: the preview when enabled, else the world's cargo subsystem, else null (no cargo). */
ISCCargoViewSource* GetSource(UWorld* World);
/** Whether GetSource(World) has a source, without looking one up (no side effect on any adapter). */
bool HasSource(UWorld* World);
/** The player's camera location (cm), the viewer point for "nearby". */
bool ViewerLocation(UWorld* World, FVector& Out);

/** The preview source (created on demand around the current camera); see SCCargoPreviewSource.cpp. */
bool IsPreviewEnabled();
void SetPreviewEnabled(bool bEnabled, UWorld* World);
TUniquePtr<ISCCargoViewSource> MakePreviewSource(UWorld* World);
#if WITH_DEV_AUTOMATION_TESTS
/** Tests: puts Source in the preview's place (null: none) and hands back what was there, to be put back. */
TUniquePtr<ISCCargoViewSource> SwapSourceForTest(TUniquePtr<ISCCargoViewSource> Source);
/** The cargo subsystem a GetSource adapter acts on (null: not an adapter, or its cargo is gone). */
const UObject* SourceTargetForTest(const ISCCargoViewSource* Source);
#endif
} // namespace SCCargoUI

/** Form actions queued by `sc.MobiGlas.*` console commands (routes); the mobiGlas model applies them on its next
 *  refresh, exactly like the matching clicks. */
struct FSCMobiGlasRequests
{
    TOptional<FString> SelectGrid, From, To; // grid selectors: an id, "ship" / "vehicle", "elevator" / "environment", or label text
    TOptional<int32> Layer, Amount;
    TOptional<FString> App; // consumed by the app rail
    TOptional<FString> GarageEntity; // test route equivalent of clicking a fleet row
    bool bGarageReady = false;
    bool bShipLinkReady = false; // the open transition reached its layout, including the live-view band
    int32 ShipLinkLabels = 0;    // door labels placed by the callout solver on the last frame
    bool bConfirm = false;
    TOptional<int32> CancelJob;
    TOptional<bool> AccessSelectedGroup; // extend (true) / retract the selected grid's group
    /** Consumed by the mobiGlas shell (live-view orbit), not by the model. */
    FVector2D OrbitPixels = FVector2D::ZeroVector;
    float ZoomNotches = 0;
    static FSCMobiGlasRequests& Get();
    /** The requests the model applies (grid, from, to, layer, amount, confirm, cancel, access): consumed by a refresh, and
     *  dropped by one that finds no cargo source (they never wait for a source that appears later). */
    void ClearModelRequests();
    /** A route command's model request (cross-review round 3): refused (false, nothing queued) when World has no cargo
     *  source (between PIE sessions, say); otherwise Set fills it in and the queued requests belong to World (earlier ones
     *  of another world are dropped first). World null: the command's caller gave none, the viewer's world is taken. */
    bool QueueModelRequest(UWorld* World, TFunctionRef<void(FSCMobiGlasRequests&)> Set);
    /** The queued model requests were issued in World (or by code that named no world): only a model of that world
     *  applies and consumes them (another client's model leaves them, cross-review round 4). */
    bool ModelRequestsBelongTo(const UWorld* World) const;
    /** The world the queued model requests were issued in is gone: any model drops them. */
    bool ModelRequestsOrphaned() const;

private:
    TWeakObjectPtr<UWorld> RequestWorld; // the world the queued model requests were issued in
    bool bRequestTied = false, bRequestWorldNone = false;
};
