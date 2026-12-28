// Frame transport and composition through the same vehicle API as the viewer.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Engine/World.h"
#include "SCAnimImporter.h"
#include "SCRigComponent.h"
#include "SCSkeletonBuilder.h"
#include "SCVehicle.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRigTransport, "SCBridge.Rig.Transport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCRigTransport::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ASCVehicle* Vehicle = World->SpawnActor<ASCVehicle>();
    Vehicle->Manifest.Root.EntityName = TEXT("Hull");
    Vehicle->ClipCatalog = NewObject<USCClipCatalog>(Vehicle);
    FSCDerivedMesh Data;
    Data.RigNodes.AddDefaulted_GetRef().SourceName = TEXT("Joint");
    USkeleton* Skeleton = nullptr;
    USkeletalMesh* Mesh = FSCSkeletonBuilder::Build(Data, Vehicle, Skeleton);
    FString Error;
    TestTrue(TEXT("socket rig"), FSCSkeletalMeshImporter::Build(Data, Mesh, Error));
    for (const TCHAR* Owner : {TEXT("Data/parts/hinge.cga"), TEXT("Hull")})
    {
        USCRigComponent* Rig = NewObject<USCRigComponent>(Vehicle);
        Vehicle->AddInstanceComponent(Rig);
        Rig->OwnerEntity = Owner;
        Rig->SetSkeletalMesh(Mesh);
        Rig->RegisterComponent();
        Rig->ResetPose();
        Vehicle->Rigs.Add(Rig);
    }
    TArray<FSCImportedClip>& Clips = Vehicle->ClipCatalog->Clips;
    for (int32 Index = 0; Index < 3; ++Index)
    {
        FSCImportedClip& Clip = Clips.AddDefaulted_GetRef();
        Clip.Id = FName(*FString::Printf(TEXT("clip%d"), Index));
        Clip.Owner = Index == 1 ? TEXT("Hull") : TEXT("parts/hinge.cga");
        Clip.Fps = 4;
        Clip.LastFrame = 8;
        FSCClipBinding& Binding = Clip.Bindings.AddDefaulted_GetRef();
        Binding.Mesh = Mesh;
        FSCBoneTrack& Track = Binding.Tracks.AddDefaulted_GetRef();
        Track.Bone = 1;
        Track.Fps = Clip.Fps;
        Track.bPosition = Index != 1;
        Track.bRotation = Index == 1;
        for (int32 Frame = 0; Frame <= Clip.LastFrame; ++Frame)
            Track.Keys.Emplace(FQuat(FVector::UpVector, Frame / 10.), FVector(Frame * (Index == 2 ? 20 : 10), 0, 0));
    }
    auto Frame = [&](int32 Index = 0) {
        const FSCClipPlayback* P = Vehicle->FindClipPlayback(Index);
        return P ? P->Frame : -1.;
    };
    auto X = [&](int32 Rig = 0) { return Vehicle->Rigs[Rig]->LocalPose[1].GetTranslation().X; };
    auto Start = [&](ESCClipLoop Mode = ESCClipLoop::Once) {
        return Vehicle->PlayPreviewClip(0, Mode, 1);
    };
    FSCClipAudioEvent& Sound = Clips[0].Bindings[0].AudioEvents.AddDefaulted_GetRef();
    Sound.Frame = 3;
    Sound.Trigger = TEXT("test");

    TestTrue(TEXT("play"), Start());
    Vehicle->Tick(.375f);
    TestEqual(TEXT("fractional playhead"), Frame(), 1.5);
    TestEqual(TEXT("only the owner's instance moves"), X(1), 0.);
    TestTrue(TEXT("pause"), Vehicle->PausePreviewClip(0, true));
    TestFalse(TEXT("paused clip needs no tick"), Vehicle->IsActorTickEnabled());
    const uint64 Before = Vehicle->PoseEvaluations;
    Vehicle->Tick(.5f);
    TestEqual(TEXT("paused playhead"), Frame(), 1.5);
    TestEqual(TEXT("paused pose needs no evaluation"), Vehicle->PoseEvaluations, Before);
    TestTrue(TEXT("step right"), Vehicle->StepPreviewClip(0, 1));
    TestEqual(TEXT("next exact authored frame"), X(), 20.);
    TestTrue(TEXT("seek"), Vehicle->SeekPreviewClip(0, 4));
    TestEqual(TEXT("exact authored frame"), X(), 40.);
    TestEqual(TEXT("scrub posts no crossed events"), Vehicle->ClipAudioEvents, uint64(0));
    TestTrue(TEXT("clamp seek"), Vehicle->SeekPreviewClip(0, -4));
    TestEqual(TEXT("first frame"), Frame(), 0.);
    TestTrue(TEXT("resume"), Vehicle->PausePreviewClip(0, false));
    Vehicle->Tick(.75f);
    TestEqual(TEXT("forward playback crosses the event"), Vehicle->ClipAudioEvents, uint64(1));
    TestTrue(TEXT("speed while playing"), Vehicle->SetPreviewClipRate(0, ESCClipLoop::Once, 2));
    TestEqual(TEXT("speed change preserves playhead"), Frame(), 3.);
    Vehicle->Tick(.25f);
    TestEqual(TEXT("twice as many frames per second"), Frame(), 5.);
    TestTrue(TEXT("quarter speed"), Vehicle->SetPreviewClipRate(0, ESCClipLoop::Once, .25f));
    Vehicle->Tick(1);
    TestEqual(TEXT("quarter speed from the same playhead"), Frame(), 6.);
    Vehicle->Tick(3);
    TestEqual(TEXT("once holds last"), Frame(), 8.);
    TestTrue(TEXT("once retires the active layer"), Vehicle->Playback.IsEmpty());
    TestTrue(TEXT("step left from held pose"), Vehicle->StepPreviewClip(0, -1));
    TestEqual(TEXT("previous authored frame"), Frame(), 7.);

    Start(ESCClipLoop::Loop);
    Vehicle->Tick(2.5f);
    TestEqual(TEXT("loop wraps and keeps overshoot"), Frame(), 2.);
    TestTrue(TEXT("loop remains active"), !Vehicle->Playback.IsEmpty());
    Start(ESCClipLoop::PingPong);
    Vehicle->Tick(2.5f);
    TestEqual(TEXT("ping-pong reflects at last"), Frame(), 6.);
    Vehicle->Tick(2);
    TestEqual(TEXT("ping-pong reflects at first"), Frame(), 2.);
    TestTrue(TEXT("stop holds current frame"), Vehicle->StopPreviewClip(0));
    Vehicle->Tick(1);
    TestEqual(TEXT("stopped pose"), X(), 20.);

    Vehicle->PlayPreviewClip(1, ESCClipLoop::Once, 1);
    Vehicle->SeekPreviewClip(1, 4);
    TestEqual(TEXT("newer clip owns the whole bone"), X(), 0.);
    TestFalse(TEXT("newer rotation applied"), Vehicle->Rigs[0]->LocalPose[1].GetRotation().Equals(FQuat::Identity));
    Vehicle->PlayPreviewClip(2, ESCClipLoop::Once, 1);
    Vehicle->SeekPreviewClip(2, 4);
    TestEqual(TEXT("newest translation applied"), X(), 80.);
    TestTrue(TEXT("older rotation is cleared on the shared bone"), Vehicle->Rigs[0]->LocalPose[1].GetRotation().Equals(FQuat::Identity));
    TestFalse(TEXT("rotation remains on the disjoint instance"), Vehicle->Rigs[1]->LocalPose[1].GetRotation().Equals(FQuat::Identity));
    TSet<int32> Conflicts;
    Vehicle->GetClipConflicts(Conflicts);
    TestEqual(TEXT("all overlapping rows are marked"), Conflicts.Num(), 3);
    Vehicle->ResetPreviewPose();
    TestEqual(TEXT("reset returns to bind"), X(), 0.);
    TestTrue(TEXT("reset releases held and paused layers"), Vehicle->Playback.IsEmpty() && Vehicle->HeldPlayback.IsEmpty());

    for (bool bHeld : {true, false})
    {
        if (bHeld)
        {
            Start();
            Vehicle->Tick(2);
            Vehicle->PlayPreviewClip(2, ESCClipLoop::Once, 1);
            Vehicle->Tick(2);
            TestTrue(TEXT("both clips are held"), Vehicle->Playback.IsEmpty());
        }
        else
        {
            Vehicle->SeekPreviewClip(0, 4);
            Vehicle->SeekPreviewClip(2, 4);
        }
        const uint64 Previous = Vehicle->FindClipPlayback(0)->Order;
        TestTrue(TEXT("pose a clip hidden by a later layer"), Vehicle->SeekPreviewClip(0, 3));
        TestEqual(TEXT("the most recently scrubbed layer wins the bone"), X(), 30.);
        TestTrue(TEXT("the seek gives the covered layer priority"), Vehicle->FindClipPlayback(0)->Order > Previous);
        const uint64 NewOrder = Vehicle->FindClipPlayback(0)->Order;
        Vehicle->SeekPreviewClip(0, 4);
        TestEqual(TEXT("scrubbing the top layer keeps its priority"), Vehicle->FindClipPlayback(0)->Order, NewOrder);
        Vehicle->PausePreviewClip(0, false);
        Vehicle->Tick(.25f);
        TestEqual(TEXT("play continues visibly from the scrubbed pose"), X(), 50.);
        Vehicle->ResetPreviewPose();
    }

    FSCClipFragment& Fragment = Clips[0].Fragments.AddDefaulted_GetRef();
    Fragment.Fragment = TEXT("Hinge");
    Fragment.FragmentTags.Add(TEXT("Open"));
    Fragment.Sounds.AddDefaulted_GetRef().Time = 1;
    USCRigComponent* Rig = Vehicle->Rigs[0];
    TestTrue(TEXT("interaction starts a targeted layer"), Vehicle->PlayFragmentAt(TEXT("Hinge"), TEXT("Open"), Rig));
    const uint64 Order = Vehicle->Playback[0].Order;
    TestTrue(TEXT("interaction is visible"), Vehicle->FindClipPlayback(0) && Vehicle->FindClipPlayback(0)->Order == Order);
    Vehicle->Tick(.25f);
    TestTrue(TEXT("pause the interaction in place"), Vehicle->PausePreviewClip(0, true));
    TestTrue(TEXT("pause cancels pending fragment cues"), Vehicle->GetFragmentSounds().IsEmpty());
    TestTrue(TEXT("resume the same interaction"), Vehicle->PausePreviewClip(0, false));
    Vehicle->Tick(.25f);
    TestTrue(TEXT("retains target and layer order"), Vehicle->Playback[0].TargetRig.Get() == Rig && Vehicle->Playback[0].Order == Order);
    TestEqual(TEXT("resumes from paused frame"), X(), 20.);

    Vehicle->ResetPreviewPose();
    Clips[0].LastFrame = 0;
    Clips[0].Bindings[0].Tracks[0].Keys.SetNum(1);
    TestTrue(TEXT("scrub a single-frame clip"), Vehicle->SeekPreviewClip(0, 0));
    const FSCClipPlayback* Still = Vehicle->FindClipPlayback(0);
    TestTrue(TEXT("single-frame clip is a held pose"), Still && !Still->bPlaying && !Still->bPaused && Still->Frame == 0.);

    World->DestroyWorld(false);
    return true;
}
#endif
