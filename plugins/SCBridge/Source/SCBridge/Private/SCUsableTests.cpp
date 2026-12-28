// The choices of the usable runtime that need no world (WP-P6-4).
#include "Misc/AutomationTest.h"
#include "SCUsableRuntime.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCUsableEntryTest, "SCBridge.Usable.Entry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCUsableEntryTest::RunTest(const FString&)
{
    // A clip that walks 100 cm forward and turns about ends in the place: it starts 100 cm before it, looking the other way.
    const FTransform Place(FRotator(0, 90, 0), FVector(500, 0, 50)), Motion(FRotator(0, 180, 0), FVector(100, 0, 0));
    const FTransform Start = FSCUsableRuntime::StartOf(Motion, Place);
    TestTrue(TEXT("the motion from the start ends in the place"), (Motion * Start).Equals(Place, .001));
    TestTrue(TEXT("the start: in front of the place, facing it"), Start.GetLocation().Equals(FVector(500, 100, 50), .001) &&
                                                                     Start.GetRotation().GetForwardVector().Equals(FVector(0, -1, 0), .001));
    const TArray<TOptional<FTransform>> Starts = {FTransform(FVector(0, 100, 0)), TOptional<FTransform>(), FTransform(FVector(0, -40, 0))};
    TestEqual(TEXT("the nearest start"), FSCUsableRuntime::Nearest(Starts, FVector::ZeroVector), 2);
    TestEqual(TEXT("... for another place of the player"), FSCUsableRuntime::Nearest(Starts, FVector(0, 80, 0)), 0);
    TestEqual(TEXT("no clip has a start"), FSCUsableRuntime::Nearest({TOptional<FTransform>()}, FVector::ZeroVector), int32(INDEX_NONE));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCUsableRestViewTest, "SCBridge.Usable.RestView", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCUsableRestViewTest::RunTest(const FString&)
{
    FSCUsableSlot Slot;
    TestTrue(TEXT("upright: ahead"), FSCUsableRuntime::RestView(FVector::ForwardVector, Slot).Equals(FRotator::ZeroRotator, .01));
    TestTrue(TEXT("a little past the vertical: up"), FSCUsableRuntime::RestView(FVector(-.2, 0, .98).GetSafeNormal(), Slot).Equals(FRotator(89, 0, 0), .01));
    Slot.MinYaw = -45.0;
    Slot.MaxYaw = 45.0;
    Slot.MaxPitch = 60.0;
    TestTrue(TEXT("within the limits of the place"), FSCUsableRuntime::RestView(FVector(0, .1, 1).GetSafeNormal(), Slot).Equals(FRotator(60, 45, 0), .01));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
