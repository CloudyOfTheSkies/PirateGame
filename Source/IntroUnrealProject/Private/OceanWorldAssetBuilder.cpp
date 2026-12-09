#include "OceanWorldAssetBuilder.h"

#if WITH_EDITOR

#include "ProcPlantMeshes.h"
#include "ProcTextures.h"
#include "ProcWorldGenerator.h"
#include "ProceduralOceanWorld.h"
#include "ProcPirate.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "ShaderCompiler.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Misc/FeedbackContext.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "StaticMeshAttributes.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"

#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionFrac.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionEyeAdaptation.h"
#include "Materials/MaterialExpressionPerInstanceRandom.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionPreSkinnedPosition.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionCloudLayer.h"
#include "Materials/MaterialExpressionVolumetricAdvancedMaterialOutput.h"
#include "Materials/MaterialParameterCollection.h"
#include "Engine/VolumeTexture.h"

#include "Factories/WorldFactory.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerStart.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/SkyLight.h"
#include "Components/SkyLightComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Editor/UnrealEdTypes.h"

#include "Engine/SkeletalMesh.h"
#include "Animation/Skeleton.h"
#include "Animation/AnimSequence.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "SkeletalMeshAttributes.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "StaticToSkeletalMeshConverter.h"
#include "BoneWeights.h"
#include "AnimPose.h"
#include "HAL/FileManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanWorldBuild, Log, All);

namespace OceanWorldAssets
{
namespace
{
const TCHAR* RootDir = TEXT("/Game/OceanWorld");
const TCHAR* MeshDir = TEXT("/Game/OceanWorld/Meshes");
const TCHAR* MaterialDir = TEXT("/Game/OceanWorld/Materials");
const TCHAR* TextureDir = TEXT("/Game/OceanWorld/Textures");
const TCHAR* LevelPackage = TEXT("/Game/Levels/OceanWorld");

// ---------------------------------------------------------------------------------------------------------
// Packages
// ---------------------------------------------------------------------------------------------------------

/** Loads the asset if it already exists (so references to it stay valid), else creates it. */
template <typename T>
T* CreateOrLoad(const FString& PackageName)
{
	const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
	if (FPackageName::DoesPackageExist(PackageName))
	{
		if (T* Existing = LoadObject<T>(nullptr, *(PackageName + TEXT(".") + AssetName)))
		{
			return Existing;
		}
	}
	UPackage* Package = CreatePackage(*PackageName);
	T* Obj = NewObject<T>(Package, T::StaticClass(), *AssetName, RF_Public | RF_Standalone | RF_Transactional);
	FAssetRegistryModule::AssetCreated(Obj);
	return Obj;
}

bool SaveAsset(UObject* Asset)
{
	UPackage* Package = Asset->GetOutermost();
	Package->MarkPackageDirty();
	const bool bMap = Asset->IsA<UWorld>();
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(),
		bMap ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.Error = GLog;
	const bool bOk = UPackage::SavePackage(Package, Asset, *File, Args);
	UE_LOG(LogOceanWorldBuild, Display, TEXT("%s %s"), bOk ? TEXT("Saved") : TEXT("FAILED to save"), *File);
	return bOk;
}

template <typename T>
T* LoadAsset(const TCHAR* Path)
{
	T* Obj = LoadObject<T>(nullptr, Path);
	if (!Obj)
	{
		UE_LOG(LogOceanWorldBuild, Warning, TEXT("Missing asset %s"), Path);
	}
	return Obj;
}

// ---------------------------------------------------------------------------------------------------------
// Textures
// ---------------------------------------------------------------------------------------------------------

/** A tileable normal map of small wind waves: a sum of waves whose wave vectors are whole numbers per tile. */
UTexture2D* BuildWaterNormalTexture()
{
	const int32 Size = 512;
	struct FWave { float Kx, Ky, Amp, Phase; };
	TArray<FWave> Waves;
	FProcRandom Rng(4242u);
	for (int32 i = 0; i < 48; ++i)
	{
		const float Angle = Rng.Range(-1.1f, 1.1f) + (i % 3 == 0 ? PI : 0.f); // mostly one wind direction, some cross swell
		const float K = FMath::Lerp(2.f, 26.f, FMath::Pow(Rng.Unit(), 1.6f));
		FWave W;
		W.Kx = FMath::RoundToFloat(FMath::Cos(Angle) * K);
		W.Ky = FMath::RoundToFloat(FMath::Sin(Angle) * K);
		if (W.Kx == 0.f && W.Ky == 0.f)
		{
			W.Kx = 1.f;
		}
		const float Len = FMath::Sqrt(W.Kx * W.Kx + W.Ky * W.Ky);
		W.Amp = 1.f / FMath::Pow(Len, 1.25f);
		W.Phase = Rng.Range(0.f, 2.f * PI);
		Waves.Add(W);
	}
	TArray<FColor> Pixels;
	Pixels.SetNumUninitialized(Size * Size);
	float MaxSlope = 0.f;
	TArray<FVector2f> Slopes;
	Slopes.SetNumUninitialized(Size * Size);
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			const float U = 2.f * PI * X / Size;
			const float V = 2.f * PI * Y / Size;
			FVector2f D(0.f, 0.f);
			for (const FWave& W : Waves)
			{
				// Sharpened crests: derivative of a peaked wave profile.
				const float Arg = W.Kx * U + W.Ky * V + W.Phase;
				const float C = FMath::Cos(Arg) * (1.f + 0.6f * FMath::Sin(Arg));
				D.X += W.Amp * W.Kx * C;
				D.Y += W.Amp * W.Ky * C;
			}
			Slopes[Y * Size + X] = D;
			MaxSlope = FMath::Max(MaxSlope, D.Size());
		}
	}
	const float Strength = 1.6f / FMath::Max(MaxSlope, 1e-3f);
	for (int32 i = 0; i < Size * Size; ++i)
	{
		const FVector3f N = FVector3f(-Slopes[i].X * Strength, -Slopes[i].Y * Strength, 1.f).GetSafeNormal();
		Pixels[i] = FColor(uint8((N.X * 0.5f + 0.5f) * 255.f), uint8((N.Y * 0.5f + 0.5f) * 255.f), uint8((N.Z * 0.5f + 0.5f) * 255.f), 255);
	}

	UTexture2D* Tex = CreateOrLoad<UTexture2D>(FString(TextureDir) / TEXT("T_OW_WaterNormal"));
	Tex->PreEditChange(nullptr);
	Tex->Source.Init(Size, Size, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
	Tex->SRGB = false;
	Tex->CompressionSettings = TC_Normalmap;
	Tex->LODGroup = TEXTUREGROUP_WorldNormalMap;
	Tex->MipGenSettings = TMGS_FromTextureGroup;
	Tex->PostEditChange();
	SaveAsset(Tex);
	return Tex;
}

UTexture2D* BuildWoodGrainTexture()
{
	const int32 Size = 512;
	TArray<FColor> Pixels;
	ProcPlants::WoodGrainTexture(Size, Pixels);
	UTexture2D* Tex = CreateOrLoad<UTexture2D>(FString(TextureDir) / TEXT("T_OW_WoodGrain"));
	Tex->PreEditChange(nullptr);
	Tex->Source.Init(Size, Size, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
	Tex->SRGB = false;
	Tex->CompressionSettings = TC_Grayscale;
	Tex->MipGenSettings = TMGS_FromTextureGroup;
	Tex->PostEditChange();
	SaveAsset(Tex);
	return Tex;
}

// ---------------------------------------------------------------------------------------------------------
// Materials
// ---------------------------------------------------------------------------------------------------------

struct FIn
{
	FName Name;
	UMaterialExpression* Expr = nullptr;
	int32 Output = 0;
};

/** MPC_OW_Weather: the wind, the rain and the clouds, set every frame by UOceanWeather (built first, see BuildWeatherCollection). */
UMaterialParameterCollection* GWeather = nullptr;

/** Small helper to lay out a material graph from code. */
struct FGraph
{
	UMaterial* M;
	int32 Row = 0;

	explicit FGraph(UMaterial* InM) : M(InM) {}

	template <typename T>
	T* Add(int32 X = -1400)
	{
		T* E = CastChecked<T>(UMaterialEditingLibrary::CreateMaterialExpression(M, T::StaticClass(), X, Row));
		Row += 140;
		return E;
	}
	UMaterialExpression* Scalar(const TCHAR* Name, float Default)
	{
		auto* P = Add<UMaterialExpressionScalarParameter>();
		P->ParameterName = Name;
		P->DefaultValue = Default;
		return P;
	}
	UMaterialExpression* Vector(const TCHAR* Name, const FLinearColor& Default)
	{
		auto* P = Add<UMaterialExpressionVectorParameter>();
		P->ParameterName = Name;
		P->DefaultValue = Default;
		return P;
	}
	/** A value from the weather collection (or, before it exists, a parameter with its default). */
	UMaterialExpression* Weather(const TCHAR* Name)
	{
		if (GWeather)
		{
			const FGuid Id = GWeather->GetParameterId(Name);
			if (Id.IsValid())
			{
				auto* P = Add<UMaterialExpressionCollectionParameter>();
				P->Collection = GWeather;
				P->ParameterName = Name;
				P->ParameterId = Id;
				return P;
			}
		}
		UE_LOG(LogOceanWorldBuild, Warning, TEXT("%s: weather parameter %s missing"), *M->GetName(), Name);
		return Scalar(Name, 0.f);
	}
	UMaterialExpression* TexObject(UTexture* Tex)
	{
		auto* T = Add<UMaterialExpressionTextureObject>();
		T->Texture = Tex;
		T->AutoSetSampleType();
		return T;
	}
	UMaterialExpression* WorldPos(EWorldPositionIncludedOffsets Mode = WPT_Default)
	{
		auto* WP = Add<UMaterialExpressionWorldPosition>();
		WP->WorldPositionShaderOffset = Mode;
		return WP;
	}
	/** frac(WorldPosition / Period): precise tiling coordinates anywhere in a huge world. */
	UMaterialExpression* FracWorld(double PeriodCm, EWorldPositionIncludedOffsets Mode = WPT_Default)
	{
		UMaterialExpression* WP = WorldPos(Mode);
		auto* Mul = Add<UMaterialExpressionMultiply>(-1250);
		Mul->A.Connect(0, WP);
		Mul->ConstB = float(1.0 / PeriodCm);
		auto* Fr = Add<UMaterialExpressionFrac>(-1100);
		Fr->Input.Connect(0, Mul);
		return Fr;
	}
	UMaterialExpressionCustom* Custom(const TCHAR* Description, const FString& Code, ECustomMaterialOutputType Type, const TArray<FIn>& Inputs,
		const TArray<TPair<FName, ECustomMaterialOutputType>>& Extra = {})
	{
		auto* C = Add<UMaterialExpressionCustom>(-500);
		C->Description = Description;
		C->Code = Code;
		C->OutputType = Type;
		C->Inputs.Reset();
		for (const FIn& In : Inputs)
		{
			FCustomInput& CI = C->Inputs.AddDefaulted_GetRef();
			CI.InputName = In.Name;
			if (In.Expr)
			{
				CI.Input.Connect(In.Output, In.Expr);
			}
		}
		C->AdditionalOutputs.Reset();
		for (const auto& E : Extra)
		{
			FCustomOutput O;
			O.OutputName = E.Key;
			O.OutputType = E.Value;
			C->AdditionalOutputs.Add(O);
		}
		C->RebuildOutputs();
		return C;
	}
	UMaterialEditorOnlyData* Data() const { return M->GetEditorOnlyData(); }
};

UMaterial* BeginMaterial(const TCHAR* Name)
{
	UMaterial* M = CreateOrLoad<UMaterial>(FString(MaterialDir) / Name);
	M->PreEditChange(nullptr);
	// Not UMaterialEditingLibrary::DeleteAllMaterialExpressions: it removes nodes from the array it is walking, so
	// every other node survives, and on a rebuild the leftovers pile up (two water output nodes break the water).
	TArray<UMaterialExpression*> OldExpressions;
	for (UMaterialExpression* E : M->GetExpressions())
	{
		OldExpressions.Add(E);
	}
	for (UMaterialExpression* E : OldExpressions)
	{
		UMaterialEditingLibrary::DeleteMaterialExpression(M, E);
	}
	if (M->GetExpressions().Num() > 0)
	{
		UE_LOG(LogOceanWorldBuild, Warning, TEXT("%s: %d material nodes could not be cleared"), Name, M->GetExpressions().Num());
	}
	M->MaterialDomain = MD_Surface;
	M->BlendMode = BLEND_Opaque;
	M->TwoSided = false;
	M->bTangentSpaceNormal = true;
	M->SetShadingModel(MSM_DefaultLit);
	return M;
}

void FinishMaterial(UMaterial* M, bool bInstancedAndNanite)
{
	if (bInstancedAndNanite)
	{
		bool bNeedsRecompile = false;
		UMaterialEditingLibrary::SetMaterialUsage(M, MATUSAGE_InstancedStaticMeshes, bNeedsRecompile);
		UMaterialEditingLibrary::SetMaterialUsage(M, MATUSAGE_Nanite, bNeedsRecompile);
	}
	M->PostEditChange();
	UMaterialEditingLibrary::RecompileMaterial(M);
	SaveAsset(M);
}

// Wrap-aware texture gradients: frac()'d coordinates jump by 1 at tile edges, so ddx/ddy there would pick the
// smallest mip and draw a seam. Subtracting the rounded jump gives the true screen-space rate of change.
const TCHAR* GradHelpers = TEXT(R"(
float3 dAx = ddx(A); dAx -= round(dAx); float3 dAy = ddy(A); dAy -= round(dAy);
float3 dBx = ddx(B); dBx -= round(dBx); float3 dBy = ddy(B); dBy -= round(dBy);
)");

UMaterial* BuildTerrainMaterial(const TArray<UTexture2D*>& SandTex, const TArray<UTexture2D*>& GrassTex, const TArray<UTexture2D*>& SoilTex)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Terrain"));
	// The custom node works out the bumped normal in world space.
	M->bTangentSpaceNormal = false;
	FGraph G(M);
	// The generator decides what the ground is made of at every vertex (the same rule that decides where grass
	// and plants grow): colour R = tree cover, G = sand, B = rock, A = snow, UV0 = (grass dryness, quicksand),
	// UV1 = (desert, alpine), UV2 = (desert island, hills). This material paints the matching textures: five
	// kinds of sand, five kinds of grass, and mud and dry earth under the 3D lawn.
	const FString Code = FString(GradHelpers) + TEXT(R"(
float3 dCx = ddx(C); dCx -= round(dCx); float3 dCy = ddy(C); dCy -= round(dCy);
float2 dDx = ddx(D.xy); dDx -= round(dDx); float2 dDy = ddy(D.xy); dDy -= round(dDy);
float3 n = normalize(N);
float h = WP.z;
float dist = length(Rel);
// Close up the 4 m tiles, further away the 15 m tiles (hides the repeats).
float far = saturate((dist - 2500.0) / 20000.0);
float vfar = saturate((dist - 40000.0) / 160000.0);
const float3 lum = float3(0.3, 0.59, 0.11);
#define TEX2(T) lerp(Texture2DSampleGrad(T, T##Sampler, A.xy, dAx.xy, dAy.xy).rgb, Texture2DSampleGrad(T, T##Sampler, B.xy, dBx.xy, dBy.xy).rgb, far)

float treeCover = VC.r;
float sandW = VC.g;
float rockW = VC.b;
float snowW = VA;
float dryness = UV0.x;
float quick = saturate(UV0.y);
float desert = UV1.x;
float alpine = UV1.y;
float island = UV2.x;
float hills = UV2.y;

float3 macro = Texture2DSampleGrad(Macro, MacroSampler, C.xy, dCx.xy, dCy.xy).rgb;
float mv = saturate(dot(macro, float3(0.333, 0.333, 0.334)));
float3 macroBig = Texture2DSampleGrad(Macro, MacroSampler, D.xy, dDx, dDy).rgb;
float mb = saturate(dot(macroBig, float3(0.333, 0.333, 0.334)));

// Rock: triplanar, grey-brown, red-brown sandstone in the deserts.
float3 tw = pow(abs(n), 6.0); tw /= (tw.x + tw.y + tw.z);
float3 rNear = Texture2DSampleGrad(RockBC, RockBCSampler, B.yz, dBx.yz, dBy.yz).rgb * tw.x
             + Texture2DSampleGrad(RockBC, RockBCSampler, B.xz, dBx.xz, dBy.xz).rgb * tw.y
             + Texture2DSampleGrad(RockBC, RockBCSampler, B.xy, dBx.xy, dBy.xy).rgb * tw.z;
float3 rFar = Texture2DSampleGrad(RockBC, RockBCSampler, C.yz, dCx.yz, dCy.yz).rgb * tw.x
            + Texture2DSampleGrad(RockBC, RockBCSampler, C.xz, dCx.xz, dCy.xz).rgb * tw.y
            + Texture2DSampleGrad(RockBC, RockBCSampler, C.xy, dCx.xy, dCy.xy).rgb * tw.z;
float rMean = max(dot(Texture2DSampleLevel(RockBC, RockBCSampler, float2(0.5, 0.5), 14.0).rgb, lum), 0.01);
float rockT = dot(lerp(rNear, rFar, far), lum) / rMean;
float warm = saturate(mb * 1.4 - 0.2 + (mv - 0.5) * 0.6);
// Mountain rock: dark grey to brown, with more contrast in the cliff texture, laid down in strata (bands that
// wander up and down the mountain, some of them rusty brown).
float rockD = clamp(lerp(pow(max(rockT, 0.01), 1.35), 1.0, vfar * 0.6), 0.25, 2.6);
float sz = h / 2600.0 + (mb - 0.5) * 2.2 + (mv - 0.5) * 0.7;
float band = 0.5 + 0.5 * sin(sz * 6.2831853);
float rust = smoothstep(0.55, 0.85, 0.5 + 0.5 * sin(sz * 2.7 + 1.3));
float3 rock = lerp(float3(0.135, 0.13, 0.125), float3(0.19, 0.165, 0.135), warm) * lerp(0.8, 1.14, band) * lerp(0.86, 1.1, mv) * rockD;
rock = lerp(rock, rock * float3(0.92, 0.8, 0.66), rust * 0.6);
float3 sandstone = lerp(float3(0.40, 0.24, 0.14), float3(0.48, 0.33, 0.20), warm) * lerp(0.85, 1.15, mv) * clamp(lerp(rockT, 1.0, vfar * 0.7), 0.3, 2.2);
rock = lerp(rock, sandstone, desert);

// Grass: lush meadow, dry gold, forest floor under the trees, alpine turf up high, clover in the hills.
float dry = saturate(dryness + (mb - 0.5) * 0.5 + (mv - 0.5) * 0.3);
float wF = smoothstep(0.3, 0.75, treeCover);
float wA = alpine * (1.0 - wF);
float rest = 1.0 - wF - wA;
float wD = smoothstep(0.3, 0.85, dry) * rest;
rest -= wD;
float wC = saturate(hills * 0.5 + smoothstep(0.6, 0.85, mv) * 0.35) * rest;
float wL = max(rest - wC, 0.0);
// Close round the viewer the 3D lawn stands on this ground (it grows wherever these grasses show). Under it is the
// shaded bottom of the grass, with patches of bare earth here and there (mud under green grass, dry earth under dry
// grass, gritty soil up high). Out where the lawn sinks away into the ground the grass textures take over again.
float lawn = 1.0 - smoothstep(2600.0, 4200.0, dist);
float grassW = wL + wD + wA + wC;
float soilDry = saturate((wD + wA * 0.7) / max(grassW, 0.001));
float3 grass = float3(0.0, 0.0, 0.0);
[branch] if (wL > 0.01) grass += TEX2(G0) * wL;
[branch] if (wD > 0.01) grass += TEX2(G1) * wD;
[branch] if (wA > 0.01) grass += TEX2(G3) * wA;
[branch] if (wC > 0.01) grass += TEX2(G4) * wC;
float patchN = dot(Texture2DSampleGrad(Macro, MacroSampler, B.xy, dBx.xy, dBy.xy).rgb, float3(0.333, 0.333, 0.334));
float bare = smoothstep(0.58, 0.7, patchN + (mv - 0.5) * 0.3) * lawn;
[branch] if (lawn > 0.001 && grassW > 0.01)
{
	float3 soil = lerp(TEX2(M0), TEX2(M1), soilDry);
	soil = lerp(soil, dot(soil, lum) * float3(1.0, 0.97, 0.92) * 1.15, alpine * 0.6);
	float3 grassBase = grass * 0.6;
	grass = lerp(grass, lerp(grassBase, soil * grassW, bare / max(lawn, 0.001)), lawn);
}
float3 meadow = grass;
[branch] if (wF > 0.01) meadow += TEX2(G2) * wF;
meadow *= lerp(0.85, 1.12, mb) * lerp(1.0, 0.72, wF);

// Sand: beach sand, orange desert dunes, white coral sand on the desert islands, wet and dark at the
// waterline and in quicksand, pebbles on the deeper sea floor.
float wet = saturate((120.0 - h) / 240.0);
float wDes = saturate(desert * 1.5) * (1.0 - island);
float wPeb = saturate((-h - 3000.0) / 6000.0);
float3 sand = TEX2(S0);
[branch] if (wDes > 0.01) sand = lerp(sand, TEX2(S1), wDes);
[branch] if (island > 0.01) sand = lerp(sand, TEX2(S3), island);
float wWet = max(wet * (1.0 - wDes * 0.7), quick);
[branch] if (wWet > 0.01) sand = lerp(sand, TEX2(S2) * lerp(1.0, 0.8, quick), wWet * 0.85);
[branch] if (wPeb > 0.01) sand = lerp(sand, TEX2(S4), wPeb);
sand *= lerp(0.9, 1.1, mv);

float3 col = lerp(meadow, sand, sandW);
col = lerp(col, rock, rockW);

// Past the distance where the trees are drawn, woodland shows as dark canopy instead of bare ground.
float trees = smoothstep(0.3, 0.5, treeCover) * (1.0 - rockW) * (1.0 - snowW) * (1.0 - sandW);
float3 canopy = lerp(float3(0.035, 0.065, 0.02), float3(0.02, 0.04, 0.025), smoothstep(30000.0, 60000.0, h)) * lerp(0.7, 1.3, mv);
col = lerp(col, canopy, trees * smoothstep(110000.0, 145000.0, dist));

// Under water: sand except on steep rock faces, which pick up an algae tint.
float under = saturate(-h / 150.0);
float slope = 1.0 - saturate(n.z);
float3 seabed = lerp(sand, rock * float3(0.62, 0.72, 0.6), smoothstep(0.22, 0.42, slope));
col = lerp(col, seabed, under);

// Snow with crisp, broken edges (not a soft blur between the vertices): where it thins out it lies in patches
// following the bumps of the rock, as real snow does.
float sBreak = (mv - 0.5) * 0.55 + (rockT - 1.0) * 0.25 + (mb - 0.5) * 0.3;
float snowC = saturate((snowW - 0.5 + sBreak * 0.45) * 3.2 + 0.5);
float3 snow = float3(0.86, 0.89, 0.93) * lerp(0.92, 1.03, mv);
col = lerp(col, snow, snowC);

// Up close, rock and the soil under the lawn get the bumps of the cliff texture's normal map (triplanar, added to
// the surface normal in each projection's plane).
float3 nOut = n;
float bumps = (rockW + bare * grassW * (1.0 - sandW) * 0.6) * (1.0 - snowC * 0.8) * (1.0 - saturate((dist - 6000.0) / 6000.0)) * (1.0 - under);
[branch] if (bumps > 0.01)
{
	float2 bx = Texture2DSampleGrad(RockN, RockNSampler, B.yz, dBx.yz, dBy.yz).xy * 2.0 - 1.0;
	float2 by = Texture2DSampleGrad(RockN, RockNSampler, B.xz, dBx.xz, dBy.xz).xy * 2.0 - 1.0;
	float2 bz = Texture2DSampleGrad(RockN, RockNSampler, B.xy, dBx.xy, dBy.xy).xy * 2.0 - 1.0;
	float s = 0.8 * bumps;
	float3 nd = float3(n.x, n.y + bx.x * s, n.z + bx.y * s) * tw.x
	          + float3(n.x + by.x * s, n.y, n.z + by.y * s) * tw.y
	          + float3(n.x + bz.x * s, n.y + bz.y * s, n.z) * tw.z;
	nOut = normalize(nd);
}
NormalWS = nOut;

// Caustics: a moving net of light lines on the shallow sea floor (after Dave Hoskins' tileable water caustic).
float depthM = max(-h, 0.0) / 100.0;
if (depthM > 0.0 && depthM < 40.0 && dist < 6000.0)
{
	float2 p = A.xy * 6.2831853 - 250.0;
	float t = T * 0.35 + 23.0;
	float2 i = p;
	float c = 1.0;
	for (int kk = 0; kk < 4; kk++)
	{
		float tt = t * (1.0 - (3.5 / float(kk + 1)));
		i = p + float2(cos(tt - i.x) + sin(tt + i.y), sin(tt - i.y) + cos(tt + i.x));
		c += 1.0 / length(float2(p.x / (sin(i.x + tt) / 0.005), p.y / (cos(i.y + tt) / 0.005)));
	}
	c /= 4.0;
	c = 1.17 - pow(abs(c), 1.4);
	float caust = saturate(pow(abs(c), 8.0));
	float fade = saturate(depthM / 0.6) * exp(-depthM / 18.0) * saturate(n.z) * (1.0 - saturate((dist - 2500.0) / 3500.0));
	col *= 1.0 + caust * 2.5 * fade;
}

// Sunlight loses its red, then its green, on the way down: deep sea floor is dim and blue.
col *= exp(-depthM * float3(0.06, 0.022, 0.014));

float rough = lerp(0.9, 0.95, treeCover);
rough = lerp(rough, 0.88, lawn * grassW); // matt earth and grass (a wet sheen made it look like a swamp)
rough = lerp(rough, lerp(0.92, 0.45, wet), sandW);
rough = lerp(rough, 0.32, quick);
rough = lerp(rough, 0.78, rockW);
rough = lerp(rough, 0.8, under);
rough = lerp(rough, 0.5, snowC);
// After rain the ground is darker and shines; flat ground stays wet longest, steep rock drains.
float rainWet = saturate(RainWet) * (1.0 - snowC) * (1.0 - under) * lerp(0.55, 1.0, saturate(n.z * 1.4 - 0.2));
col *= lerp(1.0, lerp(0.62, 0.8, sandW), rainWet);
rough = lerp(rough, lerp(0.36, 0.5, treeCover), rainWet * 0.85);
Roughness = rough;
return col;
)");
	auto* UV0 = G.Add<UMaterialExpressionTextureCoordinate>();
	UV0->CoordinateIndex = 0;
	auto* UV1 = G.Add<UMaterialExpressionTextureCoordinate>();
	UV1->CoordinateIndex = 1;
	auto* UV2 = G.Add<UMaterialExpressionTextureCoordinate>();
	UV2->CoordinateIndex = 2;
	// Output 0 of the vertex colour node is RGB only; alpha (snow) is output 4.
	auto* VertexColor = G.Add<UMaterialExpressionVertexColor>();
	TArray<FIn> Inputs = {
		{ TEXT("A"), G.FracWorld(400.0) },
		{ TEXT("B"), G.FracWorld(1500.0) },
		{ TEXT("C"), G.FracWorld(12000.0) },
		{ TEXT("D"), G.FracWorld(150000.0) },
		{ TEXT("WP"), G.WorldPos() },
		{ TEXT("Rel"), G.WorldPos(WPT_CameraRelative) },
		{ TEXT("N"), G.Add<UMaterialExpressionVertexNormalWS>() },
		{ TEXT("VC"), VertexColor, 0 },
		{ TEXT("VA"), VertexColor, 4 },
		{ TEXT("UV0"), UV0 },
		{ TEXT("UV1"), UV1 },
		{ TEXT("UV2"), UV2 },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("RockBC"), G.TexObject(LoadAsset<UTexture>(TEXT("/Game/SenseiMaterials/Example/Textures/T_BeachCliff_01_BC.T_BeachCliff_01_BC"))) },
		{ TEXT("RockN"), G.TexObject(LoadAsset<UTexture>(TEXT("/Game/SenseiMaterials/Example/Textures/T_BeachCliff_01_N.T_BeachCliff_01_N"))) },
		{ TEXT("Macro"), G.TexObject(LoadAsset<UTexture>(TEXT("/Game/SenseiMaterials/Textures/T_MacroVariation.T_MacroVariation"))) },
		{ TEXT("RainWet"), G.Weather(TEXT("Wetness")) },
	};
	for (int32 i = 0; i < SandTex.Num(); ++i)
	{
		Inputs.Add({ FName(*FString::Printf(TEXT("S%d"), i)), G.TexObject(SandTex[i]) });
	}
	for (int32 i = 0; i < GrassTex.Num(); ++i)
	{
		Inputs.Add({ FName(*FString::Printf(TEXT("G%d"), i)), G.TexObject(GrassTex[i]) });
	}
	for (int32 i = 0; i < SoilTex.Num(); ++i)
	{
		Inputs.Add({ FName(*FString::Printf(TEXT("M%d"), i)), G.TexObject(SoilTex[i]) });
	}
	UMaterialExpressionCustom* C = G.Custom(TEXT("Ocean world terrain"), Code, CMOT_Float3, Inputs,
		{ { TEXT("Roughness"), CMOT_Float1 }, { TEXT("NormalWS"), CMOT_Float3 } });
	G.Data()->BaseColor.Connect(0, C);
	G.Data()->Roughness.Connect(1, C);
	G.Data()->Normal.Connect(2, C);
	// The terrain chunks are Nanite meshes.
	FinishMaterial(M, true);
	return M;
}

/** One of the painted ground textures (sRGB colour, mipmapped, tiles every 4 m on the terrain). */
UTexture2D* BuildGroundTexture(const FString& Name, const TArray<FColor>& Pixels, int32 Size)
{
	UTexture2D* Tex = CreateOrLoad<UTexture2D>(FString(TextureDir) / Name);
	Tex->PreEditChange(nullptr);
	Tex->Source.Init(Size, Size, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
	Tex->SRGB = true;
	Tex->CompressionSettings = TC_Default;
	Tex->LODGroup = TEXTUREGROUP_World;
	Tex->MipGenSettings = TMGS_FromTextureGroup;
	Tex->PostEditChange();
	SaveAsset(Tex);
	return Tex;
}

UMaterial* BuildWaterMaterial(UTexture2D* WaterNormal)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Water"));
	M->SetShadingModel(MSM_SingleLayerWater);
	FGraph G(M);
	const FString Code = FString(GradHelpers) + TEXT(R"(
float2 u1 = A.xy + T * float2(0.0105, 0.0062);
float2 u2 = B.xy + T * float2(-0.021, 0.029);
float2 u3 = A.yx * 0.31 + T * float2(0.0036, -0.0027);
float3 n1, n2, n3;
n1.xy = Texture2DSampleGrad(WaterN, WaterNSampler, u1, dAx.xy, dAy.xy).xy * 2.0 - 1.0;
n2.xy = Texture2DSampleGrad(WaterN, WaterNSampler, u2, dBx.xy, dBy.xy).xy * 2.0 - 1.0;
n3.xy = Texture2DSampleGrad(WaterN, WaterNSampler, u3, dAx.yx * 0.31, dAy.yx * 0.31).xy * 2.0 - 1.0;
float2 s = n1.xy + n2.xy * 0.7 + n3.xy * 0.8;
// Rougher the stronger the wind; white foam on the steepest ripples in a gale.
s *= Waves;
float foam = saturate((length(s) - 1.05) * 2.2) * Whitecaps * (1.0 - saturate(length(Rel) / 60000.0));
// Calmer looking far away (the detail averages out) and up close the full ripples.
s *= lerp(1.0, 0.3, saturate(length(Rel) / 150000.0));
// The sky mirrored at grazing angles (Fresnel), so the sea reads blue towards the horizon even where the
// reflection passes find nothing to reflect.
float3 nW = normalize(float3(s * 0.35, 1.0));
float ndv = saturate(dot(nW, normalize(V)));
SkyRefl = lerp(SkyReflection.rgb * (0.02 + 0.98 * pow(1.0 - ndv, 5.0)), float3(0.75, 0.78, 0.8), foam * 0.75);
return normalize(float3(s, 1.0));
)");
	UMaterialExpressionCustom* Normal = G.Custom(TEXT("Water ripples"), Code, CMOT_Float3, {
		{ TEXT("A"), G.FracWorld(1900.0) },
		{ TEXT("B"), G.FracWorld(560.0) },
		{ TEXT("Rel"), G.WorldPos(WPT_CameraRelative) },
		{ TEXT("V"), G.Add<UMaterialExpressionCameraVectorWS>() },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("WaterN"), G.TexObject(WaterNormal) },
		{ TEXT("SkyReflection"), G.Vector(TEXT("SkyReflection"), FLinearColor(0.25f, 0.38f, 0.6f)) },
		{ TEXT("Waves"), G.Weather(TEXT("Waves")) },
		{ TEXT("Whitecaps"), G.Weather(TEXT("Whitecaps")) },
	}, { { TEXT("SkyRefl"), CMOT_Float3 } });
	G.Data()->Normal.Connect(0, Normal);
	// Through the surface colour (lit like foam would be), not Emissive: with Substrate, an emissive input on a
	// single layer water material makes a second water node and the material fails to compile.
	G.Data()->BaseColor.Connect(1, Normal);
	G.Data()->Roughness.Connect(0, G.Scalar(TEXT("Roughness"), 0.035f));
	G.Data()->Specular.Connect(0, G.Scalar(TEXT("Specular"), 0.5f));

	auto* Out = G.Add<UMaterialExpressionSingleLayerWaterMaterialOutput>(-200);
	// Coefficients per metre: blue-green tropical water that stays clear for a few tens of metres.
	Out->ScatteringCoefficients.Connect(0, G.Vector(TEXT("Scattering"), FLinearColor(0.012f, 0.045f, 0.05f)));
	Out->AbsorptionCoefficients.Connect(0, G.Vector(TEXT("Absorption"), FLinearColor(0.32f, 0.075f, 0.045f)));
	Out->PhaseG.Connect(0, G.Scalar(TEXT("PhaseG"), 0.2f));
	FinishMaterial(M, false);
	return M;
}

// ---------------------------------------------------------------------------------------------------------
// Weather
// ---------------------------------------------------------------------------------------------------------

/**
 * MPC_OW_Weather: what UOceanWeather tells the materials every frame. Existing parameters keep their ids (the
 * materials refer to them by id).
 */
UMaterialParameterCollection* BuildWeatherCollection()
{
	UMaterialParameterCollection* C = CreateOrLoad<UMaterialParameterCollection>(FString(MaterialDir) / TEXT("MPC_OW_Weather"));
	C->PreEditChange(nullptr);
	auto Scalar = [C](const TCHAR* Name, float Default)
	{
		FCollectionScalarParameter* P = C->ScalarParameters.FindByPredicate([Name](const FCollectionScalarParameter& X) { return X.ParameterName == Name; });
		if (!P)
		{
			P = &C->ScalarParameters.AddDefaulted_GetRef();
			P->ParameterName = Name;
			P->Id = FGuid::NewGuid();
		}
		P->DefaultValue = Default;
	};
	auto Vector = [C](const TCHAR* Name, const FLinearColor& Default)
	{
		FCollectionVectorParameter* P = C->VectorParameters.FindByPredicate([Name](const FCollectionVectorParameter& X) { return X.ParameterName == Name; });
		if (!P)
		{
			P = &C->VectorParameters.AddDefaulted_GetRef();
			P->ParameterName = Name;
			P->Id = FGuid::NewGuid();
		}
		P->DefaultValue = Default;
	};
	// Wind: which way it blows (xy), how hard the plants sway (1 = a moderate breeze), the sway's clock, gusts 0..1.
	Vector(TEXT("WindDir"), FLinearColor(0.94f, 0.33f, 0.f, 0.f));
	Scalar(TEXT("WindAmp"), 1.f);
	Scalar(TEXT("WindPhase"), 0.f);
	Scalar(TEXT("Gust"), 0.f);
	// The ground after rain (0..1), the sea's ripples (1 = as before) and whitecaps (0..1).
	Scalar(TEXT("Wetness"), 0.f);
	Scalar(TEXT("Waves"), 1.f);
	Scalar(TEXT("Whitecaps"), 0.f);
	// Clouds: share of the sky, drift (km), greyness, storm towers.
	Scalar(TEXT("CloudCover"), 0.3f);
	Vector(TEXT("CloudOffset"), FLinearColor(0.f, 0.f, 0.f, 0.f));
	Scalar(TEXT("CloudDark"), 0.f);
	Scalar(TEXT("CloudStorm"), 0.f);
	// Rain round the camera: where the drops' pattern starts (box units, w = camera height), their velocity (cm/s,
	// w = 0 rain, 1 snow, 2 sand), the box (cm), how many show, how bright they are.
	Vector(TEXT("PrecipOrigin"), FLinearColor(0.f, 0.f, 0.f, 0.f));
	Vector(TEXT("PrecipVel"), FLinearColor(0.f, 0.f, -950.f, 0.f));
	Vector(TEXT("PrecipBox"), FLinearColor(3600.f, 3600.f, 2400.f, 0.f));
	Scalar(TEXT("PrecipAmount"), 0.f);
	Scalar(TEXT("PrecipLight"), 0.4f);
	C->PostEditChange();
	SaveAsset(C);
	return C;
}

/** Where the clouds are, seen from above (linear, tiling, uncompressed so its even spread of values holds). */
UTexture2D* BuildCloudCoverTexture()
{
	const int32 Size = 512;
	TArray<FColor> Pixels;
	ProcTextures::CloudCover(Size, Pixels);
	UTexture2D* Tex = CreateOrLoad<UTexture2D>(FString(TextureDir) / TEXT("T_OW_CloudCover"));
	Tex->PreEditChange(nullptr);
	Tex->Source.Init(Size, Size, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
	Tex->SRGB = false;
	Tex->CompressionSettings = TC_VectorDisplacementmap;
	Tex->LODGroup = TEXTUREGROUP_World;
	Tex->MipGenSettings = TMGS_FromTextureGroup;
	Tex->PostEditChange();
	SaveAsset(Tex);
	return Tex;
}

/** The 3D noise the cloud shapes are carved from (128^3, linear, tiling). */
UVolumeTexture* BuildCloudNoiseTexture()
{
	const int32 Size = 128;
	TArray<FColor> Voxels;
	ProcTextures::CloudNoise(Size, Voxels);
	UVolumeTexture* Tex = CreateOrLoad<UVolumeTexture>(FString(TextureDir) / TEXT("VT_OW_CloudNoise"));
	Tex->PreEditChange(nullptr);
	Tex->UpdateSourceFromFunction([&Voxels, Size](int32 X, int32 Y, int32 Z, void* Out)
	{
		*static_cast<FColor*>(Out) = Voxels[(Z * Size + Y) * Size + X];
	}, Size, Size, Size, TSF_BGRA8);
	Tex->SRGB = false;
	Tex->CompressionSettings = TC_VectorDisplacementmap;
	Tex->MipGenSettings = TMGS_NoMipmaps;
	Tex->PostEditChange();
	SaveAsset(Tex);
	return Tex;
}

/**
 * The volumetric clouds: heaps of cumulus where the cloud map passes the weather's cover, carved from Perlin-Worley
 * noise, drifting with the wind; a grey deck when the sky is overcast and towering dark clouds in a storm. The
 * shapes live in a layer from 1.4 km up (UOceanWeather sets the layer).
 */
UMaterial* BuildCloudMaterial(UTexture2D* Cover, UVolumeTexture* Noise)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Clouds"));
	M->MaterialDomain = MD_Volume;
	M->BlendMode = BLEND_Additive;
	M->SetShadingModel(MSM_DefaultLit);
	FGraph G(M);
	auto* Attr = G.Add<UMaterialExpressionCloudSampleAttribute>();
	// The weather's values come as the material's own parameters (UOceanWeather sets them on its instance): the cloud
	// pass does not see material parameter collections.
	UMaterialExpression* CoverP = G.Scalar(TEXT("CloudCover"), 0.3f);
	UMaterialExpression* OffsetP = G.Vector(TEXT("CloudOffset"), FLinearColor(0.f, 0.f, 0.f, 0.f));
	UMaterialExpression* StormP = G.Scalar(TEXT("CloudStorm"), 0.f);
	// Where clouds can be at all (cheap: the cloud map and the height profile). The renderer skips the full
	// material wherever this is 0.
	const TCHAR* Presence = TEXT(R"(
float3 km = P * 0.00001;
float2 w = km.xy - Offset.xy;
float h = saturate(Alt);
// (The big fields' values are spread evenly over 0..1, so the clouds cover about Cover of the sky; the smaller ones
// only nudge them, which keeps that spread.)
float field = saturate(Texture2DSampleLevel(CoverTex, CoverTexSampler, w / 41.0, 0).r + (Texture2DSampleLevel(CoverTex, CoverTexSampler, w / 11.3 + 0.31, 0).g - 0.5) * 0.3);
float cov = saturate(Cover);
float pres = smoothstep(1.0 - cov - 0.22, 1.0 - cov + 0.22, field);
pres = max(pres, smoothstep(0.82, 1.0, cov));
// Fair-weather clouds are low heaps; taller where the field is strong, towering in a storm. The density thins
// towards each cloud's own top, which rounds the heaps off.
float top = saturate(0.15 + 0.45 * pres + Storm * 0.4 * pres);
float profile = smoothstep(0.0, 0.07, h) * (1.0 - smoothstep(top * 0.3, top, h));
)");
	UMaterialExpressionCustom* Conservative = G.Custom(TEXT("Where clouds can be"), FString(Presence) + TEXT("return pres * profile;"), CMOT_Float1, {
		{ TEXT("P"), G.WorldPos() },
		{ TEXT("Alt"), Attr, 2 },
		{ TEXT("CoverTex"), G.TexObject(Cover) },
		{ TEXT("Cover"), CoverP },
		{ TEXT("Offset"), OffsetP },
		{ TEXT("Storm"), StormP },
	});
	UMaterialExpressionCustom* Density = G.Custom(TEXT("Clouds"), FString(Presence) + TEXT(R"(
Albedo = float3(0.0, 0.0, 0.0);
if (pres * profile <= 0.001)
{
	return float3(0.0, 0.0, 0.0);
}
// Billows: Perlin-Worley noise shaped by the height profile, then cut off where the cover is thin (so the edges
// and tops come out as round heaps), the thin parts frayed by finer Worley noise.
float3 q = float3(w / 9.0, km.z / 4.0);
float n = Texture3DSampleLevel(NoiseTex, NoiseTexSampler, q, 0).r;
float d = saturate((n * profile - (1.0 - pres)) / max(pres, 0.05));
float e = Texture3DSampleLevel(NoiseTex, NoiseTexSampler, float3(w / 2.3, km.z / 1.7) + float3(0.0, 0.0, Offset.x * 0.02), 0).g;
d = saturate(d - (1.0 - e) * 0.35 * (1.0 - d));
// White and soft in fair weather, greyer and thicker under a storm.
float alb = lerp(0.98, 0.8, Dark) * lerp(1.0 - 0.2 * Dark, 1.0, h);
Albedo = float3(alb, alb, alb);
return d * Ext * lerp(1.0, 1.6, Dark) * float3(1.0, 1.0, 1.0);
)"), CMOT_Float3, {
		{ TEXT("P"), G.WorldPos() },
		{ TEXT("Alt"), Attr, 2 },
		{ TEXT("CoverTex"), G.TexObject(Cover) },
		{ TEXT("NoiseTex"), G.TexObject(Noise) },
		{ TEXT("Cover"), CoverP },
		{ TEXT("Offset"), OffsetP },
		{ TEXT("Storm"), StormP },
		{ TEXT("Dark"), G.Scalar(TEXT("CloudDark"), 0.f) },
		{ TEXT("Ext"), G.Scalar(TEXT("Extinction"), 0.02f) },
	}, { { TEXT("Albedo"), CMOT_Float3 } });
	G.Data()->SubsurfaceColor.Connect(0, Density); // a volume material's extinction (per metre)
	G.Data()->BaseColor.Connect(1, Density);       // its albedo
	auto* Out = G.Add<UMaterialExpressionVolumetricAdvancedMaterialOutput>(-200);
	Out->ConservativeDensity.Connect(0, Conservative);
	// Bright silver linings looking towards the sun, a softer glow looking away; light bouncing inside the clouds.
	Out->ConstPhaseG = 0.6f;
	Out->ConstPhaseG2 = -0.3f;
	Out->ConstPhaseBlend = 0.5f;
	Out->MultiScatteringApproximationOctaveCount = 2;
	Out->ConstMultiScatteringContribution = 0.5f;
	Out->ConstMultiScatteringOcclusion = 0.5f;
	Out->ConstMultiScatteringEccentricity = 0.5f;
	Out->bGrayScaleMaterial = true;
	bool bNeedsRecompile = false;
	UMaterialEditingLibrary::SetMaterialUsage(M, MATUSAGE_VolumetricCloud, bNeedsRecompile);
	FinishMaterial(M, false);
	return M;
}

/**
 * Rain streaks, snowflakes and blown sand. The mesh (made at run time by UOceanWeather) is thousands of quads, each
 * squashed to a point at its own spot in a 1 m box; this material wraps the spots round a box about the camera as
 * they fall with the weather's velocity, and opens each quad out into a streak along its path (rain, sand) or a
 * little flake facing the camera (snow).
 */
UMaterial* BuildPrecipMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Precip"));
	M->BlendMode = BLEND_Translucent;
	M->SetShadingModel(MSM_Unlit);
	M->TwoSided = true;
	M->bEnableResponsiveAA = true;
	FGraph G(M);
	auto* UV0 = G.Add<UMaterialExpressionTextureCoordinate>();
	UV0->CoordinateIndex = 0;
	auto* UV1 = G.Add<UMaterialExpressionTextureCoordinate>();
	UV1->CoordinateIndex = 1;
	UMaterialExpression* Vel = G.Weather(TEXT("PrecipVel"));
	UMaterialExpression* Box = G.Weather(TEXT("PrecipBox"));
	UMaterialExpressionCustom* Move = G.Custom(TEXT("Drops falling round the camera"), TEXT(R"(
float kind = Vel.w;
float3 B = max(Box.xyz, float3(1.0, 1.0, 1.0));
float2 c = UV - 0.5;                      // this corner of the drop's quad
float r = R.x;
// The drop's own spot (0..1 in the box), carried along by the fall and wrapped round the camera.
float3 s = LP / 100.0 + 0.5;
float3 rel = frac(s + Origin.xyz + 0.5) - 0.5;
float3 ctr = rel * B;                     // from the camera
if (kind > 0.5 && kind < 1.5)
{
	// Snowflakes flutter as they fall.
	ctr += float3(sin(T * (0.9 + r) + r * 40.0), cos(T * (0.7 + r * 0.8) + r * 23.0), 0.0) * 18.0;
}
float d = max(length(ctr), 1.0);
float3 view = ctr / d;
float3 pos;
if (kind > 0.5 && kind < 1.5)
{
	float3 right = normalize(cross(view, float3(0.0, 0.0, 1.0)) + float3(1e-4, 0.0, 0.0));
	float3 up = cross(right, view);
	float size = max(1.8 + r * 1.6, d * 0.0024);
	pos = ctr + (right * c.x + up * c.y) * size;
}
else
{
	float speed = max(length(Vel.xyz), 1.0);
	float3 axis = Vel.xyz / speed;
	float len = kind < 0.5 ? clamp(speed * 0.085, 40.0, 130.0) * (0.75 + 0.5 * r) : 22.0 + 20.0 * r;
	float wid = max(kind < 0.5 ? 1.1 : 0.9, d * 0.003);
	float3 side = cross(axis, view);
	side /= max(length(side), 1e-3);
	pos = ctr + axis * (c.y * len) + side * (c.x * wid);
}
// As many drops as the rain is heavy (the rest shrink to nothing), and none under the sea.
float show = step(R.y, Amount) * step(-Origin.w, ctr.z);
pos = lerp(ctr, pos, show);
return pos - Rel;
)"), CMOT_Float3, {
		{ TEXT("UV"), UV0 },
		{ TEXT("R"), UV1 },
		{ TEXT("LP"), G.Add<UMaterialExpressionLocalPosition>() },
		{ TEXT("Rel"), G.WorldPos(WPT_CameraRelativeNoOffsets) },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("Origin"), G.Weather(TEXT("PrecipOrigin")) },
		{ TEXT("Vel"), Vel },
		{ TEXT("Box"), Box },
		{ TEXT("Amount"), G.Weather(TEXT("PrecipAmount")) },
	});
	UMaterialExpressionCustom* Look = G.Custom(TEXT("Streak, flake or grain"), TEXT(R"(
float kind = Vel.w;
float2 c = UV - 0.5;
float a;
if (kind > 0.5 && kind < 1.5)
{
	a = saturate(1.0 - length(c) * 2.0);
	a = sqrt(a);
}
else
{
	a = saturate(1.0 - abs(c.x) * 1.6) * sin(saturate(c.y + 0.5) * 3.14159);
}
// Not right in front of the eye, fading out towards the sides of the box.
float d = length(Rel);
a *= saturate((d - 40.0) / 120.0);
float3 B = max(Box.xyz, float3(1.0, 1.0, 1.0));
float edge = max(abs(Rel.x) / B.x, abs(Rel.y) / B.y) * 2.0;
a *= 1.0 - smoothstep(0.65, 1.0, edge);
a *= 1.0 - smoothstep(0.7, 1.0, abs(Rel.z) / B.z * 2.0);
float3 col = kind < 0.5 ? float3(0.85, 0.9, 0.98) : (kind < 1.5 ? float3(1.7, 1.75, 1.85) : float3(0.95, 0.74, 0.5));
float op = kind < 0.5 ? 0.45 : (kind < 1.5 ? 0.9 : 0.4);
Opacity = a * op;
// The same brightness on screen whatever the eye has got used to: Light sets it (dim at night).
return col * Light / max(Exposure, 1e-6);
)"), CMOT_Float3, {
		{ TEXT("UV"), UV0 },
		{ TEXT("Rel"), G.WorldPos(WPT_CameraRelative) },
		{ TEXT("Vel"), Vel },
		{ TEXT("Box"), Box },
		{ TEXT("Light"), G.Weather(TEXT("PrecipLight")) },
		{ TEXT("Exposure"), G.Add<UMaterialExpressionEyeAdaptation>() },
	}, { { TEXT("Opacity"), CMOT_Float1 } });
	G.Data()->WorldPositionOffset.Connect(0, Move);
	G.Data()->EmissiveColor.Connect(0, Look);
	G.Data()->Opacity.Connect(1, Look);
	FinishMaterial(M, false);
	return M;
}

/** The sea surface seen from below: Snell's window of bright sky overhead, the dark sea mirrored around it. */
UMaterial* BuildWaterUndersideMaterial(UTexture2D* WaterNormal)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_WaterUnderside"));
	M->SetShadingModel(MSM_Unlit);
	FGraph G(M);
	const FString Code = FString(GradHelpers) + TEXT(R"(
float2 u1 = A.xy + T * float2(0.0105, 0.0062);
float2 u2 = B.xy + T * float2(-0.021, 0.029);
float2 s = (Texture2DSampleGrad(WaterN, WaterNSampler, u1, dAx.xy, dAy.xy).xy * 2.0 - 1.0)
         + (Texture2DSampleGrad(WaterN, WaterNSampler, u2, dBx.xy, dBy.xy).xy * 2.0 - 1.0) * 0.7;
float3 nrm = normalize(float3(s * 0.5, 1.0));
float3 ray = -normalize(V);                 // from the camera up to the surface
float c = saturate(dot(ray, nrm));
// Past about 49 degrees from straight up, light can't get out: the surface mirrors the water below.
float window = smoothstep(0.58, 0.72, c);
float3 sky = SkyColor.rgb * lerp(0.7, 1.3, saturate(s.x * 0.35 + 0.5));
return lerp(DeepColor.rgb, sky, window) * Brightness;
)");
	UMaterialExpressionCustom* C = G.Custom(TEXT("Underside of the sea surface"), Code, CMOT_Float3, {
		{ TEXT("A"), G.FracWorld(1900.0) },
		{ TEXT("B"), G.FracWorld(560.0) },
		{ TEXT("V"), G.Add<UMaterialExpressionCameraVectorWS>() },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("WaterN"), G.TexObject(WaterNormal) },
		{ TEXT("SkyColor"), G.Vector(TEXT("SkyColor"), FLinearColor(0.55f, 0.85f, 1.0f)) },
		{ TEXT("DeepColor"), G.Vector(TEXT("DeepColor"), FLinearColor(0.012f, 0.06f, 0.07f)) },
		{ TEXT("Brightness"), G.Scalar(TEXT("Brightness"), 1.2f) },
	});
	G.Data()->EmissiveColor.Connect(0, C);
	FinishMaterial(M, false);
	return M;
}

UMaterial* BuildUnderwaterMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Underwater"));
	M->MaterialDomain = MD_PostProcess;
	M->BlendableLocation = BL_SceneColorBeforeDOF;
	FGraph G(M);
	auto* Scene = G.Add<UMaterialExpressionSceneTexture>();
	Scene->SceneTextureId = PPI_PostProcessInput0;
	auto* Depth = G.Add<UMaterialExpressionSceneTexture>();
	Depth->SceneTextureId = PPI_SceneDepth;
	const FString Code = TEXT(R"(
float d = min(Depth.r, 2000000.0) / 100.0;
float3 viewDir = -normalize(V);
float light = exp(-max(CameraDepth, 0.0) / 4500.0);
float up = saturate(viewDir.z * 0.5 + 0.5);
// Water colour seen through the haze: bright towards the surface, dark blue looking down, darker the deeper you are.
float3 fogCol = float3(0.020, 0.115, 0.135) * lerp(0.25, 1.8, up * up) * (0.06 + 0.94 * light) * Brightness * Exposure;
float3 absorb = exp(-d * float3(0.30, 0.07, 0.05));
float fog = 1.0 - exp(-d * Density);
return lerp(Scene.rgb * absorb, fogCol, fog);
)");
	UMaterialExpressionCustom* C = G.Custom(TEXT("Underwater haze"), Code, CMOT_Float3, {
		{ TEXT("Scene"), Scene },
		{ TEXT("Depth"), Depth },
		{ TEXT("V"), G.Add<UMaterialExpressionCameraVectorWS>() },
		{ TEXT("CameraDepth"), G.Scalar(TEXT("CameraDepth"), 0.f) },
		{ TEXT("Density"), G.Scalar(TEXT("Density"), 0.045f) },
		{ TEXT("Brightness"), G.Scalar(TEXT("Brightness"), 1.f) },
		{ TEXT("Exposure"), G.Add<UMaterialExpressionEyeAdaptation>() },
	});
	G.Data()->EmissiveColor.Connect(0, C);
	FinishMaterial(M, false);
	return M;
}

/**
 * The night sky's stars, on a huge dome kept round the camera (see UOceanSkyCycle): a few bright stars and many faint
 * ones, tinted blue-white to orange, twinkling a little, turning round the pole with the time of day. Added to the sky
 * by the amount the Night parameter says (0 by day).
 */
UMaterial* BuildStarMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Stars"));
	M->SetShadingModel(MSM_Unlit);
	M->BlendMode = BLEND_Additive;
	M->TwoSided = true;
	FGraph G(M);
	const FString Code = TEXT(R"(
float3 d = -normalize(V);
// Turn the sky round the pole (Rodrigues' rotation).
float3 ax = normalize(Axis.xyz);
float c = cos(Angle), s = sin(Angle);
d = d * c + cross(ax, d) * s + ax * dot(ax, d) * (1.0 - c);
float3 col = float3(0.0, 0.0, 0.0);
[unroll] for (int layer = 0; layer < 3; layer++)
{
	float scale = layer == 0 ? 60.0 : (layer == 1 ? 140.0 : 320.0);
	float keep = layer == 0 ? 0.08 : (layer == 1 ? 0.12 : 0.18);
	float3 p = d * scale + layer * 17.31;
	float3 cell = floor(p);
	float3 f = p - cell;
	float h = frac(sin(dot(cell, float3(127.1, 311.7, 74.7))) * 43758.5453);
	if (h < keep)
	{
		float3 jit = frac(sin(cell * float3(12.9898, 78.233, 37.719) + h * 91.7) * 43758.5453) * 0.6 + 0.2;
		float pix = max(length(fwidth(p)), 1e-4);
		float r = max(pix * 0.9, 0.035);
		float b = saturate(1.0 - length(f - jit) / r);
		b = b * b * (0.035 * 0.035) / (r * r);                  // the same light however small it is drawn
		float mag = layer == 0 ? 5.0 : (layer == 1 ? 1.8 : 0.7);
		float tw = 0.75 + 0.25 * sin(T * (2.0 + h * 9.0) + h * 40.0);
		float t = frac(h * 37.0);
		float3 tint = t < 0.25 ? float3(0.75, 0.85, 1.0) : (t > 0.85 ? float3(1.0, 0.78, 0.55) : float3(1.0, 0.97, 0.92));
		col += tint * b * mag * tw;
	}
}
// A faint glow of the many stars too dim to see one by one, in a broad band across the sky.
float band = exp(-pow(dot(d, normalize(float3(0.3, -0.5, 0.81))) / 0.22, 2.0));
col += float3(0.10, 0.11, 0.15) * band * 0.25;
// Stars fade into the haze towards the horizon.
col *= smoothstep(-0.02, 0.25, -normalize(V).z);
return col * Night / max(Exposure, 1e-6) * 0.12;
)");
	UMaterialExpressionCustom* C = G.Custom(TEXT("Stars"), Code, CMOT_Float3, {
		{ TEXT("V"), G.Add<UMaterialExpressionCameraVectorWS>() },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("Night"), G.Scalar(TEXT("Night"), 0.f) },
		{ TEXT("Angle"), G.Scalar(TEXT("Angle"), 0.f) },
		{ TEXT("Axis"), G.Vector(TEXT("Axis"), FLinearColor(0.f, 0.f, 1.f)) },
		{ TEXT("Exposure"), G.Add<UMaterialExpressionEyeAdaptation>() },
	});
	G.Data()->EmissiveColor.Connect(0, C);
	FinishMaterial(M, false);
	return M;
}

/**
 * Plants, bark and coral: vertex colour albedo with an optional detail texture (bark, leaf veins) and its normal map,
 * wind / current sway from vertex alpha, soft light through leaves. Per instance, every tree comes out a little
 * different: a warmer or cooler, lighter or darker colour, now and then one already turning, and a gentle lean or
 * bend of the whole tree in its own direction.
 */
UMaterial* BuildVegetationMaterial(UTexture2D* NeutralDetail, UTexture2D* FlatNormal)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Vegetation"));
	M->SetShadingModel(MSM_TwoSidedFoliage);
	M->MaxWorldPositionOffsetDisplacement = 300.f;
	FGraph G(M);
	auto* VC = G.Add<UMaterialExpressionVertexColor>();
	auto* UV = G.Add<UMaterialExpressionTextureCoordinate>();
	auto* Detail = G.Add<UMaterialExpressionTextureSampleParameter2D>();
	Detail->ParameterName = TEXT("DetailTex");
	Detail->Texture = NeutralDetail;
	Detail->SamplerType = SAMPLERTYPE_LinearColor;
	Detail->Coordinates.Connect(0, UV);
	auto* DetailN = G.Add<UMaterialExpressionTextureSampleParameter2D>();
	DetailN->ParameterName = TEXT("DetailNormal");
	DetailN->Texture = FlatNormal;
	DetailN->SamplerType = SAMPLERTYPE_Normal;
	DetailN->Coordinates.Connect(0, UV);
	UMaterialExpression* Strength = G.Scalar(TEXT("DetailStrength"), 0.f);
	UMaterialExpression* Random = G.Add<UMaterialExpressionPerInstanceRandom>();

	UMaterialExpressionCustom* Surface = G.Custom(TEXT("Vertex colour albedo"), TEXT(R"(
float r1 = R, r2 = frac(R * 7.31), r3 = frac(R * 13.17), r4 = frac(R * 29.71);
float3 c = pow(saturate(VC), 2.2) * Tint.rgb * lerp(0.85, 1.15, r1);
// Bark furrows, leaf veins: the detail texture is 0.5 where it keeps the colour as it is.
c *= lerp(1.0, Detail.r * 2.0, DetailStrength);
// Every tree a little different: some yellower, some bluer, and now and then one already turning.
float3 warm = c * float3(1.22, 1.06, 0.72);
float3 cool = c * float3(0.86, 0.98, 1.14);
c = lerp(c, r2 > 0.5 ? warm : cool, abs(r2 - 0.5) * 2.0 * HueVar);
float autumn = step(1.0 - Autumn, r4);
c = lerp(c, dot(c, float3(0.3, 0.59, 0.11)) * float3(2.3, 1.15, 0.3), autumn * (0.55 + 0.35 * r3));
// Under the sea, sunlight loses its red, then its green, on the way down.
c *= exp(-max(-WP.z, 0.0) / 100.0 * float3(0.06, 0.022, 0.014));
Subsurface = c * SSS;
return c;
)"), CMOT_Float3, {
		{ TEXT("VC"), VC, 0 },
		{ TEXT("WP"), G.WorldPos() },
		{ TEXT("R"), Random },
		{ TEXT("Detail"), Detail },
		{ TEXT("DetailStrength"), Strength },
		{ TEXT("Tint"), G.Vector(TEXT("Tint"), FLinearColor(1.f, 1.f, 1.f)) },
		{ TEXT("SSS"), G.Scalar(TEXT("Subsurface"), 0.5f) },
		{ TEXT("HueVar"), G.Scalar(TEXT("HueVariation"), 0.f) },
		{ TEXT("Autumn"), G.Scalar(TEXT("Autumn"), 0.f) },
	}, { { TEXT("Subsurface"), CMOT_Float3 } });

	UMaterialExpressionCustom* NormalBlend = G.Custom(TEXT("Detail normal"), TEXT(R"(
return normalize(lerp(float3(0.0, 0.0, 1.0), N, DetailStrength));
)"), CMOT_Float3, {
		{ TEXT("N"), DetailN },
		{ TEXT("DetailStrength"), Strength },
	});

	// The vertex's height above its mesh's base, turned into world space with the instance (its scale, tilt and turn).
	UMaterialExpression* LocalPos = G.Add<UMaterialExpressionLocalPosition>();
	UMaterialExpressionCustom* LocalUp = G.Custom(TEXT("Height above the base"), TEXT("return float3(0.0, 0.0, LP.z);"), CMOT_Float3, { { TEXT("LP"), LocalPos } });
	auto* LocalUpWS = G.Add<UMaterialExpressionTransform>();
	LocalUpWS->TransformSourceType = TRANSFORMSOURCE_Local;
	LocalUpWS->TransformType = TRANSFORM_World;
	LocalUpWS->Input.Connect(0, LocalUp);

	UMaterialExpressionCustom* Wind = G.Custom(TEXT("Wind and current sway, per-tree bend"), TEXT(R"(
float ph = (P.x * 3.0 + P.y * 2.0) * 6.2831853;
// Above the sea the weather's wind: its direction, its strength (WindAmp 1 is a moderate breeze) and its gusts,
// rolling across the land. Under the sea the plants keep the slow sway of the current.
float under = saturate(-WZ / 100.0);
float amp = lerp(WindAmp, 1.0, under);
float t = lerp(Phase, T, under) * Speed;
float roll = sin(t * 0.37 + ph * 0.3) * 0.5 + 0.5;
float gust = lerp(saturate(roll * 0.45 + Gust * 0.75), roll, under);
float sway = (sin(t + ph) * 0.55 + sin(t * 2.31 + ph * 1.7) * 0.2 + Lean * amp) * (0.5 + gust) * amp;
float flutter = sin(t * 6.7 + (P.x * 997.0 + P.y * 761.0 + P.z * 613.0) * 6.2831853) * Flutter * min(amp, 2.0);
float2 wd = lerp(WindDir.xy, float2(1.0, 0.35), under);
float3 dir = normalize(float3(wd, 0.0) + float3(1e-4, 0.0, 0.0));
float3 side = float3(-dir.y, dir.x, 0.0);
// Each tree grows with its own gentle bend: more the higher up, in a direction of its own.
float h = max(LP.z, 0.0) / 1000.0;
float ang = frac(R * 3.71) * 6.2831853;
float bendAmt = min(Bend * (0.3 + 0.7 * frac(R * 17.3)) * h * h, 180.0);
float3 bend = float3(cos(ang), sin(ang), 0.0) * bendAmt;
float3 offset = (dir * sway + side * flutter + float3(0.0, 0.0, flutter * 0.6)) * Strength * A + bend;
// Grass and small plants sink into the ground over the last stretch before they stop being drawn, instead of
// vanishing all at once in a ring round the viewer (LZ is the vertex's height above the instance's base, in world space).
float shrink = ShrinkEnd > ShrinkStart ? saturate((length(Rel) - ShrinkStart) / (ShrinkEnd - ShrinkStart)) : 0.0;
return offset * (1.0 - shrink) - LZ * shrink;
)"), CMOT_Float3, {
		{ TEXT("P"), G.FracWorld(5000.0, WPT_ExcludeAllShaderOffsets) },
		{ TEXT("A"), VC, 4 },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("R"), Random },
		{ TEXT("LP"), LocalPos },
		{ TEXT("LZ"), LocalUpWS },
		{ TEXT("Rel"), G.WorldPos(WPT_CameraRelativeNoOffsets) },
		{ TEXT("ShrinkStart"), G.Scalar(TEXT("ShrinkStart"), 0.f) },
		{ TEXT("ShrinkEnd"), G.Scalar(TEXT("ShrinkEnd"), 0.f) },
		{ TEXT("Strength"), G.Scalar(TEXT("WindStrength"), 20.f) },
		{ TEXT("Speed"), G.Scalar(TEXT("WindSpeed"), 1.2f) },
		{ TEXT("Lean"), G.Scalar(TEXT("WindLean"), 0.3f) },
		{ TEXT("Flutter"), G.Scalar(TEXT("Flutter"), 0.12f) },
		{ TEXT("Bend"), G.Scalar(TEXT("Bend"), 0.f) },
		{ TEXT("WZ"), G.WorldPos(WPT_ExcludeAllShaderOffsets) },
		{ TEXT("WindDir"), G.Weather(TEXT("WindDir")) },
		{ TEXT("WindAmp"), G.Weather(TEXT("WindAmp")) },
		{ TEXT("Phase"), G.Weather(TEXT("WindPhase")) },
		{ TEXT("Gust"), G.Weather(TEXT("Gust")) },
	});
	G.Data()->BaseColor.Connect(0, Surface);
	G.Data()->SubsurfaceColor.Connect(1, Surface);
	G.Data()->Normal.Connect(0, NormalBlend);
	G.Data()->Roughness.Connect(0, G.Scalar(TEXT("Roughness"), 0.6f));
	G.Data()->Specular.Connect(0, G.Scalar(TEXT("Specular"), 0.35f));
	G.Data()->WorldPositionOffset.Connect(0, Wind);
	FinishMaterial(M, true);
	return M;
}

/** A bark or leaf detail map (linear grey) or its normal map. */
UTexture2D* BuildDetailTexture(const FString& Name, const TArray<FColor>& Pixels, int32 Size, bool bNormal, bool bClamp)
{
	UTexture2D* Tex = CreateOrLoad<UTexture2D>(FString(TextureDir) / Name);
	Tex->PreEditChange(nullptr);
	Tex->Source.Init(Size, Size, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
	Tex->SRGB = false;
	Tex->CompressionSettings = bNormal ? TC_Normalmap : TC_Default;
	Tex->LODGroup = bNormal ? TEXTUREGROUP_WorldNormalMap : TEXTUREGROUP_World;
	Tex->AddressX = bClamp ? TA_Clamp : TA_Wrap;
	Tex->AddressY = bClamp ? TA_Clamp : TA_Wrap;
	Tex->MipGenSettings = TMGS_FromTextureGroup;
	Tex->PostEditChange();
	SaveAsset(Tex);
	return Tex;
}

UMaterial* BuildGlowMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Glow"));
	FGraph G(M);
	auto* VC = G.Add<UMaterialExpressionVertexColor>();
	UMaterialExpressionCustom* C = G.Custom(TEXT("Bioluminescence"), TEXT(R"(
float3 c = pow(saturate(VC), 2.2);
float pulse = 0.7 + 0.3 * sin(T * 1.7 + (P.x + P.y) * 6.2831853 * 7.0);
Emissive = c * A * Glow * pulse;
return c * 0.35;
)"), CMOT_Float3, {
		{ TEXT("VC"), VC, 0 },
		{ TEXT("A"), VC, 4 },
		{ TEXT("P"), G.FracWorld(3000.0) },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("Glow"), G.Scalar(TEXT("GlowStrength"), 14.f) },
	}, { { TEXT("Emissive"), CMOT_Float3 } });
	G.Data()->BaseColor.Connect(0, C);
	G.Data()->EmissiveColor.Connect(1, C);
	G.Data()->Roughness.Connect(0, G.Scalar(TEXT("Roughness"), 0.35f));
	FinishMaterial(M, true);
	return M;
}

/** Scattered rocks: a rock texture tinted by the per-vertex colour baked into the generated meshes. */
UMaterial* BuildRockMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Rock"));
	FGraph G(M);
	auto* UV = G.Add<UMaterialExpressionTextureCoordinate>();
	UV->UTiling = 0.5f;
	UV->VTiling = 0.5f;
	auto* BC = G.Add<UMaterialExpressionTextureSample>();
	BC->Texture = LoadAsset<UTexture>(TEXT("/Game/SenseiMaterials/Example/Textures/T_BeachCliff_01_BC.T_BeachCliff_01_BC"));
	BC->AutoSetSampleType();
	BC->Coordinates.Connect(0, UV);
	auto* N = G.Add<UMaterialExpressionTextureSample>();
	N->Texture = LoadAsset<UTexture>(TEXT("/Game/SenseiMaterials/Example/Textures/T_BeachCliff_01_N.T_BeachCliff_01_N"));
	N->AutoSetSampleType();
	N->Coordinates.Connect(0, UV);
	UMaterialExpressionCustom* C = G.Custom(TEXT("Rock tint"), TEXT(R"(
float3 v = pow(saturate(VC), 2.2);
// Mostly the texture's light and shade, little of its own (reddish) colour.
float3 t = lerp(dot(Tex, float3(0.3, 0.59, 0.11)) * float3(1.0, 1.0, 1.0), Tex, 0.3);
return t * v * 20.0 * exp(-max(-WP.z, 0.0) / 100.0 * float3(0.06, 0.022, 0.014));
)"), CMOT_Float3, {
		{ TEXT("Tex"), BC, 0 },
		{ TEXT("VC"), G.Add<UMaterialExpressionVertexColor>(), 0 },
		{ TEXT("WP"), G.WorldPos() },
	});
	G.Data()->BaseColor.Connect(0, C);
	G.Data()->Normal.Connect(0, N);
	G.Data()->Roughness.Connect(0, G.Scalar(TEXT("Roughness"), 0.8f));
	FinishMaterial(M, true);
	return M;
}

/** Underwater cave rock: triplanar rock, sand settled on the floors, darker deep inside (vertex red = openness). */
UMaterial* BuildCaveMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Cave"));
	FGraph G(M);
	const FString Code = FString(GradHelpers) + TEXT(R"(
float3 n = normalize(N);
float3 tw = pow(abs(n), 6.0); tw /= (tw.x + tw.y + tw.z);
float3 rock = Texture2DSampleGrad(RockBC, RockBCSampler, A.yz, dAx.yz, dAy.yz).rgb * tw.x
            + Texture2DSampleGrad(RockBC, RockBCSampler, A.xz, dAx.xz, dAy.xz).rgb * tw.y
            + Texture2DSampleGrad(RockBC, RockBCSampler, A.xy, dAx.xy, dAy.xy).rgb * tw.z;
float3 grain = Texture2DSampleGrad(GroundBC, GroundBCSampler, B.xy, dBx.xy, dBy.xy).rgb;
float sandW = smoothstep(0.65, 0.9, n.z);
float3 sand = float3(0.55, 0.47, 0.33) * lerp(0.8, 1.15, saturate(dot(grain, float3(0.333, 0.333, 0.334)) * 2.2));
float3 col = lerp(rock * float3(0.8, 0.86, 0.8), sand, sandW);
col = lerp(col, col * float3(0.6, 0.95, 0.55), (1.0 - sandW) * Open * 0.6);
col *= lerp(0.35, 1.0, Open);
col *= exp(-max(-WP.z, 0.0) / 100.0 * float3(0.06, 0.022, 0.014));
Roughness = lerp(0.8, 0.95, sandW);
return col;
)");
	UMaterialExpressionCustom* C = G.Custom(TEXT("Cave rock"), Code, CMOT_Float3, {
		{ TEXT("WP"), G.WorldPos() },
		{ TEXT("A"), G.FracWorld(700.0) },
		{ TEXT("B"), G.FracWorld(300.0) },
		{ TEXT("N"), G.Add<UMaterialExpressionVertexNormalWS>() },
		{ TEXT("Open"), G.Add<UMaterialExpressionVertexColor>(), 1 },
		{ TEXT("RockBC"), G.TexObject(LoadAsset<UTexture>(TEXT("/Game/SenseiMaterials/Example/Textures/T_BeachCliff_01_BC.T_BeachCliff_01_BC"))) },
		{ TEXT("GroundBC"), G.TexObject(LoadAsset<UTexture>(TEXT("/Game/SenseiMaterials/Example/Textures/T_MossyRockyGround_01_BC.T_MossyRockyGround_01_BC"))) },
	}, { { TEXT("Roughness"), CMOT_Float1 } });
	G.Data()->BaseColor.Connect(0, C);
	G.Data()->Roughness.Connect(1, C);
	FinishMaterial(M, false);
	return M;
}

/** Ship timbers: vertex colour (weathered wood, algae) with a wood grain along the planks. */
UMaterial* BuildWoodMaterial(UTexture2D* Grain)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Wood"));
	FGraph G(M);
	auto* UV = G.Add<UMaterialExpressionTextureCoordinate>();
	auto* Tex = G.Add<UMaterialExpressionTextureSample>();
	Tex->Texture = Grain;
	Tex->AutoSetSampleType();
	Tex->Coordinates.Connect(0, UV);
	UMaterialExpressionCustom* C = G.Custom(TEXT("Weathered wood"), TEXT(R"(
float3 v = pow(saturate(VC), 2.2);
float g = lerp(1.0, Grain.r / 0.55, 0.6);
Roughness = lerp(0.7, 0.92, saturate(Grain.r));
return v * g * exp(-max(-WP.z, 0.0) / 100.0 * float3(0.06, 0.022, 0.014));
)"), CMOT_Float3, {
		{ TEXT("Grain"), Tex, 0 },
		{ TEXT("VC"), G.Add<UMaterialExpressionVertexColor>(), 0 },
		{ TEXT("WP"), G.WorldPos() },
	}, { { TEXT("Roughness"), CMOT_Float1 } });
	G.Data()->BaseColor.Connect(0, C);
	G.Data()->Roughness.Connect(1, C);
	FinishMaterial(M, true);
	return M;
}

UMaterialInstanceConstant* MakeInstance(const TCHAR* Name, UMaterial* Parent, const TMap<FName, float>& Scalars, const TMap<FName, FLinearColor>& Vectors = {},
	const TMap<FName, UTexture*>& Textures = {})
{
	UMaterialInstanceConstant* MI = CreateOrLoad<UMaterialInstanceConstant>(FString(MaterialDir) / Name);
	MI->PreEditChange(nullptr);
	MI->SetParentEditorOnly(Parent);
	MI->ClearParameterValuesEditorOnly();
	for (const auto& S : Scalars)
	{
		MI->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(S.Key), S.Value);
	}
	for (const auto& V : Vectors)
	{
		MI->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(V.Key), V.Value);
	}
	for (const auto& T : Textures)
	{
		MI->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(T.Key), T.Value);
	}
	MI->PostEditChange();
	SaveAsset(MI);
	return MI;
}

// ---------------------------------------------------------------------------------------------------------
// Meshes
// ---------------------------------------------------------------------------------------------------------

struct FMeshOptions
{
	bool bNanite = true;
	bool bPreserveArea = false;
	float DistanceFieldScale = 1.f;
	bool bComplexCollision = false; // collide with the triangles themselves (wrecks you can swim into)
};

UStaticMesh* MakeMesh(const FString& Name, const FProcModel& Model, const TArray<UMaterialInterface*>& Materials, const FMeshOptions& Opt)
{
	UStaticMesh* SM = CreateOrLoad<UStaticMesh>(FString(MeshDir) / Name);
	SM->PreEditChange(nullptr);

	FMeshDescription MD;
	FStaticMeshAttributes Attr(MD);
	Attr.Register();
	TVertexAttributesRef<FVector3f> Positions = Attr.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector3f> Normals = Attr.GetVertexInstanceNormals();
	TVertexInstanceAttributesRef<FVector2f> UVs = Attr.GetVertexInstanceUVs();
	TVertexInstanceAttributesRef<FVector4f> Colors = Attr.GetVertexInstanceColors();
	TPolygonGroupAttributesRef<FName> SlotNames = Attr.GetPolygonGroupMaterialSlotNames();
	UVs.SetNumChannels(1);

	TArray<FStaticMaterial> StaticMaterials;
	for (int32 s = 0; s < Model.Sections.Num(); ++s)
	{
		const FProcModelSection& Sec = Model.Sections[s];
		if (Sec.Indices.Num() == 0)
		{
			continue; // e.g. the leaves of a dead tree
		}
		const FName Slot(*FString::Printf(TEXT("Slot%d"), s));
		const FPolygonGroupID Group = MD.CreatePolygonGroup();
		SlotNames[Group] = Slot;
		StaticMaterials.Add(FStaticMaterial(Materials.IsValidIndex(s) ? Materials[s] : nullptr, Slot, Slot));
		TArray<FVertexInstanceID> Instances;
		Instances.SetNum(Sec.Positions.Num());
		for (int32 v = 0; v < Sec.Positions.Num(); ++v)
		{
			const FVertexID V = MD.CreateVertex();
			Positions[V] = Sec.Positions[v];
			const FVertexInstanceID I = MD.CreateVertexInstance(V);
			Normals[I] = Sec.Normals[v];
			UVs.Set(I, 0, Sec.UVs[v]);
			// The builders store sRGB colours; the mesh builder re-encodes this linear value to the same bytes.
			Colors[I] = FVector4f(FLinearColor::FromSRGBColor(Sec.Colors[v]));
			Instances[v] = I;
		}
		for (int32 t = 0; t + 2 < Sec.Indices.Num(); t += 3)
		{
			const int32 A = Sec.Indices[t], B = Sec.Indices[t + 1], C = Sec.Indices[t + 2];
			if (A == B || B == C || A == C)
			{
				continue;
			}
			const FVertexInstanceID Tri[3] = { Instances[A], Instances[B], Instances[C] };
			MD.CreateTriangle(Group, MakeArrayView(Tri, 3));
		}
	}

	SM->SetStaticMaterials(StaticMaterials);
	SM->SetNumSourceModels(1);
	FStaticMeshSourceModel& Src = SM->GetSourceModel(0);
	Src.BuildSettings.bRecomputeNormals = false;
	Src.BuildSettings.bRecomputeTangents = true;
	Src.BuildSettings.bUseMikkTSpace = true;
	Src.BuildSettings.bGenerateLightmapUVs = false;
	Src.BuildSettings.bRemoveDegenerates = true;
	Src.BuildSettings.DistanceFieldResolutionScale = Opt.DistanceFieldScale;
	SM->CreateMeshDescription(0, MoveTemp(MD));
	SM->CommitMeshDescription(0);

	FMeshNaniteSettings Nanite = SM->GetNaniteSettings();
	Nanite.bEnabled = Opt.bNanite;
	Nanite.ShapePreservation = Opt.bPreserveArea ? ENaniteShapePreservation::PreserveArea : ENaniteShapePreservation::None;
	SM->SetNaniteSettings(Nanite);
	SM->SetLightMapCoordinateIndex(0);
	SM->SetCustomizedCollision(true);

	SM->Build(true);

	// Simple collision only where it matters (trunks, rocks); everything else is walk-through.
	SM->CreateBodySetup();
	UBodySetup* Body = SM->GetBodySetup();
	Body->RemoveSimpleCollision();
	for (const FProcModel::FCapsule& Cap : Model.Capsules)
	{
		FKSphylElem E(Cap.Radius, Cap.Length);
		E.Center = Cap.Center;
		E.Rotation = Cap.Rotation;
		Body->AggGeom.SphylElems.Add(E);
	}
	for (const FBox& Box : Model.Boxes)
	{
		FKBoxElem E(Box.GetSize().X, Box.GetSize().Y, Box.GetSize().Z);
		E.Center = Box.GetCenter();
		Body->AggGeom.BoxElems.Add(E);
	}
	for (const TArray<FVector>& Hull : Model.ConvexHulls)
	{
		FKConvexElem E;
		E.VertexData = Hull;
		E.UpdateElemBox();
		Body->AggGeom.ConvexElems.Add(E);
	}
	Body->CollisionTraceFlag = Opt.bComplexCollision ? CTF_UseComplexAsSimple : CTF_UseSimpleAsComplex;
	Body->InvalidatePhysicsData();
	Body->CreatePhysicsMeshes();

	SM->PostEditChange();
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Mesh %s: %d triangles, nanite %d, bounds %s, collision shapes %d"), *Name, Model.NumTriangles(),
		Opt.bNanite ? 1 : 0, *SM->GetBoundingBox().GetSize().ToString(), Body->AggGeom.GetElementCount());
	SaveAsset(SM);
	return SM;
}

// ---------------------------------------------------------------------------------------------------------
// Foliage table
// ---------------------------------------------------------------------------------------------------------

struct FFoliageSpec
{
	float Density = 1.f;
	float ViewM = 300.f;
	float CellM = 64.f;
	float MinH = 1.f;
	float MaxH = 1000.f;
	float Slope = 30.f;
	float ForestMin = 0.f;
	float ForestMax = 1.f;
	float PatchM = 0.f;
	float PatchCover = 0.5f;
	float ScaleMin = 0.8f;
	float ScaleMax = 1.2f;
	float Align = 0.f;
	float Tilt = 3.f;
	float Sink = 0.1f;
	bool bCollision = false;
	bool bShadow = true;
	FProcBiomeDensity Biomes;
	float MinBiome = 0.f;
	EProcGroundRule Ground = EProcGroundRule::Any;
	float DryMin = 0.f;
	float DryMax = 1.f;
	int32 VariantsPerCell = 0;
	float WidthVar = 0.f;
	bool bMatchGrass = false;
};

/** Biome multipliers in EProcBiome order: Ocean, Beach, Forest, Grassland, Desert, Mountain, DesertIsland, Hills. */
FProcBiomeDensity Biomes(float Ocean, float Beach, float Forest, float Grassland, float Desert, float Mountain, float DesertIsland, float Hills)
{
	FProcBiomeDensity B;
	B.Ocean = Ocean;
	B.Beach = Beach;
	B.Forest = Forest;
	B.Grassland = Grassland;
	B.Desert = Desert;
	B.Mountain = Mountain;
	B.DesertIsland = DesertIsland;
	B.Hills = Hills;
	return B;
}

void AddFoliage(TArray<FProcFoliageType>& Out, const FString& Name, const TArray<UStaticMesh*>& Meshes, const FFoliageSpec& S)
{
	TArray<TObjectPtr<UStaticMesh>> Valid;
	for (UStaticMesh* M : Meshes)
	{
		if (M)
		{
			Valid.Add(M);
		}
	}
	if (Valid.Num() == 0)
	{
		return;
	}
	FProcFoliageType& T = Out.AddDefaulted_GetRef();
	T.Name = Name;
	T.Meshes = Valid;
	T.VariantsPerCell = S.VariantsPerCell;
	T.Biomes = S.Biomes;
	T.MinBiomeWeight = S.MinBiome;
	T.Ground = S.Ground;
	T.DryMin = S.DryMin;
	T.DryMax = S.DryMax;
	T.DensityPer100m2 = S.Density;
	T.ViewDistanceM = S.ViewM;
	T.CellSizeM = S.CellM;
	T.MinHeightM = S.MinH;
	T.MaxHeightM = S.MaxH;
	T.MaxSlopeDeg = S.Slope;
	T.ForestMin = S.ForestMin;
	T.ForestMax = S.ForestMax;
	T.PatchSizeM = S.PatchM;
	T.PatchCoverage = S.PatchCover;
	T.ScaleMin = S.ScaleMin;
	T.ScaleMax = S.ScaleMax;
	T.AlignToSlope = S.Align;
	T.RandomTiltDeg = S.Tilt;
	T.SinkM = S.Sink;
	T.bCollision = S.bCollision;
	T.bCastShadow = S.bShadow;
	T.WidthVariation = S.WidthVar;
	T.bMatchGrassTexture = S.bMatchGrass;
}

/** The Megascans foliage master may not have instanced/Nanite usage flags set; ask for them so -game runs draw it. */
void EnsureInstancedUsage(UStaticMesh* Mesh)
{
	if (!Mesh)
	{
		return;
	}
	for (const FStaticMaterial& SMat : Mesh->GetStaticMaterials())
	{
		UMaterial* Base = SMat.MaterialInterface ? SMat.MaterialInterface->GetMaterial() : nullptr;
		if (Base && (!Base->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes) || !Base->GetUsageByFlag(MATUSAGE_Nanite)))
		{
			bool bNeedsRecompile = false;
			UMaterialEditingLibrary::SetMaterialUsage(Base, MATUSAGE_InstancedStaticMeshes, bNeedsRecompile);
			UMaterialEditingLibrary::SetMaterialUsage(Base, MATUSAGE_Nanite, bNeedsRecompile);
			UE_LOG(LogOceanWorldBuild, Display, TEXT("Enabled instanced/Nanite usage on %s"), *Base->GetPathName());
			SaveAsset(Base);
		}
	}
}

} // namespace

bool BuildWeather()
{
	// The collection, the clouds and the rain, and the materials that read the weather, built over the ones there
	// are (their instances and the level keep pointing at them). The level's clouds get the new material at play.
	GWeather = BuildWeatherCollection();
	BuildCloudMaterial(BuildCloudCoverTexture(), BuildCloudNoiseTexture());
	BuildPrecipMaterial();
	auto Tex = [](const FString& Name) { return LoadAsset<UTexture2D>(*(FString(TextureDir) / Name + TEXT(".") + Name)); };
	TArray<UTexture2D*> SandTex, GrassTex, SoilTex;
	for (int32 i = 0; i < ProcTextures::NumSand; ++i)
	{
		SandTex.Add(Tex(FString::Printf(TEXT("T_OW_Sand_%s"), ProcTextures::SandName(i))));
	}
	for (int32 i = 0; i < ProcTextures::NumGrass; ++i)
	{
		GrassTex.Add(Tex(FString::Printf(TEXT("T_OW_Grass_%s"), ProcTextures::GrassName(i))));
	}
	for (int32 i = 0; i < ProcTextures::NumSoil; ++i)
	{
		SoilTex.Add(Tex(FString::Printf(TEXT("T_OW_Soil_%s"), ProcTextures::SoilName(i))));
	}
	UTexture2D* WaterNormal = Tex(TEXT("T_OW_WaterNormal"));
	UTexture2D* NeutralDetail = Tex(TEXT("T_OW_DetailNeutral"));
	UTexture2D* FlatNormal = Tex(TEXT("T_OW_FlatNormal"));
	if (SandTex.Contains(nullptr) || GrassTex.Contains(nullptr) || SoilTex.Contains(nullptr) || !WaterNormal || !NeutralDetail || !FlatNormal)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Weather build: some textures are missing (run -Build once first)"));
		return false;
	}
	BuildTerrainMaterial(SandTex, GrassTex, SoilTex);
	BuildWaterMaterial(WaterNormal);
	BuildVegetationMaterial(NeutralDetail, FlatNormal);
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	return true;
}

bool BuildAll()
{
	const double T0 = FPlatformTime::Seconds();
	GWeather = BuildWeatherCollection();

	// --- Textures and materials ---
	UTexture2D* WaterNormal = BuildWaterNormalTexture();
	// Five sand and five grass textures for the ground, and the mud and earth under the lawn.
	TArray<UTexture2D*> SandTex, GrassTex, SoilTex;
	{
		const int32 Size = 1024;
		TArray<FColor> Pixels;
		for (int32 i = 0; i < ProcTextures::NumSand; ++i)
		{
			ProcTextures::Sand(i, Size, Pixels);
			SandTex.Add(BuildGroundTexture(FString::Printf(TEXT("T_OW_Sand_%s"), ProcTextures::SandName(i)), Pixels, Size));
		}
		for (int32 i = 0; i < ProcTextures::NumGrass; ++i)
		{
			ProcTextures::Grass(i, Size, Pixels);
			GrassTex.Add(BuildGroundTexture(FString::Printf(TEXT("T_OW_Grass_%s"), ProcTextures::GrassName(i)), Pixels, Size));
		}
		for (int32 i = 0; i < ProcTextures::NumSoil; ++i)
		{
			ProcTextures::Soil(i, Size, Pixels);
			SoilTex.Add(BuildGroundTexture(FString::Printf(TEXT("T_OW_Soil_%s"), ProcTextures::SoilName(i)), Pixels, Size));
		}
	}
	UMaterial* Terrain = BuildTerrainMaterial(SandTex, GrassTex, SoilTex);
	UMaterial* Water = BuildWaterMaterial(WaterNormal);
	UMaterial* WaterUnderside = BuildWaterUndersideMaterial(WaterNormal);
	UMaterial* Underwater = BuildUnderwaterMaterial();
	UMaterial* Stars = BuildStarMaterial();
	UMaterial* Clouds = BuildCloudMaterial(BuildCloudCoverTexture(), BuildCloudNoiseTexture());
	BuildPrecipMaterial();
	// Bark and leaf-vein detail textures, and neutral ones for everything else on the plant material.
	TArray<UTexture2D*> BarkTex, BarkNrm, VeinTex, VeinNrm;
	UTexture2D* NeutralDetail = nullptr;
	UTexture2D* FlatNormal = nullptr;
	{
		TArray<FColor> D, N;
		for (int32 b = 0; b < int32(ProcTextures::EBark::Count); ++b)
		{
			ProcTextures::Bark(ProcTextures::EBark(b), 512, D, N);
			const FString Name = ProcTextures::BarkName(ProcTextures::EBark(b));
			BarkTex.Add(BuildDetailTexture(TEXT("T_OW_Bark_") + Name, D, 512, false, false));
			BarkNrm.Add(BuildDetailTexture(TEXT("T_OW_Bark_") + Name + TEXT("_N"), N, 512, true, false));
		}
		for (int32 v = 0; v < int32(ProcTextures::EVeins::Count); ++v)
		{
			ProcTextures::LeafVeins(ProcTextures::EVeins(v), 256, D, N);
			const FString Name = ProcTextures::VeinsName(ProcTextures::EVeins(v));
			VeinTex.Add(BuildDetailTexture(TEXT("T_OW_Leaf_") + Name, D, 256, false, true));
			VeinNrm.Add(BuildDetailTexture(TEXT("T_OW_Leaf_") + Name + TEXT("_N"), N, 256, true, true));
		}
		D.Init(FColor(128, 128, 128, 255), 8 * 8);
		NeutralDetail = BuildDetailTexture(TEXT("T_OW_DetailNeutral"), D, 8, false, false);
		N.Init(FColor(128, 128, 255, 255), 8 * 8);
		FlatNormal = BuildDetailTexture(TEXT("T_OW_FlatNormal"), N, 8, true, false);
	}
	UMaterial* Veg = BuildVegetationMaterial(NeutralDetail, FlatNormal);
	UMaterial* Glow = BuildGlowMaterial();
	UMaterial* Rock = BuildRockMaterial();
	UMaterial* Cave = BuildCaveMaterial();

	// Bark: one material per kind of bark. Warmer, lighter than the mesh colours alone (they read as cold grey in
	// sunlight); birch and driftwood keep their own pale colour. Trees bend a little each, bark and leaves together.
	using ProcTextures::EBark;
	using ProcTextures::EVeins;
	constexpr float TreeBend = 45.f;
	auto BarkMI = [&](const TCHAR* Name, EBark Type, const FLinearColor& Tint, float Bend)
	{
		return MakeInstance(Name, Veg,
			{ { TEXT("Subsurface"), 0.f }, { TEXT("Roughness"), 0.85f }, { TEXT("WindStrength"), 25.f }, { TEXT("Flutter"), 0.f },
			  { TEXT("DetailStrength"), 1.f }, { TEXT("HueVariation"), 0.25f }, { TEXT("Bend"), Bend } },
			{ { TEXT("Tint"), Tint } },
			{ { TEXT("DetailTex"), BarkTex[int32(Type)] }, { TEXT("DetailNormal"), BarkNrm[int32(Type)] } });
	};
	const FLinearColor WarmBark(1.35f, 1.1f, 0.88f), PaleBark(1.05f, 1.03f, 1.f);
	UMaterialInstanceConstant* Bark = BarkMI(TEXT("MI_OW_Bark"), EBark::Furrowed, WarmBark, TreeBend);
	UMaterialInstanceConstant* BarkPale = BarkMI(TEXT("MI_OW_BarkPale"), EBark::Fibrous, PaleBark, 0.f);
	UMaterialInstanceConstant* BarkBirch = BarkMI(TEXT("MI_OW_Bark_Birch"), EBark::Birch, PaleBark, TreeBend);
	UMaterialInstanceConstant* BarkSmooth = BarkMI(TEXT("MI_OW_Bark_Smooth"), EBark::Smooth, WarmBark, TreeBend);
	UMaterialInstanceConstant* BarkPlated = BarkMI(TEXT("MI_OW_Bark_Plated"), EBark::Plated, WarmBark, TreeBend);
	UMaterialInstanceConstant* BarkScaly = BarkMI(TEXT("MI_OW_Bark_Scaly"), EBark::Scaly, WarmBark, TreeBend);
	UMaterialInstanceConstant* BarkPalm = BarkMI(TEXT("MI_OW_Bark_Palm"), EBark::Palm, WarmBark, 20.f);
	UMaterialInstanceConstant* BarkFibrous = BarkMI(TEXT("MI_OW_Bark_Fibrous"), EBark::Fibrous, WarmBark, TreeBend);
	UMaterialInstanceConstant* BarkDead = BarkMI(TEXT("MI_OW_Bark_Dead"), EBark::Fibrous, FLinearColor(1.15f, 1.1f, 1.02f), TreeBend);

	// Leaves: veined to match their shape, and on the broad-leaved trees the odd one already turning.
	auto LeafMI = [&](const TCHAR* Name, EVeins Type, float Autumn, float Bend)
	{
		return MakeInstance(Name, Veg,
			{ { TEXT("Subsurface"), 0.55f }, { TEXT("Roughness"), 0.55f }, { TEXT("WindStrength"), 25.f }, { TEXT("Flutter"), 0.15f },
			  { TEXT("DetailStrength"), 0.9f }, { TEXT("HueVariation"), 0.7f }, { TEXT("Autumn"), Autumn }, { TEXT("Bend"), Bend } },
			{},
			{ { TEXT("DetailTex"), VeinTex[int32(Type)] }, { TEXT("DetailNormal"), VeinNrm[int32(Type)] } });
	};
	UMaterialInstanceConstant* Leaves = LeafMI(TEXT("MI_OW_Leaves"), EVeins::Pinnate, 0.07f, TreeBend);
	UMaterialInstanceConstant* LeavesMaple = LeafMI(TEXT("MI_OW_Leaves_Palmate"), EVeins::Palmate, 0.1f, TreeBend);
	UMaterialInstanceConstant* LeavesNarrow = LeafMI(TEXT("MI_OW_Leaves_Narrow"), EVeins::Narrow, 0.04f, TreeBend);
	UMaterialInstanceConstant* LeavesScale = LeafMI(TEXT("MI_OW_Leaves_Scale"), EVeins::Narrow, 0.f, TreeBend);
	UMaterialInstanceConstant* Needles = LeafMI(TEXT("MI_OW_Needles"), EVeins::Needle, 0.f, TreeBend);
	UMaterialInstanceConstant* Fronds = LeafMI(TEXT("MI_OW_Fronds"), EVeins::Narrow, 0.f, 20.f);
	// Grass and weeds sink into the ground over the last stretch before they stop being drawn (see the foliage below).
	UMaterialInstanceConstant* Grass = MakeInstance(TEXT("MI_OW_Grass"), Veg, { { TEXT("Subsurface"), 0.6f }, { TEXT("Roughness"), 0.7f }, { TEXT("WindStrength"), 9.f }, { TEXT("WindSpeed"), 1.6f }, { TEXT("Flutter"), 0.2f }, { TEXT("HueVariation"), 0.3f },
		{ TEXT("ShrinkStart"), 12000.f }, { TEXT("ShrinkEnd"), 15600.f } });
	UMaterialInstanceConstant* TurfMat = MakeInstance(TEXT("MI_OW_GrassTurf"), Veg, { { TEXT("Subsurface"), 0.6f }, { TEXT("Roughness"), 0.7f }, { TEXT("WindStrength"), 6.f }, { TEXT("WindSpeed"), 1.6f }, { TEXT("Flutter"), 0.15f }, { TEXT("HueVariation"), 0.3f },
		{ TEXT("ShrinkStart"), 3000.f }, { TEXT("ShrinkEnd"), 4400.f } });
	UMaterialInstanceConstant* WeedMat = MakeInstance(TEXT("MI_OW_Weeds"), Veg, { { TEXT("Subsurface"), 0.45f }, { TEXT("Roughness"), 0.65f }, { TEXT("WindStrength"), 7.f }, { TEXT("WindSpeed"), 1.4f }, { TEXT("Flutter"), 0.12f }, { TEXT("HueVariation"), 0.25f },
		{ TEXT("ShrinkStart"), 5500.f }, { TEXT("ShrinkEnd"), 6900.f } });
	UMaterialInstanceConstant* SeaPlant = MakeInstance(TEXT("MI_OW_SeaPlant"), Veg, { { TEXT("Subsurface"), 0.5f }, { TEXT("Roughness"), 0.45f }, { TEXT("WindStrength"), 55.f }, { TEXT("WindSpeed"), 0.45f }, { TEXT("WindLean"), 0.f }, { TEXT("Flutter"), 0.05f } });
	UMaterialInstanceConstant* Coral = MakeInstance(TEXT("MI_OW_Coral"), Veg, { { TEXT("Subsurface"), 0.15f }, { TEXT("Roughness"), 0.75f }, { TEXT("WindStrength"), 0.f } });
	UMaterialInstanceConstant* CactusMat = MakeInstance(TEXT("MI_OW_Cactus"), Veg, { { TEXT("Subsurface"), 0.12f }, { TEXT("Roughness"), 0.5f }, { TEXT("Specular"), 0.45f }, { TEXT("WindStrength"), 0.f } });
	UMaterial* WoodMat = BuildWoodMaterial(BuildWoodGrainTexture());

	// --- Meshes ---
	FMeshOptions TreeOpt;
	TreeOpt.bPreserveArea = true;
	FMeshOptions SmallOpt;
	SmallOpt.bPreserveArea = true;
	SmallOpt.DistanceFieldScale = 0.f; // grass and flowers stay out of Lumen's distance fields
	FMeshOptions SolidOpt;
	FMeshOptions WreckOpt;
	WreckOpt.bNanite = false; // the full mesh is the collision too, so a diver can swim in and out of the holes
	WreckOpt.bComplexCollision = true;

	// 100 trees: 15 species, each variant grown from its own seed.
	struct FSpeciesCount { EProcTreeSpecies Species; const TCHAR* Name; int32 Count; };
	const FSpeciesCount SpeciesList[] = {
		{ EProcTreeSpecies::Oak, TEXT("Oak"), 12 }, { EProcTreeSpecies::Maple, TEXT("Maple"), 10 }, { EProcTreeSpecies::Birch, TEXT("Birch"), 10 },
		{ EProcTreeSpecies::Beech, TEXT("Beech"), 8 }, { EProcTreeSpecies::Willow, TEXT("Willow"), 4 }, { EProcTreeSpecies::Poplar, TEXT("Poplar"), 3 },
		{ EProcTreeSpecies::Cypress, TEXT("Cypress"), 3 }, { EProcTreeSpecies::Acacia, TEXT("Acacia"), 6 }, { EProcTreeSpecies::Pine, TEXT("Pine"), 10 },
		{ EProcTreeSpecies::Spruce, TEXT("Spruce"), 10 }, { EProcTreeSpecies::SnowySpruce, TEXT("SnowySpruce"), 6 }, { EProcTreeSpecies::CoconutPalm, TEXT("CoconutPalm"), 8 },
		{ EProcTreeSpecies::DatePalm, TEXT("DatePalm"), 4 }, { EProcTreeSpecies::DeadTree, TEXT("DeadTree"), 4 }, { EProcTreeSpecies::Sapling, TEXT("Sapling"), 2 } };
	TMap<EProcTreeSpecies, TArray<UStaticMesh*>> Trees;
	int32 TreeCount = 0;
	for (const FSpeciesCount& Sp : SpeciesList)
	{
		// Each species' own bark and leaves.
		UMaterialInterface* BarkMat = Bark;
		UMaterialInterface* LeafMat = Leaves;
		switch (Sp.Species)
		{
		case EProcTreeSpecies::Birch: BarkMat = BarkBirch; break;
		case EProcTreeSpecies::Beech: BarkMat = BarkSmooth; break;
		case EProcTreeSpecies::Maple: LeafMat = LeavesMaple; break;
		case EProcTreeSpecies::Willow: LeafMat = LeavesNarrow; break;
		case EProcTreeSpecies::Acacia: LeafMat = LeavesNarrow; break;
		case EProcTreeSpecies::Poplar: BarkMat = BarkFibrous; break;
		case EProcTreeSpecies::Cypress: BarkMat = BarkFibrous; LeafMat = LeavesScale; break;
		case EProcTreeSpecies::Pine: BarkMat = BarkPlated; LeafMat = Needles; break;
		case EProcTreeSpecies::Spruce:
		case EProcTreeSpecies::SnowySpruce: BarkMat = BarkScaly; LeafMat = Needles; break;
		case EProcTreeSpecies::CoconutPalm:
		case EProcTreeSpecies::DatePalm: BarkMat = BarkPalm; LeafMat = Fronds; break;
		case EProcTreeSpecies::DeadTree: BarkMat = BarkDead; break;
		default: break;
		}
		for (int32 i = 0; i < Sp.Count; ++i)
		{
			const uint32 Seed = 2000u + uint32(Sp.Species) * 101u + uint32(i) * 17u;
			Trees.FindOrAdd(Sp.Species).Add(MakeMesh(FString::Printf(TEXT("SM_OW_Tree_%s_%02d"), Sp.Name, i), ProcPlants::Tree(Sp.Species, Seed), { BarkMat, LeafMat }, TreeOpt));
			++TreeCount;
		}
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Built %d tree models"), TreeCount);
	auto TreesOf = [&Trees](std::initializer_list<EProcTreeSpecies> List)
	{
		TArray<UStaticMesh*> Out;
		for (EProcTreeSpecies S : List)
		{
			Out.Append(Trees.FindRef(S));
		}
		return Out;
	};

	// Five kinds of stone, three of each.
	const TCHAR* StoneNames[] = { TEXT("Granite"), TEXT("Slate"), TEXT("Sandstone"), TEXT("Basalt"), TEXT("MossyLimestone") };
	TArray<UStaticMesh*> Stones[int32(EProcStoneType::Count)];
	for (int32 t = 0; t < int32(EProcStoneType::Count); ++t)
	{
		for (int32 i = 0; i < 3; ++i)
		{
			Stones[t].Add(MakeMesh(FString::Printf(TEXT("SM_OW_Stone_%s_%d"), StoneNames[t], i), ProcPlants::Stone(EProcStoneType(t), 3000u + t * 31u + i * 7u), { Rock }, SolidOpt));
		}
	}

	TArray<UStaticMesh*> Sticks, Logs, Driftwood, Saguaros, Barrels, PricklyPears, OrganPipes, Shrubs, Wrecks;
	for (int32 i = 0; i < 6; ++i) Sticks.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Stick_%d"), i), ProcPlants::Stick(4001 + i * 3), { Bark }, SmallOpt));
	for (int32 i = 0; i < 2; ++i) Logs.Add(MakeMesh(FString::Printf(TEXT("SM_OW_FallenLog_%d"), i), ProcPlants::FallenLog(4101 + i * 5), { Bark }, SolidOpt));
	for (int32 i = 0; i < 4; ++i) Driftwood.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Driftwood_%d"), i), ProcPlants::Driftwood(4201 + i * 7), { BarkPale }, SolidOpt));
	for (int32 i = 0; i < 3; ++i) Saguaros.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Cactus_Saguaro_%d"), i), ProcPlants::Cactus(EProcCactusType::Saguaro, 4301 + i * 3), { CactusMat }, SolidOpt));
	for (int32 i = 0; i < 2; ++i) Barrels.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Cactus_Barrel_%d"), i), ProcPlants::Cactus(EProcCactusType::Barrel, 4401 + i * 3), { CactusMat }, SolidOpt));
	for (int32 i = 0; i < 3; ++i) PricklyPears.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Cactus_PricklyPear_%d"), i), ProcPlants::Cactus(EProcCactusType::PricklyPear, 4501 + i * 3), { CactusMat }, SmallOpt));
	for (int32 i = 0; i < 2; ++i) OrganPipes.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Cactus_OrganPipe_%d"), i), ProcPlants::Cactus(EProcCactusType::OrganPipe, 4601 + i * 3), { CactusMat }, SolidOpt));
	for (int32 i = 0; i < 2; ++i) Shrubs.Add(MakeMesh(FString::Printf(TEXT("SM_OW_DesertShrub_%d"), i), ProcPlants::DesertShrub(4701 + i * 3), { LeavesNarrow }, SmallOpt));
	Wrecks.Add(MakeMesh(TEXT("SM_OW_Wreck_Ship_0"), ProcPlants::Shipwreck(5001, 0), { WoodMat }, WreckOpt));
	Wrecks.Add(MakeMesh(TEXT("SM_OW_Wreck_Ship_1"), ProcPlants::Shipwreck(5002, 0), { WoodMat }, WreckOpt));
	Wrecks.Add(MakeMesh(TEXT("SM_OW_Wreck_Boat_0"), ProcPlants::Shipwreck(5003, 1), { WoodMat }, WreckOpt));
	Wrecks.Add(MakeMesh(TEXT("SM_OW_Wreck_Bow_0"), ProcPlants::Shipwreck(5004, 2), { WoodMat }, WreckOpt));

	TArray<UStaticMesh*> Bushes, Grasses[4], Flowers, Rocks, Kelps, Seagrasses, BranchCorals, BrainCorals, TableCorals;
	const int32 GrassCounts[4] = { 3, 2, 2, 2 };
	for (int32 i = 0; i < 3; ++i) Bushes.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Bush_%d"), i), ProcPlants::Bush(501 + i * 5), { Leaves }, SmallOpt));
	for (int32 Style = 0; Style < 4; ++Style)
	{
		for (int32 i = 0; i < GrassCounts[Style]; ++i)
		{
			Grasses[Style].Add(MakeMesh(FString::Printf(TEXT("SM_OW_Grass_S%d_%d"), Style, i), ProcPlants::GrassClump(601 + i * 3 + Style * 37, Style), { Grass }, SmallOpt));
		}
	}
	for (int32 i = 0; i < 4; ++i) Flowers.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Flowers_%d"), i), ProcPlants::FlowerClump(701 + i, i), { Grass }, SmallOpt));
	// The lawn: patches of dense grass in the styles of the four grass textures (lush, dry, alpine, clover), three of each
	// in that order (the foliage type picks the group from the ground).
	TArray<UStaticMesh*> Turfs;
	for (int32 Style = 0; Style < 4; ++Style)
	{
		for (int32 i = 0; i < 3; ++i)
		{
			Turfs.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Turf_S%d_%d"), Style, i), ProcPlants::GrassTurf(1501 + i * 7 + Style * 53, Style), { TurfMat }, SmallOpt));
		}
	}
	// Weeds, three of each kind.
	const TCHAR* WeedNames[] = { TEXT("Dandelion"), TEXT("Clover"), TEXT("Plantain"), TEXT("Thistle"), TEXT("Dock") };
	TArray<UStaticMesh*> Weeds[int32(EProcWeedType::Count)];
	for (int32 t = 0; t < int32(EProcWeedType::Count); ++t)
	{
		for (int32 i = 0; i < 3; ++i)
		{
			Weeds[t].Add(MakeMesh(FString::Printf(TEXT("SM_OW_Weed_%s_%d"), WeedNames[t], i), ProcPlants::Weed(EProcWeedType(t), 1601 + t * 41 + i * 5), { WeedMat }, SmallOpt));
		}
	}
	// Small stones lying in the grass: granite, flint and limestone, two of each.
	FMeshOptions PebbleOpt;
	PebbleOpt.DistanceFieldScale = 0.f;
	TArray<UStaticMesh*> FieldStones;
	for (int32 i = 0; i < 6; ++i)
	{
		FieldStones.Add(MakeMesh(FString::Printf(TEXT("SM_OW_FieldStone_%d"), i), ProcPlants::FieldStone(1701 + i), { Rock }, PebbleOpt));
	}
	for (int32 i = 0; i < 4; ++i) Rocks.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Rock_%d"), i), ProcPlants::Rock(801 + i * 9), { Rock }, SolidOpt));
	for (int32 i = 0; i < 3; ++i) Kelps.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Kelp_%d"), i), ProcPlants::Kelp(901 + i * 7), { SeaPlant }, SmallOpt));
	for (int32 i = 0; i < 2; ++i) Seagrasses.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Seagrass_%d"), i), ProcPlants::Seagrass(1001 + i * 3), { SeaPlant }, SmallOpt));
	for (int32 i = 0; i < 4; ++i) BranchCorals.Add(MakeMesh(FString::Printf(TEXT("SM_OW_CoralBranch_%d"), i), ProcPlants::BranchCoral(1101 + i * 5, i), { Coral }, SmallOpt));
	for (int32 i = 0; i < 3; ++i) BrainCorals.Add(MakeMesh(FString::Printf(TEXT("SM_OW_CoralBrain_%d"), i), ProcPlants::BrainCoral(1201 + i * 5, i), { Coral }, SmallOpt));
	for (int32 i = 0; i < 3; ++i) TableCorals.Add(MakeMesh(FString::Printf(TEXT("SM_OW_CoralTable_%d"), i), ProcPlants::TableCoral(1301 + i * 5, i), { Coral }, SmallOpt));
	UStaticMesh* GlowPlant = MakeMesh(TEXT("SM_OW_GlowPlant"), ProcPlants::GlowPlant(1401), { Glow }, SmallOpt);
	UStaticMesh* DeepGlow = MakeMesh(TEXT("SM_OW_GlowPlant_Deep"), ProcPlants::GlowPlant(1402), { Glow }, SmallOpt);

	// Megascans ferns already in the project, for the forest floor.
	TArray<UStaticMesh*> Ferns;
	for (const TCHAR* Var : { TEXT("VarB"), TEXT("VarC"), TEXT("VarD"), TEXT("VarG") })
	{
		const FString Path = FString::Printf(TEXT("/Game/Fab/Megascans/Plants/Lady_Fern_wdvlditia/Raw/wdvlditia_tier_0/StaticMeshes/SM_wdvlditia_%s.SM_wdvlditia_%s"), Var, Var);
		if (UStaticMesh* Fern = LoadAsset<UStaticMesh>(*Path))
		{
			EnsureInstancedUsage(Fern);
			Ferns.Add(Fern);
		}
	}

	// --- Where everything grows (densities per 100 m2, heights in metres, sea level 0) ---
	// Biomes(Ocean, Beach, Forest, Grassland, Desert, Mountain, DesertIsland, Hills)
	TArray<FProcFoliageType> Foliage;
	{
		FFoliageSpec S;
		// Trees.
		auto TreeSpec = []()
		{
			FFoliageSpec T;
			T.ViewM = 1500.f; T.CellM = 300.f; T.Slope = 32.f; T.ScaleMin = 0.75f; T.ScaleMax = 1.25f; T.Tilt = 4.f; T.Sink = 0.4f;
			T.bCollision = true; T.Ground = EProcGroundRule::NotRock;
			T.WidthVar = 0.15f; // no two trees the same shape: some wider, some narrower
			return T;
		};
		// Forests are thick woods (about one tree every 7 m); elsewhere the trees are as spread out as before.
		S = TreeSpec();
		S.Density = 1.35f; S.MinH = 1.5f; S.MaxH = 700.f; S.VariantsPerCell = 8;
		S.Biomes = Biomes(0, 0, 1.f, 0.033f, 0, 0.083f, 0, 0.19f);
		AddFoliage(Foliage, TEXT("Broadleaf trees"), TreesOf({ EProcTreeSpecies::Oak, EProcTreeSpecies::Maple, EProcTreeSpecies::Birch, EProcTreeSpecies::Beech, EProcTreeSpecies::Sapling }), S);
		S = TreeSpec();
		S.Density = 0.8f; S.MinH = 200.f; S.MaxH = 1450.f; S.Slope = 36.f; S.VariantsPerCell = 6;
		S.Biomes = Biomes(0, 0, 1.f, 0, 0, 1.f, 0, 0.12f);
		AddFoliage(Foliage, TEXT("Conifers"), TreesOf({ EProcTreeSpecies::Pine, EProcTreeSpecies::Spruce }), S);
		S = TreeSpec();
		S.Density = 0.5f; S.MinH = 1200.f; S.MaxH = 1700.f; S.Slope = 36.f; S.ScaleMin = 0.6f; S.ScaleMax = 1.1f;
		S.Biomes = Biomes(0, 0, 0.3f, 0, 0, 1.f, 0, 0);
		AddFoliage(Foliage, TEXT("Snowy spruces"), TreesOf({ EProcTreeSpecies::SnowySpruce }), S);
		S = TreeSpec();
		S.Density = 0.04f; S.MaxH = 80.f; S.PatchM = 60.f; S.PatchCover = 0.35f;
		S.Biomes = Biomes(0, 0, 0.3f, 1.f, 0, 0, 0, 0.5f);
		AddFoliage(Foliage, TEXT("Willows"), TreesOf({ EProcTreeSpecies::Willow }), S);
		S = TreeSpec();
		S.Density = 0.06f; S.MaxH = 500.f; S.PatchM = 80.f; S.PatchCover = 0.35f;
		S.Biomes = Biomes(0, 0, 0, 0.3f, 0, 0, 0, 1.f);
		AddFoliage(Foliage, TEXT("Poplars and cypresses"), TreesOf({ EProcTreeSpecies::Poplar, EProcTreeSpecies::Cypress }), S);
		S = TreeSpec();
		S.Density = 0.03f; S.MaxH = 600.f; S.DryMin = 0.45f;
		S.Biomes = Biomes(0, 0, 0, 1.f, 0.15f, 0, 0, 0.3f);
		AddFoliage(Foliage, TEXT("Acacias"), TreesOf({ EProcTreeSpecies::Acacia }), S);
		S = TreeSpec();
		S.Density = 0.012f; S.MaxH = 1500.f;
		S.Biomes = Biomes(0, 0, 1.f, 0.2f, 0.2f, 0.6f, 0, 0.2f);
		AddFoliage(Foliage, TEXT("Dead trees"), TreesOf({ EProcTreeSpecies::DeadTree }), S);
		// Palms along the beaches and a few on each desert island; date palms in oases in the desert.
		S = TreeSpec();
		S.Density = 0.28f; S.MinH = 0.8f; S.MaxH = 25.f; S.Slope = 22.f; S.PatchM = 70.f; S.PatchCover = 0.6f; S.Tilt = 6.f; S.Sink = 0.3f; S.Ground = EProcGroundRule::Any;
		S.Biomes = Biomes(0, 1.f, 0, 0, 0, 0, 0, 0);
		AddFoliage(Foliage, TEXT("Coconut palms"), TreesOf({ EProcTreeSpecies::CoconutPalm }), S);
		S.Density = 0.025f; S.PatchM = 0.f; S.MinH = 0.6f;
		S.Biomes = Biomes(0, 0, 0, 0, 0, 0, 1.f, 0);
		AddFoliage(Foliage, TEXT("Desert island palms"), TreesOf({ EProcTreeSpecies::CoconutPalm }), S);
		S = TreeSpec();
		S.Density = 0.03f; S.MaxH = 400.f; S.PatchM = 120.f; S.PatchCover = 0.15f; S.Ground = EProcGroundRule::Any;
		S.Biomes = Biomes(0, 0.1f, 0, 0, 1.f, 0, 0, 0);
		AddFoliage(Foliage, TEXT("Date palms"), TreesOf({ EProcTreeSpecies::DatePalm }), S);

		// Undergrowth.
		S = FFoliageSpec();
		S.Density = 1.2f; S.ViewM = 450.f; S.CellM = 64.f; S.MinH = 3.f; S.MaxH = 1350.f; S.Slope = 35.f;
		S.PatchM = 40.f; S.PatchCover = 0.65f; S.ScaleMin = 0.7f; S.ScaleMax = 1.35f; S.Align = 0.4f; S.Sink = 0.15f; S.Ground = EProcGroundRule::NotRock;
		S.Biomes = Biomes(0, 0, 1.f, 0.25f, 0, 0.3f, 0, 0.6f);
		AddFoliage(Foliage, TEXT("Bushes"), Bushes, S);
		S = FFoliageSpec();
		S.Density = 0.25f; S.ViewM = 450.f; S.CellM = 64.f; S.MinH = 1.f; S.MaxH = 800.f; S.Slope = 35.f; S.ScaleMin = 0.6f; S.ScaleMax = 1.3f; S.Align = 0.5f; S.Sink = 0.08f;
		S.Biomes = Biomes(0, 0.03f, 0, 0.1f, 1.f, 0, 0, 0);
		AddFoliage(Foliage, TEXT("Desert shrubs"), Shrubs, S);
		// Ferns only deep in the woods.
		S = FFoliageSpec();
		S.Density = 3.f; S.ViewM = 160.f; S.CellM = 32.f; S.MinH = 3.f; S.MaxH = 1200.f; S.Slope = 35.f; S.PatchM = 25.f; S.PatchCover = 0.6f;
		S.ScaleMin = 0.8f; S.ScaleMax = 1.3f; S.Align = 0.6f; S.Tilt = 8.f; S.Sink = 0.05f; S.bShadow = false; S.Ground = EProcGroundRule::NotRock;
		S.Biomes = Biomes(0, 0, 1.f, 0, 0, 0, 0, 0); S.MinBiome = 0.55f;
		AddFoliage(Foliage, TEXT("Ferns"), Ferns, S);
		// Sticks and fallen logs on the forest floor.
		S = FFoliageSpec();
		S.Density = 0.6f; S.ViewM = 120.f; S.CellM = 32.f; S.MinH = 3.f; S.MaxH = 1300.f; S.Slope = 30.f; S.ScaleMin = 0.7f; S.ScaleMax = 1.3f; S.Align = 1.f; S.Tilt = 0.f; S.Sink = 0.02f;
		S.Biomes = Biomes(0, 0, 1.f, 0, 0, 0, 0, 0.1f); S.MinBiome = 0.4f;
		AddFoliage(Foliage, TEXT("Sticks"), Sticks, S);
		S.Density = 0.02f; S.ViewM = 500.f; S.CellM = 128.f; S.Sink = 0.12f; S.bCollision = true; S.MinBiome = 0.5f;
		AddFoliage(Foliage, TEXT("Fallen logs"), Logs, S);

		// The five kinds of stone.
		auto StoneSpec = []()
		{
			FFoliageSpec T;
			T.ViewM = 700.f; T.CellM = 128.f; T.MinH = 0.3f; T.MaxH = 4000.f; T.Slope = 50.f; T.Align = 0.7f; T.Tilt = 10.f; T.Sink = 0.25f; T.bCollision = true;
			return T;
		};
		S = StoneSpec();
		S.Density = 0.06f; S.ScaleMin = 0.4f; S.ScaleMax = 2.2f;
		S.Biomes = Biomes(0, 1.f, 0.4f, 0.25f, 0, 1.f, 0.15f, 0.3f);
		AddFoliage(Foliage, TEXT("Granite boulders"), Stones[int32(EProcStoneType::Granite)], S);
		S = StoneSpec();
		S.Density = 0.25f; S.ScaleMin = 0.6f; S.ScaleMax = 2.f; S.Align = 0.9f;
		S.Biomes = Biomes(0, 0, 0, 0, 0, 1.f, 0, 0.05f);
		AddFoliage(Foliage, TEXT("Slate"), Stones[int32(EProcStoneType::Slate)], S);
		S = StoneSpec();
		S.Density = 0.05f; S.ScaleMin = 0.5f; S.ScaleMax = 3.f; S.Sink = 0.3f;
		S.Biomes = Biomes(0, 0, 0, 0, 1.f, 0, 0, 0);
		AddFoliage(Foliage, TEXT("Sandstone"), Stones[int32(EProcStoneType::Sandstone)], S);
		S = StoneSpec();
		S.Density = 0.035f; S.ScaleMin = 0.6f; S.ScaleMax = 1.5f;
		S.Biomes = Biomes(0, 0.2f, 0, 0, 0, 1.f, 0, 0.1f);
		AddFoliage(Foliage, TEXT("Basalt columns"), Stones[int32(EProcStoneType::Basalt)], S);
		S = StoneSpec();
		S.Density = 0.12f; S.ScaleMin = 0.3f; S.ScaleMax = 1.4f; S.Sink = 0.2f;
		S.Biomes = Biomes(0, 0, 1.f, 0, 0, 0, 0, 0.2f);
		AddFoliage(Foliage, TEXT("Mossy stones"), Stones[int32(EProcStoneType::MossyLimestone)], S);
		// Driftwood washed up on the sand.
		S = FFoliageSpec();
		S.Density = 0.12f; S.ViewM = 450.f; S.CellM = 64.f; S.MinH = 0.3f; S.MaxH = 6.f; S.Slope = 25.f; S.ScaleMin = 0.7f; S.ScaleMax = 1.3f; S.Align = 1.f; S.Tilt = 0.f;
		S.Sink = 0.08f; S.bCollision = true; S.Ground = EProcGroundRule::Sand;
		S.Biomes = Biomes(0, 1.f, 0, 0, 0, 0, 0.6f, 0);
		AddFoliage(Foliage, TEXT("Driftwood"), Driftwood, S);

		// Cacti.
		auto CactusSpec = []()
		{
			FFoliageSpec T;
			T.ViewM = 900.f; T.CellM = 128.f; T.MinH = 1.f; T.MaxH = 1200.f; T.Slope = 30.f; T.ScaleMin = 0.7f; T.ScaleMax = 1.2f; T.Tilt = 3.f; T.Sink = 0.15f;
			T.Biomes = Biomes(0, 0, 0, 0, 1.f, 0, 0, 0);
			return T;
		};
		S = CactusSpec();
		S.Density = 0.05f; S.bCollision = true; S.Sink = 0.3f;
		AddFoliage(Foliage, TEXT("Saguaros"), Saguaros, S);
		S = CactusSpec();
		S.Density = 0.15f; S.ViewM = 400.f; S.CellM = 64.f; S.bCollision = true;
		AddFoliage(Foliage, TEXT("Barrel cacti"), Barrels, S);
		S = CactusSpec();
		S.Density = 0.12f; S.ViewM = 400.f; S.CellM = 64.f; S.Align = 0.5f;
		AddFoliage(Foliage, TEXT("Prickly pears"), PricklyPears, S);
		S = CactusSpec();
		S.Density = 0.04f; S.bCollision = true;
		AddFoliage(Foliage, TEXT("Organ pipe cacti"), OrganPipes, S);

		// The lawn: dense patches of grass close round the viewer wherever the ground shows a grass texture, each
		// matching the texture under it (lush, dry, alpine or clover). The ground under it is mud (see the terrain
		// material), so it is thick enough to hide most of it. The clumps below carry the grass on further out.
		S = FFoliageSpec();
		S.Density = 260.f; S.ViewM = 45.f; S.CellM = 24.f; S.MinH = 0.3f; S.MaxH = 2600.f; S.Slope = 42.f;
		S.ScaleMin = 0.8f; S.ScaleMax = 1.25f; S.Align = 0.9f; S.Tilt = 4.f; S.Sink = 0.02f; S.bShadow = false;
		S.Ground = EProcGroundRule::Meadow; S.bMatchGrass = true;
		AddFoliage(Foliage, TEXT("Lawn"), Turfs, S);

		// Weeds in the grass.
		auto WeedSpec = []()
		{
			FFoliageSpec T;
			T.ViewM = 70.f; T.CellM = 32.f; T.MinH = 0.5f; T.MaxH = 1300.f; T.Slope = 35.f; T.ScaleMin = 0.9f; T.ScaleMax = 1.35f; T.Align = 0.7f; T.Tilt = 5.f;
			T.VariantsPerCell = 2; // fewer, fuller groups to draw
			T.Sink = 0.01f; T.bShadow = false; T.Ground = EProcGroundRule::Meadow;
			T.Biomes = Biomes(0, 0.2f, 0.4f, 1.f, 0.3f, 0.3f, 0.5f, 1.f);
			return T;
		};
		S = WeedSpec();
		S.Density = 6.f; S.DryMax = 0.7f; S.PatchM = 18.f; S.PatchCover = 0.6f;
		AddFoliage(Foliage, TEXT("Dandelions"), Weeds[int32(EProcWeedType::Dandelion)], S);
		S = WeedSpec();
		S.Density = 6.f; S.DryMax = 0.75f; S.PatchM = 12.f; S.PatchCover = 0.45f; S.Biomes = Biomes(0, 0, 0.3f, 0.7f, 0, 0.2f, 0.3f, 1.f);
		AddFoliage(Foliage, TEXT("Clover"), Weeds[int32(EProcWeedType::Clover)], S);
		S = WeedSpec();
		S.Density = 3.f;
		AddFoliage(Foliage, TEXT("Plantain"), Weeds[int32(EProcWeedType::Plantain)], S);
		S = WeedSpec();
		S.Density = 1.f; S.ViewM = 110.f; S.CellM = 48.f; S.PatchM = 30.f; S.PatchCover = 0.5f; S.DryMin = 0.15f; S.bShadow = true;
		S.Biomes = Biomes(0, 0, 0.1f, 1.f, 0.3f, 0, 0.3f, 1.f);
		AddFoliage(Foliage, TEXT("Thistles"), Weeds[int32(EProcWeedType::Thistle)], S);
		S = WeedSpec();
		S.Density = 0.8f; S.ViewM = 110.f; S.CellM = 48.f; S.PatchM = 25.f; S.PatchCover = 0.5f; S.DryMax = 0.65f; S.bShadow = true;
		S.Biomes = Biomes(0, 0, 0.5f, 1.f, 0, 0.2f, 0, 0.8f);
		AddFoliage(Foliage, TEXT("Docks"), Weeds[int32(EProcWeedType::Dock)], S);

		// Sticks and small stones lying in the grass (no collision: you walk over them).
		S = FFoliageSpec();
		S.Density = 1.2f; S.ViewM = 70.f; S.CellM = 32.f; S.MinH = 0.5f; S.MaxH = 1300.f; S.Slope = 32.f; S.ScaleMin = 0.45f; S.ScaleMax = 1.f;
		S.Align = 1.f; S.Tilt = 0.f; S.Sink = 0.01f; S.Ground = EProcGroundRule::Meadow; S.VariantsPerCell = 3;
		AddFoliage(Foliage, TEXT("Sticks in the grass"), Sticks, S);
		S = FFoliageSpec();
		S.Density = 2.5f; S.ViewM = 90.f; S.CellM = 32.f; S.MinH = 0.5f; S.MaxH = 2600.f; S.Slope = 40.f; S.ScaleMin = 0.6f; S.ScaleMax = 1.6f;
		S.Align = 0.8f; S.Tilt = 15.f; S.Sink = 0.03f; S.PatchM = 22.f; S.PatchCover = 0.55f; S.Ground = EProcGroundRule::Meadow; S.VariantsPerCell = 3;
		AddFoliage(Foliage, TEXT("Stones in the grass"), FieldStones, S);

		// Grass clumps on every bit of ground that isn't sand, rock or snow, out to where the lawn stops and well
		// beyond; flowers in the meadows.
		auto GrassSpec = []()
		{
			FFoliageSpec T;
			T.ViewM = 160.f; T.CellM = 40.f; T.MinH = 0.3f; T.MaxH = 2600.f; T.Slope = 42.f; T.ScaleMin = 0.75f; T.ScaleMax = 1.35f; T.Align = 0.8f; T.Tilt = 6.f;
			T.Sink = 0.03f; T.bShadow = false; T.Ground = EProcGroundRule::Grass;
			T.Biomes = Biomes(0, 0.6f, 0.45f, 1.f, 0.5f, 0.8f, 1.f, 1.f);
			return T;
		};
		S = GrassSpec();
		S.Density = 55.f; S.DryMax = 0.62f;
		AddFoliage(Foliage, TEXT("Meadow grass"), Grasses[0], S);
		S = GrassSpec();
		S.Density = 45.f; S.DryMin = 0.5f;
		AddFoliage(Foliage, TEXT("Dry grass"), Grasses[2], S);
		S = GrassSpec();
		S.Density = 8.f; S.PatchM = 30.f; S.PatchCover = 0.4f; S.Biomes = Biomes(0, 0, 0.1f, 1.f, 0, 0, 0, 0.6f);
		AddFoliage(Foliage, TEXT("Tall grass"), Grasses[1], S);
		S = GrassSpec();
		S.Density = 40.f; S.MinH = 1000.f; S.Biomes = Biomes(0, 0, 0, 0, 0, 1.f, 0, 0);
		AddFoliage(Foliage, TEXT("Alpine grass"), Grasses[3], S);
		S = GrassSpec();
		S.Density = 6.f; S.PatchM = 35.f; S.PatchCover = 0.35f; S.Biomes = Biomes(0, 0, 0.15f, 1.f, 0, 0.3f, 0, 0.8f);
		AddFoliage(Foliage, TEXT("Flowers"), Flowers, S);

		// --- Under the sea (no biome rule: the depth decides) ---
		TArray<UStaticMesh*> SeabedRocks = Rocks;
		SeabedRocks.Append(Stones[int32(EProcStoneType::Granite)]);
		SeabedRocks.Append(Stones[int32(EProcStoneType::Basalt)]);
		S = FFoliageSpec();
		S.Density = 0.4f; S.ViewM = 600.f; S.CellM = 128.f; S.MinH = -400.f; S.MaxH = -0.5f; S.Slope = 60.f;
		S.PatchM = 90.f; S.PatchCover = 0.55f; S.ScaleMin = 0.5f; S.ScaleMax = 2.8f; S.Align = 0.7f; S.Tilt = 15.f; S.Sink = 0.3f; S.bCollision = true;
		AddFoliage(Foliage, TEXT("Seabed rocks"), SeabedRocks, S);
		// Kelp forests in the cool middle depths.
		S = FFoliageSpec();
		S.Density = 4.f; S.ViewM = 300.f; S.CellM = 64.f; S.MinH = -38.f; S.MaxH = -10.f; S.Slope = 30.f;
		S.PatchM = 55.f; S.PatchCover = 0.45f; S.ScaleMin = 0.75f; S.ScaleMax = 1.3f; S.Tilt = 6.f; S.Sink = 0.1f;
		AddFoliage(Foliage, TEXT("Kelp"), Kelps, S);
		// Sea grass meadows in the shallows.
		S = FFoliageSpec();
		S.Density = 30.f; S.ViewM = 130.f; S.CellM = 32.f; S.MinH = -14.f; S.MaxH = -0.8f; S.Slope = 25.f;
		S.PatchM = 28.f; S.PatchCover = 0.55f; S.ScaleMin = 0.7f; S.ScaleMax = 1.4f; S.Align = 0.7f; S.Tilt = 8.f; S.Sink = 0.03f; S.bShadow = false;
		AddFoliage(Foliage, TEXT("Sea grass"), Seagrasses, S);
		// Coral reefs on the warm shallow shelf.
		S = FFoliageSpec();
		S.Density = 2.4f; S.ViewM = 220.f; S.CellM = 64.f; S.MinH = -24.f; S.MaxH = -2.5f; S.Slope = 40.f;
		S.PatchM = 32.f; S.PatchCover = 0.42f; S.ScaleMin = 0.6f; S.ScaleMax = 1.7f; S.Align = 0.6f; S.Tilt = 10.f; S.Sink = 0.05f;
		AddFoliage(Foliage, TEXT("Branch coral"), BranchCorals, S);
		S.Density = 1.2f; S.Align = 0.9f; S.ScaleMin = 0.6f; S.ScaleMax = 1.8f; S.Sink = 0.12f;
		AddFoliage(Foliage, TEXT("Brain coral"), BrainCorals, S);
		S.Density = 0.6f; S.MinH = -26.f; S.MaxH = -4.f; S.Align = 0.3f; S.ScaleMin = 0.7f; S.ScaleMax = 1.5f; S.Sink = 0.05f;
		AddFoliage(Foliage, TEXT("Table coral"), TableCorals, S);
		// A few glowing plants dot the dark deep sea floor.
		S = FFoliageSpec();
		S.Density = 0.25f; S.ViewM = 160.f; S.CellM = 64.f; S.MinH = -700.f; S.MaxH = -70.f; S.Slope = 35.f;
		S.PatchM = 40.f; S.PatchCover = 0.3f; S.ScaleMin = 0.8f; S.ScaleMax = 1.6f; S.Align = 0.7f; S.bShadow = false;
		AddFoliage(Foliage, TEXT("Deep glow plants"), { DeepGlow }, S);
	}

	// --- The level ---
	FProcWorldGenerator Gen;
	FProcWorldSettings Settings;
	Gen.Initialize(Settings);
	float SpawnYaw = 0.f;
	const FVector Spawn = Gen.FindSpawnPoint(SpawnYaw);

	UPackage* Package = CreatePackage(LevelPackage);
	// Rebuilding replaces the level: a new package over an existing .umap counts as only partially loaded and
	// would refuse to save, so say it is complete (the new world below is all it will hold).
	if (UWorld* Old = FindObject<UWorld>(Package, TEXT("OceanWorld")))
	{
		Old->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
	}
	Package->MarkAsFullyLoaded();
	UWorldFactory* Factory = NewObject<UWorldFactory>();
	Factory->WorldType = EWorldType::Inactive;
	Factory->bInformEngineOfWorld = true;
	Factory->bCreateWorldPartition = false;
	Factory->FeatureLevel = GMaxRHIFeatureLevel;
	UWorld* World = CastChecked<UWorld>(Factory->FactoryCreateNew(UWorld::StaticClass(), Package, TEXT("OceanWorld"), RF_Public | RF_Standalone, nullptr, GWarn));
	FAssetRegistryModule::AssetCreated(World);

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	AProceduralOceanWorld* Ocean = World->SpawnActor<AProceduralOceanWorld>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	Ocean->SetActorLabel(TEXT("ProceduralOceanWorld"));
	Ocean->TerrainMaterial = Terrain;
	Ocean->WaterMaterial = Water;
	Ocean->WaterUndersideMaterial = WaterUnderside;
	Ocean->UnderwaterMaterial = Underwater;
	Ocean->StarMaterial = Stars;
	Ocean->CaveMaterial = Cave;
	Ocean->CaveGlowPlant = GlowPlant;
	Ocean->Foliage = Foliage;
	Ocean->WreckMeshes.Reset();
	for (UStaticMesh* W : Wrecks)
	{
		Ocean->WreckMeshes.Add(W);
	}
	Ocean->RerunConstructionScripts();

	ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector(0, 0, 100000), FRotator(-38.f, SpawnYaw + 150.f, 0.f), Params);
	Sun->SetActorLabel(TEXT("Sun"));
	if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
	{
		L->SetMobility(EComponentMobility::Movable);
		L->SetAtmosphereSunLight(true);
		L->SetIntensity(10.f);
		L->bCastCloudShadows = true;
		L->SetDynamicShadowDistanceMovableLight(30000.f);
	}
	ASkyAtmosphere* Atmosphere = World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	Atmosphere->SetActorLabel(TEXT("SkyAtmosphere"));
	ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector(0, 0, 20000), FRotator::ZeroRotator, Params);
	Sky->SetActorLabel(TEXT("SkyLight"));
	if (USkyLightComponent* SL = Sky->GetLightComponent())
	{
		SL->SetMobility(EComponentMobility::Movable);
		SL->bRealTimeCapture = true;
		SL->SourceType = SLS_CapturedScene;
	}
	AExponentialHeightFog* Fog = World->SpawnActor<AExponentialHeightFog>(FVector(0, 0, 0), FRotator::ZeroRotator, Params);
	Fog->SetActorLabel(TEXT("HeightFog"));
	if (UExponentialHeightFogComponent* F = Fog->GetComponent())
	{
		F->SetFogDensity(0.004f); // light enough that mountains 10-20 km off keep the contrast of their rock and snow
		F->SetFogHeightFalloff(0.06f);
		F->SetStartDistance(3000.f);
	}
	AVolumetricCloud* CloudActor = World->SpawnActor<AVolumetricCloud>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	CloudActor->SetActorLabel(TEXT("Clouds"));
	if (UVolumetricCloudComponent* CC = CloudActor->FindComponentByClass<UVolumetricCloudComponent>())
	{
		// Our clouds (the weather sets their cover while playing): low enough for the mountains to reach into.
		// Movable, or the weather could not change them while playing.
		CC->SetMobility(EComponentMobility::Movable);
		CC->SetMaterial(Clouds);
		CC->SetLayerBottomAltitude(1.4f);
		CC->SetLayerHeight(6.f);
	}
	APostProcessVolume* PP = World->SpawnActor<APostProcessVolume>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	PP->SetActorLabel(TEXT("GlobalPostProcess"));
	PP->bUnbound = true;
	// Screen-space reflections: with Lumen reflections the generated terrain (no surface cache) reflects black and
	// the one-quad sea shows a seam along its triangles. Off-screen reflections fall back to the captured sky.
	PP->Settings.bOverride_ReflectionMethod = true;
	PP->Settings.ReflectionMethod = EReflectionMethod::ScreenSpace;
	APlayerStart* Start = World->SpawnActor<APlayerStart>(Spawn + FVector(0, 0, 150), FRotator(0.f, SpawnYaw + FProcWorldGenerator::SpawnViewYawOffset, 0.f), Params);
	Start->SetActorLabel(TEXT("PlayerStart_Beach"));

	if (AWorldSettings* WS = World->GetWorldSettings())
	{
		if (UClass* GameMode = LoadClass<AGameModeBase>(nullptr, TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonGameMode.BP_ThirdPersonGameMode_C")))
		{
			WS->DefaultGameMode = GameMode;
		}
	}

	// Open the editor looking at the spawn beach from a little way out to sea.
	World->EditorViews.SetNum(LVT_MAX);
	const FVector Back = FRotator(0.f, SpawnYaw, 0.f).Vector();
	World->EditorViews[LVT_Perspective] = FLevelViewportInfo(Spawn - Back * 6000.0 + FVector(0, 0, 2500), FRotator(-14.f, SpawnYaw, 0.f), 0.f);

	const bool bSaved = SaveAsset(World);
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Level %s: spawn %s yaw %.0f, %d foliage types"), LevelPackage, *Spawn.ToString(), SpawnYaw, Foliage.Num());

	// Shader compile errors show up here rather than only when the level opens.
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	for (UMaterial* M : { Terrain, Water, WaterUnderside, Underwater, Stars, Veg, Glow, Rock, Cave, WoodMat })
	{
		if (const FMaterialResource* Res = M->GetMaterialResource(GMaxRHIShaderPlatform))
		{
			for (const FString& Err : Res->GetCompileErrors())
			{
				UE_LOG(LogOceanWorldBuild, Error, TEXT("%s: %s"), *M->GetName(), *Err);
			}
		}
	}
	// The pirate (its own step, so -run=OceanWorld -Pirate can rebuild just him).
	BuildPirate(FString(), true);
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Ocean world assets built in %.1fs"), FPlatformTime::Seconds() - T0);
	return bSaved;
}

// ---------------------------------------------------------------------------------------------------------
// The pirate
// ---------------------------------------------------------------------------------------------------------

namespace
{
const TCHAR* PiratePackage = TEXT("/Game/OceanWorld/Characters/SKM_OW_Pirate");

/**
 * Colour from the vertex colours; the alpha is a material code (below half: roughness, from half: metal). UV0.x holds
 * what the surface is made of (ProcPirate's surface classes), which picks a fine relief drawn on the pre-skinned
 * position, so it stays on the cloth as he moves: wool twill, cotton weave, leather grain, felt, skin pores, hair
 * strands, a twisted cord for the braid, wood grain. The relief bends the normal by its screen-space slope (surface
 * gradient bump mapping), so it needs no tangents, and fades out where it would be smaller than a pixel.
 */
UMaterial* BuildPirateMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Pirate"));
	FGraph G(M);
	auto* VC = G.Add<UMaterialExpressionVertexColor>();
	auto* UV = G.Add<UMaterialExpressionTextureCoordinate>();
	auto* PreSkinned = G.Add<UMaterialExpressionPreSkinnedPosition>();
	auto* Interp = G.Add<UMaterialExpressionVertexInterpolator>(-1250);
	Interp->Input.Connect(0, PreSkinned);
	auto* Normal = G.Add<UMaterialExpressionVertexNormalWS>();
	UMaterialExpressionCustom* C = G.Custom(TEXT("PirateSurface"), TEXT(R"(
struct FPirateDetail
{
	float Hash(float3 p)
	{
		p = frac(p * 0.3183099 + 0.1);
		p *= 17.0;
		return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
	}
	float Noise(float3 x)
	{
		float3 i = floor(x);
		float3 f = frac(x);
		f = f * f * (3.0 - 2.0 * f);
		return lerp(lerp(lerp(Hash(i), Hash(i + float3(1, 0, 0)), f.x), lerp(Hash(i + float3(0, 1, 0)), Hash(i + float3(1, 1, 0)), f.x), f.y),
			lerp(lerp(Hash(i + float3(0, 0, 1)), Hash(i + float3(1, 0, 1)), f.x), lerp(Hash(i + float3(0, 1, 1)), Hash(i + float3(1, 1, 1)), f.x), f.y), f.z);
	}
	float Fine(float Pitch, float Px)
	{
		return saturate(1.5 - Px / Pitch);
	}
	float Height(int c, float3 p, float px)
	{
		const float TAU = 6.2831853;
		float h = 0.0;
		if (c == 1)
		{
			h = (Noise(p * 9.0) - 0.5) * 0.003 * Fine(0.11, px) + (Noise(p * 2.0) - 0.5) * 0.006;
		}
		else if (c == 2)
		{
			float w = sin((p.x + p.y + p.z) * TAU / 0.24) * 0.5 + sin((p.x - p.y + 0.5 * p.z) * TAU / 0.24) * 0.5;
			h = w * 0.004 * Fine(0.24, px) + (Noise(p * 3.0) - 0.5) * 0.006;
		}
		else if (c == 3)
		{
			float w = sin(p.x * TAU / 0.13) * sin(p.z * TAU / 0.13) + sin(p.y * TAU / 0.13) * sin(p.z * TAU / 0.13);
			h = w * 0.002 * Fine(0.13, px) + (Noise(p * 0.7) - 0.5) * 0.03;
		}
		else if (c == 4)
		{
			h = -abs(Noise(p * 2.6) - 0.5) * 0.012 * Fine(0.2, px) - abs(Noise(p * 8.0) - 0.5) * 0.004 * Fine(0.07, px) + (Noise(p * 0.5) - 0.5) * 0.02;
		}
		else if (c == 5)
		{
			h = (Noise(p * 7.0) - 0.5) * 0.006 * Fine(0.1, px) + (Noise(p * 1.6) - 0.5) * 0.008;
		}
		else if (c == 6)
		{
			float s = sin((p.x * 0.8 + p.y * 0.6) * 45.0 + Noise(float3(p.x, p.y, p.z * 0.12) * 3.0) * 9.0);
			h = s * 0.006 * Fine(0.14, px) + (Noise(float3(p.x * 2.0, p.y * 2.0, p.z * 0.4)) - 0.5) * 0.02;
		}
		else if (c == 8)
		{
			h = (Noise(p * 3.0) - 0.5) * 0.004;
		}
		else if (c == 9)
		{
			h = abs(sin((p.x + p.y + p.z) * TAU / 0.32)) * 0.02 * Fine(0.32, px);
		}
		else if (c == 10)
		{
			h = (Noise(float3(p.x * 5.0, p.y * 5.0, p.z * 0.5)) - 0.5) * 0.01 * Fine(0.2, px);
		}
		return h;
	}
};
FPirateDetail Detail;
int c = (int)floor(UV.x * 16.0 + 0.01);
float3 dpdx = ddx(WP);
float3 dpdy = ddy(WP);
float px = max(length(dpdx), length(dpdy));
float h = Detail.Height(c, P, px);
float3 n = normalize(N);
float3 r1 = cross(dpdy, n);
float3 r2 = cross(n, dpdx);
float det = dot(dpdx, r1);
float3 g = sign(det) * (ddx(h) * r1 + ddy(h) * r2);
Normal = normalize(abs(det) * n - g * Strength);
float metal = A >= 0.5 ? 1.0 : 0.0;
Roughness = saturate(metal > 0.5 ? (A - 0.5) * 2.0 : A * 2.0);
Metallic = metal;
return pow(saturate(VC), 2.2);
)"), CMOT_Float3, {
		{ TEXT("VC"), VC, 0 },
		{ TEXT("A"), VC, 4 },
		{ TEXT("UV"), UV, 0 },
		{ TEXT("P"), Interp, 0 },
		{ TEXT("WP"), G.WorldPos(WPT_CameraRelative), 0 },
		{ TEXT("N"), Normal, 0 },
		{ TEXT("Strength"), G.Scalar(TEXT("DetailStrength"), 1.f), 0 },
	}, { { TEXT("Roughness"), CMOT_Float1 }, { TEXT("Metallic"), CMOT_Float1 }, { TEXT("Normal"), CMOT_Float3 } });
	G.Data()->BaseColor.Connect(0, C);
	G.Data()->Roughness.Connect(1, C);
	G.Data()->Metallic.Connect(2, C);
	G.Data()->Normal.Connect(3, C);
	M->bTangentSpaceNormal = false;
	bool bNeedsRecompile = false;
	UMaterialEditingLibrary::SetMaterialUsage(M, MATUSAGE_SkeletalMesh, bNeedsRecompile);
	FinishMaterial(M, false);
	return M;
}

/** One LOD of the pirate as a skeletal mesh description. */
void MakePirateDescription(const ProcPirate::FMesh& Mesh, const FReferenceSkeleton& Ref, FName Slot, FMeshDescription& MD, FBox& Bounds)
{
	FSkeletalMeshAttributes Attr(MD);
	Attr.Register();
	{
		FSkeletalMeshAttributes::FBoneArray& Bones = Attr.Bones();
		Bones.Reset(Ref.GetRawBoneNum());
		FSkeletalMeshAttributes::FBoneNameAttributesRef BoneNames = Attr.GetBoneNames();
		FSkeletalMeshAttributes::FBoneParentIndexAttributesRef BoneParents = Attr.GetBoneParentIndices();
		FSkeletalMeshAttributes::FBonePoseAttributesRef BonePoses = Attr.GetBonePoses();
		for (int32 b = 0; b < Ref.GetRawBoneNum(); ++b)
		{
			const FBoneID Bone = Attr.CreateBone();
			BoneNames.Set(Bone, Ref.GetRawRefBoneInfo()[b].Name);
			BoneParents.Set(Bone, Ref.GetRawRefBoneInfo()[b].ParentIndex);
			BonePoses.Set(Bone, Ref.GetRawRefBonePose()[b]);
		}
	}
	TVertexAttributesRef<FVector3f> Positions = Attr.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector3f> Normals = Attr.GetVertexInstanceNormals();
	TVertexInstanceAttributesRef<FVector2f> UVs = Attr.GetVertexInstanceUVs();
	TVertexInstanceAttributesRef<FVector4f> Colors = Attr.GetVertexInstanceColors();
	UVs.SetNumChannels(1);
	FSkinWeightsVertexAttributesRef Skin = Attr.GetVertexSkinWeights();
	const FPolygonGroupID Group = MD.CreatePolygonGroup();
	Attr.GetPolygonGroupMaterialSlotNames()[Group] = Slot;

	const int32 NV = Mesh.NumVertices();
	MD.ReserveNewVertices(NV);
	MD.ReserveNewVertexInstances(NV);
	MD.ReserveNewTriangles(Mesh.NumTriangles());
	TArray<FVertexInstanceID> Instances;
	Instances.SetNum(NV);
	for (int32 v = 0; v < NV; ++v)
	{
		const FVertexID V = MD.CreateVertex();
		const FVector3f& P = Mesh.Positions[v];
		Positions[V] = P;
		Bounds += FVector(P);
		const FVertexInstanceID I = MD.CreateVertexInstance(V);
		Normals[I] = Mesh.Normals[v];
		// U: the surface class for the material; V: a gentle ramp, only so the tangent builder has something to use.
		UVs.Set(I, 0, FVector2f((float(Mesh.Surface.IsValidIndex(v) ? Mesh.Surface[v] : 0) + 0.5f) / 16.f, -P.Z * 0.01f));
		// Unlike the static mesh build, the skeletal mesh build keeps these values as they are (no sRGB encoding),
		// so pass the sRGB bytes themselves; the material decodes them.
		Colors[I] = FVector4f(Mesh.Colors[v].ReinterpretAsLinear());
		Instances[v] = I;
		TArray<UE::AnimationCore::FBoneWeight, TInlineAllocator<ProcPirate::FMesh::MaxInfluences>> Weights;
		for (int32 k = 0; k < ProcPirate::FMesh::MaxInfluences; ++k)
		{
			const int32 Bone = Mesh.Bones[v * ProcPirate::FMesh::MaxInfluences + k];
			const float W = Mesh.Weights[v * ProcPirate::FMesh::MaxInfluences + k];
			if (Bone != INDEX_NONE && W > 0.f)
			{
				Weights.Add(UE::AnimationCore::FBoneWeight(FBoneIndexType(Bone), W));
			}
		}
		Skin.Set(V, MakeArrayView(Weights.GetData(), Weights.Num()));
	}
	for (int32 t = 0; t + 2 < Mesh.Indices.Num(); t += 3)
	{
		const FVertexInstanceID Tri[3] = { Instances[Mesh.Indices[t]], Instances[Mesh.Indices[t + 1]], Instances[Mesh.Indices[t + 2]] };
		MD.CreateTriangle(Group, MakeArrayView(Tri, 3));
	}
}

/** The pirate's skinned mesh, with its LODs, made (or remade in place, so references stay valid) from the generated geometry. */
USkeletalMesh* MakePirateMesh(const TArray<ProcPirate::FMesh>& Lods, const FReferenceSkeleton& Ref, USkeleton* Skeleton, UPhysicsAsset* Physics, UMaterialInterface* Material)
{
	const FString AssetName = FPackageName::GetLongPackageAssetName(PiratePackage);
	UPackage* Package = CreatePackage(PiratePackage);
	Package->FullyLoad();
	USkeletalMesh* SKM = LoadObject<USkeletalMesh>(Package, *AssetName, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (SKM)
	{
		// Empty it the way the modeling tools do before they rebuild a skeletal mesh.
		SKM->PreEditChange(nullptr);
		if (!SKM->GetMorphTargets().IsEmpty())
		{
			SKM->UnregisterAllMorphTarget();
		}
		FSkeletalMeshModel* Imported = SKM->GetImportedModel();
		Imported->EmptyOriginalReductionSourceMeshData();
		Imported->LODModels.Empty();
		Imported->InlineReductionCacheDatas.Empty();
		SKM->SetNumSourceModels(0);
		SKM->GetMaterials().Empty();
		SKM->GetRefSkeleton().Empty();
		SKM->SetSkeleton(nullptr);
		SKM->SetPhysicsAsset(nullptr);
		SKM->ReleaseResources();
		SKM->InvalidateDeriveDataCacheGUID();
		SKM->ClearFlags(RF_Transient);
		SKM->SetFlags(RF_Public | RF_Standalone);
	}
	else
	{
		SKM = NewObject<USkeletalMesh>(Package, FName(*AssetName), RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(SKM);
	}

	const FName Slot(TEXT("Pirate"));
	TArray<FMeshDescription> Descriptions;
	Descriptions.SetNum(Lods.Num());
	TArray<const FMeshDescription*> DescriptionPtrs;
	FBox Bounds(ForceInit);
	for (int32 l = 0; l < Lods.Num(); ++l)
	{
		MakePirateDescription(Lods[l], Ref, Slot, Descriptions[l], Bounds);
		DescriptionPtrs.Add(&Descriptions[l]);
	}

	TArray<FSkeletalMaterial> Materials;
	Materials.Add(FSkeletalMaterial(Material, Slot, Slot));
	SKM->SetHasVertexColors(true);
	SKM->SetVertexColorGuid(FGuid::NewGuid());
	SKM->SetImportedBounds(FBoxSphereBounds(Bounds));
	FStaticToSkeletalMeshConverter::FInitializationParams Params;
	Params.Materials = Materials;
	Params.bRecomputeNormals = false;
	Params.bRecomputeTangents = true;
	if (!FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(SKM, DescriptionPtrs, Ref, Params))
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Could not build the pirate's skeletal mesh"));
		return nullptr;
	}
	SKM->SetSkeleton(Skeleton);
	SKM->SetPhysicsAsset(Physics);
	// LOD switch points (fraction of the screen's height the character covers).
	static const float ScreenSizes[] = { 1.f, 0.3f, 0.1f };
	for (int32 l = 0; l < SKM->GetLODNum() && l < 3; ++l)
	{
		SKM->GetLODInfo(l)->ScreenSize = FPerPlatformFloat(ScreenSizes[l]);
	}
	if (!SKM->GetHasVertexColors())
	{
		SKM->SetHasVertexColors(true);
		SKM->PostEditChange();
	}
	FString LodText;
	for (int32 l = 0; l < Lods.Num(); ++l)
	{
		LodText += FString::Printf(TEXT(" LOD%d %d tris"), l, Lods[l].NumTriangles());
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Skeletal mesh %s:%s, %d LODs built, bounds %s, vertex colours %d"), PiratePackage, *LodText, SKM->GetLODNum(),
		*SKM->GetBounds().GetBox().GetSize().ToString(), SKM->GetHasVertexColors() ? 1 : 0);
	SaveAsset(SKM);
	return SKM;
}

/** Component-space bone transforms of a frame of an animation. */
bool SamplePose(const TCHAR* AnimPath, float Fraction, USkeletalMesh* Mesh, const FReferenceSkeleton& Ref, ProcPirate::FPreviewPose& Out)
{
	UAnimSequence* Anim = LoadObject<UAnimSequence>(nullptr, AnimPath);
	if (!Anim)
	{
		UE_LOG(LogOceanWorldBuild, Warning, TEXT("Missing animation %s"), AnimPath);
		return false;
	}
	FAnimPoseEvaluationOptions Options;
	Options.OptionalSkeletalMesh = Mesh;
	FAnimPose Pose;
	const int32 Frame = FMath::Clamp(FMath::RoundToInt(Fraction * (Anim->GetNumberOfSampledKeys() - 1)), 0, Anim->GetNumberOfSampledKeys() - 1);
	UAnimPoseExtensions::GetAnimPoseAtFrame(Anim, Frame, Options, Pose);
	Out.Name = FString::Printf(TEXT("%s@%d"), *Anim->GetName(), Frame);
	Out.Bones.SetNum(Ref.GetNum());
	for (int32 b = 0; b < Ref.GetNum(); ++b)
	{
		Out.Bones[b] = UAnimPoseExtensions::GetBonePose(Pose, Ref.GetBoneName(b), EAnimPoseSpaces::World);
	}
	return true;
}
} // namespace

bool BuildPirate(const FString& PreviewDir, bool bSave)
{
	const double T0 = FPlatformTime::Seconds();
	USkeletalMesh* Manny = LoadAsset<USkeletalMesh>(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
	USkeleton* Skeleton = LoadAsset<USkeleton>(TEXT("/Game/Characters/Mannequins/Meshes/SK_Mannequin.SK_Mannequin"));
	UPhysicsAsset* Physics = LoadAsset<UPhysicsAsset>(TEXT("/Game/Characters/Mannequins/Rigs/PA_Mannequin.PA_Mannequin"));
	if (!Manny || !Skeleton)
	{
		return false;
	}
	const FReferenceSkeleton& Ref = Manny->GetRefSkeleton();
	if (!PreviewDir.IsEmpty())
	{
		// The bones of the reference pose, for working out proportions.
		TArray<FTransform> Comp;
		Comp.SetNum(Ref.GetNum());
		for (int32 b = 0; b < Ref.GetNum(); ++b)
		{
			const int32 Parent = Ref.GetParentIndex(b);
			Comp[b] = Parent == INDEX_NONE ? Ref.GetRefBonePose()[b] : Ref.GetRefBonePose()[b] * Comp[Parent];
			UE_LOG(LogOceanWorldBuild, Display, TEXT("BONE %3d %-28s parent %-24s at %s"), b, *Ref.GetBoneName(b).ToString(),
				Parent == INDEX_NONE ? TEXT("-") : *Ref.GetBoneName(Parent).ToString(), *Comp[b].GetLocation().ToString());
		}
	}

	TArray<ProcPirate::FMesh> Lods;
	if (!ProcPirate::Generate(Ref, Lods))
	{
		return false;
	}

	if (!PreviewDir.IsEmpty())
	{
		TArray<ProcPirate::FPreviewPose> Poses;
		ProcPirate::FPreviewPose Pose;
		if (SamplePose(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd.MF_Unarmed_Jog_Fwd"), 0.f, Manny, Ref, Pose))
		{
			Poses.Add(Pose);
		}
		if (SamplePose(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd.MF_Unarmed_Jog_Fwd"), 0.5f, Manny, Ref, Pose))
		{
			Poses.Add(Pose);
		}
		if (SamplePose(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_01.MM_Attack_01"), 0.35f, Manny, Ref, Pose))
		{
			Poses.Add(Pose);
		}
		// The mannequin itself, for comparison.
		ProcPirate::FMesh RefMesh;
		if (const FSkeletalMeshModel* Model = Manny->GetImportedModel(); Model && Model->LODModels.Num() > 0)
		{
			const FSkeletalMeshLODModel& LOD = Model->LODModels[0];
			TArray<FSoftSkinVertex> Verts;
			LOD.GetVertices(Verts);
			for (const FSoftSkinVertex& V : Verts)
			{
				RefMesh.Positions.Add(V.Position);
				RefMesh.Normals.Add(FVector3f(V.TangentZ));
				RefMesh.Colors.Add(FColor(170, 170, 178, 60));
			}
			RefMesh.Indices = LOD.IndexBuffer;
		}
		IFileManager::Get().MakeDirectory(*PreviewDir, true);
		ProcPirate::RenderPreview(Lods[0], Ref, Poses, RefMesh.Indices.Num() > 0 ? &RefMesh : nullptr, PreviewDir / TEXT("Pirate.png"));
	}

	if (bSave)
	{
		UMaterial* Material = BuildPirateMaterial();
		if (!MakePirateMesh(Lods, Ref, Skeleton, Physics, Material))
		{
			return false;
		}
		if (GShaderCompilingManager)
		{
			GShaderCompilingManager->FinishAllCompilation();
		}
		if (const FMaterialResource* Res = Material->GetMaterialResource(GMaxRHIShaderPlatform))
		{
			for (const FString& Err : Res->GetCompileErrors())
			{
				UE_LOG(LogOceanWorldBuild, Error, TEXT("%s: %s"), *Material->GetName(), *Err);
			}
		}
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Pirate built in %.1fs"), FPlatformTime::Seconds() - T0);
	return true;
}

} // namespace OceanWorldAssets

#endif // WITH_EDITOR
