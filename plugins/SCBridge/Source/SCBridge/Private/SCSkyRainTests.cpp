#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Texture.h"
#include "SCSky.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyCanopyRainTest, "SCBridge.Weather.CanopyRain",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCSkyCanopyRainTest::RunTest(const FString&)
{
    TestTrue(TEXT("outer glass at the shelter surface"), FSCSkyShelter::CanopyIsOpen(true, true, 2.f));
    TestFalse(TEXT("inner pane"), FSCSkyShelter::CanopyIsOpen(false, true, 2.f));
    TestFalse(TEXT("40 cm below the roof"), FSCSkyShelter::CanopyIsOpen(true, true, 40.f));
    TestFalse(TEXT("low quality has no shelter capture"), FSCSkyShelter::CanopyIsOpen(true, false, 2.f));

    const FVector Velocity(8000, 0, 0);
    const FVector Up = FVector::UpVector;
    const FVector Normal = FVector(0, 1, 1).GetSafeNormal();
    const auto Flow = [&](const FVector& Air, const FVector& Pane) {
        return FVector::VectorPlaneProject(FSCSkyShelter::CanopyRunDirection(Up, Air), Pane).GetSafeNormal();
    };
    TestTrue(TEXT("at rest, drops run towards gravity"), Flow(FVector::ZeroVector, Normal).Z < -0.5);
    TestTrue(TEXT("30 m/s blends gravity and slipstream"), Flow(Velocity * 0.375, Normal).X < -0.1 &&
        Flow(Velocity * 0.375, Normal).Z < -0.3);
    TestTrue(TEXT("at 80 m/s, drops run aft"), Flow(Velocity, Normal).Equals(-FVector::ForwardVector));
    TestTrue(TEXT("both sides of a tilted pane give the same physical direction"),
        Flow(FVector::ZeroVector, Normal).Equals(Flow(FVector::ZeroVector, -Normal)));
    const UMaterial* Glass = LoadObject<UMaterial>(nullptr, TEXT("/SCBridge/Materials/M_SC_Glass.M_SC_Glass"));
    if (!TestNotNull(TEXT("saved glass master"), Glass)) return false;
#if WITH_EDITOR
    const auto& Expressions = Glass->GetPartial<FMaterialBuildData>().GetExpressionCollection().Expressions;
    const auto* Canopy = Expressions.FindByPredicate([](const UMaterialExpression* Expr) {
        const auto* Custom = Cast<UMaterialExpressionCustom>(Expr);
        return Custom && Custom->Code.Contains(TEXT("OutWater = 0"));
    });
    if (!TestNotNull(TEXT("saved glass includes canopy rain"), Canopy)) return false;
    const auto* CanopyExpression = CastChecked<UMaterialExpressionCustom>(*Canopy);
    const FString& Code = CanopyExpression->Code;
    TestTrue(TEXT("dry, inner and Low panes branch before the shelter sample"),
        Code.Find(TEXT("|| Active <= 0.5 || Axis < 0.5")) < Code.Find(TEXT("Shelter.SampleLevel")) &&
        Code.Contains(TEXT("if (depth - roof > Bias) return 0")));
    const auto* Beads = CanopyExpression->Inputs.FindByPredicate([](const FCustomInput& Input) {
        return Input.InputName == TEXT("Beads");
    });
    const auto* Atlas = Beads ? Cast<UMaterialExpressionTextureObject>(Beads->Input.Expression) : nullptr;
    TestTrue(TEXT("canopy samples the generated lens atlas after the roof check"),
        Atlas && GetNameSafe(Atlas->Texture) == TEXT("T_SC_CanopyBeads") &&
        Code.Find(TEXT("Beads.Sample")) > Code.Find(TEXT("if (depth - roof > Bias) return 0")));
    const int32 TrimGuard = Code.Find(TEXT("if (clearance < 25) return float4(0, 0, 0, paneWet)"));
    TestTrue(TEXT("trim close behind the glass suppresses wet optics"),
        TrimGuard != INDEX_NONE && TrimGuard < Code.Find(TEXT("Beads.Sample")));
#endif
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSkyRainShaftsTest, "SCBridge.Weather.RainShafts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCSkyRainShaftsTest::RunTest(const FString&)
{
    TestEqual(TEXT("a gap gives no rain"), FSCSky::RainShaftCloudWeight(0.25f, 0.5f), 0.f);
    TestEqual(TEXT("a thin cloud gives no rain"), FSCSky::RainShaftCloudWeight(0.9f, 0.04f), 0.f);
    TestTrue(TEXT("a deep, covered cloud makes a shaft"), FSCSky::RainShaftCloudWeight(0.9f, 0.65f) > 0.9f);
    TestNotNull(TEXT("saved shaft material"), LoadObject<UMaterial>(
        nullptr, TEXT("/SCBridge/Materials/M_SC_RainShafts.M_SC_RainShafts")));
    return true;
}

#endif
