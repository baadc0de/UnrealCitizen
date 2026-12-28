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
        if (Index != 1) Clip.Items.Add(Clip.Owner);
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

    for (ESCClipLoop Mode : {ESCClipLoop::Loop, ESCClipLoop::Once})
    {
        Start(ESCClipLoop::PingPong);
        Vehicle->Tick(2.5f);
        TestTrue(TEXT("ping-pong has reached its return leg"), Vehicle->FindClipPlayback(0)->Speed < 0);
        Vehicle->PausePreviewClip(0, true);
        Vehicle->SetPreviewClipRate(0, ESCClipLoop::PingPong, .5f);
        TestEqual(TEXT("changing speed within ping-pong keeps the return leg"), Vehicle->FindClipPlayback(0)->Speed, -.5f);
        Vehicle->PausePreviewClip(0, false);
        TestTrue(TEXT("choose a mode on the return leg"), Vehicle->SetPreviewClipRate(0, Mode, 1));
        TestEqual(TEXT("leaving ping-pong restores forward playback"), Vehicle->FindClipPlayback(0)->Speed, 1.f);
        Vehicle->Tick(.25f);
        TestEqual(TEXT("advance forward from the mode change"), Frame(), 7.);

        Start(ESCClipLoop::PingPong);
        Vehicle->Tick(2.5f);
        Vehicle->SeekPreviewClip(0, 0);
        TestEqual(TEXT("seek restarts the outward leg"), Vehicle->FindClipPlayback(0)->Speed, 1.f);
        TestTrue(TEXT("choose a mode from the seeked first frame"), Vehicle->SetPreviewClipRate(0, Mode, 1));
        Vehicle->PausePreviewClip(0, false);
        Vehicle->Tick(.25f);
        TestEqual(TEXT("advance forward from the first frame"), Frame(), 1.);
    }
    Vehicle->ResetPreviewPose();
    TestTrue(TEXT("play a genuinely reversed layer"), Vehicle->PlayClipAt(0, Vehicle->Rigs[0], -1));
    Vehicle->SetPreviewClipRate(0, ESCClipLoop::PingPong, 1);
    Vehicle->Tick(2.5f);
    TestTrue(TEXT("the reversed layer returns forward"), Vehicle->FindClipPlayback(0)->Speed > 0);
    Vehicle->SetPreviewClipRate(0, ESCClipLoop::Loop, .5f);
    TestEqual(TEXT("leaving ping-pong restores an authored reverse direction"), Vehicle->FindClipPlayback(0)->Speed, -.5f);
    Vehicle->SeekPreviewClip(0, 6);
    Vehicle->PausePreviewClip(0, false);
    Vehicle->Tick(.5f);
    TestEqual(TEXT("the authored reverse layer advances backwards"), Frame(), 5.);
    Vehicle->ResetPreviewPose();
    Vehicle->SeekPreviewClip(0, 2);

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
    Clips[0].Owner = Clips[2].Owner = Vehicle->Manifest.Root.EntityName;
    Clips[0].Items.Empty();
    Clips[2].Items.Empty();
    FSCClipFragment& Close = Clips[2].Fragments.AddDefaulted_GetRef();
    Close.Fragment = TEXT("Hinge");
    Close.FragmentTags.Add(TEXT("Close"));
    for (int32 Key = 0; Key <= Clips[2].LastFrame; ++Key)
        Clips[2].Bindings[0].Tracks[0].Keys[Key].SetTranslation(FVector(80 - 10 * Key, 0, 0));
    for (USCRigComponent* Receiver : Vehicle->Rigs)
    {
        FSCDoorInteraction& Door = Vehicle->Doors.AddDefaulted_GetRef();
        Door.Rig = Receiver;
        Door.Fragment = TEXT("Hinge");
        Door.Joint = TEXT("Joint");
    }
    for (int32 Scenario = 0; Scenario < 4; ++Scenario)
    {
        const bool bLoop = Scenario == 3;
        if (Scenario < 2)
            Vehicle->SeekPreviewClip(Scenario == 0 ? 0 : 2, 4); // both open and close, scrubbed mid-travel
        else
        {
            Start(bLoop ? ESCClipLoop::Loop : ESCClipLoop::Once);
            Vehicle->Tick(1);
            if (!bLoop) Vehicle->PausePreviewClip(0, true);
        }
        TestEqual(TEXT("the preview puts the door halfway open"), X(), 40.);
        TestFalse(TEXT("mid-travel preview leaves the open state unknown"), Vehicle->IsDoorOpen(0));
        TestEqual(TEXT("only the unpaused preview counts as moving"), Vehicle->IsDoorPlaying(0), bLoop);
        TestTrue(TEXT("a gateway orders its door open"), Vehicle->OrderShipDoor(0, ESCShipDoorAction::Open, NAME_None).IsEmpty());
        TestEqual(TEXT("the order starts from the preview's pose"), X(), 40.);
        Vehicle->Tick(2);
        TestTrue(TEXT("the ordered door arrives open"), Vehicle->IsDoorOpen(0));
        TestTrue(TEXT("the ordered endpoint is known"), Vehicle->IsDoorStateKnown(0));
        TestFalse(TEXT("the old preview cannot keep the gateway busy"), Vehicle->IsDoorPlaying(0));
        TestEqual(TEXT("the door stays at the open endpoint"), X(), 80.);
        TestEqual(TEXT("the old preview keeps running on the other receiver only"), Vehicle->IsDoorPlaying(1), bLoop);
        Vehicle->ResetPreviewPose();
    }
    Vehicle->SeekPreviewClip(0, 8);
    TestTrue(TEXT("the paused endpoint is known open"), Vehicle->IsDoorStateKnown(0) && Vehicle->IsDoorOpen(0));
    Vehicle->SetPreviewClipRate(0, ESCClipLoop::Loop, 1);
    TestTrue(TEXT("editing a paused endpoint leaves the known pose"), Vehicle->IsDoorStateKnown(0) && Vehicle->IsDoorOpen(0));
    Vehicle->PausePreviewClip(0, false);
    Vehicle->Tick(1);
    TestFalse(TEXT("starting the loop makes its door state unknown"), Vehicle->IsDoorStateKnown(0));
    TestTrue(TEXT("a local close is accepted from the unknown pose"), Vehicle->OrderShipDoor(0, ESCShipDoorAction::Close, NAME_None).IsEmpty());
    Vehicle->Tick(2);
    TestTrue(TEXT("a local close moves an unknown pose to the known closed endpoint"),
        Vehicle->IsDoorStateKnown(0) && !Vehicle->IsDoorOpen(0) && !Vehicle->IsDoorPlaying(0) && X() == 0.);
    Vehicle->ResetPreviewPose();
    Vehicle->Doors[0].PortLinks.Add({TEXT("Close"), TEXT("linked_hinge"), TEXT("Close")});
    USCRigComponent* LinkedRig = Vehicle->Rigs[1];
    Vehicle->PortRigs.Add(TEXT("linked_hinge"), LinkedRig);
    Vehicle->SeekPreviewClip(0, 4);
    TestTrue(TEXT("the source close reaches its linked door"), Vehicle->PlayDoor(0, false));
    Vehicle->Tick(2);
    TestTrue(TEXT("a linked close finishes from an unknown preview pose"), Vehicle->IsDoorStateKnown(1) &&
        !Vehicle->IsDoorOpen(1) && LinkedRig->GetSocketTransform(TEXT("Joint"), RTS_Component).GetLocation().X == 0.);
    Vehicle->ResetPreviewPose();
    Vehicle->Doors.Reset();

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
