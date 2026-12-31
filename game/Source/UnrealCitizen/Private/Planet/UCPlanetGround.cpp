// WP-W9 §5.5 (J2c): runtime planet ground material selection via UUCPlanetOrbitKey identity digest.
#include "Planet/UCPlanetGround.h"
#include "Engine/Texture.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Planet/UCPlanetOrbitKey.h"

bool UUCPlanetOrbitKey::ParseHex(const FString& Raw, FString& OutCanonicalHex)
{
    const FString Trimmed = Raw.TrimStartAndEnd();
    if (Trimmed.Len() != 64) return false;
    FString Lower;
    Lower.Reserve(64);
    for (const TCHAR C : Trimmed)
    {
        if (!FChar::IsHexDigit(C)) return false;
        Lower.AppendChar(FChar::ToLower(C));
    }
    OutCanonicalHex = MoveTemp(Lower);
    return true;
}

namespace UCPlanetGround
{
namespace
{
UMaterialInterface* TryLoadMaterialAsset(const FString& PackagePath, const FString& AssetName)
{
    if (!FPackageName::DoesPackageExist(PackagePath)) return nullptr;
    return LoadObject<UMaterialInterface>(nullptr, *(PackagePath + TEXT(".") + AssetName));
}

bool ReadTextureKey(UTexture* Texture, FString& OutHex)
{
    if (!Texture) return false;
    const auto* Data = Cast<UUCPlanetOrbitKey>(Texture->GetAssetUserDataOfClass(UUCPlanetOrbitKey::StaticClass()));
    return Data && UUCPlanetOrbitKey::ParseHex(Data->DigestHex, OutHex);
}
} // namespace

bool OrbitMapsMatchKey(UMaterialInterface* BodyMaterial, const FString& ExpectedKeyHex, FString& OutDetail)
{
    if (!BodyMaterial)
    {
        OutDetail = TEXT("MI_SC_PlanetGroundBody not loaded");
        return false;
    }
    FString WantKey;
    if (!UUCPlanetOrbitKey::ParseHex(ExpectedKeyHex, WantKey))
    {
        OutDetail = TEXT("open body carries no orbit key");
        return false;
    }
    UTexture* NormalParam = nullptr;
    UTexture* AlbedoParam = nullptr;
    if (!BodyMaterial->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("BodyNormal")), NormalParam) || !NormalParam ||
        !BodyMaterial->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("BodyAlbedo")), AlbedoParam) || !AlbedoParam)
    {
        OutDetail = TEXT("MI_SC_PlanetGroundBody lacks BodyNormal or BodyAlbedo texture parameter");
        return false;
    }
    FString NormalKey, AlbedoKey;
    if (!ReadTextureKey(NormalParam, NormalKey) || !ReadTextureKey(AlbedoParam, AlbedoKey))
    {
        OutDetail = TEXT("prepared orbit textures carry no UUCPlanetOrbitKey");
        return false;
    }
    if (NormalKey != AlbedoKey)
    {
        OutDetail = TEXT("BodyNormal and BodyAlbedo carry different orbit keys");
        return false;
    }
    if (NormalKey != WantKey)
    {
        OutDetail = FString::Printf(TEXT("orbit key %s != body %s"), *NormalKey.Left(12), *WantKey.Left(12));
        return false;
    }
    OutDetail = FString::Printf(TEXT("orbit key %s matched"), *WantKey.Left(12));
    return true;
}

UMaterialInterface* CreateFallbackMaterial(UObject* Outer)
{
    if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(
            nullptr, TEXT("/SCBridge/Materials/MI_SC_Fallback_TwoSided.MI_SC_Fallback_TwoSided")))
    {
        if (UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, Outer))
        {
            Mid->SetVectorParameterValue(TEXT("DiffuseColor"), FLinearColor(0.19f, 0.182f, 0.17f, 1.f));
            Mid->SetScalarParameterValue(TEXT("Smoothness"), 0.08f);
            return Mid;
        }
        return Base;
    }
    return UMaterial::GetDefaultMaterial(MD_Surface);
}

UMaterialInterface* ResolveMaterial(UObject* Outer, const FString& ContentRoot, const FString& ExpectedKeyHex,
                                    FString& OutKind, bool& OutOrbitMatched, FString& OutDetail)
{
    OutOrbitMatched = false;
    const FString Root = ContentRoot.IsEmpty() ? FString(DefaultContentRoot) : ContentRoot;
    UMaterialInterface* NearMat = TryLoadMaterialAsset(Root / TEXT("MI_SC_PlanetGround"), TEXT("MI_SC_PlanetGround"));
    UMaterialInterface* BodyMat = TryLoadMaterialAsset(Root / TEXT("MI_SC_PlanetGroundBody"), TEXT("MI_SC_PlanetGroundBody"));

    if (!NearMat && !BodyMat)
    {
        OutKind = TEXT("fallback");
        OutDetail = FString::Printf(TEXT("prepared folder %s absent"), *Root);
        return CreateFallbackMaterial(Outer);
    }
    if (BodyMat && OrbitMapsMatchKey(BodyMat, ExpectedKeyHex, OutDetail))
    {
        OutKind = TEXT("planet_ground_body");
        OutOrbitMatched = true;
        return BodyMat;
    }
    if (NearMat)
    {
        OutKind = TEXT("planet_ground");
        if (OutDetail.IsEmpty()) OutDetail = TEXT("MI_SC_PlanetGroundBody absent; using near ground only");
        return NearMat;
    }
    // BodyMat existed alone without MI_SC_PlanetGround and did not match this body: refuse to wear another body's colours.
    OutKind = TEXT("fallback");
    OutDetail = TEXT("orbit key did not match and MI_SC_PlanetGround is absent; ") + OutDetail;
    return CreateFallbackMaterial(Outer);
}
} // namespace UCPlanetGround
