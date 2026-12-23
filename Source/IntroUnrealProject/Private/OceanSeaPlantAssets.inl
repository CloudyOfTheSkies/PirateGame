// The sea plants' assets (OceanSeaPlants.h): the material M_OW_SeaPlants, its instances MI_OW_Sea_* and the models
// SM_OW_Sea_*. Included at the end of OceanWorldAssetBuilder.cpp, whose helpers (MakeMesh, FGraph and the rest) it uses;
// the asset step -run=OceanWorld -SeaPlants calls BuildSeaPlants.

#include "OceanSeaPlants.h"

namespace OceanWorldAssets
{
namespace
{
/** The white texture the ShoreTex parameter starts with (the weather sets the real shore texture at run time). */
UTexture2D* GSeaWhite = nullptr;

/**
 * How the sea plants move. Under water: the water's to-and-fro under the passing waves (the same waves as the sea's,
 * sheltered near the shore as the sea's are, weaker with depth and flattened into long sweeps in the shallows), a slow
 * current and a ripple up the fronds, all by the vertex's sway weight (its colour's alpha). Above water: the wind (the
 * mangroves), or fronds falling limp onto the rock as the tide leaves them (Droop: the wracks and sea lettuce; each
 * falls by its own length, from its sway weight, so the weed on a boulder lies on the stone, not inside it). Float:
 * sargassum rides the surface on the sea's own waves and tide.
 */
FString SeaPlantMotionHLSL()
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
float3 off = float3(0.0, 0.0, 0.0);
float depthAt = Tide - WP.z;
float under = saturate(depthAt / 40.0 + 0.5);
if (Float > 0.5)
{
	float waveDist = length(Cam.xy);
	off.z += Tide;
	[unroll] for (int fi = 0; fi < 8; fi++)
	{
		float fa = Wv[fi].w * (fi < 6 ? windScale : swellScale) * (1.0 - smoothstep(0.55, 1.0, waveDist / max(Pv[fi].z, 1.0)));
		float fph = Wv[fi].z * dot(Wv[fi].xy, WRel.xy) + Pv[fi].x;
		off.xy += Pv[fi].y * fa * Wv[fi].xy * cos(fph);
		off.z += fa * sin(fph);
	}
	float fc = T * 0.21 + R * 6.2831853;
	off.xy += float2(sin(fc), cos(fc * 0.7)) * SwayCurrent * A;
	return off;
}
float baseZ = WP.z - LW.z;
float h = max(Tide - baseZ, 30.0);
float d = clamp(depthAt, 0.0, h);
float crestSum = 0.0;
[unroll] for (int ci = 0; ci < 8; ci++)
{
	crestSum += Wv[ci].w * (ci < 6 ? windScale : swellScale);
}
float deepScale = saturate(BREAKRATIO * h / max(crestSum, 1.0));
float3 orb = float3(0.0, 0.0, 0.0);
[unroll] for (int wi = 0; wi < 8; wi++)
{
	float k = Wv[wi].z;
	float wa = Wv[wi].w * (wi < 6 ? windScale : swellScale) * deepScale;
	float wph = k * dot(Wv[wi].xy, WRel.xy) + Pv[wi].x;
	float e1 = exp(-k * d);
	float e2 = exp(-k * (2.0 * h - d));
	float den = max(1.0 - exp(-2.0 * k * h), 0.05);
	orb.xy += Wv[wi].xy * (wa * min((e1 + e2) / den, 4.0) * cos(wph));
	orb.z += wa * ((e1 - e2) / den) * sin(wph);
}
orb.xy *= min(1.0, 220.0 / max(length(orb.xy), 1.0));
off += orb * (A * SwayWaves * under);
float ca = (PF.x * 0.8 + PF.y * 0.6) * 6.2831853 + R * 0.6;
float2 cur = float2(cos(ca), sin(ca));
float t = T + R * 37.0;
float lean = 0.55 + 0.45 * sin(t * 0.31 + ca);
float ripple = sin(t * 1.9 - LW.z * 0.025 + R * 6.2831853);
float2 across = float2(-cur.y, cur.x);
off.xy += (cur * lean + across * (ripple * 0.25)) * (SwayCurrent * A * under);
off.z += ripple * SwayCurrent * 0.08 * A * under;
float dry = 1.0 - under;
float tw = WindPhase * 1.3 + R * 6.2831853;
float2 wd = WindDir.xy + float2(1e-4, 0.0);
float2 wdir = wd / max(length(wd), 1e-4);
float windAmt = (sin(tw) * 0.6 + sin(tw * 2.3 + 1.7) * 0.25 + 0.4) * WindSway * A * WindAmp * (0.5 + 0.5 * Gust) * dry;
off.xy += wdir * windAmt;
float limp = saturate((WP.z - Tide - 5.0) / 25.0) * Droop;
float2 outw = LW.xy / max(length(LW.xy), 1.0);
float fall = min(max(LW.z, 0.0), A * 35.0);
off.z -= fall * 0.85 * limp;
off.xy += outw * (fall * 0.45 * limp);
return off;
)");
	Code.ReplaceInline(TEXT("SHOREMIN"), *FString::Printf(TEXT("%.4f"), OceanWaves::ShoreMin));
	Code.ReplaceInline(TEXT("SWELLMIN"), *FString::Printf(TEXT("%.4f"), OceanWaves::ShoreMinSwell));
	Code.ReplaceInline(TEXT("BREAKRATIO"), *FString::Printf(TEXT("%.4f"), OceanWaves::BreakRatio));
	return Code;
}

/** M_OW_SeaPlants: vertex colour albedo (sRGB; alpha the sway weight), lit as thin leaves, moved by SeaPlantMotionHLSL. */
UMaterial* BuildSeaPlantMaterial()
{
	UMaterial* M = BeginMaterial(TEXT("M_OW_SeaPlants"));
	M->SetShadingModel(MSM_TwoSidedFoliage);
	// (How far the motion can carry a vertex: the culling bounds grow by this. Sargassum rides storm waves.)
	M->MaxWorldPositionOffsetDisplacement = 450.f;
	FGraph G(M);
	auto* VC = G.Add<UMaterialExpressionVertexColor>();
	UMaterialExpression* Random = G.Add<UMaterialExpressionPerInstanceRandom>();
	UMaterialExpression* Tide = G.Weather(TEXT("Tide"));

	UMaterialExpressionCustom* Surface = G.Custom(TEXT("Sea plant colour"), TEXT(R"(
float3 c = pow(saturate(VC), 2.2) * Tint.rgb;
float r1 = R, r2 = frac(R * 7.31), r3 = frac(R * 13.17);
c *= lerp(1.0 - 0.2 * HueVar, 1.0 + 0.2 * HueVar, r1);
float3 warm = c * float3(1.15, 1.04, 0.8);
float3 cool = c * float3(0.88, 1.0, 1.12);
c = lerp(c, r2 > 0.5 ? warm : cool, abs(r2 - 0.5) * 2.0 * HueVar);
// Fine streaks along the fronds (UV.y runs along them), so they are not flat paint.
float streak = 0.9 + 0.1 * sin(UV.x * 21.0 + UV.y * 5.0 + r3 * 20.0);
c *= lerp(1.0, streak, Detail);
// Corals and rock: a grain of polyps or pits in two sizes (GrainCm and four times that), which fades with distance
// before it would shimmer. Its slope tilts the normal, its hollows are darker.
NormalWS = normalize(N);
[branch] if (Grain > 0.0)
{
	float camDist = length(Cam);
	float gv = 0.0;
	float3 gn = float3(0.0, 0.0, 0.0);
	[unroll] for (int o = 0; o < 2; o++)
	{
		float cell = GrainCm * (o == 0 ? 1.0 : 4.0);
		float w = 1.0 - smoothstep(cell * 200.0, cell * 500.0, camDist);
		float3 q = GP * 4000.0 / cell;
		float3 ip = floor(q);
		float3 f = q - ip;
		float3 u = f * f * (3.0 - 2.0 * f);
		float3 du = 6.0 * f * (1.0 - f);
		float h[8];
		[unroll] for (int k = 0; k < 8; k++)
		{
			uint3 c3 = uint3(ip) + uint3(k & 1, (k >> 1) & 1, (k >> 2) & 1);
			uint n = (c3.x * 1597334677u) ^ (c3.y * 3812015801u) ^ (c3.z * 2798796415u);
			n = (n ^ (n >> 15)) * 2246822519u;
			h[k] = float((n ^ (n >> 13)) >> 8) / 16777216.0;
		}
		float x00 = lerp(h[0], h[1], u.x), x10 = lerp(h[2], h[3], u.x), x01 = lerp(h[4], h[5], u.x), x11 = lerp(h[6], h[7], u.x);
		float y0 = lerp(x00, x10, u.y), y1 = lerp(x01, x11, u.y);
		gv += w * (lerp(y0, y1, u.z) - 0.5);
		gn.x += w * du.x * lerp(lerp(h[1] - h[0], h[3] - h[2], u.y), lerp(h[5] - h[4], h[7] - h[6], u.y), u.z);
		gn.y += w * du.y * lerp(x10 - x00, x11 - x01, u.z);
		gn.z += w * du.z * (y1 - y0);
	}
	c *= 1.0 + clamp(gv * 1.3, -0.6, 0.5) * Grain;
	NormalWS = normalize(NormalWS - (gn - NormalWS * dot(gn, NormalWS)) * 0.45 * Grain);
}
// Out of the water it is wet: darker, and shining.
float dry = saturate((WP.z - Tide) / 20.0) * WetDark;
c *= lerp(1.0, 0.72, dry);
// Under the sea, sunlight loses its red, then its green, on the way down. (Gently: the sea's own fog tints it too.)
c *= exp(-max(-WP.z, 0.0) / 100.0 * float3(0.03, 0.011, 0.007));
Subsurface = c * SSS;
Rough = lerp(Roughness, WetRough, dry);
return c;
)"), CMOT_Float3, {
		{ TEXT("VC"), VC, 0 },
		{ TEXT("R"), Random },
		{ TEXT("UV"), G.Add<UMaterialExpressionTextureCoordinate>() },
		{ TEXT("WP"), G.WorldPos() },
		{ TEXT("Tide"), Tide },
		{ TEXT("Tint"), G.Vector(TEXT("Tint"), FLinearColor(1.f, 1.f, 1.f)) },
		{ TEXT("SSS"), G.Scalar(TEXT("Subsurface"), 0.4f) },
		{ TEXT("HueVar"), G.Scalar(TEXT("HueVariation"), 0.25f) },
		{ TEXT("Detail"), G.Scalar(TEXT("Detail"), 1.f) },
		{ TEXT("WetDark"), G.Scalar(TEXT("WetDark"), 0.f) },
		{ TEXT("Roughness"), G.Scalar(TEXT("Roughness"), 0.5f) },
		{ TEXT("WetRough"), G.Scalar(TEXT("WetRoughness"), 0.25f) },
		{ TEXT("N"), G.Add<UMaterialExpressionVertexNormalWS>() },
		{ TEXT("GP"), G.FracWorld(4000.0, WPT_ExcludeAllShaderOffsets) },
		{ TEXT("Cam"), G.WorldPos(WPT_CameraRelativeNoOffsets) },
		{ TEXT("Grain"), G.Scalar(TEXT("Grain"), 0.f) },
		{ TEXT("GrainCm"), G.Scalar(TEXT("GrainCm"), 1.6f) }, // (4000 / GrainCm / 4 must be whole: the pattern repeats every 40 m)
	}, { { TEXT("Subsurface"), CMOT_Float3 }, { TEXT("Rough"), CMOT_Float1 }, { TEXT("NormalWS"), CMOT_Float3 } });
	auto* NormalTS = G.Add<UMaterialExpressionTransform>();
	NormalTS->TransformSourceType = TRANSFORMSOURCE_World;
	NormalTS->TransformType = TRANSFORM_Tangent;
	NormalTS->Input.Connect(3, Surface);

	// The vertex from its instance's foot, in world space (turned and scaled with the instance).
	UMaterialExpression* LocalPos = G.Add<UMaterialExpressionLocalPosition>();
	auto* LocalWS = G.Add<UMaterialExpressionTransform>();
	LocalWS->TransformSourceType = TRANSFORMSOURCE_Instance;
	LocalWS->TransformType = TRANSFORM_World;
	LocalWS->Input.Connect(0, LocalPos);
	auto* Shore = G.Add<UMaterialExpressionTextureObjectParameter>();
	Shore->ParameterName = TEXT("ShoreTex");
	Shore->Texture = GSeaWhite;
	Shore->AutoSetSampleType();
	TArray<FIn> In = {
		{ TEXT("A"), VC, 4 },
		{ TEXT("R"), Random },
		{ TEXT("T"), G.Add<UMaterialExpressionTime>() },
		{ TEXT("WP"), G.WorldPos(WPT_ExcludeAllShaderOffsets) },
		{ TEXT("LW"), LocalWS },
		{ TEXT("PF"), G.FracWorld(300000.0, WPT_ExcludeAllShaderOffsets) },
		{ TEXT("WRel"), FromPoint(G, TEXT("WaveOrigin")) },
		{ TEXT("SRel"), FromPoint(G, TEXT("ShoreOrigin")) },
		{ TEXT("SO"), G.Weather(TEXT("ShoreOrigin")) },
		{ TEXT("ShoreTex"), Shore },
		{ TEXT("Cam"), G.WorldPos(WPT_CameraRelativeNoOffsets) },
		{ TEXT("Tide"), Tide },
		{ TEXT("WindDir"), G.Weather(TEXT("WindDir")) },
		{ TEXT("WindAmp"), G.Weather(TEXT("WindAmp")) },
		{ TEXT("WindPhase"), G.Weather(TEXT("WindPhase")) },
		{ TEXT("Gust"), G.Weather(TEXT("Gust")) },
		{ TEXT("SwayCurrent"), G.Scalar(TEXT("SwayCurrent"), 10.f) },
		{ TEXT("SwayWaves"), G.Scalar(TEXT("SwayWaves"), 1.f) },
		{ TEXT("WindSway"), G.Scalar(TEXT("WindSway"), 0.f) },
		{ TEXT("Droop"), G.Scalar(TEXT("Droop"), 0.f) },
		{ TEXT("Float"), G.Scalar(TEXT("Float"), 0.f) },
	};
	for (int32 i = 0; i < OceanWaves::Num; ++i)
	{
		In.Add({ FName(*FString::Printf(TEXT("W%d"), i)), G.Weather(*FString::Printf(TEXT("Wave%d"), i)) });
		In.Add({ FName(*FString::Printf(TEXT("P%d"), i)), G.Weather(*FString::Printf(TEXT("WaveP%d"), i)) });
	}
	UMaterialExpressionCustom* Motion = G.Custom(TEXT("Sea plants: waves, current, wind, tide"), SeaPlantMotionHLSL(), CMOT_Float3, In);

	G.Data()->BaseColor.Connect(0, Surface);
	G.Data()->SubsurfaceColor.Connect(1, Surface);
	G.Data()->Roughness.Connect(2, Surface);
	G.Data()->Normal.Connect(0, NormalTS);
	G.Data()->Specular.Connect(0, G.Scalar(TEXT("Specular"), 0.4f));
	G.Data()->WorldPositionOffset.Connect(0, Motion);
	FinishMaterial(M, true);
	return M;
}

/** The instances: how each kind of plant is lit and moves. */
TArray<UMaterialInterface*> BuildSeaPlantSkins(UMaterial* Parent)
{
	using OceanSeaPlants::ESkin;
	TArray<UMaterialInterface*> Out;
	Out.SetNumZeroed(OceanSeaPlants::NumSkins);
	auto Make = [&](ESkin S, bool bTwoSided, const TMap<FName, float>& Scalars)
	{
		const FString Name = FString(TEXT("MI_OW_Sea_")) + OceanSeaPlants::SkinName(S);
		UMaterialInstanceConstant* MI = MakeInstance(*Name, Parent, Scalars);
		if (bTwoSided)
		{
			MI->PreEditChange(nullptr);
			MI->BasePropertyOverrides.bOverride_TwoSided = true;
			MI->BasePropertyOverrides.TwoSided = true;
			MI->PostEditChange();
			SaveAsset(MI);
		}
		Out[int32(S)] = MI;
	};
	Make(ESkin::Grass, true, { { TEXT("SwayCurrent"), 14.f }, { TEXT("SwayWaves"), 1.f }, { TEXT("Subsurface"), 0.5f }, { TEXT("Roughness"), 0.45f }, { TEXT("HueVariation"), 0.35f } });
	Make(ESkin::Kelp, true, { { TEXT("SwayCurrent"), 70.f }, { TEXT("SwayWaves"), 1.f }, { TEXT("Subsurface"), 0.55f }, { TEXT("Roughness"), 0.35f }, { TEXT("HueVariation"), 0.25f } });
	Make(ESkin::Wrack, true, { { TEXT("SwayCurrent"), 10.f }, { TEXT("SwayWaves"), 0.8f }, { TEXT("Droop"), 1.f }, { TEXT("Subsurface"), 0.35f }, { TEXT("Roughness"), 0.4f },
		{ TEXT("WetDark"), 1.f }, { TEXT("WetRoughness"), 0.18f }, { TEXT("HueVariation"), 0.25f } });
	Make(ESkin::Lettuce, true, { { TEXT("SwayCurrent"), 6.f }, { TEXT("SwayWaves"), 0.6f }, { TEXT("Droop"), 0.8f }, { TEXT("Subsurface"), 0.75f }, { TEXT("Roughness"), 0.35f },
		{ TEXT("WetDark"), 0.6f }, { TEXT("WetRoughness"), 0.2f }, { TEXT("HueVariation"), 0.2f } });
	Make(ESkin::Rock, false, { { TEXT("SwayCurrent"), 0.f }, { TEXT("SwayWaves"), 0.f }, { TEXT("Subsurface"), 0.f }, { TEXT("Roughness"), 0.85f }, { TEXT("HueVariation"), 0.15f },
		{ TEXT("Detail"), 0.f }, { TEXT("WetDark"), 0.8f }, { TEXT("WetRoughness"), 0.35f }, { TEXT("Grain"), 0.9f }, { TEXT("GrainCm"), 5.f } });
	Make(ESkin::Sargassum, true, { { TEXT("Float"), 1.f }, { TEXT("SwayCurrent"), 3.f }, { TEXT("Subsurface"), 0.5f }, { TEXT("Roughness"), 0.4f }, { TEXT("HueVariation"), 0.2f } });
	Make(ESkin::Coral, false, { { TEXT("SwayCurrent"), 0.f }, { TEXT("SwayWaves"), 0.f }, { TEXT("Subsurface"), 0.08f }, { TEXT("Roughness"), 0.75f }, { TEXT("HueVariation"), 0.35f },
		{ TEXT("Detail"), 0.f }, { TEXT("Grain"), 1.f }, { TEXT("GrainCm"), 2.f } });
	Make(ESkin::SoftCoral, true, { { TEXT("SwayCurrent"), 5.f }, { TEXT("SwayWaves"), 0.5f }, { TEXT("Subsurface"), 0.3f }, { TEXT("Roughness"), 0.65f }, { TEXT("HueVariation"), 0.3f },
		{ TEXT("Detail"), 0.3f } });
	Make(ESkin::MangroveBark, false, { { TEXT("SwayCurrent"), 0.f }, { TEXT("SwayWaves"), 0.f }, { TEXT("WindSway"), 4.f }, { TEXT("Subsurface"), 0.f }, { TEXT("Roughness"), 0.85f },
		{ TEXT("Detail"), 0.4f }, { TEXT("WetDark"), 0.5f }, { TEXT("WetRoughness"), 0.4f }, { TEXT("HueVariation"), 0.15f } });
	Make(ESkin::MangroveLeaves, true, { { TEXT("SwayCurrent"), 0.f }, { TEXT("SwayWaves"), 0.f }, { TEXT("WindSway"), 16.f }, { TEXT("Subsurface"), 0.45f }, { TEXT("Roughness"), 0.45f },
		{ TEXT("Specular"), 0.5f }, { TEXT("HueVariation"), 0.3f }, { TEXT("Detail"), 0.f } });
	return Out;
}
} // namespace

bool BuildSeaPlants(const FString& OnlyKinds)
{
	using namespace OceanSeaPlants;
	const double T0 = FPlatformTime::Seconds();
	if (!GWeather)
	{
		GWeather = LoadAsset<UMaterialParameterCollection>(*(FString(MaterialDir) / TEXT("MPC_OW_Weather.MPC_OW_Weather")));
	}
	if (!GWeather)
	{
		UE_LOG(LogOceanWorldBuild, Error, TEXT("Sea plants: MPC_OW_Weather is missing (run -Sea first)"));
		return false;
	}
	GSeaWhite = LoadObject<UTexture2D>(nullptr, *(FString(TextureDir) / TEXT("T_OW_White.T_OW_White")), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!GSeaWhite)
	{
		GSeaWhite = BuildWhiteTexture();
	}
	UMaterial* M = BuildSeaPlantMaterial();
	const TArray<UMaterialInterface*> Skins = BuildSeaPlantSkins(M);

	FMeshOptions Opt;
	Opt.bPreserveArea = true;      // thin fronds keep their area as Nanite simplifies them
	Opt.DistanceFieldScale = 0.f;  // and stay out of Lumen's distance fields
	int32 Built = 0, Tris = 0;
	for (int32 k = 0; k < NumKinds; ++k)
	{
		const FKindDef& D = Kind(EKind(k));
		if (!OnlyKinds.IsEmpty() && !OnlyKinds.Contains(D.Name))
		{
			continue;
		}
		TArray<UMaterialInterface*> Slots;
		for (const ESkin S : D.Slots)
		{
			Slots.Add(Skins[int32(S)]);
		}
		FMeshOptions O = Opt;
		O.bPreserveArea = D.Slots.Contains(ESkin::Grass) || D.Slots.Contains(ESkin::Kelp) || D.Slots.Contains(ESkin::Wrack) || D.Slots.Contains(ESkin::Lettuce) ||
			D.Slots.Contains(ESkin::Sargassum) || D.Slots.Contains(ESkin::SoftCoral) || D.Slots.Contains(ESkin::MangroveLeaves);
		for (int32 v = 0; v < D.Variants; ++v)
		{
			const FProcModel Model = BuildModel(EKind(k), v);
			Tris += Model.NumTriangles();
			UStaticMesh* SM = MakeMesh(MeshName(EKind(k), v), Model, Slots, O);
			Built += SM ? 1 : 0;
		}
	}
	bool bOk = true;
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	if (const FMaterialResource* Res = M->GetMaterialResource(GMaxRHIShaderPlatform))
	{
		for (const FString& Err : Res->GetCompileErrors())
		{
			UE_LOG(LogOceanWorldBuild, Error, TEXT("%s: %s"), *M->GetName(), *Err);
			bOk = false;
		}
	}
	UE_LOG(LogOceanWorldBuild, Display, TEXT("Sea plants: M_OW_SeaPlants, %d instances and %d models (%d triangles in all) built in %.1fs, %s"), Skins.Num(), Built, Tris,
		FPlatformTime::Seconds() - T0, bOk ? TEXT("OK") : TEXT("with errors"));
	return bOk;
}
} // namespace OceanWorldAssets
