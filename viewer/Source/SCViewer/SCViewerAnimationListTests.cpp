// The panel lists each owner once and filters on clip, fragment and tag text.
#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "SCViewerAnimationList.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCViewerAnimationListTest, "SCBridge.Viewer.AnimationList",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCViewerAnimationListTest::RunTest(const FString&)
{
    TArray<FSCImportedClip> Clips;
    for (const TCHAR* Owner : {TEXT("Beta"), TEXT("Ship"), TEXT("Alpha"), TEXT("Alpha")})
    {
        FSCImportedClip& Clip = Clips.AddDefaulted_GetRef();
        Clip.Id = FName(*FString::Printf(TEXT("clip%d"), Clips.Num()));
        Clip.Owner = Owner;
        Clip.Name = TEXT("motion");
        Clip.DisplayName = Clips.Num() == 2 ? TEXT("Landing gear") : TEXT("Synthetic door owner — Door");
        Clip.Source = TEXT("animations/motion.json");
        Clip.Fps = 24;
        Clip.LastFrame = 48;
        Clip.Bindings.AddDefaulted();
        FSCClipFragment& F = Clip.Fragments.AddDefaulted_GetRef();
        F.Fragment = TEXT("Mechanism");
        F.FragmentTags.Add(Clips.Num() == 2 ? TEXT("Deploy") : TEXT("Open"));
        F.Tags.Add(TEXT("Powered"));
    }
    Clips[1].bBoomerang = true;
    for (int32 Index = 2; Index < 4; ++Index)
    {
        USkeletalMesh* Mesh = NewObject<USkeletalMesh>();
        USkeleton* Skeleton = NewObject<USkeleton>(Mesh);
        FReferenceSkeleton Ref;
        {
            const FName Joint = Index == 2 ? TEXT("Hinge_Left") : TEXT("Hinge_Right");
            FReferenceSkeletonModifier Modify(Ref, Skeleton);
            Modify.Add(FMeshBoneInfo(Joint, Joint.ToString(), INDEX_NONE), FTransform::Identity);
        }
        Mesh->SetRefSkeleton(Ref);
        FSCClipBinding& Binding = Clips[Index].Bindings[0];
        Binding.Mesh = Mesh;
        FSCBoneTrack& Track = Binding.Tracks.AddDefaulted_GetRef();
        Track.Bone = 0;
        Track.bRotation = true;
    }
    FSCClipFragment& Disabled = Clips[3].Fragments.AddDefaulted_GetRef();
    Disabled.Fragment = TEXT("Disabled");
    Disabled.OptionWeight = 0;
    FSCImportedLightState Light;
    Light.Name = TEXT("Cabin");
    Light.OwnerEntity = TEXT("Ship");
    Light.AuthoredStates.Add(TEXT("auxiliary"), {});

    FSCViewerAnimationList Model;
    const auto Sources = FSCViewerAnimationList::ReadSources(TEXT(R"({"clips":[{"id":"clip2","source":"DbaOnly"},{"id":"clip3","source":"Caf"}]})"));
    Model.Build(Clips, MakeArrayView(&Light, 1), TEXT("ship"), Sources);
    TArray<FSCViewerAnimationList::FItem> Rows;
    Model.Filter(ESCAnimationPage::Clips, TEXT(""), Rows);
    if (!TestEqual(TEXT("four clips in three groups"), Rows.Num(), 7)) return false;
    TestTrue(TEXT("ship header first"), Rows[0]->bHeading && Rows[0]->Owner == TEXT("ship"));
    TestEqual(TEXT("archive source and duration"), Rows[1]->Summary, FString(TEXT("DBA  ·  2.00 s")));
    TestEqual(TEXT("loose CAF source"), Rows[3]->Summary, FString(TEXT("Caf  ·  2.00 s")));
    TestEqual(TEXT("package source when archive metadata is absent"), Rows[4]->Summary, FString(TEXT("json  ·  2.00 s")));
    TestTrue(TEXT("boomerang and both tag sets appear"), Rows[1]->Detail.Contains(TEXT("Boomerang")) &&
        Rows[1]->Detail.Contains(TEXT("Deploy")) && Rows[1]->Detail.Contains(TEXT("Powered")));
    TestTrue(TEXT("child owners sorted"), Rows[2]->bHeading && Rows[2]->Owner == TEXT("Alpha"));
    TestEqual(TEXT("grouped row leads with the action and distinct receiver"), Rows[3]->Name, FString(TEXT("Door  ·  Hinge Left")));
    TestEqual(TEXT("same owner and action can identify the other rig"), Rows[4]->Name, FString(TEXT("Door  ·  Hinge Right")));
    Model.Filter(ESCAnimationPage::Clips, TEXT("landing DEPLOY"), Rows);
    if (!TestEqual(TEXT("name and tag tokens match and other headings disappear"), Rows.Num(), 2)) return false;
    TestEqual(TEXT("filter preserves catalogue index"), Rows[1]->Index, 1);
    Model.Filter(ESCAnimationPage::Fragments, TEXT("Open"), Rows);
    if (!TestEqual(TEXT("fragment lists separate owners and disjoint receivers"), Rows.Num(), 5)) return false;
    TestTrue(TEXT("fragment actions carry the same receiver labels"), Rows[1]->Name.EndsWith(TEXT("Hinge Left")) &&
        Rows[2]->Name.EndsWith(TEXT("Hinge Right")));
    Model.Filter(ESCAnimationPage::Lights, TEXT("aux"), Rows);
    if (!TestEqual(TEXT("authored light state with heading"), Rows.Num(), 2)) return false;
    TestEqual(TEXT("light state key"), Rows[1]->Tag, FName(TEXT("auxiliary")));
    Clips[2].ReceiverPorts = {TEXT("wing/left")};
    Clips[3].ReceiverPorts = {TEXT("wing/right")};
    Clips[3].Bindings[0].Mesh = Clips[2].Bindings[0].Mesh;
    Model.Build(Clips, {}, TEXT("ship"));
    Model.Filter(ESCAnimationPage::Fragments, TEXT("Open Alpha"), Rows);
    if (TestEqual(TEXT("same mesh at two ports has two fragment rows"), Rows.Num(), 3))
        TestTrue(TEXT("fragment rows identify the receiving ports"), Rows[1]->Name.EndsWith(TEXT("wing/left")) &&
            Rows[2]->Name.EndsWith(TEXT("wing/right")));
    Model.Build({}, {}, TEXT("Other ship"));
    Model.Filter(ESCAnimationPage::Clips, TEXT(""), Rows);
    TestTrue(TEXT("replacement clears the model"), Rows.IsEmpty());
    return true;
}
#endif
