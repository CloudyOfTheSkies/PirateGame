#include "ProcFarTrees.h"
#include "ProcForest.h"
#include "OceanSettlements.h"

#include "ProcPlantMeshes.h"
#include "ProcPlantSpecies.h"
#include "ProcWorldGenerator.h"
#include "ProceduralOceanWorld.h"
#include "ProcWorldNoise.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanFarTrees, Log, All);

namespace
{
using namespace OceanFarTrees;

constexpr double CellCm = 120000.0;    // 1.2 km cells
constexpr double SpacingCm = 2400.0;   // one clump (about 25 m across) per 24 m square where the woods are thick
constexpr double OverlapCm = 15000.0;  // they start this far inside where the trees stop, so there is never a gap
constexpr double RecutCm = 5000.0;     // the cut round the view is made again once the view has moved this far
constexpr double RescanCm = 10000.0;   // and the cells in reach are looked over again
constexpr int32 MaxTasks = 16;
constexpr int32 MaxAppliesPerFrame = 4;
constexpr int32 NumMeshes = NumKinds * NumVariants;

// ----------------------------------------------------------------------------------------------------
// The clump models
// ----------------------------------------------------------------------------------------------------

FColor Shade(const FColor& C, float K, uint8 Alpha)
{
	return FColor(uint8(FMath::Clamp(C.R * K, 0.f, 255.f)), uint8(FMath::Clamp(C.G * K, 0.f, 255.f)), uint8(FMath::Clamp(C.B * K, 0.f, 255.f)), Alpha);
}

/** A crown: an icosahedron split once (80 triangles) pushed out into a few lumps, darker underneath. */
void AddCrown(FProcModelSection& S, const FVector& Center, const FVector& Radii, FProcRandom& Rng, const FColor& Col, const FVector2D& UV)
{
	const double T = (1.0 + FMath::Sqrt(5.0)) * 0.5;
	TArray<FVector> V = { { -1, T, 0 }, { 1, T, 0 }, { -1, -T, 0 }, { 1, -T, 0 }, { 0, -1, T }, { 0, 1, T }, { 0, -1, -T }, { 0, 1, -T },
		{ T, 0, -1 }, { T, 0, 1 }, { -T, 0, -1 }, { -T, 0, 1 } };
	for (FVector& P : V)
	{
		P.Normalize();
	}
	const TArray<FIntVector> Faces = { { 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 }, { 11, 10, 2 },
		{ 10, 7, 6 }, { 7, 1, 8 }, { 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 }, { 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 },
		{ 8, 6, 7 }, { 9, 8, 1 } };
	TMap<uint64, int32> Mid;
	auto Middle = [&V, &Mid](int32 A, int32 B)
	{
		const uint64 Key = A < B ? (uint64(A) << 32 | uint64(B)) : (uint64(B) << 32 | uint64(A));
		if (const int32* Found = Mid.Find(Key))
		{
			return *Found;
		}
		V.Add(((V[A] + V[B]) * 0.5).GetSafeNormal());
		return Mid.Add(Key, V.Num() - 1);
	};
	TArray<FIntVector> Split;
	for (const FIntVector& F : Faces)
	{
		const int32 A = Middle(F.X, F.Y), B = Middle(F.Y, F.Z), C = Middle(F.Z, F.X);
		Split.Add({ F.X, A, C });
		Split.Add({ F.Y, B, A });
		Split.Add({ F.Z, C, B });
		Split.Add({ A, B, C });
	}

	// Lumps: a few directions (mostly sideways and up) bulge out.
	FVector Lump[5];
	float LumpAmount[5];
	for (int32 i = 0; i < 5; ++i)
	{
		const float Yaw = Rng.Range(0.f, 2.f * PI);
		const float Up = Rng.Range(-0.2f, 0.9f);
		Lump[i] = FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), Up).GetSafeNormal();
		LumpAmount[i] = Rng.Range(0.12f, 0.26f);
	}
	TArray<FVector> P;
	P.SetNum(V.Num());
	for (int32 i = 0; i < V.Num(); ++i)
	{
		double K = 1.0;
		for (int32 l = 0; l < 5; ++l)
		{
			K += LumpAmount[l] * FMath::Pow(FMath::Max(0.0, FVector::DotProduct(V[i], Lump[l])), 3.0);
		}
		// Flatter underneath, as crowns are.
		FVector D = V[i];
		if (D.Z < 0.0)
		{
			D.Z *= 0.7;
		}
		P[i] = Center + D * K * Radii;
	}
	TArray<FVector> N;
	N.Init(FVector::ZeroVector, V.Num());
	for (const FIntVector& F : Split)
	{
		FVector Face = FVector::CrossProduct(P[F.Y] - P[F.X], P[F.Z] - P[F.X]);
		if (FVector::DotProduct(Face, (P[F.X] + P[F.Y] + P[F.Z]) / 3.0 - Center) < 0.0)
		{
			Face = -Face;
		}
		N[F.X] += Face;
		N[F.Y] += Face;
		N[F.Z] += Face;
	}
	const int32 Base = S.Positions.Num();
	for (int32 i = 0; i < V.Num(); ++i)
	{
		// Darker underneath and inside (the shade of the crown on itself).
		const float Lit = FMath::Lerp(0.7f, 1.08f, FMath::Clamp(float(V[i].Z) * 0.55f + 0.55f, 0.f, 1.f));
		S.AddVertex(P[i], N[i].GetSafeNormal(), UV, Shade(Col, Lit, 255));
	}
	for (const FIntVector& F : Split)
	{
		S.AddTriFacing(Base + F.X, Base + F.Y, Base + F.Z, (P[F.X] + P[F.Y] + P[F.Z]) / 3.0 - Center);
	}
}

/** A cone of branches from Z0 up to Z1 (a spruce is two of them). */
void AddCone(FProcModelSection& S, const FVector& Foot, double Radius, double Z0, double Z1, int32 Sides, FProcRandom& Rng, const FColor& Col, const FVector2D& UV)
{
	const double H = Z1 - Z0;
	const int32 Apex = S.AddVertex(Foot + FVector(0, 0, Z1), FVector::UpVector, UV, Shade(Col, 1.1f, 255));
	const float Turn = Rng.Range(0.f, 2.f * PI);
	TArray<int32> Ring, Under;
	for (int32 i = 0; i < Sides; ++i)
	{
		const double A = Turn + 2.0 * PI * i / Sides;
		const double R = Radius * Rng.Range(0.85f, 1.12f);
		const FVector Out(FMath::Cos(A), FMath::Sin(A), 0.0);
		const FVector Pos = Foot + Out * R + FVector(0, 0, Z0 + Rng.Range(-0.04f, 0.04f) * H);
		Ring.Add(S.AddVertex(Pos, (Out * H + FVector(0, 0, R)).GetSafeNormal(), UV, Shade(Col, 0.72f, 255)));
		Under.Add(S.AddVertex(Pos, FVector::DownVector, UV, Shade(Col, 0.45f, 255)));
	}
	const int32 Hub = S.AddVertex(Foot + FVector(0, 0, Z0 + H * 0.12), FVector::DownVector, UV, Shade(Col, 0.4f, 255));
	for (int32 i = 0; i < Sides; ++i)
	{
		const int32 j = (i + 1) % Sides;
		const FVector Mid = (FVector(S.Positions[Ring[i]]) + FVector(S.Positions[Ring[j]])) * 0.5 - (Foot + FVector(0, 0, Z0));
		S.AddTriFacing(Apex, Ring[i], Ring[j], FVector(Mid.X, Mid.Y, 0.0) + FVector(0, 0, 0.3 * Mid.Size2D()));
		S.AddTriFacing(Hub, Under[i], Under[j], FVector::DownVector);
	}
}

/** A trunk: a five-sided post from under the ground up into the crown (alpha 0: bark). */
void AddTrunk(FProcModelSection& S, const FVector& Foot, double Radius, double Top, const FVector2D& UV)
{
	const FColor Bark(62, 48, 36, 0);
	const int32 Sides = 5;
	TArray<int32> Low, High;
	for (int32 i = 0; i < Sides; ++i)
	{
		const double A = 2.0 * PI * i / Sides;
		const FVector Out(FMath::Cos(A), FMath::Sin(A), 0.0);
		Low.Add(S.AddVertex(Foot + Out * Radius + FVector(0, 0, -250.0), Out, UV, Bark));
		High.Add(S.AddVertex(Foot + Out * Radius * 0.7 + FVector(0, 0, Top), Out, UV, Bark));
	}
	for (int32 i = 0; i < Sides; ++i)
	{
		const int32 j = (i + 1) % Sides;
		const FVector Out = (FVector(S.Positions[Low[i]]) + FVector(S.Positions[Low[j]])) * 0.5 - Foot;
		const FVector Side(Out.X, Out.Y, 0.0);
		S.AddTriFacing(Low[i], Low[j], High[j], Side);
		S.AddTriFacing(Low[i], High[j], High[i], Side);
	}
}

/** A coconut palm: a thin leaning trunk and a star of drooping fronds (drawn from both sides). */
void AddPalm(FProcModelSection& S, FProcRandom& Rng, const FVector2D& UV)
{
	const double H = Rng.Range(900.f, 1300.f);
	const float LeanYaw = Rng.Range(0.f, 2.f * PI);
	const FVector Lean = FVector(FMath::Cos(LeanYaw), FMath::Sin(LeanYaw), 0.0) * H * Rng.Range(0.08f, 0.18f);
	const FColor Bark(96, 82, 62, 0);
	const int32 Sides = 5;
	TArray<int32> Low, High;
	for (int32 i = 0; i < Sides; ++i)
	{
		const double A = 2.0 * PI * i / Sides;
		const FVector Out(FMath::Cos(A), FMath::Sin(A), 0.0);
		Low.Add(S.AddVertex(Out * 22.0 + FVector(0, 0, -200.0), Out, UV, Bark));
		High.Add(S.AddVertex(Lean + Out * 14.0 + FVector(0, 0, H), Out, UV, Bark));
	}
	for (int32 i = 0; i < Sides; ++i)
	{
		const int32 j = (i + 1) % Sides;
		const FVector Out = (FVector(S.Positions[Low[i]]) + FVector(S.Positions[Low[j]])) * 0.5;
		S.AddTriFacing(Low[i], Low[j], High[j], FVector(Out.X, Out.Y, 0.0));
		S.AddTriFacing(Low[i], High[j], High[i], FVector(Out.X, Out.Y, 0.0));
	}
	const FVector Top = Lean + FVector(0, 0, H);
	const int32 Fronds = Rng.RangeInt(7, 9);
	const FColor Green(84, 112, 44, 255);
	for (int32 f = 0; f < Fronds; ++f)
	{
		const double A = 2.0 * PI * f / Fronds + Rng.Range(-0.2f, 0.2f);
		const FVector Dir(FMath::Cos(A), FMath::Sin(A), 0.0);
		const FVector Side(-Dir.Y, Dir.X, 0.0);
		const double Len = Rng.Range(380.f, 520.f);
		const FVector Mid = Top + Dir * Len * 0.5 + FVector(0, 0, Len * 0.12);
		const FVector Tip = Top + Dir * Len + FVector(0, 0, -Len * Rng.Range(0.35f, 0.6f));
		const FVector Up = FVector::CrossProduct(Side, (Tip - Top).GetSafeNormal()).GetSafeNormal() * -1.0;
		const FVector N = Up.Z < 0.0 ? -Up : Up;
		// Both faces (the material is one-sided).
		for (const double Face : { 1.0, -1.0 })
		{
			const int32 A0 = S.AddVertex(Top, N * Face, UV, Shade(Green, 0.8f, 255));
			const int32 L = S.AddVertex(Mid + Side * 70.0, N * Face, UV, Green);
			const int32 R = S.AddVertex(Mid - Side * 70.0, N * Face, UV, Green);
			const int32 T = S.AddVertex(Tip, N * Face, UV, Shade(Green, 0.9f, 255));
			S.AddTriFacing(A0, L, R, N * Face);
			S.AddTriFacing(L, T, R, N * Face);
		}
	}
}

FVector2D Spot(FProcRandom& Rng, int32 Index, double Spread)
{
	if (Index == 0)
	{
		return FVector2D(Rng.Range(-150.f, 150.f), Rng.Range(-150.f, 150.f));
	}
	// Round the first, a golden angle apart, a little further out each time.
	const double A = Index * 2.39996 + Rng.Range(-0.35f, 0.35f);
	const double R = Spread * FMath::Sqrt(double(Index) / 6.0) * Rng.Range(0.85f, 1.1f);
	return FVector2D(FMath::Cos(A) * R, FMath::Sin(A) * R);
}
}

namespace OceanFarTrees
{
FString MeshName(int32 Kind, int32 Variant)
{
	static const TCHAR* Names[NumKinds] = { TEXT("Broadleaf"), TEXT("Conifer"), TEXT("BroadleafTree"), TEXT("ConiferTree"), TEXT("Palm"), TEXT("EvergreenBroadleaf"),
		TEXT("EvergreenBroadleafTree") };
	return FString::Printf(TEXT("SM_OW_FarTrees_%s_%d"), Names[FMath::Clamp(Kind, 0, NumKinds - 1)], Variant);
}

TArray<FTreeKind> TreeKinds(const TArray<FProcFoliageType>& Foliage, TFunctionRef<bool(const FProcFoliageType&)> IsTree)
{
	TArray<FTreeKind> Out;
	for (const FProcFoliageType& T : Foliage)
	{
		// The species table's canopy trees (their models may not be loaded: they go by their species).
		if (!T.Species.IsEmpty())
		{
			const FPlantSpecies* Sp = ProcPlantSpecies::Find(T.Species);
			if (!Sp || T.Child != EProcFoliageChild::None || !Sp->IsTree() || Sp->Layer != EPlantLayer::Canopy || Sp->Form == EPlantForm::Dead)
			{
				continue;
			}
			FTreeKind& K = Out.AddDefaulted_GetRef();
			K.Species = ProcPlantSpecies::IndexOf(T.Species);
			K.PerM2 = Sp->StemsPerHa * 1e-4f;
			K.MinH = T.MinHeightM;
			K.MaxH = T.MaxHeightM;
			const bool bPalm = Sp->Form == EPlantForm::Palm || Sp->Form == EPlantForm::FanPalm || Sp->Form == EPlantForm::TreeFern || Sp->Form == EPlantForm::Banana;
			K.Look = bPalm ? 2 : (Sp->IsConifer() && Sp->Habit != EPlantHabit::DeciduousNeedles ? 1 : (Sp->LosesLeaves() ? 0 : 3));
			K.Size = FMath::Clamp(Sp->HeightM / 20.f, 0.5f, 2.8f);
			continue;
		}
		if (!IsTree(T) || T.Child != EProcFoliageChild::None || T.Name.Contains(TEXT("Dead")) || T.DensityPer100m2 <= 0.f)
		{
			continue;
		}
		FTreeKind& K = Out.AddDefaulted_GetRef();
		// (Patches: only so much of the ground has them.)
		K.PerM2 = T.DensityPer100m2 * 0.01f * (T.PatchSizeM > 0.f ? T.PatchCoverage : 1.f);
		K.bBiomes = T.Biomes.Max() > 0.f;
		for (int32 b = 0; b < ProcBiomeCount; ++b)
		{
			K.Biome[b] = T.Biomes.Get(b);
		}
		K.MinBiome = T.MinBiomeWeight;
		K.MinH = T.MinHeightM;
		K.MaxH = T.MaxHeightM;
		K.DryMin = T.DryMin;
		K.DryMax = T.DryMax;
		K.Look = T.Name.Contains(TEXT("palm")) ? 2 : (T.TreeLife == EProcTreeLife::Conifer ? 1 : (T.TreeLife == EProcTreeLife::Evergreen ? 3 : 0));
		K.Size = T.Name.Contains(TEXT("Canopy")) ? 2.6f : (T.Name.Contains(TEXT("Olive")) ? 0.6f : 1.f);
		K.bClimate = ProcForest::HasClimate(T.MinTempC, T.MaxTempC);
		K.MinTempC = T.MinTempC;
		K.MaxTempC = T.MaxTempC;
	}
	return Out;
}

FString MaterialName()
{
	return TEXT("M_OW_FarTrees");
}

FProcModel Clump(int32 Kind, int32 Variant)
{
	if (Kind == 5 || Kind == 6)
	{
		// As the broadleaf ones, marked evergreen (UV x = 1): the material keeps them green all year.
		FProcModel Model = Clump(Kind == 5 ? 0 : 2, Variant);
		for (FProcModelSection& S : Model.Sections)
		{
			for (FVector2f& UV : S.UVs)
			{
				UV.X = 1.f;
			}
		}
		return Model;
	}
	FProcModel Model;
	FProcModelSection& S = Model.Section(0);
	FProcRandom Rng(FProcNoise::Hash(0xFA77u, uint32(Kind), uint32(Variant), 91u));
	if (Kind == 2)
	{
		// One broadleaf tree: a crown on a trunk, sometimes with a second, smaller one to the side.
		static const FColor Greens[] = { FColor(76, 110, 40), FColor(86, 120, 42), FColor(68, 102, 44), FColor(96, 124, 46) };
		const FVector2D UV(0.0, 0.0);
		const double Rxy = Rng.Range(380.f, 520.f);
		const FVector Radii(Rxy * Rng.Range(0.9f, 1.1f), Rxy * Rng.Range(0.9f, 1.1f), Rxy * Rng.Range(0.8f, 1.0f));
		const double Z = Rng.Range(800.f, 1050.f);
		const FColor Col = Greens[Variant % 4];
		AddTrunk(S, FVector::ZeroVector, Rng.Range(28.f, 40.f), Z - Radii.Z * 0.4, UV);
		AddCrown(S, FVector(0, 0, Z), Radii, Rng, Col, UV);
		if (Variant % 2 == 1)
		{
			const double A = Rng.Range(0.f, 2.f * PI);
			AddCrown(S, FVector(FMath::Cos(A) * Rxy * 0.7, FMath::Sin(A) * Rxy * 0.7, Z - Rxy * 0.25), Radii * 0.65, Rng, Shade(Col, 0.95f, 255), UV);
		}
		return Model;
	}
	if (Kind == 3)
	{
		// One conifer.
		static const FColor Greens[] = { FColor(38, 64, 40), FColor(32, 58, 37), FColor(46, 72, 42), FColor(40, 62, 46) };
		const FVector2D UV(1.0, 0.0);
		const double H = Rng.Range(1400.f, 2200.f);
		const double R = H * Rng.Range(0.17f, 0.22f);
		const FColor Col = Greens[Variant % 4];
		AddTrunk(S, FVector::ZeroVector, 30.0, 300.0, UV);
		AddCone(S, FVector::ZeroVector, R, 180.0, H * 0.78, 8, Rng, Col, UV);
		AddCone(S, FVector::ZeroVector, R * 0.62, H * 0.45, H, 8, Rng, Shade(Col, 1.06f, 255), UV);
		return Model;
	}
	if (Kind == 4)
	{
		AddPalm(S, Rng, FVector2D(1.0, 0.0));
		return Model;
	}
	if (Kind == 1)
	{
		// Conifers: spruces and firs, two cones each, dark green.
		static const FColor Greens[] = { FColor(38, 64, 40), FColor(32, 58, 37), FColor(46, 72, 42), FColor(40, 62, 46) };
		const FVector2D UV(1.0, 0.0);
		const int32 Count = Rng.RangeInt(5, 8);
		for (int32 i = 0; i < Count; ++i)
		{
			const FVector2D At = Spot(Rng, i, 1050.0);
			const FVector Foot(At.X, At.Y, 0.0);
			const double H = Rng.Range(1350.f, 2400.f);
			const double R = H * Rng.Range(0.17f, 0.22f);
			const FColor Col = Greens[Rng.RangeInt(0, 3)];
			AddTrunk(S, Foot, 30.0, 300.0, UV);
			AddCone(S, Foot, R, 180.0, H * 0.78, 8, Rng, Col, UV);
			AddCone(S, Foot, R * 0.62, H * 0.45, H, 8, Rng, Shade(Col, 1.06f, 255), UV);
		}
	}
	else
	{
		// Broadleaf: a few round crowns on short trunks, in greens a little apart.
		static const FColor Greens[] = { FColor(74, 108, 40), FColor(84, 118, 42), FColor(66, 100, 44), FColor(94, 122, 46), FColor(80, 104, 36) };
		const FVector2D UV(0.0, 0.0);
		const int32 Count = Rng.RangeInt(4, 6);
		for (int32 i = 0; i < Count; ++i)
		{
			const FVector2D At = Spot(Rng, i, 1000.0);
			const double Rxy = Rng.Range(420.f, 620.f);
			const FVector Radii(Rxy * Rng.Range(0.9f, 1.1f), Rxy * Rng.Range(0.9f, 1.1f), Rxy * Rng.Range(0.75f, 0.95f));
			const double Z = Rng.Range(850.f, 1300.f);
			const FVector Center(At.X, At.Y, Z);
			AddTrunk(S, FVector(At.X, At.Y, 0.0), Rng.Range(25.f, 40.f), Z - Radii.Z * 0.5, UV);
			AddCrown(S, Center, Radii, Rng, Greens[Rng.RangeInt(0, 4)], UV);
		}
	}
	return Model;
}
}

// ----------------------------------------------------------------------------------------------------
// FOceanFarTrees
// ----------------------------------------------------------------------------------------------------

using namespace OceanFarTrees;

FOceanFarTrees::FOceanFarTrees(AActor& InOwner, TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> InGen, double InTreeReachCm,
	TArray<FTreeKind> InKinds, TArray<TObjectPtr<UActorComponent>>& InKeep, float InWoodsSpacingM, float InWoodsFill)
	: Owner(&InOwner), Gen(InGen), TreeReachCm(InTreeReachCm), WoodsSpacingM(InWoodsSpacingM), WoodsFill(InWoodsFill),
	Kinds(MakeShared<const TArray<FTreeKind>, ESPMode::ThreadSafe>(MoveTemp(InKinds))), Keep(InKeep)
{
	for (int32 k = 0; k < NumKinds; ++k)
	{
		for (int32 v = 0; v < NumVariants; ++v)
		{
			const FString Name = MeshName(k, v);
			UStaticMesh* M = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/OceanWorld/Meshes/%s.%s"), *Name, *Name), nullptr, LOAD_NoWarn);
			if (!M && k >= 5)
			{
				// (Built before the evergreen broadleaf kinds: the broadleaf ones stand in for them.)
				M = Meshes.IsValidIndex((k == 5 ? 0 : 2) * NumVariants + v) ? Meshes[(k == 5 ? 0 : 2) * NumVariants + v].Get() : nullptr;
			}
			if (!M)
			{
				UE_LOG(LogOceanFarTrees, Warning, TEXT("%s is missing: no woods past where the trees are drawn (build them with -run=OceanWorld -FarTrees)"), *Name);
				Meshes.Reset();
				return;
			}
			Meshes.Emplace(M);
		}
	}
	Pool.SetNum(Meshes.Num());
	if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldNoFarTrees")))
	{
		Meshes.Reset(); // (for comparing frame times without them)
	}
	UE_LOG(LogOceanFarTrees, Log, TEXT("Far trees: from %.0f m (the trees reach %.0f m)"), InnerCm() / 100.0, TreeReachCm / 100.0);
}

double FOceanFarTrees::InnerCm() const
{
	return FMath::Max(TreeReachCm - OverlapCm, 0.0);
}

TSharedPtr<FOceanFarTrees::FCellResult> FOceanFarTrees::BuildCell(const FProcWorldGenerator& Gen, const TArray<FTreeKind>& Kinds, const FIntPoint& Cell,
	float WoodsSpacingM, float WoodsFill)
{
	TSharedPtr<FCellResult> R = MakeShared<FCellResult>();
	R->PerMesh.SetNum(NumMeshes);
	const double X0 = Cell.X * CellCm;
	const double Y0 = Cell.Y * CellCm;
	const double Half = Gen.GetTerrainHalfSizeCm();

	// A quick look first, every 100 m (small enough for the little desert islands): most cells are open sea.
	bool bAny = false;
	constexpr int32 Coarse = 12;
	for (int32 j = 0; j <= Coarse && !bAny; ++j)
	{
		for (int32 i = 0; i <= Coarse && !bAny; ++i)
		{
			const FProcWorldSample Smp = Gen.Sample(X0 + CellCm * i / Coarse, Y0 + CellCm * j / Coarse);
			bAny = Smp.HeightCm > 50.0;
		}
	}
	if (!bAny || Kinds.Num() == 0)
	{
		return R;
	}

	// (No woods in the middle of a settlement.)
	TArray<FOceanSettlement> Towns;
	if (const FOceanSettlementMap* Map = Gen.GetSettlements())
	{
		Map->SitesTouching(FBox2D(FVector2D(X0, Y0), FVector2D(X0 + CellCm, Y0 + CellCm)), Towns);
		for (FOceanSettlement& T : Towns)
		{
			T.Center = Map->GetLayout(T)->Middle; // (where it really stands)
		}
	}
	const int32 Grid = FMath::RoundToInt32(CellCm / SpacingCm);
	const double SquareM2 = (SpacingCm / 100.0) * (SpacingCm / 100.0);
	FProcRandom Rng(FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(Cell.X), uint32(Cell.Y), 0xFA7u));
	const double Step = 300.0;
	const double MaxSlopeCos = FMath::Cos(FMath::DegreesToRadians(36.0));
	const int32 FirstVariant = int32(FProcNoise::Hash(uint32(Cell.X), uint32(Cell.Y), 0xF1u) % uint32(NumVariants));
	// The species table's trees: only those that could grow in this cell at all are looked at (by its climate), with
	// the region's flora of the cell's middle.
	const TArray<FPlantSpecies>& AllSpecies = ProcPlantSpecies::All();
	float Realms[EPlantRealm::Count];
	ProcPlantSpecies::RealmsAt(Gen, X0 + CellCm * 0.5, Y0 + CellCm * 0.5, Realms);
	const bool bSouth = Gen.GetLatitudeDeg(X0 + CellCm * 0.5) < 0.0;
	TArray<int32, TInlineAllocator<48>> Near;
	{
		float Lo = 1e9f, Hi = -1e9f;
		for (int32 k = 0; k < 9; ++k)
		{
			const double X = X0 + CellCm * (0.1 + 0.4 * (k % 3));
			const double Y = Y0 + CellCm * (0.1 + 0.4 * (k / 3));
			const float T = Gen.MeanTempC(X, FMath::Max(Gen.GetHeight(X, Y) * 0.01, 0.0));
			Lo = FMath::Min(Lo, T);
			Hi = FMath::Max(Hi, T);
		}
		for (int32 k = 0; k < Kinds.Num(); ++k)
		{
			const FTreeKind& K = Kinds[k];
			if (K.Species == INDEX_NONE || !AllSpecies.IsValidIndex(K.Species))
			{
				continue;
			}
			const FPlantSpecies& Sp = AllSpecies[K.Species];
			float RealmW = 0.f;
			for (int32 r = 0; r < EPlantRealm::Count; ++r)
			{
				RealmW += (Sp.Realms & (1 << r)) ? Realms[r] : 0.f;
			}
			if (RealmW > 0.01f && Hi > Sp.MinTempC - 3.f && Lo < Sp.MaxTempC + 3.f && !((Sp.Hemi > 0 && bSouth) || (Sp.Hemi < 0 && !bSouth)))
			{
				Near.Add(k);
			}
		}
	}
	for (int32 Gy = 0; Gy < Grid; ++Gy)
	{
		for (int32 Gx = 0; Gx < Grid; ++Gx)
		{
			// Every random number up front, so a rule that rejects a tree does not shift the rest.
			const float Rk = Rng.Unit(), Rx = Rng.Unit(), Ry = Rng.Unit(), Rc = Rng.Unit(), Rv = Rng.Unit();
			const float Ryaw = Rng.Unit(), Rs = Rng.Unit(), Rz = Rng.Unit(), Rg = Rng.Unit();
			const double X = X0 + (Gx + 0.1 + 0.8 * Rx) * SpacingCm;
			const double Y = Y0 + (Gy + 0.1 + 0.8 * Ry) * SpacingCm;
			if (FMath::Abs(X) > Half || FMath::Abs(Y) > Half)
			{
				continue;
			}
			if (Towns.Num() > 0 && !FOceanSettlementMap::OpenForWoods(Towns, X, Y))
			{
				continue;
			}
			const FProcWorldSample Smp = Gen.Sample(X, Y);
			const float Hm = float(Smp.HeightCm * 0.01);
			if (Hm < 0.5f || Smp.WaterBed > 0.3f)
			{
				continue;
			}
			// How many trees the tree table puts in this square, and of which looks (as BuildFoliageCell has them, less
			// the patches and the dice: on average).
			float Per[4] = { 0.f, 0.f, 0.f, 0.f };
			float SizeSum = 0.f; // (of the ones that keep their leaves: how big they are, on average)
			float SpeciesW = 0.f, SpeciesStems = 0.f;
			if (Near.Num() > 0)
			{
				// The species that suit the place (as the woods pick them: see ProcForest), and how thick a grown stand of them is.
				FPlantClimate Cm;
				Cm.HeightM = Hm;
				Cm.TempC = Gen.MeanTempC(X, Hm);
				Cm.Wet = FMath::Clamp(1.f - Smp.Dryness, 0.f, 1.f);
				Cm.Soil = FMath::Clamp(0.2f + 0.45f * Cm.Wet + 2.f * Smp.WaterBed + 0.5f * Smp.Lake - 0.35f * Smp.Sand, 0.f, 1.f);
				Cm.bCoast = Smp.Weight(EProcBiome::Beach) > 0.15f || (Hm < 6.f && Smp.Landness < 0.08f);
				Cm.bSouth = bSouth;
				for (int32 r = 0; r < EPlantRealm::Count; ++r)
				{
					Cm.Realm[r] = Realms[r];
				}
				for (int32 k : Near)
				{
					const FTreeKind& K = Kinds[k];
					if (Hm < K.MinH || Hm > K.MaxH)
					{
						continue;
					}
					const FPlantSpecies& Sp = AllSpecies[K.Species];
					const float F = ProcPlantSpecies::Fit(Sp, Cm);
					if (F < 0.05f)
					{
						continue;
					}
					const float W = F * F * FMath::Max(Sp.Abundance, 0.01f);
					Per[K.Look] += W;
					SizeSum += K.Look == 3 ? W * K.Size : 0.f;
					SpeciesW += W;
					SpeciesStems += W * Sp.StemsPerHa;
				}
			}
			if (SpeciesW > 0.f)
			{
				const float Woods = ProcForest::CanopyPer100m2(SpeciesStems / SpeciesW, Smp, WoodsSpacingM, WoodsFill) * FMath::Min(SpeciesW / 0.12f, 1.f) * 0.01f;
				const float KeptSize = Per[3] > 0.f ? FMath::Clamp(SizeSum / Per[3], 0.5f, 3.f) : 1.f;
				const float Expected = float(Woods * SquareM2);
				const bool bClump = Expected >= 2.5f;
				if (Rk >= (bClump ? FMath::Min(Expected / 6.f, 1.f) : FMath::Min(Expected, 1.f)))
				{
					continue;
				}
				const FVector Nrm = FVector(Smp.HeightCm - Gen.GetHeight(X + Step, Y), Smp.HeightCm - Gen.GetHeight(X, Y + Step), Step).GetSafeNormal();
				if (Nrm.Z < MaxSlopeCos)
				{
					continue;
				}
				const FProcGroundCover G = Gen.GetGroundCover(Smp, Nrm);
				if (Rg >= (1.f - G.Rock) * (1.f - G.Snow))
				{
					continue;
				}
				// Conifers, palms, broadleaf that keeps its leaves or loses them, as the species here are.
				const float Pick = Rc * SpeciesW;
				const int32 Look = Pick < Per[1] ? 1 : (Pick < Per[1] + Per[2] ? 2 : (Pick < Per[1] + Per[2] + Per[3] ? 3 : 0));
				const int32 Kind = Look == 3 ? (bClump ? 5 : 6) : (bClump ? (Look == 1 ? 1 : 0) : (Look == 1 ? 3 : (Look == 2 ? 4 : 2)));
				const int32 Variant = (FirstVariant + (Rv < 0.5f ? 0 : 1)) % NumVariants;
				const float Scale = FMath::Lerp(bClump ? 0.85f : 0.8f, bClump ? 1.2f : 1.25f, Rs) * (Look == 3 ? KeptSize : 1.f);
				R->PerMesh[Kind * NumVariants + Variant].Add(FTransform(FQuat(FVector::UpVector, Ryaw * 2.0 * PI), FVector(X, Y, Smp.HeightCm - 150.0),
					FVector(Scale, Scale, Scale * FMath::Lerp(0.9f, 1.12f, Rz))));
				++R->Count;
				continue;
			}
			for (const FTreeKind& K : Kinds)
			{
				if (K.Species != INDEX_NONE)
				{
					continue;
				}
				if (Hm < K.MinH || Hm > K.MaxH || Smp.Dryness < K.DryMin || Smp.Dryness > K.DryMax)
				{
					continue;
				}
				float Mult = 1.f;
				if (K.bBiomes)
				{
					float Match = 0.f;
					Mult = 0.f;
					for (int32 b = 0; b < ProcBiomeCount; ++b)
					{
						Mult += Smp.W[b] * K.Biome[b];
						Match += K.Biome[b] > 0.f ? Smp.W[b] : 0.f;
					}
					if (Match < K.MinBiome)
					{
						continue;
					}
				}
				if (K.Look == 2)
				{
					Mult *= Gen.PalmClimate(X); // (palms only near the equator)
				}
				if (K.bClimate)
				{
					Mult *= ProcForest::ClimateFit(Gen, K.MinTempC, K.MaxTempC, X, Hm); // (each in its own climate)
				}
				Per[K.Look] += K.PerM2 * Mult;
				SizeSum += K.Look == 3 ? K.PerM2 * Mult * K.Size : 0.f;
			}
			// As thick as the trees' own woods (thicker deep in them), and of the same kinds: palms as the table has them,
			// the rest evergreen or broadleaf by the height of the ground (ProcForest).
			const float TablePer = Per[0] + Per[1] + Per[2] + Per[3];
			const float KeptSize = Per[3] > 0.f ? FMath::Clamp(SizeSum / Per[3], 0.5f, 3.f) : 1.f;
			if (TablePer <= 0.f)
			{
				continue;
			}
			const float Woods = ProcForest::CanopyPer100m2(TablePer * 1e4f, Smp, WoodsSpacingM, WoodsFill) * 0.01f;
			const float Leafy = Per[0] + Per[1] + Per[3];
			const float Broad = Per[0] + Per[3];
			// (old tables: the evergreens as often as the table has them)
			const bool bEvergreen = Broad <= 0.f || (Per[1] > 0.f && FMath::Frac(Rc * 13.7f + Rv * 3.1f) * Leafy < Per[1]);
			const float KeepShare = Broad > 0.f ? Per[3] / Broad : 0.f; // (of the broad-leaved ones, those that keep their leaves)
			Per[0] = bEvergreen ? 0.f : Leafy * (1.f - KeepShare);
			Per[3] = bEvergreen ? 0.f : Leafy * KeepShare;
			Per[1] = bEvergreen ? Leafy : 0.f;
			const float Expected = float(Woods * SquareM2);
			// Thick woods: a clump of crowns stands for a square's worth of trees. Elsewhere: one tree, as often as there is one.
			const bool bClump = Expected >= 2.5f;
			if (Rk >= (bClump ? FMath::Min(Expected / 6.f, 1.f) : FMath::Min(Expected, 1.f)))
			{
				continue;
			}
			const FVector Nrm = FVector(Smp.HeightCm - Gen.GetHeight(X + Step, Y), Smp.HeightCm - Gen.GetHeight(X, Y + Step), Step).GetSafeNormal();
			if (Nrm.Z < MaxSlopeCos)
			{
				continue;
			}
			const FProcGroundCover G = Gen.GetGroundCover(Smp, Nrm);
			if (Rg >= (1.f - G.Rock) * (1.f - G.Snow))
			{
				continue;
			}
			const float Total = FMath::Max(Per[0] + Per[1] + Per[2] + Per[3], 1e-9f);
			const float Pick = Rc * Total;
			const int32 Look = Pick < Per[1] ? 1 : (Pick < Per[1] + Per[2] ? 2 : (Pick < Per[1] + Per[2] + Per[3] ? 3 : 0));
			const int32 Kind = Look == 3 ? (bClump ? 5 : 6) : (bClump ? (Look == 1 ? 1 : 0) : (Look == 1 ? 3 : (Look == 2 ? 4 : 2)));
			// (Two of the variants in any one cell: half as many components to draw, and stands of like trees.)
			const int32 Variant = (FirstVariant + (Rv < 0.5f ? 0 : 1)) % NumVariants;
			const float Scale = FMath::Lerp(bClump ? 0.85f : 0.8f, bClump ? 1.2f : 1.25f, Rs) * (Look == 3 ? KeptSize : 1.f);
			R->PerMesh[Kind * NumVariants + Variant].Add(FTransform(FQuat(FVector::UpVector, Ryaw * 2.0 * PI), FVector(X, Y, Smp.HeightCm - 150.0),
				FVector(Scale, Scale, Scale * FMath::Lerp(0.9f, 1.12f, Rz))));
			++R->Count;
		}
	}
	return R;
}

UInstancedStaticMeshComponent* FOceanFarTrees::Acquire(int32 MeshIndex)
{
	TArray<UInstancedStaticMeshComponent*>& Spare = Pool[MeshIndex];
	while (Spare.Num() > 0)
	{
		UInstancedStaticMeshComponent* C = Spare.Pop();
		if (IsValid(C))
		{
			C->SetVisibility(true);
			return C;
		}
	}
	AActor* A = Owner.Get();
	UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(A, NAME_None, RF_Transient);
	C->SetStaticMesh(Meshes[MeshIndex].Get());
	C->SetMobility(EComponentMobility::Movable);
	C->SetUsingAbsoluteLocation(true);
	C->SetUsingAbsoluteRotation(true);
	C->SetUsingAbsoluteScale(true);
	C->SetCanEverAffectNavigation(false);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCastShadow(true);
	C->bAffectDistanceFieldLighting = false;
	// Tens of thousands of them, each a few pixels: kept out of the ray tracing scene and Lumen's surface cache, which
	// otherwise cost more than drawing them (they are still lit, and cast shadows).
	C->bVisibleInRayTracing = false;
	C->bAffectDynamicIndirectLighting = false;
	C->bReceivesDecals = false;
	C->SetCastContactShadow(false);
	C->SetWorldPositionOffsetDisableDistance(1);
	C->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
	C->SetCullDistances(0, int32(FMath::Min(LastReachCm, 2.0e9)));
	C->SetupAttachment(A->GetRootComponent());
	C->RegisterComponent();
	Keep.Add(C);
	return C;
}

void FOceanFarTrees::Free(FCell& Cell)
{
	for (int32 m = 0; m < Cell.Components.Num(); ++m)
	{
		UInstancedStaticMeshComponent* C = Cell.Components[m];
		if (IsValid(C))
		{
			Instances -= C->GetInstanceCount();
			C->ClearInstances();
			C->SetVisibility(false);
			Pool[m].Add(C);
		}
	}
	Cell.Components.Reset();
}

void FOceanFarTrees::Cut(FCell& Cell, const FVector& View, bool bForce)
{
	Cell.CutView = View;
	if (!Cell.Result.IsValid())
	{
		return;
	}
	Cell.Components.SetNumZeroed(NumMeshes);
	Cell.Kept.SetNumZeroed(NumMeshes);
	Cell.Sum.SetNumZeroed(NumMeshes);
	// Those further from the view than where the trees stop (less the overlap); measured from about where the crowns are.
	const double Inner = InnerCm();
	const double Inner2 = Inner * Inner;
	TArray<FTransform> Kept;
	for (int32 m = 0; m < NumMeshes; ++m)
	{
		const TArray<FTransform>& All = Cell.Result->PerMesh[m];
		Kept.Reset();
		uint32 Sum = 0;
		for (int32 i = 0; i < All.Num(); ++i)
		{
			if (FVector::DistSquared(All[i].GetLocation() + FVector(0.0, 0.0, 1000.0), View) >= Inner2)
			{
				Kept.Add(All[i]);
				Sum += uint32(i) * 2654435761u + 1u;
			}
		}
		if (!bForce && Kept.Num() == Cell.Kept[m] && Sum == Cell.Sum[m])
		{
			continue;
		}
		UInstancedStaticMeshComponent*& C = Cell.Components[m];
		if (Kept.Num() == 0)
		{
			if (IsValid(C))
			{
				Instances -= C->GetInstanceCount();
				C->ClearInstances();
				C->SetVisibility(false);
				Pool[m].Add(C);
			}
			C = nullptr;
		}
		else
		{
			if (!IsValid(C))
			{
				C = Acquire(m);
				C->SetWorldLocation(FVector(All[0].GetLocation().X, All[0].GetLocation().Y, 0.0));
			}
			else
			{
				Instances -= C->GetInstanceCount();
				C->ClearInstances();
			}
			C->AddInstances(Kept, false, true);
			Instances += Kept.Num();
		}
		Cell.Kept[m] = Kept.Num();
		Cell.Sum[m] = Sum;
	}
}

void FOceanFarTrees::Update(const FVector& View, double RenderDistanceCm)
{
	AActor* A = Owner.Get();
	if (!A || !Gen.IsValid() || Meshes.Num() == 0)
	{
		return;
	}
	const double Reach = FMath::Min(RenderDistanceCm, MaxReachCm);
	if (Reach != LastReachCm)
	{
		// (Each clump past the render distance is dropped by its component, as the land there is not drawn.)
		LastReachCm = Reach;
		LastView = FVector(1e30);
		for (TPair<FIntPoint, FCell>& It : Cells)
		{
			for (UInstancedStaticMeshComponent* C : It.Value.Components)
			{
				if (IsValid(C))
				{
					C->SetCullDistances(0, int32(FMath::Min(Reach, 2.0e9)));
				}
			}
		}
	}

	// Finished cells, put out round the view as it is now.
	int32 Applied = 0;
	for (auto It = Pending.CreateIterator(); It && Applied < MaxAppliesPerFrame; ++It)
	{
		if (!It->Value.IsCompleted())
		{
			continue;
		}
		TSharedPtr<FCellResult> Result = It->Value.GetResult();
		const FIntPoint Key = It->Key;
		It.RemoveCurrent();
		if (FCell* Cell = Cells.Find(Key))
		{
			Cell->Result = Result;
			Cut(*Cell, View, true);
			++Applied;
		}
	}

	// The cut round the view moves with it, through the cells it passes through.
	const double Inner = InnerCm();
	for (TPair<FIntPoint, FCell>& It : Cells)
	{
		FCell& Cell = It.Value;
		if (!Cell.Result.IsValid() || Cell.Result->Count == 0 || FVector::DistSquared(View, Cell.CutView) < RecutCm * RecutCm)
		{
			continue;
		}
		const FVector2D Min(It.Key.X * CellCm, It.Key.Y * CellCm);
		const FBox2D Box(Min, Min + FVector2D(CellCm, CellCm));
		const double Near = FMath::Sqrt(Box.ComputeSquaredDistanceToPoint(FVector2D(View)));
		bool bWasCut = false;
		for (int32 m = 0; m < Cell.Kept.Num() && !bWasCut; ++m)
		{
			bWasCut = Cell.Kept[m] < Cell.Result->PerMesh[m].Num();
		}
		if (Near < Inner + RecutCm * 2.0 || bWasCut)
		{
			Cut(Cell, View, false);
		}
		else
		{
			Cell.CutView = View;
		}
	}

	// Which cells are in reach: look them over again when the view has moved on.
	if (FVector::DistSquared(View, LastView) > RescanCm * RescanCm)
	{
		LastView = View;
		const FVector2D V2(View);
		const double Drop = Reach + CellCm;
		for (auto It = Cells.CreateIterator(); It; ++It)
		{
			const FVector2D Min(It.Key().X * CellCm, It.Key().Y * CellCm);
			const FBox2D Box(Min, Min + FVector2D(CellCm, CellCm));
			if (Box.ComputeSquaredDistanceToPoint(V2) > Drop * Drop)
			{
				Free(It.Value());
				Pending.Remove(It.Key());
				It.RemoveCurrent();
			}
		}
		Queue.Reset();
		if (Reach > InnerCm())
		{
			const int32 N = FMath::CeilToInt32(Reach / CellCm) + 1;
			const FIntPoint At(FMath::FloorToInt32(View.X / CellCm), FMath::FloorToInt32(View.Y / CellCm));
			for (int32 y = -N; y <= N; ++y)
			{
				for (int32 x = -N; x <= N; ++x)
				{
					const FIntPoint Key = At + FIntPoint(x, y);
					if (Cells.Contains(Key))
					{
						continue;
					}
					const FVector2D Min(Key.X * CellCm, Key.Y * CellCm);
					const FBox2D Box(Min, Min + FVector2D(CellCm, CellCm));
					if (Box.ComputeSquaredDistanceToPoint(V2) <= Reach * Reach)
					{
						Queue.Add(Key);
					}
				}
			}
			// Nearest first.
			Queue.Sort([&V2](const FIntPoint& L, const FIntPoint& R)
			{
				return FVector2D::DistSquared(V2, (FVector2D(L) + 0.5) * CellCm) > FVector2D::DistSquared(V2, (FVector2D(R) + 0.5) * CellCm);
			});
		}
	}
	while (Queue.Num() > 0 && Pending.Num() < MaxTasks)
	{
		const FIntPoint Key = Queue.Pop(EAllowShrinking::No);
		Cells.Add(Key);
		TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> GenPtr = Gen;
		TSharedRef<const TArray<FTreeKind>, ESPMode::ThreadSafe> KindsRef = Kinds;
		const float Spacing = WoodsSpacingM, Fill = WoodsFill;
		Pending.Add(Key, UE::Tasks::Launch(UE_SOURCE_LOCATION, [GenPtr, KindsRef, Key, Spacing, Fill]() { return BuildCell(*GenPtr, *KindsRef, Key, Spacing, Fill); }));
		bReported = false;
	}
	if (!bReported && Queue.Num() == 0 && Pending.Num() == 0)
	{
		bReported = true;
		int32 Wooded = 0;
		for (const TPair<FIntPoint, FCell>& It : Cells)
		{
			Wooded += It.Value.Result.IsValid() && It.Value.Result->Count > 0 ? 1 : 0;
		}
		UE_LOG(LogOceanFarTrees, Verbose, TEXT("Far trees ready: %d cells in reach (%d wooded), %d clumps shown, out to %.1f km"), Cells.Num(), Wooded, Instances, Reach / 100000.0);
	}
}

bool FOceanFarTrees::IsSettled() const
{
	return Meshes.Num() == 0 || (Pending.Num() == 0 && Queue.Num() == 0 && LastView.X < 1e29);
}

void FOceanFarTrees::Release()
{
	auto Kill = [this](UInstancedStaticMeshComponent* C)
	{
		if (IsValid(C))
		{
			Keep.Remove(C);
			C->DestroyComponent();
		}
	};
	for (TPair<FIntPoint, FCell>& It : Cells)
	{
		for (UInstancedStaticMeshComponent* C : It.Value.Components)
		{
			Kill(C);
		}
	}
	for (TArray<UInstancedStaticMeshComponent*>& Spare : Pool)
	{
		for (UInstancedStaticMeshComponent* C : Spare)
		{
			Kill(C);
		}
		Spare.Reset();
	}
	Cells.Reset();
	Pending.Reset();
	Queue.Reset();
	Instances = 0;
	LastView = FVector(1e30);
}
