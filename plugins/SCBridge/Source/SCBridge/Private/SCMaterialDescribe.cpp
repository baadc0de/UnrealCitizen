// FSCMaterialBuilder::Describe: pure sidecar -> master/parameter mapping (decomposed-export-contract
// §Material Sidecars, mirroring starbreaker-3d mtl.rs ShaderFamily / AlphaConfig / roughness rules).
#include "SCMaterialBuilder.h"
#include "SCStarEngine.h"
#include "Algo/AnyOf.h"
#include "Materials/Material.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
using FObj = TSharedPtr<FJsonObject>;
FObj Parse(const FString& Text)
{
    FObj O; if (!Text.IsEmpty()) FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), O); return O;
}
const TArray<TSharedPtr<FJsonValue>>& Arr(const FObj& O, const TCHAR* Key)
{
    static const TArray<TSharedPtr<FJsonValue>> Empty; const TArray<TSharedPtr<FJsonValue>>* A;
    return O && O->TryGetArrayField(Key, A) ? *A : Empty;
}
FObj Child(const FObj& O, const TCHAR* Key) { const FObj* C; return O && O->TryGetObjectField(Key, C) ? *C : nullptr; }
FString Str(const FObj& O, const TCHAR* Key) { FString S; if (O) O->TryGetStringField(Key, S); return S; }
double Num(const FObj& O, const TCHAR* Key, double Default) { double V; return O && O->TryGetNumberField(Key, V) ? V : Default; }
FLinearColor Rgb(const FObj& O, const TCHAR* Key, const FLinearColor& Default)
{
    const auto& A = Arr(O, Key);
    return A.Num() >= 3 ? FLinearColor(float(A[0]->AsNumber()), float(A[1]->AsNumber()), float(A[2]->AsNumber())) : Default;
}
bool ParseRgb(const FString& Text, FLinearColor& Out)
{
    TArray<FString> Parts; Text.ParseIntoArray(Parts, TEXT(","));
    if (Parts.Num() < 3) return false;
    Out = FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2])); return true;
}
/** Authored .mtl attributes (name/value pairs) and public params, both as strings. */
struct FAuthored
{
    TMap<FString, FString> Attr, Params;
    FLinearColor Color(const TCHAR* Key, const FLinearColor& Default) const
    { FLinearColor C; return Attr.Contains(Key) && ParseRgb(Attr[Key], C) ? C : Default; }
    float Float(const TCHAR* Key, float Default) const { return Attr.Contains(Key) ? FCString::Atof(*Attr[Key]) : Default; }
    float Param(const TCHAR* Key, float Default) const { return Params.Contains(Key) ? FCString::Atof(*Params[Key]) : Default; }
};
FAuthored Authored(const FObj& Sub)
{
    FAuthored A;
    for (const auto& V : Arr(Sub, TEXT("authored_attributes"))) if (V->Type == EJson::Object)
        A.Attr.Add(Str(V->AsObject(), TEXT("name")), Str(V->AsObject(), TEXT("value")));
    if (const FObj P = Child(Sub, TEXT("public_params")))
        for (const auto& Pair : P->Values) { FString S; if (Pair.Value->TryGetString(S)) A.Params.Add(FString(Pair.Key), S); }
    return A;
}
bool HasToken(const FObj& Sub, const TCHAR* Token)
{
    for (const auto& V : Arr(Child(Sub, TEXT("decoded_feature_flags")), TEXT("tokens")))
        if (V->AsString().Equals(Token, ESearchCase::IgnoreCase)) return true;
    return false;
}
/** First exported (non-virtual) texture slot with the semantic role, lowest slot number first. */
FObj Slot(const FObj& Sub, const TCHAR* Role)
{
    FObj Best; int32 BestSlot = MAX_int32;
    for (const auto& V : Arr(Sub, TEXT("texture_slots")))
    {
        const FObj T = V->Type == EJson::Object ? V->AsObject() : nullptr;
        if (!T || Str(T, TEXT("role")) != Role || Str(T, TEXT("export_path")).IsEmpty()) continue;
        const int32 Number = FCString::Atoi(*Str(T, TEXT("slot")).RightChop(7)); // "TexSlotN"
        if (Number < BestSlot) { Best = T; BestSlot = Number; }
    }
    return Best;
}
/** Exported texture slot by its name, or by number where the shader fixes what the slot is. */
FObj SlotNamed(const FObj& Sub, const FString& Name)
{
    for (const auto& V : Arr(Sub, TEXT("texture_slots")))
        if (V->Type == EJson::Object && Str(V->AsObject(), TEXT("slot")) == Name && !Str(V->AsObject(), TEXT("export_path")).IsEmpty()) return V->AsObject();
    return nullptr;
}
FObj SlotAt(const FObj& Sub, int32 Number) { return SlotNamed(Sub, FString::Printf(TEXT("TexSlot%d"), Number)); }
bool HasVirtualRole(const FObj& Sub, const TCHAR* Role)
{
    for (const auto& V : Arr(Sub, TEXT("texture_slots")))
        if (V->Type == EJson::Object && Str(V->AsObject(), TEXT("role")) == Role && Str(V->AsObject(), TEXT("export_path")).IsEmpty()) return true;
    return false;
}
/** The DDNA smoothness map the masters sample (WP-T1): the exporter's DDS of the _ddna alpha mips holds the
 *  game's smoothness as stored; its PNG fallback holds derived roughness sqrt(1 - smoothness), which the importer
 *  decodes back to smoothness (ESCTextureRole::DerivedRoughness). */
ESCTextureRole SmoothnessRole(const FString& Path)
{
    return Path.EndsWith(TEXT(".dds"), ESearchCase::IgnoreCase) ? ESCTextureRole::Linear : ESCTextureRole::DerivedRoughness;
}
/** derived_textures[] roughness-slot ref (the DDNA smoothness) paired with a DDNA source by normalized source_path. */
FString DerivedSmoothness(const FObj& Sub, const FObj& Normal)
{
    if (!Normal) return FString();
    const FString Source = Str(Normal, TEXT("source_path"));
    for (const auto& V : Arr(Sub, TEXT("derived_textures")))
    {
        const FObj D = V->Type == EJson::Object ? V->AsObject() : nullptr;
        if (D && Str(D, TEXT("role")) == TEXT("roughness") && Str(D, TEXT("source_path")).Equals(Source, ESearchCase::IgnoreCase))
            return Str(D, TEXT("export_path"));
    }
    return FString();
}
FLinearColor PaletteTint(const FSCPalette* Palette, const FString& Channel, bool& bFound)
{
    FLinearColor C = FLinearColor::White;
    bFound = FSCMaterialBuilder::PaletteColor(Palette, Channel, C);
    return bFound ? C : FLinearColor::White;
}
/** palettes.json `finish.<channel>`: the palette entry's specular tint (linear) and gloss factor (0..1), the
 *  other half of the game's SPackedTintEntry { diffuse, specular, gloss }. A field the export does not carry
 *  (null) stays unset. */
struct FPaletteFinish { TOptional<FLinearColor> Specular; TOptional<float> Gloss; };
FPaletteFinish PaletteFinish(const FSCPalette* Palette, const FString& Channel)
{
    FPaletteFinish F;
    const FObj Entry = Palette && !Channel.IsEmpty() ? Child(Child(Parse(Palette->Json), TEXT("finish")), *Channel) : nullptr;
    if (Entry && Entry->HasTypedField<EJson::Array>(TEXT("specular"))) F.Specular = Rgb(Entry, TEXT("specular"), FLinearColor::Black);
    double Gloss = 0;
    if (Entry && Entry->TryGetNumberField(TEXT("glossiness"), Gloss)) F.Gloss = FMath::Clamp(float(Gloss), 0.f, 1.f);
    return F;
}
/** A layer .mtl's public params (manifest `resolved_material.authored_public_params`: name / value pairs). */
TMap<FString, FString> LayerParams(const FObj& L)
{
    TMap<FString, FString> P;
    for (const auto& V : Arr(Child(L, TEXT("resolved_material")), TEXT("authored_public_params"))) if (V->Type == EJson::Object)
        P.Add(Str(V->AsObject(), TEXT("name")), Str(V->AsObject(), TEXT("value")));
    return P;
}
void Tex(FSCMaterialDesc& D, const TCHAR* Param, const FString& Path, ESCTextureRole Role)
{
    if (!Path.IsEmpty()) D.Textures.Add(Param, FSCTextureKey{Path, Role});
}
/** Substrate slab default roughness 0.5 (MaterialExpressionSubstrate.h) as the masters' smoothness: r = 1 - s
 *  (game ShadeLib GlossToRoughness: GGX alpha = (1 - gloss)^2 = UE Roughness^2). */
constexpr float SubstrateDefaultSmoothness = 0.5f;
/** What a material's file says of F0 and gloss (sidecar `specular_gloss`). The game's material starts both at 0 and its
 *  writer leaves them out at 0 (StarCitizen.exe 4.10.201.48085 sub_1405f8d60, sub_146e535c0), so a value that is absent
 *  is 0. Unset = the family's shader does not read it, so there is no value of the game's to take: HairPBR.cfx reads
 *  neither, Eye.cfx no gloss. An authored value is used there all the same, as the Illum master stands in for them. */
struct FSpecularGloss
{
    TOptional<FLinearColor> Specular;
    TOptional<float> Shininess;
    /** White over a specular map: the colour is the map's. Without a map a white Specular is a white reflectance. */
    bool bFromMap = false;
};
FSpecularGloss SpecularGloss(const FObj& Sub, const FAuthored& A)
{
    const FString Family = Str(Sub, TEXT("shader_family"));
    const bool bHair = Family == TEXT("HairPBR"), bEye = Family == TEXT("Eye");
    const FObj Facts = Child(Sub, TEXT("specular_gloss")); // a sidecar without them: the authored attributes, same rule
    const auto Has = [&](const TCHAR* Source, const TCHAR* Key) { return Facts ? Str(Facts, Source) != TEXT("absent") : A.Attr.Contains(Key); };
    FSpecularGloss S;
    if (Has(TEXT("specular_source"), TEXT("Specular")) || !bHair)
        S.Specular = Facts ? Rgb(Facts, TEXT("specular"), FLinearColor::Black) : A.Color(TEXT("Specular"), FLinearColor::Black);
    if (Has(TEXT("shininess_source"), TEXT("Shininess")) || !(bHair || bEye))
        S.Shininess = Facts ? float(Num(Facts, TEXT("shininess"), 0.)) : A.Float(TEXT("Shininess"), 0.f);
    S.bFromMap = Str(Facts, TEXT("specular_source")) == TEXT("map");
    return S;
}
/** Smoothness constants: Shininess/255 scales the map, or is the smoothness without one. Unset (FSpecularGloss; a layer
 *  whose material was not found) = 1 for the map and the Substrate default for the constant. */
void Gloss(FSCMaterialDesc& D, const FString& Prefix, const TOptional<float>& Shininess, float Mult, bool bMap)
{
    const float Value = FMath::Clamp(Shininess.Get(255.f) / 255.f, 0.f, 1.f);
    D.Scalars.Add(*(Prefix + TEXT("UseSmoothnessMap")), bMap ? 1.f : 0.f);
    D.Scalars.Add(*(Prefix + TEXT("GlossMult")), Value * Mult);
    // Mult (layer GlossMult x palette gloss) scales the constant either way: paletteLib `Smoothness *= layerGloss * gloss`.
    D.Scalars.Add(*(Prefix + TEXT("Smoothness")), (Shininess.IsSet() ? Value : SubstrateDefaultSmoothness) * Mult);
}
TOptional<float> OptionalAttr(const FAuthored& A, const TCHAR* Key) { return A.Attr.Contains(Key) ? TOptional<float>(A.Float(Key, 0.f)) : TOptional<float>(); }
/** Normal + derived roughness + smoothness constants for a direct (non-layer) material. */
void SurfaceGloss(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A, const TCHAR* NormalRole = TEXT("normal_gloss"))
{
    const FObj Normal = Slot(Sub, NormalRole);
    if (Normal) Tex(D, TEXT("NormalGlossMap"), Str(Normal, TEXT("export_path")), ESCTextureRole::Normal);
    const FString Rough = DerivedSmoothness(Sub, Normal);
    Tex(D, TEXT("SmoothnessMap"), Rough, SmoothnessRole(Rough));
    Gloss(D, FString(), SpecularGloss(Sub, A).Shininess, 1.f, !Rough.IsEmpty());
}
// Illum GetMaterialAttribs: the second layer has its own tint, F0, gloss and UV scale.
void IllumBlend(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A)
{
    const FSCStarEngine& Game = FSCStarEngine::Get();
    const FObj Normal = Slot(Sub, TEXT("secondary_normal_gloss"));
    const FString Smoothness = DerivedSmoothness(Sub, Normal);
    Tex(D, TEXT("BlendDiffuseMap"), Str(Slot(Sub, TEXT("alternate_base_color")), TEXT("export_path")), ESCTextureRole::Color);
    Tex(D, TEXT("BlendNormalGlossMap"), Str(Normal, TEXT("export_path")), ESCTextureRole::Normal);
    Tex(D, TEXT("BlendSmoothnessMap"), Smoothness, SmoothnessRole(Smoothness));
    Tex(D, TEXT("BlendSpecularMap"), Str(Slot(Sub, TEXT("secondary_specular")), TEXT("export_path")), ESCTextureRole::Color);
    Tex(D, TEXT("BlendMaskMap"), Str(Slot(Sub, TEXT("blend_mask")), TEXT("export_path")), ESCTextureRole::Linear);
    Gloss(D, TEXT("Blend"), A.Param(TEXT("BlendLayer2Glossiness"), float(Game.IllumBlendGloss)), 1.f, !Smoothness.IsEmpty());
    D.Scalars.Add(TEXT("BlendTiling"), A.Param(TEXT("BlendLayer2Tiling"), 1.f));
    D.Scalars.Add(TEXT("BlendMaskTiling"), A.Param(TEXT("BlendMaskTiling"), 1.f));
    D.Scalars.Add(TEXT("BlendFactor"), A.Param(TEXT("BlendFactor"), float(Game.IllumBlendFactor)));
    D.Scalars.Add(TEXT("BlendFalloff"), A.Param(TEXT("BlendFalloff"), float(Game.IllumBlendFalloff)));
    D.Scalars.Add(TEXT("UseBlendMask"), D.Textures.Contains(TEXT("BlendMaskMap")) ? 1.f : 0.f);
    D.Scalars.Add(TEXT("BlendLayerMaskGlow"), A.Param(TEXT("BlendLayerMaskGlow"), 0.f) != 0.f ? 1.f : 0.f);
    for (const auto& Pair : {TPair<const TCHAR*, const TCHAR*>(TEXT("BlendLayer2DiffuseColor"), TEXT("BlendDiffuseColor")),
                             TPair<const TCHAR*, const TCHAR*>(TEXT("BlendLayer2SpecularColor"), TEXT("BlendSpecularColor"))})
    {
        FLinearColor Color;
        if (ParseRgb(A.Params.FindRef(Pair.Key), Color)) D.Vectors.Add(Pair.Value, Color);
    }
}
/** CryEngine MTL_FLAG_REQUIRE_FORWARD_RENDERING. */
bool IsForward(const FAuthored& A) { return (FCString::Strtoui64(*A.Attr.FindRef(TEXT("MtlFlags")), nullptr, 10) & 0x8000) != 0; }
float AuthoredGlow(const FAuthored& A) { return FMath::Max(0.f, A.Float(TEXT("Glow"), A.Float(TEXT("GlowAmount"), 0.f))); }
/** Emission parameters (D11 final rule, amended; docs/03-unreal-export-design.md): the masters emit
 *  surface colour (Diffuse x base texture, or the emittance map) x EmissiveColor (tint) x EmissiveStrength,
 *  gated by alpha above AlphaGlowCutoff. Tint is applied once. EmissiveStrength is in cd/m2 and follows the
 *  game shader (FSCStarEngine; viewer/verification/WP-U3b.md §13): an authored Glow emits MaterialGlowToLinearGlow(Glow);
 *  a material that emits without one (forward glow card, emittance map) is driven by the instance glow term of
 *  CalculateEmissive, taken as one scene unit (fallback register, WP-U2.md).
 *  v2 sidecars carry the rule in `emissive` {strength, color, uses_base_texture, emittance_texture,
 *  alpha_glow_cutoff, forward_rendering}; v1 sidecars are evaluated from the authored attributes. */
void Emission(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A)
{
    const FObj Em = D.bV2 ? Child(Sub, TEXT("emissive")) : nullptr;
    float Strength = 0.f, Glow = AuthoredGlow(A); FLinearColor Tint = FLinearColor::White; FString Map; double Cutoff = 0;
    bool bEmittance = HasToken(Sub, TEXT("EMITTANCE_MAP"));
    if (Em)
    {
        Strength = float(Num(Em, TEXT("strength"), 0.0));
        Glow = float(FMath::Max(0., Num(Em, TEXT("glow"), Glow)));
        Tint = Rgb(Em, TEXT("color"), FLinearColor::White);
        const FString MapSlot = Str(Em, TEXT("emittance_texture")); // the slot's name (decomposed-export-contract.md)
        Map = Str(SlotNamed(Sub, MapSlot), TEXT("export_path"));
        bEmittance |= !MapSlot.IsEmpty();
        Cutoff = Em->TryGetNumberField(TEXT("alpha_glow_cutoff"), Cutoff) ? Cutoff : A.Param(TEXT("AlphaGlowCutoff"), 0.f);
        bool bBase = true;
        if (Em->TryGetBoolField(TEXT("uses_base_texture"), bBase) && !bBase && Strength > 0.f)
            D.Warnings.Add(TEXT("emissive.uses_base_texture = false is not supported by the masters; base texture still applied")); // TODO(WP-U2)
    }
    else
    {
        // v1: strength = Glow if > 0; else a forward-rendered Illum-family glow card with a non-black Emissive
        // emits 1 (Emissive is its tint, applied once); else 1 with an emittance map; else 0. LayerBlend and
        // non-forward materials never emit from Emissive alone. Black Emissive = no tint.
        const FLinearColor E = A.Color(TEXT("Emissive"), FLinearColor::Black);
        const bool bTint = E.R > 0.f || E.G > 0.f || E.B > 0.f;
        const bool bGlowCard = (D.Family == TEXT("Illum") || D.Family == TEXT("HardSurface")) && D.bForward && bTint;
        Strength = Glow > 0.f ? Glow : (bGlowCard || bEmittance) ? 1.f : 0.f;
        Tint = bTint ? E : FLinearColor::White;
        Cutoff = A.Param(TEXT("AlphaGlowCutoff"), 0.f);
    }
    D.Vectors.Add(TEXT("EmissiveColor"), Tint);
    const FSCStarEngine& Game = FSCStarEngine::Get();
    D.Scalars.Add(TEXT("EmissiveStrength"), float(Strength <= 0.f ? 0. : Glow > 0.f ? Game.GlowNits(Glow) : Game.InstanceGlowNits(Strength)));
    D.Scalars.Add(TEXT("AlphaGlowCutoff"), float(Cutoff));
    if (bEmittance)
    {
        // No shader's source names a map for %EMITTANCE_MAP: the base-colour slot unless v2 names the map.
        if (Map.IsEmpty()) if (const FObj Base = Slot(Sub, TEXT("base_color"))) Map = Str(Base, TEXT("export_path"));
        if (!Map.IsEmpty()) { Tex(D, TEXT("EmissiveMap"), Map, ESCTextureRole::Color); D.Scalars.Add(TEXT("UseEmissiveMap"), 1.f); }
    }
}
void Direct(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A, const FSCPalette* Palette)
{
    FObj Base = Slot(Sub, TEXT("base_color"));
    if (!Base) Base = Slot(Sub, TEXT("color_lookup")); // Vegetation's colour table (Plant)
    if (Base) Tex(D, TEXT("DiffuseMap"), Str(Base, TEXT("export_path")), ESCTextureRole::Color);
    if (const FObj Spec = Slot(Sub, TEXT("specular_support"))) Tex(D, TEXT("SpecularMap"), Str(Spec, TEXT("export_path")), ESCTextureRole::Color);
    // Authored Diffuse multiplies the texture; without either, the Substrate default albedo (0.18) applies.
    FLinearColor Diffuse = A.Attr.Contains(TEXT("Diffuse")) || D.Textures.Contains(TEXT("DiffuseMap"))
        ? A.Color(TEXT("Diffuse"), FLinearColor::White) : FLinearColor(0.18f, 0.18f, 0.18f);
    bool bPalette;
    const FLinearColor Tint = PaletteTint(Palette, Str(Child(Child(Sub, TEXT("palette_routing")), TEXT("material_channel")), TEXT("name")), bPalette);
    if (bPalette) Diffuse *= Tint;
    D.Vectors.Add(TEXT("DiffuseColor"), Diffuse);
    // CryEngine spec workflow: F0 is the Specular colour x the spec map. When the colour is the map's and the export has no
    // map, the colour is unknown: the masters' F0 default (Substrate's 0.04) stands in.
    const FSpecularGloss Spec = SpecularGloss(Sub, A);
    if (Spec.bFromMap && !D.Textures.Contains(TEXT("SpecularMap")))
        D.Warnings.Add(TEXT("the reflectance is in a specular map that the export does not carry; the master's 0.04 is used"));
    else if (Spec.Specular.IsSet()) D.Vectors.Add(TEXT("SpecularColor"), *Spec.Specular);
    D.Scalars.Add(TEXT("AlphaTest"), A.Float(TEXT("AlphaTest"), 0.f));
    SurfaceGloss(D, Sub, A);
    Emission(D, Sub, A);
}
/** FSCMaterialBuilder::ShieldGlow, for the surfaces that the material itself classes as shields. */
void ShieldLight(FSCMaterialDesc& D, const FAuthored& A)
{
    const FString* Surface = A.Attr.Find(TEXT("SurfaceType"));
    float* Strength = D.Scalars.Find(TEXT("EmissiveStrength"));
    if (Surface && Strength && Surface->StartsWith(TEXT("shield_"))) *Strength *= FSCMaterialBuilder::ShieldGlow;
}
/** Ping.cfx (M_SC_Ping): a noise and a gradient for the ring (TexSlot1, 3) and for the rim (TexSlot4, 11), which are the shader's
 *  $Diffuse, $CustomMap, $Specular and $CustomSecondaryMap (StarCitizen.exe 5.0.205.51942 sub_140b27480), the colours of the two,
 *  and the shader's parameters, with its own defaults where the material has none. */
void Ping(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A, float Opacity)
{
    const auto Picture = [&](int32 Index, const TCHAR* Param, ESCTextureRole Role)
    { if (const FObj Slot = SlotAt(Sub, Index)) Tex(D, Param, Str(Slot, TEXT("export_path")), Role); };
    Picture(1, TEXT("DiffuseMap"), ESCTextureRole::Color); // the ring's noise
    Picture(4, TEXT("RimNoiseMap"), ESCTextureRole::Color);
    Picture(3, TEXT("RingGradientMap"), ESCTextureRole::Linear);
    Picture(11, TEXT("RimGradientMap"), ESCTextureRole::Linear);
    D.Vectors.Add(TEXT("DiffuseColor"), A.Color(TEXT("Diffuse"), FLinearColor::White));
    D.Vectors.Add(TEXT("SpecularColor"), A.Color(TEXT("Specular"), FLinearColor::Black));
    D.Vectors.Add(TEXT("EmissiveColor"), A.Color(TEXT("Emissive"), FLinearColor::Black));
    const FSCStarEngine& Game = FSCStarEngine::Get();
    for (const auto& Default : Game.PingDefaults) D.Scalars.Add(Default.Key, A.Param(*Default.Key.ToString(), float(Default.Value)));
    // PingPS: the material's linear glow, but never less than one scene unit, and at most 0.99 of the opacity.
    D.Scalars.Add(TEXT("EmissiveStrength"), float(FMath::Max(Game.GlowNits(AuthoredGlow(A)), Game.SceneUnitNits)) * FMath::Min(Opacity, 0.99f));
}
/** A TexMod block's TileU or TileV; 0 means 1, as in the game. */
float TexTiling(const FObj& Mod, const TCHAR* Key)
{
    const float Tiling = float(Num(Mod, Key, 1.));
    return Tiling == 0.f ? 1.f : Tiling;
}
/** The constant move of a blended Illum surface (TexMod_*OscillatorType 2 of its diffuse slot): rate x amplitude turns per second,
 *  then the slot's tiling, which scales the picture and the move alike. The other modes stand still, and a surface that does not
 *  move is left as it is. The game moves the base coordinate by the diffuse slot's matrix (modificatortc.cfib _TCModify), and
 *  Illum.cfxb reads all its maps at that coordinate, the second layer's and the blend mask too; no other slot has a move. */
void MovingPicture(FSCMaterialDesc& D, const FObj& Sub)
{
    const FObj Mod = Child(Child(Slot(Sub, TEXT("base_color")), TEXT("texture_transform")), TEXT("attributes"));
    if (!Mod) return;
    const auto Speed = [&Mod](const TCHAR* Axis)
    {
        const auto Value = [&](const TCHAR* What) { return float(Num(Mod, *FString::Printf(TEXT("TexMod_%sOscillator%s"), Axis, What), 0.)); };
        return Value(TEXT("Type")) == 2.f ? Value(TEXT("Rate")) * Value(TEXT("Amplitude")) : 0.f;
    };
    const float U = Speed(TEXT("U")), V = Speed(TEXT("V"));
    if (U == 0.f && V == 0.f) return;
    const FLinearColor Tiling(TexTiling(Mod, TEXT("TileU")), TexTiling(Mod, TEXT("TileV")), 0.f);
    D.Vectors.Add(TEXT("UVTiling"), Tiling);
    D.Vectors.Add(TEXT("UVSpeed"), FLinearColor(U, V, 0.f) * Tiling);
}
/** The colour of hair by its pigments. Chiang et al. 2016, "A Practical and Controllable Hair and Fur Model for Production
 *  Path Tracing", relate a fibre's absorption s to the colour C many of them show: s = (ln C / F(b))^2, F a quintic of the
 *  azimuthal roughness b. Pigments and dye add as absorption. The melanins' absorption per concentration and the scale from
 *  an authored 0..1 to a concentration, -ln(1 - m), are the ones Blender's Principled Hair uses. The engine's
 *  hair shading rests on the same model, so cards drawn with this colour match strands. */
FLinearColor HairColorFromMelanin(float Melanin01, float Redness, const FLinearColor& Dye)
{
    const auto Quintic = [](double B) { return 5.969 + B * (-0.215 + B * (2.532 + B * (-10.73 + B * (5.574 + B * 0.245)))); };
    static const double ColorScale = Quintic(0.3);
    static const FVector Eumelanin(0.506, 0.841, 1.653), Pheomelanin(0.343, 0.733, 1.924);
    const double Concentration = -FMath::Loge(FMath::Max(1.0 - FMath::Clamp(double(Melanin01), 0.0, 1.0), 1e-4));
    const FVector Pigment = Concentration * FMath::Lerp(Eumelanin, Pheomelanin, FMath::Clamp(double(Redness), 0.0, 1.0));
    const auto Channel = [](double Absorption, float DyeColor) {
        const double DyeRoot = FMath::Loge(FMath::Clamp(double(DyeColor), 1e-4, 1.0)) / ColorScale;
        return float(FMath::Exp(-ColorScale * FMath::Sqrt(Absorption + DyeRoot * DyeRoot)));
    };
    return FLinearColor(Channel(Pigment.X, Dye.R), Channel(Pigment.Y, Dye.G), Channel(Pigment.Z, Dye.B));
}
/** HairPBR: card coverage from the `opacity` slot (red channel) and, when the material authors BaseMelanin,
 *  colour = melanin model (BaseMelanin, BaseMelaninRedness, DyeColor x DyeAmount) x BaseTintColor; otherwise
 *  the authored Diffuse (hair caps: black). */
void Hair(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A)
{
    if (const FObj Opacity = Slot(Sub, TEXT("opacity"))) Tex(D, TEXT("OpacityMap"), Str(Opacity, TEXT("export_path")), ESCTextureRole::Linear);
    if (!A.Params.Contains(TEXT("BaseMelanin"))) return;
    FLinearColor Dye = FLinearColor::White, Tint = FLinearColor::White;
    if (A.Params.Contains(TEXT("DyeColor"))) ParseRgb(A.Params[TEXT("DyeColor")], Dye);
    if (A.Params.Contains(TEXT("BaseTintColor"))) ParseRgb(A.Params[TEXT("BaseTintColor")], Tint);
    const float DyeAmount = FMath::Clamp(A.Param(TEXT("DyeAmount"), 0.f), 0.f, 1.f);
    D.Vectors.Add(TEXT("DiffuseColor"), HairColorFromMelanin(A.Param(TEXT("BaseMelanin"), 0.f), A.Param(TEXT("BaseMelaninRedness"), 0.f),
        FMath::Lerp(FLinearColor::White, Dye, DyeAmount)) * Tint);
}
template <typename V> void CopyPrefix(TMap<FName, V>& Map, const FString& From, const FString& To)
{
    TArray<TPair<FName, V>> Add;
    for (const auto& Pair : Map) if (Pair.Key.ToString().StartsWith(From)) Add.Emplace(FName(To + Pair.Key.ToString().RightChop(From.Len())), Pair.Value);
    for (auto& Pair : Add) Map.Add(Pair.Key, Pair.Value);
}
/** Stencil decal: TexSlot7 stencil texture, or for $TintPaletteDecal the palette's decal texture; colours are
 *  palettes.json decal red/green/blue x StencilDiffuseColor{,2,3}; coverage x StencilOpacity. */
bool Stencil(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A, const FSCPalette* Palette)
{
    if (!HasToken(Sub, TEXT("STENCIL_MAP")) && !HasVirtualRole(Sub, TEXT("tint_palette_decal"))) return false;
    const FObj PaletteJson = Palette ? Parse(Palette->Json) : nullptr;
    const FObj Decal = Child(PaletteJson, TEXT("decal"));
    FString Map;
    if (const FObj Slot7 = Slot(Sub, TEXT("stencil"))) Map = Str(Slot7, TEXT("export_path"));
    if (Map.IsEmpty() && HasVirtualRole(Sub, TEXT("tint_palette_decal"))) Map = Str(Decal, TEXT("export_path"));
    if (Map.IsEmpty()) return false; // the palette has no decal texture
    Tex(D, TEXT("StencilMap"), Map, ESCTextureRole::Linear);
    const TCHAR* Channels[] = {TEXT("red"), TEXT("green"), TEXT("blue")};
    const TCHAR* Params[] = {TEXT("DecalRed"), TEXT("DecalGreen"), TEXT("DecalBlue")};
    const TCHAR* Authored[] = {TEXT("StencilDiffuseColor"), TEXT("StencilDiffuseColor2"), TEXT("StencilDiffuseColor3")};
    const TCHAR* Tints[] = {TEXT("StencilTint1"), TEXT("StencilTint2"), TEXT("StencilTint3")};
    for (int32 I = 0; I < 3; ++I)
    {
        if (Decal && Decal->HasField(Channels[I])) D.Vectors.Add(Params[I], Rgb(Decal, Channels[I], FLinearColor::White));
        FLinearColor C; if (A.Params.Contains(Authored[I]) && ParseRgb(A.Params[Authored[I]], C)) D.Vectors.Add(Tints[I], C);
    }
    D.Scalars.Add(TEXT("StencilOpacity"), A.Param(TEXT("StencilOpacity"), 1.f));
    D.Scalars.Add(TEXT("UseStencil"), 1.f);
    return true;
}
/** HardSurface %STENCIL_MAP, the game's stencilLib.cfib non-sticker path (ApplyStencil_ThreeChannels ->
 *  ApplyStencilAsTint on the Primary layer after its tint, palette and primer; the graph is in M_SC_HardSurface):
 *  TexSlot7 at (UseUV2ForStencil ? UV1 : UV0) x StencilTiling holds three distance fields; colours per channel by
 *  StencilTintOverride (paletteLib GetPaletteStencilColors): 2, or a $TintPaletteDecal material, = the palette's
 *  decal red/green/blue; 1 = the palette's primary/secondary/tertiary diffuse; else StencilDiffuseColor{,2,3}.
 *  The stencil breakup (TexSlot8 `breakup`: diffuse overlay R, wear alpha B) is not drawn: it is taken as neutral
 *  (no overlay, alpha 1, which makes CalcStencilWearAlpha 1 at any wear). */
void HardSurfaceStencil(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A, const FSCPalette* Palette)
{
    const FObj Map = HasToken(Sub, TEXT("STENCIL_MAP")) ? Slot(Sub, TEXT("stencil")) : nullptr;
    const FString Path = Str(Map, TEXT("export_path"));
    if (HasToken(Sub, TEXT("STENCIL_MAP")) && Path.IsEmpty()) D.Warnings.Add(TEXT("%STENCIL_MAP without a TexSlot7 stencil: not drawn"));
    D.Scalars.Add(TEXT("UseStencil"), Path.IsEmpty() ? 0.f : 1.f);
    if (Path.IsEmpty()) return;
    Tex(D, TEXT("StencilMap"), Path, ESCTextureRole::Linear);
    D.Scalars.Add(TEXT("StencilTiling"), A.Param(TEXT("StencilTiling"), 1.f));
    D.Scalars.Add(TEXT("StencilOpacity"), A.Param(TEXT("StencilOpacity"), 1.f));
    D.Scalars.Add(TEXT("StencilUV2"), A.Param(TEXT("UseUV2ForStencil"), 0.f) != 0.f ? 1.f : 0.f);
    const int32 Mode = FMath::RoundToInt32(A.Param(TEXT("StencilTintOverride"), 0.f));
    const bool bDecalColours = Mode == 2 || HasVirtualRole(Sub, TEXT("tint_palette_decal"));
    const FObj Decal = Child(Palette ? Parse(Palette->Json) : nullptr, TEXT("decal"));
    const TCHAR* Authored[] = {TEXT("StencilDiffuseColor"), TEXT("StencilDiffuseColor2"), TEXT("StencilDiffuseColor3")};
    const TCHAR* DecalChannels[] = {TEXT("red"), TEXT("green"), TEXT("blue")};
    const TCHAR* MainChannels[] = {TEXT("primary"), TEXT("secondary"), TEXT("tertiary")};
    for (int32 I = 0; I < 3; ++I)
    {
        FLinearColor C = FLinearColor::White; // the shader default
        bool bFromPalette = false;
        if (bDecalColours && Decal && Decal->HasTypedField<EJson::Array>(DecalChannels[I])) { C = Rgb(Decal, DecalChannels[I], C); bFromPalette = true; }
        else if (!bDecalColours && Mode == 1) bFromPalette = FSCMaterialBuilder::PaletteColor(Palette, MainChannels[I], C);
        if ((bDecalColours || Mode == 1) && !bFromPalette && Palette)
            D.Warnings.Add(FString::Printf(TEXT("stencil colour %d: the palette has no %s colour; the authored colour is used"), I + 1, bDecalColours ? DecalChannels[I] : MainChannels[I]));
        if (!bFromPalette && A.Params.Contains(Authored[I])) ParseRgb(A.Params[Authored[I]], C);
        D.Vectors.Add(*FString::Printf(TEXT("StencilColor%d"), I + 1), C);
    }
}
FObj PaneSheet(const FObj& Sub)
{
    return HasToken(Sub, TEXT("DECAL")) && !HasToken(Sub, TEXT("SCREENSPACE_LIGHTING")) ? SlotAt(Sub, 13) : nullptr;
}
void PaneUVTransform(FSCMaterialDesc& D, const FObj& Slot, const TCHAR* RowX, const TCHAR* RowY, bool bTranslate)
{
    const FObj Mod = Child(Child(Slot, TEXT("texture_transform")), TEXT("attributes"));
    if (!Mod) return;
    D.Vectors.Add(RowX, FLinearColor(TexTiling(Mod, TEXT("TileU")), 0.f, bTranslate ? float(Num(Mod, TEXT("OffsetU"), 0.)) : 0.f));
    D.Vectors.Add(RowY, FLinearColor(0.f, TexTiling(Mod, TEXT("TileV")), bTranslate ? float(Num(Mod, TEXT("OffsetV"), 0.)) : 0.f));
    for (const auto& Entry : Mod->Values)
    {
        if (Entry.Key == TEXT("TileU") || Entry.Key == TEXT("TileV") || Entry.Key == TEXT("OffsetU") || Entry.Key == TEXT("OffsetV")
            || Num(Mod, *Entry.Key, 1.) == 0.) continue;
        D.Warnings.Add(FString::Printf(TEXT("%s TexMod: rotation and animation are not applied"), *Str(Slot, TEXT("slot"))));
        break;
    }
}
void PanePrint(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A)
{
    if (!HasToken(Sub, TEXT("DECAL")) || HasToken(Sub, TEXT("SCREENSPACE_LIGHTING"))) return;
    const FObj Sheet = PaneSheet(Sub);
    if (!Sheet)
    {
        D.Warnings.Add(TEXT("%DECAL without an exported TexSlot13: the print is missing"));
        return;
    }
    const FSCStarEngine& Game = FSCStarEngine::Get();
    Tex(D, TEXT("DecalSheet"), Str(Sheet, TEXT("export_path")), ESCTextureRole::Color);
    D.Scalars.Add(TEXT("DecalUV2"), HasToken(Sub, TEXT("SECOND_UVS")) ? 1.f : 0.f);
    D.Scalars.Add(TEXT("DecalTiling"), A.Param(TEXT("DecalTiling"), float(Game.DecalTilingDefault)));
    D.Scalars.Add(TEXT("DecalReflectance"), A.Param(TEXT("DecalReflectance"), float(Game.DecalReflectanceDefault)));
    D.Scalars.Add(TEXT("DecalSmoothness"), A.Param(TEXT("DecalSmoothness"), float(Game.DecalSmoothnessDefault)));
}
FObj PanePicture(const FObj& Sub)
{
    return HasToken(Sub, TEXT("EMISSIVE_MAP")) && !HasVirtualRole(Sub, TEXT("render_to_texture")) ? SlotAt(Sub, 9) : nullptr;
}
/** GlassShared grades and scales both file textures and render targets with the same rule (WP-I1). */
void PaneEmission(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A)
{
    const FObj Picture = PanePicture(Sub);
    const bool bLive = D.Master == ESCMaster::Screen && HasVirtualRole(Sub, TEXT("render_to_texture"));
    if (!Picture && !bLive) return;
    const FSCStarEngine& Game = FSCStarEngine::Get();
    D.Scalars.Add(TEXT("ScreenDBA"), HasToken(Sub, TEXT("DBA_GLOBAL")) ? 1.f : 0.f);
    D.Scalars.Add(TEXT("DBAMinNits"), float(Game.NitsAtEV(Game.DBAMinAdaptedEV)));
    D.Scalars.Add(TEXT("DBAMaxNits"), float(Game.NitsAtEV(Game.DBAMaxAdaptedEV)));
    D.Scalars.Add(TEXT("DBANitsPerUnit"), float(Game.DBAMiddleGrey * Game.SceneUnitNits));
    D.Scalars.Add(TEXT("DBAExposureGrey"), float(Game.MiddleGrey));
    D.Scalars.Add(TEXT("EmissiveContrast"), A.Param(TEXT("EmissiveContrast"), float(Game.MonitorEmissiveContrastDefault)));
    D.Scalars.Add(TEXT("EmissiveSaturation"), A.Param(TEXT("EmissiveSaturation"), float(Game.MonitorEmissiveSaturationDefault)));
    D.Scalars.Add(TEXT("ViewingAngle"), A.Param(TEXT("ViewingAngle"), float(Game.MonitorViewingAngleDefault)));
    D.Scalars.Add(TEXT("ViewAngleMode"), A.Param(TEXT("ViewAngleMode"), float(Game.MonitorViewAngleModeDefault)));
    if (bLive)
    {
        D.bLiveScreen = true;
        Emission(D, Sub, A);
        D.ScreenGlow = D.Scalars.FindRef(TEXT("EmissiveStrength"));
        D.Scalars.Add(TEXT("EmissiveStrength"), 0.f); // FindScreen restores the strength with the image.
        return;
    }

    Tex(D, TEXT("ScreenImage"), Str(Picture, TEXT("export_path")), ESCTextureRole::Color);
    D.Scalars.Add(TEXT("ScreenStaticImage"), 1.f);
    // The file path has no instance glow. MatEmissiveColor.a carries only the material's scalar Glow.
    D.Scalars.Add(TEXT("EmissiveStrength"), float(Game.GlowNits(AuthoredGlow(A))));
    const bool bUV2 = HasToken(Sub, TEXT("EMISSIVE_SECOND_UVS"));
    D.Scalars.Add(TEXT("ScreenImageUV2"), bUV2 ? 1.f : 0.f);
    const float Thickness = A.Param(TEXT("Thickness"), float(Game.GlassThicknessDefault));
    D.Scalars.Add(TEXT("ScreenImageThickness"), Thickness *
        (bUV2 ? A.Param(TEXT("ThicknessUV2Multiplier"), float(Game.GlassThicknessUV2Default)) : 1.f));
    const bool bReflect = HasToken(Sub, TEXT("EMISSIVE_REFLECTION"));
    D.Scalars.Add(TEXT("ScreenImageReflection"), bReflect ? 1.f : 0.f);
    D.Scalars.Add(TEXT("ScreenImageDepth"), A.Param(TEXT("EmissiveDepth"), float(Game.GlassEmissiveDepthDefault)));
    if (D.Master == ESCMaster::Glass)
        D.Scalars.Add(TEXT("ScreenImageOpacity"), A.Param(TEXT("EmissiveOpacity"), float(Game.GlassEmissiveOpacityDefault)));

    // GlassShared multiplies (u, v, 0, 0) by slot 9's matrix, so its translation row has no effect.
    PaneUVTransform(D, Picture, TEXT("ScreenUVTransformX"), TEXT("ScreenUVTransformY"), false);
}
void PaneMaps(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A)
{
    PanePrint(D, Sub, A);
    PaneEmission(D, Sub, A);
    if (D.Textures.Contains(TEXT("DecalSheet")) || D.Textures.Contains(TEXT("ScreenImage")))
        PaneUVTransform(D, SlotAt(Sub, 1), TEXT("PaneUVTransformX"), TEXT("PaneUVTransformY"), true);
}
/** GlassShared samples the tint and height with the same UVs as the pane's normal and gloss. */
void GlassOptics(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A, const FLinearColor& Colour)
{
    const FSCStarEngine& Game = FSCStarEngine::Get();
    D.Scalars.Add(TEXT("GlassTiling"), A.Param(TEXT("GlassTiling"), float(Game.GlassTilingDefault)));
    D.Scalars.Add(TEXT("GlassVStretch"), A.Param(TEXT("GlassVStretch"), float(Game.GlassVStretchDefault)));
    D.Vectors.Add(TEXT("GlassColor"), FLinearColor(Colour.R, Colour.G, Colour.B));
    D.Scalars.Add(TEXT("GlassDensityScale"), float(Game.GlassDensityScale));
    D.Scalars.Add(TEXT("GlassColorFloor"), float(Game.GlassColourFloor));
    D.Scalars.Add(TEXT("GlassVertexHeightBias"), float(Game.GlassVertexHeightBias));
    D.Scalars.Add(TEXT("GlassVertexHeightScale"), float(Game.GlassVertexHeightScale));
    D.Scalars.Add(TEXT("GlassHeightClip"), float(Game.GlassHeightClip));
    const bool bVertexTint = HasToken(Sub, TEXT("PER_VERTEX_TINT"));
    D.Scalars.Add(TEXT("UseVertexTint"), bVertexTint ? 1.f : 0.f);
    D.Scalars.Add(TEXT("UseVertexHeight"), !bVertexTint && HasToken(Sub, TEXT("PER_VERTEX_CURVATURE")) ? 1.f : 0.f);
    auto Map = [&D, &Sub](const TCHAR* Token, int32 Index, const TCHAR* Name, ESCTextureRole Role)
    {
        if (!HasToken(Sub, Token)) return false;
        if (const FObj Slot = SlotAt(Sub, Index))
        {
            Tex(D, Name, Str(Slot, TEXT("export_path")), Role);
            return true;
        }
        D.Warnings.Add(FString::Printf(TEXT("%s %%%s without an exported TexSlot%d: the map is not applied"), *D.Family, Token, Index));
        return false;
    };
    D.Scalars.Add(TEXT("UseHeightMap"), Map(TEXT("HEIGHT_MAP"), 8, TEXT("HeightMap"), ESCTextureRole::Linear) ? 1.f : 0.f);
    D.Scalars.Add(TEXT("UseTintMap"), Map(TEXT("TINT_MAP"), 4, TEXT("TintMap"), ESCTextureRole::Color) ? 1.f : 0.f);
}
/** DisplayScreen with a file or render-to-texture face (WP-I1, M_SC_Screen): the game draws it as an opaque surface whose
 *  emission is the run-time image x the authored glow. Here:
 *    base colour = the authored BackColour (public param; the colour of the unlit panel);
 *    F0 = the material's Specular, with the look's glass reflectance;
 *    gloss = Shininess / 255, or the DDNA when the material has one (SurfaceGloss);
 *    emission = ScreenImage (bound per panel instance from ui_bindings; black = none) x the authored rule (Emission:
 *    EmissiveColor tint, EmissiveStrength = the game's MaterialGlowToLinearGlow of Glow).
 *  The emission follows DisplayScreenPS (WP-I1 fix pass): the image through MonitorEffects_ApplyViewingAngle (authored
 *  EmissiveContrast / EmissiveSaturation / ViewingAngle / ViewAngleMode), x the glow, x %DBA_GLOBAL's
 *  GetGlobalDBAMultiplier_HDR (ScreenDBA and its EV bounds), x GlassShared transmittance.
 *  Not applied: the pixel grid (its map is not exported), interference, dirt, cracks and condensation. */
void Screen(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A)
{
    FLinearColor Back = FLinearColor::Black;
    if (!A.Params.Contains(TEXT("BackColour")) || !ParseRgb(A.Params[TEXT("BackColour")], Back))
        D.Warnings.Add(TEXT("DisplayScreen without BackColour: the unlit face is drawn black"));
    D.Vectors.Add(TEXT("ScreenBackColor"), Back);
    D.Vectors.Add(TEXT("SpecularColor"), *SpecularGloss(Sub, A).Specular);
    if (D.bTwoSided) D.Warnings.Add(TEXT("two-sided DisplayScreen: M_SC_Screen is single-sided"));
    SurfaceGloss(D, Sub, A);
    PaneMaps(D, Sub, A);
    const FLinearColor Diffuse = A.Color(TEXT("Diffuse"), FLinearColor::White);
    if (D.Textures.Contains(TEXT("ScreenImage")))
    {
        GlassOptics(D, Sub, A, Diffuse);
        if (HasToken(Sub, TEXT("NORMAL_MAP")) && !D.Textures.Contains(TEXT("NormalGlossMap")))
            D.Warnings.Add(TEXT("DisplayScreen %NORMAL_MAP without an exported TexSlot2: the map is not applied"));
        if (D.Textures.Contains(TEXT("HeightMap"))) D.Blend = ESCBlend::Masked;
        return;
    }
    // Keep the live panel approximation of GlassShared at normal incidence and unit height.
    const FSCStarEngine& Game = FSCStarEngine::Get();
    auto Transmit = [&Game](float C) { return float(FMath::Exp(-(1.0 / FMath::Max(double(C), Game.GlassColourFloor) - 1.0) * Game.GlassDensityScale)); };
    D.Vectors.Add(TEXT("ScreenTransmittance"), FLinearColor(Transmit(Diffuse.R), Transmit(Diffuse.G), Transmit(Diffuse.B)));
}
bool IsWear(const FObj& Layer) { return Str(Layer, TEXT("name")).StartsWith(TEXT("Wear"), ESearchCase::IgnoreCase); }
/** GlassPBR, the game's glassLib.cfib GlassShared (viewer/verification/WP-U3b.md §14). The glass is a clear dielectric
 *  over what is behind it: base-layer albedo 0, Reflectance = MatSpecColor.rrr, and a transmissive colour that
 *  absorbs along the refracted path through the layer height,
 *    transmittance = exp(-(1 / max(colour, floor) - 1) * densityScale * height / cos(refracted angle)).
 *  colour = Diffuse, moved to the palette's glass entry by GlassTintStrength under %USE_TINT_PALETTE when the
 *  instance carries a palette (LayerAttribs_ApplyGlassTint: paletteIndex != 0), x vertex colour under
 *  %PER_VERTEX_TINT, x the TexSlot4 tint map under %TINT_MAP. height = the vertex blue channel remapped under
 *  %PER_VERTEX_CURVATURE (#elif of %PER_VERTEX_TINT), x the TexSlot8 height map under %HEIGHT_MAP, which also clips
 *  the surface. The glass maps (normal, smoothness, height, tint) are sampled at glassUV = baseUV * GlassTiling,
 *  v *= GlassVStretch. The authored Opacity (MatDifColor.a) is never read. The constants, and the value of a
 *  parameter the material does not set, are the game's (FSCStarEngine); the master evaluates the per-pixel part.
 *  What the export does not carry is reported, not silently dropped. */
void Glass(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A, const FSCPalette* Palette)
{
    const FSCStarEngine& Game = FSCStarEngine::Get();
    SurfaceGloss(D, Sub, A);
    const FLinearColor Specular = *SpecularGloss(Sub, A).Specular;
    D.Vectors.Add(TEXT("SpecularColor"), FLinearColor(Specular.R, Specular.R, Specular.R));
    // How far behind the glass its background is taken to be, in metres: the limit of the look's bend (GLASS_REFRACTION_OFFSET).
    D.Scalars.Add(TEXT("GlassRefractionDistance"), A.Param(TEXT("RefractionDist"), float(Game.GlassRefractionDistDefault)));
    FLinearColor Colour = A.Color(TEXT("Diffuse"), FLinearColor::White);
    if (HasToken(Sub, TEXT("USE_TINT_PALETTE")))
    {
        bool bPalette;
        const FLinearColor Entry = PaletteTint(Palette, Str(Child(Child(Sub, TEXT("palette_routing")), TEXT("material_channel")), TEXT("name")), bPalette);
        if (bPalette) Colour = FMath::Lerp(Colour, Entry, A.Param(TEXT("GlassTintStrength"), float(Game.GlassTintStrengthDefault)));
    }
    GlassOptics(D, Sub, A, Colour);
    // The film exists only under %THIN_FILM (ApplyIridescenceIsotropic); without it the Fresnel is the plain dielectric
    // lerp(Reflectance, 1, Schlick), so the master bypasses UE's thin-film node (not an identity at zero thickness).
    const bool bThinFilm = HasToken(Sub, TEXT("THIN_FILM"));
    D.Scalars.Add(TEXT("UseThinFilm"), bThinFilm ? 1.f : 0.f);
    PaneMaps(D, Sub, A);
    if (HasToken(Sub, TEXT("EMISSIVE_MAP")) && !D.Textures.Contains(TEXT("ScreenImage")))
        D.Warnings.Add(TEXT("GlassPBR %EMISSIVE_MAP without a file in TexSlot9: the pane does not glow"));
    D.Scalars.Add(TEXT("ThinFilmThickness"), bThinFilm ? A.Param(TEXT("ThinFilmThickness"), float(Game.GlassThinFilmThicknessDefault)) : 0.f);
}
/** Material-level maps applied over the blended layers (game HardSurface.cfx / LayerBlend_V2.cfx):
 *  - macro normal + gloss: TexSlot3 ddna, compiled in by %MACRO_NORMAL_MAP (HardSurface, at baseTC x MacroTiling)
 *    or %NORMAL_MAP (LayerBlend, untiled); LayerAttribs_AddMacroSurface = detail-normal blend, smoothness x gloss;
 *  - HardSurface %MACRO_AO_MAP: TexSlot1, single channel, same UVs;
 *  - LayerBlend TexSlot13: R hue shift, G AO, B luminance shift, sampled unconditionally at baseTC;
 *  - LayerBlend TexSlot11 WearMap (R = wear / curvature), sampled unconditionally at baseTC: the dirt blend map, and
 *    %WEAR_DIRT_AO_VERTEX: vertex colour R = wear (CalculateVertexDirt), B = AO (WP-U2b). */
void MacroSurface(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A)
{
    const bool bHard = D.Master == ESCMaster::HardSurface;
    FObj Normal = HasToken(Sub, bHard ? TEXT("MACRO_NORMAL_MAP") : TEXT("NORMAL_MAP")) ? SlotAt(Sub, 3) : nullptr;
    if (Normal && Str(Normal, TEXT("role")) != TEXT("normal_gloss")) Normal = nullptr;
    const FString Rough = DerivedSmoothness(Sub, Normal);
    if (Normal) Tex(D, TEXT("MacroNormalMap"), Str(Normal, TEXT("export_path")), ESCTextureRole::Normal);
    Tex(D, TEXT("MacroSmoothnessMap"), Rough, SmoothnessRole(Rough));
    D.Scalars.Add(TEXT("UseMacroGloss"), Rough.IsEmpty() ? 0.f : 1.f);
    D.Scalars.Add(TEXT("MacroTiling"), bHard ? A.Param(TEXT("MacroTiling"), 1.f) : 1.f);
    if (bHard)
    {
        if (HasToken(Sub, TEXT("MACRO_AO_MAP"))) if (const FObj AO = SlotAt(Sub, 1)) Tex(D, TEXT("MacroAOMap"), Str(AO, TEXT("export_path")), ESCTextureRole::Linear);
        if (HasToken(Sub, TEXT("USE_UV2_FOR_MACRO_MAPS")) && (D.Textures.Contains(TEXT("MacroNormalMap")) || D.Textures.Contains(TEXT("MacroAOMap"))))
            D.Warnings.Add(TEXT("%USE_UV2_FOR_MACRO_MAPS is not supported by the masters; macro maps use the first UV set"));
    }
    else
    {
        const FObj Hal = SlotAt(Sub, 13);
        if (Hal && Str(Hal, TEXT("role")) == TEXT("hal_control")) Tex(D, TEXT("HalMap"), Str(Hal, TEXT("export_path")), ESCTextureRole::Linear);
        D.Scalars.Add(TEXT("UseHalMap"), D.Textures.Contains(TEXT("HalMap")) ? 1.f : 0.f);
        if (D.Textures.Contains(TEXT("HalMap"))) Tex(D, TEXT("HueLUT"), FSCStarEngine::Get().HueLUT, ESCTextureRole::Lookup);
        const FObj Wear = SlotAt(Sub, 11);
        if (Wear && Str(Wear, TEXT("role")) == TEXT("wear_mask")) Tex(D, TEXT("WearMap"), Str(Wear, TEXT("export_path")), ESCTextureRole::Linear);
        D.Scalars.Add(TEXT("UseWearDirtAOVertex"), HasToken(Sub, TEXT("WEAR_DIRT_AO_VERTEX")) ? 1.f : 0.f);
        // GetAlphaBlendDetailMaps: the engine detail map (G = dirt detail) at baseUV x detailScale, at shader quality
        // above low (the viewer's Epic level); AddBlendAlphaDetails then shapes the dirt alpha.
        const FSCStarEngine& Game = FSCStarEngine::Get();
        Tex(D, TEXT("DirtDetailMap"), Game.WearDirtFrostDetailMap, ESCTextureRole::Linear);
        D.Scalars.Add(TEXT("DirtDetailScale"), float(Game.DirtDetailScale));
        D.Scalars.Add(TEXT("UseDirtDetail"), 1.f);
        if (A.Param(TEXT("RotateLayerUVs"), 0.f) != 0.f)
            D.Warnings.Add(TEXT("RotateLayerUVs is not supported by the masters; layer UVs are not rotated"));
    }
}
/** Game layer tint modes (Layer.cfx `TintMode` UIEnum), authored on the layer .mtl; the shader default is 0. */
enum class ESCTintMode { DiffuseAndSpecular = 0, DiffuseOnly = 1, SpecularOnly = 2 };
/** One manifest layer as `<P>*` parameters: maps, tint, F0, tiling, gloss.
 *  Tints follow the game's paletteLib.cfi LayerAttribs_ApplyTintsAndPalette (HardSurface Primary / Wear and every
 *  LayerBlend_V2 layer). Without a palette entry (no palette, or the layer names no channel):
 *    albedo x layer diffuse, F0 = layer specular, gloss x layer gloss.
 *  With one (ApplyPaletteParams):
 *    albedo x layer diffuse, and x the entry's diffuse tint when the layer tints diffuse;
 *    F0 = the entry's specular tint when the layer tints specular (it takes the place of the layer specular),
 *         else the layer specular;
 *    gloss x layer gloss x the entry's gloss, always.
 *  Which of the two a layer tints is its TintMode. The engine packs that into the tint index bits the shader
 *  tests (0x4 diffuse, 0x8 specular); the packing code is not in the shader cache, so the mapping from the enum
 *  (0 both, 1 diffuse only, 2 specular only) is taken from the enum's names.
 *  A palette that lacks the entry's specular / gloss keeps the layer's own value, with a warning.
 *
 *  The layer's spec map (its TexSlot6) scales F0. A shader that samples it (HardSurface %USE_SPECULAR_MAPS:
 *  LayerAttribs_ReadSpecular, declared per layer as `UseLayerSpecMap`) gets it as `<P>SpecularMap`. One that does
 *  not (HardSurface without the token; LayerBlend_V2, which has no layer spec sampler at all) gets the map's mean
 *  colour times F0 instead (FSCMaterialDesc::VectorMeans). That fold is inferred, not read from the shader cache:
 *  layers authored for a spec map carry Specular = 1,1,1 and keep their real F0 in the map, the same layer .mtl is
 *  used under both kinds of shader, and the engine tells its layer packing which kind it is (UseLayerSpecMap);
 *  taking Specular as authored would turn every such layer into a mirror. See viewer/verification/WP-U2.md. */
void Layer(FSCMaterialDesc& D, const FObj& L, const FString& P, const FSCPalette* Palette, bool bSamplesSpecMap)
{
    const FObj Snap = Child(L, TEXT("layer_snapshot"));
    const FString ChannelName = Str(Child(L, TEXT("palette_channel")), TEXT("name"));
    bool bPalette;
    const FLinearColor Channel = PaletteTint(Palette, ChannelName, bPalette);
    const ESCTintMode Mode = ESCTintMode(FCString::Atoi(*LayerParams(L).FindRef(TEXT("TintMode"))));
    const bool bTintDiffuse = bPalette && Mode != ESCTintMode::SpecularOnly, bTintSpecular = bPalette && Mode != ESCTintMode::DiffuseOnly;
    const FPaletteFinish Finish = bPalette ? PaletteFinish(Palette, ChannelName) : FPaletteFinish();
    if (bTintSpecular && !Finish.Specular.IsSet())
        D.Warnings.Add(FString::Printf(TEXT("palette %s has no specular tint: layer %s keeps its own specular"), *ChannelName, *Str(L, TEXT("name"))));
    if (bPalette && !Finish.Gloss.IsSet())
        D.Warnings.Add(FString::Printf(TEXT("palette %s has no gloss: layer %s gloss is not scaled"), *ChannelName, *Str(L, TEXT("name"))));
    FLinearColor Tint = Rgb(Snap, TEXT("diffuse"), FLinearColor::White) * Rgb(L, TEXT("tint_color"), FLinearColor::White);
    if (bTintDiffuse) Tint *= Channel;
    const FString Rough = Str(L, TEXT("roughness_export_path")); // the layer's DDNA smoothness (DDS) or its PNG fallback
    const TOptional<float> Shine = Snap ? float(Num(Snap, TEXT("shininess"), 0.)) : TOptional<float>();
    Tex(D, *(P + TEXT("DiffuseMap")), Str(L, TEXT("diffuse_export_path")), ESCTextureRole::Color);
    Tex(D, *(P + TEXT("NormalGlossMap")), Str(L, TEXT("normal_export_path")), ESCTextureRole::Normal);
    Tex(D, *(P + TEXT("SmoothnessMap")), Rough, SmoothnessRole(Rough));
    D.Vectors.Add(*(P + TEXT("Tint")), Tint);
    if (bTintSpecular && Finish.Specular.IsSet()) D.Vectors.Add(*(P + TEXT("Specular")), *Finish.Specular);
    else if (Snap && Snap->HasField(TEXT("specular"))) D.Vectors.Add(*(P + TEXT("Specular")), Rgb(Snap, TEXT("specular"), FLinearColor::Black));
    D.Scalars.Add(*(P + TEXT("Tiling")), float(Num(L, TEXT("uv_tiling"), 1.0)));
    Gloss(D, P, Shine, float(Num(L, TEXT("gloss_mult"), 1.0)) * Finish.Gloss.Get(1.f), !Rough.IsEmpty());
    if (const FObj Spec = SlotAt(L, 6))
    {
        const FSCTextureKey Key{Str(Spec, TEXT("export_path")), ESCTextureRole::Color};
        if (bSamplesSpecMap) D.Textures.Add(*(P + TEXT("SpecularMap")), Key);
        else if (D.Vectors.Contains(*(P + TEXT("Specular")))) D.VectorMeans.Add(*(P + TEXT("Specular")), Key);
        else D.Warnings.Add(FString::Printf(TEXT("layer %s has a spec map but no specular colour: the map is not used"), *Str(L, TEXT("name"))));
    }
}
/** Base layers of a HardSurface / LayerBlend_V2 manifest. Wear layers are not base layers: LayerBlend wear is a
 *  runtime per-instance amount (zero on a pristine item); HardSurface static wear is described by StaticWear. */
int32 Layers(FSCMaterialDesc& D, const FObj& Sub, const FSCPalette* Palette, int32 Max, bool bSamplesSpecMaps)
{
    int32 Count = 0;
    for (const auto& V : Arr(Sub, TEXT("layer_manifest")))
    {
        const FObj L = V->Type == EJson::Object ? V->AsObject() : nullptr;
        if (!L || IsWear(L) || Count == Max) continue;
        Layer(D, L, FString::Printf(TEXT("Layer%d"), Count++), Palette, bSamplesSpecMaps);
    }
    // Unused blend slots repeat the last base layer so any mask channel resolves to authored data.
    for (int32 I = Count; I > 0 && I < Max; ++I)
    {
        const FString From = FString::Printf(TEXT("Layer%d"), Count - 1), To = FString::Printf(TEXT("Layer%d"), I);
        CopyPrefix(D.Scalars, From, To); CopyPrefix(D.Vectors, From, To); CopyPrefix(D.Textures, From, To);
        CopyPrefix(D.VectorMeans, From, To);
    }
    return Count;
}
/** Whether a part bends in the wind (WP-W6 S4: these tokens also make its mesh a plant, with the vertex channels of one). */
bool BendsInWind(const FObj& Sub)
{
    return HasToken(Sub, TEXT("WIND_BENDING_VEGETATION")) || HasToken(Sub, TEXT("WIND_BENDING_MAIN")) || HasToken(Sub, TEXT("ORGANIC_WIND_BENDING"));
}
/** The game's wind parameters, under the game's names. A part without a wind token stands still. */
void Wind(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A)
{
    const TPair<const TCHAR*, float> Names[] = {{TEXT("Wind_AssetFlexibiliy"), 1.f}, {TEXT("Wind_AssetScale"), 5.f}, {TEXT("Wind_AssetScale2"), 2.5f},
        {TEXT("Wind_AssetInertia"), 0.f}, {TEXT("Wind_PivotRotationInfluence"), 1.f}, {TEXT("Wind_AssetNoiseFreq"), 1.f},
        {TEXT("Wind_AssetNoiseIntensity"), 1.f}, {TEXT("Wind_DetailWindResponse"), 0.f}};
    for (const auto& [Name, Default] : Names) D.Scalars.Add(Name, A.Param(Name, Default));
    // Illum bends in two passes, each with a token of its own; the other families' one token has both.
    const bool bBends = BendsInWind(Sub);
    const bool bFlutters = HasToken(Sub, TEXT("WIND_BENDING_MAIN")) ? HasToken(Sub, TEXT("WIND_BENDING_DETAIL")) : bBends;
    if (!bBends) D.Scalars.Add(TEXT("Wind_AssetFlexibiliy"), 0.f);
    if (!bFlutters) D.Scalars.Add(TEXT("Wind_AssetNoiseIntensity"), 0.f);
}
/** M_SC_Vegetation: the family Vegetation, and with Family false a part of another one that bends in the wind, which has
 *  neither colour table nor transmission. Slots by the game's Vegetation.cfx. */
void Plant(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A, const FSCPalette* Palette, bool bFamily)
{
    Direct(D, Sub, A, Palette);
    Wind(D, Sub, A);
    // The master has neither a map of the reflectance nor one of the emission: the first one's mean goes into the colour.
    if (const FSCTextureKey* Spec = D.Textures.Find(TEXT("SpecularMap")))
    {
        if (D.Vectors.Contains(TEXT("SpecularColor"))) D.VectorMeans.Add(TEXT("SpecularColor"), FSCTextureKey(*Spec));
        D.Textures.Remove(TEXT("SpecularMap"));
    }
    D.Scalars.Remove(TEXT("UseEmissiveMap"));
    if (D.Textures.Remove(TEXT("EmissiveMap"))) D.Warnings.Add(TEXT("a plant's emittance map is not drawn"));
    if (!bFamily)
    {
        // Illum's %VERTCOLORS under wind: colour x vertex alpha, which is the plant's ambient occlusion.
        D.Scalars.Add(TEXT("ApplyVertexAO"), HasToken(Sub, TEXT("VERTCOLORS")) ? 1.f : 0.f);
        return;
    }
    const FObj Table = SlotAt(Sub, 1), Index = SlotAt(Sub, 3);
    const bool bTable = !HasToken(Sub, TEXT("DISABLE_SEASON")) && Str(Table, TEXT("role")) == TEXT("color_lookup");
    if (bTable && !Index) D.Warnings.Add(TEXT("a colour table without its index map: the first row is used"));
    D.Scalars.Add(TEXT("UseColorLookup"), bTable ? 1.f : 0.f);
    if (bTable) Tex(D, TEXT("ColorIndexMap"), Str(Index, TEXT("export_path")), ESCTextureRole::Linear);
    if (const FObj Detail = HasToken(Sub, TEXT("DETAIL_MAPPING")) ? SlotAt(Sub, 5) : nullptr)
    {
        Tex(D, TEXT("DetailMap"), Str(Detail, TEXT("export_path")), ESCTextureRole::Linear);
        D.Scalars.Add(TEXT("DetailTilingMultiplier"), A.Param(TEXT("DetailTilingMultiplier"), 10.f));
        for (const TCHAR* Name : {TEXT("DetailBumpScale"), TEXT("DetailDiffuseScale"), TEXT("DetailGlossScale")}) D.Scalars.Add(Name, A.Param(Name, 0.5f));
    }
    // TexSlot6: R = how much light comes through, G = the glow under %ENABLE_GLOW, without which the family has none.
    if (const FObj Mask = SlotAt(Sub, 6)) Tex(D, TEXT("SubsurfaceMap"), Str(Mask, TEXT("export_path")), ESCTextureRole::Linear);
    const bool bMask = D.Textures.Contains(TEXT("SubsurfaceMap"));
    D.Scalars.Add(TEXT("UseTransmission"), bMask ? 1.f : 0.f);
    FLinearColor Through = FLinearColor::White; // grass (%USE_KAJIYA_KAY) names none
    if (A.Params.Contains(TEXT("TransmittanceColorMultiplier"))) ParseRgb(A.Params[TEXT("TransmittanceColorMultiplier")], Through);
    D.Vectors.Add(TEXT("TransmittanceColorMultiplier"), Through);
    D.Scalars.Add(TEXT("UseGlowMask"), bMask ? 1.f : 0.f);
    if (!HasToken(Sub, TEXT("ENABLE_GLOW"))) D.Scalars.Add(TEXT("EmissiveStrength"), 0.f);
    for (const TCHAR* Name : {TEXT("ApplyVertexAO"), TEXT("VertexAOFadeInDistance"), TEXT("FlipBackfaceNormals")}) D.Scalars.Add(Name, A.Param(Name, 0.f));
}
/** M_SC_Organic: bark and rocks, up to four height-blended layers under a normal and an overlay of the whole body. Slots by
 *  the game's Organic.cfx. Not drawn: what the ground lays on slopes, mining palettes, light through a layer. False: no layers. */
bool Organic(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A, const FSCPalette* Palette)
{
    const bool bPlanet = HasToken(Sub, TEXT("PLANET_DRIVEN_SHADING"));
    FLinearColor Used(0, 0, 0, 0), Bias(0, 0, 0, 0), Scale(1, 1, 1, 1), Falloff(0, 0, 0, 0);
    int32 Count = 0;
    for (const auto& V : Arr(Sub, TEXT("layer_manifest")))
    {
        const FObj L = V->Type == EJson::Object ? V->AsObject() : nullptr;
        if (!L || IsWear(L)) continue;
        // The fourth layer of a planet-driven surface is the ground's own colour, the lowest of all (not drawn).
        if (Count == (bPlanet ? 3 : 4)) { D.Warnings.Add(TEXT("more layers than the shader has; the rest is left out")); break; }
        const int32 I = Count++;
        const FString P = FString::Printf(TEXT("Layer%d"), Count);
        Layer(D, L, P, Palette, false);
        const TMap<FString, FString> Params = LayerParams(L);
        const auto Param = [&Params](const TCHAR* Name, float Default) { const FString* S = Params.Find(Name); return S ? FCString::Atof(**S) : Default; };
        if (const FObj Height = SlotAt(L, 3)) Tex(D, *(P + TEXT("HeightMap")), Str(Height, TEXT("export_path")), ESCTextureRole::Linear);
        Used.Component(I) = 1.f;
        Bias.Component(I) = float(Num(L, TEXT("height_bias"), 0.));
        Scale.Component(I) = float(Num(L, TEXT("height_scale"), 1.));
        Falloff.Component(I) = Param(TEXT("WearDirtBlendFalloff"), 0.f);
        if (const FObj Detail = HasToken(Sub, TEXT("USE_DETAIL_MAPS")) ? SlotAt(L, 7) : nullptr)
        {
            Tex(D, *(P + TEXT("DetailMap")), Str(Detail, TEXT("export_path")), ESCTextureRole::Linear);
            for (const TCHAR* Name : {TEXT("DetailTiling"), TEXT("DetailBump"), TEXT("DetailDiffuse"), TEXT("DetailGloss")})
                D.Scalars.Add(*(P + Name), Param(Name, 1.f));
        }
        for (const TCHAR* Name : {TEXT("_TerrainBlendAmount"), TEXT("_UseGroundLUT")}) D.Scalars.Add(*(P + Name), A.Param(*(P + Name), 0.f));
        if (HasToken(Sub, TEXT("TRANSMITTANCE_LIGHTING")) && A.Param(*(P + TEXT("_UseTransmittance")), 0.f) != 0.f)
            D.Warnings.Add(P + TEXT(": light through a layer is not drawn"));
    }
    if (!Count) return false;
    D.Vectors.Add(TEXT("LayersUsed"), Used); D.Vectors.Add(TEXT("LayerHeightBias"), Bias);
    D.Vectors.Add(TEXT("LayerHeightScale"), Scale); D.Vectors.Add(TEXT("LayerFalloff"), Falloff);
    D.Scalars.Add(TEXT("PlanetDriven"), bPlanet ? 1.f : 0.f);
    D.Scalars.Add(TEXT("UseHeightBlend"), HasToken(Sub, TEXT("HEIGHT_BLEND")) ? 1.f : 0.f);
    D.Scalars.Add(TEXT("HeightBlendMode"), A.Param(TEXT("HeightBlendMode"), 1.f));
    for (const TCHAR* Name : {TEXT("VertexColorHeightBlend"), TEXT("WorldSpaceLayerTiling")}) D.Scalars.Add(Name, A.Param(Name, 0.f));
    D.Scalars.Add(TEXT("MacroTiling"), A.Param(TEXT("MacroTiling"), 1.f));
    if (const FObj Mask = SlotAt(Sub, 1)) Tex(D, TEXT("BlendMaskMap"), Str(Mask, TEXT("export_path")), ESCTextureRole::Linear);
    D.Scalars.Add(TEXT("UseBlendMask"), D.Textures.Contains(TEXT("BlendMaskMap")) ? 1.f : 0.f);
    const FObj Normal = HasToken(Sub, TEXT("MACRO_NORMAL_MAP")) ? SlotAt(Sub, 2) : nullptr;
    const FString Rough = DerivedSmoothness(Sub, Normal);
    if (Normal) Tex(D, TEXT("MacroNormalMap"), Str(Normal, TEXT("export_path")), ESCTextureRole::Normal);
    Tex(D, TEXT("MacroSmoothnessMap"), Rough, SmoothnessRole(Rough));
    D.Scalars.Add(TEXT("UseMacroGloss"), Rough.IsEmpty() ? 0.f : 1.f);
    if (const FObj Overlay = bPlanet ? SlotAt(Sub, 11) : nullptr) Tex(D, TEXT("MacroOverlayMap"), Str(Overlay, TEXT("export_path")), ESCTextureRole::Color);
    D.Scalars.Add(TEXT("UseMacroOverlay"), D.Textures.Contains(TEXT("MacroOverlayMap")) ? 1.f : 0.f);
    if (HasToken(Sub, TEXT("LAYERS_AS_DETAIL"))) D.Warnings.Add(TEXT("%LAYERS_AS_DETAIL: the whole body's picture is not drawn"));
    if (D.Master == ESCMaster::OrganicWind) Wind(D, Sub, A);
    return true;
}
/** Game shading models of a layer .mtl (layerLibConstants.cfi SHADING_*), authored as the `ShadingModel` param. */
enum class ESCLayerShading { Standard = 0, ClearCoat = 1, Paint = 2, ClearCoatPaint = 3, Cloth = 4, RetroReflective = 5 };
/** HardSurface vertex data and static wear (game HardSurface.cfx GetLayerAttribs, CalcAlphas_BlendBased,
 *  BlendLayers_BranchGradWear; the blend itself is in M_SC_HardSurface, see create_materials.py):
 *  - %VERTCOLORS: vertex colour G = glow mask, B = AO, A = wear (UseVertexColors);
 *  - wear amount = WearBlendBase - vertex wear, shaped by the Primary layer's blend map (its TexSlot8, sampled
 *    with the Primary tiling) and WearDirtBlendFalloff; the Primary layer's ShadingModel selects the paint /
 *    cloth remap and the paint primer;
 *  - %WEAR_LAYER: the worn surface is the manifest's Wear layer (BlendLayers_SeparatePrimaryAndWear); otherwise
 *    it is the Primary layer's textures with the layer's wear tints instead of its own
 *    (BlendLayers_TintedPrimaryWear + LayerAttribs_ApplyWearTints): albedo x wear diffuse, F0 = wear specular,
 *    gloss x wear gloss. The engine packs those three per layer; taking them as the layer .mtl's
 *    WearDiffuseColor / WearSpecularColor / WearGlossiness times the submaterial's per-layer WearTint / WearGloss
 *    is inferred from the names (the packing code is not in the shader cache);
 *  - %USE_SPECULAR_MAPS: each layer's TexSlot6 multiplies its F0 (LayerAttribs_ReadSpecular). Without the token
 *    the read is not compiled in and the map's mean colour scales F0 instead (see Layer). The tinted wear
 *    surface is the Primary layer's textures, so it takes the Primary spec map either way.
 *  A missing input leaves static wear off with a warning rather than guessing a shader default. */
void StaticWear(FSCMaterialDesc& D, const FObj& Sub, const FAuthored& A, const FSCPalette* Palette)
{
    FObj Primary, Wear;
    for (const auto& V : Arr(Sub, TEXT("layer_manifest")))
    {
        const FObj L = V->Type == EJson::Object ? V->AsObject() : nullptr;
        if (L && IsWear(L)) { if (!Wear) Wear = L; }
        else if (L && !Primary) Primary = L;
    }
    const TMap<FString, FString> P = LayerParams(Primary);
    D.Scalars.Add(TEXT("UseVertexColors"), HasToken(Sub, TEXT("VERTCOLORS")) ? 1.f : 0.f);

    const float Base = A.Param(TEXT("WearBlendBase"), 0.f);
    const FObj Blend = SlotAt(Primary, 8);
    const bool bSeparate = HasToken(Sub, TEXT("WEAR_LAYER"));
    FLinearColor WearDiffuse = FLinearColor::White, WearSpecular = FLinearColor::White;
    FString Missing;
    if (!Blend) Missing = TEXT("the Primary layer has no blend map (TexSlot8)");
    else if (!P.Contains(TEXT("WearDirtBlendFalloff"))) Missing = TEXT("the Primary layer has no WearDirtBlendFalloff");
    else if (bSeparate && !Wear) Missing = TEXT("%WEAR_LAYER without a Wear layer in the manifest");
    else if (!bSeparate && !(P.Contains(TEXT("WearGlossiness")) && ParseRgb(P.FindRef(TEXT("WearDiffuseColor")), WearDiffuse)
        && ParseRgb(P.FindRef(TEXT("WearSpecularColor")), WearSpecular))) Missing = TEXT("the Primary layer has no wear tints");
    const bool bWear = Base > 0.f && Missing.IsEmpty();
    if (Base > 0.f && !bWear) D.Warnings.Add(FString::Printf(TEXT("WearBlendBase %.3f is not drawn: %s"), Base, *Missing));
    D.Scalars.Add(TEXT("WearBlendBase"), bWear ? Base : 0.f);
    if (!bWear) return;

    Tex(D, TEXT("WearBlendMap"), Str(Blend, TEXT("export_path")), ESCTextureRole::Linear);
    D.Scalars.Add(TEXT("WearFalloff"), FCString::Atof(*P[TEXT("WearDirtBlendFalloff")]));
    const ESCLayerShading Shading = ESCLayerShading(FCString::Atoi(*P.FindRef(TEXT("ShadingModel"))));
    const bool bPaint = Shading == ESCLayerShading::Paint || Shading == ESCLayerShading::ClearCoatPaint;
    const bool bCloth = Shading == ESCLayerShading::Cloth;
    D.Scalars.Add(TEXT("WearPaint"), bPaint ? 1.f : 0.f);
    D.Scalars.Add(TEXT("WearCloth"), bCloth ? 1.f : 0.f);
    if (bPaint || bCloth) Tex(D, TEXT("HueLUT"), FSCStarEngine::Get().HueLUT, ESCTextureRole::Lookup);
    if (Shading == ESCLayerShading::RetroReflective) D.Warnings.Add(TEXT("retroreflective layer shading is not supported by the masters"));
    if (bSeparate)
    {
        Layer(D, Wear, TEXT("Wear"), Palette, HasToken(Sub, TEXT("USE_SPECULAR_MAPS")));
    }
    else
    {
        const float WearGloss = FMath::Clamp(FCString::Atof(*P[TEXT("WearGlossiness")]) * float(Num(Primary, TEXT("wear_gloss"), 1.0)), 0.f, 1.f);
        CopyPrefix(D.Textures, TEXT("Layer0"), TEXT("Wear")); // the Primary diffuse, normal, gloss and spec maps
        D.Vectors.Add(TEXT("WearTint"), WearDiffuse * Rgb(Primary, TEXT("wear_tint"), FLinearColor::White));
        D.Vectors.Add(TEXT("WearSpecular"), WearSpecular);
        if (const FSCTextureKey* Mean = D.VectorMeans.Find(TEXT("Layer0Specular"))) D.VectorMeans.Add(TEXT("WearSpecular"), FSCTextureKey(*Mean));
        D.Scalars.Add(TEXT("WearTiling"), D.Scalars.FindRef(TEXT("Layer0Tiling")));
        D.Scalars.Add(TEXT("WearUseSmoothnessMap"), D.Scalars.FindRef(TEXT("Layer0UseSmoothnessMap")));
        D.Scalars.Add(TEXT("WearGlossMult"), WearGloss);
        D.Scalars.Add(TEXT("WearSmoothness"), WearGloss);
    }
}
}

FSCMaterialDesc FSCMaterialBuilder::Describe(const FSCSubmaterial& In, const FSCPalette* Palette, bool bUseV2Objects)
{
    FSCMaterialDesc D; D.Name = In.Name; D.Family = In.ShaderFamily;
    const FObj Sub = Parse(In.Json);
    D.bV2 = bUseV2Objects && Sub && Child(Sub, TEXT("emissive")) && Child(Sub, TEXT("alpha_config"));
    const FAuthored A = Authored(Sub);
    D.Shader = A.Attr.FindRef(TEXT("Shader"));
    const FString& F = D.Family;
    if (F == TEXT("Illum")) D.Master = ESCMaster::Illum;
    else if (F == TEXT("HardSurface")) D.Master = ESCMaster::HardSurface;
    else if (F == TEXT("LayerBlend_V2") || F == TEXT("Layer")) D.Master = ESCMaster::Layered;
    else if (F == TEXT("Vegetation")) D.Master = ESCMaster::Vegetation;
    else if (F == TEXT("Organic")) D.Master = HasToken(Sub, TEXT("ORGANIC_WIND_BENDING")) ? ESCMaster::OrganicWind : ESCMaster::Organic;
    else if (F == TEXT("GlassPBR")) D.Master = ESCMaster::Glass;
    else if (F == TEXT("MeshDecal")) D.Master = ESCMaster::MeshDecal;
    // WP-I1: the display face of a panel or MFD, whose image the game renders at run time into the virtual
    // $RenderToTexture slot, is an opaque deferred surface (alpha_config opacity 1): dark glass, lit by the bound image.
    // A UIPlane with that slot is not one, monitor effects or not: it adds or blends its image over what is behind it
    // (a HUD pane, an engineering screen), so without an image it covers nothing.
    else if (F == TEXT("DisplayScreen") && (HasVirtualRole(Sub, TEXT("render_to_texture")) || PanePicture(Sub) || PaneSheet(Sub)))
        D.Master = ESCMaster::Screen;
    else if (F == TEXT("DisplayScreen") || F == TEXT("UIPlane") || F == TEXT("Monitor") || F == TEXT("UIMesh")
        || F == TEXT("Hologram") || F == TEXT("HologramCIG") || F == TEXT("Shield_Holo")) D.Master = ESCMaster::EmissiveUnlit;
    // Character families (WP-P2 round 2): plain lit mapping of their textures through the Illum master, no
    // subsurface / DNA / wrinkle work. HumanSkin_V2 and Eye: base colour, DDNA normal, spec map, authored F0.
    // HairPBR: card coverage from the `opacity` slot (masked), colour from the authored melanin parameters.
    else if (F == TEXT("HumanSkin_V2") || F == TEXT("Eye") || F == TEXT("HairPBR")) D.Master = ESCMaster::Illum;
    // Ping.cfx, the game's ping / shield surface (hangar force fields): the exporter has no family for it, so it is
    // named by its shader. M_SC_Ping: additive unlit glow (see Ping() above).
    else if (D.Shader == TEXT("Ping")) D.Master = ESCMaster::Ping;
    else if (F != TEXT("NoDraw"))
        D.Warnings.Add(FString::Printf(TEXT("Unknown shader family '%s' (shader '%s'); using M_SC_Fallback"), *F, *D.Shader));
    // The layers that the game blends over the eyeball (the wet film, the shade of the lids, the corner of the eye) are left
    // out: drawn solid they would hide the eye.
    const bool bEyeLayer = F == TEXT("Eye") && (HasToken(Sub, TEXT("EYE_SPECULAR_OVERLAY")) || HasToken(Sub, TEXT("EYE_AO_OVERLAY")) || HasToken(Sub, TEXT("EYE_CARUNCLE_BLEND_OVERLAY")));
    D.bHidden = F == TEXT("NoDraw") || bEyeLayer || Str(Child(Sub, TEXT("activation_state")), TEXT("state")) == TEXT("inactive");

    // mtl.rs alpha_config: NoDraw/decal -> blend; AlphaTest -> mask; Opacity < 1 -> blend. CryEngine's
    // MTL_FLAG_REQUIRE_FORWARD_RENDERING (0x8000) marks glow cards over the hull: their diffuse alpha is masked
    // coverage (they stay opaque-pass Nanite surfaces, so their emission feeds Lumen).
    // On glass and screens %DECAL is a sheet on the pane (GlassShared), not a decal surface.
    const bool bIllumBlend = F == TEXT("Illum") && HasToken(Sub, TEXT("BLENDLAYER"));
    const bool bDecal = F == TEXT("MeshDecal") || (!bIllumBlend && HasToken(Sub, TEXT("DECAL")) && F != TEXT("GlassPBR") && F != TEXT("DisplayScreen"));
    // v2 `alpha_config` {alpha_test, opacity, two_sided, forward_rendering} when present; v1: authored attributes.
    const FObj AC = D.bV2 ? Child(Sub, TEXT("alpha_config")) : nullptr;
    // A material without an authored Opacity has the engine's, 0, which counts only where its pass blends by it
    // (`pass_opacity`): an Illum one is hidden, a DisplayScreen or MeshDecal one is drawn.
    const TCHAR* OpacityKey = A.Attr.Contains(TEXT("Opacity")) ? TEXT("opacity") : TEXT("pass_opacity");
    const float Opacity = AC ? float(Num(AC, OpacityKey, 1.0)) : A.Float(TEXT("Opacity"), 1.f);
    const float AlphaTest = AC ? float(Num(AC, TEXT("alpha_test"), 0.0)) : A.Float(TEXT("AlphaTest"), 0.f);
    bool bForward = IsForward(A);
    if (AC) AC->TryGetBoolField(TEXT("forward_rendering"), bForward);
    D.bForward = bForward;
    // Hair cards have an opacity map; a hair cap's coverage is its colour map's alpha.
    const bool bHair = F == TEXT("HairPBR") && (Slot(Sub, TEXT("opacity")) || Slot(Sub, TEXT("base_color")));
    if (bDecal || In.bBlended || (Opacity < 1.f && AlphaTest <= 0.f)) D.Blend = ESCBlend::Translucent;
    else if (AlphaTest > 0.f || bForward || bHair) D.Blend = ESCBlend::Masked;
    // Cutoff: authored AlphaTest; a forward card without one uses UE's default opacity-mask clip value.
    const float Cutoff = AlphaTest > 0.f ? AlphaTest : GetDefault<UMaterial>()->OpacityMaskClipValue;
    D.bTwoSided = bDecal; // v1: mtl.rs is_double_sided
    if (AC) AC->TryGetBoolField(TEXT("two_sided"), D.bTwoSided); // v2: authored MtlFlags two-sided
    if (D.Master == ESCMaster::Glass || D.Master == ESCMaster::EmissiveUnlit || D.Master == ESCMaster::Ping) D.Blend = ESCBlend::Translucent;
    if (bIllumBlend) D.Master = ESCMaster::IllumBlend;
    if (D.Master == ESCMaster::Organic || D.Master == ESCMaster::OrganicWind) D.Blend = ESCBlend::Opaque; // the family writes full coverage
    // Solid parts of the other families that bend in the wind are plants too. Those that are built of layers keep them and stand still.
    else if (D.Master == ESCMaster::Illum && F == TEXT("Illum") && !bDecal && !bForward && D.Blend != ESCBlend::Translucent && BendsInWind(Sub))
        D.Master = ESCMaster::Vegetation;
    // No pass of the game culls the family's back faces, although few of its materials carry the two-sided flag.
    if (F == TEXT("Vegetation")) D.bTwoSided = true;
    // DisplayScreenPS sets coverage to one. Keep the existing partial-coverage path for live overlay faces.
    if (D.Master == ESCMaster::Screen)
    {
        const bool bPartial = HasVirtualRole(Sub, TEXT("render_to_texture")) &&
            (In.bBlended || (Opacity < 1.f && AlphaTest <= 0.f));
        D.Blend = bPartial ? ESCBlend::Translucent : ESCBlend::Opaque;
        if (bPartial) D.Scalars.Add(TEXT("Opacity"), Opacity);
        // The height mask does not implement the authored AlphaTest of the screen image.
        if (AlphaTest > 0.f) D.Warnings.Add(TEXT("DisplayScreen image AlphaTest is not applied"));
    }
    const bool bOpaqueFamily = D.Master == ESCMaster::Illum || D.Master == ESCMaster::HardSurface || D.Master == ESCMaster::Layered || D.Master == ESCMaster::Fallback
        || D.Master == ESCMaster::Vegetation;
    // Decal surfaces (MeshDecal, %DECAL sheets) modify the host through the DBuffer; other blended surfaces of
    // the opaque families (Opacity < 1, alpha_config blend) are lit translucent surfaces.
    // A forward-flag Illum with %DECAL is a glow-only overlay (CryEngine: drawn over the host, its diffuse scaled
    // by DecalDiffuseOpacity): the family stays Illum and it takes the glow-card path below, never the DBuffer
    // decal master, and decal opacity parameters never touch its emission or coverage.
    // One with %PARALLAX_OCCLUSION_MAPPING and a diffuse is relief on the surface (panel lines, grips), not a glow: unlit it
    // is an ordinary decal.
    const FObj Emits = D.bV2 ? Child(Sub, TEXT("emissive")) : nullptr;
    const bool bRelief = bDecal && HasToken(Sub, TEXT("PARALLAX_OCCLUSION_MAPPING")) && A.Param(TEXT("DecalDiffuseOpacity"), 1.f) > 0.f
        && Emits && Num(Emits, TEXT("strength"), 0.0) <= 0.;
    const bool bForwardIllum = F == TEXT("Illum") && bForward && !bRelief && !bIllumBlend;
    if (bDecal && !bForwardIllum) D.Master = ESCMaster::MeshDecal;
    else if (D.Blend == ESCBlend::Translucent && bOpaqueFamily && !bForwardIllum) D.Master = ESCMaster::Translucent;

    if (D.Master == ESCMaster::HardSurface || D.Master == ESCMaster::Layered)
    {
        // HardSurface.cfx samples the layer spec maps under %USE_SPECULAR_MAPS; LayerBlend_V2.cfx never does.
        const bool bHard = D.Master == ESCMaster::HardSurface;
        const int32 Count = Layers(D, Sub, Palette, bHard ? 1 : 4, bHard && HasToken(Sub, TEXT("USE_SPECULAR_MAPS")));
        if (Count == 0)
        {
            D.Warnings.Add(TEXT("Layered family without base layers; using M_SC_Fallback with authored colours"));
            D.Master = ESCMaster::Fallback; D.Textures.Reset(); D.Scalars.Reset(); D.Vectors.Reset(); D.VectorMeans.Reset();
            Direct(D, Sub, A, Palette);
        }
        else
        {
            const FObj Mask = Slot(Sub, TEXT("blend_mask"));
            if (D.Master == ESCMaster::Layered) // M_SC_HardSurface has no blend mask: one base layer + static wear
            {
                if (Mask) Tex(D, TEXT("BlendMaskMap"), Str(Mask, TEXT("export_path")), ESCTextureRole::Linear);
                D.Scalars.Add(TEXT("UseBlendMask"), D.Textures.Contains(TEXT("BlendMaskMap")) ? 1.f : 0.f);
                D.Scalars.Add(TEXT("BlendMaskTiling"), A.Param(TEXT("BlendMapTiling"), 1.f));
            }
            else { StaticWear(D, Sub, A, Palette); HardSurfaceStencil(D, Sub, A, Palette); }
            MacroSurface(D, Sub, A);
            Emission(D, Sub, A);
        }
    }
    else if (D.Master == ESCMaster::Organic || D.Master == ESCMaster::OrganicWind)
    {
        if (!Organic(D, Sub, A, Palette))
        {
            D.Warnings.Add(TEXT("Organic without layers; using M_SC_Fallback with authored colours"));
            D.Master = ESCMaster::Fallback;
            Direct(D, Sub, A, Palette);
        }
    }
    else if (D.Master == ESCMaster::Vegetation)
    {
        Plant(D, Sub, A, Palette, F == TEXT("Vegetation"));
    }
    else if (D.Master == ESCMaster::Glass)
    {
        Glass(D, Sub, A, Palette);
    }
    else if (D.Master == ESCMaster::Screen)
    {
        Screen(D, Sub, A);
    }
    else if (D.Master == ESCMaster::Ping)
    {
        Ping(D, Sub, A, Opacity);
        ShieldLight(D, A);
    }
    else
    {
        Direct(D, Sub, A, Palette);
        if (D.Master == ESCMaster::IllumBlend)
        {
            IllumBlend(D, Sub, A);
            if (D.Blend == ESCBlend::Translucent) D.Scalars.Add(TEXT("Opacity"), Opacity);
        }
        if (D.Master == ESCMaster::Translucent || (D.Master == ESCMaster::IllumBlend && D.Blend == ESCBlend::Translucent))
        {
            if (F == TEXT("Illum")) MovingPicture(D, Sub); // the only family of this master whose shader is known to move all maps
            ShieldLight(D, A);
        }
        if (F == TEXT("DisplayScreen")) PanePrint(D, Sub, A); // reports an enabled sheet whose export is missing
        if (F == TEXT("HairPBR")) Hair(D, Sub, A);
        const bool bDecalInputs = D.Master == ESCMaster::MeshDecal || D.Master == ESCMaster::Translucent;
        if (bDecalInputs || (D.Master == ESCMaster::IllumBlend && D.Blend == ESCBlend::Translucent))
        {
            if (const FObj Height = Slot(Sub, TEXT("height"))) Tex(D, TEXT("HeightMap"), Str(Height, TEXT("export_path")), ESCTextureRole::Linear);
            const bool bPom = HasToken(Sub, TEXT("PARALLAX_OCCLUSION_MAPPING")) && D.Textures.Contains(TEXT("HeightMap"));
            D.Scalars.Add(TEXT("PomDisplacement"), bPom ? A.Param(TEXT("PomDisplacement"), 0.f) : 0.f);
        }
        if (bDecalInputs)
        {
            // Blender add-on (non-FPS packages): POM decals take the host paint channel as Host Tint.
            D.bHostTinted = HasToken(Sub, TEXT("PARALLAX_OCCLUSION_MAPPING"));
            D.Vectors.Add(TEXT("HostTint"), FLinearColor::White);
            D.Scalars.Add(TEXT("Opacity"), Opacity * A.Param(TEXT("DecalAlphaMultiplier"), 1.f));
            // Contract (Blender importer note): POM without decal/stencil/tint-mask signals is control-only:
            // TexSlot1 is coverage, TexSlot3 normal-gloss, TexSlot4 height. With no colour data at all the decal
            // must not change the host's base colour: normal + roughness only.
            const bool bColourSignals = HasToken(Sub, TEXT("DECAL")) || HasToken(Sub, TEXT("STENCIL_MAP"))
                || Slot(Sub, TEXT("stencil")) || HasVirtualRole(Sub, TEXT("tint_palette_decal"));
            const bool bControlOnlyPom = HasToken(Sub, TEXT("PARALLAX_OCCLUSION_MAPPING")) && !bColourSignals;
            const bool bStencil = Stencil(D, Sub, A, Palette);
            if (bStencil && D.bHidden && Str(Child(Sub, TEXT("activation_state")), TEXT("reason")) == TEXT("missing_base_color_texture"))
                D.bHidden = false; // the palette supplies the colour source the exporter could not see
            if (D.Master == ESCMaster::MeshDecal && !bStencil && (bControlOnlyPom || !D.Textures.Contains(TEXT("DiffuseMap"))))
                D.Master = ESCMaster::MeshDecalRelief;
            if (D.Master == ESCMaster::MeshDecal) // colour decals: sheet alpha x DecalAlphaMultiplier x DecalDiffuseOpacity
                D.Scalars.Add(TEXT("Opacity"), Opacity * A.Param(TEXT("DecalAlphaMultiplier"), 1.f) * A.Param(TEXT("DecalDiffuseOpacity"), 1.f));
            if (D.Master == ESCMaster::MeshDecal)
            {
                // MeshDecal.cfx dirt (WP-U2b): BlendTexture ("blend texture for wear and dirt", TexSlot5) at baseTC x
                // WearTiling; vertex wear (alpha) -> CalculateVertexDirt under %VERTCOLORS. `breakup` is the stencil's.
                if (const FObj Blend = Slot(Sub, TEXT("wear_mask"))) Tex(D, TEXT("DirtBlendMap"), Str(Blend, TEXT("export_path")), ESCTextureRole::Linear);
                D.Scalars.Add(TEXT("UseDirtBlendMap"), D.Textures.Contains(TEXT("DirtBlendMap")) ? 1.f : 0.f);
                D.Scalars.Add(TEXT("DirtBlendTiling"), A.Param(TEXT("WearTiling"), 1.f));
                D.Scalars.Add(TEXT("UseVertexColors"), HasToken(Sub, TEXT("VERTCOLORS")) ? 1.f : 0.f);
            }
        }
        // HologramCIG reads a picture only with %USE_DIFFUSE_MAP; without it the authored colours are the hologram.
        const bool bPlainHologram = F == TEXT("HologramCIG") && !HasToken(Sub, TEXT("USE_DIFFUSE_MAP"));
        if (D.Master == ESCMaster::EmissiveUnlit && !D.Textures.Contains(TEXT("DiffuseMap")) && !bPlainHologram)
        {
            // UIPlane / Monitor / UIMesh / hologram faces with render-to-texture content (the HUD projector glass) draw
            // nothing: the owner's HUDs are the viewer's own UI (WP-I1). DisplayScreen faces take M_SC_Screen above.
            D.Scalars.Add(TEXT("EmissiveStrength"), 0.f);
            if (!HasVirtualRole(Sub, TEXT("render_to_texture"))) D.Warnings.Add(TEXT("Emissive family without an image; drawn dark"));
        }
        // Screens with an image emit by the same authored rule (Emissive x Glow); no Glow, no emission.
    }
    // Emitting forward-flag Illum surfaces are glow cards: additive unlit emission weighted by texture alpha
    // (soft gradients survive, no clip), split into the non-Nanite mesh like glass. Non-emitting forward
    // materials (glass trims, runtime-driven engine glow) keep the masked opaque path.
    // A %DECAL overlay card is a card even at strength 0 (runtime-driven engine glow); its non-emissive colour
    // (Diffuse x DecalDiffuseOpacity) is not drawn by the additive master. TODO(WP-U2): DecalDiffuseOpacity > 0 without relief.
    if (bForwardIllum && !D.bHidden && (D.Scalars.FindRef(TEXT("EmissiveStrength")) > 0.f || bDecal))
    {
        D.Master = ESCMaster::EmissiveUnlit; D.Blend = ESCBlend::Translucent; D.bGlowCard = true;
        D.Scalars.Add(TEXT("AlphaWeight"), 1.f);
    }
    // Without glow and without an authored Opacity its pass blends it away (the Vanguard Sentinel's `screen_1`).
    else if (bForwardIllum && D.Blend == ESCBlend::Translucent && Opacity <= 0.f && !A.Attr.Contains(TEXT("Opacity"))) D.bHidden = true;
    if (D.Blend == ESCBlend::Masked && D.Master != ESCMaster::Screen) D.Scalars.Add(TEXT("AlphaTest"), Cutoff);
    if (D.bHidden)
    {
        D.Master = ESCMaster::EmissiveUnlit; D.Blend = ESCBlend::Translucent;
        D.bLiveScreen = false;
        D.Scalars.Add(TEXT("EmissiveStrength"), 0.f);
    }
    // Illum.cfx %VERTCOLORS (WP-U2c): albedo x vertex rgb (mode 1); x vertex blue = AO under %USE_DAMAGE_MAP (mode 2);
    // x vertex alpha under wind bending / %TRANSMITTANCE_LIGHTING / %OCEAN_SWAY (mode 3). The glow (taken from the albedo
    // before that multiply) is masked by the same channels (green under the damage map); blending opacity x vertex alpha
    // unless %BLENDLAYER. Every master an Illum surface lands on reads these (the relief decal draws no colour).
    if (F == TEXT("Illum") && D.Master != ESCMaster::MeshDecalRelief && D.Master != ESCMaster::Vegetation)
    {
        int32 Mode = 0;
        if (HasToken(Sub, TEXT("VERTCOLORS")))
            Mode = HasToken(Sub, TEXT("WIND_BENDING_MAIN")) || HasToken(Sub, TEXT("WIND_BENDING_DETAIL")) || HasToken(Sub, TEXT("TRANSMITTANCE_LIGHTING"))
                    || HasToken(Sub, TEXT("OCEAN_SWAY")) ? 3 : HasToken(Sub, TEXT("USE_DAMAGE_MAP")) ? 2 : 1;
        D.Scalars.Add(TEXT("VertexColorMode"), float(Mode));
        D.Scalars.Add(TEXT("UseVertexAlpha"), Mode != 0 && !bIllumBlend ? 1.f : 0.f);
        if (D.Master == ESCMaster::MeshDecal) D.Scalars.Add(TEXT("UseVertexColors"), 0.f); // MeshDecal's vertex wear is not Illum's
    }
    D.bNonNanite = D.Blend == ESCBlend::Translucent || D.Master == ESCMaster::Glass || D.Master == ESCMaster::MeshDecal
        || D.Master == ESCMaster::MeshDecalRelief || D.Master == ESCMaster::Translucent || D.Master == ESCMaster::EmissiveUnlit;
    return D;
}

bool FSCMaterialBuilder::DescribeGround(const FString& KitJson, const FString& ValleyJson, FSCMaterialDesc& Out, FString& OutError)
{
    Out = FSCMaterialDesc();
    Out.Name = TEXT("ValleyGround");
    Out.Master = ESCMaster::Ground;
    const FObj Kit = Parse(KitJson);
    if (!Kit || !Kit->HasTypedField<EJson::Number>(TEXT("version")) || Kit->GetNumberField(TEXT("version")) != 1.0)
    {
        OutError = TEXT("kit.json: only ground kit version 1 is supported");
        return false;
    }
    const FObj Valley = Parse(ValleyJson);
    for (const auto& Entry : {TPair<const TCHAR*, const TCHAR*>(TEXT("ground_tint_srgb"), TEXT("GroundColor")),
                              TPair<const TCHAR*, const TCHAR*>(TEXT("cover_tint_srgb"), TEXT("CoverColor")),
                              TPair<const TCHAR*, const TCHAR*>(TEXT("litter_tint_srgb"), TEXT("LitterColor"))})
    {
        if (!Kit || !Kit->HasField(Entry.Key)) continue;
        const auto& Tint = Arr(Kit, Entry.Key);
        double RGB[3];
        if (Tint.Num() != 3 || !Tint[0]->TryGetNumber(RGB[0]) || !Tint[1]->TryGetNumber(RGB[1]) || !Tint[2]->TryGetNumber(RGB[2]) ||
            Algo::AnyOf(RGB, [](double V) { return !FMath::IsWithinInclusive(V, 0.0, 255.0) || FMath::FloorToDouble(V) != V; }))
        {
            OutError = FString::Printf(TEXT("kit.json: %s must contain three colour bytes"), Entry.Key);
            return false;
        }
        Out.Vectors.Add(Entry.Value, FLinearColor::FromSRGBColor(FColor(uint8(RGB[0]), uint8(RGB[1]), uint8(RGB[2]))));
    }
    const auto &Layers = Arr(Kit, TEXT("ground")), &Chosen = Arr(Valley, TEXT("ground"));
    if (Chosen.IsEmpty() || Chosen.Num() > 32)
    {
        OutError = FString::Printf(TEXT("valley.json names %d ground layers; 1 to 32 can be drawn"), Chosen.Num());
        return false;
    }
    FLinearColor TilePack[8], FlagPack[8];
    for (int32 G = 0; G < 8; ++G)
    {
        TilePack[G] = FLinearColor(4.f, 4.f, 4.f, 4.f);
        FlagPack[G] = FLinearColor(0.f, 0.f, 0.f, 0.f);
    }
    auto SetLane = [](FLinearColor& V, int32 Lane, float Val) {
        if (Lane == 0) V.R = Val;
        else if (Lane == 1) V.G = Val;
        else if (Lane == 2) V.B = Val;
        else V.A = Val;
    };
    Out.GroundLayers.Reserve(Chosen.Num());
    for (int32 I = 0; I < Chosen.Num(); ++I)
    {
        double Index = -1;
        const bool bIndex = Chosen[I]->TryGetNumber(Index) && Index == FMath::FloorToDouble(Index) && Index >= 0 && Index < Layers.Num();
        const FObj Layer = bIndex && Layers[int32(Index)]->Type == EJson::Object ? Layers[int32(Index)]->AsObject() : nullptr;
        // A kit from the archive names none (docs/pu/planet-materials.md, "Ground"): the client's tile is 2.67 to 5.33 m.
        const double TileMm = Num(Layer, TEXT("tile_mm"), 4000.);
        if (!Layer || Str(Layer, TEXT("color")).IsEmpty() || TileMm <= 0.)
        {
            OutError = FString::Printf(TEXT("ground layer %d of valley.json: the kit has no such layer with a picture and a usable tile size"), I + 1);
            return false;
        }
        auto KeyOf = [&](const TCHAR* Key, TOptional<ESCTextureRole> Role) -> FSCTextureKey
        {
            const FString Path = Str(Layer, Key);
            if (Path.IsEmpty())
            {
                Out.Warnings.Add(FString::Printf(TEXT("ground layer %d has no %s picture"), I + 1, Key));
                return {};
            }
            return {Path, Role.Get(SmoothnessRole(Path))};
        };
        FSCGroundLayerDesc Entry;
        Entry.Color = KeyOf(TEXT("color"), ESCTextureRole::Color);
        Entry.Normal = KeyOf(TEXT("normal"), ESCTextureRole::Normal);
        Entry.Smoothness = KeyOf(TEXT("smoothness"), {});
        Entry.Height = KeyOf(TEXT("height"), ESCTextureRole::Linear);
        Entry.TileM = float(TileMm / 1000.);
        Entry.bRock = Str(Layer, TEXT("use")) == TEXT("bedrock");
        Entry.MediumNormalSlice = uint8(FMath::Clamp(int32(Num(Layer, TEXT("medium_normal"), 0.)), 0, 31));
        Out.GroundLayers.Add(Entry);

        const int32 Group = I >> 2, Lane = I & 3;
        SetLane(TilePack[Group], Lane, Entry.TileM);
        SetLane(FlagPack[Group], Lane, float((Entry.bRock ? 1 : 0) | (int32(Entry.MediumNormalSlice) << 1)));
    }
    const int32 Groups = (Chosen.Num() + 3) / 4;
    for (int32 G = 0; G < Groups; ++G)
    {
        Out.Vectors.Add(*FString::Printf(TEXT("LayerTile%d"), G), TilePack[G]);
        Out.Vectors.Add(*FString::Printf(TEXT("LayerFlags%d"), G), FlagPack[G]);
    }
    return true;
}

TArray<FSCMaterialDesc> FSCMaterialBuilder::DescribeProjectedDecal(const FSCSubmaterial& Material, TArray<FString>& Warnings)
{
    const FObj Sub = Parse(Material.Json);
    const FAuthored Attr = Authored(Sub);
    auto Warn = [&](const FString& Reason) { Warnings.Add(TEXT("Projected decal: ") + Reason); };
    if (Str(Sub, TEXT("shader")) != TEXT("Decal"))
    {
        Warn(TEXT("unsupported shader family"));
        return {};
    }
    for (const TCHAR* Flag : {TEXT("BIPLANAR_PROJECTION"), TEXT("SPRITE_ANIMATION"),
                               TEXT("PARALLAX_OCCLUSION_MAPPING"), TEXT("PLANET_DRIVEN_SHADING")})
        if (HasToken(Sub, Flag))
        {
            Warn(FString(TEXT("unsupported permutation ")) + Flag);
            return {};
        }

    const FObj Public = Child(Sub, TEXT("public_params"));
    const FObj Defaults = Child(Sub, TEXT("declared_param_defaults"));
    auto Parameter = [&](const TCHAR* Name) -> TOptional<float>
    {
        double Value = 0;
        // public_params contains the authored values, coerced to JSON numbers when possible.
        const auto& Lanes = Arr(Defaults, Name);
        const bool bFound = Public && Public->HasField(Name)
            ? Public->TryGetNumberField(Name, Value)
            : Lanes.Num() == 1 && Lanes[0]->TryGetNumber(Value);
        if (bFound && FMath::IsFinite(float(Value))) return float(Value);
        Warn(FString(TEXT("missing or invalid parameter ")) + Name);
        return {};
    };
    const auto CullMask = Parameter(TEXT("ObjectTypeCullMask"));
    const auto Indoor = Parameter(TEXT("IndoorCull"));
    if (!CullMask || !Indoor) return {};
    // Bit 0 excludes terrain, which is outside an imported interior. Bit 1 excludes static receivers.
    // IndoorCull needs the game's vis-area data.
    if ((*CullMask != 0 && *CullMask != 1) || *Indoor != 0)
    {
        Warn(TEXT("receiver filters exclude interior geometry"));
        return {};
    }

    const auto Falloff = Parameter(TEXT("AlphaFalloff"));
    const auto Angle = Parameter(TEXT("AngleFadeThreshold"));
    const auto Opacity = OptionalAttr(Attr, TEXT("Opacity"));
    if (!Falloff || !Angle || !Opacity || *Falloff <= 0 || *Angle < -1 || *Angle >= 1 ||
        !FMath::IsFinite(*Opacity) || *Opacity < 0)
    {
        Warn(TEXT("invalid attenuation or opacity"));
        return {};
    }
    auto GetSlot = [&](const TCHAR* Role, const TCHAR* Flag) -> FObj
    {
        if (Flag && !HasToken(Sub, Flag)) return nullptr;
        const FObj Texture = Slot(Sub, Role);
        if (Texture && !Child(Texture, TEXT("texture_transform"))) return Texture;
        Warn(FString(TEXT("missing or unsupported texture slot ")) + Role);
        return nullptr;
    };
    const FObj Color = GetSlot(TEXT("base_color"), nullptr);
    const FObj OpacityMap = GetSlot(TEXT("opacity"), TEXT("OPACITY_MAP"));
    if (!Color || (HasToken(Sub, TEXT("OPACITY_MAP")) && !OpacityMap)) return {};

    const FObj Normal = GetSlot(TEXT("normal_gloss"), TEXT("NORMAL_MAP"));
    const FObj Specular = GetSlot(TEXT("specular_support"), TEXT("SPECULAR_MAP"));
    const FString Smoothness = DerivedSmoothness(Sub, Normal);
    const FSpecularGloss SpecGloss = SpecularGloss(Sub, Attr);
    const bool bGloss = !Smoothness.IsEmpty() &&
        (!HasToken(Sub, TEXT("SPECULAR_MAP")) || Specular.IsValid());
    if (Normal && !bGloss) Warn(TEXT("gloss/reflectance channel has no complete inputs"));

    FSCMaterialDesc Base;
    Base.Name = Material.Name;
    Base.Master = ESCMaster::ProjectedDecal;
    Base.Scalars.Add(TEXT("Opacity"), *Opacity);
    Base.Scalars.Add(TEXT("AlphaFalloff"), *Falloff);
    Base.Scalars.Add(TEXT("AngleFadeThreshold"), *Angle);
    Tex(Base, TEXT("DiffuseMap"), Str(Color, TEXT("export_path")), ESCTextureRole::Color);
    Tex(Base, TEXT("OpacityMap"), Str(OpacityMap, TEXT("export_path")), ESCTextureRole::Linear);

    struct FChannel { bool bReads; const TCHAR* Weight; const TCHAR* Mode; };
    const FChannel Channels[] = {
        {true, TEXT("ColorBlendFactor"), TEXT("AlbedoBlendMode")},
        {Normal.IsValid(), TEXT("NormalBlendFactor"), TEXT("NormalBlendMode")},
        {bGloss, TEXT("GlossySpecularBlendFactor"), TEXT("SpecGlossBlendMode")}
    };
    TMap<float, uint8> Passes;
    for (int32 I = 0; I < UE_ARRAY_COUNT(Channels); ++I)
    {
        if (!Channels[I].bReads) continue;
        const auto Weight = Parameter(Channels[I].Weight);
        if (!Weight || *Weight <= 0) continue;
        const auto Mode = Parameter(Channels[I].Mode);
        if (Mode && *Mode == 0) Passes.FindOrAdd(*Weight) |= 1 << I; // Over is the DBuffer's alpha blend.
        else if (Mode) Warn(FString(TEXT("unsupported blend mode ")) + Channels[I].Mode);
    }

    TArray<FSCMaterialDesc> Result;
    for (const auto& [Weight, Mask] : Passes)
    {
        FSCMaterialDesc& Pass = Result.Add_GetRef(Base);
        Pass.ProjectedDecalChannels = Mask;
        Pass.Scalars.Add(TEXT("BlendFactor"), Weight);
        if (Mask & 1) Pass.Vectors.Add(TEXT("DiffuseColor"), Attr.Color(TEXT("Diffuse"), FLinearColor::White));
        if (Mask & 2) Tex(Pass, TEXT("NormalGlossMap"), Str(Normal, TEXT("export_path")), ESCTextureRole::Normal);
        if (Mask & 4)
        {
            Pass.Vectors.Add(TEXT("SpecularColor"), *SpecGloss.Specular);
            Pass.Scalars.Add(TEXT("GlossMult"), *SpecGloss.Shininess / 255.f);
            Tex(Pass, TEXT("SmoothnessMap"), Smoothness, SmoothnessRole(Smoothness));
            Tex(Pass, TEXT("SpecularMap"), Str(Specular, TEXT("export_path")), ESCTextureRole::Color);
        }
    }
    return Result;
}

bool FSCMaterialBuilder::RequiresNonNanite(const FSCSubmaterial& Sub, bool bEngineGlowTarget)
{
    FSCMaterialDesc D = Describe(Sub, nullptr);
    if (bEngineGlowTarget) ApplyEngineGlow(D, 0.f);
    return D.bNonNanite;
}

FString FSCMaterialBuilder::HostChannel(const FSCSubmaterial& Sub)
{
    if (RequiresNonNanite(Sub)) return FString();
    const FString Channel = Str(Child(Child(Parse(Sub.Json), TEXT("palette_routing")), TEXT("material_channel")), TEXT("name"));
    return Channel == TEXT("primary") || Channel == TEXT("secondary") || Channel == TEXT("tertiary") ? Channel : FString();
}

bool FSCMaterialBuilder::PaletteColor(const FSCPalette* Palette, const FString& Channel, FLinearColor& Out)
{
    if (!Palette || Channel.IsEmpty()) return false;
    const FObj P = Parse(Palette->Json);
    if (!P || !P->HasTypedField<EJson::Array>(*Channel)) return false;
    Out = Rgb(P, *Channel, FLinearColor::White); return true;
}

float FSCMaterialBuilder::EngineGlowToEmissive(const FSCEngineGlow& C, float Value)
{
    if (C.MaxStrength > C.MinStrength) Value = FMath::Clamp(Value, C.MinStrength, C.MaxStrength);
    return C.Units == TEXT("material_property_glow") ? float(FSCStarEngine::Get().InstanceGlowNits(Value)) : Value;
}

void FSCMaterialBuilder::ApplyEngineGlow(FSCMaterialDesc& D, float Strength)
{
    // EmissiveColor already follows the rule (Emissive when non-black, else no tint).
    D.Scalars.Add(TEXT("EmissiveStrength"), Strength);
    if (D.bForward && D.Family == TEXT("Illum") && !D.bHidden && !D.bGlowCard)
    {
        D.Master = ESCMaster::EmissiveUnlit; D.Blend = ESCBlend::Translucent; D.bGlowCard = true; D.bNonNanite = true;
        D.bHostTinted = false; D.Scalars.Remove(TEXT("Opacity")); // an unlit relief decal's: a card is covered by its texture alone
        D.Scalars.Add(TEXT("AlphaWeight"), 1.f);
    }
}
