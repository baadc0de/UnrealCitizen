// SCBridge.Materials.* automation tests: family -> master mapping, parameters and palette routing from the
// checked-in synthetic fixtures (Tests/Fixtures/Materials), master assets, and PNG texture decoding flags.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCMaterialBuilder.h"
#include "SCImportMaterials.h"
#include "SCPackageReader.h"
#include "SCTextureImporter.h"
#include "SCStarEngine.h"
#include "SCViewerSettings.h"
#include "SCLook.h"
#include "SCVehicle.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Interfaces/IPluginManager.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#if WITH_EDITOR
// The material graph (expressions, the root node's inputs) and a constant instance's editing are editor data.
#include "Materials/MaterialEditorBuildData.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionSceneColor.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionSubstrateEngineTypes.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#endif
#include "Modules/ModuleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

namespace
{
// The game's glow rule from the extracted fixture: quadratic for an authored Glow, one scene unit for a placeholder.
float GlowNits(double Glow) { return float(FSCStarEngine::Get().GlowNits(Glow)); }
float UnitGlowNits() { return float(FSCStarEngine::Get().SceneUnitNits); }
FString FixtureDir() { return IPluginManager::Get().FindPlugin(TEXT("SCBridge"))->GetBaseDir() / TEXT("Tests/Fixtures/Materials"); }
bool ReadFixture(FAutomationTestBase& Test, FSCSceneManifest& Manifest)
{
    FSCFolderPackageSource Source(FixtureDir()); FString Error; TArray<FString> Warnings;
    const bool bOK = FSCPackageReader::Read(Source, Manifest, Error, TEXT("scene.json"), &Warnings);
    Test.TestTrue(TEXT("fixture manifest reads: ") + Error, bOK && Manifest.Materials.Num() == 1 && Manifest.Palettes.Num() == 1);
    return bOK && Manifest.Materials.Num() == 1 && Manifest.Palettes.Num() == 1;
}
const FSCMaterialDesc* Find(const TArray<FSCMaterialDesc>& Descs, const TCHAR* Name)
{ return Descs.FindByPredicate([&](const FSCMaterialDesc& D) { return D.Name == Name; }); }
bool Near(const FLinearColor& A, const FLinearColor& B) { return A.Equals(B, 1e-4f); }
/** Every parameter of the description must exist in its master: a MID silently drops a name that its graph lacks, so the
 *  authored value would never reach the shader. Names that are missing are errors, or with bStrict false counted. */
void CheckParameters(FAutomationTestBase& Test, const FSCMaterialDesc& D, bool bStrict, int32& Checked, int32& Dropped)
{
    const FString Path = FSCMaterialBuilder::ParentPath(D.Master, D.Blend, D.bTwoSided);
    UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, *Path);
    if (!Test.TestNotNull(D.Name + TEXT(" parent ") + Path, Parent)) return;
    auto Check = [&](const TCHAR* Kind, const auto& Map, auto Getter)
    {
        TArray<FMaterialParameterInfo> Infos; TArray<FGuid> Ids; (Parent->*Getter)(Infos, Ids);
        for (const auto& KV : Map)
        {
            if (Infos.ContainsByPredicate([&](const FMaterialParameterInfo& I) { return I.Name == KV.Key; })) ++Checked;
            else if (bStrict) Test.AddError(FString::Printf(TEXT("%s %s %s is missing from %s"), *D.Name, Kind, *KV.Key.ToString(), *Path));
            else ++Dropped;
        }
    };
    Check(TEXT("scalar"), D.Scalars, &UMaterialInterface::GetAllScalarParameterInfo);
    Check(TEXT("vector"), D.Vectors, &UMaterialInterface::GetAllVectorParameterInfo);
    Check(TEXT("texture"), D.Textures, &UMaterialInterface::GetAllTextureParameterInfo);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsFamilies, "SCBridge.Materials.FamilyMapping", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsFamilies::RunTest(const FString&)
{
    FSCSceneManifest M; if (!ReadFixture(*this, M)) return false;
    const FSCPalette* Palette = &M.Palettes[0];
    TArray<FSCMaterialDesc> D; for (const auto& Sub : M.Materials[0].Submaterials) D.Add(FSCMaterialBuilder::Describe(Sub, Palette));
    auto Check = [&](const TCHAR* Name, ESCMaster Master, ESCBlend Blend, bool bTwoSided, bool bNonNanite) -> const FSCMaterialDesc*
    {
        const FSCMaterialDesc* X = Find(D, Name);
        if (!TestNotNull(FString(Name), X)) return nullptr;
        TestEqual(FString(Name) + TEXT(" master"), int32(X->Master), int32(Master));
        TestEqual(FString(Name) + TEXT(" blend"), int32(X->Blend), int32(Blend));
        TestEqual(FString(Name) + TEXT(" two-sided"), X->bTwoSided, bTwoSided);
        TestEqual(FString(Name) + TEXT(" non-Nanite (D6)"), X->bNonNanite, bNonNanite);
        return X;
    };
    if (auto* X = Check(TEXT("illum_spec"), ESCMaster::Illum, ESCBlend::Opaque, false, false))
    {
        TestTrue(TEXT("diffuse colour"), Near(X->Vectors[TEXT("DiffuseColor")], FLinearColor(0.5f, 0.25f, 1.f)));
        TestTrue(TEXT("F0 = authored specular colour"), Near(X->Vectors[TEXT("SpecularColor")], FLinearColor(0.9f, 0.6f, 0.3f)));
        TestEqual(TEXT("diffuse sRGB"), int32(X->Textures[TEXT("DiffuseMap")].Role), int32(ESCTextureRole::Color));
        TestEqual(TEXT("DDNA normal"), int32(X->Textures[TEXT("NormalGlossMap")].Role), int32(ESCTextureRole::Normal));
        TestEqual(TEXT("derived roughness paired by source_path"), X->Textures[TEXT("SmoothnessMap")].Path, FString(TEXT("tex/illum_ddna_smoothness.dds")));
        TestEqual(TEXT("roughness linear"), int32(X->Textures[TEXT("SmoothnessMap")].Role), int32(ESCTextureRole::Linear));
        TestEqual(TEXT("spec map colour"), int32(X->Textures[TEXT("SpecularMap")].Role), int32(ESCTextureRole::Color));
        TestEqual(TEXT("uses roughness map"), X->Scalars[TEXT("UseSmoothnessMap")], 1.f);
        TestEqual(TEXT("gloss = shininess / 255"), X->Scalars[TEXT("GlossMult")], 0.8f);
        TestEqual(TEXT("no glow"), X->Scalars[TEXT("EmissiveStrength")], 0.f);
    }
    if (auto* X = Check(TEXT("illum_second_blend"), ESCMaster::IllumBlend, ESCBlend::Opaque, false, false))
    {
        TestEqual(TEXT("second diffuse"), X->Textures.FindRef(TEXT("BlendDiffuseMap")).Path, FString(TEXT("tex/second.png")));
        TestEqual(TEXT("second normal"), X->Textures.FindRef(TEXT("BlendNormalGlossMap")).Path, FString(TEXT("tex/second_ddna.dds")));
        TestEqual(TEXT("second gloss"), X->Textures.FindRef(TEXT("BlendSmoothnessMap")).Path, FString(TEXT("tex/second_smoothness.dds")));
        TestEqual(TEXT("second specular"), X->Textures.FindRef(TEXT("BlendSpecularMap")).Path, FString(TEXT("tex/second_spec.png")));
        TestEqual(TEXT("blend mask"), X->Textures.FindRef(TEXT("BlendMaskMap")).Path, FString(TEXT("tex/second_mask.dds")));
        TestEqual(TEXT("blend factor"), X->Scalars.FindRef(TEXT("BlendFactor")), 2.f);
        TestEqual(TEXT("blend falloff"), X->Scalars.FindRef(TEXT("BlendFalloff")), 0.75f);
        TestEqual(TEXT("second layer tiling"), X->Scalars.FindRef(TEXT("BlendTiling")), 3.f);
        TestEqual(TEXT("mask tiling"), X->Scalars.FindRef(TEXT("BlendMaskTiling")), 4.f);
        TestEqual(TEXT("second gloss scale"), X->Scalars.FindRef(TEXT("BlendGlossMult")), 0.8f);
        TestEqual(TEXT("vertex alpha blends the layer, not opacity"), X->Scalars.FindRef(TEXT("UseVertexAlpha"), -1.f), 0.f);
        TestTrue(TEXT("second diffuse tint"), Near(X->Vectors.FindRef(TEXT("BlendDiffuseColor")), FLinearColor(0.5f, 0.25f, 1.f)));
    }
    if (auto* X = Check(TEXT("illum_masked_glow"), ESCMaster::Illum, ESCBlend::Masked, false, false))
    {
        TestEqual(TEXT("alpha test"), X->Scalars[TEXT("AlphaTest")], 0.25f);
        TestTrue(TEXT("emissive colour"), Near(X->Vectors[TEXT("EmissiveColor")], FLinearColor(2.f, 1.f, 0.5f)));
        TestEqual(TEXT("glow: MaterialGlowToLinearGlow in cd/m2"), X->Scalars[TEXT("EmissiveStrength")], GlowNits(3.f));
        TestEqual(TEXT("authored Shininess=255 used as authored (no placeholder substitution)"), X->Scalars[TEXT("Smoothness")], 1.f);
        TestEqual(TEXT("masked parent"), FSCMaterialBuilder::ParentPath(X->Master, X->Blend, X->bTwoSided),
            FString(TEXT("/SCBridge/Materials/MI_SC_Illum_Masked.MI_SC_Illum_Masked")));
    }
    if (auto* X = Check(TEXT("illum_decal_sheet"), ESCMaster::MeshDecal, ESCBlend::Translucent, true, true))
    {
        // Illum.cfx %VERTCOLORS on an Illum decal: the Illum rule, not MeshDecal's vertex wear (WP-U2c).
        TestEqual(TEXT("Illum decal: vertex colour multiplies albedo"), X->Scalars.FindRef(TEXT("VertexColorMode"), -1.f), 1.f);
        TestEqual(TEXT("Illum decal: no MeshDecal vertex wear"), X->Scalars.FindRef(TEXT("UseVertexColors"), -1.f), 0.f);
    }
    // Illum.cfx %VERTCOLORS (WP-U2c): albedo and glow x vertex rgb (mode 1); under %USE_DAMAGE_MAP x vertex blue, the
    // glow by green (mode 2); blending opacity x vertex alpha unless %BLENDLAYER. No token, no vertex colour.
    if (const FSCMaterialDesc* X = Find(D, TEXT("illum_spec")))
    {
        TestEqual(TEXT("Illum: vertex rgb"), X->Scalars.FindRef(TEXT("VertexColorMode"), -1.f), 1.f);
        TestEqual(TEXT("Illum: vertex alpha scales opacity"), X->Scalars.FindRef(TEXT("UseVertexAlpha"), -1.f), 1.f);
    }
    if (const FSCMaterialDesc* X = Find(D, TEXT("emissives_like")))
        TestEqual(TEXT("Illum with a damage map: vertex blue is AO"), X->Scalars.FindRef(TEXT("VertexColorMode"), -1.f), 2.f);
    if (const FSCMaterialDesc* X = Find(D, TEXT("illum_masked_glow")))
        TestEqual(TEXT("Illum without %VERTCOLORS: none"), X->Scalars.FindRef(TEXT("VertexColorMode"), -1.f), 0.f);
    if (auto* X = Check(TEXT("hard_primary"), ESCMaster::HardSurface, ESCBlend::Opaque, false, false))
    {
        // snapshot diffuse x layer tint x palette secondary.
        TestTrue(TEXT("layer tint x palette"), Near(X->Vectors[TEXT("Layer0Tint")], FLinearColor(0.25f, 0.25f, 0.125f)));
        TestEqual(TEXT("layer tiling"), X->Scalars[TEXT("Layer0Tiling")], 2.f);
        // paletteLib ApplyPaletteParams, TintMode 0 (diffuse and specular): gloss x palette gloss, F0 = palette specular.
        TestEqual(TEXT("layer gloss x palette gloss"), X->Scalars[TEXT("Layer0GlossMult")], 0.5f * 0.8f);
        TestTrue(TEXT("layer F0 = palette specular"), Near(X->Vectors[TEXT("Layer0Specular")], FLinearColor(0.1f, 0.2f, 0.3f)));
        TestFalse(TEXT("wear layer is not a base layer"), X->Scalars.Contains(TEXT("Layer1Tiling")));
        TestEqual(TEXT("layer roughness"), X->Textures[TEXT("Layer0SmoothnessMap")].Path, FString(TEXT("tex/Primary_ddna_smoothness.dds")));
        // HardSurface.cfx macro surface: %MACRO_NORMAL_MAP = TexSlot3 (+ gloss in its alpha), %MACRO_AO_MAP = TexSlot1,
        // both at baseTC x MacroTiling.
        TestEqual(TEXT("macro normal"), X->Textures[TEXT("MacroNormalMap")].Path, FString(TEXT("tex/hard_macro_ddna.png")));
        TestEqual(TEXT("macro normal role"), int32(X->Textures[TEXT("MacroNormalMap")].Role), int32(ESCTextureRole::Normal));
        TestEqual(TEXT("macro gloss"), X->Textures[TEXT("MacroSmoothnessMap")].Path, FString(TEXT("tex/hard_macro_ddna_smoothness.dds")));
        TestEqual(TEXT("macro gloss on"), X->Scalars[TEXT("UseMacroGloss")], 1.f);
        TestEqual(TEXT("macro tiling"), X->Scalars[TEXT("MacroTiling")], 3.f);
        TestEqual(TEXT("macro AO is TexSlot1 under %MACRO_AO_MAP"), X->Textures[TEXT("MacroAOMap")].Path, FString(TEXT("tex/hard_macro_ao.png")));
        TestEqual(TEXT("macro AO is data, not colour"), int32(X->Textures[TEXT("MacroAOMap")].Role), int32(ESCTextureRole::Linear));
        TestFalse(TEXT("HardSurface has no HAL map"), X->Textures.Contains(TEXT("HalMap")));
        // Static wear (HardSurface.cfx CalcAlphas_BlendBased + BlendLayers_SeparatePrimaryAndWear under %WEAR_LAYER).
        TestEqual(TEXT("%VERTCOLORS: vertex glow / AO / wear are read"), X->Scalars[TEXT("UseVertexColors")], 1.f);
        TestEqual(TEXT("wear amount base"), X->Scalars[TEXT("WearBlendBase")], 0.25f);
        TestEqual(TEXT("blend map = Primary layer TexSlot8"), X->Textures[TEXT("WearBlendMap")].Path, FString(TEXT("tex/Primary_blend.png")));
        TestEqual(TEXT("blend map is data"), int32(X->Textures[TEXT("WearBlendMap")].Role), int32(ESCTextureRole::Linear));
        TestEqual(TEXT("blend softness = Primary WearDirtBlendFalloff"), X->Scalars[TEXT("WearFalloff")], 0.25f);
        TestEqual(TEXT("Primary ShadingModel 2 = paint"), X->Scalars[TEXT("WearPaint")], 1.f);
        TestEqual(TEXT("not cloth"), X->Scalars[TEXT("WearCloth")], 0.f);
        TestEqual(TEXT("worn paint binds the hue table"), X->Textures.FindRef(TEXT("HueLUT")).Path, FSCStarEngine::Get().HueLUT);
        TestFalse(TEXT("paint hue no longer warns"), X->Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("complement hue")); }));
        TestEqual(TEXT("wear layer diffuse"), X->Textures[TEXT("WearDiffuseMap")].Path, FString(TEXT("tex/Wear_diff.png")));
        TestEqual(TEXT("wear layer gloss"), X->Textures[TEXT("WearSmoothnessMap")].Path, FString(TEXT("tex/Wear_ddna_smoothness.dds")));
        TestTrue(TEXT("wear layer tint x palette"), Near(X->Vectors[TEXT("WearTint")], FLinearColor(0.5f, 0.5f, 0.25f)));
        TestTrue(TEXT("wear layer F0 = palette specular"), Near(X->Vectors[TEXT("WearSpecular")], FLinearColor(0.1f, 0.2f, 0.3f)));
        TestFalse(TEXT("no exporter metallic: the energy split is in the master"), X->Scalars.Contains(TEXT("WearMetallic")) || X->Scalars.Contains(TEXT("Layer0Metallic")));
        TestEqual(TEXT("wear layer tiling"), X->Scalars[TEXT("WearTiling")], 1.f);
        TestEqual(TEXT("wear layer gloss x palette gloss"), X->Scalars[TEXT("WearGlossMult")], 0.5f * 0.8f);
        TestEqual(TEXT("%USE_SPECULAR_MAPS: Primary TexSlot6"), X->Textures[TEXT("Layer0SpecularMap")].Path, FString(TEXT("tex/Primary_spec.png")));
        TestEqual(TEXT("%USE_SPECULAR_MAPS: Wear TexSlot6"), X->Textures[TEXT("WearSpecularMap")].Path, FString(TEXT("tex/Wear_spec.png")));
        TestEqual(TEXT("spec map is colour"), int32(X->Textures[TEXT("WearSpecularMap")].Role), int32(ESCTextureRole::Color));
        TestTrue(TEXT("sampled spec maps are not folded into F0"), X->VectorMeans.IsEmpty());
    }
    if (auto* X = Check(TEXT("hard_wear_tinted"), ESCMaster::HardSurface, ESCBlend::Opaque, false, false))
    {
        // No %WEAR_LAYER: BlendLayers_TintedPrimaryWear = the Primary maps with LayerAttribs_ApplyWearTints.
        TestEqual(TEXT("no %VERTCOLORS"), X->Scalars[TEXT("UseVertexColors")], 0.f);
        TestEqual(TEXT("tinted wear base"), X->Scalars[TEXT("WearBlendBase")], 0.4f);
        TestEqual(TEXT("tinted wear diffuse = Primary diffuse"), X->Textures[TEXT("WearDiffuseMap")].Path, X->Textures[TEXT("Layer0DiffuseMap")].Path);
        TestEqual(TEXT("tinted wear normal = Primary normal"), X->Textures[TEXT("WearNormalGlossMap")].Path, X->Textures[TEXT("Layer0NormalGlossMap")].Path);
        TestEqual(TEXT("tinted wear gloss map = Primary gloss map"), X->Textures[TEXT("WearSmoothnessMap")].Path, X->Textures[TEXT("Layer0SmoothnessMap")].Path);
        TestTrue(TEXT("WearDiffuseColor x WearTint"), Near(X->Vectors[TEXT("WearTint")], FLinearColor(0.25f, 0.5f, 0.5f)));
        TestTrue(TEXT("F0 = WearSpecularColor"), Near(X->Vectors[TEXT("WearSpecular")], FLinearColor(0.2f, 0.2f, 0.2f)));
        TestFalse(TEXT("tinted wear has no exporter metallic"), X->Scalars.Contains(TEXT("WearMetallic")));
        TestEqual(TEXT("tinted wear tiling = Primary tiling"), X->Scalars[TEXT("WearTiling")], 3.f);
        TestEqual(TEXT("WearGlossiness x WearGloss"), X->Scalars[TEXT("WearGlossMult")], 0.25f);
        TestEqual(TEXT("tinted wear uses the Primary gloss map"), X->Scalars[TEXT("WearUseSmoothnessMap")], 1.f);
        TestEqual(TEXT("ShadingModel 0: no paint remap"), X->Scalars[TEXT("WearPaint")], 0.f);
        TestFalse(TEXT("no %USE_SPECULAR_MAPS: TexSlot6 is not sampled"), X->Textures.Contains(TEXT("Layer0SpecularMap")) || X->Textures.Contains(TEXT("WearSpecularMap")));
        // UseLayerSpecMap = false: the spec map's mean colour scales the layer F0 instead (and the tinted wear F0,
        // whose surface is the Primary layer's textures).
        const FSCTextureKey* Fold = X->VectorMeans.Find(TEXT("Layer0Specular"));
        const FSCTextureKey* WearFold = X->VectorMeans.Find(TEXT("WearSpecular"));
        TestTrue(TEXT("unsampled spec map: mean x Primary F0"), Fold && Fold->Path == TEXT("tex/tinted_spec.png") && Fold->Role == ESCTextureRole::Color);
        TestTrue(TEXT("unsampled spec map: mean x tinted wear F0"), WearFold && *WearFold == *Fold);
        TestEqual(TEXT("nothing else is folded"), X->VectorMeans.Num(), 2);
    }
    for (const TCHAR* Name : { TEXT("hard_wear_no_blend_map"), TEXT("hard_wear_no_tints") })
        if (auto* X = Check(Name, ESCMaster::HardSurface, ESCBlend::Opaque, false, false))
        {
            // A missing input is reported and leaves wear off; no shader default is guessed.
            TestEqual(FString(Name) + TEXT(": wear off"), X->Scalars[TEXT("WearBlendBase")], 0.f);
            TestTrue(FString(Name) + TEXT(": reported"), X->Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("WearBlendBase")); }));
            TestFalse(FString(Name) + TEXT(": no wear parameters"), X->Textures.Contains(TEXT("WearBlendMap")) || X->Vectors.Contains(TEXT("WearTint")));
        }
    if (auto* X = Check(TEXT("blend4"), ESCMaster::Layered, ESCBlend::Opaque, false, false))
    {
        // Layer TintMode 1 (diffuse only): palette diffuse and gloss, the layer keeps its own specular.
        TestTrue(TEXT("layer 0 palette primary"), Near(X->Vectors[TEXT("Layer0Tint")], FLinearColor(0.2f, 0.4f, 0.6f)));
        TestTrue(TEXT("layer 0 diffuse-only keeps the layer F0"), Near(X->Vectors[TEXT("Layer0Specular")], FLinearColor(0.04f, 0.04f, 0.04f)));
        TestEqual(TEXT("layer 0 gloss x palette gloss"), X->Scalars[TEXT("Layer0GlossMult")], 0.5f);
        TestTrue(TEXT("layer 1 unrouted"), Near(X->Vectors[TEXT("Layer1Tint")], FLinearColor::White));
        TestTrue(TEXT("layer 1 F0"), Near(X->Vectors[TEXT("Layer1Specular")], FLinearColor(0.9f, 0.9f, 0.9f)));
        TestEqual(TEXT("layer 1 gloss unscaled"), X->Scalars[TEXT("Layer1GlossMult")], 1.f);
        // Layer TintMode 2 (specular only): no palette diffuse, F0 = palette specular.
        TestTrue(TEXT("layer 2 specular-only keeps its diffuse"), Near(X->Vectors[TEXT("Layer2Tint")], FLinearColor::White));
        TestTrue(TEXT("layer 2 F0 = palette tertiary specular"), Near(X->Vectors[TEXT("Layer2Specular")], FLinearColor(0.6f, 0.5f, 0.4f)));
        // A palette value the export does not carry is reported and leaves the layer's own value.
        TestEqual(TEXT("layer 2 gloss not scaled without a palette gloss"), X->Scalars[TEXT("Layer2GlossMult")], 1.f);
        TestTrue(TEXT("missing palette gloss reported"), X->Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("tertiary has no gloss")); }));
        TestFalse(TEXT("no exporter metallic"), X->Scalars.Contains(TEXT("Layer1Metallic")));
        TestFalse(TEXT("layer without textures has no maps"), X->Textures.Contains(TEXT("Layer3DiffuseMap")));
        TestEqual(TEXT("blend mask"), X->Textures[TEXT("BlendMaskMap")].Path, FString(TEXT("tex/blend.png")));
        TestEqual(TEXT("blend mask on"), X->Scalars[TEXT("UseBlendMask")], 1.f);
        TestEqual(TEXT("blend map tiling"), X->Scalars[TEXT("BlendMaskTiling")], 3.f);
        // LayerBlend_V2.cfx: %NORMAL_MAP = material-level TexSlot3 over all layers (TexSlot2 is the POM decal normal),
        // untiled; TexSlot13 = hue / AO / luminance control, sampled unconditionally.
        TestEqual(TEXT("macro normal is TexSlot3, not the lowest normal slot"), X->Textures[TEXT("MacroNormalMap")].Path, FString(TEXT("tex/blend_macro_ddna.png")));
        TestEqual(TEXT("macro gloss"), X->Textures[TEXT("MacroSmoothnessMap")].Path, FString(TEXT("tex/blend_macro_ddna_smoothness.dds")));
        TestEqual(TEXT("macro gloss on"), X->Scalars[TEXT("UseMacroGloss")], 1.f);
        TestEqual(TEXT("LayerBlend macro maps are untiled"), X->Scalars[TEXT("MacroTiling")], 1.f);
        TestEqual(TEXT("HAL map"), X->Textures[TEXT("HalMap")].Path, FString(TEXT("tex/blend_hal.png")));
        TestEqual(TEXT("HAL is data, not colour"), int32(X->Textures[TEXT("HalMap")].Role), int32(ESCTextureRole::Linear));
        TestEqual(TEXT("HAL on"), X->Scalars[TEXT("UseHalMap")], 1.f);
        TestEqual(TEXT("HAL binds the same hue table"), X->Textures.FindRef(TEXT("HueLUT")).Path, FSCStarEngine::Get().HueLUT);
        TestFalse(TEXT("LayerBlend has no macro AO map"), X->Textures.Contains(TEXT("MacroAOMap")));
        // LayerBlend_V2.cfx: WearMap (TexSlot11, R = wear/curvature) is the dirt blend map; %WEAR_DIRT_AO_VERTEX adds
        // vertex wear (R -> dirt) and vertex AO (B) (WP-U2b).
        TestEqual(TEXT("wear map is TexSlot11"), X->Textures.Contains(TEXT("WearMap")) ? X->Textures[TEXT("WearMap")].Path : FString(), FString(TEXT("tex/wear.png")));
        TestEqual(TEXT("wear map is data"), X->Textures.Contains(TEXT("WearMap")) ? int32(X->Textures[TEXT("WearMap")].Role) : -1, int32(ESCTextureRole::Linear));
        TestEqual(TEXT("vertex wear/dirt/AO on with the token"), X->Scalars.FindRef(TEXT("UseWearDirtAOVertex"), -1.f), 1.f);
        // GetAlphaBlendDetailMaps: the engine detail map from the render fixture, at baseUV x detailScale.
        TestEqual(TEXT("dirt detail map from the fixture"), X->Textures.Contains(TEXT("DirtDetailMap")) ? X->Textures[TEXT("DirtDetailMap")].Path : FString(),
                  FSCStarEngine::Get().WearDirtFrostDetailMap);
        TestEqual(TEXT("dirt detail scale from the fixture"), X->Scalars.FindRef(TEXT("DirtDetailScale"), -1.f), float(FSCStarEngine::Get().DirtDetailScale));
        TestEqual(TEXT("dirt details on"), X->Scalars.FindRef(TEXT("UseDirtDetail"), -1.f), 1.f);
    }
    {
        // A palette without `finish` (an export older than the field): both halves are reported, layer values stay.
        FSCPalette Bare = *Palette;
        TSharedPtr<FJsonObject> Json; TestTrue(TEXT("palette json"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Bare.Json), Json) && Json);
        if (Json) { Json->RemoveField(TEXT("finish")); Bare.Json.Reset(); FJsonSerializer::Serialize(Json.ToSharedRef(), TJsonWriterFactory<>::Create(&Bare.Json)); }
        const FSCSubmaterial* Sub = M.Materials[0].Submaterials.FindByPredicate([](const FSCSubmaterial& S) { return S.Name == TEXT("hard_primary"); });
        if (TestNotNull(TEXT("hard_primary submaterial"), Sub))
        {
            const FSCMaterialDesc X = FSCMaterialBuilder::Describe(*Sub, &Bare);
            TestTrue(TEXT("no finish: palette diffuse still applies"), Near(X.Vectors[TEXT("Layer0Tint")], FLinearColor(0.25f, 0.25f, 0.125f)));
            TestTrue(TEXT("no finish: layer F0 kept"), Near(X.Vectors[TEXT("Layer0Specular")], FLinearColor(0.04f, 0.04f, 0.04f)));
            TestEqual(TEXT("no finish: gloss unscaled"), X.Scalars[TEXT("Layer0GlossMult")], 0.5f);
            TestTrue(TEXT("no finish: specular reported"), X.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("no specular tint")); }));
            TestTrue(TEXT("no finish: gloss reported"), X.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("no gloss")); }));
        }
    }
    if (auto* X = Check(TEXT("blend1"), ESCMaster::Layered, ESCBlend::Opaque, false, false))
    {
        TestEqual(TEXT("unused slots repeat the last base layer"), X->Scalars[TEXT("Layer3Tiling")], 8.f);
        TestEqual(TEXT("repeated texture"), X->Textures[TEXT("Layer2DiffuseMap")].Path, FString(TEXT("tex/BaseLayer1_diff.png")));
        // LayerBlend_V2 has no layer spec sampler: a layer's TexSlot6 is never bound, its mean scales the layer F0.
        const FSCTextureKey* Fold = X->VectorMeans.Find(TEXT("Layer0Specular"));
        TestTrue(TEXT("LayerBlend spec map: mean x layer F0"), Fold && Fold->Path == TEXT("tex/BaseLayer1_spec.png"));
        TestTrue(TEXT("repeated layers repeat the fold"), X->VectorMeans.Contains(TEXT("Layer3Specular")));
        TestFalse(TEXT("LayerBlend spec map is not a texture parameter"), X->Textures.Contains(TEXT("Layer0SpecularMap")));
        TestEqual(TEXT("no mask -> layer 0"), X->Scalars[TEXT("UseBlendMask")], 0.f);
        TestFalse(TEXT("no macro normal"), X->Textures.Contains(TEXT("MacroNormalMap")));
        TestEqual(TEXT("no macro gloss"), X->Scalars[TEXT("UseMacroGloss")], 0.f);
        TestEqual(TEXT("no HAL"), X->Scalars[TEXT("UseHalMap")], 0.f);
        TestFalse(TEXT("no HAL needs no hue table"), X->Textures.Contains(TEXT("HueLUT")));
        TestFalse(TEXT("no wear map"), X->Textures.Contains(TEXT("WearMap")));
        TestEqual(TEXT("no vertex wear/dirt/AO without the token"), X->Scalars.FindRef(TEXT("UseWearDirtAOVertex"), -1.f), 0.f);
    }
    if (auto* X = Check(TEXT("blend_palette_fold"), ESCMaster::Layered, ESCBlend::Opaque, false, false))
    {
        // paletteLib ApplyPaletteParams: `Smoothness *= layerGloss * gloss` is unconditional, so the palette gloss
        // (0.8) and the layer GlossMult (0.5) also scale the Shininess of a layer without a gloss map.
        TestEqual(TEXT("no gloss map"), X->Scalars[TEXT("Layer0UseSmoothnessMap")], 0.f);
        TestEqual(TEXT("Shininess x layer gloss x palette gloss"), X->Scalars[TEXT("Layer0Smoothness")], 0.6f * 0.5f * 0.8f);
        // The sampling shader multiplies the spec map (LayerAttribs_ReadSpecular) before ApplyTintsAndPalette picks
        // the palette or the layer specular, so the map scales whichever F0 the palette rule selects: the mean
        // stands in for the sample and folds into the palette specular too.
        TestTrue(TEXT("TintMode 0: F0 = palette specular"), Near(X->Vectors[TEXT("Layer0Specular")], FLinearColor(0.1f, 0.2f, 0.3f)));
        const FSCTextureKey* Fold = X->VectorMeans.Find(TEXT("Layer0Specular"));
        TestTrue(TEXT("unsampled spec map: mean x palette-selected F0"), Fold && Fold->Path == TEXT("tex/BaseLayer1_spec.png"));
        if (Fold)
        {
            FSCMaterialDesc Folded = *X;
            FSCMaterialBuilder::ApplyTextureMeans(Folded, {{*Fold, FLinearColor(0.5f, 0.5f, 0.25f)}});
            TestTrue(TEXT("palette specular x spec map mean"), Near(Folded.Vectors[TEXT("Layer0Specular")], FLinearColor(0.05f, 0.1f, 0.075f)));
        }
    }
    // GlassPBR (glassLib.cfib GlassShared): the transmissive colour is MatDifColor, moved to the palette glass entry
    // by GlassTintStrength only under %USE_TINT_PALETTE; reflectance is MatSpecColor.r; the authored Opacity is never
    // read. Thickness (layer Height) is the vertex blue channel under %PER_VERTEX_CURVATURE times the %HEIGHT_MAP.
    const FSCStarEngine& Star = FSCStarEngine::Get();
    auto GlassRule = [&](const FSCMaterialDesc& X, bool bVertexHeight, bool bVertexTint, bool bHeightMap, bool bTintMap, bool bThinFilm)
    {
        // Without %THIN_FILM the game's Fresnel is lerp(Reflectance, 1, Schlick): the master must bypass UE's thin-film
        // node, which is not an identity at zero thickness (it adds a film interface and raises F0 several-fold).
        TestEqual(X.Name + TEXT(" %THIN_FILM switches the film"), X.Scalars.FindRef(TEXT("UseThinFilm"), -1.f), bThinFilm ? 1.f : 0.f);
        TestEqual(X.Name + TEXT(" density scale is the game's"), X.Scalars[TEXT("GlassDensityScale")], float(Star.GlassDensityScale));
        TestEqual(X.Name + TEXT(" colour floor is the game's"), X.Scalars[TEXT("GlassColorFloor")], float(Star.GlassColourFloor));
        TestEqual(X.Name + TEXT(" vertex height bias is the game's"), X.Scalars[TEXT("GlassVertexHeightBias")], float(Star.GlassVertexHeightBias));
        TestEqual(X.Name + TEXT(" vertex height scale is the game's"), X.Scalars[TEXT("GlassVertexHeightScale")], float(Star.GlassVertexHeightScale));
        TestEqual(X.Name + TEXT(" height clip is the game's"), X.Scalars[TEXT("GlassHeightClip")], float(Star.GlassHeightClip));
        TestEqual(X.Name + TEXT(" %PER_VERTEX_CURVATURE"), X.Scalars[TEXT("UseVertexHeight")], bVertexHeight ? 1.f : 0.f);
        TestEqual(X.Name + TEXT(" %PER_VERTEX_TINT"), X.Scalars[TEXT("UseVertexTint")], bVertexTint ? 1.f : 0.f);
        TestEqual(X.Name + TEXT(" %HEIGHT_MAP"), X.Scalars[TEXT("UseHeightMap")], bHeightMap ? 1.f : 0.f);
        TestEqual(X.Name + TEXT(" %TINT_MAP"), X.Scalars[TEXT("UseTintMap")], bTintMap ? 1.f : 0.f);
        TestFalse(X.Name + TEXT(" authored Opacity is not glass coverage"), X.Scalars.Contains(TEXT("Opacity")));
        TestFalse(X.Name + TEXT(" no tint lerp left to the master"), X.Scalars.Contains(TEXT("GlassTintStrength")) || X.Vectors.Contains(TEXT("GlassTint")));
        // glassUV = baseUV * GlassTiling, then v * GlassVStretch: the glass maps never use the generic Tiling.
        TestTrue(X.Name + TEXT(" glass UV parameters"), X.Scalars.Contains(TEXT("GlassTiling")) && X.Scalars.Contains(TEXT("GlassVStretch")) && !X.Scalars.Contains(TEXT("Tiling")));
    };
    auto Warned = [](const FSCMaterialDesc& X, const TCHAR* What) { return X.Warnings.ContainsByPredicate([What](const FString& W) { return W.Contains(What); }); };
    if (auto* X = Check(TEXT("glass_ext"), ESCMaster::Glass, ESCBlend::Translucent, false, true))
    {
        GlassRule(*X, false, false, false, false, true);
        TestTrue(TEXT("%USE_TINT_PALETTE: Diffuse moved to the palette glass colour by GlassTintStrength"),
                 Near(X->Vectors[TEXT("GlassColor")], FLinearColor(0.45f, 0.55f, 0.275f)));
        TestTrue(TEXT("glass reflectance = Specular.r"), Near(X->Vectors[TEXT("SpecularColor")], FLinearColor(0.05f, 0.05f, 0.05f)));
        TestEqual(TEXT("thin film"), X->Scalars[TEXT("ThinFilmThickness")], 0.06f);
        TestEqual(TEXT("unset GlassTiling is the shader default"), X->Scalars[TEXT("GlassTiling")], float(Star.GlassTilingDefault));
        TestEqual(TEXT("unset GlassVStretch is the shader default"), X->Scalars[TEXT("GlassVStretch")], float(Star.GlassVStretchDefault));
        TestEqual(TEXT("unset RefractionDist is the shader default"), X->Scalars[TEXT("GlassRefractionDistance")], float(Star.GlassRefractionDistDefault));
        TestEqual(TEXT("complete glass: nothing reported"), X->Warnings.Num(), 0);
        TestEqual(TEXT("glass roughness"), X->Textures[TEXT("SmoothnessMap")].Path, FString(TEXT("tex/glass_ddna_smoothness.dds")));
        // The game leaves the colour alone when the instance carries no palette (paletteIndex == 0).
        const FSCMaterialDesc Bare = FSCMaterialBuilder::Describe(M.Materials[0].Submaterials[int32(X - D.GetData())], nullptr);
        TestTrue(TEXT("no palette: the authored Diffuse"), Near(Bare.Vectors[TEXT("GlassColor")], FLinearColor(0.8f, 0.5f, 0.25f)));
    }
    if (auto* X = Check(TEXT("glass_thickness"), ESCMaster::Glass, ESCBlend::Translucent, false, true))
    {
        GlassRule(*X, true, false, true, false, false);
        TestTrue(TEXT("no %USE_TINT_PALETTE: a routed palette channel does not tint"), Near(X->Vectors[TEXT("GlassColor")], FLinearColor(0.2f, 0.4f, 0.6f)));
        TestEqual(TEXT("height map is TexSlot8"), X->Textures[TEXT("HeightMap")].Path, FString(TEXT("tex/glass_height.png")));
        TestEqual(TEXT("height map is linear"), int32(X->Textures[TEXT("HeightMap")].Role), int32(ESCTextureRole::Linear));
        TestEqual(TEXT("authored GlassTiling"), X->Scalars[TEXT("GlassTiling")], 2.f);
        TestEqual(TEXT("authored GlassVStretch"), X->Scalars[TEXT("GlassVStretch")], 3.f);
        TestEqual(TEXT("authored RefractionDist"), X->Scalars[TEXT("GlassRefractionDistance")], 0.05f);
        TestEqual(TEXT("no %THIN_FILM: no film"), X->Scalars[TEXT("ThinFilmThickness")], 0.f);
    }
    if (auto* X = Check(TEXT("glass_vertex_tint"), ESCMaster::Glass, ESCBlend::Translucent, false, true))
    {
        GlassRule(*X, false, true, false, true, false);
        TestEqual(TEXT("tint map is TexSlot4"), X->Textures[TEXT("TintMap")].Path, FString(TEXT("tex/glass_tint.png")));
        TestEqual(TEXT("tint map is colour"), int32(X->Textures[TEXT("TintMap")].Role), int32(ESCTextureRole::Color));
    }
    if (auto* X = Check(TEXT("glass_bare"), ESCMaster::Glass, ESCBlend::Translucent, false, true))
    {
        // What the material leaves out is the shader's own default, and what the export does not carry is reported:
        // the feature would otherwise go missing without a trace.
        GlassRule(*X, false, false, false, false, true);
        TestEqual(TEXT("%THIN_FILM without ThinFilmThickness: the shader default"), X->Scalars[TEXT("ThinFilmThickness")], float(Star.GlassThinFilmThicknessDefault));
        TestTrue(TEXT("%HEIGHT_MAP without an exported TexSlot8 is reported"), Warned(*X, TEXT("TexSlot8")));
        TestTrue(TEXT("%TINT_MAP without an exported TexSlot4 is reported"), Warned(*X, TEXT("TexSlot4")));
        TestTrue(TEXT("glass without Specular: the game's 0"), Near(X->Vectors[TEXT("SpecularColor")], FLinearColor::Black));
    }
    if (auto* X = Check(TEXT("decal_pom"), ESCMaster::MeshDecalRelief, ESCBlend::Translucent, true, true))
    {
        TestEqual(TEXT("POM displacement"), X->Scalars[TEXT("PomDisplacement")], 0.03f);
        TestEqual(TEXT("height linear"), int32(X->Textures[TEXT("HeightMap")].Role), int32(ESCTextureRole::Linear));
        TestEqual(TEXT("decal alpha multiplier"), X->Scalars[TEXT("Opacity")], 0.5f);
        TestEqual(TEXT("control-only POM: normal/roughness decal, coverage from TexSlot1"), FSCMaterialBuilder::ParentPath(X->Master, X->Blend, X->bTwoSided),
            FString(TEXT("/SCBridge/Materials/MI_SC_MeshDecal_Relief_TwoSided.MI_SC_MeshDecal_Relief_TwoSided")));
        TestEqual(TEXT("coverage texture"), X->Textures[TEXT("DiffuseMap")].Path, FString(TEXT("tex/decal_diff.png")));
    }
    if (auto* X = Check(TEXT("decal_colour"), ESCMaster::MeshDecal, ESCBlend::Translucent, true, true))
    {
        TestEqual(TEXT("colour decal parent"), FSCMaterialBuilder::ParentPath(X->Master, X->Blend, X->bTwoSided),
            FString(TEXT("/SCBridge/Materials/MI_SC_MeshDecal_TwoSided.MI_SC_MeshDecal_TwoSided")));
        // MeshDecal.cfx dirt (WP-U2b): BlendTexture (TexSlot5, not the stencil's breakup in TexSlot8) at baseTC x WearTiling, vertex
        // wear under %VERTCOLORS (CalculateVertexDirt), AO 1.
        TestEqual(TEXT("decal dirt blend map"), X->Textures.Contains(TEXT("DirtBlendMap")) ? X->Textures[TEXT("DirtBlendMap")].Path : FString(), FString(TEXT("tex/decal_dirt.png")));
        TestEqual(TEXT("decal dirt blend map on"), X->Scalars.FindRef(TEXT("UseDirtBlendMap"), -1.f), 1.f);
        TestEqual(TEXT("decal dirt blend tiling = WearTiling"), X->Scalars.FindRef(TEXT("DirtBlendTiling"), -1.f), 4.f);
        TestEqual(TEXT("decal vertex wear on with %VERTCOLORS"), X->Scalars.FindRef(TEXT("UseVertexColors"), -1.f), 1.f);
    }
    if (auto* X = Check(TEXT("stencil_palette"), ESCMaster::MeshDecal, ESCBlend::Translucent, true, true))
    {
        TestEqual(TEXT("no blend texture: the neutral mask"), X->Scalars.FindRef(TEXT("UseDirtBlendMap"), -1.f), 0.f);
        TestEqual(TEXT("no WearTiling: 1"), X->Scalars.FindRef(TEXT("DirtBlendTiling"), -1.f), 1.f);
    }
    const float DefaultClip = GetDefault<UMaterial>()->OpacityMaskClipValue;
    if (auto* X = Check(TEXT("forward_trim"), ESCMaster::Illum, ESCBlend::Masked, false, false))
        TestEqual(TEXT("non-emitting forward surface stays masked at the engine default clip"), X->Scalars[TEXT("AlphaTest")], DefaultClip);
    if (const FSCMaterialDesc* X = Find(D, TEXT("forward_trim")))
    {
        // controls.engine_glow on a forward Illum target: glow card driven by the control, rule colour (no tint).
        FSCMaterialDesc Driven = *X; FSCMaterialBuilder::ApplyEngineGlow(Driven, 50.f);
        TestTrue(TEXT("driven forward target is a non-Nanite glow card"), Driven.bGlowCard && Driven.bNonNanite && Driven.Master == ESCMaster::EmissiveUnlit);
        TestEqual(TEXT("control strength"), Driven.Scalars[TEXT("EmissiveStrength")], 50.f);
        TestTrue(TEXT("black Emissive = no tint"), Near(Driven.Vectors[TEXT("EmissiveColor")], FLinearColor::White));
        TestTrue(TEXT("split decision knows engine-glow targets"), FSCMaterialBuilder::RequiresNonNanite(
            *M.Materials[0].Submaterials.FindByPredicate([](const FSCSubmaterial& S) { return S.Name == TEXT("forward_trim"); }), true));
    }
    if (const FSCMaterialDesc* X = Find(D, TEXT("illum_spec")))
    {
        FSCMaterialDesc Driven = *X; FSCMaterialBuilder::ApplyEngineGlow(Driven, 50.f);
        TestTrue(TEXT("driven non-forward target stays a lit Nanite surface"), Driven.Master == ESCMaster::Illum && !Driven.bNonNanite);
    }
    // Ping.cfx (hangar force fields): no exporter family, named by its shader; additive glow, never the opaque fallback.
    if (auto* X = Check(TEXT("ping_shield"), ESCMaster::Ping, ESCBlend::Translucent, false, true))
    {
        TestEqual(TEXT("ping parent"), FSCMaterialBuilder::ParentPath(X->Master, X->Blend, X->bTwoSided), FString(TEXT("/SCBridge/Materials/M_SC_Ping.M_SC_Ping")));
        const auto Picture = [X](const TCHAR* Name) { const auto* T = X->Textures.Find(Name); return T ? T->Path : FString(); };
        TestEqual(TEXT("ping ring noise = TexSlot1"), Picture(TEXT("DiffuseMap")), FString(TEXT("tex/forcefield_diff.png")));
        TestEqual(TEXT("ping ring gradient = TexSlot3"), Picture(TEXT("RingGradientMap")), FString(TEXT("tex/ping_gradient.png")));
        TestEqual(TEXT("ping rim noise = TexSlot4"), Picture(TEXT("RimNoiseMap")), FString(TEXT("tex/forcefield_rim_diff.png")));
        TestEqual(TEXT("ping rim gradient = TexSlot11"), Picture(TEXT("RimGradientMap")), FString(TEXT("tex/ping_rim_gradient.png")));
        TestTrue(TEXT("ping colour = authored Emissive"), Near(X->Vectors[TEXT("EmissiveColor")], FLinearColor(0.13f, 0.25f, 1.f)));
        TestTrue(TEXT("ping rim colour = authored Specular"), Near(X->Vectors[TEXT("SpecularColor")], FLinearColor(0.48f, 0.77f, 0.81f)));
        const FSCStarEngine& Game = FSCStarEngine::Get();
        TestEqual(TEXT("ping strength = its glow, not under one scene unit, x 0.99 of full opacity, x ours for shields"), X->Scalars[TEXT("EmissiveStrength")],
            FMath::Max(GlowNits(0.05), float(Game.SceneUnitNits)) * 0.99f * FSCMaterialBuilder::ShieldGlow, 0.01f);
        TestEqual(TEXT("ping rim weight"), X->Scalars[TEXT("RimWeight")], 2.f);
        TestEqual(TEXT("ping rim power"), X->Scalars[TEXT("OuterRimPower")], 0.5f);
        TestEqual(TEXT("ping intersection weight"), X->Scalars[TEXT("IntersectionWeight")], 0.2f);
        TestEqual(TEXT("ping intersection softening (m)"), X->Scalars[TEXT("IntersectionRimSoftening")], 1.2f);
        TestEqual(TEXT("ping noise tiling"), X->Scalars[TEXT("NoiseOctave0")], 6.f);
        TestEqual(TEXT("ping noise tiling along V"), X->Scalars[TEXT("NoiseOctave1")], 0.002f);
        TestEqual(TEXT("ping noise speed"), X->Scalars[TEXT("NoiseSpeed0")], 0.1f);
        TestEqual(TEXT("a parameter that the material leaves out: the shader's default"), X->Scalars[TEXT("InnerRimPower")], float(Game.PingDefaults[TEXT("InnerRimPower")]));
        int32 Checked = 0, Dropped = 0;
        CheckParameters(*this, *X, true, Checked, Dropped);
        TestFalse(TEXT("ping is not reported as an unknown family"), X->Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("Unknown shader family")); }));
    }
    // The strips of the same field: Illum with a strong glow at 1 % opacity, their picture in constant motion along U.
    if (auto* X = Check(TEXT("shield_edge"), ESCMaster::Translucent, ESCBlend::Translucent, false, true))
    {
        TestEqual(TEXT("strip opacity"), X->Scalars[TEXT("Opacity")], 0.01f);
        TestEqual(TEXT("strip glow, x ours for shields"), X->Scalars[TEXT("EmissiveStrength")], GlowNits(2.) * FSCMaterialBuilder::ShieldGlow);
        TestEqual(TEXT("strip opacity x vertex alpha"), X->Scalars[TEXT("UseVertexAlpha")], 1.f);
        TestTrue(TEXT("strip moves by rate x amplitude; other modes stand still"), Near(X->Vectors[TEXT("UVSpeed")], FLinearColor(0.15f, 0.f, 0.f)));
        FSCSubmaterial Sign = *M.Materials[0].Submaterials.FindByPredicate([](const FSCSubmaterial& S) { return S.Name == TEXT("shield_edge"); });
        Sign.Json.ReplaceInline(TEXT("shield_human"), TEXT("metal_shell"));
        TestEqual(TEXT("the same record of another surface has the game's glow"), FSCMaterialBuilder::Describe(Sign, Palette).Scalars[TEXT("EmissiveStrength")], GlowNits(2.));
        FLinearColor Still(1.f, 1.f, 1.f);
        const UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, *FSCMaterialBuilder::ParentPath(X->Master, X->Blend, X->bTwoSided));
        TestTrue(TEXT("its master can move a picture, and stands still by itself"), Parent
            && Parent->GetVectorParameterDefaultValue(FHashedMaterialParameterInfo(TEXT("UVSpeed")), Still) && Still.R == 0.f && Still.G == 0.f);
    }
    if (auto* X = Check(TEXT("forward_glow"), ESCMaster::EmissiveUnlit, ESCBlend::Translucent, false, true))
    {
        // Headlight_Glow-like: forward flag + Emissive 1,1,1 + no Glow -> glow card, strength mean(Emissive) = 1,
        // colour from Diffuse x texture, additive and alpha-weighted (no clip), split from Nanite.
        TestTrue(TEXT("glow card"), X->bGlowCard);
        TestEqual(TEXT("card strength = unit instance glow"), X->Scalars[TEXT("EmissiveStrength")], UnitGlowNits());
        TestEqual(TEXT("colour from the texture"), X->Textures[TEXT("DiffuseMap")].Path, FString(TEXT("tex/illum_diff.png")));
        TestEqual(TEXT("alpha-weighted"), X->Scalars[TEXT("AlphaWeight")], 1.f);
    }
    if (auto* X = Check(TEXT("decal_glow_overlay"), ESCMaster::EmissiveUnlit, ESCBlend::Translucent, true, true))
    {
        // Forward Illum + %DECAL + DecalDiffuseOpacity 0: glow-only overlay -> glow card (never a DBuffer decal),
        // coverage = texture alpha only, decal opacities never scale emission or coverage.
        TestTrue(TEXT("overlay is a glow card"), X->bGlowCard);
        TestFalse(TEXT("no decal opacity on the card"), X->Scalars.Contains(TEXT("Opacity")) && X->Scalars[TEXT("Opacity")] == 0.f);
        FSCMaterialDesc Driven = *X; FSCMaterialBuilder::ApplyEngineGlow(Driven, 100.f);
        TestEqual(TEXT("engine glow drives the overlay card"), Driven.Scalars[TEXT("EmissiveStrength")], 100.f);
    }
    if (auto* X = Check(TEXT("card_tinted"), ESCMaster::EmissiveUnlit, ESCBlend::Translucent, false, true))
    {
        // Tint applied once: unit instance glow, Emissive only as colour.
        TestEqual(TEXT("tinted card strength = unit instance glow"), X->Scalars[TEXT("EmissiveStrength")], UnitGlowNits());
        TestTrue(TEXT("tinted card colour = Emissive"), Near(X->Vectors[TEXT("EmissiveColor")], FLinearColor(0.2f, 0.4f, 0.9f)));
    }
    if (auto* X = Check(TEXT("v2_object"), ESCMaster::Illum, ESCBlend::Masked, true, false))
    {
        // v2 objects win over attributes: strength, tint, cutoff, alpha_test, two_sided.
        TestTrue(TEXT("described from v2"), X->bV2);
        TestEqual(TEXT("v2 strength"), X->Scalars[TEXT("EmissiveStrength")], GlowNits(2.f));
        TestTrue(TEXT("v2 tint"), Near(X->Vectors[TEXT("EmissiveColor")], FLinearColor(0.1f, 0.2f, 0.3f)));
        TestEqual(TEXT("v2 glow cutoff"), X->Scalars[TEXT("AlphaGlowCutoff")], 0.4f);
        TestEqual(TEXT("v2 alpha_test"), X->Scalars[TEXT("AlphaTest")], 0.2f);
        const FSCMaterialDesc V1 = FSCMaterialBuilder::Describe(*M.Materials[0].Submaterials.FindByPredicate([](const FSCSubmaterial& S) { return S.Name == TEXT("v2_object"); }), Palette, false);
        TestEqual(TEXT("v1 attribute path for comparison emits nothing"), V1.Scalars.FindRef(TEXT("EmissiveStrength")), 0.f);
    }
    if (auto* X = Check(TEXT("emissives_like"), ESCMaster::EmissiveUnlit, ESCBlend::Translucent, false, true))
    {
        // Emission colour = Emissive x Diffuse (x texture in the master): blue ordering, strength = the glow rule of Glow.
        const FLinearColor Glow = X->Vectors[TEXT("EmissiveColor")] * X->Vectors[TEXT("DiffuseColor")];
        TestTrue(TEXT("emissives glow blue (b > g > r)"), Glow.B > Glow.G && Glow.G > Glow.R && Glow.R > 0.f);
        TestEqual(TEXT("emissives strength"), X->Scalars[TEXT("EmissiveStrength")], GlowNits(0.45f));
    }
    if (auto* X = Check(TEXT("glows_like"), ESCMaster::Illum, ESCBlend::Opaque, false, false))
    {
        // Glow > 0 with black Emissive: no tint, the orange surface colour emits at Glow strength.
        const FLinearColor Glow = X->Vectors[TEXT("EmissiveColor")] * X->Vectors[TEXT("DiffuseColor")];
        TestTrue(TEXT("glows emit orange (r > g > b)"), Glow.R > Glow.G && Glow.G > Glow.B);
        TestEqual(TEXT("glows strength"), X->Scalars[TEXT("EmissiveStrength")], GlowNits(0.35f));
    }
    if (auto* X = Check(TEXT("emittance_noglow"), ESCMaster::Illum, ESCBlend::Opaque, false, false))
    {
        TestEqual(TEXT("emittance map without Glow -> unit instance glow"), X->Scalars[TEXT("EmissiveStrength")], UnitGlowNits());
        TestTrue(TEXT("Emissive tints the emittance"), Near(X->Vectors[TEXT("EmissiveColor")], FLinearColor(0.3f, 0.6f, 0.9f)));
    }
    if (auto* X = Check(TEXT("layerblend_like"), ESCMaster::Layered, ESCBlend::Opaque, false, false))
    {
        TestEqual(TEXT("LayerBlend Emissive 1,1,1 without Glow / forward flag emits nothing"), X->Scalars[TEXT("EmissiveStrength")], 0.f);
        TestFalse(TEXT("TexSlot3 without %NORMAL_MAP is not sampled"), X->Textures.Contains(TEXT("MacroNormalMap")));
        TestEqual(TEXT("no token -> no macro gloss"), X->Scalars[TEXT("UseMacroGloss")], 0.f);
    }
    if (auto* X = Check(TEXT("glow_zero"), ESCMaster::Illum, ESCBlend::Opaque, false, false))
    {
        TestEqual(TEXT("Glow = 0 with Emissive = 1,1,1 emits nothing"), X->Scalars[TEXT("EmissiveStrength")], 0.f);
    }
    if (auto* X = Check(TEXT("glow_emittance"), ESCMaster::Illum, ESCBlend::Opaque, false, false))
    {
        TestEqual(TEXT("AlphaGlowCutoff from public_params"), X->Scalars[TEXT("AlphaGlowCutoff")], 0.25f);
        TestEqual(TEXT("%EMITTANCE_MAP routes the base-colour slot"), X->Textures[TEXT("EmissiveMap")].Path, FString(TEXT("tex/emit.png")));
        TestEqual(TEXT("emittance map on"), X->Scalars[TEXT("UseEmissiveMap")], 1.f);
        TestEqual(TEXT("emittance strength"), X->Scalars[TEXT("EmissiveStrength")], GlowNits(1.5f));
    }
    // HardSurface %STENCIL_MAP (stencilLib.cfib, non-sticker): TexSlot7 at (UV0 | UV1 by UseUV2ForStencil) x
    // StencilTiling tints the Primary layer; colours by StencilTintOverride (paletteLib GetPaletteStencilColors):
    // 0 authored StencilDiffuseColor{,2,3}, 1 the palette's primary/secondary/tertiary, 2 its decal red/green/blue.
    {
        struct FCase { const TCHAR* Name; float UV2; FLinearColor C1, C2, C3; };
        const FCase Cases[] = {
            {TEXT("hard_stencil_authored"), 0.f, FLinearColor(0.9f, 0.8f, 0.7f), FLinearColor(0.6f, 0.5f, 0.4f), FLinearColor(0.3f, 0.2f, 0.1f)},
            {TEXT("hard_stencil_main_tints"), 1.f, FLinearColor(0.2f, 0.4f, 0.6f), FLinearColor(0.5f, 0.5f, 0.25f), FLinearColor(0.9f, 0.1f, 0.1f)},
            {TEXT("hard_stencil_decal_colours"), 0.f, FLinearColor(0.7f, 0.2f, 0.1f), FLinearColor(0.15f, 0.65f, 0.25f), FLinearColor(0.05f, 0.1f, 0.55f)},
        };
        for (const FCase& C : Cases)
            if (auto* X = Check(C.Name, ESCMaster::HardSurface, ESCBlend::Opaque, false, false))
            {
                const FString N(C.Name);
                TestEqual(N + TEXT(": stencil on"), X->Scalars.FindRef(TEXT("UseStencil")), 1.f);
                TestEqual(N + TEXT(": stencil = TexSlot7"), X->Textures.FindRef(TEXT("StencilMap")).Path, FString(TEXT("tex/camo_stencil.png")));
                TestEqual(N + TEXT(": stencil is data"), int32(X->Textures.FindRef(TEXT("StencilMap")).Role), int32(ESCTextureRole::Linear));
                TestEqual(N + TEXT(": StencilTiling"), X->Scalars.FindRef(TEXT("StencilTiling")), 0.75f);
                TestEqual(N + TEXT(": StencilOpacity"), X->Scalars.FindRef(TEXT("StencilOpacity")), 0.8f);
                TestEqual(N + TEXT(": UseUV2ForStencil"), X->Scalars.FindRef(TEXT("StencilUV2"), -1.f), C.UV2);
                TestTrue(N + TEXT(": colour 1"), Near(X->Vectors.FindRef(TEXT("StencilColor1")), C.C1));
                TestTrue(N + TEXT(": colour 2"), Near(X->Vectors.FindRef(TEXT("StencilColor2")), C.C2));
                TestTrue(N + TEXT(": colour 3"), Near(X->Vectors.FindRef(TEXT("StencilColor3")), C.C3));
            }
        if (const FSCMaterialDesc* X = Find(D, TEXT("hard_primary")))
            TestEqual(TEXT("HardSurface without %STENCIL_MAP: no stencil"), X->Scalars.FindRef(TEXT("UseStencil"), -1.f), 0.f);
    }
    if (auto* X = Check(TEXT("stencil_palette"), ESCMaster::MeshDecal, ESCBlend::Translucent, true, true))
    {
        // $TintPaletteDecal: stencil texture from palettes.json decal.export_path, colours from decal red/green/blue.
        TestFalse(TEXT("palette supplies the missing colour source -> visible"), X->bHidden);
        TestEqual(TEXT("stencil texture"), X->Textures[TEXT("StencilMap")].Path, FString(TEXT("tex/palette_decal.png")));
        TestEqual(TEXT("stencil linear"), int32(X->Textures[TEXT("StencilMap")].Role), int32(ESCTextureRole::Linear));
        TestTrue(TEXT("decal red"), Near(X->Vectors[TEXT("DecalRed")], FLinearColor(0.7f, 0.2f, 0.1f)));
        TestTrue(TEXT("decal blue"), Near(X->Vectors[TEXT("DecalBlue")], FLinearColor(0.05f, 0.1f, 0.55f)));
        TestTrue(TEXT("StencilDiffuseColor2"), Near(X->Vectors[TEXT("StencilTint2")], FLinearColor(0.6f, 0.5f, 0.4f)));
        TestEqual(TEXT("StencilOpacity"), X->Scalars[TEXT("StencilOpacity")], 0.75f);
        TestEqual(TEXT("stencil on"), X->Scalars[TEXT("UseStencil")], 1.f);
        TestEqual(TEXT("two-sided decal parent"), FSCMaterialBuilder::ParentPath(X->Master, X->Blend, X->bTwoSided),
            FString(TEXT("/SCBridge/Materials/MI_SC_MeshDecal_TwoSided.MI_SC_MeshDecal_TwoSided")));
    }
    for (const FSCSubmaterial& Sub : M.Materials[0].Submaterials)
    {
        // Rule: no Glow (absent or 0) -> no emission, for every lit family (engine-glow targets excepted).
        const FSCMaterialDesc* X = Find(D, *Sub.Name);
        if (!X || X->bV2 || X->Master == ESCMaster::EmissiveUnlit || X->bGlowCard || Sub.Json.Contains(TEXT("\"Glow\""), ESearchCase::CaseSensitive) || Sub.Json.Contains(TEXT("EMITTANCE_MAP"), ESearchCase::CaseSensitive)) continue;
        TestEqual(Sub.Name + TEXT(": no Glow, no emission"), X->Scalars.FindRef(TEXT("EmissiveStrength")), 0.f);
        // Rule: a MeshDecal primitive never resolves to an opaque master.
        if (Sub.ShaderFamily == TEXT("MeshDecal"))
            TestTrue(Sub.Name + TEXT(": MeshDecal is a decal/hidden, never opaque"), X->Blend == ESCBlend::Translucent && X->bNonNanite);
    }
    if (auto* X = Check(TEXT("screen"), ESCMaster::EmissiveUnlit, ESCBlend::Translucent, false, true))
        TestEqual(TEXT("UIPlane RTT face (HUD projector glass) draws nothing: HUDs are the viewer's own UI (WP-I1)"), X->Scalars[TEXT("EmissiveStrength")], 0.f);
    if (auto* X = Check(TEXT("monitor"), ESCMaster::EmissiveUnlit, ESCBlend::Translucent, false, true))
        TestEqual(TEXT("screen image without Glow emits nothing"), X->Scalars[TEXT("EmissiveStrength")], 0.f);
    if (auto* X = Check(TEXT("inactive"), ESCMaster::EmissiveUnlit, ESCBlend::Translucent, true, true)) TestTrue(TEXT("hidden"), X->bHidden);
    // Character families (WP-P2 round 2): plain Illum mapping, no fallback warning.
    if (auto* X = Check(TEXT("skin"), ESCMaster::Illum, ESCBlend::Opaque, false, false))
    {
        TestEqual(TEXT("skin: no fallback warning"), X->Warnings.Num(), 0);
        TestTrue(TEXT("skin: base colour map"), X->Textures.Contains(TEXT("DiffuseMap")));
        TestTrue(TEXT("skin: authored diffuse"), Near(X->Vectors[TEXT("DiffuseColor")], FLinearColor(0.6f, 0.5f, 0.4f)));
    }
    if (auto* X = Check(TEXT("hair_cards"), ESCMaster::Illum, ESCBlend::Masked, false, false))
    {
        TestEqual(TEXT("hair: opacity map is linear coverage"), int32(X->Textures[TEXT("OpacityMap")].Role), int32(ESCTextureRole::Linear));
        // Melanin 0.5, no redness, no dye: the published model gives exp(-sqrt(ln2 * sigma_eu) * F(0.3)).
        const float Dc = 5.969f - 0.215f * 0.3f + 2.532f * 0.09f - 10.73f * 0.027f + 5.574f * 0.0081f + 0.245f * 0.00243f;
        const FLinearColor Expected(FMath::Exp(-FMath::Sqrt(FMath::Loge(2.f) * 0.506f) * Dc),
            FMath::Exp(-FMath::Sqrt(FMath::Loge(2.f) * 0.841f) * Dc), FMath::Exp(-FMath::Sqrt(FMath::Loge(2.f) * 1.653f) * Dc));
        TestTrue(TEXT("hair: colour from melanin"), X->Vectors[TEXT("DiffuseColor")].Equals(Expected, 1e-3f));
        TestTrue(TEXT("hair: brown (R > G > B)"), Expected.R > Expected.G && Expected.G > Expected.B);
        TestEqual(TEXT("hair: UE default clip"), X->Scalars[TEXT("AlphaTest")], GetDefault<UMaterial>()->OpacityMaskClipValue);
    }
    if (auto* X = Check(TEXT("hair_cap"), ESCMaster::Illum, ESCBlend::Opaque, false, false))
        TestTrue(TEXT("hair cap without melanin keeps the authored diffuse"), Near(X->Vectors[TEXT("DiffuseColor")], FLinearColor::Black));
    for (const FSCMaterialDesc& X : D)
        TestEqual(X.Name + TEXT(": RequiresNonNanite matches Describe"), FSCMaterialBuilder::RequiresNonNanite(
            *M.Materials[0].Submaterials.FindByPredicate([&](const FSCSubmaterial& S) { return S.Name == X.Name; })), X.bNonNanite);
    // Engine glow: scene controls target (sidecar, authored index 13) gets the default strength.
    TestEqual(TEXT("engine glow targets"), M.EngineGlow.Targets.Num(), 1);
    TestEqual(TEXT("engine glow default"), M.EngineGlow.DefaultStrength, 7.f);
    {
        FSCEngineGlow Glow = M.EngineGlow; // legacy units: 1:1
        TestEqual(TEXT("emission_strength 1:1"), FSCMaterialBuilder::EngineGlowToEmissive(Glow, 7.f), 7.f);
        Glow.Units = TEXT("material_property_glow"); Glow.MinStrength = 10.f; Glow.MaxStrength = 1000.f;
        // An effect-system Glow is the per-instance glow term (linear scene units), not an authored material Glow.
        TestEqual(TEXT("effect Glow is linear instance glow"), FSCMaterialBuilder::EngineGlowToEmissive(Glow, 50.f), 50.f * UnitGlowNits());
        TestEqual(TEXT("clamped to the control minimum"), FSCMaterialBuilder::EngineGlowToEmissive(Glow, 1.f), 10.f * UnitGlowNits());
        TestEqual(TEXT("clamped to the control maximum"), FSCMaterialBuilder::EngineGlowToEmissive(Glow, 5000.f), 1000.f * UnitGlowNits());
    }
    {
        // Texture means: RGB x mean, alpha untouched; an unavailable mean is reported and leaves the value alone.
        FSCMaterialDesc Fold;
        const FSCTextureKey Have{TEXT("have.png"), ESCTextureRole::Color}, Lost{TEXT("lost.png"), ESCTextureRole::Color};
        Fold.Vectors.Add(TEXT("A"), FLinearColor(0.5f, 1.f, 1.f, 1.f)); Fold.Vectors.Add(TEXT("B"), FLinearColor(1.f, 1.f, 1.f, 1.f));
        Fold.VectorMeans.Add(TEXT("A"), Have); Fold.VectorMeans.Add(TEXT("B"), Lost);
        FSCMaterialBuilder::ApplyTextureMeans(Fold, {{Have, FLinearColor(0.1f, 0.2f, 0.3f, 0.f)}});
        TestTrue(TEXT("vector x texture mean"), Near(Fold.Vectors[TEXT("A")], FLinearColor(0.05f, 0.2f, 0.3f)) && Fold.Vectors[TEXT("A")].A == 1.f);
        TestTrue(TEXT("missing mean keeps the value"), Near(Fold.Vectors[TEXT("B")], FLinearColor::White));
        TestTrue(TEXT("missing mean is reported"), Fold.Warnings.Num() == 1 && Fold.Warnings[0].Contains(TEXT("lost.png")));
        TestTrue(TEXT("means are applied once"), Fold.VectorMeans.IsEmpty());
    }
    FSCImportMaterials Phase; Phase.Describe(M);
    FSCFolderPackageSource Empty(FixtureDir()); // fixtures carry no PNGs: every decode fails, counts stay exact
    FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
    Phase.Decode(Empty);
    // Unique (path, role) pairs across all submaterials; tex/illum_ddna.png etc. are shared and deduplicated. Static
    // wear adds 7: the hard_primary Wear layer's three maps, its two layer spec maps and blend map, and the
    // hard_wear_tinted blend map (its wear surface reuses the Primary maps). Two more are read for their mean
    // colour only: the unsampled spec maps of hard_wear_tinted and blend1. GlassPBR adds 2: the glass_thickness
    // height map and the glass_vertex_tint tint map.
    // The Illum blend fixture adds six maps. HardSurface wear and LayerBlend HAL share one hue lookup. A force field adds four.
    TestEqual(TEXT("deduplicated texture requests"), Phase.TextureStats.Requested, 60);
    // Scene schemas v2 (WP-R5) and v3 (WP-K1) are additive. Future versions are rejected.
    {
        FSCFolderPackageSource Source(FixtureDir()); FSCSceneManifest V2, V3, Unknown; FString Error;
        TestTrue(TEXT("scene v2 accepted: ") + Error, FSCPackageReader::Read(Source, V2, Error, TEXT("scene_v2.json")) && V2.Materials.Num() == 1);
        TestTrue(TEXT("scene v3 accepted"), FSCPackageReader::Read(Source, V3, Error, TEXT("scene_v3.json")) && V3.Materials.Num() == 1);
        TestFalse(TEXT("scene v4 rejected"), FSCPackageReader::Read(Source, Unknown, Error, TEXT("scene_v4.json")));
        TestEqual(TEXT("rejected by the version check"), Error, FString(TEXT("Expected decomposed scene version 1 to 3")));
    }
    return true;
}

// The engine's glow lights the thruster's mesh, not the hull that draws the same material (the C2's ramp and nose doors).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsEngineGlowMesh, "SCBridge.Materials.EngineGlowOnItsMesh", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsEngineGlowMesh::RunTest(const FString&)
{
    FSCSubmaterial Panel; Panel.Name = TEXT("panel"); Panel.ShaderFamily = TEXT("Illum"); Panel.Index = 0; Panel.SourceIndex = 13;
    const FString Json = TEXT(R"({"index":13,"submaterial_name":"panel","shader_family":"Illum","shader":"Illum",
        "authored_attributes":[{"name":"Diffuse","value":"1,1,1"},{"name":"Emissive","value":"0,0,0"}],
        "public_params":{"DecalDiffuseOpacity":1.0,"PomDisplacement":0.04,"AlphaGlowCutoff":0.99},
        "alpha_config":{"alpha_test":0.0,"forward_rendering":true,"opacity":1.0,"two_sided":false},
        "emissive":{"alpha_glow_cutoff":0.99,"color":[1.0,1.0,1.0],"emittance_texture":null,"forward_rendering":true,"glow":0.0,"strength":0.0,"uses_base_texture":true},
        "decoded_feature_flags":{"tokens":["DECAL","PARALLAX_OCCLUSION_MAPPING"]},
        "texture_slots":[{"slot":"TexSlot1","role":"base_color","is_virtual":false,"export_path":"tex/1.png"}],"derived_textures":[],"layer_manifest":[],
        "palette_routing":{"layer_channels":[],"material_channel":null},"activation_state":{"state":"active","reason":"synthetic"}})");
    Panel.Json = Json;
    const FSCMaterialDesc Relief = FSCMaterialBuilder::Describe(Panel, nullptr);
    TestEqual(TEXT("unlit panel relief is a decal, not a glow card"), int32(Relief.Master), int32(ESCMaster::MeshDecal));
    TestTrue(TEXT("and gives no light"), Relief.Scalars.FindRef(TEXT("EmissiveStrength")) == 0.f && !Relief.bGlowCard);
    FSCSubmaterial Other = Panel; Other.Json = Json.Replace(TEXT("\"DecalDiffuseOpacity\":1.0"), TEXT("\"DecalDiffuseOpacity\":0.0"));
    TestTrue(TEXT("without a diffuse it stays a card"), FSCMaterialBuilder::Describe(Other, nullptr).bGlowCard);
    Other.Json = Json.Replace(TEXT(",\"PARALLAX_OCCLUSION_MAPPING\""), TEXT(""));
    TestTrue(TEXT("without relief it stays a card"), FSCMaterialBuilder::Describe(Other, nullptr).bGlowCard);
    Other.Json = Json.Replace(TEXT("\"strength\":0.0"), TEXT("\"strength\":1.0"));
    TestTrue(TEXT("a lit one stays a card"), FSCMaterialBuilder::Describe(Other, nullptr).bGlowCard);

    FSCSceneManifest M;
    M.Root.MeshAsset = TEXT("hull.glb"); M.Root.MaterialSidecar = TEXT("ship.materials.json");
    FSCSceneInstance& Engine = M.Children.AddDefaulted_GetRef(); Engine.MeshAsset = TEXT("engine.glb"); Engine.MaterialSidecar = M.Root.MaterialSidecar;
    FSCMaterialSet& Set = M.Materials.AddDefaulted_GetRef(); Set.Path = M.Root.MaterialSidecar; Set.Submaterials.Add(Panel);
    M.EngineGlow.MinStrength = 50.f; M.EngineGlow.MaxStrength = 100.f; M.EngineGlow.DefaultStrength = 50.f;
    FSCEngineGlowTarget& Target = M.EngineGlow.Targets.AddDefaulted_GetRef();
    Target.MaterialSidecar = Set.Path; Target.SourceMaterialIndex = 13; Target.MeshAsset = Engine.MeshAsset;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto Strength = [](UMaterialInterface* Material) { float V = -1.f; if (Material) Material->GetScalarParameterValue(FName(TEXT("EmissiveStrength")), V); return V; };
    auto Import = [&](ASCVehicle* V, UMaterialInterface*& Hull, UMaterialInterface*& Thruster, FSCImportMaterials& Phase)
    {
        V->Manifest = M;
        TArray<FString> Warnings;
        Phase.Describe(M); Phase.Instantiate(V, Warnings, 0);
        Hull = Phase.Find(Set.Path, FString(), 0, TEXT("hull.glb")); Thruster = Phase.Find(Set.Path, FString(), 0, TEXT("engine.glb"));
    };
    UMaterialInterface *Hull = nullptr, *Thruster = nullptr;
    auto* V = World->SpawnActor<ASCVehicle>();
    FSCImportMaterials Phase;
    Import(V, Hull, Thruster, Phase);
    if (!TestTrue(TEXT("both have a material"), Hull && Thruster)) return false;
    TestTrue(TEXT("the thruster's is its own"), Hull != Thruster);
    TestEqual(TEXT("the thruster glows"), Strength(Thruster), 50.f);
    TestTrue(TEXT("the hull does not"), Strength(Hull) <= 0.f);
    TestTrue(TEXT("only the thruster instance is marked as engine glow"),
        Phase.EngineGlowCount == 1 && Phase.IsEngineGlow(Thruster) && !Phase.IsEngineGlow(Hull));
    auto BindSlot = [&](const FString& Asset, UMaterialInterface* Material) {
        auto* C = NewObject<UStaticMeshComponent>(V);
        V->AddInstanceComponent(C);
        C->ComponentTags.Add(FName(*Asset));
        C->SetMaterial(0, Material);
        if (Phase.IsEngineGlow(Material)) V->RecordEngineGlowSlot(C, 0);
        return C;
    };
    UStaticMeshComponent* HullComp = BindSlot(TEXT("hull.glb"), Hull);
    UStaticMeshComponent* ThrusterComp = BindSlot(TEXT("engine.glb"), Thruster);
    V->SetEngineGlow(100.f);
    TestTrue(TEXT("the control drives the thruster alone"),
        Strength(ThrusterComp->GetMaterial(0)) == 100.f && Strength(HullComp->GetMaterial(0)) <= 0.f &&
        Strength(Thruster) == 50.f && V->EngineGlowSlots.Num() == 1);
    M.EngineGlow.Targets[0].MeshAsset.Reset(); // an export that names no mesh
    FSCImportMaterials AllPhase;
    Import(World->SpawnActor<ASCVehicle>(), Hull, Thruster, AllPhase);
    TestTrue(TEXT("no mesh named: every mesh with the material"), Hull == Thruster && Strength(Hull) == 50.f);
    return true;
}

// What a texture is drawn as follows from the role its shader and slot give it (texture_roles.rs of the exporter).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsTextureRoles, "SCBridge.Materials.TextureRoles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsTextureRoles::RunTest(const FString&)
{
    // Slots: "<slot number> <role>" separated by commas; the exported file is "tex/<slot number>.png".
    auto Describe = [](const TCHAR* Family, const TCHAR* Tokens, const TCHAR* Slots, const TCHAR* EmittanceSlot = nullptr,
                       const TCHAR* Params = TEXT("{}"), const TCHAR* GlowTransform = TEXT("{}"))
    {
        TArray<FString> Parts, SlotJson, TokenJson;
        FString(Slots).ParseIntoArray(Parts, TEXT(","));
        for (const FString& Part : Parts)
        {
            FString Number, Role; Part.Split(TEXT(" "), &Number, &Role);
            if (Role == TEXT("render_to_texture"))
                SlotJson.Add(FString::Printf(TEXT(R"({"slot":"TexSlot%s","role":"render_to_texture","is_virtual":true})"), *Number));
            else if (Number == TEXT("9") && Role == TEXT("emissive"))
                SlotJson.Add(FString::Printf(TEXT(R"({"slot":"TexSlot9","role":"emissive","export_path":"tex/9.png","texture_transform":{"attributes":%s}})"), GlowTransform));
            else
                SlotJson.Add(FString::Printf(TEXT(R"({"slot":"TexSlot%s","role":"%s","is_virtual":false,"export_path":"tex/%s.png"})"), *Number, *Role, *Number));
        }
        Parts.Reset(); FString(Tokens).ParseIntoArray(Parts, TEXT(" "));
        for (const FString& Token : Parts) TokenJson.Add(TEXT("\"") + Token + TEXT("\""));
        FSCSubmaterial S; S.Name = TEXT("m"); S.ShaderFamily = Family;
        S.Json = FString::Printf(TEXT(R"({"index":0,"submaterial_name":"m","shader_family":"%s","shader":"%s",
            "authored_attributes":[{"name":"Diffuse","value":"0.2,0.4,0.6"},{"name":"Specular","value":"0.04,0.04,0.04"},{"name":"Glow","value":"0.5"}],
            "public_params":%s,"alpha_config":{"alpha_test":0.0,"forward_rendering":false,"opacity":1.0,"two_sided":false},
            "emissive":{"alpha_glow_cutoff":null,"color":[1.0,1.0,1.0],"emittance_texture":%s,"forward_rendering":false,"glow":0.5,"strength":0.5,"uses_base_texture":true},
            "decoded_feature_flags":{"tokens":[%s]},"texture_slots":[%s],"derived_textures":[],"layer_manifest":[],
            "palette_routing":{"layer_channels":[],"material_channel":null},"activation_state":{"state":"active","reason":"synthetic"}})"),
            Family, Family, Params, EmittanceSlot ? *FString::Printf(TEXT("\"%s\""), EmittanceSlot) : TEXT("null"),
            *FString::Join(TokenJson, TEXT(",")), *FString::Join(SlotJson, TEXT(",")));
        return FSCMaterialBuilder::Describe(S, nullptr);
    };
    auto Path = [](const FSCMaterialDesc& D, const TCHAR* Name) { const auto* T = D.Textures.Find(Name); return T ? T->Path : FString(); };
    auto Warned = [](const FSCMaterialDesc& D, const TCHAR* Text)
    { return D.Warnings.ContainsByPredicate([Text](const FString& W) { return W.Contains(Text); }); };

    const TCHAR* PrintParams = TEXT(R"({"DecalTiling":"2.5","DecalSmoothness":"0.75","DecalReflectance":"0.125","GlassTiling":"3"})");
    const FSCMaterialDesc Sheet = Describe(TEXT("GlassPBR"), TEXT("DECAL NORMAL_MAP SECOND_UVS"),
        TEXT("2 normal_gloss,13 decal_sheet"), nullptr, PrintParams);
    TestEqual(TEXT("glass with a decal sheet: glass"), int32(Sheet.Master), int32(ESCMaster::Glass));
    TestFalse(TEXT("glass with a decal sheet: visible"), Sheet.bHidden);
    TestFalse(TEXT("glass with a decal sheet: not two-sided like a decal"), Sheet.bTwoSided);
    TestEqual(TEXT("glass print uses slot 13"), Path(Sheet, TEXT("DecalSheet")), FString(TEXT("tex/13.png")));
    TestEqual(TEXT("glass print uses UV1 under SECOND_UVS"), Sheet.Scalars.FindRef(TEXT("DecalUV2")), 1.f);
    TestEqual(TEXT("print uses its own tiling"), Sheet.Scalars.FindRef(TEXT("DecalTiling")), 2.5f);
    TestEqual(TEXT("print uses its own smoothness"), Sheet.Scalars.FindRef(TEXT("DecalSmoothness")), 0.75f);
    TestEqual(TEXT("print uses its own reflectance"), Sheet.Scalars.FindRef(TEXT("DecalReflectance")), 0.125f);
    TestFalse(TEXT("glass with a decal sheet: no missing sheet warning"), Warned(Sheet, TEXT("TexSlot13")));
    TestFalse(TEXT("glass without a sheet: nothing reported"), Warned(Describe(TEXT("GlassPBR"), TEXT("NORMAL_MAP"), TEXT("2 normal_gloss")), TEXT("TexSlot13")));
    const FSCMaterialDesc PrintedScreen = Describe(TEXT("DisplayScreen"), TEXT("DECAL"), TEXT("13 decal_sheet"));
    TestEqual(TEXT("printed DisplayScreen uses the lit screen"), int32(PrintedScreen.Master), int32(ESCMaster::Screen));
    TestEqual(TEXT("screen print uses the same slot"), Path(PrintedScreen, TEXT("DecalSheet")), FString(TEXT("tex/13.png")));
    TestTrue(TEXT("screen-space lighting excludes the print"), Path(Describe(TEXT("GlassPBR"),
        TEXT("DECAL SCREENSPACE_LIGHTING"), TEXT("13 decal_sheet")), TEXT("DecalSheet")).IsEmpty());

    for (const TCHAR* Family : {TEXT("DisplayScreen"), TEXT("GlassPBR")})
    {
        const FSCMaterialDesc Picture = Describe(Family, TEXT("EMISSIVE_MAP DBA_GLOBAL EMISSIVE_SECOND_UVS"), TEXT("9 emissive"),
            nullptr, TEXT("{}"), TEXT(R"({"TileU":2,"TileV":0,"OffsetU":0.25})"));
        TestEqual(TEXT("pane glow uses slot 9"), Path(Picture, TEXT("ScreenImage")), FString(TEXT("tex/9.png")));
        TestFalse(TEXT("file picture needs no live image binding"), Picture.bLiveScreen);
        TestEqual(TEXT("pane glow uses UV1 under EMISSIVE_SECOND_UVS"), Picture.Scalars.FindRef(TEXT("ScreenImageUV2")), 1.f);
        TestEqual(TEXT("slot 9 transform scales U, and the shader drops its translation"),
            Picture.Vectors.FindRef(TEXT("ScreenUVTransformX")), FLinearColor(2.f, 0.f, 0.f));
        TestEqual(TEXT("slot 9 zero tiling means one"), Picture.Vectors.FindRef(TEXT("ScreenUVTransformY")), FLinearColor(0.f, 1.f, 0.f));
        TestEqual(TEXT("pane glow uses the screen DBA rule"), Picture.Scalars.FindRef(TEXT("ScreenDBA")), 1.f);
        TestEqual(TEXT("pane glow keeps the authored strength"), Picture.Scalars.FindRef(TEXT("EmissiveStrength")),
            float(FSCStarEngine::Get().GlowNits(0.5)));
        const FString ParentPath = FSCMaterialBuilder::ParentPath(Picture.Master, Picture.Blend, Picture.bTwoSided);
        if (UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, *ParentPath))
        {
            UTexture* Default = nullptr;
            TestTrue(ParentPath + TEXT(" has a print texture"), Parent->GetTextureParameterValue(
                FHashedMaterialParameterInfo(FName(TEXT("DecalSheet"))), Default));
            TestTrue(ParentPath + TEXT(" has an image texture"), Parent->GetTextureParameterValue(
                FHashedMaterialParameterInfo(FSCMaterialBuilder::ScreenImageParam), Default));
        }
        else AddError(TEXT("Missing parent ") + ParentPath);
    }
    const FSCMaterialDesc Lens = Describe(TEXT("DisplayScreen"), TEXT("EMISSIVE_MAP PER_VERTEX_TINT TINT_MAP HEIGHT_MAP"),
        TEXT("4 tint,8 height,9 emissive"), nullptr, TEXT(R"({"GlassTiling":"15","GlassVStretch":"0.5"})"));
    TestTrue(TEXT("file-lit lens uses vertex and map tint"),
        Lens.Scalars.FindRef(TEXT("UseVertexTint")) == 1.f && Path(Lens, TEXT("TintMap")) == TEXT("tex/4.png"));
    TestTrue(TEXT("file-lit lens tiles the glass maps and clips by height"),
        Lens.Scalars.FindRef(TEXT("GlassTiling")) == 15.f && Lens.Scalars.FindRef(TEXT("GlassVStretch")) == 0.5f &&
        Path(Lens, TEXT("HeightMap")) == TEXT("tex/8.png") && Lens.Blend == ESCBlend::Masked);
    const FSCMaterialDesc Live = Describe(TEXT("DisplayScreen"), TEXT("EMISSIVE_MAP DBA_GLOBAL EMISSIVE_SECOND_UVS"),
        TEXT("9 render_to_texture,14 emissive"));
    TestTrue(TEXT("live screen accepts image binding"), Live.bLiveScreen);
    TestEqual(TEXT("live screen keeps its strength for binding"), Live.ScreenGlow, float(FSCStarEngine::Get().GlowNits(0.5)));
    TestEqual(TEXT("live screen is dark before binding"), Live.Scalars.FindRef(TEXT("EmissiveStrength")), 0.f);
    TestFalse(TEXT("live screen leaves the image for the binder"), Live.Textures.Contains(TEXT("ScreenImage")));
    TestEqual(TEXT("live screen keeps the binder's UV0"), Live.Scalars.FindRef(TEXT("ScreenImageUV2")), 0.f);
    // Cracks have their own normal map: the pane's surface stays smooth.
    TestEqual(TEXT("cracked glass: the crack map is not its normal"), Path(Describe(TEXT("GlassPBR"), TEXT("CRACKS"), TEXT("3 crack_normal_gloss,10 crack_mask")), TEXT("NormalGlossMap")), FString());
    TestEqual(TEXT("cracked glass: its own normal"), Path(Describe(TEXT("GlassPBR"), TEXT("CRACKS NORMAL_MAP"), TEXT("3 crack_normal_gloss,2 normal_gloss")), TEXT("NormalGlossMap")), FString(TEXT("tex/2.png")));
    // The second layer's maps are not the surface's own.
    const FSCMaterialDesc Blend = Describe(TEXT("Illum"), TEXT("BLENDLAYER"), TEXT("3 secondary_normal_gloss,2 normal_gloss,1 base_color,9 alternate_base_color"));
    TestEqual(TEXT("blended: the first layer's normal"), Path(Blend, TEXT("NormalGlossMap")), FString(TEXT("tex/2.png")));
    TestEqual(TEXT("blended: the first layer's colour"), Path(Blend, TEXT("DiffuseMap")), FString(TEXT("tex/1.png")));
    // The emissive block names a slot, not a file.
    const FSCMaterialDesc Glow = Describe(TEXT("HardSurface"), TEXT("MACRO_EMISSIVE_MAP"), TEXT("14 emissive"), TEXT("TexSlot14"));
    TestEqual(TEXT("emissive map: the file in the named slot"), Path(Glow, TEXT("EmissiveMap")), FString(TEXT("tex/14.png")));
    TestEqual(TEXT("emissive map on"), Glow.Scalars.FindRef(TEXT("UseEmissiveMap")), 1.f);
    // A hair cap's coverage is the alpha of its colour map.
    const FSCMaterialDesc Cap = Describe(TEXT("HairPBR"), TEXT("HAIR_CAP"), TEXT("1 base_color"));
    TestEqual(TEXT("hair cap with a map: masked"), int32(Cap.Blend), int32(ESCBlend::Masked));
    TestEqual(TEXT("hair cap with a map: the map"), Path(Cap, TEXT("DiffuseMap")), FString(TEXT("tex/1.png")));
    TestFalse(TEXT("eyeball: visible"), Describe(TEXT("Eye"), TEXT("NORMAL_MAP VERTCOLORS"), TEXT("1 base_color,2 normal_gloss")).bHidden);
    for (const TCHAR* Layer : {TEXT("NORMAL_MAP EYE_SPECULAR_OVERLAY VERTCOLORS"), TEXT("EYE_AO_OVERLAY VERTCOLORS"), TEXT("EYE_CARUNCLE_BLEND_OVERLAY")})
        TestTrue(TEXT("a layer over the eyeball: not drawn"), Describe(TEXT("Eye"), Layer, TEXT("1 base_color")).bHidden);
    // A hologram without a picture glows in its authored colours; a panel without one is dark.
    TestTrue(TEXT("plain hologram glows"), Describe(TEXT("HologramCIG"), TEXT(""), TEXT("1 unknown")).Scalars.FindRef(TEXT("EmissiveStrength")) > 0.f);
    TestEqual(TEXT("hologram without its picture is dark"), Describe(TEXT("HologramCIG"), TEXT("USE_DIFFUSE_MAP"), TEXT("")).Scalars.FindRef(TEXT("EmissiveStrength"), -1.f), 0.f);
    TestEqual(TEXT("panel without a picture is dark"), Describe(TEXT("UIPlane"), TEXT(""), TEXT("")).Scalars.FindRef(TEXT("EmissiveStrength"), -1.f), 0.f);
    return true;
}

// The game's material starts F0 and gloss at 0, and its file leaves them out at 0: absent is 0, and white is white unless it
// stands over a map (sidecar `specular_gloss`).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsSpecularGloss, "SCBridge.Materials.SpecularGloss", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsSpecularGloss::RunTest(const FString&)
{
    const FString None(TEXT(R"("specular_gloss":{"specular":[0,0,0],"specular_source":"absent","shininess":0,"shininess_source":"absent"})"));
    const auto White = [](const TCHAR* Source)
    { return FString::Printf(TEXT(R"("specular_gloss":{"specular":[1,1,1],"specular_source":"%s","shininess":204,"shininess_source":"authored"})"), Source); };
    const auto Describe = [](const TCHAR* Family, const FString& Facts, bool bSpecularMap)
    {
        FSCSubmaterial S; S.Name = TEXT("m"); S.ShaderFamily = Family;
        S.Json = FString::Printf(TEXT(R"({"shader_family":"%s","shader":"%s",%s,"authored_attributes":[{"name":"Diffuse","value":"1,1,1"}],
            "decoded_feature_flags":{"tokens":["NORMAL_MAP"]},"texture_slots":[%s{"slot":"TexSlot2","role":"normal_gloss","source_path":"n.dds","export_path":"n.dds"}],
            "derived_textures":[{"role":"roughness","source_path":"n.dds","export_path":"g.dds"}]})"), Family, Family, *Facts,
            bSpecularMap ? TEXT(R"({"slot":"TexSlot4","role":"specular_support","export_path":"s.dds"},)") : TEXT(""));
        return FSCMaterialBuilder::Describe(S, nullptr);
    };
    const auto Check = [&](const TCHAR* What, const FSCMaterialDesc& D, const FLinearColor* F0, float MapFactor)
    {
        const FLinearColor* Got = D.Vectors.Find(TEXT("SpecularColor"));
        TestTrue(FString(What) + TEXT(": F0"), F0 ? Got && Near(*Got, *F0) : !Got);
        TestEqual(FString(What) + TEXT(": the gloss map is used"), D.Scalars.FindRef(TEXT("UseSmoothnessMap")), 1.f);
        TestEqual(FString(What) + TEXT(": gloss"), D.Scalars.FindRef(TEXT("GlossMult"), -1.f), MapFactor);
    };
    const FLinearColor Zero = FLinearColor::Black, One = FLinearColor::White;
    Check(TEXT("nothing in the file"), Describe(TEXT("Illum"), None, true), &Zero, 0.f);
    Check(TEXT("nothing in the file, glass"), Describe(TEXT("GlassPBR"), None, false), &Zero, 0.f);
    Check(TEXT("a sidecar without the facts"), Describe(TEXT("Illum"), TEXT(R"("index":0)"), false), &Zero, 0.f);
    Check(TEXT("a white reflectance"), Describe(TEXT("Illum"), White(TEXT("authored")), false), &One, 0.8f);
    Check(TEXT("white over a map"), Describe(TEXT("Illum"), White(TEXT("map")), true), &One, 0.8f);
    const FSCMaterialDesc Lost = Describe(TEXT("Illum"), White(TEXT("map")), false);
    Check(TEXT("white over a map that is not there"), Lost, nullptr, 0.8f);
    TestTrue(TEXT("the lost map is reported"), Lost.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("specular map")); }));
    // The game's hair shader reads neither value and its eye shader no gloss: there is no value of the game's to take.
    Check(TEXT("hair"), Describe(TEXT("HairPBR"), None, false), nullptr, 1.f);
    Check(TEXT("eye"), Describe(TEXT("Eye"), None, false), &Zero, 1.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsPackageRules, "SCBridge.Materials.PackageRules", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsPackageRules::RunTest(const FString&)
{
    // Real-package invariants (-SCPackage=<export root>): every referenced submaterial, no per-asset expectations.
    FString Folder;
    if (!FParse::Value(FCommandLine::Get(), TEXT("SCPackage="), Folder) || !FPaths::DirectoryExists(Folder))
    { AddInfo(TEXT("PACKAGE_RULES skipped: no -SCPackage export root")); return true; }
    FSCFolderPackageSource Source(Folder); FSCSceneManifest M; FString Error;
    if (!TestTrue(TEXT("package reads: ") + Error, FSCPackageReader::Read(Source, M, Error))) return false;
    int32 Decals = 0, Glowing = 0, Silent = 0, Cards = 0, V2 = 0, Disagree = 0, Grown = 0, Checked = 0, Dropped = 0;
    for (const FSCMaterialSet& Set : M.Materials)
        for (const FSCSubmaterial& Sub : Set.Submaterials)
        {
            const FSCMaterialDesc D = FSCMaterialBuilder::Describe(Sub, M.Palettes.Num() ? &M.Palettes[0] : nullptr);
            const FString Where = Set.Path + TEXT(":") + Sub.Name;
            if (D.bV2)
            {
                // Cross-check the sidecar v2 objects against the v1 attribute evaluation (informational).
                ++V2;
                const FSCMaterialDesc A = FSCMaterialBuilder::Describe(Sub, M.Palettes.Num() ? &M.Palettes[0] : nullptr, false);
                TArray<FString> Diff;
                if (!FMath::IsNearlyEqual(A.Scalars.FindRef(TEXT("EmissiveStrength")), D.Scalars.FindRef(TEXT("EmissiveStrength")), 1e-3f))
                    Diff.Add(FString::Printf(TEXT("strength attr=%g v2=%g"), A.Scalars.FindRef(TEXT("EmissiveStrength")), D.Scalars.FindRef(TEXT("EmissiveStrength"))));
                if (!A.Vectors.FindRef(TEXT("EmissiveColor")).Equals(D.Vectors.FindRef(TEXT("EmissiveColor")), 1e-3f))
                    Diff.Add(TEXT("tint attr=") + A.Vectors.FindRef(TEXT("EmissiveColor")).ToString() + TEXT(" v2=") + D.Vectors.FindRef(TEXT("EmissiveColor")).ToString());
                if (A.bForward != D.bForward) Diff.Add(TEXT("forward"));
                if (A.bTwoSided != D.bTwoSided) Diff.Add(FString::Printf(TEXT("two_sided attr=%d v2=%d"), A.bTwoSided, D.bTwoSided));
                if (A.Blend != D.Blend || A.Master != D.Master) Diff.Add(FString::Printf(TEXT("blend/master attr=%d/%d v2=%d/%d"), int32(A.Blend), int32(A.Master), int32(D.Blend), int32(D.Master)));
                if (Diff.Num()) { ++Disagree; AddInfo(TEXT("V2_DIFF ") + Where + TEXT(" ") + FString::Join(Diff, TEXT("; "))); }
            }
            if (Sub.ShaderFamily == TEXT("Vegetation") || Sub.ShaderFamily == TEXT("Organic"))
            {
                ++Grown;
                TestTrue(Where + TEXT(" does not fall back"), D.Master != ESCMaster::Fallback);
                CheckParameters(*this, D, !D.bHidden, Checked, Dropped);
                if (D.Warnings.Num()) AddInfo(Where + TEXT(": ") + FString::Join(D.Warnings, TEXT("; ")));
            }
            if (Sub.ShaderFamily == TEXT("MeshDecal"))
            {
                ++Decals;
                TestTrue(Where + TEXT(" MeshDecal never opaque"), D.Blend == ESCBlend::Translucent && D.bNonNanite
                    && (D.Master == ESCMaster::MeshDecal || D.Master == ESCMaster::MeshDecalRelief || D.bHidden));
            }
            if (D.bGlowCard)
            {
                ++Cards;
                // Emitting, or a %DECAL glow-only overlay at strength 0 (runtime-driven by controls.engine_glow).
                TestTrue(Where + TEXT(" glow card is additive, alpha-weighted and non-Nanite"), D.bNonNanite
                    && D.Scalars.FindRef(TEXT("AlphaWeight")) == 1.f && (D.Scalars.FindRef(TEXT("EmissiveStrength")) > 0.f || Sub.Json.Contains(TEXT("%DECAL"))));
                continue;
            }
            if (D.Master == ESCMaster::EmissiveUnlit) continue;
            // Schema v2 emittance maps can emit without a Glow attribute (e.g. MACRO_EMISSIVE_MAP).
            // Check their authored strength directly; the legacy no-Glow invariant does not apply.
            TSharedPtr<FJsonObject> Json;
            const TSharedPtr<FJsonObject>* Emissive = nullptr;
            FString Emittance;
            double AuthoredStrength = 0;
            if (D.bV2 && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Sub.Json), Json)
                && Json->TryGetObjectField(TEXT("emissive"), Emissive)
                && (*Emissive)->TryGetStringField(TEXT("emittance_texture"), Emittance) && !Emittance.IsEmpty()
                && (*Emissive)->TryGetNumberField(TEXT("strength"), AuthoredStrength))
            {
                double AuthoredGlow = 0; // absent = 0 (decomposed-export-contract.md)
                (*Emissive)->TryGetNumberField(TEXT("glow"), AuthoredGlow);
                TestEqual(Where + TEXT(" emittance map uses the authored v2 glow, or unit instance glow without one"),
                    D.Scalars.FindRef(TEXT("EmissiveStrength")),
                    D.bHidden ? 0.f : AuthoredGlow > 0 ? GlowNits(AuthoredGlow) : float(AuthoredStrength) * UnitGlowNits());
                Glowing += AuthoredStrength > 0;
                continue;
            }
            const bool bGlow = Sub.Json.Contains(TEXT("\"Glow\""), ESearchCase::CaseSensitive);
            const float Strength = D.Scalars.FindRef(TEXT("EmissiveStrength"));
            if (Sub.Name == TEXT("emissives")) // the Gladius wing-tip / under-wing strips when this package is the Gladius
            {
                const FLinearColor C = D.Vectors.FindRef(TEXT("EmissiveColor")) * D.Vectors.FindRef(TEXT("DiffuseColor"));
                TestTrue(Where + TEXT(" emits blue (b > g > r)"), Strength > 0.f && C.B > C.G && C.G > C.R);
            }
            // Ping shines with one scene unit at the least, whatever its Glow.
            if (!bGlow && D.Master != ESCMaster::Ping && !Sub.Json.Contains(TEXT("EMITTANCE_MAP"), ESearchCase::CaseSensitive)) { ++Silent; TestEqual(Where + TEXT(" no Glow -> no emission"), Strength, 0.f); }
            else if (Strength > 0.f)
            {
                ++Glowing;
                // A black palette/base colour may legitimately suppress emission. Validate the
                // authored tint instead of requiring its product with every palette to be nonblack.
                const FLinearColor Tint = D.Vectors.FindRef(TEXT("EmissiveColor"));
                const TArray<TSharedPtr<FJsonValue>>* Color;
                if (D.bV2 && Json && Json->TryGetObjectField(TEXT("emissive"), Emissive)
                    && (*Emissive)->TryGetArrayField(TEXT("color"), Color) && Color->Num() == 3)
                {
                    const FLinearColor Expected((*Color)[0]->AsNumber(), (*Color)[1]->AsNumber(), (*Color)[2]->AsNumber());
                    TestTrue(Where + TEXT(" emission tint follows the authored v2 colour"), Tint.Equals(Expected, 1.e-4f));
                }
                else TestTrue(Where + TEXT(" emitting legacy material has a tint"), Tint.R + Tint.G + Tint.B > 0.f);
            }
        }
    AddInfo(FString::Printf(TEXT("PACKAGE_RULES decals=%d glow_cards=%d glowing=%d no_glow=%d v2=%d v2_disagree=%d plants_and_rocks=%d"), Decals, Cards, Glowing, Silent, V2, Disagree, Grown));
    return true;
}

// WP-W6: plants, bark and rocks by the game's slots and parameter names; every value reaches its master.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsPlants, "SCBridge.Materials.Plants", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsPlants::RunTest(const FString&)
{
    FSCFolderPackageSource Source(FixtureDir()); FSCSceneManifest M; FString Error;
    if (!TestTrue(TEXT("plants read: ") + Error, FSCPackageReader::Read(Source, M, Error, TEXT("scene_plants.json")) && M.Materials.Num() == 1)) return false;
    const auto Describe = [&](const TCHAR* Name, ESCMaster Master, ESCBlend Blend, bool bTwoSided, int32 Warnings)
    {
        const FSCSubmaterial* Sub = M.Materials[0].Submaterials.FindByPredicate([&](const FSCSubmaterial& S) { return S.Name == Name; });
        FSCMaterialDesc D;
        if (!TestNotNull(Name, Sub)) return D;
        D = FSCMaterialBuilder::Describe(*Sub, nullptr);
        TestEqual(FString(Name) + TEXT(" master"), FString(FSCMaterialBuilder::MasterName(D.Master)), FString(FSCMaterialBuilder::MasterName(Master)));
        TestEqual(FString(Name) + TEXT(" blend"), int32(D.Blend), int32(Blend));
        TestEqual(FString(Name) + TEXT(" two-sided"), D.bTwoSided, bTwoSided);
        TestFalse(FString(Name) + TEXT(" is drawn by Nanite"), D.bNonNanite);
        TestEqual(FString(Name) + TEXT(" warnings: ") + FString::Join(D.Warnings, TEXT(" | ")), D.Warnings.Num(), Warnings);
        int32 Checked = 0, Dropped = 0;
        if (Master != ESCMaster::Fallback) CheckParameters(*this, D, true, Checked, Dropped);
        return D;
    };
    const auto Scalar = [&](const FSCMaterialDesc& D, const TCHAR* Name, float Expected)
    {
        const float* Value = D.Scalars.Find(Name);
        if (TestNotNull(D.Name + TEXT(" ") + Name, Value)) TestEqual(D.Name + TEXT(" ") + Name, *Value, Expected);
    };
    const auto Texture = [&](const FSCMaterialDesc& D, const TCHAR* Name, const TCHAR* Path, ESCTextureRole Role)
    {
        const FSCTextureKey Key = D.Textures.FindRef(Name);
        TestEqual(D.Name + TEXT(" ") + Name, Key.Path, FString(TEXT("tex/")) + Path);
        TestEqual(D.Name + TEXT(" ") + Name + TEXT(" role"), int32(Key.Role), int32(Role));
    };
    {
        const FSCMaterialDesc D = Describe(TEXT("leaf"), ESCMaster::Vegetation, ESCBlend::Masked, true, 0);
        Texture(D, TEXT("DiffuseMap"), TEXT("leaf_table.dds"), ESCTextureRole::Color);
        Texture(D, TEXT("ColorIndexMap"), TEXT("leaf_index.dds"), ESCTextureRole::Linear);
        Texture(D, TEXT("SubsurfaceMap"), TEXT("leaf_mask.dds"), ESCTextureRole::Linear);
        Texture(D, TEXT("DetailMap"), TEXT("leaf_detail.dds"), ESCTextureRole::Linear);
        Texture(D, TEXT("SmoothnessMap"), TEXT("leaf_ddna_smoothness.dds"), ESCTextureRole::Linear);
        Scalar(D, TEXT("UseColorLookup"), 1.f); Scalar(D, TEXT("UseTransmission"), 1.f); Scalar(D, TEXT("AlphaTest"), 0.45f);
        Scalar(D, TEXT("ApplyVertexAO"), 1.f); Scalar(D, TEXT("VertexAOFadeInDistance"), 10.f); Scalar(D, TEXT("FlipBackfaceNormals"), 1.f);
        Scalar(D, TEXT("DetailTilingMultiplier"), 20.f); Scalar(D, TEXT("DetailBumpScale"), 0.1f); Scalar(D, TEXT("DetailGlossScale"), 0.5f);
        Scalar(D, TEXT("Wind_AssetFlexibiliy"), 0.6f); Scalar(D, TEXT("Wind_AssetScale2"), 2.25f); Scalar(D, TEXT("Wind_DetailWindResponse"), 1.f);
        TestTrue(TEXT("light through the leaf"), Near(D.Vectors.FindRef(TEXT("TransmittanceColorMultiplier")), FLinearColor(0.4f, 0.5f, 0.6f)));
    }
    {
        // Only the mesh knows whether the importer cut its leaf cards to their outline. A card that it could not cut keeps its
        // alpha test, also where another mesh with the same material is cut.
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
        ON_SCOPE_EXIT { World->DestroyWorld(false); };
        FSCImportMaterials Phase; TArray<FString> Ignored;
        Phase.Describe(M); Phase.Instantiate(World->SpawnActor<ASCVehicle>(), Ignored, 0);
        const auto Drawn = [&](const TCHAR* Name, bool bCut)
        {
            const int32 Ordinal = M.Materials[0].Submaterials.IndexOfByPredicate([&](const FSCSubmaterial& S) { return S.Name == Name; });
            return Phase.Find(M.Materials[0].Path, FString(), Ordinal, TEXT("plant.glb"), FString(), bCut);
        };
        const UMaterialInterface *Card = Drawn(TEXT("leaf"), false), *Leaf = Drawn(TEXT("leaf"), true), *Stem = Drawn(TEXT("stem"), true);
        if (!TestTrue(TEXT("a card, a cut leaf and a stem have a material"), Card && Leaf && Stem)) return false;
        TestEqual(TEXT("a card that is not cut keeps its alpha test"), int32(Card->GetBlendMode()), int32(BLEND_Masked));
        TestEqual(TEXT("a cut leaf is solid"), int32(Leaf->GetBlendMode()), int32(BLEND_Opaque));
        TestTrue(TEXT("both have two sides"), Card->IsTwoSided() && Leaf->IsTwoSided());
        TestTrue(TEXT("cut leaves share their material"), Drawn(TEXT("leaf"), true) == Leaf);
        TestTrue(TEXT("a solid part has one material"), Drawn(TEXT("stem"), false) == Stem);
    }
    {
        const FSCMaterialDesc D = Describe(TEXT("dead_leaf"), ESCMaster::Vegetation, ESCBlend::Masked, true, 0);
        Texture(D, TEXT("DiffuseMap"), TEXT("dead_diff.dds"), ESCTextureRole::Color);
        Scalar(D, TEXT("UseColorLookup"), 0.f); Scalar(D, TEXT("UseTransmission"), 0.f);
        Scalar(D, TEXT("Wind_AssetFlexibiliy"), 0.f); Scalar(D, TEXT("Wind_AssetNoiseIntensity"), 0.f); // no wind token
    }
    {
        const FSCMaterialDesc D = Describe(TEXT("stem"), ESCMaster::Vegetation, ESCBlend::Opaque, false, 0);
        Scalar(D, TEXT("Wind_AssetFlexibiliy"), 0.6f); Scalar(D, TEXT("Wind_AssetNoiseIntensity"), 0.f); // bends, does not flutter
        Scalar(D, TEXT("ApplyVertexAO"), 1.f);
        TestFalse(TEXT("a stem has neither table nor transmission"), D.Scalars.Contains(TEXT("UseColorLookup")) || D.Scalars.Contains(TEXT("UseTransmission")));
        TestEqual(TEXT("a stem's reflectance map goes into its colour"), D.VectorMeans.FindRef(TEXT("SpecularColor")).Path, FString(TEXT("tex/stem_spec.dds")));
    }
    {
        const FSCMaterialDesc D = Describe(TEXT("bark"), ESCMaster::OrganicWind, ESCBlend::Opaque, false, 0);
        Texture(D, TEXT("Layer2HeightMap"), TEXT("layer2_displ.dds"), ESCTextureRole::Linear);
        Scalar(D, TEXT("PlanetDriven"), 1.f); Scalar(D, TEXT("UseHeightBlend"), 1.f); Scalar(D, TEXT("VertexColorHeightBlend"), 1.f);
        Scalar(D, TEXT("UseBlendMask"), 0.f); Scalar(D, TEXT("Wind_AssetScale"), 8.f); Scalar(D, TEXT("Layer1Tiling"), 2.f);
        TestTrue(TEXT("three layers"), D.Vectors.FindRef(TEXT("LayersUsed")).Equals(FLinearColor(1, 1, 1, 0)));
        TestTrue(TEXT("height bias"), D.Vectors.FindRef(TEXT("LayerHeightBias")).Equals(FLinearColor(0.4f, 0.3f, 0.2f, 0.f)));
        TestTrue(TEXT("height scale"), D.Vectors.FindRef(TEXT("LayerHeightScale")).Equals(FLinearColor(1.f, 0.9f, 0.8f, 1.f)));
        TestTrue(TEXT("falloff"), D.Vectors.FindRef(TEXT("LayerFalloff")).Equals(FLinearColor(0.5f, 0.5f, 0.25f, 0.f)));
        TestTrue(TEXT("tint"), Near(D.Vectors.FindRef(TEXT("Layer1Tint")), FLinearColor(0.6f, 0.6f, 0.6f)));
    }
    {
        const FSCMaterialDesc D = Describe(TEXT("rock"), ESCMaster::Organic, ESCBlend::Opaque, false, 1); // light through layer 2
        Texture(D, TEXT("BlendMaskMap"), TEXT("rock_mask.dds"), ESCTextureRole::Linear);
        Texture(D, TEXT("MacroNormalMap"), TEXT("rock_ddna.dds"), ESCTextureRole::Normal);
        Texture(D, TEXT("MacroSmoothnessMap"), TEXT("rock_ddna_smoothness.dds"), ESCTextureRole::Linear);
        Texture(D, TEXT("MacroOverlayMap"), TEXT("rock_overlay.dds"), ESCTextureRole::Color);
        Texture(D, TEXT("Layer3DetailMap"), TEXT("detail_b.dds"), ESCTextureRole::Linear);
        Scalar(D, TEXT("Layer1DetailTiling"), 6.f); Scalar(D, TEXT("Layer1DetailBump"), 0.5f); Scalar(D, TEXT("MacroTiling"), 2.f);
        Scalar(D, TEXT("Layer3_TerrainBlendAmount"), 0.6f); Scalar(D, TEXT("Layer3_UseGroundLUT"), 1.f); Scalar(D, TEXT("Layer2_TerrainBlendAmount"), 0.f);
        Scalar(D, TEXT("HeightBlendMode"), 0.f); Scalar(D, TEXT("WorldSpaceLayerTiling"), 1.f);
        TestFalse(TEXT("a rock has no wind"), D.Scalars.Contains(TEXT("Wind_AssetFlexibiliy")));
    }
    {
        const FSCMaterialDesc D = Describe(TEXT("moss"), ESCMaster::Organic, ESCBlend::Opaque, false, 0);
        Scalar(D, TEXT("UseHeightBlend"), 0.f); Scalar(D, TEXT("PlanetDriven"), 0.f); Scalar(D, TEXT("UseMacroOverlay"), 0.f);
        TestTrue(TEXT("four layers"), D.Vectors.FindRef(TEXT("LayersUsed")).Equals(FLinearColor(1, 1, 1, 1)));
    }
    Describe(TEXT("bare"), ESCMaster::Fallback, ESCBlend::Opaque, false, 1);
    return true;
}

// WP-W6: the generated valley's ground from the `ground` of a kit.json and a valley.json (seams S2 and S3).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsValleyGround, "SCBridge.Materials.ValleyGround", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsValleyGround::RunTest(const FString&)
{
    // The generator's own fixtures: the kit it read and the valley it wrote.
    const FString Fixtures = IPluginManager::Get().FindPlugin(TEXT("SCBridge"))->GetBaseDir() / TEXT("../../crates/uc-valley/tests/fixtures");
    FString Kit, Valley, Error;
    if (!TestTrue(TEXT("kit reads"), FFileHelper::LoadFileToString(Kit, *(Fixtures / TEXT("kit_min/kit.json"))))
        || !TestTrue(TEXT("valley reads"), FFileHelper::LoadFileToString(Valley, *(Fixtures / TEXT("valley_min/valley.json"))))) return false;
    FSCMaterialDesc D;
    if (!TestTrue(TEXT("described: ") + Error, FSCMaterialBuilder::DescribeGround(Kit, Valley, D, Error))) return false;
    TestEqual(TEXT("master"), int32(D.Master), int32(ESCMaster::Ground));
    TestEqual(TEXT("asset"), FSCMaterialBuilder::ParentPath(D.Master, D.Blend, D.bTwoSided), FString(TEXT("/SCBridge/Materials/M_SC_Ground.M_SC_Ground")));
    TestFalse(TEXT("drawn by Nanite"), D.bNonNanite);
    TestEqual(TEXT("complete"), D.Warnings.Num(), 0);
    TestEqual(TEXT("three ground layers described"), D.GroundLayers.Num(), 3);
    TestEqual(TEXT("layer 1 color"), D.GroundLayers[0].Color.Path, FString(TEXT("Data/Fixture/soil_color.png")));
    TestEqual(TEXT("layer 3 height"), D.GroundLayers[2].Height.Path, FString(TEXT("Data/Fixture/bedrock_height.png")));
    TestEqual(TEXT("a PNG gloss picture holds roughness"), int32(D.GroundLayers[1].Smoothness.Role), int32(ESCTextureRole::DerivedRoughness));
    TestEqual(TEXT("tile in metres"), D.Vectors.FindRef(TEXT("LayerTile0")).R, 2.f);
    const FLinearColor Flags0 = D.Vectors.FindRef(TEXT("LayerFlags0"));
    TestTrue(TEXT("only bedrock is stone everywhere"), Flags0.R == 0.f && Flags0.G == 0.f && Flags0.B == 1.f);
    int32 Checked = 0, Dropped = 0;
    CheckParameters(*this, D, true, Checked, Dropped);
    TestTrue(TEXT("every vector parameter reaches M_SC_Ground"), Checked >= 2 && Dropped == 0);

    // M_SC_Ground master check (WP-W10 PR 1): packed Texture2DArrays + atlas present, no 13 m square hash.
    if (UMaterial* GroundMaster = LoadObject<UMaterial>(nullptr, TEXT("/SCBridge/Materials/M_SC_Ground.M_SC_Ground")))
    {
        for (const TCHAR* TexParam : {TEXT("GroundColorArray"), TEXT("GroundNormalArray"), TEXT("GroundSmoothHeightArray"),
                                      TEXT("GroundMediumNormalArray"), TEXT("GroundLayerAtlas")})
        {
            UTexture* Dummy = nullptr;
            TestTrue(FString::Printf(TEXT("M_SC_Ground exposes %s"), TexParam),
                     GroundMaster->GetTextureParameterValue(FMaterialParameterInfo(TexParam), Dummy) && Dummy != nullptr);
        }
#if WITH_EDITOR
        bool bHasSampleGrad = false, bHas13mSquares = false;
        for (UMaterialExpression* E : GroundMaster->GetPartial<FMaterialBuildData>().GetExpressions())
            if (const auto* C = Cast<UMaterialExpressionCustom>(E))
            {
                if (C->Code.Contains(TEXT("SampleGrad")) && C->Code.Contains(TEXT("[branch]"))) bHasSampleGrad = true;
                if (C->Code.Contains(TEXT("floor(UV / 13)"))) bHas13mSquares = true;
            }
        TestTrue(TEXT("M_SC_Ground uses branched explicit SampleGrad"), bHasSampleGrad);
        TestFalse(TEXT("M_SC_Ground has no 13 m square switch"), bHas13mSquares);
#endif
    }
    else AddError(TEXT("M_SC_Ground master missing"));

    TestTrue(TEXT("the valley's order counts"), FSCMaterialBuilder::DescribeGround(Kit, TEXT("{\"ground\":[2,0]}"), D, Error));
    TestEqual(TEXT("bedrock first"), D.GroundLayers[0].Color.Path, FString(TEXT("Data/Fixture/bedrock_color.png")));
    TestEqual(TEXT("and nothing left of before"), D.GroundLayers.Num(), 2);
    // More than 4 layers (up to 32) are now supported.
    TestTrue(TEXT("five ground layers supported"), FSCMaterialBuilder::DescribeGround(Kit, TEXT("{\"ground\":[0,1,2,0,1]}"), D, Error));
    TestEqual(TEXT("five layers recorded"), D.GroundLayers.Num(), 5);
    TestTrue(TEXT("second vector group populated"), D.Vectors.Contains(TEXT("LayerTile1")));
    // A kit from the archive has "tile_mm": null.
    TestTrue(TEXT("a layer without a tile size"), FSCMaterialBuilder::DescribeGround(TEXT("{\"version\":1,\"ground\":[{\"color\":\"a.dds\",\"tile_mm\":null}]}"), TEXT("{\"ground\":[0]}"), D, Error));
    TestEqual(TEXT("has the client's"), D.Vectors.FindRef(TEXT("LayerTile0")).R, 4.f);
    TestEqual(TEXT("and says which pictures it lacks"), D.Warnings.Num(), 3);
    for (const TCHAR* Bad : {TEXT("{}"), TEXT("{\"ground\":[]}"), TEXT("{\"ground\":[3]}"), TEXT("{\"ground\":[-1]}"), TEXT("{\"ground\":[0.5]}")})
    {
        Error.Reset();
        TestFalse(FString(TEXT("refused: ")) + Bad, FSCMaterialBuilder::DescribeGround(Kit, Bad, D, Error) || Error.IsEmpty());
    }
    Error.Reset();
    const auto BodyKit = [](int32 Version) {
        return FString::Printf(TEXT(R"({"version":%d,"ground":[{"use":"soil","surface":"sand","color":"sand.dds"}]})"), Version);
    };
    TestTrue(TEXT("a whole body's ground kit is read"), FSCMaterialBuilder::DescribeGround(BodyKit(2), TEXT("{\"ground\":[0]}"), D, Error));
    TestEqual(TEXT("with its layer"), D.GroundLayers.Num(), 1);
    Error.Reset();
    TestFalse(TEXT("a later version is refused"), FSCMaterialBuilder::DescribeGround(BodyKit(3), TEXT("{\"ground\":[0]}"), D, Error));
    TestTrue(TEXT("and named in one line"), Error.Contains(TEXT("version")) && !Error.Contains(TEXT("\n")));
    return true;
}

#if WITH_EDITOR
namespace
{
/** What a master's graph gives for one input, with white pictures and vertex colours (Set's `VertexColor` replaces them), and Set (also for
 *  `TextureCoordinate` and `Time`) in place of the parameters' defaults. A custom node of these graphs gives 1 there. Only the arithmetic that they use. */
FLinearColor GraphValue(FAutomationTestBase& Test, const UMaterialInterface& Master, const FExpressionInput* Input, const TMap<FName, float>& Set)
{
    UMaterialExpression* E = nullptr;
    if (Input) E = Input->Expression;
    if (!Test.TestNotNull(TEXT("a connected input"), E)) return FLinearColor::Black;
    const auto Splat = [](float V) { return FLinearColor(V, V, V, V); };
    const auto In = [&](int32 I) { return GraphValue(Test, Master, E->GetInput(I), Set); };
    const FString Kind = E->GetClass()->GetName().Replace(TEXT("MaterialExpression"), TEXT(""));
    if (Kind == TEXT("VertexColor")) return Splat(Set.Contains(TEXT("VertexColor")) ? Set[TEXT("VertexColor")] : 1.f);
    if (Kind == TEXT("TextureCoordinate") || Kind == TEXT("Time")) return Splat(Set.FindRef(FName(*Kind)));
    if (Kind == TEXT("BumpOffset")) return In(0); // where the height map is black
    if (Kind == TEXT("AppendVector"))
    {
        const auto Part = [&](int32 I)
        {
            const FExpressionInput& From = *E->GetInput(I);
            const auto Green = [](const auto& M) { return M.MaskG && !M.MaskR; };
            const bool bOutput = !From.Mask && From.Expression && From.Expression->GetOutputs().IsValidIndex(From.OutputIndex);
            return Green(From) || (bOutput && Green(From.Expression->GetOutputs()[From.OutputIndex])) ? In(I).G : In(I).R;
        };
        return FLinearColor(Part(0), Part(1), 0.f);
    }
    if (Kind.StartsWith(TEXT("TextureSample")) || Kind == TEXT("Custom")) return Splat(1.f);
    if (E->HasAParameterName())
    {
        const FName Name = E->GetParameterName();
        if (const float* V = Set.Find(Name)) return Splat(*V);
        float Scalar = 0.f; FLinearColor Vector(0.f, 0.f, 0.f);
        if (Master.GetScalarParameterDefaultValue(FHashedMaterialParameterInfo(Name), Scalar)) return Splat(Scalar);
        Test.TestTrue(Name.ToString() + TEXT(" has a default"), Master.GetVectorParameterDefaultValue(FHashedMaterialParameterInfo(Name), Vector));
        return Vector;
    }
    if (const auto* C = Cast<UMaterialExpressionConstant>(E)) return Splat(C->R);
    if (const auto* C3 = Cast<UMaterialExpressionConstant3Vector>(E)) return C3->Constant;
    if (Kind == TEXT("Multiply")) return In(0) * In(1);
    if (Kind == TEXT("Add")) return In(0) + In(1);
    if (Kind == TEXT("Subtract")) return In(0) - In(1);
    if (Kind == TEXT("Divide")) return In(0) / In(1);
    if (Kind == TEXT("OneMinus")) return Splat(1.f) - In(0);
    if (Kind == TEXT("LinearInterpolate")) { const FLinearColor A = In(0), T = In(2); return A + (In(1) - A) * T; }
    if (Kind == TEXT("DotProduct")) { const FLinearColor P = In(0) * In(1); return Splat(P.R + P.G + P.B); }
    const auto Each = [](const FLinearColor& A, auto&& F) { return FLinearColor(F(A.R), F(A.G), F(A.B), F(A.A)); };
    if (Kind == TEXT("Saturate")) return Each(In(0), [](float V) { return FMath::Clamp(V, 0.f, 1.f); });
    if (Kind == TEXT("Max"))
    {
        const FLinearColor A = In(0), B = In(1);
        return FLinearColor(FMath::Max(A.R, B.R), FMath::Max(A.G, B.G), FMath::Max(A.B, B.B), FMath::Max(A.A, B.A));
    }
    Test.AddError(TEXT("GraphValue does not know ") + Kind);
    return FLinearColor::Black;
}
}

// Illum.cfxb GetMaterialAttribs: the glow of a blended surface is masked by its finished opacity, and the pass blends by that opacity
// once more. The light of the room is only blended. By numbers, from the graphs of both masters.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsBlendedGlow, "SCBridge.Materials.BlendedGlow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsBlendedGlow::RunTest(const FString&)
{
    for (ESCMaster Master : {ESCMaster::Translucent, ESCMaster::IllumBlend})
    {
        const FString Path = FSCMaterialBuilder::ParentPath(Master, ESCBlend::Translucent, false);
        const UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, *Path);
        if (!TestNotNull(Path, Parent)) continue;
        const UMaterialExpressionSubstrateSlabBSDF* Slab = nullptr; const UMaterialExpressionSubstrateWeight* Weight = nullptr;
        for (UMaterialExpression* E : Parent->GetMaterial()->GetPartial<FMaterialBuildData>().GetExpressions())
        {
            if (const auto* S = Cast<UMaterialExpressionSubstrateSlabBSDF>(E)) Slab = S;
            if (const auto* W = Cast<UMaterialExpressionSubstrateWeight>(E)) Weight = W;
        }
        if (!TestNotNull(Path + TEXT(" slab"), Slab) || !TestNotNull(Path + TEXT(" weight"), Weight)) continue;
        const auto At = [&](const FExpressionInput& Input, float Opacity, float Cutoff = 0.f, float Vertex = 1.f)
        {
            return GraphValue(*this, *Parent, &Input, {{TEXT("Opacity"), Opacity}, {TEXT("AlphaGlowCutoff"), Cutoff}, {TEXT("VertexColor"), Vertex},
                {TEXT("UseVertexAlpha"), 1.f}, {TEXT("EmissiveStrength"), 1000.f}, {TEXT("EmissiveColor"), 1.f}, {TEXT("BlendSpecularColor"), 0.04f}}).G;
        };
        const FExpressionInput &Glow = Slab->EmissiveColor, &Lit = Slab->DiffuseAlbedo;
        TestEqual(Path + TEXT(": the whole glow at opacity 1"), At(Glow, 1.f), 1000.f, 0.01f);
        TestEqual(Path + TEXT(": a hundredth of it at opacity 0.01"), At(Glow, 0.01f), 10.f, 0.01f);
        TestEqual(Path + TEXT(": the cutoff is a ramp"), At(Glow, 0.75f, 0.5f), 500.f, 0.01f);
        TestEqual(Path + TEXT(": and it is blended by the same opacity"), At(Weight->Weight, 0.01f), 0.01f, 1e-5f);
        TestTrue(Path + TEXT(": the room lights it"), At(Lit, 1.f) > 0.5f);
        TestEqual(Path + TEXT(": and that light is only blended"), At(Lit, 0.01f), At(Lit, 1.f), 1e-5f);
        // Without a second layer the vertex alpha is part of the opacity; with one it blends the layers.
        if (Master == ESCMaster::Translucent) TestEqual(Path + TEXT(": vertex alpha"), At(Glow, 0.01f, 0.f, 0.5f), 5.f, 0.01f);
    }
    return true;
}

// The constant move of a blended Illum surface: the diffuse slot's matrix gives a scale of TileU and a move of TileU x rate x amplitude.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsMovingPicture, "SCBridge.Materials.MovingPicture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsMovingPicture::RunTest(const FString&)
{
    const auto Describe = [](const TCHAR* Family, const TCHAR* TexMod)
    {
        FSCSubmaterial S; S.Name = TEXT("m"); S.ShaderFamily = Family;
        S.Json = FString::Printf(TEXT(R"({"authored_attributes":[{"name":"Shader","value":"%s"},{"name":"Opacity","value":"0.5"}],"texture_slots":[
            {"slot":"TexSlot1","role":"base_color","is_virtual":false,"export_path":"tex/1.png","texture_transform":{"attributes":%s}}]})"), Family, TexMod);
        return FSCMaterialBuilder::Describe(S, nullptr);
    };
    const TCHAR* Moves = TEXT(R"({"TileU":2,"TileV":0,"TexMod_UOscillatorType":2,"TexMod_UOscillatorRate":1,"TexMod_UOscillatorAmplitude":1})");
    const FSCMaterialDesc D = Describe(TEXT("Illum"), Moves);
    TestEqual(TEXT("a blended surface"), int32(D.Master), int32(ESCMaster::Translucent));
    TestEqual(TEXT("scale 2, and a tiling of 0 is 1"), D.Vectors.FindRef(TEXT("UVTiling"), FLinearColor::Black), FLinearColor(2.f, 1.f, 0.f));
    TestEqual(TEXT("two turns a second"), D.Vectors.FindRef(TEXT("UVSpeed"), FLinearColor::Black), FLinearColor(2.f, 0.f, 0.f));
    const FSCMaterialDesc Still = Describe(TEXT("Illum"), TEXT(R"({"TileU":2,"TexMod_UOscillatorType":4,"TexMod_UOscillatorRate":1,"TexMod_UOscillatorAmplitude":1})"));
    TestFalse(TEXT("no constant move: nothing changes"), Still.Vectors.Contains(TEXT("UVSpeed")) || Still.Vectors.Contains(TEXT("UVTiling")));
    for (const TCHAR* Family : {TEXT("VFX_Transparent"), TEXT("Vegetation")})
        TestFalse(FString(Family) + TEXT(": not known to move, stands still"), Describe(Family, Moves).Vectors.Contains(TEXT("UVSpeed")));
    for (ESCMaster Master : {ESCMaster::Translucent, ESCMaster::IllumBlend})
    {
        const FString Path = FSCMaterialBuilder::ParentPath(Master, ESCBlend::Translucent, false);
        const UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, *Path);
        if (!TestNotNull(Path, Parent)) continue;
        const FExpressionInput* Coordinate = nullptr;
        for (UMaterialExpression* E : Parent->GetMaterial()->GetPartial<FMaterialBuildData>().GetExpressions())
            if (const auto* T = Cast<UMaterialExpressionTextureSampleParameter2D>(E); T && T->ParameterName == TEXT("DiffuseMap")) Coordinate = &T->Coordinates;
        if (!TestNotNull(Path + TEXT(" DiffuseMap"), Coordinate)) continue;
        TMap<FName, float> At{{TEXT("TextureCoordinate"), 0.25f}, {TEXT("Time"), 3.f}};
        const auto UV = [&] { const FLinearColor V = GraphValue(*this, *Parent, Coordinate, At); return FVector2D(V.R, V.G); };
        TestEqual(Path + TEXT(": by itself the picture stands still"), UV(), FVector2D(0.25));
        At.Add(TEXT("UVTiling"), 2.f); At.Add(TEXT("UVSpeed"), 2.f);
        TestEqual(Path + TEXT(": 0.25 x 2 + 3 s x 2 turns"), UV(), FVector2D(6.5));
    }
    return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsMasters, "SCBridge.Materials.MasterAssets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsMasters::RunTest(const FString&)
{
    for (ESCMaster Master : {ESCMaster::Illum, ESCMaster::HardSurface, ESCMaster::Layered, ESCMaster::Glass, ESCMaster::MeshDecal,
        ESCMaster::MeshDecalRelief, ESCMaster::Translucent, ESCMaster::EmissiveUnlit, ESCMaster::Fallback, ESCMaster::Screen, ESCMaster::Ping,
        ESCMaster::Vegetation, ESCMaster::Organic, ESCMaster::OrganicWind, ESCMaster::Ground})
        for (ESCBlend Blend : {ESCBlend::Opaque, ESCBlend::Masked})
            for (bool bTwoSided : {false, true})
            {
                const FString Path = FSCMaterialBuilder::ParentPath(Master, Blend, bTwoSided);
                UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, *Path);
                if (!TestNotNull(Path, Parent)) continue;
                const bool bVariant = Path.Contains(TEXT("/MI_"));
                const bool bOpaqueFamily = Master == ESCMaster::Illum || Master == ESCMaster::HardSurface || Master == ESCMaster::Layered || Master == ESCMaster::Fallback
                    || Master == ESCMaster::Vegetation;
                if (bVariant && bOpaqueFamily) TestEqual(Path + TEXT(" blend override"), int32(Parent->GetBlendMode()), int32(Blend == ESCBlend::Masked ? BLEND_Masked : BLEND_Opaque));
                if (bVariant && bOpaqueFamily) TestEqual(Path + TEXT(" two-sided override"), Parent->IsTwoSided(), bTwoSided);
                if (Master == ESCMaster::MeshDecal || Master == ESCMaster::MeshDecalRelief)
                    TestEqual(Path + TEXT(" is a DBuffer decal"), int32(Parent->GetMaterial()->MaterialDomain), int32(MD_DeferredDecal));
                if (Master == ESCMaster::MeshDecal || Master == ESCMaster::MeshDecalRelief || Master == ESCMaster::Translucent)
                    TestEqual(Path + TEXT(" sidedness follows is_double_sided"), Parent->IsTwoSided(), bTwoSided);
                TestEqual(Path + TEXT(" explicit mask clip 0.5"), Parent->GetMaterial()->OpacityMaskClipValue, 0.5f);
                // Saved flag, not CheckMaterialUsage: a -game session cannot set it and would draw WorldGrid.
                TestTrue(Path + TEXT(" usable on skeletal meshes"), Parent->GetMaterial()->GetUsageByFlag(MATUSAGE_SkeletalMesh));
                if (Master == ESCMaster::Glass || Master == ESCMaster::Translucent || Master == ESCMaster::EmissiveUnlit)
                    TestTrue(Path + TEXT(" is translucent"), IsTranslucentBlendMode(Parent->GetBlendMode()));
                const bool bWind = Master == ESCMaster::Vegetation || Master == ESCMaster::OrganicWind;
                if (bWind || Master == ESCMaster::Organic || Master == ESCMaster::Ground)
                    for (EMaterialUsage Usage : {MATUSAGE_Nanite, MATUSAGE_InstancedStaticMeshes})
                        TestTrue(FString::Printf(TEXT("%s has usage %d"), *Path, int32(Usage)), Parent->GetMaterial()->GetUsageByFlag(Usage));
                if (bWind || Master == ESCMaster::Organic) TestTrue(Path + TEXT(" can be drawn as voxels"), Parent->GetMaterial()->GetUsageByFlag(MATUSAGE_Voxels));
                if (bWind || Master == ESCMaster::Organic || Master == ESCMaster::OrganicWind) TestEqual(Path + TEXT(" two-sided"), Parent->IsTwoSided(), bTwoSided);
#if WITH_EDITOR
                // Only what bends in the wind moves its vertices, and Nanite's bounds know by how much; it needs no place in the world.
                TestEqual(Path + TEXT(" moves its vertices"), Parent->GetMaterial()->GetEditorOnlyData()->WorldPositionOffset.IsConnected(), bWind);
                TestEqual(Path + TEXT(" has a bound for it"), Parent->GetMaterial()->MaxWorldPositionOffsetDisplacement > 0.f, bWind);
                if (Master == ESCMaster::MeshDecal || Master == ESCMaster::HardSurface) // a stencil map holds distances to the print's edge, not coverage
                    TestTrue(Path + TEXT(" cuts a stencil at its edge"), Parent->GetMaterial()->GetPartial<FMaterialBuildData>().GetExpressions().ContainsByPredicate(
                        [](const UMaterialExpression* E) { const auto* Custom = Cast<UMaterialExpressionCustom>(E); return Custom && Custom->Code.Contains(TEXT("fwidth(Dist)")); }));
                if (Master == ESCMaster::Glass)
                {
                    // A translucent Substrate slab transmits only as a simple volume: the default diffusion type is
                    // demoted to no sub-surface (Substrate.ush) and the mean free path is then ignored.
                    int32 Slabs = 0, Volumes = 0;
                    for (const UMaterialExpression* E : Parent->GetMaterial()->GetPartial<FMaterialBuildData>().GetExpressions())
                        if (const auto* Slab = Cast<UMaterialExpressionSubstrateSlabBSDF>(E))
                        {
                            ++Slabs;
                            Volumes += Slab->SubSurfaceType == MSS_SimpleVolume;
                        }
                    TestEqual(Path + TEXT(" glass and print slabs"), Slabs, 2);
                    TestEqual(Path + TEXT(" only glass is a simple volume"), Volumes, 1);
                    TestEqual(Path + TEXT(" coloured transmittance"), int32(Parent->GetBlendMode()), int32(BLEND_TranslucentColoredTransmittance));
                    TArray<FMaterialParameterInfo> Infos; TArray<FGuid> Ids;
                    Parent->GetAllScalarParameterInfo(Infos, Ids);
                    auto Has = [&Infos](FName Name) { return Infos.ContainsByPredicate([Name](const FMaterialParameterInfo& I) { return I.Name == Name; }); };
                    TestTrue(Path + TEXT(" glass UVs: GlassTiling and GlassVStretch, no generic Tiling"),
                             Has(TEXT("GlassTiling")) && Has(TEXT("GlassVStretch")) && !Has(TEXT("Tiling")));
                    TestTrue(Path + TEXT(" thin film behind its %THIN_FILM switch"), Has(TEXT("UseThinFilm")));
                    // The look's reflectance scale and floor (WP-U3b.md §14.9): their master defaults are the identity, so an
                    // instance that does not set them keeps the game's F0.
                    float Scale = -1.f, Floor = -1.f;
                    TestTrue(Path + TEXT(" has the look's reflectance scale"), Has(FSCMaterialBuilder::GlassReflectanceScaleParam) &&
                             Parent->GetScalarParameterDefaultValue(FHashedMaterialParameterInfo(FSCMaterialBuilder::GlassReflectanceScaleParam), Scale));
                    TestTrue(Path + TEXT(" has the look's reflectance floor"), Has(FSCMaterialBuilder::GlassReflectanceFloorParam) &&
                             Parent->GetScalarParameterDefaultValue(FHashedMaterialParameterInfo(FSCMaterialBuilder::GlassReflectanceFloorParam), Floor));
                    TestEqual(Path + TEXT(" reflectance scale default 1 (the game's F0)"), Scale, 1.f);
                    TestEqual(Path + TEXT(" reflectance floor default 0 (the game's F0)"), Floor, 0.f);
                    // The refraction look (WP-U3b.md §14.10): UE's distortion pass with the material's own 2D offset, so the
                    // scene behind is moved before the translucency is composited (the embossing fix); a live switch whose master
                    // default is on (the viewer's look; a cooked constant refracts without being converted), and the look's
                    // strengths as master defaults.
                    const UMaterial* Base = Parent->GetMaterial();
                    TestEqual(Path + TEXT(" refracts by a 2D offset"), int32(Base->RefractionMethod), int32(RM_2DOffset));
                    TestTrue(Path + TEXT(" is drawn in the distortion pass"), Base->bUsesDistortion && Base->GetEditorOnlyData()->Refraction.IsConnected());
                    TestFalse(Path + TEXT(" reads no scene-colour copy (the old background replacement)"),
                              Base->GetPartial<FMaterialBuildData>().GetExpressions().ContainsByPredicate([](const UMaterialExpression* E) { return E && E->IsA<UMaterialExpressionSceneColor>(); }));
                    float Look = -1.f;
                    TestTrue(Path + TEXT(" has the refraction switch"), Has(FSCMaterialBuilder::GlassRefractionLookParam) &&
                             Parent->GetScalarParameterDefaultValue(FHashedMaterialParameterInfo(FSCMaterialBuilder::GlassRefractionLookParam), Look));
                    TestEqual(Path + TEXT(" refraction on by default"), Look, 1.f);
                    // The look defaults (Astra, variant A of WP-U3b.md §14.10); the ripple band and streak are gone (the owner's
                    // profiles set them to 0), so the master carries none of their parameters. The dispersion drives the fork's
                    // per-channel distortion (WP-E1 E1-8).
                    const TPair<const TCHAR*, float> Defaults[] = {{TEXT("GlassRefractionStrength"), 1.f}, {TEXT("GlassRefractionIOR"), 1.5f},
                        {TEXT("GlassRefractionThickness"), 1.5f}, {TEXT("GlassDispersion"), 0.25f},
                        {TEXT("GlassRefractionDistance"), 1e6f}};
                    for (const TCHAR* Gone : {TEXT("GlassBanding"), TEXT("GlassBandPeriod"), TEXT("GlassBandStreak")})
                        TestFalse(Path + TEXT(" has no ") + Gone, Has(Gone));
                    for (const auto& [Name, Expected] : Defaults)
                    {
                        float V = -1.f;
                        TestTrue(Path + TEXT(" has ") + Name, Has(Name) && Parent->GetScalarParameterDefaultValue(FHashedMaterialParameterInfo(FName(Name)), V));
                        TestTrue(Path + TEXT(" ") + Name + TEXT(" is the look default"), FMath::IsNearlyEqual(V, Expected));
                    }
                }
#endif
            }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsGlassReflectanceLook, "SCBridge.Materials.GlassReflectanceLook", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsGlassReflectanceLook::RunTest(const FString&)
{
    // The glass reflectance scale and floor are look values (D15, owner 2026-11-19; WP-U3b.md §14.9): the pure description keeps
    // the game's F0 (Specular.rrr) and carries neither; the builder puts the look's values on every glass instance and on nothing else.
    FSCSceneManifest M; if (!ReadFixture(*this, M)) return false;
    const FSCSubmaterial* GlassSub = M.Materials[0].Submaterials.FindByPredicate([](const FSCSubmaterial& S) { return S.Name == TEXT("glass_ext"); });
    const FSCSubmaterial* OpaqueSub = M.Materials[0].Submaterials.FindByPredicate([](const FSCSubmaterial& S) { return S.Name == TEXT("hard_primary"); });
    if (!TestNotNull(TEXT("glass_ext submaterial"), GlassSub) || !TestNotNull(TEXT("hard_primary submaterial"), OpaqueSub)) return false;
    const FSCMaterialDesc Glass = FSCMaterialBuilder::Describe(*GlassSub, &M.Palettes[0]);
    const FSCMaterialDesc Opaque = FSCMaterialBuilder::Describe(*OpaqueSub, &M.Palettes[0]);
    TestEqual(TEXT("glass_ext is glass"), int32(Glass.Master), int32(ESCMaster::Glass));
    TestTrue(TEXT("described F0 is the game's Specular.r"), Near(Glass.Vectors.FindRef(TEXT("SpecularColor")), FLinearColor(0.05f, 0.05f, 0.05f)));
    TestFalse(TEXT("the description carries no look scale"), Glass.Scalars.Contains(FSCMaterialBuilder::GlassReflectanceScaleParam));
    TestFalse(TEXT("the description carries no look floor"), Glass.Scalars.Contains(FSCMaterialBuilder::GlassReflectanceFloorParam));

    const USCViewerSettings* Fresh = NewObject<USCViewerSettings>(GetTransientPackage(), NAME_None, RF_Transient);
    TestEqual(TEXT("the look's scale"), Fresh->GlassReflectanceScale, USCViewerSettings::LookGlassReflectanceScale);
    TestEqual(TEXT("the look's floor"), Fresh->GlassReflectanceFloor, USCViewerSettings::LookGlassReflectanceFloor);
    TestNull(TEXT("scale: not a saved setting"), USCViewerSettings::StaticClass()->FindPropertyByName(TEXT("GlassReflectanceScale")));
    TestNull(TEXT("floor: not a saved setting"), USCViewerSettings::StaticClass()->FindPropertyByName(TEXT("GlassReflectanceFloor")));

    USCViewerSettings* Settings = USCViewerSettings::Get();
    const float SavedScale = Settings->GlassReflectanceScale, SavedFloor = Settings->GlassReflectanceFloor;
    const TMap<FSCTextureKey, UTexture2D*> NoTextures;
    struct FCase { float Scale, Floor; };
    for (const FCase C : {FCase{1.f, 0.f}, FCase{2.5f, 0.045f}})
    {
        Settings->GlassReflectanceScale = C.Scale;
        Settings->GlassReflectanceFloor = C.Floor;
        const FString Label = FString::Printf(TEXT("scale %.1f floor %.3f"), C.Scale, C.Floor);
        TArray<FString> Warnings;
        UMaterialInstanceDynamic* MID = FSCMaterialBuilder::Create(Glass, NoTextures, GetTransientPackage(), Warnings);
        if (!TestNotNull(TEXT("glass instance"), MID)) continue;
        float Scale = -1.f, Floor = -1.f;
        TestTrue(Label + TEXT(": the scale reaches the glass instance"),
                 MID->GetScalarParameterValue(FMaterialParameterInfo(FSCMaterialBuilder::GlassReflectanceScaleParam), Scale) && Scale == C.Scale);
        TestTrue(Label + TEXT(": the floor reaches the glass instance"),
                 MID->GetScalarParameterValue(FMaterialParameterInfo(FSCMaterialBuilder::GlassReflectanceFloorParam), Floor) && Floor == C.Floor);
        FLinearColor F0;
        TestTrue(Label + TEXT(": the instance's F0 parameter stays the game's"),
                 MID->GetVectorParameterValue(FMaterialParameterInfo(TEXT("SpecularColor")), F0) && Near(F0, FLinearColor(0.05f, 0.05f, 0.05f)));
        TArray<FString> Ignored;
        if (UMaterialInstanceDynamic* Other = FSCMaterialBuilder::Create(Opaque, NoTextures, GetTransientPackage(), Ignored))
            TestFalse(Label + TEXT(": a non-glass instance has no reflectance look"),
                      Other->GetScalarParameterValue(FMaterialParameterInfo(FSCMaterialBuilder::GlassReflectanceScaleParam), Scale) ||
                      Other->GetScalarParameterValue(FMaterialParameterInfo(FSCMaterialBuilder::GlassReflectanceFloorParam), Floor));
    }
    Settings->GlassReflectanceScale = SavedScale;
    Settings->GlassReflectanceFloor = SavedFloor;
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsGlassRefractionLook, "SCBridge.Materials.GlassRefractionLook", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsGlassRefractionLook::RunTest(const FString&)
{
    // The glass refraction look (D15, owner 2026-11-19; WP-U3b.md §14.10): part of the look, on by default and not saved; a glass
    // instance built takes the setting, a screen or opaque instance never carries it; SCLook::SetGlassRefraction
    // (sc.Look.GlassRefraction, the session diagnostic) sets it on every glass instance of the world's vehicles, and only on glass.
    FSCSceneManifest M; if (!ReadFixture(*this, M)) return false;
    const FSCSubmaterial* GlassSub = M.Materials[0].Submaterials.FindByPredicate([](const FSCSubmaterial& S) { return S.Name == TEXT("glass_ext"); });
    const FSCSubmaterial* OpaqueSub = M.Materials[0].Submaterials.FindByPredicate([](const FSCSubmaterial& S) { return S.Name == TEXT("hard_primary"); });
    if (!TestNotNull(TEXT("glass_ext submaterial"), GlassSub) || !TestNotNull(TEXT("hard_primary submaterial"), OpaqueSub)) return false;
    const FSCMaterialDesc Glass = FSCMaterialBuilder::Describe(*GlassSub, &M.Palettes[0]);
    const FSCMaterialDesc Opaque = FSCMaterialBuilder::Describe(*OpaqueSub, &M.Palettes[0]);
    FSCMaterialDesc Screen = Opaque;
    Screen.Master = ESCMaster::Screen;
    TestFalse(TEXT("the description carries no refraction"), Glass.Scalars.Contains(FSCMaterialBuilder::GlassRefractionLookParam));

    const USCViewerSettings* Fresh = NewObject<USCViewerSettings>(GetTransientPackage(), NAME_None, RF_Transient);
    TestTrue(TEXT("on by default"), Fresh->bGlassRefraction);
    TestNull(TEXT("not a saved setting"), USCViewerSettings::StaticClass()->FindPropertyByName(TEXT("bGlassRefraction")));

    USCViewerSettings* Settings = USCViewerSettings::Get();
    const bool bSaved = Settings->bGlassRefraction;
    const TMap<FSCTextureKey, UTexture2D*> NoTextures;
    auto Look = [](const UMaterialInstanceDynamic* MID, float& Out) {
        return MID && MID->GetScalarParameterValue(FMaterialParameterInfo(FSCMaterialBuilder::GlassRefractionLookParam), Out);
    };
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ASCVehicle* Vehicle = World->SpawnActor<ASCVehicle>();
    for (const bool bOn : {false, true})
    {
        Settings->bGlassRefraction = bOn;
        TArray<FString> Warnings;
        UMaterialInstanceDynamic* GlassMID = FSCMaterialBuilder::Create(Glass, NoTextures, Vehicle, Warnings);
        UMaterialInstanceDynamic* OpaqueMID = FSCMaterialBuilder::Create(Opaque, NoTextures, Vehicle, Warnings);
        UMaterialInstanceDynamic* ScreenMID = FSCMaterialBuilder::Create(Screen, NoTextures, Vehicle, Warnings);
        if (!TestNotNull(TEXT("glass instance"), GlassMID) || !TestNotNull(TEXT("opaque instance"), OpaqueMID) || !TestNotNull(TEXT("screen instance"), ScreenMID)) continue;
        float V = -1.f;
        TestTrue(FString::Printf(TEXT("built with the setting %d: the glass instance carries it"), bOn), Look(GlassMID, V) && V == (bOn ? 1.f : 0.f));
        TestFalse(TEXT("an opaque instance carries no refraction"), Look(OpaqueMID, V));
        TestFalse(TEXT("a screen instance carries no refraction"), Look(ScreenMID, V));
        Vehicle->Materials.Add(GlassMID);
        Vehicle->Materials.Add(OpaqueMID);
        Vehicle->Materials.Add(ScreenMID);
    }
    // The component slots: one shares the first glass instance with the array, one has a glass instance of its own, two share a
    // constant glass instance (a cooked part), one is opaque.
    auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto Part = [&](UMaterialInterface* Material) {
        auto* C = NewObject<UStaticMeshComponent>(Vehicle);
        C->SetupAttachment(Vehicle->GetRootComponent());
        C->SetStaticMesh(Cube);
        C->RegisterComponent();
        C->SetMaterial(0, Material);
        return C;
    };
    TArray<FString> Ignored;
    UMaterialInstanceDynamic* Shared = Vehicle->Materials[0];
    UMaterialInstanceDynamic* Own = FSCMaterialBuilder::Create(Glass, NoTextures, Vehicle, Ignored);
    UStaticMeshComponent* SharedPart = Part(Shared);
    UStaticMeshComponent* OwnPart = Part(Own);
    UStaticMeshComponent* OpaquePart = Part(Vehicle->Materials[1]);
    UStaticMeshComponent* Cooked[2] = {nullptr, nullptr};
    UMaterialInterface* ConstantGlass = nullptr;
#if WITH_EDITOR
    auto* Constant = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient);
    Constant->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(LoadObject<UMaterialInterface>(nullptr, *FSCMaterialBuilder::ParentPath(ESCMaster::Glass, ESCBlend::Translucent, false)));
    ConstantGlass = Constant;
    Cooked[0] = Part(Constant);
    Cooked[1] = Part(Constant);
    TestTrue(TEXT("a constant glass instance is glass"), FSCMaterialBuilder::IsGlassMaster(Constant));
#endif
    const int32 Expected = 3 + (Cooked[0] ? 1 : 0); // two array instances + the part's own + one over the constant
    TestEqual(TEXT("on: every glass instance set once"), SCLook::SetGlassRefraction(World, true), Expected);
    TestTrue(TEXT("on: the setting follows"), Settings->bGlassRefraction);
    for (const UMaterialInstanceDynamic* MID : Vehicle->Materials)
    {
        float V = -1.f;
        if (FSCMaterialBuilder::IsGlassMaster(MID)) TestTrue(TEXT("on: an array glass instance refracts"), Look(MID, V) && V == 1.f);
        else TestFalse(TEXT("on: a non-glass instance is not touched"), Look(MID, V));
    }
    float V = -1.f;
    TestTrue(TEXT("on: the shared slot is the array's instance"), SharedPart->GetMaterial(0) == Shared);
    TestTrue(TEXT("on: a component-only glass instance refracts"), Look(Own, V) && V == 1.f && OwnPart->GetMaterial(0) == Own);
    TestFalse(TEXT("on: the opaque part is not touched"), Look(Cast<UMaterialInstanceDynamic>(OpaquePart->GetMaterial(0)), V));
    if (Cooked[0])
    {
        auto* Over = Cast<UMaterialInstanceDynamic>(Cooked[0]->GetMaterial(0));
        TestTrue(TEXT("on: a constant glass slot gets a dynamic instance over the constant"), Over && Over->Parent == ConstantGlass);
        TestTrue(TEXT("on: the instance over the constant refracts"), Look(Over, V) && V == 1.f);
        TestTrue(TEXT("on: slots that shared the constant share its dynamic instance"), Over && Cooked[1]->GetMaterial(0) == Over);
    }
    UMaterialInterface* OverFirst = Cooked[0] ? Cooked[0]->GetMaterial(0) : nullptr;
    TestEqual(TEXT("diagnostic off: every glass instance set once"), SCLook::SetGlassRefraction(World, false), Expected);
    TestFalse(TEXT("diagnostic off: the setting follows"), Settings->bGlassRefraction);
    for (const UMaterialInstanceDynamic* MID : Vehicle->Materials)
        if (FSCMaterialBuilder::IsGlassMaster(MID)) TestTrue(TEXT("off: the switch is 0 on an array glass instance"), Look(MID, V) && V == 0.f);
    TestTrue(TEXT("off: the switch is 0 on a component-only glass instance"), Look(Own, V) && V == 0.f);
    if (Cooked[0]) TestTrue(TEXT("off: the switch is 0 over the constant"), Look(Cast<UMaterialInstanceDynamic>(Cooked[0]->GetMaterial(0)), V) && V == 0.f);
    // On again (the look's state): the same instances, the constant's dynamic instance reused, not stacked.
    TestEqual(TEXT("on again: every glass instance set once"), SCLook::SetGlassRefraction(World, true), Expected);
    TestTrue(TEXT("on again: a component-only glass instance refracts"), Look(Own, V) && V == 1.f);
    if (Cooked[0])
    {
        TestTrue(TEXT("on again: the constant slot keeps its dynamic instance"), Cooked[0]->GetMaterial(0) == OverFirst);
        TestTrue(TEXT("on again: over the constant refracts"), Look(Cast<UMaterialInstanceDynamic>(OverFirst), V) && V == 1.f);
    }
#if WITH_EDITOR
    // A cooked part loaded while the diagnostic is off (RefreshGlassRefraction after the load): its constant glass gets a dynamic
    // instance with the switch 0 too, rather than refracting at the master default 1.
    SCLook::SetGlassRefraction(World, false);
    auto* LaterConstant = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient);
    LaterConstant->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(LoadObject<UMaterialInterface>(nullptr, *FSCMaterialBuilder::ParentPath(ESCMaster::Glass, ESCBlend::Translucent, false)));
    UStaticMeshComponent* LaterPart = Part(LaterConstant);
    SCLook::RefreshGlassRefraction(World);
    auto* LaterOver = Cast<UMaterialInstanceDynamic>(LaterPart->GetMaterial(0));
    TestTrue(TEXT("off, loaded later: the constant gets a dynamic instance over it"), LaterOver && LaterOver->Parent == LaterConstant);
    TestTrue(TEXT("off, loaded later: and it is off"), Look(LaterOver, V) && V == 0.f);
    SCLook::RefreshGlassRefraction(World);
    TestTrue(TEXT("off, refreshed again: not stacked"), LaterPart->GetMaterial(0) == LaterOver);
#endif
    TestEqual(TEXT("no world: the setting only"), SCLook::SetGlassRefraction(nullptr, false), 0);
    Settings->bGlassRefraction = bSaved;
    Vehicle->Destroy();
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsGlassRefractionProfiles, "SCBridge.Materials.GlassRefractionProfiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsGlassRefractionProfiles::RunTest(const FString&)
{
    // The owner's refraction profiles (in person, C2 demo, 2026-11-19; WP-U3b.md §14.10), chosen from data only: glass on the
    // player kit actor takes the kit profile, other glass authored with F0 0 the canopy profile, the rest the default one;
    // SetGlassRefraction puts the profile's values on each instance it switches on, and a refresh after a load does the same.
    FSCSceneManifest M; if (!ReadFixture(*this, M)) return false;
    const FSCSubmaterial* GlassSub = M.Materials[0].Submaterials.FindByPredicate([](const FSCSubmaterial& S) { return S.Name == TEXT("glass_ext"); });
    if (!TestNotNull(TEXT("glass_ext submaterial"), GlassSub)) return false;
    const FSCMaterialDesc Glass = FSCMaterialBuilder::Describe(*GlassSub, &M.Palettes[0]);
    FSCMaterialDesc Canopy = Glass;
    Canopy.Vectors.Add(TEXT("SpecularColor"), FLinearColor::Black); // the game's F0 0 (C2 Glass_Canopy, Ironclad Glass_A_RTO_NoBlur)

    using namespace SCLook;
    TestTrue(TEXT("canopy profile"), GlassProfileCanopy.Strength == 1.f && GlassProfileCanopy.Dispersion == 0.25f);
    TestTrue(TEXT("kit profile"), GlassProfileKit.Strength == 0.125f && GlassProfileKit.Dispersion == 0.25f);
    TestTrue(TEXT("default profile"), GlassProfileDefault.Strength == 5.f && GlassProfileDefault.Dispersion == 0.5f);

    USCViewerSettings* Settings = USCViewerSettings::Get();
    const bool bSaved = Settings->bGlassRefraction;
    Settings->bGlassRefraction = false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    ASCVehicle* Kit = World->SpawnActor<ASCVehicle>();
    const TMap<FSCTextureKey, UTexture2D*> NoTextures;
    TArray<FString> Warnings;
    auto Make = [&](const FSCMaterialDesc& D, ASCVehicle* Owner) {
        UMaterialInstanceDynamic* MID = FSCMaterialBuilder::Create(D, NoTextures, Owner, Warnings);
        if (MID) Owner->Materials.Add(MID);
        return MID;
    };
    UMaterialInstanceDynamic* ShipCanopy = Make(Canopy, Ship);
    UMaterialInstanceDynamic* ShipGlass = Make(Glass, Ship);
    UMaterialInstanceDynamic* KitCanopy = Make(Canopy, Kit); // F0 0 on the kit: the kit wins
    UMaterialInstanceDynamic* KitGlass = Make(Glass, Kit);
    if (!TestTrue(TEXT("glass instances"), ShipCanopy && ShipGlass && KitCanopy && KitGlass)) return false;
    // Built with their non-kit profile already (glass imported outside a viewer load, sc.Import, gets it too); the kit's become
    // Kit when the kit is known (below).
    auto Strength = [](const UMaterialInstanceDynamic* MID) {
        float S = -1.f;
        return MID->GetScalarParameterValue(FMaterialParameterInfo(TEXT("GlassRefractionStrength")), S) ? S : -1.f;
    };
    TestEqual(TEXT("built: F0 0 has the canopy strength"), Strength(ShipCanopy), GlassProfileCanopy.Strength);
    TestEqual(TEXT("built: other glass has the default strength"), Strength(ShipGlass), GlassProfileDefault.Strength);
    TestEqual(TEXT("built: the kit's glass before the kit is known"), Strength(KitGlass), GlassProfileDefault.Strength);

    // Selection, pure.
    TestEqual(TEXT("F0 0: canopy"), int32(SelectGlassProfile(ShipCanopy, false)), int32(EGlassProfile::Canopy));
    TestEqual(TEXT("F0 0.05: default"), int32(SelectGlassProfile(ShipGlass, false)), int32(EGlassProfile::Default));
    TestEqual(TEXT("on the kit: kit"), int32(SelectGlassProfile(KitGlass, true)), int32(EGlassProfile::Kit));
    TestEqual(TEXT("on the kit with F0 0: kit"), int32(SelectGlassProfile(KitCanopy, true)), int32(EGlassProfile::Kit));
    TestEqual(TEXT("no material: default"), int32(SelectGlassProfile(nullptr, false)), int32(EGlassProfile::Default));
    UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr, *FSCMaterialBuilder::ParentPath(ESCMaster::Glass, ESCBlend::Translucent, false));
    TestEqual(TEXT("F0 not set (the master's 0.04): default"), int32(SelectGlassProfile(UMaterialInstanceDynamic::Create(Master, Ship), false)),
              int32(EGlassProfile::Default));
#if WITH_EDITOR
    // A cooked constant authored with F0 0: the dynamic instance over it reads the constant's F0.
    auto* Constant = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient);
    Constant->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Master);
    Constant->GetPartial<FMaterialInstanceConstantBuildData>().SetVectorParameterValueEditorOnly(FMaterialParameterInfo(TEXT("SpecularColor")), FLinearColor::Black);
    TestEqual(TEXT("over a constant with F0 0: canopy"), int32(SelectGlassProfile(UMaterialInstanceDynamic::Create(Constant, Ship), false)),
              int32(EGlassProfile::Canopy));
#endif
    TestEqual(TEXT("a world without a first-person body has no kits"), PlayerKits(World).Num(), 0);

    // Applied while switching on.
    auto Has = [this](const UMaterialInstanceDynamic* MID, const FGlassRefractionProfile& P, const FString& Label) {
        float S = -1.f, D = -1.f;
        TestTrue(Label + TEXT(": strength"), MID->GetScalarParameterValue(FMaterialParameterInfo(TEXT("GlassRefractionStrength")), S) && S == P.Strength);
        TestTrue(Label + TEXT(": refracts"), MID->GetScalarParameterValue(FMaterialParameterInfo(FSCMaterialBuilder::GlassRefractionLookParam), S) && S == 1.f);
        TestTrue(Label + TEXT(": dispersion"), MID->GetScalarParameterValue(FMaterialParameterInfo(TEXT("GlassDispersion")), D) && D == P.Dispersion);
    };
    const TArray<const AActor*> Kits = {Kit};
    FGlassProfileCounts Counts;
    TestEqual(TEXT("on: four glass instances"), SetGlassRefraction(World, true, Kits, &Counts), 4);
    TestTrue(TEXT("on: counts canopy 1, kit 2, default 1"), Counts.Canopy == 1 && Counts.Kit == 2 && Counts.Default == 1);
    Has(ShipCanopy, GlassProfileCanopy, TEXT("ship F0 0"));
    Has(ShipGlass, GlassProfileDefault, TEXT("ship glass"));
    Has(KitCanopy, GlassProfileKit, TEXT("kit F0 0"));
    Has(KitGlass, GlassProfileKit, TEXT("kit glass"));
    TestEqual(TEXT("off: every instance switched"), SetGlassRefraction(World, false, Kits, &Counts), 4);
    TestTrue(TEXT("off: no profile counted"), Counts.Canopy == 0 && Counts.Kit == 0 && Counts.Default == 0);

    // A load while the look is on (RefreshGlassRefraction): the new instances take their profiles too.
    SetGlassRefraction(World, true, Kits);
    UMaterialInstanceDynamic* Later = Make(Canopy, Ship);
    UMaterialInstanceDynamic* LaterGlass = Make(Glass, Ship);
    RefreshGlassRefraction(World);
    Has(Later, GlassProfileCanopy, TEXT("loaded later, F0 0"));
    Has(LaterGlass, GlassProfileDefault, TEXT("loaded later, glass"));

    Settings->bGlassRefraction = bSaved;
    Ship->Destroy();
    Kit->Destroy();
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsMasterParameters, "SCBridge.Materials.MasterParameters", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsMasterParameters::RunTest(const FString&)
{
    // Presence only; graph output is GPU-verified.
    FSCSceneManifest M; if (!ReadFixture(*this, M)) return false;
    int32 Checked = 0, Dropped = 0, Strict = 0;
    for (const auto& Sub : M.Materials[0].Submaterials)
    {
        const FSCMaterialDesc D = FSCMaterialBuilder::Describe(Sub, &M.Palettes[0]);
        // Strict for the layered masters; the other families share describe code that writes a common parameter set,
        // so their drops are only counted (viewer/verification/WP-U2.md, open issues).
        const bool bStrict = D.Master == ESCMaster::HardSurface || D.Master == ESCMaster::Layered || D.Master == ESCMaster::IllumBlend;
        CheckParameters(*this, D, bStrict, Checked, Dropped);
        Strict += bStrict;
    }
    AddInfo(FString::Printf(TEXT("MASTER_PARAMETERS present=%d strict_materials=%d dropped_other_families=%d"), Checked, Strict, Dropped));
    return TestTrue(TEXT("fixture has layered materials"), Strict > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsTextures, "SCBridge.Materials.TextureDecode", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsTextures::RunTest(const FString&)
{
    // Synthetic 4x2 RGBA PNG written to Saved, decoded per role.
    IImageWrapperModule& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
    TSharedPtr<IImageWrapper> Png = Module.CreateImageWrapper(EImageFormat::PNG);
    TArray<uint8> Rgba; for (int32 I = 0; I < 8; ++I) Rgba.Append({uint8(10 * I), uint8(200 - I), uint8(30), uint8(255 - I)});
    Png->SetRaw(Rgba.GetData(), Rgba.Num(), 4, 2, ERGBFormat::RGBA, 8);
    const TArray64<uint8>& Bytes = Png->GetCompressed();
    const FString Dir = FPaths::ProjectSavedDir() / TEXT("Import/MaterialTests");
    FFileHelper::SaveArrayToFile(TArrayView<const uint8>(Bytes.GetData(), int32(Bytes.Num())), *(Dir / TEXT("t.png")));
    FSCFolderPackageSource Source(Dir);
    FSCDecodedTexture Color, Normal;
    TestTrue(TEXT("decode colour"), FSCTextureImporter::Decode(Source, {TEXT("t.png"), ESCTextureRole::Color}, Color));
    TestTrue(TEXT("decode normal"), FSCTextureImporter::Decode(Source, {TEXT("t.png"), ESCTextureRole::Normal}, Normal));
    TestEqual(TEXT("size"), Color.Width * 10 + Color.Height, 42);
    TestEqual(TEXT("mip chain 4x2 -> 2x1 -> 1x1"), Color.Mips.Num(), 3);
    if (Color.Mips.Num() && Normal.Mips.Num())
    {
        TestEqual(TEXT("BGRA red"), int32(Color.Mips[0][2]), 0);
        TestEqual(TEXT("colour green untouched"), int32(Color.Mips[0][1]), 200);
        TestEqual(TEXT("normal green flipped to UE -Y"), int32(Normal.Mips[0][1]), 55);
        TestEqual(TEXT("normal alpha (smoothness) untouched"), int32(Normal.Mips[0][3]), 255);
    }
    // Mip filtering: sRGB colour averages in linear light (black/white -> 188), masks/normals as stored (128).
    TArray<uint8> BW = {0, 0, 0, 255, 255, 255, 255, 255};
    Png->SetRaw(BW.GetData(), BW.Num(), 2, 1, ERGBFormat::RGBA, 8);
    const TArray64<uint8>& BWBytes = Png->GetCompressed();
    FFileHelper::SaveArrayToFile(TArrayView<const uint8>(BWBytes.GetData(), int32(BWBytes.Num())), *(Dir / TEXT("bw.png")));
    FSCDecodedTexture BWColor, BWLinear;
    if (FSCTextureImporter::Decode(Source, {TEXT("bw.png"), ESCTextureRole::Color}, BWColor) && BWColor.Mips.Num() == 2)
        TestEqual(TEXT("sRGB mip in linear light"), int32(BWColor.Mips[1][2]), 188);
    else AddError(TEXT("bw colour decode"));
    if (FSCTextureImporter::Decode(Source, {TEXT("bw.png"), ESCTextureRole::Linear}, BWLinear) && BWLinear.Mips.Num() == 2)
        TestEqual(TEXT("linear mip"), int32(BWLinear.Mips[1][2]), 128);
    else AddError(TEXT("bw linear decode"));
    {
        // Mean colour of the top mip in linear light: black + white is 0.5 when sRGB-encoded, 127.5/255 as data.
        FLinearColor SrgbMean, LinearMean, None;
        TestTrue(TEXT("sRGB mean"), FSCTextureImporter::MeanColor(BWColor, SrgbMean) && FMath::IsNearlyEqual(SrgbMean.R, 0.5f, 1e-4f) && SrgbMean.R == SrgbMean.B);
        TestTrue(TEXT("linear mean"), FSCTextureImporter::MeanColor(BWLinear, LinearMean) && FMath::IsNearlyEqual(LinearMean.G, 0.5f, 1e-4f));
        TestFalse(TEXT("no texels, no mean"), FSCTextureImporter::MeanColor(FSCDecodedTexture(), None));
    }
    // Colour encoding: the PNG states it (the exporter copies the DDS's sRGB state); the role is only the fallback.
    auto Tagged = [&](const TCHAR* Name, const ANSICHAR* Type, TArray<uint8> Data)
    {
        TArray<uint8> Chunk; const uint32 Len = Data.Num();
        Chunk.Append({uint8(Len >> 24), uint8(Len >> 16), uint8(Len >> 8), uint8(Len)});
        TArray<uint8> Body; Body.Append(reinterpret_cast<const uint8*>(Type), 4); Body.Append(Data);
        const uint32 Crc = FCrc::MemCrc32(Body.GetData(), Body.Num());
        Chunk.Append(Body); Chunk.Append({uint8(Crc >> 24), uint8(Crc >> 16), uint8(Crc >> 8), uint8(Crc)});
        TArray<uint8> File(BWBytes.GetData(), int32(BWBytes.Num()));
        File.Insert(Chunk, 8 + 25); // after the signature and IHDR
        FFileHelper::SaveArrayToFile(File, *(Dir / Name));
    };
    Tagged(TEXT("bw_srgb.png"), "sRGB", {0});
    Tagged(TEXT("bw_linear.png"), "gAMA", {0x00, 0x01, 0x86, 0xA0}); // 100000 = gamma 1.0
    FSCDecodedTexture SrgbMask, LinearColor, SrgbNormal;
    if (FSCTextureImporter::Decode(Source, {TEXT("bw_srgb.png"), ESCTextureRole::Linear}, SrgbMask) && SrgbMask.Mips.Num() == 2)
    {
        TestTrue(TEXT("sRGB chunk overrides the Linear role"), SrgbMask.bSRGB);
        TestEqual(TEXT("sRGB-tagged mask mip in linear light"), int32(SrgbMask.Mips[1][2]), 188);
    }
    else AddError(TEXT("tagged sRGB decode: ") + SrgbMask.Error);
    if (FSCTextureImporter::Decode(Source, {TEXT("bw_linear.png"), ESCTextureRole::Color}, LinearColor) && LinearColor.Mips.Num() == 2)
    {
        TestFalse(TEXT("gAMA 1.0 overrides the Color role"), LinearColor.bSRGB);
        TestEqual(TEXT("linear-tagged colour mip as stored"), int32(LinearColor.Mips[1][2]), 128);
    }
    else AddError(TEXT("tagged linear decode: ") + LinearColor.Error);
    TestTrue(TEXT("normal stays linear whatever the PNG says"),
        FSCTextureImporter::Decode(Source, {TEXT("bw_srgb.png"), ESCTextureRole::Normal}, SrgbNormal) && !SrgbNormal.bSRGB);
    TestTrue(TEXT("untagged PNG falls back to the role"), BWColor.bSRGB && !BWLinear.bSRGB);
    UTexture2D* SrgbMaskTexture = FSCTextureImporter::Create(MoveTemp(SrgbMask), GetTransientPackage());
    UTexture2D* LinearColorTexture = FSCTextureImporter::Create(MoveTemp(LinearColor), GetTransientPackage());
    TestTrue(TEXT("created textures carry the resolved encoding"), SrgbMaskTexture && SrgbMaskTexture->SRGB && LinearColorTexture && !LinearColorTexture->SRGB);
    // Limits: dimension / per-texture / aggregate budget are enforced before decompression.
    FSCTextureLimits Small; Small.MaxDimension = 2;
    FSCDecodedTexture Rejected;
    TestFalse(TEXT("over the dimension limit"), FSCTextureImporter::Decode(Source, {TEXT("t.png"), ESCTextureRole::Color}, Rejected, Small));
    TestTrue(TEXT("rejected before decode"), Rejected.Mips.IsEmpty() && Rejected.Error.Contains(TEXT("RHI limit")));
    FSCTextureLimits Budget; Budget.MaxDimension = 64; Budget.BudgetBytes = FSCTextureImporter::DecodedBytes(2, 1);
    const TArray<FSCDecodedTexture> Batch = FSCTextureImporter::DecodeAll(Source, {{TEXT("bw.png"), ESCTextureRole::Linear}, {TEXT("t.png"), ESCTextureRole::Color}}, Budget);
    TestTrue(TEXT("over the aggregate budget the textures lose resolution"), Batch.Num() == 2 && Batch[0].Error.IsEmpty() && Batch[1].Error.IsEmpty() &&
        Batch[0].SkipMips == 1 && Batch[1].SkipMips == 2 && Batch[0].UploadBytes() + Batch[1].UploadBytes() <= Budget.BudgetBytes);
    // An image that is only read takes nothing of the budget; a label's mask keeps its size, and the others give way.
    const TArray<FSCTextureKey> Two = {{TEXT("bw.png"), ESCTextureRole::Linear}, {TEXT("t.png"), ESCTextureRole::Color}};
    const TArray<FSCDecodedTexture> Read = FSCTextureImporter::DecodeAll(Source, Two, Budget, nullptr, {{Two[1]}, {}});
    TestTrue(TEXT("an image that is not uploaded costs no resolution"), Read.Num() == 2 && Read[0].Error.IsEmpty() && Read[1].Error.IsEmpty() &&
        Read[0].SkipMips == 0 && Read[1].SkipMips == 0 && Read[1].Mips.Num() > 0);
    FSCTextureLimits Room = Budget; Room.BudgetBytes = Batch[1].Mips.IsEmpty() ? 0 : FSCTextureImporter::DecodedBytes(Batch[1].Width, Batch[1].Height) + 4;
    const TArray<FSCDecodedTexture> Label = FSCTextureImporter::DecodeAll(Source, Two, Room, nullptr, {{}, {Two[1]}});
    TestEqual(TEXT("the larger one gives way when it is no label's"), FSCTextureImporter::DecodeAll(Source, Two, Room)[1].SkipMips, 1);
    TestTrue(TEXT("a label's mask keeps its size"), Label.Num() == 2 && Label[0].Error.IsEmpty() && Label[1].Error.IsEmpty() &&
        Label[0].SkipMips == 1 && Label[1].SkipMips == 0 && Label[0].UploadBytes() + Label[1].UploadBytes() <= Room.BudgetBytes);
    Budget.BudgetBytes = 4;
    const TArray<FSCDecodedTexture> Tiny = FSCTextureImporter::DecodeAll(Source, {{TEXT("bw.png"), ESCTextureRole::Linear}, {TEXT("t.png"), ESCTextureRole::Color}}, Budget);
    TestTrue(TEXT("over it with one texel each: the first ones only"), Tiny.Num() == 2 && Tiny[0].Error.IsEmpty() && Tiny[1].Mips.IsEmpty() && Tiny[1].Error.Contains(TEXT("budget")));
    // Which mips are left out: the largest texture's next one, until the sum fits; blocks keep sides that are multiples of 4.
    const auto Chain = [](int32 W, int32 H, int32 Count, bool bBlocks)
    {
        FSCTextureMips T; T.Width = W; T.Height = H; T.bBlocks = bBlocks;
        for (int32 I = 0; I < Count; ++I) T.Bytes.Add(int64(FMath::Max(1, W >> I)) * FMath::Max(1, H >> I));
        return T;
    };
    const TArray<FSCTextureMips> Three = {Chain(64, 64, 3, true), Chain(256, 256, 3, true), Chain(128, 128, 3, true)}; // 5376 + 86016 + 21504 bytes
    TestEqual(TEXT("within the budget nothing is left out"), FSCTextureImporter::MipsToLeaveOut(Three, 112896), TArray<int32>{0, 0, 0});
    TestEqual(TEXT("one byte over: the largest one's top mip"), FSCTextureImporter::MipsToLeaveOut(Three, 112895), TArray<int32>{0, 1, 0});
    TestEqual(TEXT("then the first of the largest that are left"), FSCTextureImporter::MipsToLeaveOut(Three, 40000), TArray<int32>{0, 2, 0});
    TestEqual(TEXT("the last mip stays"), FSCTextureImporter::MipsToLeaveOut(Three, 0), TArray<int32>{2, 2, 2});
    const TArray<FSCTextureMips> Odd = {Chain(24, 24, 4, true), Chain(24, 24, 4, false)};
    TestEqual(TEXT("blocks keep sides that are multiples of 4"), FSCTextureImporter::MipsToLeaveOut(Odd, 0), TArray<int32>{1, 3});
    // The budget is the drawing host's: a prepared level has every texture, whatever card it is prepared on.
    TestEqual(TEXT("the viewer's budget is a third of the card"), FSCTextureLimits::ImportBudget(24ll << 30, false), 8ll << 30);
    TestEqual(TEXT("never less than the default"), FSCTextureLimits::ImportBudget(2ll << 30, false), FSCTextureLimits().BudgetBytes);
    TestEqual(TEXT("a card of unknown size has the default"), FSCTextureLimits::ImportBudget(-1, false), FSCTextureLimits().BudgetBytes);
    TestEqual(TEXT("the preparation has none"), FSCTextureLimits::ImportBudget(2ll << 30, true), int64(MAX_int64));
    FSCDecodedTexture Missing;
    TestFalse(TEXT("missing file reports"), FSCTextureImporter::Decode(Source, {TEXT("none.png"), ESCTextureRole::Linear}, Missing));
    UPackage* Outer = GetTransientPackage();
    UTexture2D* C = FSCTextureImporter::Create(MoveTemp(Color), Outer);
    UTexture2D* N = FSCTextureImporter::Create(MoveTemp(Normal), Outer);
    if (TestNotNull(TEXT("colour texture"), C) && TestNotNull(TEXT("normal texture"), N))
    {
        TestTrue(TEXT("colour sRGB"), C->SRGB);
        TestFalse(TEXT("normal linear"), N->SRGB);
        TestEqual(TEXT("normal compression"), int32(N->CompressionSettings), int32(TC_Normalmap));
        TestEqual(TEXT("mips uploaded"), C->GetNumMips(), 3);
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsSmoothnessPng, "SCBridge.Materials.SmoothnessMapIsTheGameSmoothness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsSmoothnessPng::RunTest(const FString&)
{
    // WP-T1: the masters sample the game's DDNA smoothness. The DDS map stores it as is (linear data); the exporter's
    // PNG fallback stores derived roughness r = sqrt(1 - s), which the importer decodes back to s = 1 - r^2.
    FSCSceneManifest M; if (!ReadFixture(*this, M)) return false;
    const FSCSubmaterial* Sub = M.Materials[0].Submaterials.FindByPredicate([](const FSCSubmaterial& S) { return S.Name == TEXT("illum_spec"); });
    if (!TestNotNull(TEXT("illum_spec fixture"), Sub)) return false;
    FSCSubmaterial Png = *Sub;
    Png.Json = Png.Json.Replace(TEXT("tex/illum_ddna_smoothness.dds"), TEXT("tex/illum_ddna_roughness.png"));
    TestNotEqual(TEXT("fixture carries the smoothness ref"), Png.Json, Sub->Json);
    const FSCMaterialDesc Dds = FSCMaterialBuilder::Describe(*Sub, &M.Palettes[0]);
    const FSCMaterialDesc Fallback = FSCMaterialBuilder::Describe(Png, &M.Palettes[0]);
    TestEqual(TEXT("DDS smoothness: linear data"), int32(Dds.Textures.FindRef(TEXT("SmoothnessMap")).Role), int32(ESCTextureRole::Linear));
    TestEqual(TEXT("PNG fallback bound as derived roughness"), int32(Fallback.Textures.FindRef(TEXT("SmoothnessMap")).Role), int32(ESCTextureRole::DerivedRoughness));
    TestEqual(TEXT("PNG fallback still maps gloss"), Fallback.Scalars.FindRef(TEXT("UseSmoothnessMap")), 1.f);

    // Decode: roughness 0 / 128 / 255 -> smoothness 255 / 191 / 0; mips filtered in smoothness space.
    IImageWrapperModule& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
    TSharedPtr<IImageWrapper> Writer = Module.CreateImageWrapper(EImageFormat::PNG);
    TArray<uint8> Rgba = {0, 0, 0, 255, 128, 128, 128, 255, 255, 255, 255, 255, 255, 255, 255, 255};
    Writer->SetRaw(Rgba.GetData(), Rgba.Num(), 4, 1, ERGBFormat::RGBA, 8);
    const TArray64<uint8>& Bytes = Writer->GetCompressed();
    const FString Dir = FPaths::ProjectSavedDir() / TEXT("Import/MaterialTests");
    FFileHelper::SaveArrayToFile(TArrayView<const uint8>(Bytes.GetData(), int32(Bytes.Num())), *(Dir / TEXT("rough.png")));
    FSCFolderPackageSource Source(Dir);
    FSCDecodedTexture Smooth;
    if (TestTrue(TEXT("decode derived roughness"), FSCTextureImporter::Decode(Source, {TEXT("rough.png"), ESCTextureRole::DerivedRoughness}, Smooth)) && Smooth.Mips.Num() == 3)
    {
        TestEqual(TEXT("r 0 -> s 255"), int32(Smooth.Mips[0][2]), 255);
        TestEqual(TEXT("r 128 -> s 191"), int32(Smooth.Mips[0][4 + 2]), 191);
        TestEqual(TEXT("r 255 -> s 0"), int32(Smooth.Mips[0][8 + 2]), 0);
        TestEqual(TEXT("grey: green = red"), int32(Smooth.Mips[0][4 + 1]), 191);
        TestEqual(TEXT("mip averages smoothness"), int32(Smooth.Mips[1][2]), 223); // (255 + 191) / 2
        TestFalse(TEXT("smoothness is data"), Smooth.bSRGB);
    }
    else AddError(TEXT("derived roughness decode"));
    return true;
}
namespace
{
/** A package DDS as WP-T1 specifies it: "DDS ", the 124-byte header, a DX10 header, then the mips. */
TArray<uint8> MakeDds(uint32 Dxgi, uint32 W, uint32 H, uint32 Mips, uint32 TopBytes, const TArray<uint8>& Data)
{
    TArray<uint32> Header; Header.SetNumZeroed(31 + 5);
    Header[0] = 124; Header[1] = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000; Header[2] = H; Header[3] = W;
    Header[4] = TopBytes; Header[6] = Mips; Header[18] = 32; Header[19] = 0x4; Header[20] = 0x30315844; // pixel format: FourCC "DX10"
    Header[26] = 0x1000 | 0x400000 | 0x8;
    Header[31] = Dxgi; Header[32] = 3; Header[34] = 1; // DX10: 2D, one slice
    TArray<uint8> File; File.Append(reinterpret_cast<const uint8*>("DDS "), 4);
    File.Append(reinterpret_cast<const uint8*>(Header.GetData()), Header.Num() * 4);
    File.Append(Data);
    return File;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMaterialsDdsTextures, "SCBridge.Materials.DdsBlocksPassThrough", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMaterialsDdsTextures::RunTest(const FString&)
{
    // WP-T1: a package DDS reaches the GPU as the game's blocks in the matching pixel format, its mips as stored.
    const FString Dir = FPaths::ProjectSavedDir() / TEXT("Import/MaterialTests");
    // BC5 SNORM normal map 8x8 + 4x4: every block red (100, -50), green (60, -20), indices 0 (all texels = endpoint 0).
    TArray<uint8> Block = {100, uint8(int8(-50)), 0, 0, 0, 0, 0, 0, 60, uint8(int8(-20)), 0, 0, 0, 0, 0, 0};
    TArray<uint8> Bc5; for (int32 I = 0; I < 5; ++I) Bc5.Append(Block);
    FFileHelper::SaveArrayToFile(MakeDds(84, 8, 8, 2, 64, Bc5), *(Dir / TEXT("n.dds")));
    // BC1 sRGB 4x4, one mip: colour 0 = colour 1 = RGB565 (16, 33, 16) -> (132, 134, 132), indices 0.
    FFileHelper::SaveArrayToFile(MakeDds(72, 4, 4, 1, 8, {0x30, 0x84, 0x30, 0x84, 0, 0, 0, 0}), *(Dir / TEXT("c.dds")));
    FFileHelper::SaveArrayToFile(MakeDds(71, 4, 4, 1, 8, {0x30, 0x84, 0x30, 0x84, 0, 0, 0, 0}), *(Dir / TEXT("l.dds")));
    FFileHelper::SaveArrayToFile(MakeDds(84, 8, 8, 2, 64, TArray<uint8>(Bc5.GetData(), 64)), *(Dir / TEXT("short.dds")));
    TArray<uint8> Atlas; Atlas.SetNumZeroed(8 * 128 * 4);
    FFileHelper::SaveArrayToFile(MakeDds(87, 8, 128, 1, Atlas.Num(), Atlas), *(Dir / TEXT("lookup.dds")));
    FSCFolderPackageSource Source(Dir);

    FSCDecodedTexture Lookup;
    if (TestTrue(TEXT("decode lookup atlas"), FSCTextureImporter::Decode(Source, {TEXT("lookup.dds"), ESCTextureRole::Lookup}, Lookup)))
    {
        UTexture2D* Table = FSCTextureImporter::Create(MoveTemp(Lookup), GetTransientPackage());
        if (TestNotNull(TEXT("lookup texture"), Table))
        {
            TestEqual(TEXT("lookup mip count"), Table->GetNumMips(), 1);
            TestEqual(TEXT("lookup LOD group"), Table->LODGroup.GetValue(), TEXTUREGROUP_ColorLookupTable);
#if WITH_EDITORONLY_DATA
            TestEqual(TEXT("lookup mip generation on cook"), Table->GetMipGenSettings(), TMGS_NoMipmaps);
#endif
        }
    }

    FSCDecodedTexture Normal, Color, Linear, Short, AsColor;
    TestTrue(TEXT("decode BC5 normal"), FSCTextureImporter::Decode(Source, {TEXT("n.dds"), ESCTextureRole::Normal}, Normal));
    if (!Normal.Error.IsEmpty()) AddError(Normal.Error);
    TestEqual(TEXT("BC5 normal: PF_BC5"), int32(Normal.PixelFormat), int32(PF_BC5));
    TestEqual(TEXT("mips as stored"), Normal.MipCount, 2);
    TestEqual(TEXT("uploads the blocks"), Normal.UploadBytes(), int64(80));
    TestFalse(TEXT("normal linear"), Normal.bSRGB);
    if (Normal.IsBlocks() && Normal.Dds.Num() == Normal.DataOffset + 80)
    {
        const uint8* B = Normal.Dds.GetData() + Normal.DataOffset;
        // SNORM -> UNORM: red endpoints re-biased (order kept: 8-value mode), indices untouched.
        TestEqual(TEXT("red e0 re-biased"), int32(B[0]), 100 + 128);
        TestEqual(TEXT("red e1 re-biased"), int32(B[1]), -50 + 128);
        TestEqual(TEXT("red indices untouched"), int32(B[2]), 0);
        // Green negated (glTF +Y -> UE -Y) in 8-value mode: endpoints (-g1, -g0) re-biased, index 0 -> 1.
        TestEqual(TEXT("green e0 = -g1"), int32(B[8]), 20 + 128);
        TestEqual(TEXT("green e1 = -g0"), int32(B[9]), -60 + 128);
        TestEqual(TEXT("green index 0 -> 1"), int32(B[10]), 0x49);
    }
    else AddError(TEXT("BC5 blocks"));
    TestTrue(TEXT("decode BC5 as colour"), FSCTextureImporter::Decode(Source, {TEXT("n.dds"), ESCTextureRole::Color}, AsColor));
    if (AsColor.IsBlocks()) TestEqual(TEXT("colour role: green not flipped"), int32(AsColor.Dds[AsColor.DataOffset + 8]), 60 + 128);

    TestTrue(TEXT("decode BC1 sRGB"), FSCTextureImporter::Decode(Source, {TEXT("c.dds"), ESCTextureRole::Linear}, Color));
    TestEqual(TEXT("BC1: PF_DXT1"), int32(Color.PixelFormat), int32(PF_DXT1));
    TestTrue(TEXT("encoding from the DXGI format, not the role"), Color.bSRGB);
    TestTrue(TEXT("decode BC1 linear"), FSCTextureImporter::Decode(Source, {TEXT("l.dds"), ESCTextureRole::Color}, Linear));
    TestFalse(TEXT("linear BC1 under a colour role"), Linear.bSRGB);
    FLinearColor SrgbMean, LinearMean;
    TestTrue(TEXT("sRGB BC1 mean linearized"), FSCTextureImporter::MeanColor(Color, SrgbMean) && FMath::IsNearlyEqual(SrgbMean.R, FLinearColor::sRGBToLinearTable[132], 1e-4f) && FMath::IsNearlyEqual(SrgbMean.G, FLinearColor::sRGBToLinearTable[134], 1e-4f));
    TestTrue(TEXT("linear BC1 mean as stored"), FSCTextureImporter::MeanColor(Linear, LinearMean) && FMath::IsNearlyEqual(LinearMean.R, 132.f / 255.f, 1e-4f));

    TestFalse(TEXT("a mip short of its blocks is rejected"), FSCTextureImporter::Decode(Source, {TEXT("short.dds"), ESCTextureRole::Normal}, Short));
    TestFalse(TEXT("rejection explains"), Short.Error.IsEmpty());

    UTexture2D* T = FSCTextureImporter::Create(MoveTemp(Normal), GetTransientPackage());
    if (TestNotNull(TEXT("BC5 texture"), T))
    {
        TestEqual(TEXT("texture BC5"), int32(T->GetPixelFormat()), int32(PF_BC5));
        TestEqual(TEXT("texture mips"), T->GetNumMips(), 2);
        TestFalse(TEXT("texture linear"), T->SRGB);
    }
    AsColor.SkipMips = 1;
    TestEqual(TEXT("uploads the blocks of the mips that are left"), AsColor.UploadBytes(), int64(16));
    UTexture2D* Reduced = FSCTextureImporter::Create(MoveTemp(AsColor), GetTransientPackage());
    if (TestNotNull(TEXT("reduced texture"), Reduced))
        TestTrue(TEXT("a reduced texture begins with its second mip"), Reduced->GetSizeX() == 4 && Reduced->GetSizeY() == 4 && Reduced->GetNumMips() == 1);
    UTexture2D* C = FSCTextureImporter::Create(MoveTemp(Color), GetTransientPackage());
    if (TestNotNull(TEXT("BC1 texture"), C)) { TestEqual(TEXT("texture DXT1"), int32(C->GetPixelFormat()), int32(PF_DXT1)); TestTrue(TEXT("texture sRGB"), C->SRGB); }
    return true;
}

#endif
