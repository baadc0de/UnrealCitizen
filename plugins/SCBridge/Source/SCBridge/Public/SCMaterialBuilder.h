// FSCMaterialBuilder: *.materials.json submaterial (+ palette) -> master choice and parameters (pure, Describe),
// then UMaterialInstanceDynamic on the /SCBridge/Materials masters (game thread, Create).
#pragma once
#include "CoreMinimal.h"
#include "SCSceneManifest.h"
#include "SCTextureKey.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class UTexture2D;

/** One master per shader family group; names match viewer/scripts/create_materials.py. Screen: a DisplayScreen face whose
 *  image is a render target ($RenderToTexture), drawn as dark glass with the bound panel image as emission (opaque;
 *  M_SC_Screen_Translucent when the authored opacity is below 1). Vegetation: leaves and grass, and what else bends in the
 *  wind. Organic: rocks and still bark; OrganicWind: bark that bends. Ground: the generated valley's (DescribeGround). */
enum class ESCMaster : uint8 { Illum, HardSurface, Layered, Glass, MeshDecal, MeshDecalRelief, Translucent, EmissiveUnlit, Fallback, Screen, Ping, ProjectedDecal,
    Vegetation, Organic, OrganicWind, Ground, IllumBlend };
enum class ESCBlend : uint8 { Opaque, Masked, Translucent };

/** One ground layer of M_SC_Ground (WP-W10 PR 1): source texture keys plus tile span and role flags. */
struct SCBRIDGE_API FSCGroundLayerDesc
{
    FSCTextureKey Color, Normal, Smoothness, Height;
    float TileM = 4.f;
    bool bRock = false;
    uint8 MediumNormalSlice = 0;
};

/** Pure description of one material instance: safe to build on a worker, unit-testable without UObjects. */
struct SCBRIDGE_API FSCMaterialDesc
{
    FString Name, Family, Shader;
    ESCMaster Master = ESCMaster::Fallback;
    ESCBlend Blend = ESCBlend::Opaque;
    bool bTwoSided = false;
    bool bHidden = false;      // inactive / NoDraw: drawn by nothing (zero-emission additive in the split mesh)
    bool bNonNanite = false;   // D6: translucent, decal, additive or hidden -> separate conventional mesh
    bool bHostTinted = false;
    bool bGlowCard = false;
    bool bForward = false;     // CryEngine MTL_FLAG_REQUIRE_FORWARD_RENDERING (MtlFlags & 0x8000)
    uint8 ProjectedDecalChannels = 0; // DBuffer mask: colour, normal, then reflectance/roughness
    bool bV2 = false;          // described from the sidecar v2 `emissive` / `alpha_config` objects    // forward-flag Illum glow card: additive, alpha-weighted, non-Nanite  // POM mesh decal: colour follows the host surface's palette channel (HostTint)
    bool bLiveScreen = false;  // the image is supplied by the panel binder
    /** ESCMaster::Screen: EmissiveStrength once a panel image is bound (the authored Glow by the game's rule, cd/m2).
     *  The unbound description emits nothing: its image is black and an analytic light must not see a glowing face. */
    float ScreenGlow = 0.f;
    TMap<FName, float> Scalars;
    TMap<FName, FLinearColor> Vectors;
    TMap<FName, FSCTextureKey> Textures;
    /** ESCMaster::Ground (WP-W10 PR 1): 1..32 layers to pack into GroundColorArray, GroundNormalArray and
     *  GroundSmoothHeightArray. Their metadata (TileM, rock/medium flags) is already written into Vectors
     *  as LayerTile0..7 and LayerFlags0..7. */
    TArray<FSCGroundLayerDesc> GroundLayers;
    /** Vector parameter -> texture whose mean colour multiplies it: a layer map the game shader does not sample
     *  for this material (resolved by ApplyTextureMeans once the texture is decoded; never bound). */
    TMap<FName, FSCTextureKey> VectorMeans;
    TArray<FString> Warnings;
};

class SCBRIDGE_API FSCMaterialBuilder
{
public:
    /** Ours, not the game's: by the game's numbers alone a force field is all but invisible at our exposure. The light of
     *  every surface that its material classes as a shield (`SurfaceType` shield_*) is multiplied by this. Chosen by eye. */
    static constexpr float ShieldGlow = 5.f;
    /** Maps one sidecar submaterial; Palette is the scene instance's palettes.json record (may be null). */
    /** bUseV2Objects=false forces the v1 attribute path (used to cross-check v2 data). */
    static FSCMaterialDesc Describe(const FSCSubmaterial& Sub, const FSCPalette* Palette, bool bUseV2Objects = true);
    /** Ground material description for M_SC_Ground (WP-W10 PR 1): 1..32 kit layers named by valley.json's `ground`,
     *  written into Out.GroundLayers and uniform vector tables LayerTile0..7 / LayerFlags0..7. False with OutError on mismatch. */
    static bool DescribeGround(const FString& KitJson, const FString& ValleyJson, FSCMaterialDesc& Out, FString& OutError);
    /** One decal material per distinct blend weight, sharing a pass when channels have the same weight. */
    static TArray<FSCMaterialDesc> DescribeProjectedDecal(const FSCSubmaterial& Sub, TArray<FString>& Warnings);
    /** Palette-independent D6 decision used by the mesh split (same rule as Describe().bNonNanite). */
    static bool RequiresNonNanite(const FSCSubmaterial& Sub, bool bEngineGlowTarget = false);
    /** controls.engine_glow target: Strength is in UE emissive units (cd/m2; see EngineGlowToEmissive) and drives
     *  emission; colour stays the rule's (surface colour x Emissive when non-black). A forward-flag Illum target
     *  becomes a glow card (additive, alpha-weighted, non-Nanite) so it can light up at runtime. */
    static void ApplyEngineGlow(FSCMaterialDesc& Desc, float Strength);
    /** Control value -> UE emissive strength (cd/m2): `material_property_glow` is the output of an entity-effect
     *  Glow link, which the game adds as per-instance glow (FSCStarEngine::InstanceGlowNits; linear, not the
     *  quadratic authored-Glow rule; viewer/verification/WP-U3b.md §13); legacy `emission_strength` maps 1:1.
     *  Clamped to the control range. */
    static float EngineGlowToEmissive(const FSCEngineGlow& Control, float Value);
    /** Palette channel of an opaque host-paint submaterial ("" for decals, glass, unrouted). */
    static FString HostChannel(const FSCSubmaterial& Sub);
    /** palettes.json colour of a channel (primary/secondary/tertiary/glass); false when absent. */
    static bool PaletteColor(const FSCPalette* Palette, const FString& Channel, FLinearColor& Out);
    /** Resolves Desc.VectorMeans: each named vector's RGB x the texture's mean colour (FSCTextureImporter::
     *  MeanColor). A mean that is not available leaves the vector as described, with a warning. */
    static void ApplyTextureMeans(FSCMaterialDesc& Desc, const TMap<FSCTextureKey, FLinearColor>& Means);
    static const TCHAR* MasterName(ESCMaster Master);
    /** Object path of the master or its blend/two-sided constant variant. */
    static FString ParentPath(ESCMaster Master, ESCBlend Blend, bool bTwoSided);
    /** Game thread. A material of the plugin, loaded once and kept until the process ends: with the last ship that uses it
     *  it would be collected, and the next ship would wait for the disk (10 to 50 ms for each). Null: there is none. */
    static UMaterialInterface* LoadMaster(const TCHAR* Path);
    /** M_SC_Glass scalars: F0' = max(F0 x scale, floor where F0 > 0) (look values, USCViewerSettings::GlassReflectanceScale /
     *  GlassReflectanceFloor; master defaults 1 and 0 = the game's F0). */
    static const FName GlassReflectanceScaleParam;
    static const FName GlassReflectanceFloorParam;
    /** M_SC_Glass scalar: the refraction look (UE's distortion pass) on (1, the master default and the viewer's look) or off
     *  (0, the session diagnostic), from USCViewerSettings::bGlassRefraction. Its strengths (GlassRefractionStrength,
     *  GlassDispersion) come from the instance's profile (canopy, player kit, default; SCLook.h): set when it is built and by
     *  SCLook::SetGlassRefraction. */
    static const FName GlassRefractionLookParam;
    /** M_SC_Screen's texture parameter: the panel's image (the exporter's render of its UI, ui_bindings), sRGB colour.
     *  Unset (black) draws the screen as dark glass. */
    static const FName ScreenImageParam;
    /** Sets the look's glass reflectance (USCViewerSettings) on a glass or screen instance, and on an M_SC_Glass instance the
     *  refraction look. */
    static void ApplyGlassLook(UMaterialInstanceDynamic* MID);
    /** Whether the instance's master is M_SC_Glass (the one master with the refraction look). */
    static bool IsGlassMaster(const UMaterialInterface* Material);
    /** Whether the instance's master is a screen master (M_SC_Screen, M_SC_Screen_Translucent; WP-I1). */
    static bool IsScreenMaster(const UMaterialInterface* Material);
    /** Game thread. Missing textures keep the master's neutral default and add a warning. A glass instance also takes the
     *  look's glass reflectance and refraction (ApplyGlassLook) and its non-kit refraction profile (SCLook::SelectGlassProfile);
     *  neither is part of the pure description. */
    static UMaterialInstanceDynamic* Create(const FSCMaterialDesc& Desc, const TMap<FSCTextureKey, UTexture2D*>& Textures,
        UObject* Outer, TArray<FString>& Warnings);
};
