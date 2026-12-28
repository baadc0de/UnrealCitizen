// Paints (tint system): which instances a paint touches and what it puts on them (FSCSceneManifest::PaintTarget).
#include "SCSceneManifest.h"
#include "SCVehicle.h"
#include "UObject/Package.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPaintTarget, "SCBridge.Paint.Target", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPaintTarget::RunTest(const FString&)
{
    FSCSceneManifest M;
    M.Root.MaterialSidecar = TEXT("Data/ship/hull_TEX0.materials.json");
    M.Root.PaletteId = TEXT("palette/ship");
    M.Root.bFollowsRootLook = true;
    FSCPaintVariant Livery;
    Livery.SubgeometryTag = TEXT("Paint_Red");
    Livery.PaletteId = TEXT("palette/ship_red");
    Livery.ExteriorSidecar = TEXT("Data/ship/hull_red_TEX0.materials.json");
    FSCPaintVariant Recolour;
    Recolour.SubgeometryTag = TEXT("Paint_Blue");
    Recolour.PaletteId = TEXT("palette/ship_blue"); // a palette-only paint keeps every material file
    M.Paints = {Livery, Recolour};

    FSCSceneInstance Hull = M.Root;
    FSCSceneInstance Turret; // follows the ship's look, with a material file of its own
    Turret.MaterialSidecar = TEXT("Data/turret_TEX0.materials.json");
    Turret.PaletteId = TEXT("palette/ship");
    Turret.bFollowsRootLook = true;
    FSCSceneInstance Wing = Turret; // follows, drawn with the hull's material file
    Wing.MaterialSidecar = M.Root.MaterialSidecar;
    FSCSceneInstance Nozzle; // does not follow: no paint touches it, though its material file and palette are the ship's
    Nozzle.MaterialSidecar = M.Root.MaterialSidecar;
    Nozzle.PaletteId = TEXT("palette/ship");
    FSCSceneInstance Door = Nozzle; // does not follow, but its record has a look for one of the paints
    Door.PaintLooks = {{TEXT("paint_red"), TEXT("Data/door_red_TEX0.materials.json"), TEXT("palette/door_red")}};
    FSCSceneInstance Mount = Turret; // follows, and its record's own look for a paint comes first
    Mount.PaintLooks = {{TEXT("Paint_Blue"), Mount.MaterialSidecar, TEXT("palette/mount_blue")}};

    FString Sidecar, Palette;
    TestTrue(TEXT("hull takes the livery"), M.PaintTarget(Hull, 0, Sidecar, Palette));
    TestEqual(TEXT("hull material file"), Sidecar, Livery.ExteriorSidecar);
    TestEqual(TEXT("hull palette"), Palette, Livery.PaletteId);
    TestTrue(TEXT("hull takes the recolour"), M.PaintTarget(Hull, 1, Sidecar, Palette));
    TestEqual(TEXT("recolour keeps the hull file"), Sidecar, M.Root.MaterialSidecar);
    TestEqual(TEXT("recolour palette"), Palette, Recolour.PaletteId);
    TestTrue(TEXT("follower"), M.PaintTarget(Turret, 0, Sidecar, Palette));
    TestEqual(TEXT("follower keeps its file"), Sidecar, Turret.MaterialSidecar);
    TestEqual(TEXT("follower palette"), Palette, Livery.PaletteId);
    TestTrue(TEXT("follower on the hull's file"), M.PaintTarget(Wing, 0, Sidecar, Palette));
    TestEqual(TEXT("its file swaps"), Sidecar, Livery.ExteriorSidecar);
    TestFalse(TEXT("not a follower"), M.PaintTarget(Nozzle, 0, Sidecar, Palette));
    TestTrue(TEXT("own look for the paint"), M.PaintTarget(Door, 0, Sidecar, Palette));
    TestEqual(TEXT("own look: file"), Sidecar, Door.PaintLooks[0].MaterialSidecar);
    TestEqual(TEXT("own look: palette"), Palette, Door.PaintLooks[0].PaletteId);
    TestFalse(TEXT("no own look for the other paint"), M.PaintTarget(Door, 1, Sidecar, Palette));
    TestTrue(TEXT("follower with a look of its own"), M.PaintTarget(Mount, 1, Sidecar, Palette));
    TestEqual(TEXT("its own look wins"), Palette, Mount.PaintLooks[0].PaletteId);
    TestTrue(TEXT("and the ship's under the other paint"), M.PaintTarget(Mount, 0, Sidecar, Palette));
    TestEqual(TEXT("the ship's palette"), Palette, Livery.PaletteId);
    // A ship without a palette (its material file names none either) still gives its paint's.
    M.Root.PaletteId.Reset();
    Hull = M.Root;
    Turret.PaletteId.Reset();
    TestTrue(TEXT("hull without a palette takes the recolour"), M.PaintTarget(Hull, 1, Sidecar, Palette));
    TestEqual(TEXT("its palette"), Palette, Recolour.PaletteId);
    TestTrue(TEXT("so does its follower"), M.PaintTarget(Turret, 1, Sidecar, Palette));
    TestEqual(TEXT("the follower's palette"), Palette, Recolour.PaletteId);
    TestFalse(TEXT("no such paint"), M.PaintTarget(Hull, 2, Sidecar, Palette));
    return true;
}

// A prepared (cooked) vehicle: no paint slots, the paint baked in and kept in ActivePaint (saved with the level). A paint
// request cannot change it and must not be reported as applied (WP-O1 series review).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPaintPreparedVehicle, "SCBridge.Paint.PreparedVehicle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPaintPreparedVehicle::RunTest(const FString&)
{
    ASCVehicle* Ship = NewObject<ASCVehicle>(GetTransientPackage());
    Ship->Manifest.Paints.AddDefaulted(2);
    Ship->Manifest.Paints[1].PaletteId = TEXT("baked");
    Ship->ActivePaint = 1; // as a level prepared with paint 1 loads
    TestFalse(TEXT("the default cannot go on"), Ship->SetPaint(INDEX_NONE));
    TestFalse(TEXT("another paint cannot go on"), Ship->SetPaint(0));
    TestEqual(TEXT("the baked paint is reported"), Ship->GetPaint(), 1);
    const FProperty* Saved = ASCVehicle::StaticClass()->FindPropertyByName(TEXT("ActivePaint"));
    TestTrue(TEXT("the active paint is saved with the actor"), Saved && !Saved->HasAnyPropertyFlags(CPF_Transient));
    ASCVehicle* Plain = NewObject<ASCVehicle>(GetTransientPackage());
    TestTrue(TEXT("a vehicle without paints takes its own paint"), Plain->SetPaint(INDEX_NONE));
    return true;
}
