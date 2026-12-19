#include "OceanSettlements.h"

#include "OceanBuildingKit.h"
#include "ProcWorldGenerator.h"
#include "ProcWorldNoise.h"
#include "Async/ParallelFor.h"
#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogOceanSettlements, Log, All);

namespace
{
	/** Why squares have no settlement (for -run=OceanWorld -TownStats). */
	enum EWhy : int32
	{
		WhyCells, WhyOutside, WhyChance, WhyNoLand, WhyNoSea, WhyTried, WhyCrossing, WhyLow, WhyCoast, WhyInland, WhyFlat, WhyHigh,
		WhyHabitat, WhyFound, WhySame, WhyBigger, WhyStart, WhyKept, WhyCount
	};
	std::atomic<int32> GWhy[4][WhyCount];
	void Count(EOceanSettlementTier T, EWhy W) { GWhy[FMath::Clamp(int32(T), 0, 3)][W].fetch_add(1, std::memory_order_relaxed); }
}

FString OceanSettlements::DebugCounters()
{
	static const TCHAR* Names[] = { TEXT("squares"), TEXT("outside"), TEXT("chance"), TEXT("no land"), TEXT("no sea"), TEXT("spots tried"), TEXT("no crossing"),
		TEXT("low"), TEXT("no coast"), TEXT("inland"), TEXT("not flat"), TEXT("too high"), TEXT("not habitable"), TEXT("found"), TEXT("same kind near"),
		TEXT("bigger near"), TEXT("start near"), TEXT("kept") };
	FString Out;
	for (int32 t = 0; t < 4; ++t)
	{
		Out += FString::Printf(TEXT("\n  %-8s"), FOceanSettlement::TierName(EOceanSettlementTier(t)));
		for (int32 w = 0; w < WhyCount; ++w)
		{
			Out += FString::Printf(TEXT(" %s %d,"), Names[w], GWhy[t][w].load());
		}
	}
	return Out;
}

using namespace OceanBuildings;

namespace
{
	/** How each tier is placed. */
	struct FTierRules
	{
		double CellCm;        // one at most per square this wide
		float Chance;         // the share of squares (with land) that have one
		double RadiusCm;      // how far round its middle it reaches
		double CoreCm;        // the flat middle it needs (radius)
		double MaxRangeCm;    // how much the ground may rise and fall over that
		double CoastCm;       // how far from a candidate spot the sea is looked for
		bool bNeedCoast;
		float InlandChance;   // with no sea near: the chance it settles there anyway
		double MaxHeightCm;
		double KeepFromBiggerCm;
		int32 Tries;
		double KeepSameCm;    // from another of the same tier (the one with the higher priority stays)
	};
	const FTierRules& Rules(EOceanSettlementTier T)
	{
		static const FTierRules R[] = {
			{ 450000.0, 0.55f, 9500.0, 3500.0, 450.0, 40000.0, false, 0.4f, 4500.0, 180000.0, 18, 250000.0 },
			{ 1100000.0, 0.6f, 17000.0, 6000.0, 650.0, 55000.0, false, 0.3f, 4500.0, 400000.0, 22, 600000.0 },
			{ 3200000.0, 0.6f, 29000.0, 9000.0, 1100.0, 70000.0, true, 0.f, 3500.0, 1200000.0, 26, 1500000.0 },
			{ 9000000.0, 0.65f, 46000.0, 14000.0, 1500.0, 90000.0, true, 0.f, 3000.0, 0.0, 30, 4000000.0 },
		};
		return R[FMath::Clamp(int32(T), 0, 3)];
	}

	FIntPoint CellAt(EOceanSettlementTier T, double X, double Y)
	{
		const double C = Rules(T).CellCm;
		return FIntPoint(FMath::FloorToInt32(X / C), FMath::FloorToInt32(Y / C));
	}

	FVector2D Perp(const FVector2D& V) { return FVector2D(-V.Y, V.X); }

	/** A turned rectangle (2D), for keeping pieces apart. */
	struct FObb2
	{
		FVector2D C = FVector2D::ZeroVector, Ax = FVector2D(1, 0), H = FVector2D::ZeroVector;
		bool Overlaps(const FObb2& O) const
		{
			const FVector2D Axes[4] = { Ax, Perp(Ax), O.Ax, Perp(O.Ax) };
			const FVector2D D = O.C - C;
			for (const FVector2D& A : Axes)
			{
				const double Ra = H.X * FMath::Abs(FVector2D::DotProduct(Ax, A)) + H.Y * FMath::Abs(FVector2D::DotProduct(Perp(Ax), A));
				const double Rb = O.H.X * FMath::Abs(FVector2D::DotProduct(O.Ax, A)) + O.H.Y * FMath::Abs(FVector2D::DotProduct(Perp(O.Ax), A));
				if (FMath::Abs(FVector2D::DotProduct(D, A)) > Ra + Rb)
				{
					return false;
				}
			}
			return true;
		}
	};
}

// ---------------------------------------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------------------------------------

FString OceanSettlements::MakeName(uint32 Seed, uint8 Style, EOceanSettlementTier Tier)
{
	FProcRandom Rng(Seed * 2246822519u + 3266489917u);
	auto Pick = [&Rng](std::initializer_list<const TCHAR*> L) { const int32 i = Rng.RangeInt(0, int32(L.size()) - 1); return FString(L.begin()[i]); };
	const bool bBig = Tier >= EOceanSettlementTier::Town;
	FString N;
	if (Style == 0)
	{
		// Warm lands: Spanish, Portuguese and French colonies.
		const FString Root = Pick({ TEXT("Mar"), TEXT("Bel"), TEXT("Cor"), TEXT("Sol"), TEXT("Ver"), TEXT("Cas"), TEXT("Mon"), TEXT("Val"), TEXT("Tor"), TEXT("Lor"),
			TEXT("Cal"), TEXT("Ser"), TEXT("Bon"), TEXT("Ros"), TEXT("Pal"), TEXT("Cam"), TEXT("Alb"), TEXT("Sav"), TEXT("Tre"), TEXT("Lun"), TEXT("Gual"), TEXT("Abr") });
		const FString Mid = Pick({ TEXT(""), TEXT(""), TEXT("a"), TEXT("e"), TEXT("i"), TEXT("en"), TEXT("ar"), TEXT("il"), TEXT("or") });
		const FString End = Pick({ TEXT("a"), TEXT("o"), TEXT("es"), TEXT("ena"), TEXT("ada"), TEXT("illa"), TEXT("eira"), TEXT("ito"), TEXT("ana"), TEXT("ero"), TEXT("elle"),
			TEXT("ine"), TEXT("ina"), TEXT("ais"), TEXT("ado") });
		const FString Word = Root + Mid + End;
		const int32 Kind = Rng.RangeInt(0, 9);
		if (Tier == EOceanSettlementTier::City)
		{
			N = (Kind < 4 ? TEXT("Puerto ") : (Kind < 7 ? TEXT("San ") : TEXT("Port "))) + Word;
		}
		else if (bBig || Kind < 4)
		{
			N = (Kind < 3 ? TEXT("San ") : (Kind < 6 ? TEXT("Santa ") : TEXT(""))) + Word;
		}
		else if (Tier == EOceanSettlementTier::Hamlet && Kind > 7)
		{
			N = TEXT("Playa ") + Word;
		}
		else
		{
			N = Word;
		}
	}
	else if (Style == 1)
	{
		// The temperate lands: English villages and market towns.
		const FString Root = Pick({ TEXT("Ash"), TEXT("Brook"), TEXT("Hal"), TEXT("Thorn"), TEXT("Elm"), TEXT("Brad"), TEXT("Wen"), TEXT("King"), TEXT("Mill"), TEXT("Red"),
			TEXT("Black"), TEXT("Fair"), TEXT("Long"), TEXT("Stan"), TEXT("Dun"), TEXT("Hart"), TEXT("Wool"), TEXT("Salt"), TEXT("Ox"), TEXT("Ald"), TEXT("Bram"),
			TEXT("Chil"), TEXT("Hem"), TEXT("Lyd"), TEXT("Sef"), TEXT("Wych"), TEXT("Har"), TEXT("Tew"), TEXT("Pen"), TEXT("Cran") });
		const FString End = Pick({ TEXT("ton"), TEXT("ham"), TEXT("ford"), TEXT("bury"), TEXT("wick"), TEXT("by"), TEXT("stead"), TEXT("mouth"), TEXT("port"), TEXT("field"),
			TEXT("combe"), TEXT("haven"), TEXT("ley"), TEXT("well"), TEXT("worth"), TEXT("bridge"), TEXT("minster"), TEXT("ing"), TEXT("cott"), TEXT("hithe") });
		const int32 Kind = Rng.RangeInt(0, 9);
		N = Root + End;
		if (Tier == EOceanSettlementTier::City && Kind < 5)
		{
			N = (Kind < 3 ? TEXT("Port ") : TEXT("New ")) + N;
		}
		else if (Tier == EOceanSettlementTier::Hamlet && Kind < 4)
		{
			N = Root + (Kind == 0 ? TEXT("'s Cove") : (Kind == 1 ? TEXT(" End") : (Kind == 2 ? TEXT(" Cross") : TEXT("cote"))));
		}
		else if (Tier == EOceanSettlementTier::Village && Kind == 0)
		{
			N = TEXT("Little ") + N;
		}
	}
	else
	{
		// The cold north: Scandinavian and Dutch.
		const FString Root = Pick({ TEXT("Hav"), TEXT("Sker"), TEXT("Grim"), TEXT("Bjor"), TEXT("Ulf"), TEXT("Nor"), TEXT("Fjel"), TEXT("Sval"), TEXT("Trond"), TEXT("Hel"),
			TEXT("Kald"), TEXT("Lys"), TEXT("Rav"), TEXT("Sten"), TEXT("Vin"), TEXT("Hald"), TEXT("Ost"), TEXT("Vester"), TEXT("Ekk"), TEXT("Mol"), TEXT("Ber"), TEXT("Fris"),
			TEXT("Gron"), TEXT("Hoorn"), TEXT("Zwol"), TEXT("Lek"), TEXT("Amer") });
		const FString End = Pick({ TEXT("vik"), TEXT("stad"), TEXT("havn"), TEXT("by"), TEXT("dal"), TEXT("holm"), TEXT("fjord"), TEXT("sund"), TEXT("nes"), TEXT("berg"),
			TEXT("dam"), TEXT("voort"), TEXT("oog"), TEXT("wijk"), TEXT("heim"), TEXT("sand"), TEXT("vag"), TEXT("kirk") });
		const int32 Kind = Rng.RangeInt(0, 9);
		N = Root + End;
		if (Tier == EOceanSettlementTier::City && Kind < 5)
		{
			N = (Kind < 3 ? TEXT("Nieuw ") : TEXT("Fort ")) + N;
		}
	}
	return N;
}

const TCHAR* FOceanSettlement::TierName(EOceanSettlementTier T)
{
	switch (T)
	{
	case EOceanSettlementTier::Hamlet: return TEXT("hamlet");
	case EOceanSettlementTier::Village: return TEXT("village");
	case EOceanSettlementTier::Town: return TEXT("town");
	default: return TEXT("city");
	}
}

FString FOceanSettlement::Describe() const
{
	return FString::Printf(TEXT("%s, a %s"), *Name, TierName(Tier));
}

// ---------------------------------------------------------------------------------------------------------
// Clearings
// ---------------------------------------------------------------------------------------------------------

void FOceanSettlementLayout::IndexClearings()
{
	Grid.Reset();
	constexpr double MaxPad = 500.0;
	for (int32 i = 0; i < Clearings.Num(); ++i)
	{
		const FOceanClearing& C = Clearings[i];
		const double Ex = FMath::Abs(C.Axis.X) * C.Half.X + FMath::Abs(C.Axis.Y) * C.Half.Y + MaxPad;
		const double Ey = FMath::Abs(C.Axis.Y) * C.Half.X + FMath::Abs(C.Axis.X) * C.Half.Y + MaxPad;
		const int32 X0 = FMath::FloorToInt32((C.Center.X - Ex) / GridCm), X1 = FMath::FloorToInt32((C.Center.X + Ex) / GridCm);
		const int32 Y0 = FMath::FloorToInt32((C.Center.Y - Ey) / GridCm), Y1 = FMath::FloorToInt32((C.Center.Y + Ey) / GridCm);
		for (int32 y = Y0; y <= Y1; ++y)
		{
			for (int32 x = X0; x <= X1; ++x)
			{
				Grid.FindOrAdd(FIntPoint(x, y)).Add(i);
			}
		}
	}
}

bool FOceanSettlementLayout::InClearing(const FVector2D& P, bool bAny, double Pad) const
{
	const TArray<int32>* List = Grid.Find(FIntPoint(FMath::FloorToInt32(P.X / GridCm), FMath::FloorToInt32(P.Y / GridCm)));
	if (!List)
	{
		return false;
	}
	for (int32 i : *List)
	{
		const FOceanClearing& C = Clearings[i];
		if ((bAny || C.Kind == 1) && C.Contains(P, Pad))
		{
			return true;
		}
	}
	return false;
}

// ---------------------------------------------------------------------------------------------------------
// Where they are
// ---------------------------------------------------------------------------------------------------------

FOceanSettlementMap::FOceanSettlementMap(const FProcWorldGenerator& InGen) : Gen(InGen)
{
}

double FOceanSettlementMap::CellCm(EOceanSettlementTier T)
{
	return Rules(T).CellCm;
}

int32 FOceanSettlementMap::NumKnown() const
{
	FReadScopeLock R(SiteLock);
	int32 N = 0;
	for (const auto& It : Sites)
	{
		N += It.Value.IsSet() ? 1 : 0;
	}
	return N;
}

bool FOceanSettlementMap::FindSite(uint64 Id, FOceanSettlement& Out, bool& bKnown) const
{
	FReadScopeLock R(SiteLock);
	const TOptional<FOceanSettlement>* Found = Sites.Find(Id);
	bKnown = Found != nullptr;
	if (Found && Found->IsSet())
	{
		Out = Found->GetValue();
		return true;
	}
	return false;
}

bool FOceanSettlementMap::SiteInCell(EOceanSettlementTier T, const FIntPoint& Cell, FOceanSettlement& Out) const
{
	const uint64 Id = OceanSettlements::MakeId(T, Cell);
	bool bKnown = false;
	bool bHas = FindSite(Id, Out, bKnown);
	if (bKnown)
	{
		return bHas;
	}
	// One thread works it out; the others wanting it wait for that.
	TSharedPtr<FCriticalSection, ESPMode::ThreadSafe> One;
	{
		FScopeLock Lock(&EvalLock);
		TSharedPtr<FCriticalSection, ESPMode::ThreadSafe>& Slot = Evaluating.FindOrAdd(Id);
		if (!Slot.IsValid())
		{
			Slot = MakeShared<FCriticalSection, ESPMode::ThreadSafe>();
		}
		One = Slot;
	}
	FScopeLock Lock(One.Get());
	bHas = FindSite(Id, Out, bKnown);
	if (bKnown)
	{
		return bHas;
	}
	FOceanSettlement S;
	const bool bOk = Evaluate(T, Cell, S);
	{
		FWriteScopeLock W(SiteLock);
		Sites.Add(Id, bOk ? TOptional<FOceanSettlement>(S) : TOptional<FOceanSettlement>());
	}
	if (bOk)
	{
		Out = S;
	}
	return bOk;
}

bool FOceanSettlementMap::Habitable(double Xcm, double Ycm, double Hcm) const
{
	if (FMath::Abs(Gen.GetLatitudeDeg(Xcm)) > 64.0 || Gen.PolarSnow(Xcm * 0.01, Ycm * 0.01) > 0.02 || Gen.MeanTempC(Xcm, Hcm * 0.01) < -2.f)
	{
		return false; // (nobody lives out on the polar snows)
	}
	const FProcWorldSample S = Gen.Sample(Xcm, Ycm);
	return S.Quicksand <= 0.f && S.Alpine < 0.2f && S.Weight(EProcBiome::Mountain) < 0.45f && S.Ice <= 0.f;
}

bool FOceanSettlementMap::CoastOf(const FVector2D& P, double SearchCm, FVector2D& OutShore, FVector2D& OutSeaDir) const
{
	constexpr int32 Dirs = 16;
	double Hit[Dirs];
	double Best = 1e30;
	int32 BestDir = -1;
	for (int32 d = 0; d < Dirs; ++d)
	{
		Hit[d] = 1e30;
		const FVector2D Dir(FMath::Cos(2.0 * PI * d / Dirs), FMath::Sin(2.0 * PI * d / Dirs));
		for (double Dist = 2500.0; Dist <= SearchCm; Dist *= 1.35)
		{
			const FVector2D Q = P + Dir * Dist;
			if (Gen.GetHeight(Q.X, Q.Y) < -60.0)
			{
				Hit[d] = Dist;
				break;
			}
		}
		if (Hit[d] < Best)
		{
			Best = Hit[d];
			BestDir = d;
		}
	}
	if (BestDir < 0)
	{
		return false;
	}
	// The sea's way: the nearest hits, averaged.
	FVector2D Sum = FVector2D::ZeroVector;
	for (int32 d = 0; d < Dirs; ++d)
	{
		if (Hit[d] < Best * 1.5)
		{
			Sum += FVector2D(FMath::Cos(2.0 * PI * d / Dirs), FMath::Sin(2.0 * PI * d / Dirs)) / Hit[d];
		}
	}
	OutSeaDir = Sum.GetSafeNormal();
	if (OutSeaDir.IsNearlyZero())
	{
		OutSeaDir = FVector2D(FMath::Cos(2.0 * PI * BestDir / Dirs), FMath::Sin(2.0 * PI * BestDir / Dirs));
	}
	// Where the shore is along it: the last ground above the waves.
	double Lo = 0.0, Hi = Best * 1.6;
	if (Gen.GetHeight(P.X + OutSeaDir.X * Hi, P.Y + OutSeaDir.Y * Hi) > 0.0)
	{
		return false; // (a little inlet the other way, not the open sea)
	}
	for (int32 i = 0; i < 12; ++i)
	{
		const double Mid = (Lo + Hi) * 0.5;
		const FVector2D Q = P + OutSeaDir * Mid;
		(Gen.GetHeight(Q.X, Q.Y) > 0.0 ? Lo : Hi) = Mid;
	}
	OutShore = P + OutSeaDir * Lo;
	// The open sea off it (the shelf here is very shallow, so: water most of the way out to 400 m), not a pond, and not frozen.
	int32 Wet = 0;
	for (double Out : { 6000.0, 12000.0, 25000.0, 40000.0 })
	{
		const FVector2D Off = OutShore + OutSeaDir * Out;
		if (Gen.SeaIceM(Off.X * 0.01, Off.Y * 0.01) > 0.0)
		{
			return false;
		}
		Wet += Gen.GetHeight(Off.X, Off.Y) < -40.0 ? 1 : 0;
	}
	return Wet >= 3;
}

bool FOceanSettlementMap::FlatEnough(const FVector2D& C, double RadiusCm, double MaxRangeCm, double& OutGround) const
{
	double Lo = 1e30, Hi = -1e30;
	auto Test = [&](const FVector2D& Q)
	{
		const double H = Gen.GetHeight(Q.X, Q.Y);
		Lo = FMath::Min(Lo, H);
		Hi = FMath::Max(Hi, H);
	};
	Test(C);
	for (int32 i = 0; i < 8; ++i)
	{
		const FVector2D Dir(FMath::Cos(PI * 0.25 * i), FMath::Sin(PI * 0.25 * i));
		Test(C + Dir * RadiusCm);
		Test(C + Dir * RadiusCm * 0.5);
	}
	OutGround = Gen.GetHeight(C.X, C.Y);
	return Lo > 80.0 && Hi - Lo <= MaxRangeCm;
}

void FOceanSettlementMap::Finish(EOceanSettlementTier T, const FIntPoint& Cell, uint32 Seed, FOceanSettlement& S) const
{
	S.Id = OceanSettlements::MakeId(T, Cell);
	S.Tier = T;
	S.Seed = Seed;
	S.RadiusCm = Rules(T).RadiusCm;
	S.TempC = Gen.MeanTempC(S.Center.X, S.Center.Z * 0.01);
	S.Style = uint8(S.TempC >= FProcWorldGenerator::WarmMinC ? EStyle::Colonial : (S.TempC >= FProcWorldGenerator::TemperateMinC ? EStyle::Timber : EStyle::Northern));
	S.Name = OceanSettlements::MakeName(Seed, S.Style, T);
}

bool FOceanSettlementMap::HomeSpot(FOceanSettlement& Out) const
{
	// The start's island always has a village on its shore, a little way off the meadow the player starts in.
	float Yaw = 0.f;
	const FVector Spawn3 = Gen.FindSpawnPoint(Yaw);
	const FVector2D Spawn(Spawn3);
	const FTierRules& R = Rules(EOceanSettlementTier::Village);
	for (double Ring : { 90000.0, 130000.0, 180000.0, 240000.0, 300000.0 })
	{
		for (int32 d = 0; d < 24; ++d)
		{
			const double A = 2.0 * PI * (d + 0.37) / 24.0;
			const FVector2D P = Spawn + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Ring;
			if (Gen.GetHeight(P.X, P.Y) < 150.0)
			{
				continue;
			}
			FVector2D Shore, SeaDir;
			if (!CoastOf(P, 50000.0, Shore, SeaDir))
			{
				continue;
			}
			const FVector2D C = Shore - SeaDir * (R.CoreCm + 2500.0);
			if (FVector2D::Distance(C, Spawn) < R.RadiusCm + 45000.0)
			{
				continue;
			}
			double Ground;
			if (!FlatEnough(C, R.CoreCm * 0.8, R.MaxRangeCm * 1.3, Ground) || !Habitable(C.X, C.Y, Ground))
			{
				continue;
			}
			Out.Center = FVector(C, Ground);
			Out.Shore = Shore;
			Out.SeaDir = SeaDir;
			Out.bCoastal = true;
			return true;
		}
	}
	return false;
}

bool FOceanSettlementMap::FindSpot(EOceanSettlementTier T, const FIntPoint& Cell, uint32 Seed, FOceanSettlement& Out) const
{
	const FTierRules& R = Rules(T);
	FProcRandom Rng(Seed ^ 0xA5A5F00Du);
	const double X0 = Cell.X * R.CellCm, Y0 = Cell.Y * R.CellCm;
	FVector2D Min, Max;
	const bool bBounded = Gen.GetWorldBoundsCm(Min, Max);
	auto Inside = [&](const FVector2D& P, double Margin)
	{
		return !bBounded || (P.X > Min.X + Margin && P.X < Max.X - Margin && P.Y > Min.Y + Margin && P.Y < Max.Y - Margin);
	};
	// A quick look over the square first, with the cheap height: where is land, and where is coast.
	constexpr int32 G = 8;
	float Hg[G][G];
	bool bLand = false, bSea = false;
	for (int32 j = 0; j < G; ++j)
	{
		for (int32 i = 0; i < G; ++i)
		{
			const double X = X0 + (i + 0.5) / G * R.CellCm, Y = Y0 + (j + 0.5) / G * R.CellCm;
			Hg[j][i] = Inside(FVector2D(X, Y), 0.0) ? Gen.MapHeightM(X, Y) : -100.f;
			bLand |= Hg[j][i] > 1.f;
			bSea |= Hg[j][i] < 0.f;
		}
	}
	if (!bLand)
	{
		// (Small islands between the samples: one look at the square's middle with the true height.)
		if (Gen.GetHeight(X0 + R.CellCm * 0.5, Y0 + R.CellCm * 0.5) < 150.0)
		{
			Count(T, WhyNoLand);
			return false;
		}
	}
	if (R.bNeedCoast && !bSea)
	{
		Count(T, WhyNoSea);
		return false;
	}
	// Candidates: on the coast between a land and a sea sample (found on the true shoreline when tried), and anywhere on land.
	struct FCand
	{
		FVector2D P, Sea;
		bool bCoast = false;
	};
	TArray<FCand> Cands;
	const double Step = R.CellCm / G;
	for (int32 j = 0; j < G; ++j)
	{
		for (int32 i = 0; i < G; ++i)
		{
			if (Hg[j][i] <= 1.f)
			{
				continue;
			}
			const FVector2D P(X0 + (i + 0.5) * Step, Y0 + (j + 0.5) * Step);
			bool bCoast = false;
			for (int32 n = 0; n < 4; ++n)
			{
				const int32 ii = i + (n == 0 ? 1 : (n == 1 ? -1 : 0)), jj = j + (n == 2 ? 1 : (n == 3 ? -1 : 0));
				if (ii >= 0 && jj >= 0 && ii < G && jj < G && Hg[jj][ii] < 0.f)
				{
					bCoast = true;
					FCand C;
					C.P = P;
					C.Sea = FVector2D(X0 + (ii + 0.5) * Step, Y0 + (jj + 0.5) * Step);
					C.bCoast = true;
					Cands.Add(C);
				}
			}
			if (!bCoast && Rng.Unit() < 0.25f)
			{
				FCand C;
				C.P = P + FVector2D(Rng.Range(-0.4f, 0.4f), Rng.Range(-0.4f, 0.4f)) * Step;
				Cands.Add(C);
			}
		}
	}
	if (!bLand)
	{
		FCand C;
		C.P = FVector2D(X0 + R.CellCm * 0.5, Y0 + R.CellCm * 0.5);
		Cands.Add(C);
	}
	for (int32 i = Cands.Num() - 1; i > 0; --i)
	{
		Cands.Swap(i, Rng.RangeInt(0, i));
	}
	const int32 Tries = FMath::Min(Cands.Num(), R.Tries);
	for (int32 t = 0; t < Tries; ++t)
	{
		Count(T, WhyTried);
		const float Inland = Rng.Unit();
		const float Along = Rng.Unit();
		FVector2D P = Cands[t].P;
		if (Cands[t].bCoast)
		{
			// The shore between the land sample and the sea sample (the samples can be kilometres apart), and a little inland of it.
			const FVector2D L0 = Cands[t].P, S0 = Cands[t].Sea;
			if (Gen.GetHeight(L0.X, L0.Y) > 50.0 && Gen.GetHeight(S0.X, S0.Y) < -30.0)
			{
				double Lo = 0.0, Hi = 1.0;
				for (int32 i = 0; i < 12; ++i)
				{
					const double Mid = (Lo + Hi) * 0.5;
					const FVector2D Q = FMath::Lerp(L0, S0, Mid);
					(Gen.GetHeight(Q.X, Q.Y) > 0.0 ? Lo : Hi) = Mid;
				}
				const FVector2D Dir = (S0 - L0).GetSafeNormal();
				P = FMath::Lerp(L0, S0, Lo) - Dir * (3000.0 + 4000.0 * Along);
			}
			else
			{
				Count(T, WhyCrossing);
			}
		}
		if (!Inside(P, R.RadiusCm))
		{
			Count(T, WhyOutside);
			continue;
		}
		if (Gen.GetHeight(P.X, P.Y) < 100.0)
		{
			// At sea or on the sand: step inland a little (the first ground found round it).
			bool bFound = false;
			for (int32 d = 0; d < 8 && !bFound; ++d)
			{
				for (double Dist : { 8000.0, 20000.0 })
				{
					const FVector2D Q = P + FVector2D(FMath::Cos(PI * 0.25 * d), FMath::Sin(PI * 0.25 * d)) * Dist;
					if (Gen.GetHeight(Q.X, Q.Y) > 200.0)
					{
						P = Q;
						bFound = true;
						break;
					}
				}
			}
			if (!bFound)
			{
				Count(T, WhyLow);
				continue;
			}
		}
		FVector2D Shore, SeaDir;
		const bool bCoastal = CoastOf(P, R.CoastCm, Shore, SeaDir);
		if (!bCoastal && R.bNeedCoast)
		{
			Count(T, WhyCoast);
			continue;
		}
		if (!bCoastal && Inland > R.InlandChance)
		{
			Count(T, WhyInland);
			continue;
		}
		// Its middle: inland of the shore by its flat core (or a little further, where the shore is steep).
		bool bOk = false;
		double Ground = 0.0;
		FVector2D C = P;
		if (bCoastal)
		{
			for (double Back : { 1.0, 1.5, 2.2, 3.0 })
			{
				C = Shore - SeaDir * (R.CoreCm * Back + 4000.0);
				if (FlatEnough(C, R.CoreCm, R.MaxRangeCm, Ground))
				{
					bOk = true;
					break;
				}
			}
		}
		else
		{
			bOk = FlatEnough(C, R.CoreCm, R.MaxRangeCm, Ground);
		}
		if (!bOk)
		{
			Count(T, WhyFlat);
			continue;
		}
		if (Ground > R.MaxHeightCm)
		{
			Count(T, WhyHigh);
			continue;
		}
		if (!Inside(C, R.RadiusCm) || !Habitable(C.X, C.Y, Ground))
		{
			Count(T, WhyHabitat);
			continue;
		}
		Count(T, WhyFound);
		Out.Center = FVector(C, Ground);
		Out.bCoastal = bCoastal;
		Out.Shore = bCoastal ? Shore : C;
		Out.SeaDir = bCoastal ? SeaDir : FVector2D::ZeroVector;
		return true;
	}
	return false;
}

bool FOceanSettlementMap::RawSite(EOceanSettlementTier T, const FIntPoint& Cell, FOceanSettlement& Out) const
{
	const uint64 Id = OceanSettlements::MakeId(T, Cell) ^ (1ull << 59);
	auto Find = [&](bool& bKnown)
	{
		FReadScopeLock R(SiteLock);
		const TOptional<FOceanSettlement>* Found = RawSites.Find(Id);
		bKnown = Found != nullptr;
		if (Found && Found->IsSet())
		{
			Out = Found->GetValue();
			return true;
		}
		return false;
	};
	bool bKnown = false;
	bool bHas = Find(bKnown);
	if (bKnown)
	{
		return bHas;
	}
	TSharedPtr<FCriticalSection, ESPMode::ThreadSafe> One;
	{
		FScopeLock Lock(&EvalLock);
		TSharedPtr<FCriticalSection, ESPMode::ThreadSafe>& Slot = Evaluating.FindOrAdd(Id);
		if (!Slot.IsValid())
		{
			Slot = MakeShared<FCriticalSection, ESPMode::ThreadSafe>();
		}
		One = Slot;
	}
	FScopeLock Lock(One.Get());
	bHas = Find(bKnown);
	if (bKnown)
	{
		return bHas;
	}
	const FProcDetailScope FullDetail(0.0);
	const FTierRules& R = Rules(T);
	const uint32 Seed = FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(Cell.X), uint32(Cell.Y), 0x5E770u + uint32(T) * 977u);
	FOceanSettlement S;
	bool bOk = true;
	FVector2D Min, Max;
	Count(T, WhyCells);
	if (Gen.GetWorldBoundsCm(Min, Max))
	{
		const double X0 = Cell.X * R.CellCm, Y0 = Cell.Y * R.CellCm;
		bOk = !(X0 + R.CellCm < Min.X || Y0 + R.CellCm < Min.Y || X0 > Max.X || Y0 > Max.Y);
	}
	if (bOk)
	{
		// The village on the start's island, or one by the chances of its square.
		const bool bHomeCell = T == EOceanSettlementTier::Village && Cell == CellAt(T, 0.0, 0.0);
		if (bHomeCell && HomeSpot(S))
		{
			S.bHome = true;
		}
		else
		{
			FProcRandom Rng(Seed);
			bOk = Rng.Unit() <= R.Chance;
			if (!bOk)
			{
				Count(T, WhyChance);
			}
			bOk = bOk && FindSpot(T, Cell, Seed, S);
		}
	}
	{
		FWriteScopeLock W(SiteLock);
		RawSites.Add(Id, bOk ? TOptional<FOceanSettlement>(S) : TOptional<FOceanSettlement>());
	}
	if (bOk)
	{
		Out = S;
	}
	return bOk;
}

bool FOceanSettlementMap::Evaluate(EOceanSettlementTier T, const FIntPoint& Cell, FOceanSettlement& Out) const
{
	const FProcDetailScope FullDetail(0.0);
	const FTierRules& R = Rules(T);
	const uint32 Seed = FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(Cell.X), uint32(Cell.Y), 0x5E770u + uint32(T) * 977u);
	if (!RawSite(T, Cell, Out))
	{
		return false;
	}
	if (!Out.bHome)
	{
		// Kept apart from its own kind: of two too close, the one with the higher priority stays (the start's village always).
		auto Priority = [&](const FIntPoint& C) { return FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(C.X), uint32(C.Y), 0x9A1u + uint32(T)); };
		const uint32 Mine = Priority(Cell);
		for (int32 dy = -1; dy <= 1; ++dy)
		{
			for (int32 dx = -1; dx <= 1; ++dx)
			{
				if (dx == 0 && dy == 0)
				{
					continue;
				}
				const FIntPoint Nc = Cell + FIntPoint(dx, dy);
				FOceanSettlement Nb;
				if (RawSite(T, Nc, Nb) && FVector2D::Distance(FVector2D(Nb.Center), FVector2D(Out.Center)) < R.KeepSameCm && (Nb.bHome || Priority(Nc) > Mine))
				{
					Count(T, WhySame);
					return false;
				}
			}
		}
		// Kept clear of the bigger ones (and of the start's village).
		if (R.KeepFromBiggerCm > 0.0)
		{
			for (int32 U = int32(T) + 1; U < int32(EOceanSettlementTier::Count); ++U)
			{
				const EOceanSettlementTier Tu = EOceanSettlementTier(U);
				const double Keep = R.KeepFromBiggerCm + Rules(Tu).RadiusCm;
				const FIntPoint C0 = CellAt(Tu, Out.Center.X - Keep, Out.Center.Y - Keep), C1 = CellAt(Tu, Out.Center.X + Keep, Out.Center.Y + Keep);
				for (int32 y = C0.Y; y <= C1.Y; ++y)
				{
					for (int32 x = C0.X; x <= C1.X; ++x)
					{
						FOceanSettlement Big;
						if (SiteInCell(Tu, FIntPoint(x, y), Big) && FVector2D::Distance(FVector2D(Big.Center), FVector2D(Out.Center)) < Keep)
						{
							Count(T, WhyBigger);
							return false;
						}
					}
				}
			}
		}
		// And from the start itself.
		float Yaw;
		const FVector Spawn = Gen.FindSpawnPoint(Yaw);
		if (FVector2D::Distance(FVector2D(Spawn), FVector2D(Out.Center)) < R.RadiusCm + 40000.0)
		{
			Count(T, WhyStart);
			return false;
		}
	}
	Count(T, WhyKept);
	Finish(T, Cell, Seed, Out);
	return true;
}

void FOceanSettlementMap::SitesIn(const FBox2D& Box, uint32 TierMask, TArray<FOceanSettlement>& Out) const
{
	for (int32 t = 0; t < int32(EOceanSettlementTier::Count); ++t)
	{
		if (!(TierMask & (1u << t)))
		{
			continue;
		}
		const EOceanSettlementTier T = EOceanSettlementTier(t);
		const FIntPoint C0 = CellAt(T, Box.Min.X, Box.Min.Y), C1 = CellAt(T, Box.Max.X, Box.Max.Y);
		const int64 NumCells = int64(C1.X - C0.X + 1) * int64(C1.Y - C0.Y + 1);
		if (NumCells > 20000)
		{
			continue; // (far too many to work out)
		}
		// Many squares (the map zoomed out): looked over side by side.
		const int32 Nx = C1.X - C0.X + 1;
		TArray<TOptional<FOceanSettlement>> Found;
		Found.SetNum(int32(NumCells));
		ParallelFor(int32(NumCells), [&](int32 i)
		{
			FOceanSettlement S;
			if (SiteInCell(T, FIntPoint(C0.X + i % Nx, C0.Y + i / Nx), S) && Box.IsInside(FVector2D(S.Center)))
			{
				Found[i] = MoveTemp(S);
			}
		}, NumCells < 8 ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);
		for (TOptional<FOceanSettlement>& F : Found)
		{
			if (F.IsSet())
			{
				Out.Add(MoveTemp(F.GetValue()));
			}
		}
	}
}

void FOceanSettlementMap::SitesTouching(const FBox2D& Box, TArray<FOceanSettlement>& Out) const
{
	for (int32 t = 0; t < int32(EOceanSettlementTier::Count); ++t)
	{
		const EOceanSettlementTier T = EOceanSettlementTier(t);
		const double Reach = Rules(T).RadiusCm;
		const FIntPoint C0 = CellAt(T, Box.Min.X - Reach, Box.Min.Y - Reach), C1 = CellAt(T, Box.Max.X + Reach, Box.Max.Y + Reach);
		for (int32 y = C0.Y; y <= C1.Y; ++y)
		{
			for (int32 x = C0.X; x <= C1.X; ++x)
			{
				FOceanSettlement S;
				if (SiteInCell(T, FIntPoint(x, y), S) && Box.ComputeSquaredDistanceToPoint(FVector2D(S.Center)) <= S.RadiusCm * S.RadiusCm)
				{
					Out.Add(MoveTemp(S));
				}
			}
		}
	}
}

bool FOceanSettlementMap::FindNearest(const FVector2D& From, uint32 TierMask, double MaxRadiusCm, FOceanSettlement& Out) const
{
	double Best = 1e300;
	bool bAny = false;
	for (double Rad = 300000.0; ; Rad = FMath::Min(Rad * 2.0, MaxRadiusCm))
	{
		TArray<FOceanSettlement> Found;
		SitesIn(FBox2D(From - FVector2D(Rad, Rad), From + FVector2D(Rad, Rad)), TierMask, Found);
		for (const FOceanSettlement& S : Found)
		{
			const double D = FVector2D::Distance(FVector2D(S.Center), From);
			if (D < Best)
			{
				Best = D;
				Out = S;
				bAny = true;
			}
		}
		if ((bAny && Best <= Rad) || Rad >= MaxRadiusCm)
		{
			break;
		}
	}
	return bAny;
}

bool FOceanSettlementMap::OpenForWoods(const TArray<FOceanSettlement>& Near, double Xcm, double Ycm)
{
	for (const FOceanSettlement& S : Near)
	{
		if (FVector2D::DistSquared(FVector2D(S.Center), FVector2D(Xcm, Ycm)) < FMath::Square(S.RadiusCm * 0.7))
		{
			return false;
		}
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------
// The layouts
// ---------------------------------------------------------------------------------------------------------

namespace
{
	struct FLane
	{
		FVector2D A, B;
		double Width = 500.0;
		bool bCobble = false;
	};
	struct FLot
	{
		int32 Mesh = 0;
		FVector2D P, Facing;
		double Prio = 0.0;
		double Gap = 0.0;
		bool bGarden = false;
	};

	/** Lays out one settlement: streets, then the special buildings, then houses along the streets from the middle out. */
	struct FPlanner
	{
		const FProcWorldGenerator& Gen;
		const FOceanSettlement& S;
		FOceanSettlementLayout& L;
		FProcRandom Rng;
		EStyle Style;
		FVector2D O, F, R;     // the plan's origin (the waterfront), inland, and across
		FVector2D Center2;
		TArray<FObb2> Taken;
		TArray<FObb2> LaneBoxes;
		TArray<FLane> Lanes;
		TArray<FLot> Lots;
		int32 Cap = 10;
		FVector2D WMin, WMax;
		bool bBounded = false;

		FPlanner(const FProcWorldGenerator& InGen, const FOceanSettlement& InS, FOceanSettlementLayout& InL)
			: Gen(InGen), S(InS), L(InL), Rng(InS.Seed * 747796405u + 2891336453u), Style(EStyle(InS.Style))
		{
			Center2 = FVector2D(S.Center);
			F = S.bCoastal ? -S.SeaDir : FVector2D(FMath::Cos(S.Seed * 0.001), FMath::Sin(S.Seed * 0.001));
			F = F.GetSafeNormal();
			R = Perp(F);
			const double Core = Rules(S.Tier).CoreCm;
			O = S.bCoastal ? S.Shore : Center2 - F * (Core + 2500.0);
			bBounded = Gen.GetWorldBoundsCm(WMin, WMax);
		}

		FVector2D W(double f, double r) const { return O + F * f + R * r; }
		double H(const FVector2D& P) const { return Gen.GetHeight(P.X, P.Y); }
		bool InWorld(const FVector2D& P) const { return !bBounded || (P.X > WMin.X && P.X < WMax.X && P.Y > WMin.Y && P.Y < WMax.Y); }
		static FQuat YawQ(const FVector2D& Dir) { return FQuat(FVector::UpVector, FMath::Atan2(Dir.Y, Dir.X)); }
		static FVector2D Turn(const FVector2D& V, double Deg)
		{
			const double A = FMath::DegreesToRadians(Deg);
			return FVector2D(V.X * FMath::Cos(A) - V.Y * FMath::Sin(A), V.X * FMath::Sin(A) + V.Y * FMath::Cos(A));
		}
		int32 Mesh(EKind K, int32 Variant = -1)
		{
			if (Variant < 0 && K == EKind::Cottage && Style == EStyle::Colonial)
			{
				// (Huts of boards under palm thatch only in the tropics.)
				Variant = S.TempC >= FProcWorldGenerator::TropicalMinC && Rng.Unit() < 0.5f ? 2 : Rng.RangeInt(0, 1);
			}
			return Find(K, Style, Variant < 0 ? Rng.RangeInt(0, NumVariants(K) - 1) : Variant);
		}

		void AddLane(double f0, double r0, double f1, double r1, double Width, bool bCobble)
		{
			FLane Ln;
			Ln.A = W(f0, r0);
			Ln.B = W(f1, r1);
			Ln.Width = Width;
			Ln.bCobble = bCobble;
			Lanes.Add(Ln);
			FObb2 B;
			B.C = (Ln.A + Ln.B) * 0.5;
			B.Ax = (Ln.B - Ln.A).GetSafeNormal();
			B.H = FVector2D((Ln.B - Ln.A).Size() * 0.5, Width * 0.5 + 40.0);
			LaneBoxes.Add(B);
		}
		/** A square, paved, Half across, at plan (f, r). */
		void AddSquare(double f, double r, double Half, bool bCobble)
		{
			const FVector2D C = W(f, r);
			FObb2 B;
			B.C = C;
			B.Ax = F;
			B.H = FVector2D(Half, Half);
			LaneBoxes.Add(B);
			// One flat, solid slab of paving: no more than a step above the ground at its lowest (where the ground rises
			// higher than that, it comes up through the paving), its sides down into the ground.
			const int32 Tile = Find(EKind::Plaza, Style, bCobble ? 0 : 1);
			double Lo = 1e30, Hi = -1e30;
			for (int32 i = -2; i <= 2; ++i)
			{
				for (int32 j = -2; j <= 2; ++j)
				{
					const double G = H(C + F * (i * Half * 0.47) + R * (j * Half * 0.47));
					Lo = FMath::Min(Lo, G);
					Hi = FMath::Max(Hi, G);
				}
			}
			if (Hi - Lo <= 40.0)
			{
				// Level ground: one solid slab, at most a step above it.
				const double Z = FMath::Max(Hi, 40.0) + 4.0;
				const double Thick = FMath::Max(Z - Lo + 80.0, 45.0);
				L.Placed.Add({ Tile, FTransform(YawQ(F), FVector(C, Z), FVector(2.0 * Half / 400.0, 2.0 * Half / 400.0, Thick / 45.0)) });
			}
			else
			{
				// On a slope: paving laid on the ground, square by square, as the lanes are.
				const int32 Lane = Find(bCobble ? EKind::LaneCobble : EKind::LaneDirt, Style, 0);
				for (double a = -Half + 150.0; a < Half; a += 300.0)
				{
					for (double b = -Half + 150.0; b < Half; b += 300.0)
					{
						LaneTile(Lane, C + F * a + R * b, F, 330.0, 330.0);
					}
				}
			}
			L.Clearings.Add({ C, F, FVector2D(Half, Half), 1 });
			Squares.Add(B);
		}
		TArray<FObb2> Squares;

		void LaneTile(int32 Tile, const FVector2D& P, const FVector2D& Dir, double Along, double Across)
		{
			if (!InWorld(P))
			{
				return;
			}
			const double G = H(P);
			if (G < 40.0)
			{
				return;
			}
			const FVector N = Gen.GetNormal(P.X, P.Y, 150.0);
			const FQuat Q = FQuat::FindBetweenNormals(FVector::UpVector, N) * YawQ(Dir);
			L.Placed.Add({ Tile, FTransform(Q, FVector(P, G + 4.0), FVector(Along / 400.0, Across / 400.0, 1.0)) });
		}

		/** Puts a mesh with its +X along Facing at P, on the ground: false if it does not fit there. */
		bool Place(int32 MeshIndex, const FVector2D& P, const FVector2D& Facing, double Margin, double MaxRange, bool bAvoidLanes, bool bTaken = true,
			double* OutFloor = nullptr, double FloorOverride = -1e30)
		{
			if (MeshIndex == INDEX_NONE)
			{
				return false;
			}
			const FMeshDef& D = Catalogue()[MeshIndex];
			const FVector2D Y = Perp(Facing);
			const FVector2D LC = D.Foot.GetCenter(), LH = D.Foot.GetExtent();
			FObb2 Box;
			Box.C = P + Facing * LC.X + Y * LC.Y;
			Box.Ax = Facing;
			Box.H = LH + FVector2D(Margin, Margin);
			for (const FObb2& T : Taken)
			{
				if (Box.Overlaps(T))
				{
					return false;
				}
			}
			if (bAvoidLanes)
			{
				for (const FObb2& T : LaneBoxes)
				{
					if (Box.Overlaps(T))
					{
						return false;
					}
				}
			}
			double Lo = 1e30, Hi = -1e30;
			for (int32 i = -1; i <= 1; ++i)
			{
				for (int32 j = -1; j <= 1; ++j)
				{
					const FVector2D Q = Box.C + Facing * (i * LH.X) + Y * (j * LH.Y);
					if (!InWorld(Q))
					{
						return false;
					}
					const double G = H(Q);
					Lo = FMath::Min(Lo, G);
					Hi = FMath::Max(Hi, G);
				}
			}
			if (FloorOverride <= -1e29 && (Lo < 110.0 || Hi - Lo > MaxRange))
			{
				return false;
			}
			const double Floor = FloorOverride > -1e29 ? FloorOverride : Hi + 8.0;
			const FQuat Q = YawQ(Facing);
			L.Placed.Add({ MeshIndex, FTransform(Q, FVector(P, Floor)) });
			if (bTaken)
			{
				FObb2 T = Box;
				T.H = LH;
				Taken.Add(T);
			}
			L.Clearings.Add({ Box.C, Facing, LH + FVector2D(60.0, 60.0), 1 });
			if (D.bBuilding)
			{
				++L.Buildings;
			}
			if (D.bDoor && D.bBuilding)
			{
				// Steps up to the door where the floor stands high over the ground.
				const FVector2D Front = P + Facing * (D.Door.X - 30.0) + Y * D.Door.Y;
				const double Foot = H(Front + Facing * 110.0);
				if (Floor - Foot > 38.0)
				{
					const double Z = Foot - 4.0;
					const double Sc = FMath::Clamp((Floor - Z) / 100.0, 0.3, 3.0);
					L.Placed.Add({ Find(EKind::Steps, Style, 0), FTransform(Q, FVector(Front, Floor - 100.0 * Sc), FVector(1.0, 1.0, Sc)) });
				}
			}
			if (OutFloor)
			{
				*OutFloor = Floor;
			}
			return true;
		}

		/** Lots along one side of a lane (Side +1: to its left as it runs from A to B). */
		void LotsAlong(const FLane& Ln, double Side, TFunctionRef<EKind(const FVector2D&)> PickKind, double PrioBias = 0.0)
		{
			const FVector2D D = (Ln.B - Ln.A).GetSafeNormal();
			const double Len = (Ln.B - Ln.A).Size();
			const FVector2D N = Perp(D) * Side;
			double t = Rng.Range(150.f, 450.f);
			while (t < Len - 300.0)
			{
				const FVector2D Here = Ln.A + D * t;
				const EKind K = PickKind(Here);
				const int32 M = Mesh(K);
				if (M == INDEX_NONE)
				{
					break;
				}
				const FMeshDef& Def = Catalogue()[M];
				const double Wd = Def.Foot.Max.Y - Def.Foot.Min.Y;
				const bool bTerrace = K == EKind::Townhouse;
				const double Setback = bTerrace ? 60.0 : (K == EKind::House ? Rng.Range(180.f, 360.f) : Rng.Range(250.f, 550.f));
				const double Gap = bTerrace ? 30.0 : (K == EKind::House ? Rng.Range(250.f, 550.f) : Rng.Range(400.f, 900.f));
				FLot Lot;
				Lot.Mesh = M;
				const double Jitter = (K == EKind::Cottage && S.Tier <= EOceanSettlementTier::Village) ? Rng.Range(-7.f, 7.f) : 0.0;
				Lot.Facing = Turn(-N, Jitter);
				Lot.P = Ln.A + D * (t + Wd * 0.5) + N * (Ln.Width * 0.5 + Setback + Def.Foot.Max.X);
				Lot.Prio = FVector2D::Distance(Lot.P, Center2) * Rng.Range(0.85f, 1.15f) + PrioBias;
				Lot.Gap = FMath::Min(Gap, 200.0);
				Lot.bGarden = K == EKind::Cottage && S.Tier <= EOceanSettlementTier::Village;
				Lots.Add(Lot);
				t += Wd + Gap;
			}
		}

		/** Places the lots, the nearest the middle first, until Cap buildings stand. */
		void BuildLots()
		{
			Lots.Sort([](const FLot& A, const FLot& B) { return A.Prio < B.Prio; });
			for (const FLot& Lot : Lots)
			{
				if (L.Buildings >= Cap)
				{
					break;
				}
				const FMeshDef& Def = Catalogue()[Lot.Mesh];
				const double Range = Def.Kind == EKind::Cottage ? 170.0 : 220.0;
				if (Place(Lot.Mesh, Lot.P, Lot.Facing, Lot.Gap * 0.45, Range, true) && Lot.bGarden)
				{
					Garden(Lot.P, Lot.Facing, Def);
				}
			}
		}

		/** A fenced garden behind a cottage. */
		void Garden(const FVector2D& P, const FVector2D& Facing, const FMeshDef& Def)
		{
			if (Rng.Unit() < 0.35f)
			{
				return;
			}
			const EKind FenceKind = Style == EStyle::Northern ? EKind::Fence : (Style == EStyle::Colonial ? EKind::Picket : (Rng.Unit() < 0.5f ? EKind::StoneWall : EKind::Fence));
			const int32 Fm = Find(FenceKind, Style, 0);
			const FVector2D Y = Perp(Facing);
			const double Back = Def.Foot.Min.X - 100.0, Depth = 900.0;
			const double Half = Def.Foot.Max.Y + 100.0;
			const int32 Along = FMath::Max(1, FMath::RoundToInt32(Depth / 300.0));
			const int32 Across = FMath::Max(1, FMath::RoundToInt32(2.0 * Half / 300.0));
			const double Seg = 300.0;
			auto Put = [&](const FVector2D& At, const FVector2D& Dir)
			{
				// (A fence runs along its Y: Dir is the way it runs.)
				const FVector2D Fx = -Perp(Dir);
				if (!InWorld(At) || H(At) < 60.0)
				{
					return;
				}
				FObb2 B;
				B.C = At;
				B.Ax = Fx;
				B.H = FVector2D(30.0, 150.0);
				for (const FObb2& T : Taken)
				{
					if (B.Overlaps(T))
					{
						return;
					}
				}
				for (const FObb2& T : LaneBoxes)
				{
					if (B.Overlaps(T))
					{
						return;
					}
				}
				const FVector N = Gen.GetNormal(At.X, At.Y, 150.0);
				L.Placed.Add({ Fm, FTransform(FQuat::FindBetweenNormals(FVector::UpVector, N) * YawQ(Fx), FVector(At, H(At) - 3.0)) });
				L.Clearings.Add({ At, Fx, FVector2D(40.0, 150.0), 0 });
			};
			for (int32 s = 0; s < 2; ++s)
			{
				const double Sy = s == 0 ? -Half : Half;
				for (int32 i = 0; i < Along; ++i)
				{
					Put(P + Facing * (Back - (i + 0.5) * Seg) + Y * Sy, Facing);
				}
			}
			for (int32 i = 0; i < Across; ++i)
			{
				Put(P + Facing * (Back - Along * Seg) + Y * (-Half + (i + 0.5) * (2.0 * Half / Across)), Y);
			}
			// Something in the yard.
			if (Rng.Unit() < 0.5f)
			{
				const EKind Prop = Style == EStyle::Colonial ? EKind::Barrels : (Rng.Unit() < 0.5f ? EKind::Haystack : EKind::Crates);
				Place(Find(Prop, Style, 0), P + Facing * (Back - Depth * 0.5) + Y * (Half * 0.4), Turn(Facing, Rng.Range(0.f, 360.f)), 20.0, 150.0, true);
			}
		}

		/** A special building at plan (f, r) facing Dir (or failing that, a little to either side). */
		bool Special(EKind K, double f, double r, const FVector2D& Dir, int32 Variant = -1, double* OutFloor = nullptr)
		{
			const int32 M = Mesh(K, Variant);
			for (double Back : { 0.0, 900.0, 1800.0 })
			{
				for (double Shift : { 0.0, 700.0, -700.0, 1400.0, -1400.0, 2300.0, -2300.0 })
				{
					const FVector2D P = W(f, r) + Perp(Dir) * Shift - Dir * Back;
					if (Place(M, P, Dir, 120.0, K == EKind::Windmill ? 300.0 : 260.0, true, true, OutFloor))
					{
						return true;
					}
				}
			}
			return false;
		}

		/** A building fronting a lane at its point T (cm from A), Side as LotsAlong. */
		bool OnLane(EKind K, int32 LaneIndex, double T, double Side, double Setback = 200.0, int32 Variant = -1)
		{
			if (!Lanes.IsValidIndex(LaneIndex))
			{
				return false;
			}
			const FLane& Ln = Lanes[LaneIndex];
			const FVector2D D = (Ln.B - Ln.A).GetSafeNormal();
			const FVector2D N = Perp(D) * Side;
			const int32 M = Mesh(K, Variant);
			if (M == INDEX_NONE)
			{
				return false;
			}
			const FMeshDef& Def = Catalogue()[M];
			for (double Shift : { 0.0, 800.0, -800.0, 1600.0, -1600.0 })
			{
				const FVector2D P = Ln.A + D * (T + Shift) + N * (Ln.Width * 0.5 + Setback + Def.Foot.Max.X);
				if (Place(M, P, -N, 150.0, 260.0, true))
				{
					return true;
				}
			}
			return false;
		}

		/** A pier out from the shore at plan r: its root where the ground falls to the waves. */
		void Pier(double r, int32 MaxSegments)
		{
			if (!S.bCoastal)
			{
				return;
			}
			// From out at sea, walk inland to where the shore is.
			double Root = -1e30;
			for (double f = -6000.0; f < 15000.0; f += 150.0)
			{
				const double G = H(W(f, r));
				if (f <= -6000.0 && G > -40.0)
				{
					return; // (not sea out there)
				}
				if (G > 120.0)
				{
					Root = f;
					break;
				}
			}
			if (Root < -1e29)
			{
				return;
			}
			const int32 PierM = Find(EKind::Pier, Style, 0), HeadM = Find(EKind::PierHead, Style, 0);
			const double Deck = FMath::Clamp(H(W(Root, r)) + 10.0, 150.0, 260.0);
			const FVector2D Out = -F;
			int32 n = 0;
			for (; n < MaxSegments; ++n)
			{
				const FVector2D C = W(Root - 200.0 - n * 600.0, r);
				const double Depth = -H(W(Root - 200.0 - n * 600.0 - 300.0, r));
				const bool bLast = n == MaxSegments - 1 || (n >= 1 && Depth > 300.0);
				L.Placed.Add({ bLast ? HeadM : PierM, FTransform(YawQ(Out), FVector(C, Deck)) });
				if (bLast)
				{
					break;
				}
			}
			// The land end: barrels and crates waiting for the boats.
			FObb2 B;
			B.C = W(Root - 200.0 - n * 300.0, r);
			B.Ax = Out;
			B.H = FVector2D(300.0 * (n + 1), 220.0);
			Taken.Add(B);
			L.Clearings.Add({ W(Root + 200.0, r), F, FVector2D(400.0, 260.0), 1 });
			Place(Find(Rng.Unit() < 0.5f ? EKind::Barrels : EKind::Crates, Style, 0), W(Root + 350.0, r + 420.0), F, 20.0, 200.0, false);
			// A track up from it, where nothing stands in the way.
			FObb2 Track;
			Track.C = W(Root + 1400.0, r);
			Track.Ax = F;
			Track.H = FVector2D(1200.0, 240.0);
			bool bClear = true;
			for (const FObb2& T : Taken)
			{
				bClear &= !Track.Overlaps(T);
			}
			if (bClear)
			{
				AddLane(Root + 200.0, r, Root + 2600.0, r, 400.0, false);
			}
		}

		/** A stone quay along the shore from r0 to r1. */
		void Quays(double r0, double r1)
		{
			if (!S.bCoastal)
			{
				return;
			}
			const int32 Qm = Find(EKind::Quay, Style, 0);
			for (double r = r0; r <= r1; r += 1000.0)
			{
				double Edge = -1e30;
				for (double f = -4000.0; f < 8000.0; f += 100.0)
				{
					if (H(W(f, r)) > 30.0)
					{
						Edge = f;
						break;
					}
				}
				if (Edge < -1e29 || H(W(Edge - 2500.0, r)) > -100.0)
				{
					continue;
				}
				const FVector2D C = W(Edge + 50.0, r);
				const double Top = FMath::Clamp(H(W(Edge + 400.0, r)), 160.0, 320.0);
				L.Placed.Add({ Qm, FTransform(YawQ(-F), FVector(C, Top)) });
				FObb2 B;
				B.C = C;
				B.Ax = -F;
				B.H = FVector2D(220.0, 500.0);
				Taken.Add(B);
				L.Clearings.Add({ C, -F, FVector2D(300.0, 520.0), 1 });
			}
		}

		/** A square fort at plan (f, r), its gate towards +F. False if the ground will not take it. */
		bool Fort(double f, double r)
		{
			const double Hf = 2700.0;
			const FVector2D C = W(f, r);
			double Lo = 1e30, Hi = -1e30;
			for (int32 i = -2; i <= 2; ++i)
			{
				for (int32 j = -2; j <= 2; ++j)
				{
					const FVector2D Q = C + F * (i * Hf * 0.6) + R * (j * Hf * 0.6);
					if (!InWorld(Q))
					{
						return false;
					}
					const double G = H(Q);
					Lo = FMath::Min(Lo, G);
					Hi = FMath::Max(Hi, G);
				}
			}
			if (Lo < 120.0 || Hi - Lo > 300.0)
			{
				return false;
			}
			FObb2 Box;
			Box.C = C;
			Box.Ax = F;
			Box.H = FVector2D(Hf + 800.0, Hf + 800.0);
			for (const FObb2& T : Taken)
			{
				if (Box.Overlaps(T))
				{
					return false;
				}
			}
			const double Z = Hi - 50.0;
			// The barracks first (it stands on the ground in the yard), then the fort round it.
			Place(Find(EKind::Barracks, Style, 0), C - F * 900.0, F, 0.0, 450.0, false);
			Taken.Add(Box);
			L.Clearings.Add({ C, F, FVector2D(Hf + 800.0, Hf + 800.0), 1 });
			const int32 WallM = Find(EKind::FortWall, Style, 0), GateM = Find(EKind::FortGate, Style, 0), BastionM = Find(EKind::FortBastion, Style, 0);
			const int32 CannonM = Find(EKind::Cannon, Style, 0), StairM = Find(EKind::FortStairs, Style, 0);
			auto Put = [&](int32 M, const FVector2D& At, const FVector2D& Dir, double Zat, const FVector& Scale = FVector::OneVector)
			{
				L.Placed.Add({ M, FTransform(YawQ(Dir), FVector(At, Zat), Scale) });
			};
			// The four sides: two lengths of wall each; the gate in the landward side.
			const FVector2D Outs[4] = { F, -F, R, -R };
			for (int32 s = 0; s < 4; ++s)
			{
				const FVector2D Out = Outs[s];
				const FVector2D Along = Perp(Out);
				for (int32 k = 0; k < 2; ++k)
				{
					const FVector2D At = C + Out * Hf + Along * (k == 0 ? -1000.0 : 1000.0);
					const bool bGate = s == 0 && k == 0;
					Put(bGate ? GateM : WallM, At, Out, Z);
					if (bGate)
					{
						// Steps down from the gateway where the ground outside is lower.
						const FVector2D Foot = At + Out * 450.0;
						const double G = H(Foot + Out * 110.0);
						if (Z - G > 38.0)
						{
							const double Sc = FMath::Clamp((Z - G + 4.0) / 100.0, 0.3, 3.5);
							Put(Find(EKind::Steps, Style, 0), Foot, Out, Z - 100.0 * Sc, FVector(1.0, 2.6, Sc));
						}
					}
					// Guns on the seaward walls.
					if (s == 1 || (s >= 2 && k == 0))
					{
						for (double y : { -400.0, 400.0 })
						{
							Put(CannonM, At + Out * 20.0 + Along * y, Out, Z + 600.0);
						}
					}
				}
				// Steps up the inside of this wall.
				if (s >= 2)
				{
					Put(StairM, C + Out * (Hf - 250.0 - 125.0) + Along * (s == 2 ? 300.0 : -300.0), s == 2 ? Out : -Out, Z);
				}
			}
			// The bastions at the corners: their outer sides +X and +Y.
			for (int32 c = 0; c < 4; ++c)
			{
				const double Sf = (c & 1) ? 1.0 : -1.0, Sr = (c & 2) ? 1.0 : -1.0;
				const FVector2D A = F * Sf, B = R * Sr; // the two ways out
				// Pick the turn whose +X is one way out and +Y the other.
				const FVector2D Xd = FVector2D::DotProduct(Perp(A), B) > 0.0 ? A : B;
				const FVector2D At = C + F * (Sf * Hf) + R * (Sr * Hf);
				Put(BastionM, At, Xd, Z);
				Put(CannonM, At + Xd * 500.0 + Perp(Xd) * (-45.0), Xd, Z + 600.0);
				Put(CannonM, At + Perp(Xd) * 500.0, Perp(Xd), Z + 600.0);
			}
			// Inside: a flag, a few barrels and crates; a road out of the gate.
			auto OnGround = [&](const FVector2D& At) { return H(At) - 3.0; };
			Put(Find(EKind::Flagpole, Style, 0), C + F * 1200.0 + R * 1300.0, F, OnGround(C + F * 1200.0 + R * 1300.0));
			Put(Find(EKind::Barrels, Style, 0), C + F * 900.0 - R * 1500.0, R, OnGround(C + F * 900.0 - R * 1500.0));
			Put(Find(EKind::Crates, Style, 0), C - F * 1700.0 + R * 1500.0, R, OnGround(C - F * 1700.0 + R * 1500.0));
			L.Paths.Add(TPair<FVector, FVector>(FVector(C, Z), FVector(C + F * (Hf + 1500.0) - R * 1000.0, H(C + F * (Hf + 1500.0) - R * 1000.0))));
			AddLane(f + Hf + 300.0, r - 1000.0, f + Hf + 3000.0, r - 1000.0, 500.0, false);
			return true;
		}

		/** Paves the lanes where they pass buildings, and keeps their paths for the people. */
		void PaveLanes()
		{
			for (const FLane& Ln : Lanes)
			{
				const int32 Tile = Find(Ln.bCobble ? EKind::LaneCobble : EKind::LaneDirt, Style, 0);
				const FVector2D D = (Ln.B - Ln.A).GetSafeNormal();
				const double Len = (Ln.B - Ln.A).Size();
				TArray<FVector> Run;
				auto EndRun = [&]()
				{
					if (Run.Num() >= 2)
					{
						L.Paths.Add(TPair<FVector, FVector>(Run[0], Run.Last()));
					}
					Run.Reset();
				};
				for (double t = 150.0; t < Len; t += 300.0)
				{
					const FVector2D P = Ln.A + D * t;
					bool bNear = false;
					for (const FObb2& T : Taken)
					{
						if (FVector2D::DistSquared(T.C, P) < FMath::Square(2600.0 + FMath::Max(T.H.X, T.H.Y)))
						{
							bNear = true;
							break;
						}
					}
					for (const FObb2& Sq : Squares)
					{
						bNear |= FVector2D::DistSquared(Sq.C, P) < FMath::Square(Sq.H.X + 1500.0);
					}
					const double G = InWorld(P) ? H(P) : -1.0;
					if (!bNear || G < 40.0)
					{
						EndRun();
						continue;
					}
					LaneTile(Tile, P, D, 330.0, Ln.Width);
					L.Clearings.Add({ P, D, FVector2D(170.0, Ln.Width * 0.5 + 40.0), 0 });
					Run.Add(FVector(P, G));
				}
				EndRun();
			}
		}

		EKind PickHouse(const FVector2D& P)
		{
			const double D = FVector2D::Distance(P, Center2) / FMath::Max(S.RadiusCm, 1.0);
			const float U = Rng.Unit();
			switch (S.Tier)
			{
			case EOceanSettlementTier::Hamlet:
				return EKind::Cottage;
			case EOceanSettlementTier::Village:
				return D < 0.45 ? (U < 0.35f ? EKind::House : EKind::Cottage) : (U < 0.15f ? EKind::House : EKind::Cottage);
			case EOceanSettlementTier::Town:
				return D < 0.4 ? (U < 0.45f ? EKind::Townhouse : (U < 0.9f ? EKind::House : EKind::Cottage))
					: (D < 0.7 ? (U < 0.12f ? EKind::Townhouse : (U < 0.65f ? EKind::House : EKind::Cottage)) : (U < 0.25f ? EKind::House : EKind::Cottage));
			default:
				return D < 0.45 ? (U < 0.78f ? EKind::Townhouse : EKind::House)
					: (D < 0.75 ? (U < 0.35f ? EKind::Townhouse : (U < 0.85f ? EKind::House : EKind::Cottage)) : (U < 0.45f ? EKind::House : EKind::Cottage));
			}
		}

		void Plan()
		{
			const bool bCoast = S.bCoastal;
			auto Pick = [this](const FVector2D& P) { return PickHouse(P); };
			switch (S.Tier)
			{
			case EOceanSettlementTier::Hamlet:
			{
				Cap = Rng.RangeInt(3, 6);
				const double Core = Rules(S.Tier).CoreCm;
				const double f0 = bCoast ? 1500.0 : Core * 0.3, f1 = f0 + 7500.0;
				AddLane(f0, 0, f1, Rng.Range(-1500.f, 1500.f), 350.0, false);
				const FVector2D WellAt = (Lanes[0].A + Lanes[0].B) * 0.5 + Perp((Lanes[0].B - Lanes[0].A).GetSafeNormal()) * 550.0;
				Place(Find(EKind::Well, Style, 0), WellAt, F, 50.0, 150.0, true);
				L.Arrival = FVector(WellAt - Perp((Lanes[0].B - Lanes[0].A).GetSafeNormal()) * 350.0, 0.0);
				LotsAlong(Lanes[0], 1.0, Pick);
				LotsAlong(Lanes[0], -1.0, Pick);
				BuildLots();
				Pier(0.0, 3);
				break;
			}
			case EOceanSettlementTier::Village:
			{
				Cap = Rng.RangeInt(10, 20);
				const bool bCob = Style == EStyle::Colonial;
				AddLane(1200.0, 0, 12500.0, 0, 500.0, bCob);                           // 0 the main street, up from the shore
				AddLane(6000.0, -6500.0, 6000.0, 6500.0, 400.0, false);                // 1 across it
				AddSquare(6000.0, 0.0, 1100.0, bCob);
				Place(Find(EKind::Well, Style, 0), W(6000.0, 0.0), F, 0.0, 200.0, false);
				L.Arrival = FVector(W(6000.0, 500.0), 0.0);
				Special(EKind::Chapel, 6000.0 + 1100.0 + 400.0 + 1500.0, -900.0 - 650.0, -F);
				OnLane(EKind::Tavern, 0, 3000.0, -1.0, 250.0);
				Special(EKind::Windmill, 15000.0, Rng.Unit() < 0.5f ? 4000.0 : -4000.0, -F);
				if (bCoast)
				{
					OnLane(EKind::Warehouse, 1, 500.0, 1.0, 300.0);
				}
				LotsAlong(Lanes[0], 1.0, Pick);
				LotsAlong(Lanes[0], -1.0, Pick);
				LotsAlong(Lanes[1], 1.0, Pick, 1500.0);
				LotsAlong(Lanes[1], -1.0, Pick, 1500.0);
				BuildLots();
				Pier(Rng.Range(-1500.f, 1500.f), 5);
				break;
			}
			case EOceanSettlementTier::Town:
			{
				Cap = Rng.RangeInt(30, 60);
				AddLane(500.0, 0, 7700.0, 0, 700.0, true);                  // 0 main street, up to the square
				AddLane(2500.0, -12000.0, 2500.0, 12000.0, 700.0, true);    // 1 the waterfront
				AddLane(2500.0, -5500.0, 21000.0, -5500.0, 500.0, true);    // 2, 3 either side
				AddLane(2500.0, 5500.0, 21000.0, 5500.0, 500.0, true);
				AddLane(15500.0, -11000.0, 15500.0, 11000.0, 500.0, true);  // 4, 5 across
				AddLane(21500.0, -11000.0, 21500.0, 11000.0, 500.0, false);
				AddLane(15000.0, 0, 23000.0, 0, 600.0, true);               // 6 main street, on past the church
				AddSquare(9500.0, 0.0, 1800.0, true);
				Place(Find(EKind::Well, Style, 0), W(9500.0, 0.0), F, 0.0, 250.0, false);
				L.Arrival = FVector(W(9500.0, 900.0), 0.0);
				for (int32 k = 0; k < 6; ++k)
				{
					const double A = 2.0 * PI * (k + 0.5) / 6.0;
					const FVector2D Off = F * FMath::Cos(A) * 1150.0 + R * FMath::Sin(A) * 1150.0;
					Place(Find(EKind::Stall, Style, k), W(9500.0, 0.0) + Off, -Off.GetSafeNormal(), 30.0, 200.0, false);
				}
				Special(EKind::Church, 9500.0 + 1800.0 + 300.0 + 1400.0, 0.0, -F);
				OnLane(EKind::Tavern, 1, 7000.0, -1.0, 150.0);
				OnLane(EKind::Tavern, 2, 9000.0, 1.0, 150.0);
				if (bCoast)
				{
					OnLane(EKind::Warehouse, 1, 2500.0, 1.0, 250.0);
					OnLane(EKind::Warehouse, 1, 17000.0, 1.0, 250.0);
				}
				for (int32 w = 0; w < 2; ++w)
				{
					Special(EKind::Windmill, 26000.0, w == 0 ? -7000.0 : 7500.0, -F);
				}
				for (int32 i = 0; i < Lanes.Num(); ++i)
				{
					const double Bias = i == 1 ? 1500.0 : 0.0;
					LotsAlong(Lanes[i], -1.0, Pick, Bias);
					if (i != 1)
					{
						LotsAlong(Lanes[i], 1.0, Pick, Bias); // (not on the water's side of the waterfront)
					}
				}
				BuildLots();
				Pier(-2500.0, 7);
				Pier(4500.0, 5);
				break;
			}
			default:
			{
				Cap = Rng.RangeInt(110, 160);
				AddLane(500.0, 0, 11200.0, 0, 800.0, true);                    // 0 main street, up to the square
				AddLane(2500.0, -23000.0, 2500.0, 23000.0, 800.0, true);       // 1 the waterfront
				for (double r : { -15000.0, -10000.0, -5000.0, 5000.0, 10000.0, 15000.0 })
				{
					AddLane(2500.0, r, 38000.0, r, 600.0, true);
				}
				for (double f : { 8000.0, 19500.0, 25000.0, 30500.0, 36000.0 })
				{
					AddLane(f, -17000.0, f, 17000.0, 600.0, true);
				}
				AddLane(19500.0, 0, 40000.0, 0, 800.0, true);                  // main street, on past the church
				AddSquare(13500.0, 0.0, 2200.0, true);
				Place(Find(EKind::Well, Style, 0), W(13500.0, 0.0), F, 0.0, 250.0, false);
				L.Arrival = FVector(W(13500.0, 1000.0), 0.0);
				for (int32 k = 0; k < 8; ++k)
				{
					const double A = 2.0 * PI * (k + 0.5) / 8.0;
					const FVector2D Off = F * FMath::Cos(A) * 1400.0 + R * FMath::Sin(A) * 1400.0;
					Place(Find(EKind::Stall, Style, k), W(13500.0, 0.0) + Off, -Off.GetSafeNormal(), 30.0, 200.0, false);
				}
				Special(EKind::Church, 13500.0 + 2200.0 + 300.0 + 1400.0, 0.0, -F);
				AddSquare(28000.0, 7500.0, 900.0, true);
				Special(EKind::Chapel, 28000.0 - 900.0 - 200.0 - 710.0, 7500.0, F);
				OnLane(EKind::Tavern, 1, 9000.0, -1.0, 150.0);
				OnLane(EKind::Tavern, 1, 30000.0, -1.0, 150.0);
				OnLane(EKind::Tavern, 0, 20000.0, 1.0, 120.0);
				OnLane(EKind::Tavern, 7, 9000.0, -1.0, 120.0);
				// Forts first along the water (it takes a lot of room), then the warehouses and the quay.
				const double FortSide = Rng.Unit() < 0.5f ? 1.0 : -1.0;
				bool bFort = false;
				for (double Fr : { 26500.0, 30500.0, 34500.0 })
				{
					for (double Ff : { 3500.0, 6500.0, 11000.0 })
					{
						if (!bFort)
						{
							bFort = Fort(Ff, FortSide * Fr) || Fort(Ff, -FortSide * Fr);
						}
					}
				}
				if (bCoast)
				{
					for (double t : { 3000.0, 9500.0, 15000.0, 26000.0, 33000.0, 39000.0 })
					{
						OnLane(EKind::Warehouse, 1, t, 1.0, 250.0);
					}
				}
				for (int32 w = 0; w < 2; ++w)
				{
					Special(EKind::Windmill, 44000.0, w == 0 ? -9000.0 : 9500.0, -F);
				}
				for (int32 i = 0; i < Lanes.Num(); ++i)
				{
					LotsAlong(Lanes[i], -1.0, Pick, i == 1 ? 1500.0 : 0.0);
					if (i != 1)
					{
						LotsAlong(Lanes[i], 1.0, Pick, 0.0); // (not on the water's side of the waterfront)
					}
				}
				BuildLots();
				Quays(-20000.0, 20000.0);
				Pier(-9000.0, 9);
				Pier(1500.0, 8);
				Pier(12000.0, 9);
				break;
			}
			}
			PaveLanes();
			if (L.Arrival.IsZero())
			{
				L.Arrival = FVector(Center2, 0.0);
			}
			L.Arrival.Z = H(FVector2D(L.Arrival)) + 5.0;
			for (const FOceanPlaced& P : L.Placed)
			{
				L.Bounds += P.Transform.GetLocation();
			}
		}
	};
}

TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> FOceanSettlementMap::FindLayout(uint64 Id) const
{
	FReadScopeLock R(LayoutLock);
	const TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe>* Found = Layouts.Find(Id);
	return Found ? *Found : nullptr;
}

TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> FOceanSettlementMap::GetLayout(const FOceanSettlement& S) const
{
	if (TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> Found = FindLayout(S.Id))
	{
		return Found;
	}
	TSharedPtr<FCriticalSection, ESPMode::ThreadSafe> One;
	{
		FScopeLock Lock(&BuildingLock);
		TSharedPtr<FCriticalSection, ESPMode::ThreadSafe>& Slot = Building.FindOrAdd(S.Id);
		if (!Slot.IsValid())
		{
			Slot = MakeShared<FCriticalSection, ESPMode::ThreadSafe>();
		}
		One = Slot;
	}
	FScopeLock Lock(One.Get());
	if (TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> Found = FindLayout(S.Id))
	{
		return Found; // (another thread worked it out while this one waited)
	}
	const double T0 = FPlatformTime::Seconds();
	TSharedPtr<FOceanSettlementLayout, ESPMode::ThreadSafe> Layout = MakeShared<FOceanSettlementLayout, ESPMode::ThreadSafe>();
	{
		const FProcDetailScope FullDetail(0.0);
		FPlanner Planner(Gen, S, *Layout);
		Planner.Plan();
	}
	Layout->IndexClearings();
	Layout->BuildSeconds = FPlatformTime::Seconds() - T0;
	UE_LOG(LogOceanSettlements, Log, TEXT("Laid out %s (%s): %d buildings, %d pieces, %d clearings in %.0f ms"), *S.Describe(),
		S.Style == 0 ? TEXT("colonial") : (S.Style == 1 ? TEXT("timber") : TEXT("northern")), Layout->Buildings, Layout->Placed.Num(), Layout->Clearings.Num(),
		Layout->BuildSeconds * 1000.0);
	{
		FWriteScopeLock W(LayoutLock);
		Layouts.Add(S.Id, Layout);
	}
	return Layout;
}

void FOceanSettlementMap::FilterFoliage(const FBox2D& CellBox, bool bTrees, TArray<TArray<FTransform>>& Instances, TArray<TArray<FVector2f>>* Slopes) const
{
	TArray<FOceanSettlement> Near;
	SitesTouching(CellBox, Near);
	if (Near.Num() == 0)
	{
		return;
	}
	TArray<TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe>> Layouts2;
	for (const FOceanSettlement& S : Near)
	{
		Layouts2.Add(GetLayout(S));
	}
	const double Pad = bTrees ? 450.0 : 15.0;
	for (int32 v = 0; v < Instances.Num(); ++v)
	{
		TArray<FTransform>& Arr = Instances[v];
		TArray<FVector2f>* Sl = (Slopes && Slopes->IsValidIndex(v) && (*Slopes)[v].Num() == Arr.Num()) ? &(*Slopes)[v] : nullptr;
		int32 Write = 0;
		for (int32 i = 0; i < Arr.Num(); ++i)
		{
			const FVector2D P(Arr[i].GetLocation());
			bool bOut = false;
			for (const auto& Lay : Layouts2)
			{
				if (Lay.IsValid() && Lay->InClearing(P, true, Pad))
				{
					bOut = true;
					break;
				}
			}
			if (bOut)
			{
				continue;
			}
			if (Write != i)
			{
				Arr[Write] = Arr[i];
				if (Sl)
				{
					(*Sl)[Write] = (*Sl)[i];
				}
			}
			++Write;
		}
		Arr.SetNum(Write);
		if (Sl)
		{
			Sl->SetNum(Write);
		}
	}
}
