#include "OceanRainField.h"

#include "ProcTextures.h"
#include "Async/Async.h"

namespace OceanRainFieldImpl
{
	/** The sizes of T_OW_CloudCover and VT_OW_CloudNoise (OceanWorldAssetBuilder's BuildCloudCoverTexture, BuildCloudNoiseTexture). */
	constexpr int32 CoverSize = 512;
	constexpr int32 NoiseSize = 128;
	/** How many km one repeat of each map covers where the clouds read it (M_OW_Clouds). */
	constexpr double TileA = 19.0, TileB = 23.0, TileBend = 5.5;
	constexpr double ShiftB = 0.53;

	int32 Wrap(int32 V, int32 N) { return ((V % N) + N) % N; }
}

FOceanRainField::~FOceanRainField()
{
	if (bRunning)
	{
		Job.Wait();
	}
}

void FOceanRainField::Start()
{
	using namespace OceanRainFieldImpl;
	if (bRunning || IsReady())
	{
		return;
	}
	bRunning = true;
	Job = Async(EAsyncExecution::ThreadPool, []()
	{
		FMaps M;
		// The cloud map, and its mip the clouds read (point mip filtering: level 2.7 and 3 both read mip 3), made the
		// way the texture build makes mips: each a plain average of four of the one before, stored as bytes.
		TArray<FColor> Pixels;
		ProcTextures::CloudCover(CoverSize, Pixels);
		const int32 Step = 1 << CoverMip;
		M.CoverRes = CoverSize / Step;
		M.Cover.SetNumUninitialized(M.CoverRes * M.CoverRes);
		for (int32 y = 0; y < M.CoverRes; ++y)
		{
			for (int32 x = 0; x < M.CoverRes; ++x)
			{
				double Sum = 0.0;
				for (int32 j = 0; j < Step; ++j)
				{
					for (int32 i = 0; i < Step; ++i)
					{
						Sum += Pixels[(y * Step + j) * CoverSize + x * Step + i].R;
					}
				}
				M.Cover[y * M.CoverRes + x] = float(FMath::RoundToInt32(Sum / (Step * Step))) / 255.f;
			}
		}
		// The two slices of the noise either side of the height the rain reads it at (texel centres at (z + 0.5) / size).
		const double Z = BendAltKm / TileBend * NoiseSize - 0.5;
		const int32 Z0 = FMath::FloorToInt32(Z);
		M.SliceT = float(Z - Z0);
		TArray<FColor> Voxels;
		ProcTextures::CloudNoiseSlices(NoiseSize, Wrap(Z0, NoiseSize), 2, Voxels);
		M.NoiseRes = NoiseSize;
		M.Bend.SetNumUninitialized(Voxels.Num());
		for (int32 i = 0; i < Voxels.Num(); ++i)
		{
			M.Bend[i] = FVector2f(Voxels[i].B / 255.f, Voxels[i].G / 255.f);
		}
		return M;
	});
}

bool FOceanRainField::Poll()
{
	if (bRunning && Job.IsReady())
	{
		bRunning = false;
		FMaps M = Job.Get();
		Cover = MoveTemp(M.Cover);
		CoverRes = M.CoverRes;
		Bend = MoveTemp(M.Bend);
		NoiseRes = M.NoiseRes;
		SliceT = M.SliceT;
		UE_LOG(LogTemp, Log, TEXT("Rain: cloud maps ready (%d^2 cover, %d^2 x 2 bend)"), CoverRes, NoiseRes);
	}
	return IsReady();
}

float FOceanRainField::CoverAt(double U, double V) const
{
	using namespace OceanRainFieldImpl;
	// Bilinear, repeating (as the sampler reads it).
	const double X = U * CoverRes - 0.5, Y = V * CoverRes - 0.5;
	const int32 X0 = FMath::FloorToInt32(X), Y0 = FMath::FloorToInt32(Y);
	const float Fx = float(X - X0), Fy = float(Y - Y0);
	auto At = [this](int32 Ix, int32 Iy) { return Cover[Wrap(Iy, CoverRes) * CoverRes + Wrap(Ix, CoverRes)]; };
	return FMath::Lerp(FMath::Lerp(At(X0, Y0), At(X0 + 1, Y0), Fx), FMath::Lerp(At(X0, Y0 + 1), At(X0 + 1, Y0 + 1), Fx), Fy);
}

FVector2f FOceanRainField::BendAt(double U, double V) const
{
	using namespace OceanRainFieldImpl;
	const double X = U * NoiseRes - 0.5, Y = V * NoiseRes - 0.5;
	const int32 X0 = FMath::FloorToInt32(X), Y0 = FMath::FloorToInt32(Y);
	const float Fx = float(X - X0), Fy = float(Y - Y0);
	auto Slice = [&](int32 S)
	{
		auto At = [&](int32 Ix, int32 Iy) { return Bend[(S * NoiseRes + Wrap(Iy, NoiseRes)) * NoiseRes + Wrap(Ix, NoiseRes)]; };
		return FMath::Lerp(FMath::Lerp(At(X0, Y0), At(X0 + 1, Y0), Fx), FMath::Lerp(At(X0, Y0 + 1), At(X0 + 1, Y0 + 1), Fx), Fy);
	};
	return FMath::Lerp(Slice(0), Slice(1), SliceT);
}

float FOceanRainField::RainAt(double Xcm, double Ycm, const FVector2D& OffsetKm, const FVector2D& Offset2Km, float CoverShare, float RainShare) const
{
	using namespace OceanRainFieldImpl;
	if (!IsReady() || RainShare <= 0.001f)
	{
		return 0.f;
	}
	// (Single precision, as on the GPU: the shapes are kilometres across.)
	const FVector2f Km(float(Xcm * 1e-5), float(Ycm * 1e-5));
	const FVector2f Off(float(OffsetKm.X), float(OffsetKm.Y)), Off2(float(Offset2Km.X), float(Offset2Km.Y));
	const FVector2f B = (BendAt((Km.X - Off.X) / TileBend, (Km.Y - Off.Y) / TileBend) - FVector2f(0.5f, 0.5f)) * 2.2f;
	const FVector2f WA = Km - Off + B;
	const FVector2f WB = Km - Off2 - FVector2f(B.Y, B.X);
	const float FA = CoverAt(WA.X / TileA, WA.Y / TileA);
	const float FB = CoverAt(WB.X / TileB + ShiftB, WB.Y / TileB + ShiftB);
	const float Cov = FMath::Clamp(CoverShare, 0.f, 1.f);
	const float CEach = 1.f - FMath::Sqrt(1.f - Cov);
	const float InA = FA - (1.f - CEach) + 0.06f;
	const float InB = FB - (1.f - CEach) + 0.06f;
	const float Mix = FMath::Clamp(0.5f + 0.5f * (InA - InB) / 0.16f, 0.f, 1.f);
	const float Inside = FMath::Lerp(InB, InA, Mix) + 0.16f * Mix * (1.f - Mix);
	const float CRain = 1.f - FMath::Sqrt(1.f - FMath::Clamp(RainShare, 0.f, 1.f));
	const float R = Inside - (CEach - CRain);
	auto Smooth = [](float A, float Bv, float X) { const float T = FMath::Clamp((X - A) / (Bv - A), 0.f, 1.f); return T * T * (3.f - 2.f * T); };
	return Smooth(0.f, 0.1f, R) * (0.55f + 0.45f * Smooth(0.1f, 0.3f, R));
}

const TCHAR* FOceanRainField::HLSL()
{
	// (Keep in step with RainAt above and with the clouds' own sums in OceanWorldAssetBuilder's BuildCloudMaterial.)
	return TEXT(R"(
float rain = 0.0;
{
	float2 rbend = (Texture3DSampleLevel(NoiseTex, NoiseTexSampler, float3(rkm - Offset.xy, Cell.z) / 5.5, 1).bg - 0.5) * 2.2;
	float2 rwA = rkm - Offset.xy + rbend;
	float2 rwB = rkm - Offset2.xy - rbend.yx;
	float rfA = Texture2DSampleLevel(CoverTex, CoverTexSampler, rwA / 19.0, 3.0).r;
	float rfB = Texture2DSampleLevel(CoverTex, CoverTexSampler, rwB / 23.0 + 0.53, 2.7).r;
	float rcov = saturate(Cell.x);
	float rcEach = 1.0 - sqrt(1.0 - rcov);
	float rinA = rfA - (1.0 - rcEach) + 0.06;
	float rinB = rfB - (1.0 - rcEach) + 0.06;
	float rmix = saturate(0.5 + 0.5 * (rinA - rinB) / 0.16);
	float rinside = lerp(rinB, rinA, rmix) + 0.16 * rmix * (1.0 - rmix);
	float rcRain = 1.0 - sqrt(1.0 - saturate(Cell.y));
	float rr = rinside - (rcEach - rcRain);
	rain = Cell.y > 0.001 ? smoothstep(0.0, 0.1, rr) * (0.55 + 0.45 * smoothstep(0.1, 0.3, rr)) : 0.0;
}
)");
}
