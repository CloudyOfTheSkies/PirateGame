#include "OceanWorldAssetBuilder.h"

#if WITH_EDITOR

#include "ProcPlantMeshes.h"
#include "ProcPlantSpecies.h"
#include "ProcTextures.h"
#include "OceanWaves.h"
#include "OceanRainField.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "ProcWorldGenerator.h"
#include "ProceduralOceanWorld.h"
#include "ProcPirate.h"
#include "ProcFarTrees.h"
#include "OceanBuildingKit.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "ShaderCompiler.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Misc/FeedbackContext.h"

#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "StaticMeshAttributes.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"

#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionSubtract.h"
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
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionTwoSidedSign.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionMax.h"
#include "Materials/MaterialExpressionPixelDepth.h"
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
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "ClothingAsset.h"
#include "ClothConfigBase.h"
#include "PointWeightMap.h"
#include "ChaosCloth/ChaosClothConfig.h"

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

/**
 * The world position measured from a point the weather keeps near the camera. (Subtracted in the graph, where world
 * positions keep their full precision however far from the middle of the world they are.)
 */
UMaterialExpression* FromPoint(FGraph& G, const TCHAR* Name)
{
	auto* Mask = G.Add<UMaterialExpressionComponentMask>(-1250);
	Mask->Input.Connect(0, G.Weather(Name));
	Mask->R = Mask->G = Mask->B = 1;
	Mask->A = 0;
	auto* Sub = G.Add<UMaterialExpressionSubtract>(-1100);
	Sub->A.Connect(0, G.WorldPos(WPT_ExcludeAllShaderOffsets));
	Sub->B.Connect(0, Mask);
	return Sub;
}

// The same for the sea, which is seen edge on out to the horizon, where a pixel covers several tiles: from how the
// position itself changes across the screen (the rounding above can't tell one whole tile from none).
const TCHAR* SeaGradHelpers = TEXT(R"(
// (Through float2s: where a shader stage has no derivatives ddx is a plain 0, and float3(0, 0.0) won't compile.)
float2 camDx = ddx(Cam.xy), camDy = ddy(Cam.xy);
float3 posX = float3(camDx, 0.0), posY = float3(camDy, 0.0);
float3 dAx = posX / 1900.0, dAy = posY / 1900.0;
float3 dBx = posX / 560.0, dBy = posY / 560.0;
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
	// (The textures' gradients come from how the position itself changes across the screen: worked out from the frac()'d
	// tiling coordinates they could not tell one whole tile from none, which far off, where a pixel covers several,
	// drew fine stripes across distant mountains and rows of dots across the sea.)
	// (In pieces: one string this long is more than the compiler takes.)
	const FString Code = FString(TEXT(R"(
float3 relX = ddx(Rel), relY = ddy(Rel);
float3 dAx = relX / 400.0, dAy = relY / 400.0;
float3 dBx = relX / 1500.0, dBy = relY / 1500.0;
float3 dCx = relX / 12000.0, dCy = relY / 12000.0;
float2 dDx = relX.xy / 150000.0, dDy = relY.xy / 150000.0;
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
// Right up close the 4 m tiles, so a rock face you stand by is sharp.
float closeUp = 1.0 - smoothstep(1500.0, 4000.0, dist);
[branch] if (closeUp > 0.01)
{
	float3 rClose = Texture2DSampleGrad(RockBC, RockBCSampler, A.yz, dAx.yz, dAy.yz).rgb * tw.x
	              + Texture2DSampleGrad(RockBC, RockBCSampler, A.xz, dAx.xz, dAy.xz).rgb * tw.y
	              + Texture2DSampleGrad(RockBC, RockBCSampler, A.xy, dAx.xy, dAy.xy).rgb * tw.z;
	rNear = lerp(rNear, rClose, closeUp);
}
float rMean = max(dot(Texture2DSampleLevel(RockBC, RockBCSampler, float2(0.5, 0.5), 14.0).rgb, lum), 0.01);
float rockT = dot(lerp(rNear, rFar, far), lum) / rMean;
float warm = saturate(mb * 1.4 - 0.2 + (mv - 0.5) * 0.6);
// Mountain rock: dark grey to brown, with more contrast in the cliff texture, laid down in strata (bands that
// wander up and down the mountain, some of them rusty brown).
float rockD = clamp(lerp(pow(max(rockT, 0.01), 1.35), 1.0, vfar * 0.6), 0.25, 2.6);
float sz = h / 2600.0 + (mb - 0.5) * 2.2 + (mv - 0.5) * 0.7;
float band = 0.5 + 0.5 * sin(sz * 6.2831853);
float rust = smoothstep(0.55, 0.85, 0.5 + 0.5 * sin(sz * 2.7 + 1.3));
// The strata are 26 m apart: once a pixel spans a good part of one they only flicker as thin stripes across the
// mountain, so they fade out with distance (by how much height a pixel covers), the rust bands a little later.
float hFoot = (abs(ddx(h)) + abs(ddy(h))) / 2600.0;
band = lerp(0.5, band, 1.0 - smoothstep(0.1, 0.35, hFoot));
rust *= 1.0 - smoothstep(0.25, 0.8, hFoot);
float3 rock = lerp(float3(0.135, 0.13, 0.125), float3(0.19, 0.165, 0.135), warm) * lerp(0.8, 1.14, band) * lerp(0.86, 1.1, mv) * rockD;
rock = lerp(rock, rock * float3(0.92, 0.8, 0.66), rust * 0.6);
float3 sandstone = lerp(float3(0.40, 0.24, 0.14), float3(0.48, 0.33, 0.20), warm) * lerp(0.85, 1.15, mv) * clamp(lerp(rockT, 1.0, vfar * 0.7), 0.3, 2.2);
rock = lerp(rock, sandstone, desert);
// Scree: broken, paler rock fanning out below the cliffs on slopes too steep for turf but not sheer, high on the
// mountains; it sets the dark crags apart from a long way off.
float slopeN = 1.0 - saturate(n.z);
float scree = rockW * smoothstep(0.14, 0.24, slopeN) * (1.0 - smoothstep(0.36, 0.48, slopeN)) * saturate(alpine * 1.5 + (h - 50000.0) / 50000.0)
	* (1.0 - desert) * smoothstep(0.35, 0.6, mv + (mb - 0.5) * 0.6);
[branch] if (scree > 0.01)
{
	float peb = dot(TEX2(S4), lum) / max(dot(Texture2DSampleLevel(S4, S4Sampler, float2(0.5, 0.5), 14.0).rgb, lum), 0.01);
	float3 screeCol = float3(0.27, 0.26, 0.245) * lerp(0.7, 1.25, saturate(peb * 0.5)) * lerp(0.9, 1.1, mv);
	rock = lerp(rock, screeCol, scree * 0.85);
}

// Grass: lush meadow, dry gold, forest floor under the trees, alpine turf up high, clover in the hills.
float dry = saturate(dryness + (mb - 0.5) * 0.5 + (mv - 0.5) * 0.3);
float wF = smoothstep(0.3, 0.75, treeCover);
float wA = alpine * (1.0 - wF);
float rest = 1.0 - wF - wA;
float wD = smoothstep(0.3, 0.85, dry) * rest;
rest -= wD;
float wC = saturate(hills * 0.5 + smoothstep(0.6, 0.85, mv) * 0.35) * rest;
float wL = max(rest - wC, 0.0);
)")) + TEXT(R"(
// Close round the viewer the 3D lawn stands on this ground (it grows wherever these grasses show). Under it is the
// shaded bottom of the grass, green all over: only rain churns the worst trodden places in it to mud (dry earth under
// dry grass, gritty soil up high). Out where the lawn sinks away into the ground the grass textures take over again.
float lawn = 1.0 - smoothstep(2600.0, 4200.0, dist);
float grassW = wL + wD + wA + wC;
float soilDry = saturate((wD + wA * 0.7) / max(grassW, 0.001));
float3 grass = float3(0.0, 0.0, 0.0);
[branch] if (wL > 0.01) grass += TEX2(G0) * wL;
[branch] if (wD > 0.01) grass += TEX2(G1) * wD;
[branch] if (wA > 0.01) grass += TEX2(G3) * wA;
[branch] if (wC > 0.01) grass += TEX2(G4) * wC;
float patchN = dot(Texture2DSampleGrad(Macro, MacroSampler, B.xy, dBx.xy, dBy.xy).rgb, float3(0.333, 0.333, 0.334));
float bare = smoothstep(0.66, 0.78, patchN + (mv - 0.5) * 0.3) * lawn * smoothstep(0.3, 0.8, saturate(RainWet));
grass *= lerp(1.0, 0.7, lawn);
[branch] if (bare > 0.001 && grassW > 0.01)
{
	float3 soil = lerp(TEX2(M0), TEX2(M1), soilDry);
	soil = lerp(soil, dot(soil, lum) * float3(1.0, 0.97, 0.92) * 1.15, alpine * 0.6);
	grass = lerp(grass, soil * grassW, bare);
}
float3 meadow = grass;
[branch] if (wF > 0.01) meadow += TEX2(G2) * wF;
meadow *= lerp(0.85, 1.12, mb) * lerp(1.0, 0.8, wF);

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
float3 snow = float3(0.86, 0.89, 0.93) * lerp(0.92, 1.03, mv) * lerp(0.93, 1.03, saturate(rockT * 0.5));
// (Close up, wind-packed grain from the white coral sand's texture, so a snowfield isn't one flat smear of white.)
[branch] if (snowC > 0.01 && dist < 6000.0)
{
	float grain = dot(TEX2(S3), lum) / max(dot(Texture2DSampleLevel(S3, S3Sampler, float2(0.5, 0.5), 14.0).rgb, lum), 0.01);
	snow *= lerp(1.0, lerp(0.8, 1.08, saturate(grain * 0.5)), 1.0 - smoothstep(2500.0, 6000.0, dist));
}
col = lerp(col, snow, snowC);

// The seasons: the grass dies back to straw in late autumn and winter, fallen leaves lie in drifts under the trees from
// mid autumn into winter, and frost whitens the open ground (the flatter, the more) in the depths of winter.
float landOk = (1.0 - under) * (1.0 - snowC);
[branch] if (GrassDead > 0.01)
{
	float grassy = saturate(grassW) * (1.0 - sandW) * (1.0 - rockW) * landOk;
	float3 straw = dot(col, lum) * float3(1.85, 1.45, 0.72) + float3(0.025, 0.018, 0.006);
	col = lerp(col, straw, grassy * GrassDead * lerp(0.55, 1.0, mv));
}
[branch] if (Litter > 0.01)
{
	float litterW = saturate(treeCover * 2.2 - 0.35) * landOk * (1.0 - rockW) * (1.0 - sandW * 0.85);
	float drift = smoothstep(0.3, 0.7, mb * 0.6 + mv * 0.6 + Litter * 0.45 - 0.35);
	float3 fallen = lerp(lerp(float3(0.17, 0.07, 0.025), float3(0.25, 0.14, 0.035), mv), float3(0.11, 0.07, 0.04), saturate(1.0 - Litter * 1.4) + (1.0 - mb) * 0.3);
	col = lerp(col, fallen, litterW * drift * saturate(Litter * 1.5));
}
float frostW = 0.0;
[branch] if (Frost > 0.01)
{
	frostW = Frost * landOk * saturate(n.z * 1.6 - 0.35) * lerp(0.65, 1.0, mv) * (1.0 - sandW * 0.6) * (1.0 - wet);
	col = lerp(col, float3(0.70, 0.74, 0.79) * lerp(0.9, 1.05, mb), frostW * 0.8);
}
)") + TEXT(R"(

// Up close, rock and the soil under the lawn get the bumps of the cliff texture's normal map (triplanar, added to
// the surface normal in each projection's plane).
float3 nOut = n;
float bumps = max(rockW, snowW * 0.8) * (1.0 - sandW * 0.8) + bare * grassW * (1.0 - sandW) * 0.6;
bumps *= (1.0 - snowC * 0.45) * (1.0 - saturate((dist - 6000.0) / 6000.0)) * (1.0 - under);
[branch] if (bumps > 0.01)
{
	float2 bx = Texture2DSampleGrad(RockN, RockNSampler, B.yz, dBx.yz, dBy.yz).xy * 2.0 - 1.0;
	float2 by = Texture2DSampleGrad(RockN, RockNSampler, B.xz, dBx.xz, dBy.xz).xy * 2.0 - 1.0;
	float2 bz = Texture2DSampleGrad(RockN, RockNSampler, B.xy, dBx.xy, dBy.xy).xy * 2.0 - 1.0;
	// (Right up close the 4 m tiles' bumps, like the colour.)
	[branch] if (closeUp > 0.01)
	{
		bx = lerp(bx, Texture2DSampleGrad(RockN, RockNSampler, A.yz, dAx.yz, dAy.yz).xy * 2.0 - 1.0, closeUp);
		by = lerp(by, Texture2DSampleGrad(RockN, RockNSampler, A.xz, dAx.xz, dAy.xz).xy * 2.0 - 1.0, closeUp);
		bz = lerp(bz, Texture2DSampleGrad(RockN, RockNSampler, A.xy, dAx.xy, dAy.xy).xy * 2.0 - 1.0, closeUp);
	}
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
rough = lerp(rough, 0.6, frostW * 0.6);
// After rain the ground is darker and shines; flat ground stays wet longest, steep rock drains.
float rainWet = saturate(RainWet) * (1.0 - snowC) * (1.0 - under) * lerp(0.55, 1.0, saturate(n.z * 1.4 - 0.2));
col *= lerp(1.0, lerp(0.7, 0.8, sandW), rainWet);
rough = lerp(rough, lerp(0.5, 0.58, treeCover), rainWet * 0.85);
// Mud: the patches of bare earth soak up the rain and stay wet longest: dark, rich and glossy.
float mud = bare * grassW * (1.0 - sandW) * (1.0 - rockW) * (1.0 - snowC) * (1.0 - under) * (1.0 - soilDry * 0.5);
float mudWet = saturate(saturate(RainWet) * 1.6) * mud;
col = lerp(col, dot(col, lum) * float3(0.62, 0.45, 0.3), mudWet);
rough = lerp(rough, 0.36, mudWet);
)") + TEXT(R"(
// Puddles: in steady rain water gathers on flat ground in the hollows of the bare patches, the deepest first, and
// lies dark and still, mirroring the sky, with rings where the drops land.
float puddle = 0.0;
float pool = max(Puddles, Ice * 0.55);
float puddleOk = saturate(pool * 8.0) * smoothstep(0.975, 0.995, n.z) * (1.0 - sandW * 0.85) * (1.0 - rockW) * (1.0 - snowC)
	* (1.0 - under) * (1.0 - quick) * (1.0 - smoothstep(6000.0, 12000.0, dist));
[branch] if (puddleOk > 0.001)
{
	// The lie of the land, too fine for the terrain mesh: smooth hollows 5 m and 2 m across (repeating every 120 m).
	float hollow = 0.0;
	[unroll] for (int po = 0; po < 2; po++)
	{
		float cells = po == 0 ? 24.0 : 60.0;
		float2 hg = C.xy * cells;
		float2 hi = floor(hg);
		float2 hf = hg - hi;
		hf = hf * hf * hf * (hf * (hf * 6.0 - 15.0) + 10.0);
		float4 hx = float4(hi.x, hi.x + 1.0, hi.x, hi.x + 1.0);
		float4 hy = float4(hi.y, hi.y, hi.y + 1.0, hi.y + 1.0);
		hx -= cells * step(cells, hx);
		hy -= cells * step(cells, hy);
		float4 hr = frac(sin(hx * 127.1 + hy * 311.7 + po * 74.7) * 43758.5453);
		hollow += lerp(lerp(hr.x, hr.y, hf.x), lerp(hr.z, hr.w, hf.x), hf.y) * (po == 0 ? 0.65 : 0.35);
	}
	// The deepest hollows fill first; round each puddle the ground is soaked dark.
	float puddleLevel = lerp(0.95, 0.6, saturate(pool));
	puddle = smoothstep(puddleLevel, puddleLevel + 0.03, hollow) * puddleOk;
	float damp = smoothstep(puddleLevel - 0.08, puddleLevel, hollow) * puddleOk * (1.0 - puddle);
	col *= 1.0 - 0.35 * damp;
	rough = lerp(rough, 0.42, damp);
}
[branch] if (puddle > 0.001)
{
	col = lerp(col, col * 0.22 + float3(0.008, 0.01, 0.012), puddle);
	rough = lerp(rough, 0.025, puddle);
	// Frozen over: pale grey-blue ice, cloudy at its edges, no rings.
	col = lerp(col, float3(0.42, 0.5, 0.56) * lerp(0.85, 1.1, mv), puddle * Ice * 0.85);
	rough = lerp(rough, 0.12, puddle * Ice);
	float2 rip = float2(0.0, 0.0);
	[branch] if (Ripples > 0.01 && Ice < 0.5)
	{
		// Rings spreading from the drops: one drop in each 40 cm square, again and again (in two overlapping grids).
		[unroll] for (int pk = 0; pk < 2; pk++)
		{
			float2 pg = A.xy * 10.0 + 0.5 * pk;
			float2 pid = fmod(floor(pg), 10.0);
			float rnd = frac(sin(dot(pid + 17.0 * pk, float2(12.9898, 78.233))) * 43758.5453);
			float2 pc = (float2(frac(rnd * 13.7), frac(rnd * 71.3)) - 0.5) * 0.4;
			float tt = frac(T * 1.3 + rnd * 7.0);
			float2 dv = frac(pg) - 0.5 - pc;
			float pr = length(dv) + 1e-4;
			float ring = sin(clamp((pr - tt * 0.45) * 28.0, -3.14159, 3.14159)) * (1.0 - tt) * step(frac(rnd * 31.7), Ripples * 1.2);
			rip += dv / pr * ring;
		}
	}
	rip *= 1.0 - smoothstep(1200.0, 3000.0, dist);
	nOut = normalize(lerp(nOut, normalize(float3(rip * 0.12, 1.0)), puddle));
	NormalWS = nOut;
}
// Sandstorm: the wind picks the loose sand up off the dunes and beaches and streams it along the ground in sheets
// and streaks that race downwind.
[branch] if (SandBlow > 0.01 && sandW > 0.01 && dist < 80000.0)
{
	// (Long streamers lying along the wind, sliding down it: one set quick and fine, the other slower and broad.)
	float2 wd = WindD.xy;
	float al = dot(SandRel.xy, wd) - Drift.x;
	float ac = dot(SandRel.xy, float2(-wd.y, wd.x));
	float2 su1 = float2(al / 4400.0, ac / 900.0);
	float2 su2 = float2((al - Drift.x) / 2200.0, ac / 330.0 + 0.37);
	float fl1 = dot(Texture2DSampleGrad(Macro, MacroSampler, su1, ddx(su1) * 4.0 + 0.012, ddy(su1) * 4.0).rgb, float3(0.333, 0.333, 0.334));
	float fl2 = dot(Texture2DSampleGrad(Macro, MacroSampler, su2, ddx(su2) * 4.0 + 0.012, ddy(su2) * 4.0).rgb, float3(0.333, 0.333, 0.334));
	float flow = smoothstep(0.38, 0.66, fl1 * 0.55 + fl2 * 0.45);
	float blow = SandBlow * sandW * (1.0 - under) * (1.0 - wet) * (1.0 - rainWet) * (1.0 - snowC) * (1.0 - smoothstep(40000.0, 80000.0, dist));
	col = lerp(col, col * lerp(0.85, 1.28, flow) + float3(0.03, 0.022, 0.013) * flow, blow);
}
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
		{ TEXT("Puddles"), G.Weather(TEXT("Puddles")) },
		{ TEXT("Ripples"), G.Weather(TEXT("RainRipples")) },
		{ TEXT("SandBlow"), G.Weather(TEXT("SandBlow")) },
		{ TEXT("Drift"), G.Weather(TEXT("SandDrift")) },
		{ TEXT("WindD"), G.Weather(TEXT("WindDir")) },
		{ TEXT("SandRel"), FromPoint(G, TEXT("WaveOrigin")) },
		{ TEXT("GrassDead"), G.Weather(TEXT("GrassDead")) },
		{ TEXT("Litter"), G.Weather(TEXT("Litter")) },
		{ TEXT("Frost"), G.Weather(TEXT("Frost")) },
		{ TEXT("Ice"), G.Weather(TEXT("Ice")) },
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

/** A small white texture: the sea materials' distance-from-shore map until UOceanWeather has built the real one. */
UTexture2D* BuildWhiteTexture()
{
	const int32 Size = 4;
	TArray<uint8> Pixels;
	Pixels.Init(255, Size * Size);
	UTexture2D* Tex = CreateOrLoad<UTexture2D>(FString(TextureDir) / TEXT("T_OW_White"));
	Tex->PreEditChange(nullptr);
	Tex->Source.Init(Size, Size, 1, 1, TSF_G8, Pixels.GetData());
	Tex->SRGB = false;
	Tex->CompressionSettings = TC_Grayscale;
	Tex->MipGenSettings = TMGS_NoMipmaps;
	Tex->AddressX = TA_Clamp;
	Tex->AddressY = TA_Clamp;
	Tex->PostEditChange();
	SaveAsset(Tex);
	return Tex;
}

/** The inputs every wave node reads: WRel, SRel, BRel (world position from the waves' origin, the shore map's middle and the sea floor map's). */
TArray<FIn> WaveInputs(FGraph& G, UTexture2D* White)
{
	auto* Shore = G.Add<UMaterialExpressionTextureObjectParameter>();
	Shore->ParameterName = TEXT("ShoreTex");
	Shore->Texture = White;
	Shore->AutoSetSampleType();
	auto* Bed = G.Add<UMaterialExpressionTextureObjectParameter>();
	Bed->ParameterName = TEXT("SeabedTex");
	Bed->Texture = White;
	Bed->AutoSetSampleType();
	TArray<FIn> In = {
		{ TEXT("WRel"), FromPoint(G, TEXT("WaveOrigin")) },
		{ TEXT("SRel"), FromPoint(G, TEXT("ShoreOrigin")) },
		{ TEXT("SO"), G.Weather(TEXT("ShoreOrigin")) },
		{ TEXT("ShoreTex"), Shore },
		{ TEXT("BRel"), FromPoint(G, TEXT("SeabedOrigin")) },
		{ TEXT("BO"), G.Weather(TEXT("SeabedOrigin")) },
		{ TEXT("SeabedTex"), Bed },
		{ TEXT("Tide"), G.Weather(TEXT("Tide")) },
		{ TEXT("Cam"), G.WorldPos(WPT_CameraRelativeNoOffsets) },
	};
	for (int32 i = 0; i < OceanWaves::Num; ++i)
	{
		In.Add({ FName(*FString::Printf(TEXT("W%d"), i)), G.Weather(*FString::Printf(TEXT("Wave%d"), i)) });
		In.Add({ FName(*FString::Printf(TEXT("P%d"), i)), G.Weather(*FString::Printf(TEXT("WaveP%d"), i)) });
	}
	return In;
}

/**
 * How much of each wave there is here (the same sums as OceanWaves::HeightAt): the wind's waves are sheltered near the
 * shore (the shore map), the swell less so, and all of them are cut down to what the water's depth allows (the sea
 * floor map round the camera). Where they are cut down they are breaking (surf, 0..1). Also how far off the camera is.
 */
FString WaveSetup()
{
	FString Code = TEXT(R"(
float4 Wv[8] = { W0, W1, W2, W3, W4, W5, W6, W7 };
float4 Pv[8] = { P0, P1, P2, P3, P4, P5, P6, P7 };
float2 suv = SRel.xy / max(SO.z, 1.0) + 0.5;
float inMap = SO.w * step(0.0, suv.x) * step(suv.x, 1.0) * step(0.0, suv.y) * step(suv.y, 1.0);
float sv = Texture2DSampleLevel(ShoreTex, ShoreTexSampler, saturate(suv), 0).r;
float shore = lerp(1.0, smoothstep(0.0, 1.0, sv), inMap);
float windScale = lerp(SHOREMIN, 1.0, shore);
float swellScale = lerp(SWELLMIN, 1.0, shore);
float crestSum = 0.0;
[unroll] for (int ci = 0; ci < 8; ci++)
{
	crestSum += Wv[ci].w * (ci < 6 ? windScale : swellScale);
}
float2 buv = BRel.xy / max(BO.z, 1.0) + 0.5;
float inBed = BO.w * step(0.0, buv.x) * step(buv.x, 1.0) * step(0.0, buv.y) * step(buv.y, 1.0);
float bedV = clamp(Texture2DSampleLevel(SeabedTex, SeabedTexSampler, saturate(buv), 0).r * 2.0 - 1.0, -0.9999, 0.9999);
float bed = SEABEDSCALE * 50.0 * log((1.0 + bedV) / (1.0 - bedV));
float waterDepth = inBed > 0.5 ? Tide - bed : 10000000.0;
float room = BREAKRATIO * max(waterDepth, 0.0);
float deepScale = saturate(room / max(crestSum, 1.0));
float surf = saturate((crestSum / max(room, 1.0) - 0.8) * 2.0) * step(0.5, inBed);
float sc[8];
[unroll] for (int si = 0; si < 8; si++)
{
	sc[si] = (si < 6 ? windScale : swellScale) * deepScale;
}
float waveDist = length(Cam.xy);
)");
	Code.ReplaceInline(TEXT("SHOREMIN"), *FString::Printf(TEXT("%.4f"), OceanWaves::ShoreMin));
	Code.ReplaceInline(TEXT("SWELLMIN"), *FString::Printf(TEXT("%.4f"), OceanWaves::ShoreMinSwell));
	Code.ReplaceInline(TEXT("BREAKRATIO"), *FString::Printf(TEXT("%.4f"), OceanWaves::BreakRatio));
	Code.ReplaceInline(TEXT("SEABEDSCALE"), *FString::Printf(TEXT("%.4f"), OceanWaves::SeabedScaleM));
	return Code;
}

/** Gerstner waves: where the sea's surface moves to (the points of the mesh that are fine enough for each wave), on the tide. */
const TCHAR* WaveMove = TEXT(R"(
float3 waveOff = float3(0.0, 0.0, Tide);
[unroll] for (int wi = 0; wi < 8; wi++)
{
	float wa = Wv[wi].w * sc[wi] * (1.0 - smoothstep(0.55, 1.0, waveDist / max(Pv[wi].z, 1.0)));
	float wph = Wv[wi].z * dot(Wv[wi].xy, WRel.xy) + Pv[wi].x;
	waveOff.xy += Pv[wi].y * wa * Wv[wi].xy * cos(wph);
	waveOff.z += wa * sin(wph);
}
return waveOff;
)");

/**
 * The waves' slope (ws) at this pixel, how steep (wn.z: below about 0.6 a crest is folding over and breaking), how far
 * up a crest (crest, -1..1) it is, and how far up one of the swell's crests (swellZ, -1..1).
 */
const TCHAR* WaveSlope = TEXT(R"(
float3 wn = float3(0.0, 0.0, 1.0);
float crestZ = 0.0, crestA = 0.0, waveLost = 0.0;
// How much sea one pixel covers (cm, along the view): a wave less than a few pixels long would only shimmer.
float eyeDist = max(length(Cam), 1.0);
float foot = eyeDist * 0.0012 / max(abs(Cam.z) / eyeDist, 0.08);
[unroll] for (int wi = 0; wi < 8; wi++)
{
	float seen = smoothstep(4.0, 10.0, 6.2831853 / max(Wv[wi].z, 1e-6) / foot);
	float wfull = Wv[wi].w * sc[wi];
	float wa = wfull * seen;
	waveLost += (1.0 - seen) * wfull * wfull * Wv[wi].z * Wv[wi].z;
	float wph = Wv[wi].z * dot(Wv[wi].xy, WRel.xy) + Pv[wi].x;
	float wka = Wv[wi].z * wa;
	wn.xy -= Wv[wi].xy * wka * cos(wph);
	wn.z -= Pv[wi].y * wka * sin(wph);
	crestZ += wa * sin(wph);
	crestA += wa;
}
float2 ws = wn.xy / max(wn.z, 0.3);
float crest = crestZ / max(crestA, 1.0);
float swellZ = (Wv[6].w * sin(Wv[6].z * dot(Wv[6].xy, WRel.xy) + Pv[6].x) + Wv[7].w * sin(Wv[7].z * dot(Wv[7].xy, WRel.xy) + Pv[7].x))
	/ max(Wv[6].w + Wv[7].w, 1.0);
)");

/** Moves the sea's surface with the waves and the tide. */
void ConnectWaves(FGraph& G, UTexture2D* White)
{
	UMaterialExpressionCustom* Move = G.Custom(TEXT("Waves"), WaveSetup() + WaveMove, CMOT_Float3, WaveInputs(G, White));
	G.Data()->WorldPositionOffset.Connect(0, Move);
}

/** A tiling foam texture: R a lacy network of bubbles (its values spread evenly over 0..1, so a threshold of 1 - c covers
 *  about c of the sea), G broad patches. */
UTexture2D* BuildSeaFoamTexture()
{
	const int32 Size = 512;
	// Jittered cells on a grid of N x N that wraps round the tile: the distance to the nearest cell edge (F2 - F1).
	auto Worley = [Size](int32 N, uint32 Seed, TArray<float>& Out)
	{
		TArray<FVector2f> Pts;
		Pts.SetNumUninitialized(N * N);
		FProcRandom Rng(Seed);
		for (FVector2f& P : Pts)
		{
			P = FVector2f(0.1f + 0.8f * Rng.Unit(), 0.1f + 0.8f * Rng.Unit());
		}
		Out.SetNumUninitialized(Size * Size);
		ParallelFor(Size, [&](int32 Y)
		{
			for (int32 X = 0; X < Size; ++X)
			{
				const float U = (X + 0.5f) / Size * N, V = (Y + 0.5f) / Size * N;
				const int32 Cx = FMath::FloorToInt32(U), Cy = FMath::FloorToInt32(V);
				float F1 = 1e9f, F2 = 1e9f;
				for (int32 j = -2; j <= 2; ++j)
				{
					for (int32 i = -2; i <= 2; ++i)
					{
						const int32 Ix = ((Cx + i) % N + N) % N, Iy = ((Cy + j) % N + N) % N;
						const FVector2f C = FVector2f(float(Cx + i), float(Cy + j)) + Pts[Iy * N + Ix];
						const float D = FVector2f::Distance(C, FVector2f(U, V));
						if (D < F1)
						{
							F2 = F1;
							F1 = D;
						}
						else if (D < F2)
						{
							F2 = D;
						}
					}
				}
				Out[Y * Size + X] = F2 - F1;
			}
		});
	};
	TArray<float> A, B, C, Patch;
	Worley(14, 911u, A);
	Worley(37, 1733u, B);
	Worley(90, 2477u, C);
	Worley(4, 3301u, Patch);
	TArray<float> Lace;
	Lace.SetNumUninitialized(Size * Size);
	for (int32 i = 0; i < Size * Size; ++i)
	{
		// Bright along the cells' edges (the walls of the bubbles), the small bubbles inside the big ones.
		const float Ea = FMath::Exp(-A[i] / 0.10f), Eb = FMath::Exp(-B[i] / 0.12f), Ec = FMath::Exp(-C[i] / 0.15f);
		Lace[i] = 0.5f * Ea + 0.35f * Eb + 0.25f * Ec;
	}
	// Spread both evenly over 0..1 (by rank).
	auto Equalise = [Size](TArray<float>& V)
	{
		TArray<int32> Order;
		Order.SetNumUninitialized(V.Num());
		for (int32 i = 0; i < V.Num(); ++i)
		{
			Order[i] = i;
		}
		Order.Sort([&V](int32 L, int32 R) { return V[L] < V[R]; });
		TArray<float> Out;
		Out.SetNumUninitialized(V.Num());
		for (int32 r = 0; r < Order.Num(); ++r)
		{
			Out[Order[r]] = float(r) / float(Order.Num() - 1);
		}
		V = MoveTemp(Out);
	};
	for (float& P : Patch)
	{
		P = -P; // (the middles of the big cells are the patches)
	}
	Equalise(Lace);
	Equalise(Patch);
	TArray<FColor> Pixels;
	Pixels.SetNumUninitialized(Size * Size);
	for (int32 i = 0; i < Size * Size; ++i)
	{
		Pixels[i] = FColor(uint8(FMath::RoundToInt32(Lace[i] * 255.f)), uint8(FMath::RoundToInt32(Patch[i] * 255.f)), 0, 255);
	}
	UTexture2D* Tex = CreateOrLoad<UTexture2D>(FString(TextureDir) / TEXT("T_OW_SeaFoam"));
	Tex->PreEditChange(nullptr);
	Tex->Source.Init(Size, Size, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
	Tex->SRGB = false;
	Tex->CompressionSettings = TC_Default;
	Tex->LODGroup = TEXTUREGROUP_World;
	Tex->MipGenSettings = TMGS_FromTextureGroup;
	Tex->PostEditChange();
	SaveAsset(Tex);
	return Tex;
}

/** The expression that reads the scene's depth without the water (the sea floor seen through it): only single layer
 *  water materials can use it. (Its class is not exported from the engine, so it is made by name.) */
UMaterialExpression* SceneDepthWithoutWater(FGraph& G)
{
	UClass* Class = FindObject<UClass>(nullptr, TEXT("/Script/Engine.MaterialExpressionSceneDepthWithoutWater"));
	if (!Class)
	{
		UE_LOG(LogOceanWorldBuild, Warning, TEXT("No MaterialExpressionSceneDepthWithoutWater: the foam at the water's edge is left out"));
		return nullptr;
	}
	UMaterialExpression* E = UMaterialEditingLibrary::CreateMaterialExpression(G.M, Class, -1400, G.Row);
	G.Row += 140;
	return E;
}

UMaterial* BuildWaterMaterial(UTexture2D* WaterNormal, UTexture2D* Foam)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Water"));
	M->SetShadingModel(MSM_SingleLayerWater);
	FGraph G(M);
	UTexture2D* White = BuildWhiteTexture();
	UMaterialExpression* BedDepth = SceneDepthWithoutWater(G);
	const FString Code = FString(SeaGradHelpers) + TEXT(R"(
float2 u1 = A.xy + T * float2(0.0105, 0.0062);
float2 u2 = B.xy + T * float2(-0.021, 0.029);
float2 u3 = D.yx + T * float2(0.0036, -0.0027);
float2 dDx = posX.xy / 6100.0, dDy = posY.xy / 6100.0;
float3 n1, n2, n3;
n1.xy = Texture2DSampleGrad(WaterN, WaterNSampler, u1, dAx.xy, dAy.xy).xy * 2.0 - 1.0;
n2.xy = Texture2DSampleGrad(WaterN, WaterNSampler, u2, dBx.xy, dBy.xy).xy * 2.0 - 1.0;
n3.xy = Texture2DSampleGrad(WaterN, WaterNSampler, u3, dDx.yx, dDy.yx).xy * 2.0 - 1.0;
// (Each layer fades out where a pixel covers a good part of one of its tiles: it would only shimmer there.)
float3 finer = float3(max(length(dAx.xy), length(dAy.xy)), max(length(dBx.xy), length(dBy.xy)), max(length(dDx), length(dDy)));
float3 keep = 1.0 - smoothstep(0.12, 0.4, finer);
float2 s = n1.xy * keep.x + n2.xy * 0.7 * keep.y + n3.xy * 0.8 * keep.z;
// Rougher the stronger the wind.
s *= Waves;
// Calmer looking far away (the detail averages out) and up close the full ripples.
s *= lerp(1.0, 0.3, saturate(length(Rel) / 150000.0));
)") + WaveSetup() + WaveSlope + TEXT(R"(
// --- Foam ---
// Lace at two sizes, drifting slowly; broad patches so it lies in streaks and clumps rather than evenly.
float2 dFx = posX.xy / 700.0, dFy = posY.xy / 700.0;
float2 dGx = posX.xy / 230.0, dGy = posY.xy / 230.0;
float lace = Texture2DSampleGrad(FoamTex, FoamTexSampler, F1.xy + T * float2(0.0021, 0.0013), dFx, dFy).r * 0.6
           + Texture2DSampleGrad(FoamTex, FoamTexSampler, F2.yx - T * float2(0.0017, 0.0031), dGy, dGx).r * 0.4;
float patchy = Texture2DSampleGrad(FoamTex, FoamTexSampler, F3.xy, posX.xy / 5200.0, posY.xy / 5200.0).g;
// 1. White horses: on the tops of the crests and wherever a crest grows so steep that it folds over, more of them the
//    stronger the wind (none in a light breeze, the crests streaked white in a gale).
float fold = saturate((0.68 - wn.z) * 2.5);
float caps = (saturate((crest - 0.25) * 1.6) * (0.5 + 0.8 * patchy) + fold) * Whitecaps;
// 2. The surf: where the shallows cut the waves down they break. White water rides in on the swell's crests, with a thin
//    scum of bubbles left between them; in the last few centimetres of water it gives way to the wash.
float breaking = surf * (1.0 - smoothstep(12.0, 30.0, crestSum / max(room, 1.0)));
//    (Never solid: only the tops of the crests break, and the water shows through the lace.)
float surfLine = 0.75 * smoothstep(0.5, 1.0, swellZ) + 0.25 * smoothstep(0.5, 0.95, crest);
float surfCover = breaking * saturate(0.06 + surfLine) * (0.22 + 0.42 * patchy);
// 3. The wash: a frothy edge where the water runs thin over the sand, rocks and posts. (The depth seen through the water,
//    turned from along the view to straight down; only near the camera, where that depth is precise.)
float edgeView = max(BedDepth - PixDepth, 0.0);
float edge = edgeView * length(Rel) / max(PixDepth, 1.0) * abs(normalize(V).z);
// (Only the last few centimetres: deeper than that, on a gently shelving beach, it made a solid white strip 20 m wide.)
float wash = (1.0 - smoothstep(0.5, 3.0 + 7.0 * surf, edge)) * step(1.0, BedDepth) * (1.0 - smoothstep(25000.0, 40000.0, PixDepth));
// Broken into lace and streaks, as the swash leaves it.
wash *= saturate(0.3 + 0.9 * patchy);
float cover = saturate(max(max(caps, surfCover), wash * 0.7));
// Far away the lace would only shimmer: a soft average there.
float farAmt = saturate(length(Rel) / 90000.0);
float foam = lerp(saturate((lace - (1.0 - cover)) * 3.5 + cover * 0.15), cover * 0.6, farAmt);
foam = saturate(foam);
FoamOut = foam;
Rough = lerp(0.05, 0.17, saturate(sqrt(waveLost) * 2.5));
Rough = lerp(Rough, 0.6, foam);
// The sky mirrored at grazing angles (Fresnel), for the surface colour under the foam where it thins out.
float3 nW = normalize(float3(s * 0.35 + ws * 0.6, 1.0));
float ndvLow = lerp(0.2, 0.05, saturate(length(Rel) / 250000.0));
float ndv = dot(nW, normalize(V));
ndv = saturate(0.5 * (ndv + sqrt(ndv * ndv + 4.0 * ndvLow * ndvLow)));
float3 deepTint = float3(0.006, 0.02, 0.028) * saturate(0.5 + 0.5 * crest + 0.5 * wn.z);
float3 sea = deepTint + SkyReflection.rgb * (0.02 + 0.98 * pow(1.0 - ndv, 5.0));
// Foam is white, a little blue-grey in its shadowed hollows.
SkyRefl = lerp(sea, float3(0.78, 0.82, 0.84) * (0.85 + 0.15 * lace), saturate(foam * 1.5));
// (-OceanWorldFoamDebug: the white horses red, the surf green, the wash blue.)
if (FoamDebug > 0.5)
{
	SkyRefl = FoamDebug > 1.5 ? float3(saturate(waterDepth / 500.0), deepScale, inBed) : float3(saturate(caps), saturate(surfCover), saturate(wash));
	FoamOut = 1.0;
}
float3 nOut = normalize(float3((s + ws) * (1.0 - 0.6 * foam), 1.0));
float3 vOut = normalize(V);
return normalize(nOut + vOut * max(0.07 - dot(nOut, vOut), 0.0));
)");
	TArray<FIn> NormalIn = WaveInputs(G, White);
	NormalIn.Append({
		{ TEXT("A"), G.FracWorld(1900.0) },
		{ TEXT("B"), G.FracWorld(560.0) },
		{ TEXT("D"), G.FracWorld(6100.0) },
		{ TEXT("F1"), G.FracWorld(700.0) },
		{ TEXT("F2"), G.FracWorld(230.0) },
		{ TEXT("F3"), G.FracWorld(5200.0) },
		{ TEXT("Rel"), G.WorldPos(WPT_CameraRelative) },
		{ TEXT("V"), G.Add<UMaterialExpressionCameraVectorWS>() },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("WaterN"), G.TexObject(WaterNormal) },
		{ TEXT("FoamTex"), G.TexObject(Foam) },
		{ TEXT("BedDepth"), BedDepth },
		{ TEXT("PixDepth"), G.Add<UMaterialExpressionPixelDepth>() },
		{ TEXT("SkyReflection"), G.Vector(TEXT("SkyReflection"), FLinearColor(0.25f, 0.38f, 0.6f)) },
		{ TEXT("Waves"), G.Weather(TEXT("Waves")) },
		{ TEXT("Whitecaps"), G.Weather(TEXT("Whitecaps")) },
		{ TEXT("FoamDebug"), G.Scalar(TEXT("FoamDebug"), 0.f) },
	});
	if (!BedDepth)
	{
		NormalIn.RemoveAll([](const FIn& In) { return In.Name == TEXT("BedDepth"); });
		NormalIn.Add({ TEXT("BedDepth"), G.Scalar(TEXT("NoBedDepth"), 1000000.f) });
	}
	UMaterialExpressionCustom* Normal = G.Custom(TEXT("Water ripples, waves and foam"), Code, CMOT_Float3, NormalIn,
		{ { TEXT("SkyRefl"), CMOT_Float3 }, { TEXT("Rough"), CMOT_Float1 }, { TEXT("FoamOut"), CMOT_Float1 } });
	G.Data()->Normal.Connect(0, Normal);
	ConnectWaves(G, White);
	// Through the surface colour (lit like foam would be), not Emissive: with Substrate, an emissive input on a
	// single layer water material makes a second water node and the material fails to compile.
	G.Data()->BaseColor.Connect(1, Normal);
	G.Data()->Roughness.Connect(2, Normal);
	// How much of the water the surface colour covers: the foam (at least SurfaceCover of it everywhere).
	{
		auto* Cover = G.Add<UMaterialExpressionMax>(-300);
		Cover->A.Connect(3, Normal);
		Cover->B.Connect(0, G.Scalar(TEXT("SurfaceCover"), 0.f));
		G.Data()->Opacity.Connect(0, Cover);
	}
	G.Data()->Specular.Connect(0, G.Scalar(TEXT("Specular"), 0.5f));

	auto* Out = G.Add<UMaterialExpressionSingleLayerWaterMaterialOutput>(-200);
	// Coefficients per metre: clear water, green-blue over sand in the shallows and a deep blue out where it is deep.
	Out->ScatteringCoefficients.Connect(0, G.Vector(TEXT("Scattering"), FLinearColor(0.003f, 0.013f, 0.032f)));
	Out->AbsorptionCoefficients.Connect(0, G.Vector(TEXT("Absorption"), FLinearColor(0.38f, 0.1f, 0.055f)));
	Out->PhaseG.Connect(0, G.Scalar(TEXT("PhaseG"), 0.2f));
	FinishMaterial(M, false);
	return M;
}

/**
 * M_OW_River: the water of the rivers and lakes (ProcRiverWater.h). Single layer water like the sea's, with no waves of
 * its own and no tide: ripples that run downstream as fast as the river flows (UV1.x, m/s; 0 on a lake, where they drift
 * with the wind), white water down the steep stretches (vertex colour red), and the clearer green of fresh water.
 * Mesh: UV0 = along the flow (m / 10) and across (0..1), or a lake's position (m / 10); UV1.y = the river's width (m);
 * tangent X = the way it flows.
 */
UMaterial* BuildRiverMaterial(UTexture2D* WaterNormal, UTexture2D* Foam)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_River"));
	M->SetShadingModel(MSM_SingleLayerWater);
	FGraph G(M);
	const FString Code = TEXT(R"(
float speed = Flow.x;
float width = max(Flow.y, 1.0);
float lake = 1.0 - step(0.01, speed);
// Two layers of ripples: on a river they run downstream at its own pace (the finer, faster ones a little across), on a
// lake they drift slowly with the wind.
float2 uvA, uvB;
if (lake > 0.5)
{
	uvA = Uv.xy * (10.0 / 7.0) + T * float2(0.006, 0.004);
	uvB = Uv.yx * (10.0 / 3.1) - T * float2(0.011, -0.007);
}
else
{
	float2 metres = float2(Uv.x * 10.0, Uv.y * width);
	uvA = metres / 3.5 - float2(T * speed / 3.5, 0.0);
	uvB = metres.yx / 1.7 - float2(0.0, T * speed * 1.25 / 1.7) + 0.37;
}
float2 nA = Texture2DSample(WaterN, WaterNSampler, uvA).xy * 2.0 - 1.0;
float2 nB = Texture2DSample(WaterN, WaterNSampler, uvB).xy * 2.0 - 1.0;
float stir = lerp(0.3, 0.85, saturate(speed / 2.0));
float2 s = (nA * 0.6 + nB.yx * 0.5) * stir;
// White water where the river runs steeply (vertex colour red), broken up by the foam's lace.
float lace = Texture2DSample(FoamTex, FoamTexSampler, uvB * 0.6).r;
float white = saturate(Col.r * 1.6 * (0.35 + 0.9 * lace)) * (1.0 - lake);
FoamOut = white;
Rough = lerp(0.05, 0.45, white);
SkyRefl = float3(0.80, 0.83, 0.85);
return normalize(float3(s * (1.0 + 1.5 * white), 1.0));
)");
	auto* Uv0 = G.Add<UMaterialExpressionTextureCoordinate>();
	Uv0->CoordinateIndex = 0;
	auto* Uv1 = G.Add<UMaterialExpressionTextureCoordinate>();
	Uv1->CoordinateIndex = 1;
	UMaterialExpressionCustom* Normal = G.Custom(TEXT("River ripples and white water"), Code, CMOT_Float3, {
		{ TEXT("Uv"), Uv0 },
		{ TEXT("Flow"), Uv1 },
		{ TEXT("Col"), G.Add<UMaterialExpressionVertexColor>() },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("WaterN"), G.TexObject(WaterNormal) },
		{ TEXT("FoamTex"), G.TexObject(Foam) },
	}, { { TEXT("SkyRefl"), CMOT_Float3 }, { TEXT("Rough"), CMOT_Float1 }, { TEXT("FoamOut"), CMOT_Float1 } });
	G.Data()->Normal.Connect(0, Normal);
	G.Data()->BaseColor.Connect(1, Normal);
	G.Data()->Roughness.Connect(2, Normal);
	G.Data()->Opacity.Connect(3, Normal);
	G.Data()->Specular.Connect(0, G.Scalar(TEXT("Specular"), 0.5f));
	auto* Out = G.Add<UMaterialExpressionSingleLayerWaterMaterialOutput>(-200);
	// Fresh water: green and a little murky (the bed shows through the shallows, not through the deep).
	Out->ScatteringCoefficients.Connect(0, G.Vector(TEXT("Scattering"), FLinearColor(0.03f, 0.06f, 0.045f)));
	Out->AbsorptionCoefficients.Connect(0, G.Vector(TEXT("Absorption"), FLinearColor(0.75f, 0.32f, 0.36f)));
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
	// Water standing in puddles (0..1), raindrops landing in them (0..1); how far (cm) and how hard (0..1) sand has blown.
	Scalar(TEXT("Puddles"), 0.f);
	Scalar(TEXT("RainRipples"), 0.f);
	Vector(TEXT("SandDrift"), FLinearColor(0.f, 0.f, 0.f, 0.f));
	Scalar(TEXT("SandBlow"), 0.f);
	// The seasons (see OceanCalendar.h): leaves out (0 bare .. 1 full), turned (0 green .. 1 autumn colours), litter on the
	// ground, the early and late flowers, fruit trees' blossom, their fruit growing, on the tree and on the ground, pinecones
	// on the ground, the grass dying back, frost, ice. (UOceanWeather writes them each frame; these are high summer's.)
	Scalar(TEXT("LeafOut"), 1.f);
	Scalar(TEXT("LeafTurn"), 0.f);
	Scalar(TEXT("Litter"), 0.f);
	Scalar(TEXT("FlowersEarly"), 0.f);
	Scalar(TEXT("FlowersLate"), 1.f);
	Scalar(TEXT("Blossom"), 0.f);
	Scalar(TEXT("FruitGrow"), 0.5f);
	Scalar(TEXT("FruitOnTree"), 1.f);
	Scalar(TEXT("FruitOnGround"), 0.f);
	Scalar(TEXT("Cones"), 0.5f);
	Scalar(TEXT("GrassDead"), 0.f);
	Scalar(TEXT("Frost"), 0.f);
	Scalar(TEXT("Ice"), 0.f);
	// The sea's waves (see OceanWaves.h): the point their phases are kept at, then for each wave its direction (xy),
	// wave number and height (cm), and its phase there, how sharp its crests are and how far the mesh can carry it.
	// ShoreOrigin: the middle of the distance-from-shore map (xy), its width (cm), and 1 once there is one; SeabedOrigin the
	// same for the map of the sea floor round the camera. Tide: the still water's height above the mean (cm).
	Vector(TEXT("WaveOrigin"), FLinearColor(0.f, 0.f, 0.f, 0.f));
	Vector(TEXT("ShoreOrigin"), FLinearColor(0.f, 0.f, 1.f, 0.f));
	Vector(TEXT("SeabedOrigin"), FLinearColor(0.f, 0.f, 1.f, 0.f));
	Scalar(TEXT("Tide"), 0.f);
	for (int32 i = 0; i < OceanWaves::Num; ++i)
	{
		Vector(*FString::Printf(TEXT("Wave%d"), i), FLinearColor(1.f, 0.f, float(2.0 * PI / OceanWaves::Lengths[i]), 0.f));
		Vector(*FString::Printf(TEXT("WaveP%d"), i), FLinearColor(0.f, 0.f, float(OceanWaves::MeshReach(i)), 0.f));
	}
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
	UMaterialExpression* Offset2P = G.Vector(TEXT("CloudOffset2"), FLinearColor(37.f, 11.f, 0.f, 0.f));
	UMaterialExpression* StormP = G.Scalar(TEXT("CloudStorm"), 0.f);
	// The share of the sky the rain falls from (UOceanWeather; FOceanRainField works out the same cores).
	UMaterialExpression* RainP = G.Scalar(TEXT("RainShare"), 0.f);
	// Where clouds can be at all (cheap: the cloud map and the height profile). The renderer skips the full
	// material wherever this is 0.
	const TCHAR* Presence = TEXT(R"(
float3 km = P * 0.00001;
float hk = saturate(Alt) * 6.0; // km above the bottom of the cloud layer (the layer is 6 km deep)
float cov = saturate(Cover);
// Two families of clouds: low ones, and higher ones that drift faster and a little across the low ones' track. Each
// covers part of the sky, so that together they cover about Cover of it.
float cEach = 1.0 - sqrt(1.0 - cov);
float2 wA = km.xy - Offset.xy;
float2 wB = km.xy - Offset2.xy;
// (The big fields' values are spread evenly over 0..1; the smaller ones only nudge them, which keeps that spread.)
// Only their broad shapes are used, bent this way and that by 3D noise: fine detail on a flat map would be drawn out
// into tall spires and curtains.
float2 bend = (Texture3DSampleLevel(NoiseTex, NoiseTexSampler, float3(km.xy - Offset.xy, km.z) / 5.5, 1).bg - 0.5) * 2.2;
wA += bend;
wB -= bend.yx;
float fA = Texture2DSampleLevel(CoverTex, CoverTexSampler, wA / 19.0, 3.0).r;
float4 tB4 = Texture2DSampleLevel(CoverTex, CoverTexSampler, wB / 23.0 + 0.53, 2.7);
float fB = tB4.r;
// How far into a cloud of each family this is (below 0: outside it). The two run together smoothly, so where a low
// cloud and a high one drift close they bulge towards each other, touch, and grow into one bigger cloud.
float inA = fA - (1.0 - cEach) + 0.06;
float inB = fB - (1.0 - cEach) + 0.06;
float mix = saturate(0.5 + 0.5 * (inA - inB) / 0.16);
float merge = 4.0 * mix * (1.0 - mix);
float inside = lerp(inB, inA, mix) + 0.04 * merge;
// The raining cores (a share RainShare of the sky, always inside the clouds; FOceanRainField has the same sums, read at
// one height): darker, denser, lower and taller than the rest.
float rainy = RainShare > 0.001 ? smoothstep(0.0, 0.12, inside - (cEach - (1.0 - sqrt(1.0 - saturate(RainShare))))) : 0.0;
// 0 at a cloud's edge .. 1 in its middle.
float m = inside / max(cEach * 0.8, 0.22);
// An overcast sky is one solid deck.
float deck = smoothstep(0.72, 0.97, cov);
m = saturate(lerp(m, max(m, 0.72 + 0.28 * fA), deck));
// Every cloud has its own base: the low family 100 to 600 m up the layer, the high one 0.7 to 1.4 km; merged clouds
// settle in between, and a deck hangs low and uneven.
float bA = Texture2DSampleLevel(CoverTex, CoverTexSampler, wA / 14.0 + 0.17, 0).b;
float cloudBase = lerp(0.7 + 0.7 * tB4.b, 0.1 + 0.5 * bA, mix);
cloudBase = lerp(cloudBase, 0.1 + 0.4 * bA, deck * 0.8);
cloudBase = lerp(cloudBase, min(cloudBase, 0.05 + 0.25 * bA), rainy);
// Each cloud is a round heap with a flat bottom: as tall as it is deep inside, taller where clouds have merged,
// towering in a storm.
float tall = ((1.3 + 0.6 * cov + 0.6 * merge) * (0.7 + 0.6 * bA) + 2.6 * Storm * (0.4 + 0.6 * fA)) * (1.0 + 0.35 * rainy);
float up = hk - cloudBase;
float heap = up > 0.0 ? up / tall : up / 0.15;
float body = saturate((m - heap * heap) * 2.0) * smoothstep(6.0, 5.4, hk);
)");
	UMaterialExpressionCustom* Conservative = G.Custom(TEXT("Where clouds can be"), FString(Presence) + TEXT("return body;"), CMOT_Float1, {
		{ TEXT("P"), G.WorldPos() },
		{ TEXT("Alt"), Attr, 2 },
		{ TEXT("CoverTex"), G.TexObject(Cover) },
		{ TEXT("NoiseTex"), G.TexObject(Noise) },
		{ TEXT("Cover"), CoverP },
		{ TEXT("Offset"), OffsetP },
		{ TEXT("Offset2"), Offset2P },
		{ TEXT("Storm"), StormP },
		{ TEXT("RainShare"), RainP },
	});
	UMaterialExpressionCustom* Density = G.Custom(TEXT("Clouds"), FString(Presence) + TEXT(R"(
Albedo = float3(0.0, 0.0, 0.0);
Glow = float3(0.0, 0.0, 0.0);
if (body <= 0.001)
{
	return float3(0.0, 0.0, 0.0);
}
// Billows: Perlin-Worley noise the same size in every direction (so the clouds are round heaps, not stretched
// up and down) eats into the heap from outside, and finer noise frays its edges. Each family carries its own billows
// along; merging clouds blend them.
float tB = 1.0 - mix;
float3 qA = float3(wA, km.z);
float3 qB = float3(wB + float2(1.3, 0.4), km.z);
float n = 0.0, e = 0.0;
[branch] if (mix > 0.02)
{
	n += mix * Texture3DSampleLevel(NoiseTex, NoiseTexSampler, qA / 4.6, 0).r;
	e += mix * Texture3DSampleLevel(NoiseTex, NoiseTexSampler, qA / 1.9 + float3(0.0, 0.0, Offset.x * 0.02), 0).g;
}
[branch] if (tB > 0.02)
{
	n += tB * Texture3DSampleLevel(NoiseTex, NoiseTexSampler, qB / 4.6, 0).r;
	e += tB * Texture3DSampleLevel(NoiseTex, NoiseTexSampler, qB / 1.9 + float3(0.0, 0.0, Offset.x * 0.02), 0).g;
}
// (Big round billows with smaller ones on them, like a cauliflower.)
n = saturate((n - 0.5) / 0.4) * 0.65 + e * 0.5;
float d = saturate((n - (1.0 - body)) / max(body, 0.05));
d = saturate(d - (1.0 - e) * 0.25 * (1.0 - d));
// White and soft in fair weather, greyer and thicker under a storm, and over the rain.
float dk = saturate(Dark + 0.6 * rainy);
float alb = lerp(0.98, 0.78, dk) * lerp(1.0 - 0.2 * dk, 1.0, saturate(heap));
Albedo = float3(alb, alb, alb);
// Lightning lights the clouds round the bolt from inside.
float2 fd = km.xy - Flash.xy;
Glow = d * Ext * FlashGlow * exp(-dot(fd, fd) / max(Flash.z * Flash.z, 0.01)) * float3(0.8, 0.83, 1.0);
return d * Ext * lerp(1.0, 1.6, dk) * float3(1.0, 1.0, 1.0);
)"), CMOT_Float3, {
		{ TEXT("P"), G.WorldPos() },
		{ TEXT("Alt"), Attr, 2 },
		{ TEXT("CoverTex"), G.TexObject(Cover) },
		{ TEXT("NoiseTex"), G.TexObject(Noise) },
		{ TEXT("Cover"), CoverP },
		{ TEXT("Offset"), OffsetP },
		{ TEXT("Offset2"), Offset2P },
		{ TEXT("Storm"), StormP },
		{ TEXT("RainShare"), RainP },
		{ TEXT("Dark"), G.Scalar(TEXT("CloudDark"), 0.f) },
		{ TEXT("Ext"), G.Scalar(TEXT("Extinction"), 0.013f) },
		{ TEXT("Flash"), G.Vector(TEXT("Flash"), FLinearColor(0.f, 0.f, 3.5f, 0.f)) },
		{ TEXT("FlashGlow"), G.Scalar(TEXT("FlashGlow"), 0.f) },
	}, { { TEXT("Albedo"), CMOT_Float3 }, { TEXT("Glow"), CMOT_Float3 } });
	G.Data()->SubsurfaceColor.Connect(0, Density); // a volume material's extinction (per metre)
	G.Data()->BaseColor.Connect(1, Density);       // its albedo
	G.Data()->EmissiveColor.Connect(2, Density);   // lit from inside by lightning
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
	// Rain and snow fall only under the raining clouds: the clouds' own maps, to find them (FOceanRainField's sums).
	UTexture2D* CloudCover = LoadAsset<UTexture2D>(*(FString(TextureDir) / TEXT("T_OW_CloudCover.T_OW_CloudCover")));
	UVolumeTexture* CloudNoise = LoadAsset<UVolumeTexture>(*(FString(TextureDir) / TEXT("VT_OW_CloudNoise.VT_OW_CloudNoise")));
	UMaterialExpressionCustom* Move = G.Custom(TEXT("Drops falling round the camera"), FString(TEXT(R"(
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
// Rain and snow only under the raining clouds (Cell.w; not blown sand), drop by drop: Amount is how hard it falls
// right under one.
float2 rkm = (Cam.xy + ctr.xy) * 0.00001;
)")) + FOceanRainField::HLSL() + TEXT(R"(
float here = Cell.w > 0.5 ? rain : 1.0;
// As many drops as the rain is heavy (the rest shrink to nothing), and none under the sea.
float show = step(R.y, Amount * here) * step(-Origin.w, ctr.z);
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
		// (On the drops' own instance, set by UOceanWeather: the parameter collection doesn't carry them.)
		{ TEXT("Cam"), G.Add<UMaterialExpressionCameraPositionWS>() },
		{ TEXT("CoverTex"), G.TexObject(CloudCover) },
		{ TEXT("NoiseTex"), G.TexObject(CloudNoise) },
		{ TEXT("Offset"), G.Vector(TEXT("CloudOffset"), FLinearColor(0.f, 0.f, 0.f, 0.f)) },
		{ TEXT("Offset2"), G.Vector(TEXT("CloudOffset2"), FLinearColor(37.f, 11.f, 0.f, 0.f)) },
		// (Cover, rain share, height the bend is read at, 1: keep to the clouds. The default is the rain everywhere.)
		{ TEXT("Cell"), G.Vector(TEXT("RainCell"), FLinearColor(1.f, 0.f, float(FOceanRainField::BendAltKm), 0.f)), 5 },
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

/** A lightning bolt (a ribbon UOceanWeather makes for each strike): a white-hot core in a violet glow, as bright as Glow. */
UMaterial* BuildLightningMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Lightning"));
	M->BlendMode = BLEND_Additive;
	M->SetShadingModel(MSM_Unlit);
	M->TwoSided = true;
	M->bUseTranslucencyVertexFog = false; // it shines through the rain
	M->bEnableResponsiveAA = true;
	FGraph G(M);
	UMaterialExpressionCustom* C = G.Custom(TEXT("Lightning"), TEXT(R"(
float c = abs(UV.x * 2.0 - 1.0);
float core = 1.0 - smoothstep(0.06, 0.3, c);
float halo = pow(saturate(1.0 - c), 2.5) * 0.5;
return (float3(0.95, 0.92, 1.0) * core * 12.0 + float3(0.5, 0.52, 1.0) * halo * 2.5) * UV.y * Glow / max(Exposure, 1e-6);
)"), CMOT_Float3, {
		{ TEXT("UV"), G.Add<UMaterialExpressionTextureCoordinate>() },
		{ TEXT("Glow"), G.Scalar(TEXT("Glow"), 0.f) },
		{ TEXT("Exposure"), G.Add<UMaterialExpressionEyeAdaptation>() },
	});
	G.Data()->EmissiveColor.Connect(0, C);
	FinishMaterial(M, false);
	return M;
}

/** The sea surface seen from below: Snell's window of bright sky overhead, the dark sea mirrored around it. */
UMaterial* BuildWaterUndersideMaterial(UTexture2D* WaterNormal)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_WaterUnderside"));
	M->SetShadingModel(MSM_Unlit);
	FGraph G(M);
	UTexture2D* White = BuildWhiteTexture();
	const FString Code = FString(SeaGradHelpers) + TEXT(R"(
float2 u1 = A.xy + T * float2(0.0105, 0.0062);
float2 u2 = B.xy + T * float2(-0.021, 0.029);
float2 s = (Texture2DSampleGrad(WaterN, WaterNSampler, u1, dAx.xy, dAy.xy).xy * 2.0 - 1.0)
         + (Texture2DSampleGrad(WaterN, WaterNSampler, u2, dBx.xy, dBy.xy).xy * 2.0 - 1.0) * 0.7;
)") + WaveSetup() + WaveSlope + TEXT(R"(
float3 nrm = normalize(float3(s * 0.5 + ws * 0.6, 1.0));
float3 ray = -normalize(V);                 // from the camera up to the surface
float c = saturate(dot(ray, nrm));
// Past about 49 degrees from straight up, light can't get out: the surface mirrors the water below.
float window = smoothstep(0.58, 0.72, c);
float3 sky = SkyColor.rgb * lerp(0.7, 1.3, saturate(s.x * 0.35 + 0.5));
return lerp(DeepColor.rgb, sky, window) * Brightness;
)");
	TArray<FIn> In = WaveInputs(G, White);
	In.Append({
		{ TEXT("A"), G.FracWorld(1900.0) },
		{ TEXT("B"), G.FracWorld(560.0) },
		{ TEXT("V"), G.Add<UMaterialExpressionCameraVectorWS>() },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("WaterN"), G.TexObject(WaterNormal) },
		{ TEXT("SkyColor"), G.Vector(TEXT("SkyColor"), FLinearColor(0.55f, 0.85f, 1.0f)) },
		{ TEXT("DeepColor"), G.Vector(TEXT("DeepColor"), FLinearColor(0.012f, 0.06f, 0.07f)) },
		{ TEXT("Brightness"), G.Scalar(TEXT("Brightness"), 1.2f) },
	});
	UMaterialExpressionCustom* C = G.Custom(TEXT("Underside of the sea surface"), Code, CMOT_Float3, In);
	ConnectWaves(G, White);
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
/**
 * The moon's disc (a plane kept facing the camera far off in the sky, see UOceanSkyCycle): a ball lit from the sun's side
 * (SunInDisc, the sun's direction in the plane's own frame, z towards the camera), so it waxes and wanes, with its grey
 * seas and a faint glow of earthshine on the dark part. As bright as Glow says (by day it is pale).
 */
UMaterial* BuildMoonMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_Moon"));
	M->SetShadingModel(MSM_Unlit);
	M->BlendMode = BLEND_Masked;
	FGraph G(M);
	UMaterialExpressionCustom* C = G.Custom(TEXT("Moon"), TEXT(R"(
float2 p = LP.xy / 50.0;
float r2 = dot(p, p);
Mask = 1.0 - step(1.0, r2);
float3 n = float3(p, sqrt(saturate(1.0 - r2)));
float3 sun = normalize(Sun.xyz + float3(0.0, 0.0, 1e-4));
float lit = smoothstep(-0.03, 0.09, dot(n, sun));
// The seas: darker grey patches, always the same face.
float m = smoothstep(0.42, 0.0, length(p - float2(-0.25, 0.3))) + 0.8 * smoothstep(0.35, 0.0, length(p - float2(0.3, 0.15)))
        + 0.7 * smoothstep(0.3, 0.0, length(p - float2(0.05, -0.35))) + 0.6 * smoothstep(0.22, 0.0, length(p - float2(-0.45, -0.15)))
        + 0.5 * smoothstep(0.18, 0.0, length(p - float2(0.5, -0.3)));
float spots = sin(p.x * 23.0 + sin(p.y * 17.0) * 2.0) * sin(p.y * 29.0 + sin(p.x * 13.0) * 2.0);
float alb = lerp(0.95, 0.6, saturate(m)) * (0.93 + 0.07 * spots) * lerp(0.82, 1.0, n.z);
float3 col = float3(1.0, 0.97, 0.9) * alb * lit + float3(0.025, 0.03, 0.04) * (1.0 - lit);
return col * Glow * Bright / max(Exposure, 1e-6);
)"), CMOT_Float3, {
		{ TEXT("LP"), G.Add<UMaterialExpressionLocalPosition>() },
		{ TEXT("Sun"), G.Vector(TEXT("SunInDisc"), FLinearColor(0.f, 0.f, 1.f)) },
		{ TEXT("Glow"), G.Scalar(TEXT("Glow"), 1.f) },
		{ TEXT("Bright"), G.Scalar(TEXT("Brightness"), 1.3f) },
		{ TEXT("Exposure"), G.Add<UMaterialExpressionEyeAdaptation>() },
	}, { { TEXT("Mask"), CMOT_Float1 } });
	G.Data()->EmissiveColor.Connect(0, C);
	G.Data()->OpacityMask.Connect(1, C);
	FinishMaterial(M, false);
	return M;
}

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
#include "OceanPlantMaterial.inl"

UMaterial* BuildVegetationMaterial(UTexture2D* NeutralDetail, UTexture2D* FlatNormal)
{
	GPlants = BuildPlantCollection();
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
	// Each plant's own random number: a tree's from its custom data 3 (so its own trunk near the player, a mesh of its
	// own, can match it: see OceanNearTrunks), that trunk's from its UV3, anything else the instance's.
	UMaterialExpression* Unique = G.Scalar(TEXT("Unique"), 0.f);
	auto* UV3 = G.Add<UMaterialExpressionTextureCoordinate>();
	UV3->CoordinateIndex = 3;
	auto* TreeRand = G.Add<UMaterialExpressionPerInstanceCustomData>();
	TreeRand->DataIndex = 3;
	UMaterialExpression* Random = G.Custom(TEXT("Tree random"), TEXT("return Unique > 0.5 ? frac(U3.x) : (CD3 > 0.0 ? CD3 : PIR);"), CMOT_Float1, {
		{ TEXT("Unique"), Unique },
		{ TEXT("U3"), UV3 },
		{ TEXT("CD3"), TreeRand },
		{ TEXT("PIR"), G.Add<UMaterialExpressionPerInstanceRandom>() },
	});
	auto* RandomPS = G.Add<UMaterialExpressionVertexInterpolator>();
	RandomPS->Input.Connect(0, Random);
	// The seasons. SeasonKind: 0 none, 1 leaves that fall (a share of the plants, EvergreenShare, keep theirs), 2 grass,
	// 3 flowers, 4 a fruit tree's leaves, blossom and fruit, 5 fruit on the ground, 6 pinecones, 7 evergreen leaves,
	// 8 an evergreen fruit tree (an olive: its leaves stay all year, its blossom and fruit come and go as a fruit tree's).
	// Leaves, blossom and fruit carry their pivots in UV1/UV2 (see FProcModelSection::UV1).
	auto* PivotUV = G.Add<UMaterialExpressionTextureCoordinate>();
	PivotUV->CoordinateIndex = 1;
	auto* PartUV = G.Add<UMaterialExpressionTextureCoordinate>();
	PartUV->CoordinateIndex = 2;
	UMaterialExpression* SeasonKind = G.Scalar(TEXT("SeasonKind"), 0.f);
	UMaterialExpression* EvergreenShare = G.Scalar(TEXT("EvergreenShare"), 0.f);

	UMaterialExpressionCustom* Surface = G.Custom(TEXT("Vertex colour albedo"), TEXT(R"(
float r1 = R, r2 = frac(R * 7.31), r3 = frac(R * 13.17), r4 = frac(R * 29.71);
float3 c = pow(saturate(VC), 2.2) * Tint.rgb * lerp(0.85, 1.15, r1);
// Bark furrows, leaf veins: the detail texture is 0.5 where it keeps the colour as it is.
c *= lerp(1.0, Detail.r * 2.0, DetailStrength);
// Every tree a little different: some yellower, some bluer, and now and then one already turning.
float3 warm = c * float3(1.22, 1.06, 0.72);
float3 cool = c * float3(0.86, 0.98, 1.14);
c = lerp(c, r2 > 0.5 ? warm : cool, abs(r2 - 0.5) * 2.0 * HueVar);
c *= lerp(1.0, lerp(0.8, 1.2, r3), HueVar);
float autumn = step(1.0 - Autumn, r4);
c = lerp(c, dot(c, float3(0.3, 0.59, 0.11)) * float3(2.3, 1.15, 0.3), autumn * (0.55 + 0.35 * r3));
// The seasons (see the shape below for which parts show when).
float kind = round(Kind);
float tag = floor(Part.y + 0.001);
float pr = frac(Part.y);
float lumC = dot(c, float3(0.3, 0.59, 0.11));
bool keeps = frac(R * 61.7) < Evergreen;
if ((kind == 1.0 || kind == 4.0) && !keeps && tag > 0.5 && tag < 1.5)
{
	// New leaves come out a fresh yellow-green; in autumn each turns, at its own time, red, orange, yellow or brown.
	c = lerp(c, lumC * float3(1.5, 1.9, 0.45), saturate(1.0 - LeafOut) * (1.0 - saturate(LeafTurn * 4.0)) * 0.6);
	float turn = saturate((LeafTurn - pr * 0.55 - frac(R * 5.3) * 0.3) * 5.0);
	float pick = frac(pr * 13.7 + r1 * 3.1);
	float3 fall = pick < 0.3 ? float3(1.0, 0.13, 0.05) : (pick < 0.55 ? float3(1.0, 0.45, 0.06) : (pick < 0.8 ? float3(1.0, 0.78, 0.1) : float3(0.62, 0.36, 0.16)));
	c = lerp(c, fall * (lumC * 2.6 + 0.01), turn);
}
if ((kind == 4.0 || kind == 8.0) && tag > 2.5)
{
	// Fruit start small and green and ripen to their own colour late in the summer.
	c = lerp(float3(0.10, 0.2, 0.025) * lerp(0.8, 1.2, pr), c, smoothstep(0.55, 1.0, FruitGrow));
}
if (kind == 5.0)
{
	c = lerp(c, c * float3(0.55, 0.42, 0.3), saturate(1.0 - FruitOnGround) * 0.7); // (going brown as it rots)
}
if (kind == 2.0)
{
	// Grass dying back to straw from late autumn, and white with frost in midwinter.
	float3 straw = lumC * float3(2.0, 1.55, 0.7) + float3(0.02, 0.015, 0.005);
	c = lerp(c, straw, GrassDead * lerp(0.6, 1.0, r2));
}
if (kind > 0.5)
{
	float frost = Frost * (kind == 2.0 ? lerp(0.7, 0.95, r3) : 0.5 * saturate(NWS.z * 1.4 + 0.2));
	c = lerp(c, float3(0.72, 0.76, 0.8), frost);
}
// Under the sea, sunlight loses its red, then its green, on the way down.
c *= exp(-max(-WP.z, 0.0) / 100.0 * float3(0.06, 0.022, 0.014));
Subsurface = c * SSS;
return c;
)"), CMOT_Float3, {
		{ TEXT("VC"), VC, 0 },
		{ TEXT("WP"), G.WorldPos() },
		{ TEXT("R"), RandomPS },
		{ TEXT("Detail"), Detail },
		{ TEXT("DetailStrength"), Strength },
		{ TEXT("Tint"), G.Vector(TEXT("Tint"), FLinearColor(1.f, 1.f, 1.f)) },
		{ TEXT("SSS"), G.Scalar(TEXT("Subsurface"), 0.5f) },
		{ TEXT("HueVar"), G.Scalar(TEXT("HueVariation"), 0.f) },
		{ TEXT("Autumn"), G.Scalar(TEXT("Autumn"), 0.f) },
		{ TEXT("Kind"), SeasonKind },
		{ TEXT("Evergreen"), EvergreenShare },
		{ TEXT("Part"), PartUV },
		{ TEXT("NWS"), G.Add<UMaterialExpressionVertexNormalWS>() },
		{ TEXT("LeafOut"), G.Weather(TEXT("LeafOut")) },
		{ TEXT("LeafTurn"), G.Weather(TEXT("LeafTurn")) },
		{ TEXT("FruitGrow"), G.Weather(TEXT("FruitGrow")) },
		{ TEXT("FruitOnGround"), G.Weather(TEXT("FruitOnGround")) },
		{ TEXT("GrassDead"), G.Weather(TEXT("GrassDead")) },
		{ TEXT("Frost"), G.Weather(TEXT("Frost")) },
	}, { { TEXT("Subsurface"), CMOT_Float3 } });

	// (Tree leaves are drawn from both sides, and light the same from either: turning the normal over here undoes the
	// engine turning it over on the far side.)
	UMaterialExpressionCustom* NormalBlend = G.Custom(TEXT("Detail normal"), TEXT(R"(
return normalize(lerp(float3(0.0, 0.0, 1.0), N, DetailStrength)) * Sided;
)"), CMOT_Float3, {
		{ TEXT("N"), DetailN },
		{ TEXT("DetailStrength"), Strength },
		{ TEXT("Sided"), G.Add<UMaterialExpressionTwoSidedSign>() },
	});

	// The vertex's height above its mesh's base, turned into world space with the instance (its scale, tilt and turn).
	UMaterialExpression* LocalPos = G.Add<UMaterialExpressionLocalPosition>();
	UMaterialExpressionCustom* LocalUp = G.Custom(TEXT("Height above the base"), TEXT("return float3(0.0, 0.0, LP.z);"), CMOT_Float3, { { TEXT("LP"), LocalPos } });
	auto* LocalUpWS = G.Add<UMaterialExpressionTransform>();
	LocalUpWS->TransformSourceType = TRANSFORMSOURCE_Local;
	LocalUpWS->TransformType = TRANSFORM_World;
	LocalUpWS->Input.Connect(0, LocalUp);

	// The vertex from its instance's base, in world space, and how the ground slopes there (its rise along world X and
	// Y, which only trees are given: see AProceduralOceanWorld::UpdateFoliage). (From "instance" space: under Nanite,
	// "local" is the whole component's, without the instance's own turn and scale.)
	auto* LocalWS = G.Add<UMaterialExpressionTransform>();
	LocalWS->TransformSourceType = TRANSFORMSOURCE_Instance;
	LocalWS->TransformType = TRANSFORM_World;
	LocalWS->Input.Connect(0, LocalPos);
	// Where a tree's own trunk is cut off its model (custom data 2, model cm; 0: it has none), the same in world space
	// from its base, and how far from the camera the trees have their own trunks up (OceanNearTrunks).
	auto* CutZ = G.Add<UMaterialExpressionPerInstanceCustomData>();
	CutZ->DataIndex = 2;
	UMaterialExpressionCustom* CutUp = G.Custom(TEXT("Cut point"), TEXT("return float3(0.0, 0.0, max(Cut, 0.0));"), CMOT_Float3, { { TEXT("Cut"), CutZ } });
	auto* CutWS = G.Add<UMaterialExpressionTransform>();
	CutWS->TransformSourceType = TRANSFORMSOURCE_Instance;
	CutWS->TransformType = TRANSFORM_World;
	CutWS->Input.Connect(0, CutUp);
	UMaterialExpression* TrunkReady = PlantParam(G, TEXT("TrunkReady"));
	// The seasons' shape: leaves, blossom and fruit shrink to their stalks when they are not out (and the material is
	// opaque, so that is how they go), and flowers, fruit and pinecones on the ground sink into it out of season.
	UMaterialExpressionCustom* SeasonShape = G.Custom(TEXT("Seasons: what is out"), TEXT(R"(
float kind = round(Kind);
float tag = floor(Part.y + 0.001);
float pr = frac(Part.y);
float3 pivot = float3(Pivot.x, Pivot.y, Part.x);
float3 off = float3(0.0, 0.0, 0.0);
Sink = 0.0;
bool keeps = frac(R * 61.7) < Evergreen;
if (((kind == 1.0 || kind == 4.0) && !keeps && tag > 0.5 && tag < 3.5) || (kind == 8.0 && tag > 1.5 && tag < 3.5))
{
	float own = frac(R * 5.3); // (each tree a little ahead or behind the others)
	float g = 1.0;
	if (tag < 1.5) g = saturate((LeafOut - pr * 0.45 - own * 0.15) / 0.4);
	else if (tag < 2.5) g = saturate((Blossom - pr * 0.5) / 0.5);
	else g = saturate((FruitOnTree - pr * 0.6) / 0.4) * lerp(0.2, 1.0, saturate(FruitGrow));
	off = (pivot - LP) * (1.0 - g);
}
else if (kind == 3.0)
{
	// (Spring flowers early, summer flowers late; FlowerTime -1: some of each.)
	float a = FlowerTime < -0.5 ? (frac(R * 7.77) < 0.4 ? FlowersEarly : FlowersLate) : (FlowerTime < 0.5 ? FlowersEarly : FlowersLate);
	Sink = 1.0 - saturate((a - frac(R * 3.3) * 0.6) / 0.4);
}
else if (kind == 5.0)
{
	Sink = 1.0 - saturate((FruitOnGround - frac(R * 3.3) * 0.7) / 0.3);
}
else if (kind == 6.0)
{
	Sink = 1.0 - saturate((Cones - frac(R * 3.3) * 0.7) / 0.3);
}
// A tree near the player has a trunk of its own (OceanNearTrunks): its model's foot below the cut (tag 4) is drawn in to
// the cut's middle out of sight. (Each tree decides by its base's distance, as its own trunk does.)
if (tag > 3.5 && Cut > 0.5 && length(Rel - LW) < Ready)
{
	off = pivot - LP;
}
return off;
)"), CMOT_Float3, {
		{ TEXT("Kind"), SeasonKind },
		{ TEXT("Evergreen"), EvergreenShare },
		{ TEXT("Pivot"), PivotUV },
		{ TEXT("Part"), PartUV },
		{ TEXT("LP"), LocalPos },
		{ TEXT("R"), Random },
		{ TEXT("LeafOut"), G.Weather(TEXT("LeafOut")) },
		{ TEXT("Blossom"), G.Weather(TEXT("Blossom")) },
		{ TEXT("FruitGrow"), G.Weather(TEXT("FruitGrow")) },
		{ TEXT("FruitOnTree"), G.Weather(TEXT("FruitOnTree")) },
		{ TEXT("FruitOnGround"), G.Weather(TEXT("FruitOnGround")) },
		{ TEXT("FlowersEarly"), G.Weather(TEXT("FlowersEarly")) },
		{ TEXT("FlowersLate"), G.Weather(TEXT("FlowersLate")) },
		{ TEXT("Cones"), G.Weather(TEXT("Cones")) },
		{ TEXT("FlowerTime"), G.Scalar(TEXT("FlowerTime"), -1.f) },
		{ TEXT("Cut"), CutZ },
		{ TEXT("Rel"), G.WorldPos(WPT_CameraRelativeNoOffsets) },
		{ TEXT("LW"), LocalWS },
		{ TEXT("Ready"), TrunkReady },
	}, { { TEXT("Sink"), CMOT_Float1 } });
	auto* SeasonWS = G.Add<UMaterialExpressionTransform>();
	SeasonWS->TransformSourceType = TRANSFORMSOURCE_Instance;
	SeasonWS->TransformType = TRANSFORM_World;
	SeasonWS->Input.Connect(0, SeasonShape);

	auto* SlopeX = G.Add<UMaterialExpressionPerInstanceCustomData>();
	SlopeX->DataIndex = 0;
	auto* SlopeY = G.Add<UMaterialExpressionPerInstanceCustomData>();
	SlopeY->DataIndex = 1;

	UMaterialExpressionCustom* Wind = G.Custom(TEXT("Wind and current sway, per-tree bend"), TEXT(R"(
// A tree's own trunk near the player (Unique: a mesh of its own, see OceanNearTrunks) shows only while its tree's base
// is nearer the camera than Ready, and the model's foot only while it is not. U1.xy, U2.x: the vertex from its tree's base.
float3 toBase = Unique > 0.5 ? float3(U1.xy, U2.x) : LW;
bool own = length(Rel - toBase) < Ready;
if (Unique > 0.5)
{
	return own ? float3(0.0, 0.0, 0.0) : -toBase;
}
float cut = max(Cut, 0.0);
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
// Each tree grows with its own gentle bend: more the higher up, in a direction of its own (from where its own trunk ends).
float h = max(LP.z - cut, 0.0) / 1000.0;
float ang = frac(R * 3.71) * 6.2831853;
float bendAmt = min(Bend * (0.3 + 0.7 * frac(R * 17.3)) * h * h, 180.0);
float3 bend = float3(cos(ang), sin(ang), 0.0) * bendAmt;
float3 offset = (dir * sway + side * flutter + float3(0.0, 0.0, flutter * 0.6)) * Strength * A + bend;
// Grass and small plants sink into the ground over the last stretch before they stop being drawn, instead of
// vanishing all at once in a ring round the viewer (LZ is the vertex's height above the instance's base, in world space).
float shrink = ShrinkEnd > ShrinkStart ? saturate((length(Rel) - ShrinkStart) / (ShrinkEnd - ShrinkStart)) : 0.0;
// Every tree is a shape of its own, though several share a model: each turns on its way up, and its crown is pulled out
// one way and pressed in another, by its own random amounts. None of it near the ground (the roots, and what you bump
// into) nor far away, where the plants stop moving.
if (Warp > 0.0)
{
	float w0 = max(CutW.z, 230.0);
	float wh = smoothstep(w0, w0 + 870.0, LW.z);
	float3 rr = frac(R * float3(5.17, 11.31, 23.9));
	float tw = (rr.x - 0.5) * 1.1 * wh;
	float2 q = LW.xy;
	float2 turned = float2(q.x * cos(tw) - q.y * sin(tw), q.x * sin(tw) + q.y * cos(tw));
	float wa = rr.y * 6.2831853;
	float2 wdv = float2(cos(wa), sin(wa));
	float3 warp = float3(turned - q + wdv * dot(q, wdv) * (rr.z - 0.45) * 0.55 * wh, LW.z * (frac(R * 41.7) - 0.5) * 0.14 * wh);
	warp *= min(1.0, 200.0 / max(length(warp), 1.0));
	offset += warp * Warp * (1.0 - smoothstep(5000.0, 8500.0, length(Rel)));
}
// On a slope the foot of a tree leans to the lie of the land, so its roots lie along the ground all the way round it
// (the bark near the ground only: A, the sway, is nothing there).
// (Not when the tree's own trunk is up: that follows the ground itself.)
float foot = saturate(1.0 - A * 8.0) * (1.0 - smoothstep(80.0, 260.0, LW.z)) * (own && cut > 0.5 ? 0.0 : 1.0);
offset.z += clamp(LW.x * SlopeX + LW.y * SlopeY, -220.0, 220.0) * foot;
// The seasons: leaves drawn in to their stalks, and things on the ground sunk into it, out of season.
offset += Season;
shrink = max(shrink, saturate(Sink));
return offset * (1.0 - shrink) - LZ * shrink;
)"), CMOT_Float3, {
		{ TEXT("P"), G.FracWorld(5000.0, WPT_ExcludeAllShaderOffsets) },
		{ TEXT("A"), VC, 4 },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("R"), Random },
		{ TEXT("LP"), LocalPos },
		{ TEXT("LZ"), LocalUpWS },
		{ TEXT("LW"), LocalWS },
		{ TEXT("Warp"), G.Scalar(TEXT("Warp"), 0.f) },
		{ TEXT("SlopeX"), SlopeX },
		{ TEXT("SlopeY"), SlopeY },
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
		{ TEXT("Season"), SeasonWS },
		{ TEXT("Sink"), SeasonShape, 1 },
		{ TEXT("Unique"), Unique },
		{ TEXT("U1"), PivotUV },
		{ TEXT("U2"), PartUV },
		{ TEXT("Cut"), CutZ },
		{ TEXT("CutW"), CutWS },
		{ TEXT("Ready"), TrunkReady },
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

void BuildBarkTextures(TArray<UTexture2D*>& Detail, TArray<UTexture2D*>& Normal)
{
	TArray<FColor> D, N;
	for (int32 b = 0; b < int32(ProcTextures::EBark::Count); ++b)
	{
		ProcTextures::Bark(ProcTextures::EBark(b), 512, D, N);
		const FString Name = ProcTextures::BarkName(ProcTextures::EBark(b));
		Detail.Add(BuildDetailTexture(TEXT("T_OW_Bark_") + Name, D, 512, false, false));
		Normal.Add(BuildDetailTexture(TEXT("T_OW_Bark_") + Name + TEXT("_N"), N, 512, true, false));
	}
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
	bool bOwnTangents = false;      // tangents from the UVs here, not MikkTSpace in the build (many seconds a tree)
	int32 MaxCards = -1;            // Lumen's surface cache cards (-1: the engine's usual)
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
	// (Leaves, blossom and fruit carry their pivots for the seasons in two more channels: see FProcModelSection::UV1.)
	const bool bSeasonUVs = Model.Sections.ContainsByPredicate([](const FProcModelSection& S) { return S.UV1.Num() > 0; });
	UVs.SetNumChannels(bSeasonUVs ? 3 : 1);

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
			if (bSeasonUVs)
			{
				UVs.Set(I, 1, Sec.UV1.IsValidIndex(v) ? Sec.UV1[v] : FVector2f::ZeroVector);
				UVs.Set(I, 2, Sec.UV2.IsValidIndex(v) ? Sec.UV2[v] : FVector2f::ZeroVector);
			}
			// The builders store sRGB colours; the mesh builder re-encodes this linear value to the same bytes.
			Colors[I] = FVector4f(FLinearColor::FromSRGBColor(Sec.Colors[v]));
			Instances[v] = I;
		}
		if (Opt.bOwnTangents)
		{
			// Each vertex's tangent runs along its texture's U, from the triangles round it.
			TArray<FVector3f> Tu, Tv;
			Tu.SetNumZeroed(Sec.Positions.Num());
			Tv.SetNumZeroed(Sec.Positions.Num());
			for (int32 t = 0; t + 2 < Sec.Indices.Num(); t += 3)
			{
				const int32 Corner[3] = { Sec.Indices[t], Sec.Indices[t + 1], Sec.Indices[t + 2] };
				const FVector3f E1 = Sec.Positions[Corner[1]] - Sec.Positions[Corner[0]], E2 = Sec.Positions[Corner[2]] - Sec.Positions[Corner[0]];
				const FVector2f D1 = Sec.UVs[Corner[1]] - Sec.UVs[Corner[0]], D2 = Sec.UVs[Corner[2]] - Sec.UVs[Corner[0]];
				const float Det = D1.X * D2.Y - D2.X * D1.Y;
				if (FMath::Abs(Det) < 1e-9f)
				{
					continue;
				}
				const FVector3f U = (E1 * D2.Y - E2 * D1.Y) / Det, V = (E2 * D1.X - E1 * D2.X) / Det;
				for (const int32 k : Corner)
				{
					Tu[k] += U;
					Tv[k] += V;
				}
			}
			TVertexInstanceAttributesRef<FVector3f> Tangents = Attr.GetVertexInstanceTangents();
			TVertexInstanceAttributesRef<float> Signs = Attr.GetVertexInstanceBinormalSigns();
			for (int32 v = 0; v < Sec.Positions.Num(); ++v)
			{
				const FVector3f N = Sec.Normals[v];
				FVector3f T = (Tu[v] - N * FVector3f::DotProduct(N, Tu[v])).GetSafeNormal();
				if (T.IsNearlyZero())
				{
					T = FVector3f::CrossProduct(N, FMath::Abs(N.Z) < 0.9f ? FVector3f::ZAxisVector : FVector3f::XAxisVector).GetSafeNormal();
				}
				Tangents[Instances[v]] = T;
				Signs[Instances[v]] = FVector3f::DotProduct(FVector3f::CrossProduct(N, T), Tv[v]) < 0.f ? -1.f : 1.f;
			}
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
	Src.BuildSettings.bRecomputeTangents = !Opt.bOwnTangents;
	if (Opt.MaxCards >= 0)
	{
		Src.BuildSettings.MaxLumenMeshCards = Opt.MaxCards;
	}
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

	// Named points the game reads back (where a tree's own trunk is cut off, for the one-off trunks near the player).
	SM->Sockets.Reset();
	for (const FProcModelSocket& PS : Model.Sockets)
	{
		UStaticMeshSocket* Socket = NewObject<UStaticMeshSocket>(SM);
		Socket->SocketName = PS.Name;
		Socket->RelativeLocation = PS.Location;
		Socket->RelativeRotation = PS.Rotation;
		Socket->RelativeScale = PS.Scale;
		SM->AddSocket(Socket);
	}

	SM->PostEditChange();
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Mesh %s: %d triangles, nanite %d, bounds %s, collision shapes %d"), *Name, Model.NumTriangles(),
		Opt.bNanite ? 1 : 0, *SM->GetBoundingBox().GetSize().ToString(), Body->AggGeom.GetElementCount());
	SaveAsset(SM);
	return SM;
}

/**
 * The materials only trees have: leaves and needles that are single sheets drawn from both sides, and bark that gives
 * each tree its own shape along with them (see M_OW_Vegetation).
 */
void BuildTreeMaterials(UMaterial* Veg)
{
	using ProcTextures::EVeins;
	auto Leaf = [Veg](const TCHAR* Name, EVeins Type, float Autumn, float Detail, float Kind = 0.f, float EvergreenShare = 0.f)
	{
		const FString Veins = FString(TEXT("T_OW_Leaf_")) + ProcTextures::VeinsName(Type);
		auto Tex = [](const FString& TexName) { return LoadAsset<UTexture2D>(*(FString(TextureDir) / TexName + TEXT(".") + TexName)); };
		UMaterialInstanceConstant* MI = MakeInstance(Name, Veg,
			{ { TEXT("Subsurface"), 0.75f }, { TEXT("Roughness"), 0.7f }, { TEXT("Specular"), 0.15f }, { TEXT("WindStrength"), 25.f }, { TEXT("Flutter"), 0.12f },
			  { TEXT("DetailStrength"), Detail }, { TEXT("HueVariation"), 0.8f }, { TEXT("Autumn"), Autumn }, { TEXT("Bend"), 45.f }, { TEXT("Warp"), 1.f },
			  { TEXT("SeasonKind"), Kind }, { TEXT("EvergreenShare"), EvergreenShare } },
			{},
			{ { TEXT("DetailTex"), Tex(Veins) }, { TEXT("DetailNormal"), Tex(Veins + TEXT("_N")) } });
		MI->PreEditChange(nullptr);
		MI->BasePropertyOverrides.bOverride_TwoSided = true;
		MI->BasePropertyOverrides.TwoSided = true;
		MI->PostEditChange();
		SaveAsset(MI);
	};
	// (The trees that lose their leaves turn with the seasons now, not at random.)
	Leaf(TEXT("MI_OW_TreeLeaves"), EVeins::Pinnate, 0.f, 0.6f, 1.f);
	Leaf(TEXT("MI_OW_TreeLeaves_Palmate"), EVeins::Palmate, 0.f, 0.6f, 1.f);
	Leaf(TEXT("MI_OW_TreeLeaves_Willow"), EVeins::Narrow, 0.f, 0.5f, 1.f);
	Leaf(TEXT("MI_OW_TreeLeaves_Fruit"), EVeins::Pinnate, 0.f, 0.6f, 4.f);
	Leaf(TEXT("MI_OW_BushLeaves"), EVeins::Pinnate, 0.f, 0.6f, 1.f, 0.35f);
	Leaf(TEXT("MI_OW_TreeLeaves_Narrow"), EVeins::Narrow, 0.04f, 0.5f, 7.f);
	Leaf(TEXT("MI_OW_TreeLeaves_Scale"), EVeins::Narrow, 0.f, 0.5f, 7.f);
	Leaf(TEXT("MI_OW_TreeNeedles"), EVeins::Needle, 0.f, 0.25f, 7.f);
	// Olives keep their silvery leaves all year (and blossom and fruit); the rainforest's trees keep theirs too.
	Leaf(TEXT("MI_OW_TreeLeaves_Olive"), EVeins::Narrow, 0.f, 0.5f, 8.f);
	Leaf(TEXT("MI_OW_TreeLeaves_Canopy"), EVeins::Pinnate, 0.f, 0.6f, 7.f);
	for (const TCHAR* Name : { TEXT("MI_OW_Bark"), TEXT("MI_OW_Bark_Birch"), TEXT("MI_OW_Bark_Smooth"), TEXT("MI_OW_Bark_Plated"), TEXT("MI_OW_Bark_Scaly"),
		TEXT("MI_OW_Bark_Fibrous"), TEXT("MI_OW_Bark_Dead"), TEXT("MI_OW_Bark_Palm"), TEXT("MI_OW_Fronds") })
	{
		if (UMaterialInstanceConstant* MI = LoadAsset<UMaterialInstanceConstant>(*(FString(MaterialDir) / Name + TEXT(".") + Name)))
		{
			MI->PreEditChange(nullptr);
			MI->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Warp")), 1.f);
			if (FString(Name) == TEXT("MI_OW_Fronds"))
			{
				// Palm leaflets are single sheets too now.
				MI->BasePropertyOverrides.bOverride_TwoSided = true;
				MI->BasePropertyOverrides.TwoSided = true;
			}
			MI->PostEditChange();
			SaveAsset(MI);
		}
	}
}

/** A generated mesh of that name, if there is one. */
UStaticMesh* FindMesh(const FString& Name)
{
	return LoadObject<UStaticMesh>(nullptr, *(FString(MeshDir) / Name + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
}

/** The generated material (instance) of that name. */
UMaterialInterface* NamedMaterial(const TCHAR* Name)
{
	return LoadAsset<UMaterialInterface>(*(FString(MaterialDir) / Name + TEXT(".") + Name));
}

/**
 * All the tree models (their bark and leaf materials must exist already), or only the kinds named in Only, as Oak+Birch
 * (and only the first so many of each). With bForget nothing is kept in memory, or returned.
 */
TMap<EProcTreeSpecies, TArray<UStaticMesh*>> BuildTrees(const FString& Only = FString(), int32 First = MAX_int32, bool bForget = false, bool bBareOnly = false)
{
	FMeshOptions TreeOpt;
	TreeOpt.bPreserveArea = true;
	// 17 kinds of tree, each variant grown from its own seed. (No two trees of one model look alike either: see TreeSpec
	// and M_OW_Vegetation. With half a million triangles or so to a tree, more models would take hours to build.)
	struct FSpeciesCount { EProcTreeSpecies Species; const TCHAR* Name; int32 Count; };
	const FSpeciesCount SpeciesList[] = {
		{ EProcTreeSpecies::Oak, TEXT("Oak"), 8 }, { EProcTreeSpecies::Maple, TEXT("Maple"), 8 }, { EProcTreeSpecies::Birch, TEXT("Birch"), 8 },
		{ EProcTreeSpecies::Beech, TEXT("Beech"), 8 }, { EProcTreeSpecies::Willow, TEXT("Willow"), 4 }, { EProcTreeSpecies::Poplar, TEXT("Poplar"), 3 },
		{ EProcTreeSpecies::Acacia, TEXT("Acacia"), 5 },
		// The evergreens are pines, spruces and firs (cedars and cypresses are no longer planted).
		{ EProcTreeSpecies::Pine, TEXT("Pine"), 8 }, { EProcTreeSpecies::Spruce, TEXT("Spruce"), 8 }, { EProcTreeSpecies::Fir, TEXT("Fir"), 8 },
		{ EProcTreeSpecies::SnowySpruce, TEXT("SnowySpruce"), 5 }, { EProcTreeSpecies::CoconutPalm, TEXT("CoconutPalm"), 8 },
		{ EProcTreeSpecies::DatePalm, TEXT("DatePalm"), 4 }, { EProcTreeSpecies::DeadTree, TEXT("DeadTree"), 5 }, { EProcTreeSpecies::Sapling, TEXT("Sapling"), 4 },
		{ EProcTreeSpecies::Apple, TEXT("Apple"), 4 }, { EProcTreeSpecies::Cherry, TEXT("Cherry"), 4 },
		{ EProcTreeSpecies::Olive, TEXT("Olive"), 4 }, { EProcTreeSpecies::Kapok, TEXT("Kapok"), 4 }, { EProcTreeSpecies::Mahogany, TEXT("Mahogany"), 4 } };
	TArray<FString> Kinds;
	Only.ParseIntoArray(Kinds, TEXT("+"));
	TMap<EProcTreeSpecies, TArray<UStaticMesh*>> Trees;
	int32 TreeCount = 0;
	for (const FSpeciesCount& Sp : SpeciesList)
	{
		const int32 Build = Kinds.Num() > 0 && !Kinds.Contains(Sp.Name) ? 0 : FMath::Min(First, Sp.Count);
		// Each species' own bark and leaves.
		UMaterialInterface* BarkMat = NamedMaterial(TEXT("MI_OW_Bark"));
		UMaterialInterface* LeafMat = NamedMaterial(TEXT("MI_OW_TreeLeaves"));
		switch (Sp.Species)
		{
		case EProcTreeSpecies::Birch: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Birch")); break;
		case EProcTreeSpecies::Beech: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Smooth")); break;
		case EProcTreeSpecies::Maple: LeafMat = NamedMaterial(TEXT("MI_OW_TreeLeaves_Palmate")); break;
		case EProcTreeSpecies::Willow: LeafMat = NamedMaterial(TEXT("MI_OW_TreeLeaves_Willow")); break;
		case EProcTreeSpecies::Apple: LeafMat = NamedMaterial(TEXT("MI_OW_TreeLeaves_Fruit")); break;
		case EProcTreeSpecies::Cherry: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Smooth")); LeafMat = NamedMaterial(TEXT("MI_OW_TreeLeaves_Fruit")); break;
		case EProcTreeSpecies::Acacia: LeafMat = NamedMaterial(TEXT("MI_OW_TreeLeaves_Narrow")); break;
		case EProcTreeSpecies::Poplar: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Fibrous")); break;
		case EProcTreeSpecies::Cypress: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Fibrous")); LeafMat = NamedMaterial(TEXT("MI_OW_TreeLeaves_Scale")); break;
		case EProcTreeSpecies::Pine: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Plated")); LeafMat = NamedMaterial(TEXT("MI_OW_TreeNeedles")); break;
		case EProcTreeSpecies::Fir: BarkMat = NamedMaterial(TEXT("MI_OW_Bark")); LeafMat = NamedMaterial(TEXT("MI_OW_TreeNeedles")); break;
		case EProcTreeSpecies::Olive: BarkMat = NamedMaterial(TEXT("MI_OW_Bark")); LeafMat = NamedMaterial(TEXT("MI_OW_TreeLeaves_Olive")); break;
		case EProcTreeSpecies::Kapok: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Smooth")); LeafMat = NamedMaterial(TEXT("MI_OW_TreeLeaves_Canopy")); break;
		case EProcTreeSpecies::Mahogany: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Scaly")); LeafMat = NamedMaterial(TEXT("MI_OW_TreeLeaves_Canopy")); break;
		case EProcTreeSpecies::Cedar: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Fibrous")); LeafMat = NamedMaterial(TEXT("MI_OW_TreeNeedles")); break;
		case EProcTreeSpecies::Spruce:
		case EProcTreeSpecies::SnowySpruce: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Scaly")); LeafMat = NamedMaterial(TEXT("MI_OW_TreeNeedles")); break;
		case EProcTreeSpecies::CoconutPalm:
		case EProcTreeSpecies::DatePalm: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Palm")); LeafMat = NamedMaterial(TEXT("MI_OW_Fronds")); break;
		case EProcTreeSpecies::DeadTree: BarkMat = NamedMaterial(TEXT("MI_OW_Bark_Dead")); break;
		default: break;
		}
		for (int32 i = 0; i < Sp.Count; ++i)
		{
			const uint32 Seed = 2000u + uint32(Sp.Species) * 101u + uint32(i) * 17u;
			const FString Name = FString::Printf(TEXT("SM_OW_Tree_%s_%02d"), Sp.Name, i);
			if (i >= Build)
			{
				// (One there is already, for the foliage table.)
				UStaticMesh* Mesh = bForget ? nullptr : LoadObject<UStaticMesh>(nullptr, *(FString(MeshDir) / Name + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
				if (Mesh)
				{
					Trees.FindOrAdd(Sp.Species).Add(Mesh);
				}
				continue;
			}
			FProcModel Model = ProcPlants::Tree(Sp.Species, Seed);
			UStaticMesh* Mesh = bBareOnly ? nullptr : MakeMesh(Name, Model, { BarkMat, LeafMat }, TreeOpt);
			// The trees that lose their leaves, again without them: drawn in winter, and far off while they are thin.
			switch (Sp.Species)
			{
			case EProcTreeSpecies::Oak: case EProcTreeSpecies::Maple: case EProcTreeSpecies::Birch: case EProcTreeSpecies::Beech:
			case EProcTreeSpecies::Willow: case EProcTreeSpecies::Poplar: case EProcTreeSpecies::Sapling: case EProcTreeSpecies::Apple:
			case EProcTreeSpecies::Cherry:
			{
				Model.Sections.SetNum(1);
				UStaticMesh* Bare = MakeMesh(Name + TEXT("_Bare"), Model, { BarkMat }, TreeOpt);
				if (bForget)
				{
					Bare->ClearFlags(RF_Standalone);
				}
				break;
			}
			default:
				break;
			}
			if (!Mesh)
			{
				if (bForget)
				{
					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
				}
				continue;
			}
			++TreeCount;
			if (bForget)
			{
				Mesh->ClearFlags(RF_Standalone);
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			}
			else
			{
				Trees.FindOrAdd(Sp.Species).Add(Mesh);
			}
		}
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Built %d tree models"), TreeCount);
	return Trees;
}

/** Bushes, with the trees' leaves. */
TArray<UStaticMesh*> BuildBushes()
{
	FMeshOptions Opt;
	Opt.bPreserveArea = true;
	Opt.DistanceFieldScale = 0.f;
	TArray<UStaticMesh*> Bushes;
	for (int32 i = 0; i < 6; ++i)
	{
		Bushes.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Bush_%d"), i), ProcPlants::Bush(501 + i * 5), { NamedMaterial(TEXT("MI_OW_Bark")), NamedMaterial(TEXT("MI_OW_BushLeaves")) }, Opt));
	}
	return Bushes;
}

/**
 * The lawn: patches of dense grass in the styles of the four grass textures (lush, dry, alpine, clover), three of each in
 * that order (the foliage type picks the group from the ground).
 */
TArray<UStaticMesh*> BuildTurfs()
{
	FMeshOptions Opt;
	Opt.bPreserveArea = true;
	Opt.DistanceFieldScale = 0.f; // out of Lumen's distance fields
	TArray<UStaticMesh*> Turfs;
	for (int32 Style = 0; Style < 4; ++Style)
	{
		for (int32 i = 0; i < 3; ++i)
		{
			Turfs.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Turf_S%d_%d"), Style, i), ProcPlants::GrassTurf(1501 + i * 7 + Style * 53, Style),
				{ NamedMaterial(TEXT("MI_OW_GrassTurf")) }, Opt));
		}
	}
	return Turfs;
}

// ---------------------------------------------------------------------------------------------------------
// Foliage table
// ---------------------------------------------------------------------------------------------------------

struct FFoliageSpec
{
	float Density = 1.f;
	float MinTempC = -100.f, MaxTempC = 100.f; // the climate (FProcFoliageType::MinTempC)
	bool bNorthOnly = false;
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
	T.MinTempC = S.MinTempC;
	T.MaxTempC = S.MaxTempC;
	T.bNorthOnly = S.bNorthOnly;
}

/** The models of those kinds of tree. */
TArray<UStaticMesh*> TreesOfKinds(const TMap<EProcTreeSpecies, TArray<UStaticMesh*>>& Trees, std::initializer_list<EProcTreeSpecies> List)
{
	TArray<UStaticMesh*> Out;
	for (EProcTreeSpecies S : List)
	{
		Out.Append(Trees.FindRef(S));
	}
	return Out;
}

FFoliageSpec TreeSpec()
{
	FFoliageSpec T;
	T.ViewM = 1500.f; T.CellM = 300.f; T.Slope = 32.f; T.ScaleMin = 0.75f; T.ScaleMax = 1.25f; T.Tilt = 6.f; T.Sink = 0.4f;
	T.bCollision = true; T.Ground = EProcGroundRule::NotRock;
	T.WidthVar = 0.2f; // no two trees the same shape: some wider, some narrower, some broader one way than the other
	return T;
}

/**
 * Which rows' trees grow old with the years (they grow and, in the end, die: see OceanCalendar::TreeLife), and how their
 * leaves go with the seasons. Dead trees stay as they are.
 */
void SetTreeLife(TArray<FProcFoliageType>& Foliage)
{
	for (FProcFoliageType& T : Foliage)
	{
		if (T.Name == TEXT("Broadleaf trees") || T.Name == TEXT("Willows") || T.Name == TEXT("Poplars"))
		{
			T.TreeLife = EProcTreeLife::Deciduous;
		}
		else if (T.Name == TEXT("Fruit trees"))
		{
			T.TreeLife = EProcTreeLife::Fruit;
		}
		else if (T.Name == TEXT("Olive trees") || T.Name == TEXT("Canopy trees"))
		{
			T.TreeLife = EProcTreeLife::Evergreen;
		}
		else if (T.Name != TEXT("Dead trees") && T.Child == EProcFoliageChild::None)
		{
			T.TreeLife = EProcTreeLife::Conifer; // (the evergreens: conifers, cedars, acacias, palms)
		}
		// The bare models of the trees that lose their leaves (none for a variant that keeps them).
		T.BareMeshes.Reset();
		if (T.TreeLife == EProcTreeLife::Deciduous || T.TreeLife == EProcTreeLife::Fruit)
		{
			for (const TObjectPtr<UStaticMesh>& M : T.Meshes)
			{
				T.BareMeshes.Add(M ? FindMesh(M->GetName() + TEXT("_Bare")) : nullptr);
			}
		}
	}
}

/** The trees, first in the foliage table. (Biomes: Ocean, Beach, Forest, Grassland, Desert, Mountain, DesertIsland, Hills.) */
TArray<FProcFoliageType> TreeFoliage(const TMap<EProcTreeSpecies, TArray<UStaticMesh*>>& Trees)
{
	TArray<FProcFoliageType> Foliage;
	FFoliageSpec S;
	auto TreesOf = [&Trees](std::initializer_list<EProcTreeSpecies> List) { return TreesOfKinds(Trees, List); };
	// Forests are thick woods (about one tree every 7 m); elsewhere the trees are as spread out as before.
	// The climates (mean yearly temperature, C: see FProcWorldGenerator::MeanTempC): the broad-leaved woods from the cold
	// north to the warm lands, never in the tropics, where the rainforest's canopy trees take over; the evergreens
	// (pines, spruces and firs) only where it is colder than temperate, and only north of the equator; olives where it
	// is temperate.
	constexpr float NotTropical = FProcWorldGenerator::TropicalMinC - 1.f;
	constexpr float Cold = FProcWorldGenerator::TemperateMinC;
	S = TreeSpec();
	S.Density = 1.15f; S.MinH = 1.5f; S.MaxH = 700.f; S.VariantsPerCell = 14; S.MaxTempC = NotTropical;
	S.Biomes = Biomes(0, 0, 1.f, 0.038f, 0, 0.083f, 0, 0.22f);
	AddFoliage(Foliage, TEXT("Broadleaf trees"), TreesOf({ EProcTreeSpecies::Oak, EProcTreeSpecies::Maple, EProcTreeSpecies::Birch, EProcTreeSpecies::Beech, EProcTreeSpecies::Sapling }), S);
	S = TreeSpec();
	S.Density = 0.8f; S.MinH = 180.f; S.MaxH = 1450.f; S.Slope = 36.f; S.VariantsPerCell = 10; S.MaxTempC = Cold; S.bNorthOnly = true;
	S.Biomes = Biomes(0, 0, 1.f, 0, 0, 1.f, 0, 0.2f);
	AddFoliage(Foliage, TEXT("Conifers"), TreesOf({ EProcTreeSpecies::Pine, EProcTreeSpecies::Spruce, EProcTreeSpecies::Fir }), S);
	S = TreeSpec();
	S.Density = 0.5f; S.MinH = 1200.f; S.MaxH = 1700.f; S.Slope = 36.f; S.ScaleMin = 0.6f; S.ScaleMax = 1.1f; S.MaxTempC = Cold; S.bNorthOnly = true;
	S.Biomes = Biomes(0, 0, 0.3f, 0, 0, 1.f, 0, 0);
	AddFoliage(Foliage, TEXT("Snowy spruces"), TreesOf({ EProcTreeSpecies::SnowySpruce }), S);
	S = TreeSpec();
	S.Density = 0.04f; S.MaxH = 80.f; S.PatchM = 60.f; S.PatchCover = 0.35f; S.MaxTempC = NotTropical;
	S.Biomes = Biomes(0, 0, 0.3f, 1.f, 0, 0, 0, 0.5f);
	AddFoliage(Foliage, TEXT("Willows"), TreesOf({ EProcTreeSpecies::Willow }), S);
	S = TreeSpec();
	S.Density = 0.06f; S.MaxH = 500.f; S.PatchM = 80.f; S.PatchCover = 0.35f; S.MaxTempC = NotTropical;
	S.Biomes = Biomes(0, 0, 0, 0.3f, 0, 0, 0, 1.f);
	AddFoliage(Foliage, TEXT("Poplars"), TreesOf({ EProcTreeSpecies::Poplar }), S);
	// Wild apples and cherries in small groves in the meadows and hills (apples first, then cherries: see the fallen fruit).
	S = TreeSpec();
	S.Density = 0.05f; S.MinH = 2.f; S.MaxH = 450.f; S.Slope = 24.f; S.PatchM = 90.f; S.PatchCover = 0.3f; S.ScaleMin = 0.85f; S.ScaleMax = 1.15f;
	S.MinTempC = 3.f; S.MaxTempC = 19.f;
	S.Biomes = Biomes(0, 0, 0.12f, 1.f, 0, 0, 0, 0.8f);
	AddFoliage(Foliage, TEXT("Fruit trees"), TreesOf({ EProcTreeSpecies::Apple, EProcTreeSpecies::Cherry }), S);
	// Olive groves on the drier meadows and hills, only where it is temperate (the warmer half of it most of all).
	S = TreeSpec();
	S.Density = 0.08f; S.MinH = 2.f; S.MaxH = 650.f; S.Slope = 28.f; S.PatchM = 110.f; S.PatchCover = 0.45f; S.ScaleMin = 0.85f; S.ScaleMax = 1.2f;
	S.DryMin = 0.12f; S.MinTempC = 9.f; S.MaxTempC = FProcWorldGenerator::WarmMinC + 2.f;
	S.Biomes = Biomes(0, 0, 0.15f, 1.f, 0, 0.1f, 0, 1.f);
	AddFoliage(Foliage, TEXT("Olive trees"), TreesOf({ EProcTreeSpecies::Olive }), S);
	// The rainforest near the equator: the canopy (mahoganies), with kapoks standing out over it, in the woods and on
	// the hills where it is tropical.
	S = TreeSpec();
	S.Density = 0.32f; S.MinH = 2.f; S.MaxH = 900.f; S.Slope = 34.f; S.VariantsPerCell = 8; S.ScaleMin = 0.85f; S.ScaleMax = 1.15f;
	S.MinTempC = FProcWorldGenerator::TropicalMinC + 1.5f;
	S.Biomes = Biomes(0, 0, 1.f, 0.06f, 0, 0.3f, 0, 0.6f);
	AddFoliage(Foliage, TEXT("Canopy trees"), TreesOf({ EProcTreeSpecies::Mahogany, EProcTreeSpecies::Kapok }), S);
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
	SetTreeLife(Foliage);
	return Foliage;
}

/** The evergreens of the lower country, last in the foliage table. */
TArray<FProcFoliageType> EvergreenFoliage(const TMap<EProcTreeSpecies, TArray<UStaticMesh*>>& Trees)
{
	TArray<FProcFoliageType> Foliage;
	// Stands of pines, spruces and firs among the broad-leaved woods, and the odd one out in the open.
	FFoliageSpec S = TreeSpec();
	S.Density = 0.85f; S.MinH = 3.f; S.MaxH = 260.f; S.Slope = 34.f; S.PatchM = 130.f; S.PatchCover = 0.5f; S.VariantsPerCell = 8;
	S.MaxTempC = FProcWorldGenerator::TemperateMinC; S.bNorthOnly = true; // (only in the cold north: see TreeFoliage)
	S.Biomes = Biomes(0, 0, 1.f, 0.022f, 0, 0.6f, 0, 0.2f);
	AddFoliage(Foliage, TEXT("Lowland evergreens"), TreesOfKinds(Trees, { EProcTreeSpecies::Pine, EProcTreeSpecies::Spruce, EProcTreeSpecies::Fir }), S);
	SetTreeLife(Foliage);
	return Foliage;
}


/**
 * What lies round the trees (see BuildChildCell in ProcWorldBuilders.cpp): the conifers' pinecones and the seedlings that
 * come up from them, and the fruit trees' fallen fruit. Each follows its parent row's trees, cell by cell.
 */
TArray<FProcFoliageType> SeasonalFoliage(const TMap<EProcTreeSpecies, TArray<UStaticMesh*>>& Trees)
{
	TArray<FProcFoliageType> Foliage;
	auto Load = [](const TCHAR* Base, int32 Count)
	{
		TArray<UStaticMesh*> Out;
		for (int32 i = 0; i < Count; ++i)
		{
			if (UStaticMesh* M = FindMesh(FString::Printf(TEXT("%s_%d"), Base, i)))
			{
				Out.Add(M);
			}
		}
		return Out;
	};
	const TArray<UStaticMesh*> Cones = Load(TEXT("SM_OW_Pinecone"), 3);
	const TArray<UStaticMesh*> Fruit = Load(TEXT("SM_OW_FallenFruit"), 4);
	const TArray<UStaticMesh*> Conifers = TreesOfKinds(Trees, { EProcTreeSpecies::Pine, EProcTreeSpecies::Spruce, EProcTreeSpecies::Fir });
	auto Child = [&Foliage](const TCHAR* Name, const TCHAR* Parent, EProcFoliageChild Kind, const TArray<UStaticMesh*>& Meshes, float ViewM, bool bShadow)
	{
		FFoliageSpec S;
		S.ViewM = ViewM; S.CellM = 300.f; S.bShadow = bShadow; S.Tilt = 0.f; S.Sink = 0.f; S.Slope = 90.f;
		const int32 Before = Foliage.Num();
		AddFoliage(Foliage, Name, Meshes, S);
		if (Foliage.Num() > Before)
		{
			Foliage.Last().Child = Kind;
			Foliage.Last().Parent = Parent;
		}
	};
	Child(TEXT("Pinecones"), TEXT("Conifers"), EProcFoliageChild::Cones, Cones, 70.f, false);
	Child(TEXT("Lowland pinecones"), TEXT("Lowland evergreens"), EProcFoliageChild::Cones, Cones, 70.f, false);
	Child(TEXT("Conifer seedlings"), TEXT("Conifers"), EProcFoliageChild::Saplings, Conifers, 350.f, true);
	Child(TEXT("Lowland seedlings"), TEXT("Lowland evergreens"), EProcFoliageChild::Saplings, Conifers, 350.f, true);
	Child(TEXT("Fallen fruit"), TEXT("Fruit trees"), EProcFoliageChild::FallenFruit, Fruit, 70.f, false);
	return Foliage;
}

/** The materials only the seasons need: flowers that come and go, pinecones and fallen fruit on the ground. */
void MakeSeasonMaterials(UMaterial* Veg)
{
	MakeInstance(TEXT("MI_OW_Flowers"), Veg, { { TEXT("Subsurface"), 0.6f }, { TEXT("Roughness"), 0.7f }, { TEXT("WindStrength"), 9.f }, { TEXT("WindSpeed"), 1.6f }, { TEXT("Flutter"), 0.2f }, { TEXT("HueVariation"), 0.3f },
		{ TEXT("ShrinkStart"), 12000.f }, { TEXT("ShrinkEnd"), 15600.f }, { TEXT("SeasonKind"), 3.f } });
	MakeInstance(TEXT("MI_OW_Pinecone"), Veg, { { TEXT("Subsurface"), 0.05f }, { TEXT("Roughness"), 0.85f }, { TEXT("WindStrength"), 0.f }, { TEXT("HueVariation"), 0.3f },
		{ TEXT("SeasonKind"), 6.f } });
	MakeInstance(TEXT("MI_OW_FallenFruit"), Veg, { { TEXT("Subsurface"), 0.25f }, { TEXT("Roughness"), 0.42f }, { TEXT("Specular"), 0.5f }, { TEXT("WindStrength"), 0.f },
		{ TEXT("HueVariation"), 0.4f }, { TEXT("SeasonKind"), 5.f } });
}

/** The grass, the lawn and the weeds die back and frost over in winter (set on their instances as they are). */
void SetSeasonKinds()
{
	for (const TCHAR* Name : { TEXT("MI_OW_Grass"), TEXT("MI_OW_GrassTurf"), TEXT("MI_OW_Weeds") })
	{
		if (UMaterialInstanceConstant* MI = LoadAsset<UMaterialInstanceConstant>(*(FString(MaterialDir) / Name + TEXT(".") + Name)))
		{
			MI->PreEditChange(nullptr);
			MI->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("SeasonKind")), 2.f);
			MI->PostEditChange();
			SaveAsset(MI);
		}
	}
}

/** Pinecones and fallen fruit (apples, then cherries), and the flowers onto their own material if they are not yet. */
void BuildSeasonProps(bool bFlowers)
{
	FMeshOptions Opt;
	Opt.bPreserveArea = true;
	Opt.DistanceFieldScale = 0.f;
	for (int32 i = 0; i < 3; ++i)
	{
		MakeMesh(FString::Printf(TEXT("SM_OW_Pinecone_%d"), i), ProcPlants::Pinecone(4101 + i * 13), { NamedMaterial(TEXT("MI_OW_Pinecone")) }, Opt);
	}
	for (int32 i = 0; i < 4; ++i)
	{
		MakeMesh(FString::Printf(TEXT("SM_OW_FallenFruit_%d"), i), ProcPlants::FallenFruit(4201 + i * 7, i >= 2), { NamedMaterial(TEXT("MI_OW_FallenFruit")) }, Opt);
	}
	UMaterialInterface* FlowerMat = NamedMaterial(TEXT("MI_OW_Flowers"));
	for (int32 i = 0; bFlowers && FlowerMat && i < 4; ++i)
	{
		if (UStaticMesh* SM = FindMesh(FString::Printf(TEXT("SM_OW_Flowers_%d"), i)))
		{
			TArray<FStaticMaterial> Mats = SM->GetStaticMaterials();
			if (Mats.Num() > 0 && Mats[0].MaterialInterface != FlowerMat)
			{
				SM->PreEditChange(nullptr);
				Mats[0].MaterialInterface = FlowerMat;
				SM->SetStaticMaterials(Mats);
				SM->PostEditChange();
				SaveAsset(SM);
			}
		}
	}
}

/** Brings the trees and bushes in the saved level's foliage table up to date, and leaves the rest of the level as it is. */
bool UpdateLevelFoliage(const TMap<EProcTreeSpecies, TArray<UStaticMesh*>>& Trees, const TArray<UStaticMesh*>& Bushes)
{
	UPackage* Package = LoadPackage(nullptr, LevelPackage, LOAD_None);
	UWorld* World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
	if (!World)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("No level %s (run -Build once first)"), LevelPackage);
		return false;
	}
	TArray<FProcFoliageType> Types = TreeFoliage(Trees);
	Types.Append(EvergreenFoliage(Trees));
	Types.Append(SeasonalFoliage(Trees));
	AProceduralOceanWorld* Ocean = nullptr;
	for (AActor* A : World->PersistentLevel->Actors)
	{
		Ocean = Ocean ? Ocean : Cast<AProceduralOceanWorld>(A);
	}
	if (!Ocean)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("No ocean world in %s"), LevelPackage);
		return false;
	}
	for (const FProcFoliageType& Type : Types)
	{
		FProcFoliageType* Old = Ocean->Foliage.FindByPredicate([&Type](const FProcFoliageType& X) { return X.Name == Type.Name; });
		if (Old)
		{
			*Old = Type;
		}
		else
		{
			Ocean->Foliage.Add(Type);
		}
	}
	// Rows the table no longer has (the evergreens are only pines, spruces and firs now; the poplars have a row of their own).
	Ocean->Foliage.RemoveAll([](const FProcFoliageType& X) { return X.Name == TEXT("Poplars and cypresses") || X.Name == TEXT("Cedars"); });
	if (FProcFoliageType* Bush = Ocean->Foliage.FindByPredicate([](const FProcFoliageType& X) { return X.Name == TEXT("Bushes"); }))
	{
		Bush->Meshes.Reset();
		for (UStaticMesh* M : Bushes)
		{
			Bush->Meshes.Add(M);
		}
	}
	// (A level has to be running, after a fashion, to be saved.)
	World->WorldType = EWorldType::Editor;
	World->AddToRoot();
	if (!World->bIsWorldInitialized)
	{
		World->InitWorld(UWorld::InitializationValues().RequiresHitProxies(false).ShouldSimulatePhysics(false).EnableTraceCollision(false)
			.CreateNavigation(false).CreateAISystem(false).AllowAudioPlayback(false).CreatePhysicsScene(true));
		World->UpdateWorldComponents(true, false);
	}
	Ocean->MarkPackageDirty();
	const bool bSaved = SaveAsset(World);
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Level %s: %d foliage types"), LevelPackage, Ocean->Foliage.Num());
	World->CleanupWorld();
	World->RemoveFromRoot();
	return bSaved;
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

#include "OceanPlantAssets.inl"

} // namespace

bool BuildGround()
{
	// Only the ground's material, over the one there is (it reads the weather collection that is already built).
	GWeather = LoadAsset<UMaterialParameterCollection>(*(FString(MaterialDir) / TEXT("MPC_OW_Weather.MPC_OW_Weather")));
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
	if (!GWeather || SandTex.Contains(nullptr) || GrassTex.Contains(nullptr) || SoilTex.Contains(nullptr))
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Ground build: the weather collection or some textures are missing (run -Build once first)"));
		return false;
	}
	BuildTerrainMaterial(SandTex, GrassTex, SoilTex);
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	return true;
}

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
	UTexture2D* Foam = Tex(TEXT("T_OW_SeaFoam"));
	BuildWaterMaterial(WaterNormal, Foam ? Foam : BuildSeaFoamTexture());
	BuildWaterUndersideMaterial(WaterNormal);
	BuildLightningMaterial();
	BuildVegetationMaterial(NeutralDetail, FlatNormal);
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	return true;
}

bool BuildSea()
{
	// The collection first (the materials refer to its parameters), then the sea's textures and materials over the ones
	// there are (their instances and the level keep pointing at them).
	GWeather = BuildWeatherCollection();
	UTexture2D* WaterNormal = LoadAsset<UTexture2D>(*(FString(TextureDir) / TEXT("T_OW_WaterNormal.T_OW_WaterNormal")));
	if (!WaterNormal)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Sea build: T_OW_WaterNormal is missing (run -Build once first)"));
		return false;
	}
	BuildWaterMaterial(WaterNormal, BuildSeaFoamTexture());
	BuildWaterUndersideMaterial(WaterNormal);
	BuildMoonMaterial();
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	return true;
}

bool BuildRivers()
{
	// Only M_OW_River (from the sea's ripples and foam as they are: nothing else is touched).
	UTexture2D* WaterNormal = LoadAsset<UTexture2D>(*(FString(TextureDir) / TEXT("T_OW_WaterNormal.T_OW_WaterNormal")));
	UTexture2D* Foam = LoadAsset<UTexture2D>(*(FString(TextureDir) / TEXT("T_OW_SeaFoam.T_OW_SeaFoam")));
	if (!WaterNormal || !Foam)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Rivers build: T_OW_WaterNormal or T_OW_SeaFoam is missing (run -Build and -Sea once first)"));
		return false;
	}
	BuildRiverMaterial(WaterNormal, Foam);
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	return true;
}

bool BuildSeasons(const FString& OnlyTrees)
{
	// The weather collection gains the seasons' values, and everything that reads it is built again over what there is.
	if (!BuildWeather())
	{
		return false;
	}
	UMaterial* Veg = LoadAsset<UMaterial>(*(FString(MaterialDir) / TEXT("M_OW_Vegetation.M_OW_Vegetation")));
	if (!Veg)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Seasons build: no M_OW_Vegetation"));
		return false;
	}
	BuildTreeMaterials(Veg);
	MakeSeasonMaterials(Veg);
	SetSeasonKinds();
	BuildSeasonProps(true);
	// The species table's plants (their models only of the species named: -TreeModels builds them side by side).
	BuildPlantMaterials(Veg);
	if (!OnlyTrees.IsEmpty())
	{
		BuildSpeciesModels(OnlyTrees, false, false, 0, 1);
	}
	const bool bOk = UpdateLevelPlants();
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	return bOk;
}

bool BuildTreeModels(const FString& OnlyTrees, int32 First, bool bBareOnly)
{
	// The species table's models (First: as -Shard=i/n, see BuildPlantModels).
	return BuildPlantModels(OnlyTrees, bBareOnly, false, 0, 1);
}

bool BuildPlantModels(const FString& Only, bool bBareOnly, bool bMissingOnly, int32 Shard, int32 Shards)
{
	BuildSpeciesModels(Only, bBareOnly, bMissingOnly, Shard, FMath::Max(Shards, 1));
	return true;
}

bool BuildPlants()
{
	// Only the plants: their collection and material, the trees' and the plants' instances, and their rows in the level.
	GWeather = LoadAsset<UMaterialParameterCollection>(*(FString(MaterialDir) / TEXT("MPC_OW_Weather.MPC_OW_Weather")));
	TArray<UTexture2D*> Bark, BarkNormals;
	BuildBarkTextures(Bark, BarkNormals);
	auto Tex = [](const FString& Name) { return LoadAsset<UTexture2D>(*(FString(TextureDir) / Name + TEXT(".") + Name)); };
	UTexture2D* NeutralDetail = Tex(TEXT("T_OW_DetailNeutral"));
	UTexture2D* FlatNormal = Tex(TEXT("T_OW_FlatNormal"));
	if (!GWeather || !NeutralDetail || !FlatNormal)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Plants build: the weather collection or some textures are missing (run -Build once first)"));
		return false;
	}
	UMaterial* Veg = BuildVegetationMaterial(NeutralDetail, FlatNormal);
	BuildTreeMaterials(Veg);
	MakeSeasonMaterials(Veg);
	BuildPlantMaterials(Veg);
	const bool bOk = UpdateLevelPlants();
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	if (const FMaterialResource* Res = Veg->GetMaterialResource(GMaxRHIShaderPlatform))
	{
		for (const FString& Err : Res->GetCompileErrors())
		{
			UE_LOG(LogOceanWorldBuild, Error, TEXT("%s: %s"), *Veg->GetName(), *Err);
		}
	}
	return bOk;
}

bool BuildGrassAndTrees(const FString& OnlyTrees)
{
	GWeather = LoadAsset<UMaterialParameterCollection>(*(FString(MaterialDir) / TEXT("MPC_OW_Weather.MPC_OW_Weather")));
	{
		TArray<FColor> Pixels;
		for (int32 i = 0; i < ProcTextures::NumGrass; ++i)
		{
			ProcTextures::Grass(i, 1024, Pixels);
			BuildGroundTexture(FString::Printf(TEXT("T_OW_Grass_%s"), ProcTextures::GrassName(i)), Pixels, 1024);
		}
	}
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
	UTexture2D* NeutralDetail = Tex(TEXT("T_OW_DetailNeutral"));
	UTexture2D* FlatNormal = Tex(TEXT("T_OW_FlatNormal"));
	if (SandTex.Contains(nullptr) || GrassTex.Contains(nullptr) || SoilTex.Contains(nullptr) || !GWeather || !NeutralDetail || !FlatNormal)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Grass build: some textures are missing (run -Build once first)"));
		return false;
	}
	BuildTerrainMaterial(SandTex, GrassTex, SoilTex);
	UMaterial* Veg = BuildVegetationMaterial(NeutralDetail, FlatNormal);
	BuildTreeMaterials(Veg);
	BuildTurfs();
	BuildPlantMaterials(Veg);
	if (!OnlyTrees.IsEmpty() && OnlyTrees != TEXT("None"))
	{
		BuildSpeciesModels(OnlyTrees, false, false, 0, 1);
	}
	const bool bOk = UpdateLevelPlants();
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	return bOk;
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
	UMaterial* Water = BuildWaterMaterial(WaterNormal, BuildSeaFoamTexture());
	UMaterial* WaterUnderside = BuildWaterUndersideMaterial(WaterNormal);
	UMaterial* Underwater = BuildUnderwaterMaterial();
	UMaterial* Stars = BuildStarMaterial();
	BuildMoonMaterial();
	UMaterial* Clouds = BuildCloudMaterial(BuildCloudCoverTexture(), BuildCloudNoiseTexture());
	BuildPrecipMaterial();
	BuildLightningMaterial();
	// Bark and leaf-vein detail textures, and neutral ones for everything else on the plant material.
	TArray<UTexture2D*> BarkTex, BarkNrm, VeinTex, VeinNrm;
	UTexture2D* NeutralDetail = nullptr;
	UTexture2D* FlatNormal = nullptr;
	{
		TArray<FColor> D, N;
		BuildBarkTextures(BarkTex, BarkNrm);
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
	MakeInstance(TEXT("MI_OW_GrassTurf"), Veg, { { TEXT("Subsurface"), 0.6f }, { TEXT("Roughness"), 0.7f }, { TEXT("WindStrength"), 6.f }, { TEXT("WindSpeed"), 1.6f }, { TEXT("Flutter"), 0.15f }, { TEXT("HueVariation"), 0.3f },
		{ TEXT("ShrinkStart"), 3000.f }, { TEXT("ShrinkEnd"), 4400.f } });
	UMaterialInstanceConstant* WeedMat = MakeInstance(TEXT("MI_OW_Weeds"), Veg, { { TEXT("Subsurface"), 0.45f }, { TEXT("Roughness"), 0.65f }, { TEXT("WindStrength"), 7.f }, { TEXT("WindSpeed"), 1.4f }, { TEXT("Flutter"), 0.12f }, { TEXT("HueVariation"), 0.25f },
		{ TEXT("ShrinkStart"), 5500.f }, { TEXT("ShrinkEnd"), 6900.f } });
	UMaterialInstanceConstant* SeaPlant = MakeInstance(TEXT("MI_OW_SeaPlant"), Veg, { { TEXT("Subsurface"), 0.5f }, { TEXT("Roughness"), 0.45f }, { TEXT("WindStrength"), 55.f }, { TEXT("WindSpeed"), 0.45f }, { TEXT("WindLean"), 0.f }, { TEXT("Flutter"), 0.05f } });
	UMaterialInstanceConstant* Coral = MakeInstance(TEXT("MI_OW_Coral"), Veg, { { TEXT("Subsurface"), 0.15f }, { TEXT("Roughness"), 0.75f }, { TEXT("WindStrength"), 0.f } });
	UMaterialInstanceConstant* CactusMat = MakeInstance(TEXT("MI_OW_Cactus"), Veg, { { TEXT("Subsurface"), 0.12f }, { TEXT("Roughness"), 0.5f }, { TEXT("Specular"), 0.45f }, { TEXT("WindStrength"), 0.f } });
	UMaterial* WoodMat = BuildWoodMaterial(BuildWoodGrainTexture());

	// --- Meshes ---
	FMeshOptions SmallOpt;
	SmallOpt.bPreserveArea = true;
	SmallOpt.DistanceFieldScale = 0.f; // grass and flowers stay out of Lumen's distance fields
	FMeshOptions SolidOpt;
	FMeshOptions WreckOpt;
	WreckOpt.bNanite = false; // the full mesh is the collision too, so a diver can swim in and out of the holes
	WreckOpt.bComplexCollision = true;

	BuildTreeMaterials(Veg);
	MakeSeasonMaterials(Veg);
	SetSeasonKinds();
	BuildSeasonProps(false);
	// (The old tree kinds are no longer built: the species table's plants take their rows over at the end.)
	TMap<EProcTreeSpecies, TArray<UStaticMesh*>> Trees = BuildTrees(TEXT("None"));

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

	TArray<UStaticMesh*> Bushes = BuildBushes();
	TArray<UStaticMesh*> Grasses[4], Flowers, Rocks, Kelps, Seagrasses, BranchCorals, BrainCorals, TableCorals;
	const int32 GrassCounts[4] = { 3, 2, 2, 2 };
	for (int32 Style = 0; Style < 4; ++Style)
	{
		for (int32 i = 0; i < GrassCounts[Style]; ++i)
		{
			Grasses[Style].Add(MakeMesh(FString::Printf(TEXT("SM_OW_Grass_S%d_%d"), Style, i), ProcPlants::GrassClump(601 + i * 3 + Style * 37, Style), { Grass }, SmallOpt));
		}
	}
	for (int32 i = 0; i < 4; ++i) Flowers.Add(MakeMesh(FString::Printf(TEXT("SM_OW_Flowers_%d"), i), ProcPlants::FlowerClump(701 + i, i), { NamedMaterial(TEXT("MI_OW_Flowers")) }, SmallOpt));
	TArray<UStaticMesh*> Turfs = BuildTurfs();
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
		Foliage = TreeFoliage(Trees);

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
		// matching the texture under it (lush, dry, alpine or clover), and shorter and thinner on the forest floor. It is
		// thick enough to hide the ground even looking straight down. The clumps below carry the grass on further out.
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
		Foliage.Append(EvergreenFoliage(Trees));
		Foliage.Append(SeasonalFoliage(Trees));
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

	bool bSaved = SaveAsset(World);
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Level %s: spawn %s yaw %.0f, %d foliage types"), LevelPackage, *Spawn.ToString(), SpawnYaw, Foliage.Num());
	// The species table's plants: their materials and models, and their rows in place of the old trees'.
	BuildPlantMaterials(Veg);
	BuildSpeciesModels(FString(), false, true, 0, 1);
	bSaved &= UpdateLevelPlants();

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
	// The woods past where the trees are drawn.
	BuildFarTrees();
	// The settlements' buildings.
	BuildSettlements();
	// The pirate (its own step, so -run=OceanWorld -Pirate can rebuild just him).
	BuildPirate(FString(), true);
	if (FPaths::FileExists(FPaths::ProjectDir() / TEXT("SourceArt/Pirate/ToUnreal/Pirate.json")))
	{
		ImportBlenderPirate();
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Ocean world assets built in %.1fs"), FPlatformTime::Seconds() - T0);
	return bSaved;
}

// ---------------------------------------------------------------------------------------------------------
// Far trees
// ---------------------------------------------------------------------------------------------------------

bool BuildFarTrees()
{
	// The woods past where the trees are drawn (ProcFarTrees.h): clumps of low-poly crowns in M_OW_FarTrees, whose colours
	// follow the seasons. Broadleaf crowns turn in autumn and go bare in winter; conifers only take the frost, and snow
	// up high, as the snowy spruces have.
	if (!GWeather)
	{
		GWeather = LoadAsset<UMaterialParameterCollection>(*(FString(MaterialDir) / TEXT("MPC_OW_Weather.MPC_OW_Weather")));
	}
	UMaterial* M = BeginMaterial(*OceanFarTrees::MaterialName());
	FGraph G(M);
	// (Until the seasons are in the weather collection, parameters stand in for them: in full leaf, green, no frost.)
	auto Season = [&G](const TCHAR* Name, float Default)
	{
		return (GWeather && GWeather->GetParameterId(Name).IsValid()) ? G.Weather(Name) : G.Scalar(Name, Default);
	};
	auto* VC = G.Add<UMaterialExpressionVertexColor>();
	UMaterialExpressionCustom* C = G.Custom(TEXT("Far trees"), TEXT(R"(
float3 c = pow(saturate(VC), 2.2);
float leaf = VA;
float conifer = UV.x;
float r2 = frac(R * 7.31 + 0.37);
c *= lerp(0.82, 1.15, r2);
float broad = leaf * (1.0 - conifer);
// Autumn: each clump its own colour (red, orange, yellow or brown), some turning sooner than others.
float3 autumn = R < 0.25 ? float3(0.20, 0.035, 0.018) : (R < 0.5 ? float3(0.30, 0.10, 0.018) : (R < 0.8 ? float3(0.33, 0.24, 0.035) : float3(0.10, 0.05, 0.02)));
c = lerp(c, autumn * lerp(0.75, 1.05, r2), broad * saturate(Turn * (0.7 + 0.6 * r2)));
// Winter: bare branches, which from this far off are a grey-brown haze (as the trees' leaves, each a little ahead or
// behind the others).
float leafy = saturate((Out - frac(R * 5.3) * 0.25) / 0.6);
c = lerp(float3(0.16, 0.14, 0.115) * lerp(0.85, 1.1, r2), c, lerp(1.0, leafy, broad));
// Frost on the tops, and snow on the conifers up high.
float top = saturate(N.z * 1.4 - 0.2) * leaf;
float snow = saturate(Frost) * 0.55 + conifer * smoothstep(125000.0, 160000.0, WP.z) * 0.7;
return lerp(c, float3(0.62, 0.65, 0.68), saturate(snow) * top);
)"), CMOT_Float3, {
		{ TEXT("VC"), VC, 0 },
		{ TEXT("VA"), VC, 4 },
		{ TEXT("UV"), G.Add<UMaterialExpressionTextureCoordinate>() },
		{ TEXT("R"), G.Add<UMaterialExpressionPerInstanceRandom>() },
		{ TEXT("N"), G.Add<UMaterialExpressionVertexNormalWS>() },
		{ TEXT("WP"), G.WorldPos() },
		{ TEXT("Out"), Season(TEXT("LeafOut"), 1.f) },
		{ TEXT("Turn"), Season(TEXT("LeafTurn"), 0.f) },
		{ TEXT("Frost"), Season(TEXT("Frost"), 0.f) },
	});
	G.Data()->BaseColor.Connect(0, C);
	G.Data()->Roughness.Connect(0, G.Scalar(TEXT("Roughness"), 0.92f));
	FinishMaterial(M, true);

	FMeshOptions Opt;
	Opt.DistanceFieldScale = 0.f; // (no distance field: they take no part in that lighting)
	for (int32 k = 0; k < OceanFarTrees::NumKinds; ++k)
	{
		for (int32 v = 0; v < OceanFarTrees::NumVariants; ++v)
		{
			MakeMesh(OceanFarTrees::MeshName(k, v), OceanFarTrees::Clump(k, v), { M }, Opt);
		}
	}
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------
// The settlements' buildings
// ---------------------------------------------------------------------------------------------------------

namespace
{
/**
 * M_OW_Buildings: every face of the building kit (OceanBuildingKit.h). The vertex colour is the colour, its alpha says
 * what the face is made of (OceanBuildings::ESurf), and UV0 runs in metres along the face, so the material draws each
 * surface's pattern itself: lime plaster, cut stone in courses, rubble, boards, beams, thatch, clay tiles, shingles,
 * glass, iron, cloth, cobbles and earth (those two laid out on the world, so neighbouring squares of paving match). A
 * relief from the pattern bends the normal (no tangents needed). Painted faces take one of a palette per building.
 * Windows and fires glow at night ("Night", set by the world), and roofs whiten with frost in the cold.
 */
const TCHAR* BuildingHLSL = TEXT(R"(
struct FBld
{
	float H2(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
	float N2(float2 p)
	{
		float2 i = floor(p);
		float2 f = frac(p);
		f = f * f * (3.0 - 2.0 * f);
		return lerp(lerp(H2(i), H2(i + float2(1, 0)), f.x), lerp(H2(i + float2(0, 1)), H2(i + float2(1, 1)), f.x), f.y);
	}
	float Fbm(float2 p) { return N2(p) * 0.5 + N2(p * 2.03 + 1.7) * 0.3 + N2(p * 4.11 + 3.1) * 0.2; }
	float3 Pal(int fam, float pick)
	{
		float3 c;
		if (fam == 0)
		{
			c = pick < 0.22 ? float3(236, 230, 214) : (pick < 0.36 ? float3(234, 214, 168) : (pick < 0.5 ? float3(214, 172, 102) : (pick < 0.62 ? float3(170, 198, 210)
				: (pick < 0.74 ? float3(222, 170, 152) : (pick < 0.86 ? float3(182, 208, 172) : float3(236, 222, 148))))));
		}
		else if (fam == 1)
		{
			c = pick < 0.4 ? float3(234, 228, 210) : (pick < 0.7 ? float3(230, 216, 184) : float3(222, 198, 152));
		}
		else if (fam == 2)
		{
			c = pick < 0.35 ? float3(128, 40, 30) : (pick < 0.55 ? float3(108, 36, 30) : (pick < 0.7 ? float3(186, 136, 60) : (pick < 0.85 ? float3(72, 54, 40) : float3(212, 210, 200))));
		}
		else if (fam == 3)
		{
			c = pick < 0.2 ? float3(52, 96, 62) : (pick < 0.4 ? float3(48, 84, 126) : (pick < 0.58 ? float3(122, 42, 36) : (pick < 0.74 ? float3(98, 64, 38)
				: (pick < 0.9 ? float3(40, 104, 104) : float3(112, 114, 110)))));
		}
		else
		{
			c = pick < 0.3 ? float3(172, 46, 40) : (pick < 0.55 ? float3(52, 82, 142) : (pick < 0.8 ? float3(62, 122, 66) : float3(202, 152, 52)));
		}
		return pow(c / 255.0, 2.2);
	}
};
FBld B;
int c = (int)floor(A * 255.0 / 16.0 + 0.01);
float3 base = pow(saturate(VC), 2.2);
float2 uv = UV;
float3 n = normalize(N);
float rough = 0.85;
float metal = 0.0;
float3 emis = 0.0;
if (c == 14)
{
	// Paint: this building's colour from the palette the face names.
	int fam = (int)round(VC.r * 255.0);
	base = B.Pal(fam, frac(R * 7.13 + fam * 0.371));
	c = VC.g > 0.5 ? 3 : 0;
}
// Which slice of the surface textures it is, how much of the face (m) a tile of it covers, and its roughness.
int slice = c <= 7 ? c : (c == 12 ? 8 : (c == 13 ? 9 : (c == 15 ? 10 : -1)));
if (c == 1 && base.r > base.b * 3.0)
{
	slice = 11; // (red: brick, not dressed stone)
}
float tile = 2.0;
rough = 0.9;
if (slice == 1) { tile = 2.4; rough = 0.84; }
else if (slice == 2) { rough = 0.9; }
else if (slice == 3) { tile = 2.4; rough = 0.78; }
else if (slice == 4) { rough = 0.74; }
else if (slice == 5) { tile = 1.6; rough = 0.96; }
else if (slice == 6) { tile = 1.32; rough = 0.72; }
else if (slice == 7) { tile = 1.32; rough = 0.76; }
else if (slice == 8) { rough = 0.76; }
else if (slice == 9) { rough = 0.95; }
else if (slice == 10) { rough = 0.95; }
else if (slice == 11) { tile = 1.35; rough = 0.86; }
// Paving lies on the world, so neighbouring squares of it match; everything else on its own face.
float3 dpdx = ddx(WP);
float3 dpdy = ddy(WP);
bool paving = (slice == 8 || slice == 9) && abs(n.z) > 0.5;
float2 gx = paving ? dpdx.xy * 0.01 : ddx(uv);
float2 gy = paving ? dpdy.xy * 0.01 : ddy(uv);
Normal = n;
if (slice >= 0)
{
	float2 at = paving ? W.xy * 4.0 / tile : uv / tile;
	float4 tex = Tex.SampleGrad(TexSampler, float3(at, slice), gx / tile, gy / tile);
	float2 bump = TexN.SampleGrad(TexNSampler, float3(at, slice), gx / tile, gy / tile).xy * 2.0 - 1.0;
	if (slice == 9 && paving)
	{
		// The same earth again, larger and turned: no pattern of tiles down a lane.
		float2 at2 = W2.yx * float2(20.0, -20.0);
		float4 t2 = Tex.SampleGrad(TexSampler, float3(at2, slice), gx.yx / 3.2, gy.yx / 3.2);
		float mixed = smoothstep(0.35, 0.65, t2.a + (tex.a - 0.5) * 0.4);
		tex = lerp(tex, t2, mixed * 0.6);
		bump *= lerp(1.0, 0.6, mixed);
	}
	base *= pow(saturate(tex.rgb) * 2.0, 2.2);
	rough = saturate(rough + (0.5 - tex.a) * 0.12);
	// Weather: broad patches lighter and darker; on walls, grime at the foot and streaks down from the eaves.
	float vert = 1.0 - abs(n.z);
	float2 wide = paving ? W2.xy * 64.0 : uv;
	base *= lerp(0.88, 1.08, paving ? tex.a * 0.5 + 0.25 : B.Fbm(wide * 0.45 + R * 31.0));
	if (!paving && c <= 3)
	{
		base *= lerp(1.0, lerp(0.72, 1.0, saturate(uv.y / 0.7 + B.N2(uv * float2(2.0, 0.5)) * 0.5)), vert);
		float streak = B.N2(float2(uv.x * 5.0 + R * 17.0, uv.y * 0.35));
		base *= lerp(1.0, 0.88, smoothstep(0.6, 0.95, streak) * vert);
	}
	// The relief, from the way U and V run over the face (no tangents needed).
	float3 r1 = cross(dpdy, n);
	float3 r2 = cross(n, dpdx);
	float det = dot(dpdx, r1);
	float3 tU = sign(det) * (gx.x * r1 + gy.x * r2);
	float3 tV = sign(det) * (gx.y * r1 + gy.y * r2);
	float lU = dot(tU, tU), lV = dot(tV, tV);
	if (lU > 1e-20 && lV > 1e-20)
	{
		float nz = sqrt(saturate(1.0 - dot(bump, bump)));
		Normal = normalize(tU * rsqrt(lU) * bump.x + tV * rsqrt(lV) * bump.y + n * max(nz, 0.15));
	}
	// Frost and snow on what faces up, in the cold: in the hollows first.
	float up = saturate(n.z * 2.0 - 0.6);
	base = lerp(base, float3(0.74, 0.77, 0.82), saturate(saturate(Frost) * up * (1.25 - 0.5 * tex.a)) * 0.9);
}
else if (c == 8)
{
	// Leaded glass: small diamond panes held in lead, a little green, glossy by day; at night some windows are lit.
	float2 pane = floor(uv / float2(0.9, 1.3));
	float lit = step(0.42, B.H2(pane + floor(R * 97.0)));
	float2 q = uv * float2(7.0, 9.0);
	float2 dq = float2(q.x + q.y, q.x - q.y);
	float lead = max(smoothstep(0.40, 0.47, abs(frac(dq.x) - 0.5)), smoothstep(0.40, 0.47, abs(frac(dq.y) - 0.5)));
	float wavy = B.N2(uv * 23.0 + R * 13.0);
	base = lerp(base * float3(0.55, 0.66, 0.6) * lerp(0.8, 1.15, wavy), float3(0.025, 0.025, 0.028), lead);
	emis = float3(1.0, 0.6, 0.26) * lit * Night * 3.0 * (1.0 - lead);
	rough = lerp(0.05 + 0.08 * wavy, 0.55, lead);
	metal = lead * 0.6;
}
else if (c == 9)
{
	base *= lerp(0.82, 1.1, B.N2(uv * 20.0));
	rough = 0.45;
	metal = 0.75;
}
else if (c == 10)
{
	base *= lerp(0.9, 1.05, B.N2(uv * 120.0));
	rough = 0.95;
}
else if (c == 11)
{
	// Fire, candles and lanterns: a flicker, and much brighter at night.
	float flick = 0.78 + 0.22 * sin(T * 9.0 + R * 40.0) * sin(T * 5.3 + R * 13.0);
	emis = base * (0.8 + 9.0 * Night) * flick;
	base *= 0.3;
	rough = 1.0;
}
// Each building a little different (not the streets: their squares would show).
base *= paving ? 1.0 : lerp(0.94, 1.06, frac(R * 3.71));
Roughness = rough;
Metallic = metal;
Emissive = emis;
return base;
)");
}

/** TA_OW_Buildings and TA_OW_Buildings_N: the surface textures (OceanBuildingTextures.cpp), a slice for each surface. */
UTexture2DArray* BuildSurfaceTextures(bool bNormals)
{
	using namespace OceanBuildings::SurfaceTextures;
	static TArray<FColor> All[2];
	if (All[0].Num() == 0)
	{
		const double T0 = FPlatformTime::Seconds();
		for (int32 s = 0; s < NumSlices; ++s)
		{
			TArray<FColor> Colour, Relief;
			Bake(s, Colour, Relief);
			All[0].Append(Colour);
			All[1].Append(Relief);
		}
		UE_LOG(LogOceanWorldBuild, Display, TEXT("Painted %d building surfaces in %.1f s"), int32(NumSlices), FPlatformTime::Seconds() - T0);
	}
	UTexture2DArray* Tex = CreateOrLoad<UTexture2DArray>(FString(TextureDir) / (bNormals ? NormalName() : ColourName()));
	Tex->PreEditChange(nullptr);
	Tex->Source.Init(Size, Size, NumSlices, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(All[bNormals ? 1 : 0].GetData()));
	Tex->SRGB = false;
	Tex->CompressionSettings = bNormals ? TC_Normalmap : TC_BC7;
	Tex->LODGroup = bNormals ? TEXTUREGROUP_WorldNormalMap : TEXTUREGROUP_World;
	Tex->MipGenSettings = TMGS_FromTextureGroup;
	Tex->AddressX = TA_Wrap;
	Tex->AddressY = TA_Wrap;
	Tex->PostEditChange();
	SaveAsset(Tex);
	return Tex;
}

UMaterial* BuildBuildingMaterial()
{
	UTexture2DArray* Surfaces = BuildSurfaceTextures(false);
	UTexture2DArray* Reliefs = BuildSurfaceTextures(true);
	UMaterial* M = BeginMaterial(OceanBuildings::MaterialName());
	FGraph G(M);
	auto* VC = G.Add<UMaterialExpressionVertexColor>();
	auto* Frost = (GWeather && GWeather->GetParameterId(TEXT("Frost")).IsValid()) ? G.Weather(TEXT("Frost")) : G.Scalar(TEXT("Frost"), 0.f);
	UMaterialExpressionCustom* C = G.Custom(TEXT("Buildings"), BuildingHLSL, CMOT_Float3, {
		{ TEXT("VC"), VC, 0 },
		{ TEXT("A"), VC, 4 },
		{ TEXT("UV"), G.Add<UMaterialExpressionTextureCoordinate>(), 0 },
		{ TEXT("N"), G.Add<UMaterialExpressionVertexNormalWS>(), 0 },
		{ TEXT("WP"), G.WorldPos(WPT_CameraRelative), 0 },
		{ TEXT("W"), G.FracWorld(400.0), 0 },
		{ TEXT("W2"), G.FracWorld(6400.0), 0 },
		{ TEXT("Tex"), G.TexObject(Surfaces), 0 },
		{ TEXT("TexN"), G.TexObject(Reliefs), 0 },
		{ TEXT("R"), G.Add<UMaterialExpressionPerInstanceRandom>(), 0 },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>(), 0 },
		{ TEXT("Night"), G.Scalar(TEXT("Night"), 0.f), 0 },
		{ TEXT("Frost"), Frost, 0 },
	}, { { TEXT("Roughness"), CMOT_Float1 }, { TEXT("Metallic"), CMOT_Float1 }, { TEXT("Normal"), CMOT_Float3 }, { TEXT("Emissive"), CMOT_Float3 } });
	G.Data()->BaseColor.Connect(0, C);
	G.Data()->Roughness.Connect(1, C);
	G.Data()->Metallic.Connect(2, C);
	G.Data()->Normal.Connect(3, C);
	G.Data()->EmissiveColor.Connect(4, C);
	M->bTangentSpaceNormal = false;
	FinishMaterial(M, true);
	return M;
}

/** M_OW_FarBuildings: the far stand-ins, coloured by their instances (custom data 0-2), with lit windows at night (3). */
UMaterial* BuildFarBuildingMaterial()
{
	UMaterial* M = BeginMaterial(OceanBuildings::FarMaterialName());
	FGraph G(M);
	TArray<UMaterialExpression*> Data;
	for (int32 i = 0; i < 4; ++i)
	{
		auto* D = G.Add<UMaterialExpressionPerInstanceCustomData>();
		D->DataIndex = i;
		D->ConstDefaultValue = i < 3 ? 0.6f : 0.f;
		Data.Add(D);
	}
	auto* Frost = (GWeather && GWeather->GetParameterId(TEXT("Frost")).IsValid()) ? G.Weather(TEXT("Frost")) : G.Scalar(TEXT("Frost"), 0.f);
	UMaterialExpressionCustom* C = G.Custom(TEXT("Far buildings"), TEXT(R"(
float3 n = normalize(N);
float3 c = float3(Cr, Cg, Cb);
float vert = 1.0 - abs(n.z);
// Walls darker at their foot, roofs a touch lighter on top.
c *= lerp(1.0, 0.85, vert * 0.3);
c = lerp(c, float3(0.74, 0.77, 0.82), saturate(Frost) * saturate(n.z * 2.0 - 0.6) * 0.8);
Emissive = float3(1.0, 0.6, 0.26) * Win * Night * vert * 0.5;
return c;
)"), CMOT_Float3, {
		{ TEXT("Cr"), Data[0], 0 },
		{ TEXT("Cg"), Data[1], 0 },
		{ TEXT("Cb"), Data[2], 0 },
		{ TEXT("Win"), Data[3], 0 },
		{ TEXT("N"), G.Add<UMaterialExpressionVertexNormalWS>(), 0 },
		{ TEXT("Night"), G.Scalar(TEXT("Night"), 0.f), 0 },
		{ TEXT("Frost"), Frost, 0 },
	}, { { TEXT("Emissive"), CMOT_Float3 } });
	G.Data()->BaseColor.Connect(0, C);
	G.Data()->EmissiveColor.Connect(1, C);
	G.Data()->Roughness.Connect(0, G.Scalar(TEXT("Roughness"), 0.9f));
	FinishMaterial(M, true);
	return M;
}

bool BuildSettlements(const FString& Only)
{
	if (!GWeather)
	{
		GWeather = LoadAsset<UMaterialParameterCollection>(*(FString(MaterialDir) / TEXT("MPC_OW_Weather.MPC_OW_Weather")));
	}
	const double T0 = FPlatformTime::Seconds();
	const TArray<OceanBuildings::FMeshDef>& Cat = OceanBuildings::Catalogue();
	auto OptionsFor = [](OceanBuildings::EKind K)
	{
		FMeshOptions O;
		if (K == OceanBuildings::EKind::LaneCobble || K == OceanBuildings::EKind::LaneDirt || K == OceanBuildings::EKind::Plaza)
		{
			O.DistanceFieldScale = 0.f; // (flat paving: nothing for the distance fields)
		}
		return O;
	};
	if (!Only.IsEmpty())
	{
		// Only the meshes whose names go on like one of these after SM_OW_Bld_, in the materials there are.
		TArray<FString> Names;
		Only.ParseIntoArray(Names, TEXT("+"));
		UMaterial* Has = LoadAsset<UMaterial>(*(FString(MaterialDir) / TEXT("M_OW_Buildings.M_OW_Buildings")));
		int32 Built = 0;
		for (int32 i = 0; i < Cat.Num() && Has; ++i)
		{
			if (Names.ContainsByPredicate([&](const FString& N) { return Cat[i].Name.StartsWith(TEXT("SM_OW_Bld_") + N); }))
			{
				MakeMesh(Cat[i].Name, OceanBuildings::Build(i), { Has }, OptionsFor(Cat[i].Kind));
				++Built;
			}
		}
		UE_LOG(LogOceanWorldBuild, Display, TEXT("Settlements: %d of %d building meshes (%s) built in %.1fs"), Built, Cat.Num(), *Only, FPlatformTime::Seconds() - T0);
		return Built > 0;
	}
	UMaterial* M = BuildBuildingMaterial();
	UMaterial* Far = BuildFarBuildingMaterial();
	int32 Tris = 0;
	for (int32 i = 0; i < Cat.Num(); ++i)
	{
		const FProcModel Model = OceanBuildings::Build(i);
		Tris += Model.NumTriangles();
		MakeMesh(Cat[i].Name, Model, { M }, OptionsFor(Cat[i].Kind));
	}
	FMeshOptions FarOpt;
	FarOpt.bNanite = false; // (a dozen triangles each; and the instances' colours are their custom data)
	FarOpt.DistanceFieldScale = 0.f;
	for (int32 s = 0; s < OceanBuildings::NumFarShapes; ++s)
	{
		MakeMesh(OceanBuildings::FarMeshName(s), OceanBuildings::BuildFar(s), { Far }, FarOpt);
	}
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	for (UMaterial* Mat : { M, Far })
	{
		if (const FMaterialResource* Res = Mat->GetMaterialResource(GMaxRHIShaderPlatform))
		{
			for (const FString& Err : Res->GetCompileErrors())
			{
				UE_LOG(LogOceanWorldBuild, Error, TEXT("%s: %s"), *Mat->GetName(), *Err);
			}
		}
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Settlements: %d building meshes (%d triangles in all) and %d far shapes built in %.1fs"), Cat.Num(), Tris,
		OceanBuildings::NumFarShapes, FPlatformTime::Seconds() - T0);
	return true;
}

// ---------------------------------------------------------------------------------------------------------
// The pirate
// ---------------------------------------------------------------------------------------------------------

namespace
{
const TCHAR* PiratePackage = TEXT("/Game/OceanWorld/Characters/SKM_OW_Pirate");

/**
 * Fine relief for what a pirate surface is made of (ProcPirate's surface classes), drawn on the pre-skinned position so
 * it stays on the cloth as he moves; it fades out where it would be smaller than a pixel.
 */
const TCHAR* PirateDetailHLSL = TEXT(R"(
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
)");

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
	UMaterialExpressionCustom* C = G.Custom(TEXT("PirateSurface"), FString(PirateDetailHLSL) + TEXT(R"(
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

// ---------------------------------------------------------------------------------------------------------
// The pirate made in Blender (SourceArt/Pirate): textures, material, skeletal mesh and the coat's cloth
// ---------------------------------------------------------------------------------------------------------

namespace
{
const TCHAR* BlenderPiratePackage = TEXT("/Game/OceanWorld/Characters/SKM_OW_PirateBlender");
const TCHAR* BlenderPirateTextures = TEXT("/Game/OceanWorld/Characters/Textures");
/** How far (cm) the hem of the coat may swing from where the skeleton puts it. */
constexpr float CoatMaxDistanceCm = 32.f;

/** One section of one LOD written by SourceArt/Pirate/Scripts/export_unreal.py. */
struct FBlenderSection
{
	FString Name;
	TArray<FVector3f> Positions;
	TArray<int32> Bones;      // 4 per vertex, reference skeleton indices (INDEX_NONE: unused)
	TArray<float> Weights;    // 4 per vertex
	TArray<float> MaxDistance; // 0..1, the coat's simulation mesh only
	TArray<int32> Triangles;  // vertex indices
	TArray<FVector3f> Normals; // per triangle corner
	TArray<FVector2f> UVs;    // per triangle corner
	/** Morph targets (stage5_looks.py's shape keys), one per name in FBlenderLod::MorphNames: the vertices each moves. */
	struct FMorph
	{
		TArray<int32> Vertices;
		TArray<FVector3f> Positions; // cm
		TArray<FVector3f> Normals;
	};
	TArray<FMorph> Morphs;

	int32 NumTriangles() const { return Triangles.Num() / 3; }
};

struct FBlenderLod
{
	TArray<FBlenderSection> Sections;
	TArray<FName> MorphNames;
	const FBlenderSection* Find(const TCHAR* Name) const
	{
		return Sections.FindByPredicate([Name](const FBlenderSection& S) { return S.Name == Name; });
	}
};

template <typename T>
bool ReadBinary(const TArray<uint8>& Data, int64& Cursor, TArray<T>& Out, int64 Count)
{
	const int64 Bytes = Count * int64(sizeof(T));
	if (Count < 0 || Cursor + Bytes > Data.Num())
	{
		return false;
	}
	Out.SetNumUninitialized(Count);
	FMemory::Memcpy(Out.GetData(), Data.GetData() + Cursor, Bytes);
	Cursor += Bytes;
	return true;
}

bool LoadBlenderPirate(const FString& Dir, const FReferenceSkeleton& Ref, TArray<FBlenderLod>& Lods)
{
	FString Text;
	TSharedPtr<FJsonObject> Meta;
	if (!FFileHelper::LoadFileToString(Text, *(Dir / TEXT("Pirate.json"))) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Meta) || !Meta)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Blender pirate: can't read %s"), *(Dir / TEXT("Pirate.json")));
		return false;
	}
	TArray<int32> BoneMap;
	for (const TSharedPtr<FJsonValue>& B : Meta->GetArrayField(TEXT("bones")))
	{
		BoneMap.Add(Ref.FindBoneIndex(FName(*B->AsString())));
	}
	// (older exports have no morph targets)
	TArray<FName> MorphNames;
	const TArray<TSharedPtr<FJsonValue>>* Morphs = nullptr;
	if (Meta->TryGetArrayField(TEXT("morphs"), Morphs))
	{
		for (const TSharedPtr<FJsonValue>& M : *Morphs)
		{
			MorphNames.Add(FName(*M->AsString()));
		}
	}
	for (const TSharedPtr<FJsonValue>& LodValue : Meta->GetArrayField(TEXT("lods")))
	{
		const TSharedPtr<FJsonObject>& LodObj = LodValue->AsObject();
		const FString File = Dir / LodObj->GetStringField(TEXT("file"));
		TArray<uint8> Data;
		if (!FFileHelper::LoadFileToArray(Data, *File))
		{
			UE_LOG(LogOceanWorldBuild, Error, TEXT("Blender pirate: can't read %s"), *File);
			return false;
		}
		int64 Cursor = 0;
		FBlenderLod& Lod = Lods.AddDefaulted_GetRef();
		Lod.MorphNames = MorphNames;
		for (const TSharedPtr<FJsonValue>& SectionValue : LodObj->GetArrayField(TEXT("sections")))
		{
			FBlenderSection& S = Lod.Sections.AddDefaulted_GetRef();
			S.Name = SectionValue->AsObject()->GetStringField(TEXT("name"));
			TArray<int32> Header;
			TArray<FVector3f> Normals;
			bool bOk = ReadBinary(Data, Cursor, Header, 2);
			const int32 NV = bOk ? Header[0] : 0;
			const int32 NT = bOk ? Header[1] : 0;
			bOk = bOk && ReadBinary(Data, Cursor, S.Positions, NV) && ReadBinary(Data, Cursor, S.Bones, NV * 4) && ReadBinary(Data, Cursor, S.Weights, NV * 4)
				&& ReadBinary(Data, Cursor, S.MaxDistance, NV) && ReadBinary(Data, Cursor, S.Triangles, int64(NT) * 3)
				&& ReadBinary(Data, Cursor, S.Normals, int64(NT) * 3) && ReadBinary(Data, Cursor, S.UVs, int64(NT) * 3);
			for (int32 m = 0; bOk && m < MorphNames.Num(); ++m)
			{
				FBlenderSection::FMorph& Morph = S.Morphs.AddDefaulted_GetRef();
				TArray<int32> Count;
				bOk = ReadBinary(Data, Cursor, Count, 1) && ReadBinary(Data, Cursor, Morph.Vertices, Count[0]) && ReadBinary(Data, Cursor, Morph.Positions, Count[0])
					&& ReadBinary(Data, Cursor, Morph.Normals, Count[0]);
			}
			if (!bOk)
			{
				UE_LOG(LogOceanWorldBuild, Error, TEXT("Blender pirate: %s ends early in section %s"), *File, *S.Name);
				return false;
			}
			for (int32& Bone : S.Bones)
			{
				Bone = BoneMap.IsValidIndex(Bone) ? BoneMap[Bone] : INDEX_NONE;
			}
			for (FVector3f& N : S.Normals)
			{
				N = N.GetSafeNormal();
			}
		}
	}
	return Lods.Num() > 0;
}

/** Imports a PNG from SourceArt as a texture (over the existing one, so references stay valid). */
UTexture2D* ImportPirateTexture(const FString& File, const TCHAR* Name, TextureCompressionSettings Compression, bool bSRGB, bool bFlipGreen, TextureGroup Group)
{
	FImage Image;
	if (!FImageUtils::LoadImage(*File, Image))
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Blender pirate: can't read texture %s"), *File);
		return nullptr;
	}
	if (Image.Format != ERawImageFormat::BGRA8)
	{
		Image.ChangeFormat(ERawImageFormat::BGRA8, Image.GammaSpace);
	}
	UTexture2D* Tex = CreateOrLoad<UTexture2D>(FString(BlenderPirateTextures) / Name);
	Tex->PreEditChange(nullptr);
	Tex->Source.Init(Image.SizeX, Image.SizeY, 1, 1, TSF_BGRA8, Image.RawData.GetData());
	Tex->SRGB = bSRGB;
	Tex->CompressionSettings = Compression;
	Tex->bFlipGreenChannel = bFlipGreen;
	Tex->LODGroup = Group;
	Tex->MipGenSettings = TMGS_FromTextureGroup;
	Tex->PostEditChange();
	SaveAsset(Tex);
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Texture %s %dx%d"), Name, Image.SizeX, Image.SizeY);
	return Tex;
}

/**
 * Creases in the pirate's clothes, in cm of depth on the pre-skinned position (he faces +Y, his left is +X). How far
 * each joint is bent, and where its pattern has got to, come from UPirateCreaseComponent (all zero without it, which
 * leaves the resting creases). A joint's creases fan out from the side it bends towards.
 */
const TCHAR* PirateCreaseHLSL = TEXT(R"(
struct FPirateCrease
{
	FPirateDetail D;
	float4 Arms, Legs, Trunk, ArmPhase, LegPhase, TrunkPhase;

	/** A crease (1 at its bottom) at every multiple of pi, rounded hills between. */
	float Valley(float x)
	{
		float s = sin(x);
		return pow(max(1.0 - sqrt(s * s + 0.03), 0.0), 2.4);
	}
	float3 Drift(float Phase)
	{
		return float3(0.9, 1.7, -1.3) * Phase;
	}
	/** Joint at C on a limb along A with radius R, bending towards I; the creases reach L along the limb. */
	float Fan(float3 p, float3 C, float3 A, float3 I, float R, float L, float Amount, float Phase)
	{
		float3 d = p - C;
		float t = dot(d, A);
		float3 r = d - A * t;
		float Reach = max(R - dot(r, I), 0.0);
		float m = Amount * exp(-t * t / (L * L)) * exp(-Reach * Reach / (2.4 * R * R)) * smoothstep(R * 2.1, R * 1.3, length(r));
		float n = D.Noise(p * 0.21 + Drift(Phase)) - 0.5;
		float n2 = D.Noise(p * 0.55 - Drift(Phase)) - 0.5;
		float Fade = smoothstep(0.22, 0.7, D.Noise(p * 0.12 + Drift(Phase) * 0.6 + 11.0)); // creases peter out along their length
		float x = atan2(t, Reach + 3.0) * 3.9 + n * 2.3 + n2 * 0.6 + Phase * 0.9;
		return Valley(x) * m * Fade * 0.285 * min(Reach + 3.0, 8.0);
	}
	float Depth(float3 P)
	{
		bool L = P.x >= 0.0;
		float3 q = float3(abs(P.x), P.y, P.z);
		float Other = L ? 0.0 : 3.7; // his two sides crease differently
		float Elbow = L ? Arms.x : Arms.y, Shoulder = L ? Arms.z : Arms.w;
		float Hip = L ? Legs.x : Legs.y, Knee = L ? Legs.z : Legs.w;
		float pe = (L ? ArmPhase.x : ArmPhase.y) + Other, ps = (L ? ArmPhase.z : ArmPhase.w) + Other;
		float ph = (L ? LegPhase.x : LegPhase.y) + Other, pk = (L ? LegPhase.z : LegPhase.w) + Other;
		float h = 0.0;

		// Sleeves: the crook of the elbow, under the arm when it hangs, over the shoulder when it is raised, and rings.
		float3 Sh = float3(19.0, -2.6, 143.6);
		h += Fan(q, float3(35.0, -1.9, 120.9), float3(0.554, 0.355, -0.752), float3(-0.161, 0.932, 0.325), 6.5, 13.0, 0.3 + 0.9 * Elbow, pe);
		h += Fan(q, Sh, float3(0.995, 0.0, 0.1), float3(0.1, 0.0, -0.995), 9.0, 15.0, 0.25 + 0.8 * saturate(-Shoulder), ps);
		h += Fan(q, Sh, float3(0.954, 0.0, 0.3), float3(-0.3, 0.0, 0.954), 6.5, 11.0, 0.9 * saturate(Shoulder), ps + 5.0);
		float3 U = float3(0.576, 0.025, -0.817);
		float t = dot(q - Sh, U);
		float3 r = q - Sh - U * t;
		float Sleeve = smoothstep(11.0, 8.0, length(r)) * smoothstep(5.0, 10.0, t) * smoothstep(30.0, 24.0, t);
		float Fade = smoothstep(0.3, 0.75, D.Noise(q * 0.14 + Drift(ps) * 0.6 + 5.0));
		h += Valley(t * 0.5 + q.y * 0.16 + (D.Noise(q * 0.15 + Drift(ps)) - 0.5) * 2.6) * Sleeve * Fade * 0.95 * (0.4 + 0.6 * saturate(Elbow + abs(Shoulder)));

		// Waist: across the belly, pulled into diagonals as he twists, deeper on the side he bends towards.
		float Front = clamp(P.y / 9.0, -1.0, 1.0);
		float Waist = exp(-(P.z - 106.0) * (P.z - 106.0) / 130.0) * smoothstep(27.0, 22.0, q.x);
		float s = P.z + Trunk.x * 0.5 * P.x * Front;
		Fade = smoothstep(0.25, 0.7, D.Noise(P * float3(0.09, 0.09, 0.14) + Drift(TrunkPhase.x) * 0.6 + 3.0));
		h += Valley(s * 0.46 + (D.Noise(P * float3(0.08, 0.08, 0.1) + Drift(TrunkPhase.x)) - 0.5) * 3.2 + TrunkPhase.x) * Waist * Fade * 1.1
			* (0.4 + 0.65 * abs(Trunk.x) + 0.8 * saturate(Trunk.y * Front));

		// Trousers: the front of the hips and the backs of the knees.
		h += Fan(q, float3(10.0, 3.0, 90.0), float3(0.0, 0.0, -1.0), float3(0.0, 1.0, 0.0), 9.0, 12.0, (0.25 + 0.9 * Hip) * smoothstep(1.0, 6.0, q.x), ph);
		h += Fan(q, float3(12.2, 2.0, 57.0), float3(0.0, 0.0, -1.0), float3(0.0, -1.0, 0.0), 8.0, 12.0, 0.35 + 0.9 * Knee, pk);

		// A loose rumple everywhere, livelier as he runs.
		float3 w = Drift(TrunkPhase.y);
		Fade = smoothstep(0.42, 0.8, D.Noise(P * 0.075 + w * 0.6)) * lerp(1.0, 0.3, smoothstep(93.0, 72.0, P.z));
		h += Valley((P.z + 0.5 * q.x + 0.3 * P.y) * 0.34 + (D.Noise(P * 0.1 + w) - 0.5) * 3.5) * Fade * (0.45 + 0.65 * Trunk.z);
		return h / (1.0 + 0.5 * h); // where several meet, not a pit
	}
	/** The hanging folds of the coat's skirt. */
	float Skirt(float3 P)
	{
		float Around = atan2(P.x, -P.y - 2.0) * 20.0; // cm from the middle of the back (it is open in front)
		float3 w = Drift(TrunkPhase.y);
		float x = Around * 0.5 + (D.Noise(P * float3(0.06, 0.06, 0.022) + w) - 0.5) * 3.5;
		float Fade = smoothstep(0.2, 0.65, D.Noise(P * float3(0.06, 0.06, 0.02) + w + 9.0));
		return Valley(x) * Fade * smoothstep(93.0, 72.0, P.z) * 1.3 * (0.5 + 0.5 * Trunk.z);
	}
};
)");

/**
 * The Blender pirate's material: the baked textures, plus the procedural fine relief of M_OW_Pirate (what the surface is made
 * of is in the mask's blue) and, on cloth, creases that follow his joints.
 */
UMaterial* BuildBlenderPirateMaterial(UTexture2D* BaseColor, UTexture2D* NormalMap, UTexture2D* Mask)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_PirateBlender"));
	FGraph G(M);
	auto* UV = G.Add<UMaterialExpressionTextureCoordinate>(-1700);
	auto TexParam = [&G, UV](const TCHAR* Name, UTexture2D* Tex)
	{
		auto* T = G.Add<UMaterialExpressionTextureSampleParameter2D>(-1400);
		T->ParameterName = Name;
		T->Texture = Tex;
		T->AutoSetSampleType();
		T->Coordinates.Connect(0, UV);
		return T;
	};
	auto* BC = TexParam(TEXT("BaseColorTex"), BaseColor);
	// The same colour two mip levels softer: a woman's skin is taken from it, so the man's painted wrinkles fade.
	auto* BCSoft = TexParam(TEXT("BaseColorSoftTex"), BaseColor);
	BCSoft->MipValueMode = TMVM_MipBias;
	BCSoft->ConstMipValue = 2;
	auto* NM = TexParam(TEXT("NormalTex"), NormalMap);
	auto* MK = TexParam(TEXT("MaskTex"), Mask);
	auto* ToWorld = G.Add<UMaterialExpressionTransform>(-1000);
	ToWorld->Input.Connect(0, NM);
	ToWorld->TransformSourceType = TRANSFORMSOURCE_Tangent;
	ToWorld->TransformType = TRANSFORM_World;
	auto* PreSkinned = G.Add<UMaterialExpressionPreSkinnedPosition>(-1700);
	auto* Interp = G.Add<UMaterialExpressionVertexInterpolator>(-1500);
	Interp->Input.Connect(0, PreSkinned);
	// The look chosen on the Character page: plain parameters, set on the mesh's own instances (UPirateLookComponent;
	// custom primitive data only has 36 floats and the creases use most of them).
	auto LookParam = [&G](const TCHAR* Name, FLinearColor Default)
	{
		auto* V = G.Add<UMaterialExpressionVectorParameter>(-1700);
		V->ParameterName = Name;
		V->DefaultValue = Default;
		return V;
	};
	auto Data = [&G](const TCHAR* Name, uint8 Index, FLinearColor Default = FLinearColor(0.f, 0.f, 0.f, 0.f))
	{
		auto* V = G.Add<UMaterialExpressionVectorParameter>(-1700);
		V->ParameterName = Name;
		V->DefaultValue = Default;
		V->bUseCustomPrimitiveData = true;
		V->PrimitiveDataIndex = Index;
		return V;
	};
	constexpr int32 RGBA = 5; // a vector parameter's four-channel output
	UMaterialExpressionCustom* C = G.Custom(TEXT("PirateBlenderSurface"), FString(PirateDetailHLSL) + PirateCreaseHLSL + TEXT(R"(
FPirateDetail Detail;
int c = (int)floor(saturate(Mask.b) * 16.0);
// The look chosen on the Character page (UPirateLookComponent): skin tone, hair and coat colour, stubble, a woman, and
// the colours of the shirt (and cravat), the trousers, the headscarf, knitted cap and sash, and the waistcoat.
float female = Skin.a;
bool skinlike = c == 1 || c == 11;
float3 col = BC;
if (skinlike)
{
	if (c == 1)
	{
		col = lerp(col, BCSoft, 0.85 * female); // (smooth skin: the painted wrinkles are his)
	}
	col *= Skin.rgb;
	// Stubble where the beard grows (the mask's alpha), darkest under a full beard, dotted when short.
	float stub = Mask.a * (0.55 * saturate(Hair.a * 4.0) + 0.35 * Hair.a);
	float dots = 0.5 + Detail.Noise(P * 9.0);
	col = lerp(col, float3(0.010, 0.006, 0.0045) * lerp(float3(1, 1, 1), Hair.rgb, HairOn), saturate(stub * dots));
	if (c == 11)
	{
		col = lerp(col, col * float3(1.4, 0.6, 0.65), female * 0.75);
	}
}
else if (c == 6)
{
	col *= lerp(float3(1, 1, 1), Hair.rgb, HairOn);
}
else if (c >= 12 && c <= 15)
{
	// Cloth the Character page dyes (stage5_looks.py's kinds): 12 the trousers, 13 the shirt and the cravat, 14 the
	// headscarf, the knitted cap and the sash, 15 the waistcoat. rgb: the colour (linear), a: how much of it (0: as it
	// was made). It keeps its own light and shade.
	float4 Dye = c == 12 ? Trousers : (c == 13 ? Shirt : (c == 14 ? Scarf : Waistcoat));
	float lum = dot(col, float3(0.2126, 0.7152, 0.0722));
	float made = c == 12 ? 0.036 : (c == 13 ? 0.149 : 0.25); // (the cloth's own brightness, as baked)
	float3 dyed = Dye.rgb * (lum / made);
	if (c == 14)
	{
		dyed = lerp(dyed, float3(0.78, 0.75, 0.68) * (lum / made), saturate(Mask.a)); // (the headscarf's white spots)
	}
	if (c == 15)
	{
		dyed = lerp(dyed, float3(0.62, 0.42, 0.13) * (lum / made) * 1.6, saturate(Mask.a)); // (the brocade's gold flowers)
	}
	col = lerp(col, dyed, Dye.a);
	c = c == 15 ? 7 : 3; // (satin or cotton, for its relief and creases)
}
else if (c == 2 && Coat.a > 0.0)
{
	// Only the red cloth takes the coat's colour (not the navy cuffs), keeping its light and shade.
	float sat = (col.r - max(col.g, col.b)) / max(col.r, 1e-4);
	float lum = dot(col, float3(0.2126, 0.7152, 0.0722));
	col = lerp(col, Coat.rgb * (lum / 0.0463), saturate((sat - 0.6) / 0.2) * Coat.a);
}
float3 dpdx = ddx(WP);
float3 dpdy = ddy(WP);
float px = max(length(dpdx), length(dpdy));
float h = Detail.Height(c, P, px) * (skinlike ? 1.0 - 0.85 * female : 1.0);
float3 n = normalize(skinlike ? lerp(N, VN, 0.85 * female) : N);
float3 r1 = cross(dpdy, n);
float3 r2 = cross(n, dpdx);
float det = dot(dpdx, r1);
float3 g = sign(det) * (ddx(h) * r1 + ddy(h) * r2);
// Creases: on wool, cotton, braid and the lining, and a little on the boots. Their slope is weighted rather than their
// depth, so nothing jumps where cloth meets something else.
float wool = c == 2 ? 1.0 : 0.0;
float cloth = c == 2 ? 1.0 : c == 3 ? 0.9 : c == 9 ? 0.6 : c == 7 ? 0.6 : (c == 4 && P.z < 60.0) ? 0.35 : 0.0;
cloth *= Creases * saturate(1.7 - 0.7 * px);
FPirateCrease Crease;
Crease.Arms = Data0;
Crease.Legs = Data1;
Crease.Trunk = Data2;
Crease.ArmPhase = Data3;
Crease.LegPhase = Data4;
Crease.TrunkPhase = Data5;
float folds = Crease.Depth(P);
float hang = Crease.Skirt(P);
float3 cg = ddx(folds) * r1 + ddy(folds) * r2 + wool * (ddx(hang) * r1 + ddy(hang) * r2);
Normal = normalize(abs(det) * n - g * Strength + sign(det) * cloth * cg);
Roughness = saturate(Mask.r);
Metallic = Mask.g > 0.5 ? 1.0 : 0.0;
// Wet (UPirateWetComponent). The sea soaks him up to where it reached: seven bands up his body, 28 cm each by the height
// on him as he was made (WetLow, WetHigh.xyz). The rain (how much has soaked in: WetHigh.w) wets first what faces the
// sky and the top of him, the hat and the shoulders, then the rest, in blotches.
float wb = clamp(P.z / 28.0 - 0.5, 0.0, 5.999);
float wf = frac(wb);
int wi = (int)floor(wb);
float bands[7] = { WetLow.x, WetLow.y, WetLow.z, WetLow.w, WetHigh.x, WetHigh.y, WetHigh.z };
float dip = lerp(bands[wi], bands[wi + 1], wf);
float expo = saturate(0.6 * saturate(VN.z * 0.5 + 0.5) + 0.5 * saturate((P.z - 40.0) / 140.0) - 0.05);
float rainWet = saturate((WetHigh.w + (Detail.Noise(P * 0.09) - 0.5) * 0.3 - (1.0 - expo) * 0.85) * 3.0);
float wet = saturate(max(dip, rainWet));
// Cloth darkens most (water fills the gaps between its threads) and turns a little glossy; leather darkens and shines;
// skin and hair shine; metal only gets glossier.
float porous = c == 2 ? 1.0 : c == 3 ? 0.9 : c == 5 ? 1.0 : c == 7 ? 0.6 : c == 9 ? 0.8 : c == 4 ? 0.55 : c == 6 ? 0.7 : c == 10 ? 0.5 : skinlike ? 0.12 : 0.0;
float gloss = Metallic > 0.5 ? 0.12 : c == 4 ? 0.22 : skinlike ? 0.3 : c == 6 ? 0.3 : 0.42;
col *= lerp(1.0, 0.42, wet * porous);
col = lerp(col, col * col / max(dot(col, float3(0.3333, 0.3333, 0.3333)), 1e-4), 0.25 * wet * porous); // (richer colours)
Roughness = lerp(Roughness, min(Roughness, gloss), wet);
return col * (1.0 - 0.6 * cloth * saturate((folds + wool * hang) * 1.5));
)"), CMOT_Float3, {
		{ TEXT("BC"), BC, 0 },
		{ TEXT("BCSoft"), BCSoft, 0 },
		{ TEXT("Mask"), MK, RGBA },
		{ TEXT("N"), ToWorld, 0 },
		{ TEXT("VN"), G.Add<UMaterialExpressionVertexNormalWS>(-1700), 0 },
		{ TEXT("Skin"), LookParam(TEXT("LookSkin"), FLinearColor(1.f, 1.f, 1.f, 0.f)), RGBA },
		{ TEXT("Hair"), LookParam(TEXT("LookHair"), FLinearColor(1.f, 1.f, 1.f, 1.f)), RGBA },
		{ TEXT("Coat"), LookParam(TEXT("LookCoat"), FLinearColor(0.f, 0.f, 0.f, 0.f)), RGBA },
		{ TEXT("Shirt"), LookParam(TEXT("LookShirt"), FLinearColor(1.f, 1.f, 1.f, 0.f)), RGBA },
		{ TEXT("Trousers"), LookParam(TEXT("LookTrousers"), FLinearColor(1.f, 1.f, 1.f, 0.f)), RGBA },
		{ TEXT("Scarf"), LookParam(TEXT("LookScarf"), FLinearColor(0.45f, 0.02f, 0.02f, 1.f)), RGBA },
		{ TEXT("Waistcoat"), LookParam(TEXT("LookWaistcoat"), FLinearColor(0.20f, 0.02f, 0.03f, 1.f)), RGBA },
		{ TEXT("HairOn"), G.Scalar(TEXT("HairTint"), 1.f), 0 },
		{ TEXT("P"), Interp, 0 },
		{ TEXT("WP"), G.WorldPos(WPT_CameraRelative), 0 },
		{ TEXT("Strength"), G.Scalar(TEXT("DetailStrength"), 0.8f), 0 },
		{ TEXT("Creases"), G.Scalar(TEXT("CreaseStrength"), 1.f), 0 },
		{ TEXT("Data0"), Data(TEXT("CreaseArms"), 0), RGBA },
		{ TEXT("Data1"), Data(TEXT("CreaseLegs"), 4), RGBA },
		{ TEXT("Data2"), Data(TEXT("CreaseTrunk"), 8), RGBA },
		{ TEXT("Data3"), Data(TEXT("CreaseArmPhase"), 12), RGBA },
		{ TEXT("Data4"), Data(TEXT("CreaseLegPhase"), 16), RGBA },
		{ TEXT("Data5"), Data(TEXT("CreaseTrunkPhase"), 20), RGBA },
		// (UPirateWetComponent: custom primitive data 28..35; dry without it.)
		{ TEXT("WetLow"), Data(TEXT("WetLow"), 28), RGBA },
		{ TEXT("WetHigh"), Data(TEXT("WetHigh"), 32), RGBA },
	}, { { TEXT("Roughness"), CMOT_Float1 }, { TEXT("Metallic"), CMOT_Float1 }, { TEXT("Normal"), CMOT_Float3 } });
	G.Data()->BaseColor.Connect(0, C);
	G.Data()->Roughness.Connect(1, C);
	G.Data()->Metallic.Connect(2, C);
	G.Data()->Normal.Connect(3, C);
	M->bTangentSpaceNormal = false;
	bool bNeedsRecompile = false;
	UMaterialEditingLibrary::SetMaterialUsage(M, MATUSAGE_SkeletalMesh, bNeedsRecompile);
	UMaterialEditingLibrary::SetMaterialUsage(M, MATUSAGE_Clothing, bNeedsRecompile);
	UMaterialEditingLibrary::SetMaterialUsage(M, MATUSAGE_MorphTargets, bNeedsRecompile); // (the Character page's shapes)
	FinishMaterial(M, false);
	return M;
}

/**
 * The pirate's beard, hair and eyebrows, made of separate hairs (SourceArt/Pirate/Scripts/stage4_hair.py). Each hair is a
 * ribbon: its normal is the direction the hair runs, UV.x is the side (0 or 1) plus a random number of its own, UV.y runs
 * from the root (0) to the tip (1), plus 2 on hair that is combed tight and hardly swings. The ribbons turn to face the camera and never get thinner than a pixel or so, which is what
 * makes them read as hairs at any distance. UPirateCreaseComponent swings them (custom primitive data 24..26, cm).
 */
UMaterial* BuildPirateBeardMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_PirateBeard"));
	M->SetShadingModel(MSM_Hair);
	M->TwoSided = true;
	M->bTangentSpaceNormal = false; // (hair shading takes the direction of the hair)
	FGraph G(M);
	auto* UV = G.Add<UMaterialExpressionTextureCoordinate>(-1700);
	auto* Along = G.Add<UMaterialExpressionVertexNormalWS>(-1700);

	auto* Sway = G.Add<UMaterialExpressionVectorParameter>(-1700);
	Sway->ParameterName = TEXT("BeardSway");
	Sway->DefaultValue = FLinearColor(0.f, 0.f, 0.f, 0.f);
	Sway->bUseCustomPrimitiveData = true;
	Sway->PrimitiveDataIndex = 24;
	UMaterialExpressionCustom* Ribbon = G.Custom(TEXT("Hair ribbon"), TEXT(R"(
float side = UV.x >= 1.0 ? 1.0 : -1.0;
bool tight = UV.y > 1.5;
float t = tight ? UV.y - 2.0 : UV.y;
// Half a pixel, in cm, at this distance (capped, so a shadow or a far view can't blow the hairs up).
float px = length(WP) / max(ResolvedView.ViewToClip[0][0] * ResolvedView.ViewSizeAndInvSize.x * 0.5, 1.0);
float w = Width * (1.0 - 0.8 * t * t);
w = max(w, min(0.55 * px * (1.0 - 0.5 * t), 0.14));
float3 s = cross(normalize(T), -normalize(WP)); // (across the hair and the line of sight)
s /= max(length(s), 0.05);
return s * side * w * 0.9 + Sway * t * t * (tight ? 0.06 : 1.0);
)"), CMOT_Float3, {
		{ TEXT("UV"), UV, 0 },
		{ TEXT("T"), Along, 0 },
		{ TEXT("WP"), G.WorldPos(WPT_CameraRelativeNoOffsets), 0 },
		{ TEXT("Width"), G.Scalar(TEXT("HairHalfWidth"), 0.034f), 0 },
		{ TEXT("Sway"), Sway, 0 },
	});
	G.Data()->WorldPositionOffset.Connect(0, Ribbon);

	// Which hair it is, worked out at the vertices (both edges of a ribbon have the same number).
	UMaterialExpressionCustom* Hair = G.Custom(TEXT("Hair number"), TEXT("return float2(frac(UV.x) / 0.98, UV.y > 1.5 ? UV.y - 2.0 : UV.y);"), CMOT_Float2, { { TEXT("UV"), UV, 0 } });
	auto* Interp = G.Add<UMaterialExpressionVertexInterpolator>(-900);
	Interp->Input.Connect(0, Hair);
	// The colour chosen on the Character page (UPirateLookComponent): a tint of the brown, and the share of grey hairs.
	auto LookData = [&G](const TCHAR* Name, FLinearColor Default)
	{
		auto* V = G.Add<UMaterialExpressionVectorParameter>(-1700);
		V->ParameterName = Name;
		V->DefaultValue = Default;
		return V;
	};
	// Wet (UPirateWetComponent, custom primitive data 32..35): the face's band of the sea's soaking, and the rain.
	auto* Wet = G.Add<UMaterialExpressionVectorParameter>(-1700);
	Wet->ParameterName = TEXT("WetHigh");
	Wet->DefaultValue = FLinearColor(0.f, 0.f, 0.f, 0.f);
	Wet->bUseCustomPrimitiveData = true;
	Wet->PrimitiveDataIndex = 32;
	UMaterialExpressionCustom* Colour = G.Custom(TEXT("Hair colour"), TEXT(R"(
float seed = H.x;
float t = saturate(H.y);
float3 brown = float3(0.052, 0.030, 0.019) * Tint.rgb * (0.35 + 1.6 * frac(seed * 7.31));
float3 grey = float3(0.40, 0.375, 0.34) * (0.5 + 0.7 * frac(seed * 13.7));
// Wet hair clumps darker and glossier.
float wet = saturate(max(W.w * 1.3 - 0.15, lerp(W.y, W.z, 0.2)));
Gloss = lerp(Rough, 0.27, wet);
return (frac(seed * 3.17 + 0.41) < Extra.r ? grey : brown) * (0.25 + 0.75 * saturate(t / 0.4) + 0.5 * t * t) * (1.0 - 0.5 * wet);
)"), CMOT_Float3, { { TEXT("H"), Interp, 0 }, { TEXT("Tint"), LookData(TEXT("LookHair"), FLinearColor(1.f, 1.f, 1.f, 1.f)), 5 },
		{ TEXT("Extra"), LookData(TEXT("LookExtra"), FLinearColor(0.14f, 0.f, 0.f, 0.f)), 5 },
		{ TEXT("W"), Wet, 5 }, { TEXT("Rough"), G.Scalar(TEXT("Roughness"), 0.42f), 0 } }, { { TEXT("Gloss"), CMOT_Float1 } });
	G.Data()->BaseColor.Connect(0, Colour);
	G.Data()->Normal.Connect(0, Along);
	G.Data()->Roughness.Connect(1, Colour);
	G.Data()->Specular.Connect(0, G.Scalar(TEXT("Specular"), 0.4f));
	G.Data()->Metallic.Connect(0, G.Scalar(TEXT("Scatter"), 0.2f));      // what hair shading calls this input
	G.Data()->ClearCoat.Connect(0, G.Scalar(TEXT("Backlit"), 0.5f));     // and this one
	bool bNeedsRecompile = false;
	UMaterialEditingLibrary::SetMaterialUsage(M, MATUSAGE_SkeletalMesh, bNeedsRecompile);
	UMaterialEditingLibrary::SetMaterialUsage(M, MATUSAGE_MorphTargets, bNeedsRecompile);
	FinishMaterial(M, false);
	return M;
}

/** Puts one LOD's sections (not the simulation mesh) into a skeletal mesh description. */
void MakeBlenderDescription(const FBlenderLod& Lod, const FReferenceSkeleton& Ref, FMeshDescription& MD, FBox& Bounds)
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
	// Morph targets: position deltas per vertex, normal deltas per vertex instance (given, so hairs keep their own).
	for (const FName& Morph : Lod.MorphNames)
	{
		Attr.RegisterMorphTargetAttribute(Morph, true);
	}
	for (const FBlenderSection& S : Lod.Sections)
	{
		if (S.Name == TEXT("CoatSim"))
		{
			continue;
		}
		const FPolygonGroupID Group = MD.CreatePolygonGroup();
		Attr.GetPolygonGroupMaterialSlotNames()[Group] = FName(*S.Name);
		TArray<FVertexID> Verts;
		Verts.SetNum(S.Positions.Num());
		for (int32 v = 0; v < S.Positions.Num(); ++v)
		{
			const FVertexID V = MD.CreateVertex();
			Verts[v] = V;
			Positions[V] = S.Positions[v];
			Bounds += FVector(S.Positions[v]);
			TArray<UE::AnimationCore::FBoneWeight, TInlineAllocator<4>> Weights;
			for (int32 k = 0; k < 4; ++k)
			{
				const int32 Bone = S.Bones[v * 4 + k];
				if (Bone != INDEX_NONE && S.Weights[v * 4 + k] > 0.f)
				{
					Weights.Add(UE::AnimationCore::FBoneWeight(FBoneIndexType(Bone), S.Weights[v * 4 + k]));
				}
			}
			Skin.Set(V, MakeArrayView(Weights.GetData(), Weights.Num()));
		}
		for (int32 t = 0; t < S.NumTriangles(); ++t)
		{
			FVertexInstanceID Tri[3];
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 Corner = t * 3 + k;
				Tri[k] = MD.CreateVertexInstance(Verts[S.Triangles[Corner]]);
				Normals[Tri[k]] = S.Normals[Corner];
				UVs.Set(Tri[k], 0, S.UVs[Corner]);
				Colors[Tri[k]] = FVector4f(1.f, 1.f, 1.f, 1.f);
			}
			MD.CreateTriangle(Group, MakeArrayView(Tri, 3));
		}
		for (int32 m = 0; m < S.Morphs.Num() && m < Lod.MorphNames.Num(); ++m)
		{
			const FBlenderSection::FMorph& Morph = S.Morphs[m];
			TVertexAttributesRef<FVector3f> Delta = Attr.GetVertexMorphPositionDelta(Lod.MorphNames[m]);
			TVertexInstanceAttributesRef<FVector3f> NormalDelta = Attr.GetVertexInstanceMorphNormalDelta(Lod.MorphNames[m]);
			for (int32 i = 0; i < Morph.Vertices.Num(); ++i)
			{
				if (!Verts.IsValidIndex(Morph.Vertices[i]))
				{
					continue;
				}
				const FVertexID V = Verts[Morph.Vertices[i]];
				Delta[V] = Morph.Positions[i];
				for (const FVertexInstanceID VI : MD.GetVertexVertexInstanceIDs(V))
				{
					NormalDelta[VI] = Morph.Normals[i];
				}
			}
		}
	}
}

/** Opens a skeletal mesh asset for building: the existing one emptied (so references stay valid), or a new one. */
USkeletalMesh* OpenSkeletalMesh(const TCHAR* PackageName)
{
	const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
	UPackage* Package = CreatePackage(PackageName);
	Package->FullyLoad();
	USkeletalMesh* SKM = LoadObject<USkeletalMesh>(Package, *AssetName, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (SKM)
	{
		SKM->PreEditChange(nullptr);
		SKM->SetMeshClothingAssets(TArray<UClothingAssetBase*>());
		// The old cloth and its settings live inside the mesh: move them out, or new ones can't take their names.
		TArray<UObject*> Inner;
		GetObjectsWithOuter(SKM, Inner, EGetObjectsFlags::None);
		for (UObject* O : Inner)
		{
			if (O->IsA<UClothingAssetBase>() || O->IsA<UClothConfigBase>())
			{
				O->ClearFlags(RF_Public | RF_Standalone);
				O->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
			}
		}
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
	return SKM;
}

/**
 * The coat skirt's cloth: simulated on the coarse CoatSim mesh, drawn by the CoatSkirt section of every LOD. Points at
 * the waist follow the skeleton; towards the hem they may swing up to CoatMaxDistanceCm away. Legs collide through the
 * mannequin's physics asset. The wind comes from the level's wind source (AProceduralOceanWorld::CoatWind).
 */
bool AddCoatCloth(USkeletalMesh* SKM, const FBlenderSection& Sim, const FReferenceSkeleton& Ref, UPhysicsAsset* Physics)
{
	UClothingAssetCommon* Cloth = NewObject<UClothingAssetCommon>(SKM, TEXT("CoatCloth"), RF_Transactional);
	// (The id is only reachable by the engine's own cloth factory.)
	if (FStructProperty* Guid = FindFProperty<FStructProperty>(UClothingAssetBase::StaticClass(), TEXT("AssetGuid")))
	{
		*Guid->ContainerPtrToValuePtr<FGuid>(Cloth) = FGuid::NewGuid();
	}
	Cloth->PhysicsAsset = Physics;

	// Averaged vertex normals of the simulation mesh.
	TArray<FVector3f> Normals;
	Normals.SetNumZeroed(Sim.Positions.Num());
	for (int32 c = 0; c < Sim.Triangles.Num(); ++c)
	{
		Normals[Sim.Triangles[c]] += Sim.Normals[c];
	}
	const int32 NumLods = SKM->GetLODNum();
	int32 NumFixed = 0;
	for (int32 l = 0; l < NumLods; ++l)
	{
		// (Every cloth LOD can only be used by one mesh LOD, so each gets its own copy.)
		Cloth->AddNewLod();
		FClothLODDataCommon& Lod = Cloth->LodData.Last();
		FClothPhysicalMeshData& PM = Lod.PhysicalMeshData;
		PM.Reset(Sim.Positions.Num(), Sim.Triangles.Num());
		for (int32 v = 0; v < Sim.Positions.Num(); ++v)
		{
			PM.Vertices[v] = Sim.Positions[v];
			PM.Normals[v] = Normals[v].GetSafeNormal(UE_SMALL_NUMBER, FVector3f::UpVector);
			PM.VertexColors[v] = FColor::White;
			FClothVertBoneData& BoneData = PM.BoneData[v];
			for (int32 k = 0; k < 4; ++k)
			{
				const int32 Bone = Sim.Bones[v * 4 + k];
				const float W = Bone != INDEX_NONE ? Sim.Weights[v * 4 + k] : 0.f;
				if (W > 0.f)
				{
					BoneData.BoneIndices[k] = uint16(Cloth->UsedBoneNames.AddUnique(Ref.GetBoneName(Bone)));
					BoneData.BoneWeights[k] = W;
				}
			}
		}
		for (int32 c = 0; c < Sim.Triangles.Num(); ++c)
		{
			PM.Indices[c] = uint32(Sim.Triangles[c]);
		}
		PM.MaxBoneWeights = 4;
		PM.CalculateNumInfluences();
		PM.AddWeightMap(EWeightMapTargetCommon::MaxDistance).Initialize(PM.Vertices.Num());
		FPointWeightMap& Mask = Lod.PointWeightMaps.AddDefaulted_GetRef();
		Mask.Initialize(*PM.FindWeightMap(EWeightMapTargetCommon::MaxDistance), EWeightMapTargetCommon::MaxDistance);
		for (int32 v = 0; v < Sim.MaxDistance.Num(); ++v)
		{
			Mask.Values[v] = Sim.MaxDistance[v] < 0.004f ? 0.f : Sim.MaxDistance[v] * CoatMaxDistanceCm;
			NumFixed += l == 0 && Mask.Values[v] <= 0.f ? 1 : 0;
		}
	}
	Cloth->RefreshBoneMapping(SKM);
	SKM->AddClothingAsset(Cloth);

	if (UChaosClothConfig* Config = Cast<UChaosClothConfig>(Cloth->ClothConfigs.FindRef(UChaosClothConfig::StaticClass()->GetFName())))
	{
		// Heavy wool: hangs well, but a stiff breeze lifts it.
		Config->MassMode = EClothMassMode::Density;
		Config->Density = 0.35f;
		Config->EdgeStiffnessWeighted.Low = 0.9f;
		Config->BendingStiffnessWeighted.Low = 0.45f;
		Config->AreaStiffnessWeighted.Low = 0.8f;
		Config->Drag.Low = 0.14f;
		Config->Lift.Low = 0.07f;
		Config->DampingCoefficient = 0.03f;
		Config->CollisionThickness = 4.5f; // (his trousers are thicker than the legs the cloth collides with)
		Config->FrictionCoefficient = 0.3f;
		Config->LinearVelocityScale = FVector(0.9f);
		Config->AngularVelocityScale = 0.8f;
	}
	else
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Coat cloth: no Chaos cloth config (is the ChaosCloth plugin on?)"));
	}
	if (UChaosClothSharedSimConfig* Shared = Cast<UChaosClothSharedSimConfig>(Cloth->ClothConfigs.FindRef(UChaosClothSharedSimConfig::StaticClass()->GetFName())))
	{
		Shared->IterationCount = 3;
		Shared->SubdivisionCount = 2;
	}
	Cloth->ApplyParameterMasks();
	Cloth->InvalidateAllCachedData();

	int32 Bound = 0;
	{
		FScopedSkeletalMeshPostEditChange Scoped(SKM);
		FSkeletalMeshModel* Model = SKM->GetImportedModel();
		for (int32 l = 0; l < NumLods && Model->LODModels.IsValidIndex(l); ++l)
		{
			FSkeletalMeshLODModel& LODModel = Model->LODModels[l];
			const FSkeletalMeshLODInfo* Info = SKM->GetLODInfo(l);
			for (int32 s = 0; s < LODModel.Sections.Num(); ++s)
			{
				int32 Mat = LODModel.Sections[s].MaterialIndex;
				if (Info && Info->LODMaterialMap.IsValidIndex(s) && Info->LODMaterialMap[s] != INDEX_NONE)
				{
					Mat = Info->LODMaterialMap[s];
				}
				if (!SKM->GetMaterials().IsValidIndex(Mat) || SKM->GetMaterials()[Mat].MaterialSlotName != FName(TEXT("CoatSkirt")))
				{
					continue;
				}
				FSkelMeshSourceSectionUserData& User = LODModel.UserSectionsData.FindOrAdd(LODModel.Sections[s].OriginalDataSectionIndex);
				if (Cloth->BindToSkeletalMesh(SKM, l, s, l))
				{
					int32 AssetIndex = INDEX_NONE;
					SKM->GetMeshClothingAssets().Find(Cloth, AssetIndex);
					User.CorrespondClothAssetIndex = int16(AssetIndex);
					User.ClothingData.AssetGuid = Cloth->GetAssetGuid();
					User.ClothingData.AssetLodIndex = l;
					++Bound;
				}
				break;
			}
		}
		Cloth->BuildLodTransitionData();
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Coat cloth: %d points (%d fixed to the skeleton), %d bones, bound to %d of %d LODs"),
		Sim.Positions.Num(), NumFixed, Cloth->UsedBoneNames.Num(), Bound, NumLods);
	return Bound > 0;
}
} // namespace

bool ImportBlenderPirate()
{
	const double T0 = FPlatformTime::Seconds();
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("SourceArt/Pirate/ToUnreal"));
	const FString TexDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("SourceArt/Pirate/Textures"));
	USkeletalMesh* Manny = LoadAsset<USkeletalMesh>(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
	USkeleton* Skeleton = LoadAsset<USkeleton>(TEXT("/Game/Characters/Mannequins/Meshes/SK_Mannequin.SK_Mannequin"));
	UPhysicsAsset* Physics = LoadAsset<UPhysicsAsset>(TEXT("/Game/Characters/Mannequins/Rigs/PA_Mannequin.PA_Mannequin"));
	if (!Manny || !Skeleton || !Physics)
	{
		return false;
	}
	const FReferenceSkeleton& Ref = Manny->GetRefSkeleton();
	TArray<FBlenderLod> Lods;
	if (!LoadBlenderPirate(Dir, Ref, Lods))
	{
		return false;
	}

	UTexture2D* Tex[2][3];
	static const TCHAR* Atlases[2] = { TEXT("Body"), TEXT("Coat") };
	for (int32 a = 0; a < 2; ++a)
	{
		const FString Base = TexDir / FString::Printf(TEXT("T_Pirate_%s_"), Atlases[a]);
		Tex[a][0] = ImportPirateTexture(Base + TEXT("BaseColor.png"), *FString::Printf(TEXT("T_OW_Pirate_%s_BaseColor"), Atlases[a]), TC_BC7, true, false, TEXTUREGROUP_Character);
		Tex[a][1] = ImportPirateTexture(Base + TEXT("Normal.png"), *FString::Printf(TEXT("T_OW_Pirate_%s_Normal"), Atlases[a]), TC_Normalmap, false, true, TEXTUREGROUP_CharacterNormalMap);
		Tex[a][2] = ImportPirateTexture(Base + TEXT("Mask.png"), *FString::Printf(TEXT("T_OW_Pirate_%s_Mask"), Atlases[a]), TC_BC7, false, false, TEXTUREGROUP_CharacterSpecular);
		if (!Tex[a][0] || !Tex[a][1] || !Tex[a][2])
		{
			return false;
		}
	}
	UMaterial* BodyMaterial = BuildBlenderPirateMaterial(Tex[0][0], Tex[0][1], Tex[0][2]);
	UMaterial* BeardMaterial = BuildPirateBeardMaterial();
	UMaterialInstanceConstant* CoatMaterial = CreateOrLoad<UMaterialInstanceConstant>(FString(MaterialDir) / TEXT("MI_OW_PirateCoat"));
	CoatMaterial->PreEditChange(nullptr);
	CoatMaterial->SetParentEditorOnly(BodyMaterial);
	CoatMaterial->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("BaseColorTex")), Tex[1][0]);
	CoatMaterial->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("NormalTex")), Tex[1][1]);
	CoatMaterial->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("MaskTex")), Tex[1][2]);
	CoatMaterial->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("HairTint")), 0.f);
	CoatMaterial->PostEditChange();
	SaveAsset(CoatMaterial);

	USkeletalMesh* SKM = OpenSkeletalMesh(BlenderPiratePackage);
	TArray<FMeshDescription> Descriptions;
	Descriptions.SetNum(Lods.Num());
	TArray<const FMeshDescription*> DescriptionPtrs;
	FBox Bounds(ForceInit);
	for (int32 l = 0; l < Lods.Num(); ++l)
	{
		MakeBlenderDescription(Lods[l], Ref, Descriptions[l], Bounds);
		DescriptionPtrs.Add(&Descriptions[l]);
	}
	// One slot per section, in the order export_unreal.py writes them (a LOD's sections take the slots in order): the body,
	// the coat, then the clothes the Pirate page puts on and takes off (UPirateLookComponent shows or hides their
	// sections), and the hairs last (LOD2 has none).
	TArray<FSkeletalMaterial> Materials;
	for (const FBlenderSection& S : Lods[0].Sections)
	{
		if (S.Name == TEXT("CoatSim"))
		{
			continue;
		}
		UMaterialInterface* Mat = S.Name == TEXT("Coat") || S.Name == TEXT("CoatSkirt") ? static_cast<UMaterialInterface*>(CoatMaterial)
			: (S.Name == TEXT("Beard") ? static_cast<UMaterialInterface*>(BeardMaterial) : static_cast<UMaterialInterface*>(BodyMaterial));
		Materials.Add(FSkeletalMaterial(Mat, FName(*S.Name), FName(*S.Name)));
	}
	for (int32 l = 1; l < Lods.Num(); ++l)
	{
		for (int32 s = 0; s < Lods[l].Sections.Num(); ++s)
		{
			if (Lods[l].Sections[s].Name != TEXT("CoatSim") && (!Materials.IsValidIndex(s) || Materials[s].MaterialSlotName != FName(*Lods[l].Sections[s].Name)))
			{
				UE_LOG(LogOceanWorldBuild, Error, TEXT("Blender pirate: LOD%d's section %d is %s, not the slot it would take"), l, s, *Lods[l].Sections[s].Name);
				return false;
			}
		}
	}
	SKM->SetImportedBounds(FBoxSphereBounds(Bounds));
	FStaticToSkeletalMeshConverter::FInitializationParams Params;
	Params.Materials = Materials;
	Params.bRecomputeNormals = false;
	Params.bRecomputeTangents = true;
	if (!FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(SKM, DescriptionPtrs, Ref, Params))
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Blender pirate: could not build the skeletal mesh"));
		return false;
	}
	SKM->SetSkeleton(Skeleton);
	SKM->SetPhysicsAsset(Physics);
	// Room for the coat to blow about without the mesh being culled.
	SKM->SetPositiveBoundsExtension(FVector(60.f, 60.f, 20.f));
	SKM->SetNegativeBoundsExtension(FVector(60.f, 60.f, 20.f));
	static const float ScreenSizes[] = { 1.f, 0.35f, 0.12f };
	for (int32 l = 0; l < SKM->GetLODNum() && l < 3; ++l)
	{
		FSkeletalMeshLODInfo* Info = SKM->GetLODInfo(l);
		Info->ScreenSize = FPerPlatformFloat(ScreenSizes[l]);
		Info->BuildSettings.bRecomputeNormals = false;
		Info->BuildSettings.bRecomputeTangents = true;
		Info->BuildSettings.bUseMikkTSpace = true;
	}
	SKM->PostEditChange();
	if (FSkeletalMeshModel* Model = SKM->GetImportedModel())
	{
		for (int32 l = 0; l < Model->LODModels.Num(); ++l)
		{
			FString Text;
			for (const FSkelMeshSection& S : Model->LODModels[l].Sections)
			{
				Text += FString::Printf(TEXT(" [mat %d %s: %d tris, %d verts]"), S.MaterialIndex,
					SKM->GetMaterials().IsValidIndex(S.MaterialIndex) ? *SKM->GetMaterials()[S.MaterialIndex].MaterialSlotName.ToString() : TEXT("?"), S.NumTriangles, S.SoftVertices.Num());
			}
			UE_LOG(LogOceanWorldBuild, Display, TEXT("Blender pirate LOD%d:%s"), l, *Text);
		}
	}
	const FBlenderSection* Sim = Lods[0].Find(TEXT("CoatSim"));
	const bool bCloth = Sim && AddCoatCloth(SKM, *Sim, Ref, Physics);
	if (!bCloth)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Blender pirate: the coat has no cloth"));
	}
	SKM->PostEditChange();
	const bool bSaved = SaveAsset(SKM);
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	for (UMaterial* Mat : { BodyMaterial, BeardMaterial })
	{
		if (const FMaterialResource* Res = Mat->GetMaterialResource(GMaxRHIShaderPlatform))
		{
			for (const FString& Err : Res->GetCompileErrors())
			{
				UE_LOG(LogOceanWorldBuild, Error, TEXT("%s: %s"), *Mat->GetName(), *Err);
			}
		}
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Blender pirate imported in %.1fs: %s, %d LODs, cloth %s"), FPlatformTime::Seconds() - T0, BlenderPiratePackage,
		SKM->GetLODNum(), bCloth ? TEXT("yes") : TEXT("no"));
	return bSaved && bCloth;
}

// ---------------------------------------------------------------------------------------------------------
// Rain under the clouds, the rain shafts, the sand grains and wet clothes (-RainWet)
// ---------------------------------------------------------------------------------------------------------

namespace
{
/**
 * Rain shafts: grey curtains of rain hanging under the raining clouds far off (UOceanWeather::CreateShaftMesh: a grid of
 * quads round the camera, all four corners of each at its cell's foot). Each stands in its own cell of the world, nudged
 * and sized by a random amount of its own, opens out sideways to face the camera, leans with the wind, and shows as much
 * rain as falls there (FOceanRainField's sums, the same the drops and the clouds use). Where none falls it folds to a
 * point. Close by it fades out: there the drops round the camera and the haze are the rain.
 */
UMaterial* BuildRainShaftMaterial(UTexture2D* Cover, UVolumeTexture* Noise)
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_RainShafts"));
	M->BlendMode = BLEND_Translucent;
	M->SetShadingModel(MSM_Unlit);
	M->TwoSided = true;
	M->bApplyCloudFogging = true; // (a cloud in front of it hides it)
	FGraph G(M);
	auto* UV0 = G.Add<UMaterialExpressionTextureCoordinate>();
	// (how thick, the share of its bottom that dries up before it lands, the grid's spacing and half its reach, cm)
	UMaterialExpression* Look = G.Vector(TEXT("ShaftLook"), FLinearColor(0.3f, 0.f, 150000.f, 2700000.f));
	// (how far it leans per cm up, its width and height, cm)
	UMaterialExpression* Slant = G.Vector(TEXT("ShaftSlant"), FLinearColor(0.f, 0.f, 290000.f, 190000.f));
	UMaterialExpressionCustom* Place = G.Custom(TEXT("Shafts facing the camera"), FString(TEXT(R"(
Shaft = float4(0.0, 0.0, 0.0, 0.0);
// The foot of this quad's shaft, from the camera (the mesh raises the top two corners, for its bounds), and in the world.
float3 foot = Rel - float3(0.0, 0.0, LP.z);
float2 footW = Abs.xy;
// Its cell of the world, and a nudge, a width and a height of its own.
float2 cellId = round(footW / Look.z);
float h1 = frac(sin(dot(cellId, float2(12.9898, 78.233))) * 43758.5453);
float h2 = frac(sin(dot(cellId, float2(39.3467, 11.135))) * 24634.6345);
float2 nudge = (float2(h1, h2) - 0.5) * 0.7 * Look.z;
foot.xy += nudge;
float2 rkm = (footW + nudge) * 0.00001;
)")) + FOceanRainField::HLSL() + TEXT(R"(
// Close by, the drops round the camera and the haze are the rain; far off is the edge of the grid.
float d = length(foot.xy);
float show = rain * smoothstep(80000.0, 200000.0, d) * (1.0 - smoothstep(Look.w * 0.75, Look.w * 0.95, d));
if (show < 0.01)
{
	return foot - Rel; // (folded to a point: nothing drawn)
}
float3 side = float3(-foot.y, foot.x, 0.0) / max(length(foot.xy), 1.0);
float width = Slant.z * (0.8 + 0.4 * h1);
float top = Slant.w * (0.85 + 0.3 * h2);
float3 pos = foot + side * (UV.x - 0.5) * width + float3(Slant.xy, 1.0) * (UV.y * top);
Shaft = float4(show, h1, h2, 0.0);
return pos - Rel;
)"), CMOT_Float3, {
		{ TEXT("UV"), UV0 },
		{ TEXT("LP"), G.Add<UMaterialExpressionLocalPosition>() },
		{ TEXT("Rel"), G.WorldPos(WPT_CameraRelativeNoOffsets) },
		{ TEXT("Abs"), G.WorldPos(WPT_ExcludeAllShaderOffsets) },
		{ TEXT("Look"), Look, 5 },
		{ TEXT("Slant"), Slant, 5 },
		{ TEXT("CoverTex"), G.TexObject(Cover) },
		{ TEXT("NoiseTex"), G.TexObject(Noise) },
		{ TEXT("Offset"), G.Vector(TEXT("CloudOffset"), FLinearColor(0.f, 0.f, 0.f, 0.f)) },
		{ TEXT("Offset2"), G.Vector(TEXT("CloudOffset2"), FLinearColor(37.f, 11.f, 0.f, 0.f)) },
		{ TEXT("Cell"), G.Vector(TEXT("RainCell"), FLinearColor(1.f, 0.f, float(FOceanRainField::BendAltKm), 1.f)), 5 },
	}, { { TEXT("Shaft"), CMOT_Float4 } });
	auto* Interp = G.Add<UMaterialExpressionVertexInterpolator>(-300);
	Interp->Input.Connect(1, Place);
	UMaterialExpressionCustom* Shade = G.Custom(TEXT("Curtain of rain"), TEXT(R"(
float x = UV.x - 0.5;
float f = UV.y;
// A broad curtain, soft at its sides (neighbours overlap into one veil); down to the ground (over a desert drying up
// before it lands), fading into the cloud at the top.
float across = smoothstep(0.5, 0.2, abs(x));
float body = (Look.y > 0.01 ? smoothstep(Look.y, Look.y + 0.25, f) : 1.0) * (1.0 - smoothstep(0.62, 1.0, f));
// Fine streaks of heavier and lighter rain sliding down it, and broader swathes drifting across.
float n = 0.0;
for (int o = 0; o < 2; ++o)
{
	float2 sp = o == 0 ? float2(x * 70.0 + D.y * 57.0, f * 1.6 + frac(T * 0.0007) * 1000.0) : float2(x * 9.0 + D.z * 31.0, f * 0.8 + frac(T * 0.0002) * 1000.0);
	float2 i0 = floor(sp);
	float2 fr = frac(sp);
	fr = fr * fr * (3.0 - 2.0 * fr);
	float n00 = frac(sin(dot(i0, float2(127.1, 311.7))) * 43758.5453);
	float n10 = frac(sin(dot(i0 + float2(1.0, 0.0), float2(127.1, 311.7))) * 43758.5453);
	float n01 = frac(sin(dot(i0 + float2(0.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
	float n11 = frac(sin(dot(i0 + float2(1.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
	n += lerp(lerp(n00, n10, fr.x), lerp(n01, n11, fr.x), fr.y) * (o == 0 ? 0.6 : 0.4);
}
Opacity = saturate(D.x * across * body * (0.15 + 0.85 * n * n * 1.6) * Look.x);
// Grey-blue, as bright on screen whatever the eye has got used to (UOceanWeather dims it at night).
return Light.rgb / max(Exposure, 1e-6);
)"), CMOT_Float3, {
		{ TEXT("UV"), UV0 },
		{ TEXT("D"), Interp },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("Look"), Look, 5 },
		{ TEXT("Light"), G.Vector(TEXT("ShaftLight"), FLinearColor(0.2f, 0.22f, 0.25f, 0.f)) },
		{ TEXT("Exposure"), G.Add<UMaterialExpressionEyeAdaptation>() },
	}, { { TEXT("Opacity"), CMOT_Float1 } });
	G.Data()->WorldPositionOffset.Connect(0, Place);
	G.Data()->EmissiveColor.Connect(0, Shade);
	G.Data()->Opacity.Connect(1, Shade);
	FinishMaterial(M, false);
	return M;
}

/**
 * Sand grains kicked up by the player's feet (UOceanSandKickComponent). One mesh section is one kick: a few hundred grains,
 * each a quad squashed to a point, with random numbers of its own in UV1 and in where it sits. Every grain is worked out
 * on its own from the kick's age: thrown out of the footprint, falling under gravity, bouncing once off the ground (a
 * plane through the footprint), skidding to a stop, resting a moment and settling back into the sand. The kick's
 * parameters (on the section's own instance) are where it was (cm from the component, and when), which way and how hard
 * (cm/s, and the share of its grains thrown), the ground's normal (and how widely they scatter), and the look (grain size
 * cm, share of clumps, how wet the sand is, the time now).
 */
UMaterial* BuildSandGrainMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_SandGrains"));
	M->TwoSided = true;
	M->bTangentSpaceNormal = false;
	// Translucent (fully opaque in look), lit like a surface, and kept out of the anti-aliasing's history: the grains move
	// by their material alone, so they have no motion vectors, and as opaque dots the temporal anti-aliasing smeared
	// these tiny fast things away.
	M->BlendMode = BLEND_Translucent;
	M->TranslucencyLightingMode = TLM_SurfacePerPixelLighting;
	M->bEnableResponsiveAA = true;
	FGraph G(M);
	auto* UV0 = G.Add<UMaterialExpressionTextureCoordinate>();
	auto* UV1 = G.Add<UMaterialExpressionTextureCoordinate>();
	UV1->CoordinateIndex = 1;
	UMaterialExpression* Look = G.Vector(TEXT("KickLook"), FLinearColor(0.35f, 0.08f, 0.f, 0.f));
	UMaterialExpressionCustom* Fly = G.Custom(TEXT("Grains thrown, falling, bouncing, settling"), TEXT(R"(
Grain = float2(0.0, 0.0);
// The grain's own random numbers (UV1, and where it sits in the mesh).
float r0 = R.x;
float r1 = frac(R.x * 7.31 + R.y * 3.17);
float r2 = frac(LP.x * 0.0173 + R.y * 5.71 + 0.3);
float r3 = frac(LP.y * 0.0219 + R.x * 2.93 + 0.7);
float r4 = frac(LP.z * 0.0311 + R.y * 9.13 + 0.1);
float r5 = frac(r1 * 13.7 + r2 * 3.3);
// Seconds since it left the ground (they don't all go at once).
float t = Look.w - Kick.w - r0 * 0.05;
bool on = R.y < KickV.w && t > 0.0 && t < 6.0;
float3 n = normalize(KickN.xyz + float3(0.0, 0.0, 1e-4));
float3 ta = normalize(cross(n, abs(n.z) < 0.9 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0)));
float3 tb = cross(n, ta);
float size = Look.x * (0.6 + 0.8 * r3) * (r5 < Look.y ? 2.6 : 1.0);
// Out of the footprint: the kick's way, each grain slower or faster and scattered round it, and up off the ground.
float speed = length(KickV.xyz);
float ang = r1 * 6.2831853;
float3 scatter = (ta * cos(ang) + tb * sin(ang)) * KickN.w * (0.3 + 0.7 * r2) + n * (0.35 + 0.65 * r4);
float3 v0 = KickV.xyz * (0.35 + 0.75 * r2) + scatter * max(speed, 120.0) * 0.55;
v0 += n * max(0.0, 60.0 - dot(v0, n));
float3 p0 = Kick.xyz + ta * (r3 - 0.5) * 9.0 + tb * (r4 - 0.5) * 9.0 + n * 0.6;
float3 g = float3(0.0, 0.0, -980.0);
// Down onto the ground, a plane through the footprint (from 0.6 cm above it).
float gn = min(dot(g, n), -1.0);
float vn = dot(v0, n);
float t1 = (-vn - sqrt(max(vn * vn - 1.2 * gn, 0.0))) / gn;
float3 pos;
float sink = 0.0;
if (t < t1)
{
	pos = p0 + v0 * t + 0.5 * g * t * t;
}
else
{
	float3 p1 = p0 + v0 * t1 + 0.5 * g * t1 * t1;
	float3 v1 = v0 + g * t1;
	float v1n = dot(v1, n);
	// One bounce: the sand soaks up most of it (wet sand all of it) and drags at it.
	float e = (0.15 + 0.25 * r5) * (1.0 - Look.z);
	float3 v2 = -n * v1n * e + (v1 - n * v1n) * (0.35 + 0.25 * r0) * (1.0 - 0.6 * Look.z);
	float t2 = -2.0 * dot(v2, n) / gn;
	float tc = t - t1;
	if (tc < t2)
	{
		pos = p1 + v2 * tc + 0.5 * g * tc * tc;
	}
	else
	{
		float3 p2 = p1 + v2 * t2 + 0.5 * g * t2 * t2;
		p2 -= n * dot(p2 - Kick.xyz, n); // (on the ground)
		// It skids to a stop, rests a moment and settles into the sand.
		float3 v3 = v2 + g * t2;
		float3 vt = (v3 - n * dot(v3, n)) * 0.4;
		float sp = length(vt);
		float ts = sp / 700.0;
		float u = min(tc - t2, ts);
		pos = p2 + (sp > 0.001 ? vt / sp : float3(0.0, 0.0, 0.0)) * (sp * u - 350.0 * u * u);
		sink = saturate((tc - t2 - ts - 0.3 - 0.9 * r1) / 0.5);
		pos -= n * sink * size * 2.5;
	}
}
on = on && sink < 0.999;
// A little tumbling bit, never smaller than about a pixel, turned to the camera.
float3 rel = Rel + (pos - LP);
float dist = max(length(rel), 1.0);
float3 view = rel / dist;
float3 right = normalize(cross(view, float3(0.0, 0.0, 1.0)) + float3(1e-4, 0.0, 0.0));
float3 up = cross(right, view);
float px = dist / max(ResolvedView.ViewToClip[0][0] * ResolvedView.ViewSizeAndInvSize.x * 0.5, 1.0);
float s = max(size, px * 1.6);
float2 c = UV - 0.5;
float3 world = pos + (right * c.x * (1.0 + 0.5 * r2) + up * c.y * (1.0 + 0.5 * r4)) * s;
Grain = float2(r5, on ? 1.0 : 0.0);
return (on ? world : pos) - LP;
)"), CMOT_Float3, {
		{ TEXT("UV"), UV0 },
		{ TEXT("R"), UV1 },
		{ TEXT("LP"), G.Add<UMaterialExpressionLocalPosition>() },
		{ TEXT("Rel"), G.WorldPos(WPT_CameraRelativeNoOffsets) },
		{ TEXT("Kick"), G.Vector(TEXT("KickPos"), FLinearColor(0.f, 0.f, 0.f, -100.f)), 5 },
		{ TEXT("KickV"), G.Vector(TEXT("KickVel"), FLinearColor(0.f, 0.f, 0.f, 0.f)), 5 },
		{ TEXT("KickN"), G.Vector(TEXT("KickNormal"), FLinearColor(0.f, 0.f, 1.f, 0.5f)), 5 },
		{ TEXT("Look"), Look, 5 },
	}, { { TEXT("Grain"), CMOT_Float2 } });
	auto* Interp = G.Add<UMaterialExpressionVertexInterpolator>(-300);
	Interp->Input.Connect(1, Fly);
	UMaterialExpressionCustom* Colour = G.Custom(TEXT("Grain colour"), TEXT(R"(
float v = Gr.x;
// (Brighter than the sand's own colour: lit as a translucent surface, a grain gets less of the sky's light than the ground does.)
float3 col = min(Sand.rgb * 1.55 * (0.7 + 0.6 * frac(v * 7.7)), 0.95);
// Dark specks of mineral, white bits of shell.
col = v < 0.07 ? col * 0.3 : (v > 0.95 ? float3(0.85, 0.83, 0.76) : col);
col *= 1.0 - 0.45 * Look.z; // (wet sand is darker)
// Lit like the sand it came from: facing up, and a little towards the eye.
Nrm = normalize(Cam * 0.6 + float3(0.0, 0.0, 0.8));
return col;
)"), CMOT_Float3, {
		{ TEXT("Gr"), Interp },
		{ TEXT("Sand"), G.Vector(TEXT("SandColor"), FLinearColor(0.62f, 0.48f, 0.3f, 0.f)) },
		{ TEXT("Look"), Look, 5 },
		{ TEXT("Cam"), G.Add<UMaterialExpressionCameraVectorWS>() },
	}, { { TEXT("Nrm"), CMOT_Float3 } });
	G.Data()->WorldPositionOffset.Connect(0, Fly);
	G.Data()->BaseColor.Connect(0, Colour);
	G.Data()->Normal.Connect(1, Colour);
	G.Data()->Roughness.Connect(0, G.Scalar(TEXT("Roughness"), 0.85f));
	G.Data()->Opacity.Connect(0, G.Scalar(TEXT("Opacity"), 1.f));
	FinishMaterial(M, false);
	return M;
}
} // namespace

bool BuildRainAndWet()
{
	// Not the weather collection, the ground or the sea (nothing here changes what they read): the clouds, the drops, the
	// rain shafts, the sand grains and the pirate's materials, built over the ones there are.
	UTexture2D* Cover = LoadAsset<UTexture2D>(*(FString(TextureDir) / TEXT("T_OW_CloudCover.T_OW_CloudCover")));
	UVolumeTexture* Noise = LoadAsset<UVolumeTexture>(*(FString(TextureDir) / TEXT("VT_OW_CloudNoise.VT_OW_CloudNoise")));
	GWeather = LoadAsset<UMaterialParameterCollection>(*(FString(MaterialDir) / TEXT("MPC_OW_Weather.MPC_OW_Weather")));
	if (!Cover || !Noise || !GWeather)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Rain build: the cloud maps or the weather collection are missing (run -Build once first)"));
		return false;
	}
	TArray<UMaterial*> Built;
	Built.Add(BuildCloudMaterial(Cover, Noise));
	Built.Add(BuildPrecipMaterial());
	Built.Add(BuildRainShaftMaterial(Cover, Noise));
	Built.Add(BuildSandGrainMaterial());
	// The pirate's (wet clothes), with the textures the import left.
	auto PirateTex = [](const TCHAR* Name) { return LoadAsset<UTexture2D>(*FString::Printf(TEXT("%s/%s.%s"), BlenderPirateTextures, Name, Name)); };
	UTexture2D* BaseColor = PirateTex(TEXT("T_OW_Pirate_Body_BaseColor"));
	UTexture2D* NormalMap = PirateTex(TEXT("T_OW_Pirate_Body_Normal"));
	UTexture2D* Mask = PirateTex(TEXT("T_OW_Pirate_Body_Mask"));
	bool bOk = true;
	if (BaseColor && NormalMap && Mask)
	{
		UMaterial* Body = BuildBlenderPirateMaterial(BaseColor, NormalMap, Mask);
		Built.Add(Body);
		Built.Add(BuildPirateBeardMaterial());
		// (The coat's instance keeps its textures; saved again against its rebuilt parent.)
		if (UMaterialInstanceConstant* Coat = LoadAsset<UMaterialInstanceConstant>(*(FString(MaterialDir) / TEXT("MI_OW_PirateCoat.MI_OW_PirateCoat"))))
		{
			Coat->PreEditChange(nullptr);
			Coat->SetParentEditorOnly(Body);
			Coat->PostEditChange();
			SaveAsset(Coat);
		}
	}
	else
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Rain build: the pirate's textures are missing (run -PirateBlender); his clothes won't get wet"));
		bOk = false;
	}
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	for (UMaterial* Mat : Built)
	{
		if (const FMaterialResource* Res = Mat ? Mat->GetMaterialResource(GMaxRHIShaderPlatform) : nullptr)
		{
			for (const FString& Err : Res->GetCompileErrors())
			{
				UE_LOG(LogOceanWorldBuild, Error, TEXT("%s: %s"), *Mat->GetName(), *Err);
				bOk = false;
			}
		}
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Rain and wet build: %d materials, %s"), Built.Num(), bOk ? TEXT("OK") : TEXT("with errors"));
	return bOk;
}

} // namespace OceanWorldAssets

// The sea plants and corals: their material, instances and models (BuildSeaPlants).
#include "OceanSeaPlantAssets.inl"

#endif // WITH_EDITOR
