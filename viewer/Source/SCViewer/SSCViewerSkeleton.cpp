// The posed skeleton projected into the viewer's Slate viewport.
#include "SSCViewerAnimation.h"
#include "SCRigComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Rendering/DrawElements.h"
#include "UI/SCHudPaint.h"
#include "UI/SCHudStyle.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SViewport.h"

namespace
{
class SSCViewerSkeleton : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SSCViewerSkeleton) {}
    SLATE_ARGUMENT(TWeakPtr<SSCViewerAnimation>, Panel)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Panel = Args._Panel;
        ForceVolatile(true);
    }
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
    virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Out,
                          int32 Layer, const FWidgetStyle&, bool) const override
    {
        const TSharedPtr<SSCViewerAnimation> P = Panel.Pin();
        return P && P->HasSkeleton() ? P->PaintSkeleton(Geometry, Out, Layer) : Layer;
    }

private:
    TWeakPtr<SSCViewerAnimation> Panel;
};
}

TSharedRef<SWidget> SSCViewerAnimation::MakeSkeletonOverlay()
{
    const TWeakPtr<SSCViewerAnimation> Weak = SharedThis(this);
    return SNew(SSCViewerSkeleton).Panel(Weak)
        .Visibility_Lambda([Weak] {
            const TSharedPtr<SSCViewerAnimation> Panel = Weak.Pin();
            return Panel && Panel->HasSkeleton() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
        });
}

int32 SSCViewerAnimation::PaintSkeleton(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer) const
{
    const ASCVehicle* V = Vehicle();
    const APlayerController* PC = V && V->GetWorld() ? V->GetWorld()->GetFirstPlayerController() : nullptr;
    const TSharedPtr<SViewport> Viewport = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetGameViewportWidget() : nullptr;
    if (!PC || !Viewport || V->IsHidden()) return Layer;
    const FGeometry& View = Viewport->GetCachedGeometry();
    if (View.Scale <= 0) return Layer;

    const FSCClipPlayback* Active = V->FindClipPlayback(PrimaryIndex());
    if (!Active)
        for (const FSCClipPlayback& P : V->Playback)
            if ((!P.bTargeted || P.TargetRig.IsValid()) && (!Active || P.Order > Active->Order)) Active = &P;
    const FSCImportedClip* Clip = Active && V->ClipCatalog && V->ClipCatalog->Clips.IsValidIndex(Active->Clip)
        ? &V->ClipCatalog->Clips[Active->Clip] : nullptr;
    const FLinearColor Guide = SCHudStyle::OnScrim().CopyWithNewOpacity(.26f);
    const FLinearColor Highlight = SCHudStyle::Accent();
    constexpr float JointSize = SCHudStyle::CalloutDot;

    Out.PushClip(FSlateClippingZone(Geometry));
    for (const USCRigComponent* Rig : V->Rigs)
    {
        const USkeletalMesh* Mesh = Rig && Rig->IsRegistered() ? Rig->GetSkeletalMeshAsset() : nullptr;
        if (!Mesh) continue;
        const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
        const TArray<FTransform>& Space = Rig->GetComponentSpaceTransforms();
        if (Space.Num() != Ref.GetNum()) continue;
        TBitArray<> Driven(false, Space.Num());
        if (Clip && ASCVehicle::AppliesTo(*Active, Rig))
            for (const FSCClipBinding& B : Clip->Bindings)
                if (B.Mesh == Mesh)
                    for (const FSCBoneTrack& T : B.Tracks)
                        if (Driven.IsValidIndex(T.Bone) && (T.bRotation || T.bPosition)) Driven[T.Bone] = true;

        TArray<FVector2f> Points;
        Points.SetNumUninitialized(Space.Num());
        TBitArray<> Projected(false, Space.Num());
        for (int32 Bone = 0; Bone < Space.Num(); ++Bone)
        {
            const FVector World = Rig->GetComponentTransform().TransformPosition(Space[Bone].GetTranslation());
            FVector2D Pixel;
            if (!PC->ProjectWorldLocationToScreen(World, Pixel, false)) continue;
            Points[Bone] = FVector2f(Geometry.AbsoluteToLocal(View.LocalToAbsolute(FVector2f(Pixel / View.Scale))));
            Projected[Bone] = true;
        }
        for (int32 Bone = 0; Bone < Space.Num(); ++Bone)
        {
            if (!Projected[Bone]) continue;
            const int32 Parent = Ref.GetParentIndex(Bone);
            if (Parent != INDEX_NONE && Projected[Parent] && Points[Bone] != Points[Parent])
                SCHudPaint::Lines(Out, Layer + (Driven[Bone] ? 1 : 0), Geometry, {Points[Parent], Points[Bone]},
                                 Driven[Bone] ? Highlight : Guide, Driven[Bone] ? 3.f : 1.f);
            if (Driven[Bone])
            {
                const FVector2f Corner = Points[Bone] - FVector2f(JointSize / 2);
                SCHudPaint::Box(Out, Layer + 2, Geometry, Corner - FVector2f(1), FVector2f(JointSize + 2), SCHudStyle::ScrimSolid());
                SCHudPaint::Box(Out, Layer + 3, Geometry, Corner, FVector2f(JointSize), Highlight);
            }
        }
    }
    Out.PopClip();
    return Layer + 4;
}
