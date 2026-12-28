// Transient clip metadata and sparse authored channels shared by editor and game playback.
#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "SCClipCatalog.generated.h"
class UAnimSequence;
class USkeletalMesh;
class USCRigComponent;

/** WP-A1: a sound that a fragment option starts itself (its `Audio` and `PlaySound` procedurals). */
USTRUCT(BlueprintType)
struct SCBRIDGE_API FSCFragmentSound
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) FString Trigger;
    UPROPERTY(BlueprintReadOnly) FName Joint; // None: at the vehicle itself
    UPROPERTY(BlueprintReadOnly) float Time = 0; // seconds from the start of the fragment
    UPROPERTY(BlueprintReadOnly) float End = -1; // seconds likewise, when the next entry of its layer ends it; negative: none does
};
USTRUCT(BlueprintType)
struct SCBRIDGE_API FSCClipFragment
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) FName Fragment;
    UPROPERTY(BlueprintReadOnly) TArray<FName> Tags;
    UPROPERTY(BlueprintReadOnly) TArray<FName> FragmentTags;
    /** The controller scopes in which this option is chosen: options with disjoint scopes play together (a ship's gear legs
     *  and its hull doors), the others are alternatives. Empty: not known, an alternative to every option. */
    UPROPERTY(BlueprintReadOnly) TArray<FName> Scopes;
    /** The characters those scopes animate (USCRigComponent::ScopeContext, `Self` for a rig without one); empty: every rig. */
    UPROPERTY(BlueprintReadOnly) TArray<FName> Contexts;
    UPROPERTY(BlueprintReadOnly) TArray<FName> AnimationNames;
    UPROPERTY(BlueprintReadOnly) FString OptionId;
    // A sound-only option's owning item. Empty means the package root's controller.
    UPROPERTY() FString Owner;
    UPROPERTY(BlueprintReadOnly) float OptionWeight = 1;
    UPROPERTY(BlueprintReadOnly) float Speed = 1;
    UPROPERTY(BlueprintReadOnly) TArray<FSCFragmentSound> Sounds;
    UPROPERTY(BlueprintReadOnly) FString Json;
};
USTRUCT()
struct SCBRIDGE_API FSCBoneTrack
{
    GENERATED_BODY()
    UPROPERTY() int32 Bone = INDEX_NONE;
    UPROPERTY() bool bRotation = false;
    UPROPERTY() bool bPosition = false;
    UPROPERTY() TArray<FTransform> Keys; // uniform frames of the animation this track came from, including its final frame
    UPROPERTY() float Fps = 0;           // that animation's own rate, always set by the importer; a merged clip's
                                         // tracks can differ in rate and length
};
/** WP-A1: an audio event of the animation a binding plays (clip source `audio_events[]`), at a clip frame. */
USTRUCT()
struct SCBRIDGE_API FSCClipAudioEvent
{
    GENERATED_BODY()
    UPROPERTY() double Frame = 0;   // clip frame (the clip's rate) of the event's normalised time in its own animation
    /** The clip frame of the same moment when the clip plays backward: reverse playback aligns a shorter source's end
     *  with the clip's end (FSCClipSampling::TrackFrame); -1 = the same as Frame. */
    UPROPERTY() double FrameReverse = -1;
    UPROPERTY() int8 Direction = 1; // 1 forward, -1 reverse, 0 both
    UPROPERTY() FString Trigger;
    UPROPERTY() FString Bone;
    UPROPERTY() FVector Offset = FVector::ZeroVector; // CryEngine axes, metres
};
USTRUCT(BlueprintType)
struct SCBRIDGE_API FSCClipBinding
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) TObjectPtr<USkeletalMesh> Mesh;
    // One per animation rate and length among the tracks: a sequence has one timeline, a merged clip several.
    UPROPERTY(BlueprintReadOnly) TArray<TObjectPtr<UAnimSequence>> Sequences;
    UPROPERTY() TArray<FSCBoneTrack> Tracks; // also provides a non-editor runtime evaluation path
    UPROPERTY() TArray<FSCClipAudioEvent> AudioEvents; // WP-A1: of the source animations this binding's tracks play
};
USTRUCT(BlueprintType)
struct SCBRIDGE_API FSCImportedClip
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) FName Id;
    UPROPERTY(BlueprintReadOnly) FString Name;
    UPROPERTY(BlueprintReadOnly) FString DisplayName;
    UPROPERTY(BlueprintReadOnly) FString Owner;
    /** The items that the clip is for: its owner, or the parts that share it. Empty: the vehicle's, for every part. */
    UPROPERTY() TArray<FString> Items;
    /** The receiving item ports, or empty for a clip shared by geometry. */
    UPROPERTY() TArray<FString> ReceiverPorts;
    UPROPERTY(BlueprintReadOnly) FString Source;
    UPROPERTY(BlueprintReadOnly) TArray<FString> Contributors;
    UPROPERTY(BlueprintReadOnly) TArray<FSCClipFragment> Fragments;
    UPROPERTY(BlueprintReadOnly) bool bBoomerang = false;
    UPROPERTY(BlueprintReadOnly) bool bCyclic = false;
    UPROPERTY(BlueprintReadOnly) float Fps = 30;
    UPROPERTY(BlueprintReadOnly) int32 LastFrame = 0;
    UPROPERTY(BlueprintReadOnly) TObjectPtr<UAnimSequence> Sequence; // primary rig, or empty metadata-only sequence if no receiver
    UPROPERTY(BlueprintReadOnly) TArray<FSCClipBinding> Bindings;

    /** Entity names and archive paths may differ by case, slashes, or the mount prefix. */
    static bool SameOwner(const FString& A, const FString& B);
    static bool ContainsOwner(const TArray<FString>& Owners, const USCRigComponent* Rig);
    /** Whether the clip is one for the rig, bones aside: a mount's at its ports, an item's on that item, the vehicle's on
     *  every part. The pack writer has the same rule (sim_pack/doors.rs, Clip::is_for). */
    bool IsFor(const USCRigComponent* Rig) const;
    /** The same for a part without a rig: its owner entity and its loadout port. */
    bool IsFor(const FString& PartOwner, const FString& PartPort) const;
    /** The binding that the clip plays on the rig by: none when it is not one for it. */
    const FSCClipBinding* BindingFor(const USCRigComponent* Rig) const;
};
UCLASS(BlueprintType)
class SCBRIDGE_API USCClipCatalog : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(BlueprintReadOnly, Category = "SC") TArray<FSCImportedClip> Clips;
    UPROPERTY() TArray<FSCClipFragment> SoundOnlyFragments;
    /** The vehicle's root rig mesh (the manifest root's, built whether or not it was placed): the skeleton of its clips
     *  without receiving bones (FSCAnimImporter::Finalize); Keep as assets builds them on it. Null without a root rig. */
    UPROPERTY(BlueprintReadOnly, Category = "SC") TObjectPtr<USkeletalMesh> RootMesh;
};

/** WP-O1-4c-3a: sampling the clips at run time (split from FSCAnimImporter, which reads and binds them at import). */
struct SCBRIDGE_API FSCClipSampling
{
    /** Standard CRC32 of a bone name's case-sensitive UTF-8 (the clips' bone keys). */
    static uint32 BoneHash(const FString& Name);
    /** Sidecar Blender basis -> raw GLB-node basis -> UE. Wrapper remains a bone, applied once. */
    static FVector SidecarPosition(const FVector& V);
    static FQuat SidecarRotation(const FQuat& Q);
    static FQuat LinearRotation(FQuat A, FQuat B, double Alpha);
    static FTransform Sample(const FSCBoneTrack& Track, double Frame);
    /** Clip frame -> the track's own frame. Each rig plays its own animation of the clip's name: forward they start
     *  together, backward each starts at its own end. */
    static double TrackFrame(const FSCImportedClip& Clip, const FSCBoneTrack& Track, double ClipFrame, bool bFromEnd);
};
