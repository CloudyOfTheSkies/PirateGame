#include "OceanSettlements.h"

#include "OceanBuildingKit.h"
#include "OceanShips.h"
#include "ProcWorldGenerator.h"
#include "ProcWorldNoise.h"
#include "Async/ParallelFor.h"
#include "Misc/ScopeExit.h"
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
		/**
		 * With no sea near: the chance it settles there anyway, falling away the further inland it is (by e every
		 * InlandKmScale km): the bigger the place, the more it wants a harbour.
		 */
		float InlandChance;
		double InlandKmScale;
		double MaxHeightCm;
		double KeepFromBiggerCm;
		int32 Tries;
		double KeepSameCm;    // from another of the same tier (the one with the higher priority stays)
	};
	const FTierRules& Rules(EOceanSettlementTier T)
	{
		static const FTierRules R[] = {
			{ 450000.0, 0.55f, 9500.0, 3500.0, 450.0, 40000.0, false, 0.85f, 45.0, 120000.0, 180000.0, 18, 250000.0 },
			{ 1100000.0, 0.6f, 17000.0, 6000.0, 650.0, 55000.0, false, 0.75f, 28.0, 60000.0, 400000.0, 22, 600000.0 },
			{ 3200000.0, 0.6f, 29000.0, 9000.0, 1100.0, 70000.0, false, 0.55f, 14.0, 25000.0, 1200000.0, 26, 1500000.0 },
			{ 9000000.0, 0.65f, 46000.0, 14000.0, 1500.0, 90000.0, false, 0.4f, 7.0, 12000.0, 0.0, 30, 4000000.0 },
		};
		return R[FMath::Clamp(int32(T), 0, 3)];
	}

	/** How far from its site a settlement may be laid out (cm), to find dry, level ground. */
	constexpr double MaxShiftCm = 17000.0;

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

bool FOceanSettlementLayout::InClearing(const FVector2D& P, bool bTree, double Pad) const
{
	const TArray<int32>* List = Grid.Find(FIntPoint(FMath::FloorToInt32(P.X / GridCm), FMath::FloorToInt32(P.Y / GridCm)));
	if (!List)
	{
		return false;
	}
	for (int32 i : *List)
	{
		const FOceanClearing& C = Clearings[i];
		if ((bTree || C.Kind != 2) && C.Contains(P, Pad))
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
	static std::atomic<uint32> NextId{ 1 };
	MapId = NextId++;
}

namespace
{
	/** TownGround is off on this thread (while sites are being looked for, or the start's village chosen). */
	thread_local bool GTownGroundOff = false;
}

double FOceanSettlementMap::TownGround(double Xcm, double Ycm) const
{
	struct FCache
	{
		uint32 Map = 0;
		FIntPoint Cell = FIntPoint(MAX_int32, MAX_int32);
		TArray<FVector4d, TInlineAllocator<6>> Near; // middle (cm), radius, and how far its people have made the ground their own
	};
	static thread_local FCache Cache;
	bool& bBusy = GTownGroundOff;
	if (bBusy || FProcBroadScope::IsActive())
	{
		return 0.0;
	}
	constexpr double CellM = 40000.0;
	const FIntPoint Cell(FMath::FloorToInt32(Xcm / CellM), FMath::FloorToInt32(Ycm / CellM));
	if (Cache.Map != MapId || Cache.Cell != Cell)
	{
		TGuardValue<bool> Guard(bBusy, true);
		TArray<FOceanSettlement> Found;
		SitesTouching(FBox2D(FVector2D(Cell) * CellM, FVector2D(Cell + FIntPoint(1, 1)) * CellM), Found);
		Cache.Near.Reset();
		for (const FOceanSettlement& S : Found)
		{
			// (In dry lands there is no water to spare for grass: the sand stays, but for a little scrub round the wells.)
			Cache.Near.Add(FVector4d(S.Center.X, S.Center.Y, S.RadiusCm, 1.0 - 0.75 * FMath::SmoothStep(0.4, 0.9, double(S.Dry))));
		}
		Cache.Map = MapId;
		Cache.Cell = Cell;
	}
	if (Cache.Near.Num() == 0)
	{
		return 0.0;
	}
	double G = 0.0;
	double Wander = 0.0;
	bool bWander = false;
	for (const FVector4d& N : Cache.Near)
	{
		const double D = FVector2D::Distance(FVector2D(Xcm, Ycm), FVector2D(N.X, N.Y));
		// (Out past the houses, and as far again as a layout may have moved off its site; its edge ragged, in patches.)
		const double In = N.Z * 0.85, Out = N.Z * 1.25 + MaxShiftCm, Swing = (Out - In) * 0.9;
		if (D > Out + Swing)
		{
			continue;
		}
		if (!bWander)
		{
			static const FProcNoise Patches(90317);
			Wander = Patches.Fbm2(Xcm / 14000.0, Ycm / 14000.0, 6, 2.1f, 0.58f);
			bWander = true;
		}
		// (Not in among the houses: only from their edge outwards.)
		G = FMath::Max(G, N.W * (1.0 - FMath::SmoothStep(In, Out, D + Wander * Swing * FMath::SmoothStep(N.Z * 0.6, N.Z, D))));
	}
	return G;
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

double FOceanSettlementMap::InlandKm(const FVector2D& P) const
{
	// Rings further and further out, twelve looks round each: the first with sea on it.
	static const double Rings[] = { 1.5, 3.0, 5.0, 8.0, 12.0, 18.0, 27.0, 40.0, 60.0, 90.0, 130.0 };
	double Last = 0.0;
	for (double Km : Rings)
	{
		for (int32 d = 0; d < 12; ++d)
		{
			const double A = 2.0 * PI * (d + (Km > 10.0 ? 0.5 : 0.0)) / 12.0;
			if (Gen.MapHeightM(P.X + FMath::Cos(A) * Km * 100000.0, P.Y + FMath::Sin(A) * Km * 100000.0) < 0.f)
			{
				return (Last + Km) * 0.5;
			}
		}
		Last = Km;
	}
	return 160.0;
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
	// (Well above the highest spring tide and the waves on it: houses stand no lower than 1.1 m.)
	return Lo > 160.0 && Hi - Lo <= MaxRangeCm;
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
	// What it has at hand to build with, from the land round it: woods for timber, hills and mountains for stone, flat
	// lowland for clay (cob, wattle and daub, bricks), dry land for adobe.
	{
		// (The land without its tiles, as the site search sees it: working tiles out here, inside a square's lock, can deadlock.)
		const FProcBroadScope Broad;
		const TGuardValue<bool> Off(GTownGroundOff, true);
		double Trees = 0.0, Hill = 0.0, Dryness = 0.0, Sand = 0.0, Lo = 1e30, Hi = -1e30;
		int32 N = 0;
		for (int32 k = 0; k < 13; ++k)
		{
			const double A = k * 2.39996, Rr = k == 0 ? 0.0 : 80000.0 + 85000.0 * (k % 3);
			const FVector2D P = FVector2D(S.Center) + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Rr;
			const FProcWorldSample Smp = Gen.Sample(P.X, P.Y);
			if (Smp.HeightCm <= 0.0)
			{
				continue;
			}
			Trees += Smp.TreeCover;
			Hill += FMath::Max(Smp.HillCountry, Smp.Alpine);
			Dryness += Smp.Dryness;
			Sand += Smp.Sand;
			Lo = FMath::Min(Lo, Smp.HeightCm);
			Hi = FMath::Max(Hi, Smp.HeightCm);
			++N;
		}
		if (N > 0)
		{
			const double RangeM = (Hi - Lo) * 0.01;
			S.Woods = float(FMath::Clamp(Trees / N * 1.6, 0.0, 1.0));
			S.Stone = float(FMath::Clamp(FMath::Max(Hill / N, FMath::SmoothStep(25.0, 160.0, RangeM)), 0.0, 1.0));
			S.Clay = float(FMath::Clamp((1.0 - FMath::SmoothStep(8.0, 60.0, RangeM)) * (1.0 - 0.6 * Sand / N) * (1.0 - 0.5 * S.Stone), 0.0, 1.0));
			S.Dry = float(FMath::SmoothStep(0.55, 0.85, Dryness / N));
		}
	}
}

bool FOceanSettlementMap::HomeSpot(uint32 Seed, FOceanSettlement& Out) const
{
	// (Its trial layouts see the land as it is: the start's village is not known yet.)
	const TGuardValue<bool> Off(GTownGroundOff, true);
	// (On the true ground, its valleys and streams and all: it is close to the start, where that is worked out anyway. Of
	// the places it could be, the first where the whole village fits, or else the one where the most of it does.)
	double BestFit = -1.0;
	int32 Tried = 0, NoLand = 0, NoCoast = 0, TooNear = 0, NotFlat = 0;
	// The start's island always has a village on its shore, a little way off the meadow the player starts in.
	float Yaw = 0.f;
	const FVector Spawn3 = Gen.FindSpawnPoint(Yaw);
	const FVector2D Spawn(Spawn3);
	const FTierRules& R = Rules(EOceanSettlementTier::Village);
	const double T0 = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		UE_LOG(LogOceanSettlements, Log, TEXT("The start's village: %d spots tried, fit %.2f, in %.0f ms (passed over: %d at sea, %d with no coast, %d too near the start, %d not fit to live on)"), Tried, BestFit, (FPlatformTime::Seconds() - T0) * 1000.0,
			NoLand, NoCoast, TooNear, NotFlat);
	};
	for (double Ring : { 90000.0, 120000.0, 150000.0, 180000.0, 220000.0, 270000.0, 330000.0, 400000.0, 500000.0 })
	{
		for (int32 d = 0; d < 36; ++d)
		{
			const double A = 2.0 * PI * (d + 0.37) / 36.0;
			const FVector2D P = Spawn + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Ring;
			if (Gen.GetHeight(P.X, P.Y) < 150.0)
			{
				++NoLand;
				continue;
			}
			FVector2D Shore, SeaDir;
			if (!CoastOf(P, 50000.0, Shore, SeaDir))
			{
				++NoCoast;
				continue;
			}
			const FVector2D C = Shore - SeaDir * (R.CoreCm + 4000.0);
			if (FVector2D::Distance(C, Spawn) < R.RadiusCm + 45000.0)
			{
				++TooNear;
				continue;
			}
			// (Whether the ground is level enough, laying it out will tell.)
			const double Ground = Gen.GetHeight(C.X, C.Y);
			if (Ground < 110.0 || Ground > R.MaxHeightCm || !Habitable(C.X, C.Y, Ground))
			{
				++NotFlat;
				continue;
			}
			FOceanSettlement S;
			S.Center = FVector(C, Ground);
			S.Shore = Shore;
			S.SeaDir = SeaDir;
			S.bCoastal = true;
			S.bHome = true;
			Finish(EOceanSettlementTier::Village, CellAt(EOceanSettlementTier::Village, 0.0, 0.0), Seed, S);
			FOceanSettlementLayout Try;
			const double Fit = LayOut(S, Try);
			if (Fit > BestFit)
			{
				BestFit = Fit;
				Out = S;
			}
			++Tried;
			if (BestFit >= 0.95 || Tried >= 80)
			{
				return true;
			}
		}
	}
	return BestFit >= 0.0;
}

bool FOceanSettlementMap::FindSpot(EOceanSettlementTier T, const FIntPoint& Cell, uint32 Seed, FOceanSettlement& Out) const
{
	// (The land's broad shape only: the search crosses hundreds of kilometres of it. LayOut sees to the streams and hollows.)
	const FProcBroadScope Broad;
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
		if (!bCoastal && Inland > R.InlandChance * FMath::Exp(-InlandKm(C) / R.InlandKmScale))
		{
			Count(T, WhyInland); // (rarer the further inland)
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
		if (bHomeCell && HomeSpot(Seed, S))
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
		// (The start's village, if it stands over the edge of its square: see SitesTouching.)
		const FIntPoint Home = CellAt(T, 0.0, 0.0);
		if (T == EOceanSettlementTier::Village && (Home.X < C0.X || Home.X > C1.X || Home.Y < C0.Y || Home.Y > C1.Y))
		{
			FOceanSettlement S;
			if (SiteInCell(T, Home, S) && S.bHome && Box.IsInside(FVector2D(S.Center)))
			{
				Out.Add(MoveTemp(S));
			}
		}
	}
}

void FOceanSettlementMap::SitesTouching(const FBox2D& Box, TArray<FOceanSettlement>& Out) const
{
	for (int32 t = 0; t < int32(EOceanSettlementTier::Count); ++t)
	{
		const EOceanSettlementTier T = EOceanSettlementTier(t);
		// (Laid out, it may stand a little to one side of its site: see LayOut.)
		const double Reach = Rules(T).RadiusCm + MaxShiftCm;
		const FIntPoint C0 = CellAt(T, Box.Min.X - Reach, Box.Min.Y - Reach), C1 = CellAt(T, Box.Max.X + Reach, Box.Max.Y + Reach);
		for (int32 y = C0.Y; y <= C1.Y; ++y)
		{
			for (int32 x = C0.X; x <= C1.X; ++x)
			{
				FOceanSettlement S;
				if (SiteInCell(T, FIntPoint(x, y), S) && Box.ComputeSquaredDistanceToPoint(FVector2D(S.Center)) <= Reach * Reach)
				{
					Out.Add(MoveTemp(S));
				}
			}
		}
		// The start's village belongs to the start's square, but may stand over its edge in the next one.
		const FIntPoint Home = CellAt(T, 0.0, 0.0);
		if (T == EOceanSettlementTier::Village && (Home.X < C0.X || Home.X > C1.X || Home.Y < C0.Y || Home.Y > C1.Y))
		{
			FOceanSettlement S;
			if (SiteInCell(T, Home, S) && S.bHome && Box.ComputeSquaredDistanceToPoint(FVector2D(S.Center)) <= Reach * Reach)
			{
				Out.Add(MoveTemp(S));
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

bool FOceanSettlementMap::FindStart(FOceanSettlement& Out) const
{
	// The village on the start's island first (its square is a short walk from the meadow the world was laid out round).
	const FIntPoint HomeCell = CellAt(EOceanSettlementTier::Village, 0.0, 0.0);
	FOceanSettlement Home;
	if (SiteInCell(EOceanSettlementTier::Village, HomeCell, Home) && Home.bHome)
	{
		Out = Home;
		return true;
	}
	float Yaw = 0.f;
	const FVector Spawn = Gen.FindSpawnPoint(Yaw);
	return FindNearest(FVector2D(Spawn), 0xF, 6000000.0, Out);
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
		bool bJoin = false; // a winding lane's piece that bends into the next at B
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
		/** Which way round its middle the well-to-do live (radians), and the mansions laid out so far. */
		double RichWay = 0.0;
		int32 Mansions = 0;
		/** The ends of its piers (world), for its ships at anchor to keep beyond. */
		TArray<FVector2D> PierTips;
		/** Why buildings would not go where they were wanted (for the log). */
		int32 FailInTheWay = 0, FailLow = 0, FailUneven = 0, FailWet = 0;
		/** Its square or its well did not fit where it wanted them. */
		bool bPoorMiddle = false;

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
			RichWay = Rng.Range(0.f, 6.2831853f);
		}

		/**
		 * Moves the plan before it is drawn: Along the shore (or across, inland) and Back from it (cm), and turned (inland
		 * only). False if the shore there is too far from where it was.
		 */
		bool Shift(double Along, double Back, double TurnDeg)
		{
			if (!S.bCoastal)
			{
				F = Turn(F, TurnDeg);
				R = Perp(F);
				Center2 += R * Along + F * Back;
				O = Center2 - F * (Rules(S.Tier).CoreCm + 2500.0);
				return true;
			}
			const FVector2D O0 = O;
			if (Along != 0.0)
			{
				double Edge = 0.0;
				if (!WaterEdge(Along, Edge) || FMath::Abs(Edge) > 5000.0)
				{
					return false;
				}
				O = W(Edge, Along);
			}
			// Up off the low beach: its waterfront street (25 m or so in) where the ground is above the highest tides.
			const double Wide = FMath::Min(Rules(S.Tier).RadiusCm * 0.35, 9000.0);
			double Up = 0.0;
			int32 BestDry = -1;
			for (double b = 0.0; b <= 9000.0 - Back; b += 250.0)
			{
				int32 Dry = 0;
				for (double a : { -1.0, -0.5, 0.0, 0.5, 1.0 })
				{
					Dry += H(W(b + 2000.0, a * Wide)) >= 130.0 ? 1 : 0;
				}
				if (Dry > BestDry)
				{
					BestDry = Dry;
					Up = b;
				}
				if (Dry >= 5)
				{
					break;
				}
			}
			O += F * (Back + Up);
			Center2 += O - O0;
			return true;
		}

		/** Stone steps down from a height (a floor, a pier's deck) at P towards Dir: as many flights as it takes to be climbed. */
		void StepsDown(const FVector2D& P, const FVector2D& Dir, double TopZ, double Down, double Wide)
		{
			const int32 M = Find(EKind::Steps, Style, 0);
			const int32 Flights = FMath::Clamp(FMath::CeilToInt32(Down / 130.0), 1, 4);
			const double Each = FMath::Max(Down / Flights, 30.0);
			for (int32 i = 0; i < Flights; ++i)
			{
				// (Each flight on a copy of itself, down to the ground, so none of it hangs in the air.)
				for (int32 j = i; j < Flights; ++j)
				{
					L.Placed.Add({ M, FTransform(YawQ(Dir), FVector(P + Dir * (125.0 * i), TopZ - Each * (j + 1)), FVector(1.0, Wide, Each / 100.0)) });
				}
			}
		}

		/** Whether a spot is in a river or a lake, or on its banks. */
		bool WetAt(const FVector2D& P) const { return Gen.Sample(P.X, P.Y).WaterBed > 0.5f; }
		/** The same for a turned rectangle (looked at every 2.5 m or so: the smallest streams' banks are 3.5 m across). */
		bool WetIn(const FVector2D& C, const FVector2D& Ax, const FVector2D& Half) const
		{
			const int32 Nx = FMath::Max(1, FMath::CeilToInt32(2.0 * Half.X / 250.0)), Ny = FMath::Max(1, FMath::CeilToInt32(2.0 * Half.Y / 250.0));
			const FVector2D Ay = Perp(Ax);
			for (int32 i = 0; i <= Nx; ++i)
			{
				for (int32 j = 0; j <= Ny; ++j)
				{
					if (WetAt(C + Ax * (Half.X * (2.0 * i / Nx - 1.0)) + Ay * (Half.Y * (2.0 * j / Ny - 1.0))))
					{
						return true;
					}
				}
			}
			return false;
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
			AddLaneW(W(f0, r0), W(f1, r1), Width, bCobble);
		}
		/**
		 * A lane that winds, as a village's lanes do: from plan (f0, r0) to (f1, r1) in pieces of about PieceCm, each bend
		 * swinging across by up to Swing, of a few ways the one that climbs least and keeps out of the streams (lanes follow
		 * the lie of the land). Returns its pieces' indices.
		 */
		TArray<int32> AddWinding(double f0, double r0, double f1, double r1, double Width, bool bCobble, double Swing, double PieceCm = 2800.0)
		{
			TArray<int32> Out;
			const FVector2D A = W(f0, r0), B = W(f1, r1);
			const double Len = (B - A).Size();
			const int32 N = FMath::Max(1, FMath::RoundToInt32(Len / PieceCm));
			const FVector2D Dir = (B - A) / FMath::Max(Len, 1.0), Side = Perp(Dir);
			FVector2D Prev = A;
			double Off = 0.0;
			// (Which side the next bend would swing to if the ground were level: mostly to and fro, now and then twice one way.)
			double Side0 = Rng.Unit() < 0.5f ? -1.0 : 1.0;
			for (int32 i = 1; i <= N; ++i)
			{
				FVector2D Next = B;
				if (i < N)
				{
					// (Pulled back towards the line near its end, so it arrives where it was meant to.)
					const double Room = Swing * FMath::Min(1.0, double(N - i) / 1.5);
					const FVector2D Base = A + Dir * (Len * i / N);
					const double Want = Side0 * Room * Rng.Range(0.55f, 1.f);
					Side0 = Rng.Unit() < 0.75f ? -Side0 : Side0;
					double Best = 1e30, BestOff = Off;
					for (int32 k = 0; k < 9; ++k)
					{
						const double Try = Room * (k / 4.0 - 1.0);
						const FVector2D P = Base + Side * Try;
						const double Cost = FMath::Abs(H(P) - H(Prev)) + FMath::Abs(Try - Want) * 0.08 + (InWorld(P) && !WetAt(P) ? 0.0 : 1e6);
						if (Cost < Best)
						{
							Best = Cost;
							BestOff = Try;
						}
					}
					Off = BestOff;
					Next = Base + Side * Off;
				}
				Out.Add(AddLaneW(Prev, Next, Width, bCobble));
				Lanes.Last().bJoin = i < N;
				Prev = Next;
			}
			return Out;
		}
		int32 AddLaneW(const FVector2D& From, const FVector2D& To, double Width, bool bCobble)
		{
			FLane Ln;
			Ln.A = From;
			Ln.B = To;
			Ln.Width = Width;
			Ln.bCobble = bCobble;
			Lanes.Add(Ln);
			FObb2 B;
			B.C = (Ln.A + Ln.B) * 0.5;
			B.Ax = (Ln.B - Ln.A).GetSafeNormal();
			B.H = FVector2D((Ln.B - Ln.A).Size() * 0.5, Width * 0.5 + 40.0);
			LaneBoxes.Add(B);
			return Lanes.Num() - 1;
		}
		/** A village green, Half across, at plan (f, r): kept clear of houses and trees, grass on it. */
		void AddGreen(double f, double r, double Half)
		{
			FObb2 B;
			B.C = W(f, r);
			B.Ax = F;
			B.H = FVector2D(Half, Half);
			LaneBoxes.Add(B);
			Squares.Add(B);
			L.Clearings.Add({ B.C, F, FVector2D(Half, Half), 2 });
		}
		/** The world point of plan (f, r), back: its plan coordinates. */
		FVector2D PlanOf(const FVector2D& P) const { return FVector2D(FVector2D::DotProduct(P - O, F), FVector2D::DotProduct(P - O, R)); }
		/** A special building on the highest ground near plan (f, r), between Near and Far cm off (a church on its rise). */
		bool SpecialOnHigh(EKind K, double f, double r, double Near, double Far)
		{
			const FVector2D C = W(f, r);
			TArray<TPair<double, FVector2D>> Spots;
			for (int32 i = 0; i < 24; ++i)
			{
				const double A = 2.0 * PI * (i + 0.5) / 12.0, Rr = i < 12 ? Near : Far;
				const FVector2D P = C + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Rr;
				if (InWorld(P))
				{
					Spots.Add({ H(P), P });
				}
			}
			Spots.Sort([](const TPair<double, FVector2D>& X, const TPair<double, FVector2D>& Y) { return X.Key > Y.Key; });
			for (const TPair<double, FVector2D>& Sp : Spots)
			{
				// (Its door towards the middle.)
				if (Place(Mesh(K, -1), Sp.Value, (C - Sp.Value).GetSafeNormal(), 120.0, 260.0, true))
				{
					return true;
				}
			}
			return Special(K, f, r + Near, -F);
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
			const bool bWet = WetIn(C, F, FVector2D(Half, Half));
			bPoorMiddle |= bWet || Hi - Lo > 250.0 || Lo < 110.0;
			if (Hi - Lo <= 40.0 && !bWet)
			{
				// Level ground: one solid slab, at most a step above it.
				const double Z = FMath::Max(Hi, 40.0) + 4.0;
				const double Thick = FMath::Max(Z - Lo + 80.0, 45.0);
				L.Placed.Add({ Tile, FTransform(YawQ(F), FVector(C, Z), FVector(2.0 * Half / 400.0, 2.0 * Half / 400.0, Thick / 45.0)) });
			}
			else
			{
				// On a slope: paving laid on the ground, square by square, as the lanes are.
				const int32 Lane = Find(bCobble ? EKind::LaneCobble : EKind::LaneDirt, Style, LaneFlat);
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

		/** (False where there is no laying it: in the water, or earth on a beach. bOnSand: there too, for a lane's worn end.) */
		bool LaneTile(int32 Tile, const FVector2D& P, const FVector2D& Dir, double Along, double Across, bool bOnSand = false)
		{
			if (!InWorld(P))
			{
				return false;
			}
			const double G = H(P);
			if (G < 40.0)
			{
				return false;
			}
			const FProcWorldSample Gs = Gen.Sample(P.X, P.Y);
			const FMeshDef& Def = Catalogue()[Tile];
			if (Gs.WaterBed > 0.5f || (!bOnSand && Def.Kind == EKind::LaneDirt && (S.Dry < 0.6f || G < 450.0) && Gen.GetGroundCover(Gs, FVector::UpVector).Sand > 0.45f))
			{
				return false; // (not in a stream; and on a beach the sand is the track: no strip of earth laid over it)
			}
			const FVector N = Gen.GetNormal(P.X, P.Y, 150.0);
			const FQuat Q = FQuat::FindBetweenNormals(FVector::UpVector, N) * YawQ(Dir);
			L.Placed.Add({ Tile, FTransform(Q, FVector(P, G + (Def.Variant == LaneFlat ? 4.0 : 1.5)), FVector(Along / 400.0, Across / 400.0, 1.0)) });
			return true;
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
					FailInTheWay += D.bBuilding ? 1 : 0;
					return false;
				}
			}
			if (bAvoidLanes)
			{
				for (const FObb2& T : LaneBoxes)
				{
					if (Box.Overlaps(T))
					{
						FailInTheWay += D.bBuilding ? 1 : 0;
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
				(Lo < 110.0 ? FailLow : FailUneven) += D.bBuilding ? 1 : 0;
				return false;
			}
			if (WetIn(Box.C, Facing, LH + FVector2D(80.0, 80.0)))
			{
				FailWet += D.bBuilding ? 1 : 0;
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
					StepsDown(Front, Facing, Floor, Floor - Foot + 4.0, 1.0);
				}
			}
			if (OutFloor)
			{
				*OutFloor = Floor;
			}
			return true;
		}

		/** Lots along one side of a lane (Side +1: to its left as it runs from A to B). PickMesh: the house for a spot. */
		void LotsAlong(const FLane& Ln, double Side, TFunctionRef<int32(const FVector2D&)> PickMesh, double PrioBias = 0.0)
		{
			const FVector2D D = (Ln.B - Ln.A).GetSafeNormal();
			const double Len = (Ln.B - Ln.A).Size();
			const FVector2D N = Perp(D) * Side;
			double t = Rng.Range(150.f, 450.f);
			while (t < Len - 300.0)
			{
				const FVector2D Here = Ln.A + D * t;
				const int32 M = PickMesh(Here);
				if (M == INDEX_NONE)
				{
					break;
				}
				const FMeshDef& Def = Catalogue()[M];
				const EKind K = Def.Kind;
				const double Wd = Def.Foot.Max.Y - Def.Foot.Min.Y;
				const bool bTerrace = K == EKind::Townhouse;
				const bool bSmall = K == EKind::Cottage || K == EKind::Hovel;
				const double Setback = bTerrace ? 60.0 : (K == EKind::House ? Rng.Range(180.f, 360.f) : (K == EKind::Mansion ? Rng.Range(500.f, 800.f) : Rng.Range(250.f, 550.f)));
				const double Gap = bTerrace ? 30.0 : (K == EKind::House ? Rng.Range(250.f, 550.f) : (K == EKind::Mansion ? Rng.Range(700.f, 1100.f) : Rng.Range(400.f, 900.f)));
				FLot Lot;
				Lot.Mesh = M;
				const double Jitter = (bSmall && S.Tier <= EOceanSettlementTier::Village) ? Rng.Range(-7.f, 7.f) : 0.0;
				Lot.Facing = Turn(-N, Jitter);
				Lot.P = Ln.A + D * (t + Wd * 0.5) + N * (Ln.Width * 0.5 + Setback + Def.Foot.Max.X);
				Lot.Prio = FVector2D::Distance(Lot.P, Center2) * Rng.Range(0.85f, 1.15f) + PrioBias;
				Lot.Gap = FMath::Min(Gap, 200.0);
				Lot.bGarden = bSmall && S.Tier <= EOceanSettlementTier::Village;
				Lots.Add(Lot);
				t += Wd + Gap;
			}
		}

		/** Places the lots, the nearest the middle first, until Cap buildings stand. */
		void BuildLots()
		{
			Lots.Sort([](const FLot& A, const FLot& B) { return A.Prio < B.Prio; });
			TArray<TPair<const FLot*, int32>> Yards; // (after the last house: a garden gives way to a house, not a house to a garden)
			for (const FLot& Lot : Lots)
			{
				if (L.Buildings >= Cap)
				{
					break;
				}
				// So many mansions and no more: past that, the rich make do with a stone house.
				static const int32 MaxMansions[] = { 0, 1, 3, 8 };
				int32 M = Lot.Mesh;
				if (Catalogue()[M].Kind == EKind::Mansion && Mansions >= MaxMansions[FMath::Clamp(int32(S.Tier), 0, 3)])
				{
					M = FindForWealth(EKind::House, Style, EWealth::Rich, 0);
				}
				const FMeshDef& Def = Catalogue()[M];
				// (How much the ground may fall under it: the plinth goes down 3 m, with steps up to the door.)
				const double Range = (Def.Kind == EKind::Cottage || Def.Kind == EKind::Hovel) ? 220.0 : 260.0;
				const bool bBuilt = Place(M, Lot.P, Lot.Facing, Lot.Gap * 0.45, Range, true);
				Mansions += bBuilt && Def.Kind == EKind::Mansion ? 1 : 0;
				if (bBuilt && Lot.bGarden)
				{
					Yards.Emplace(&Lot, M);
				}
			}
			for (const TPair<const FLot*, int32>& Yard : Yards)
			{
				Garden(Yard.Key->P, Yard.Key->Facing, Catalogue()[Yard.Value]);
			}
		}

		/** Something low and light laid on the slope itself, where nothing is in its way: a vegetable bed, a wood stack. */
		bool OnSlope(int32 M, const FVector2D& P, const FVector2D& Facing, double Margin, bool bGrowing = false)
		{
			const FMeshDef& D = Catalogue()[M];
			FObb2 Box;
			Box.C = P + Facing * D.Foot.GetCenter().X + Perp(Facing) * D.Foot.GetCenter().Y;
			Box.Ax = Facing;
			Box.H = D.Foot.GetExtent() + FVector2D(Margin, Margin);
			if (!InWorld(P) || H(P) < 110.0 || WetIn(Box.C, Facing, Box.H))
			{
				return false;
			}
			for (const TArray<FObb2>* All : { &Taken, &LaneBoxes })
			{
				for (const FObb2& T : *All)
				{
					if (Box.Overlaps(T))
					{
						return false;
					}
				}
			}
			const FVector N = Gen.GetNormal(P.X, P.Y, 200.0);
			if (N.Z < 0.93)
			{
				return false;
			}
			L.Placed.Add({ M, FTransform(FQuat::FindBetweenNormals(FVector::UpVector, N) * YawQ(Facing), FVector(P, H(P))) });
			Box.H = D.Foot.GetExtent();
			Taken.Add(Box);
			L.Clearings.Add({ Box.C, Facing, Box.H - FVector2D(bGrowing ? 14.0 : 0.0, bGrowing ? 14.0 : 0.0), uint8(bGrowing ? 0 : 1) });
			return true;
		}

		/** A pump by a lane, its trough towards it, and as often as not a cart left standing near. */
		void PumpBy(const TArray<int32>& Along)
		{
			const int32 PumpM = Find(EKind::Pump, Style, 0), CartM = Find(EKind::Cart, Style, 0);
			for (int32 Try = 0; Try < 24 && Along.Num() > 0; ++Try)
			{
				const FLane& Ln = Lanes[Along[Rng.RangeInt(0, Along.Num() - 1)]];
				const FVector2D D = (Ln.B - Ln.A).GetSafeNormal(), Side = Perp(D) * (Rng.Unit() < 0.5f ? 1.0 : -1.0);
				const FVector2D At = FMath::Lerp(Ln.A, Ln.B, double(Rng.Range(0.1f, 0.9f)));
				// (Far enough back that all of it, trough and paving, is clear of the lane.)
				if (Place(PumpM, At + Side * (Ln.Width * 0.5 + 290.0), Turn(-Side, Rng.Range(-8.f, 8.f)), 20.0, 60.0, true))
				{
					if (Rng.Unit() < 0.6f)
					{
						if (OnSlope(CartM, At + Side * (Ln.Width * 0.5 + 260.0) + D * Rng.Range(480.f, 700.f), Turn(D, Rng.Range(-12.f, 12.f)), 10.0))
						{
							// Unhitched: tipped forward on its wheels until the shafts lie on the ground.
							FTransform& Cart = L.Placed.Last().Transform;
							const FVector Axle(0.0, 0.0, 60.0);
							const FQuat Tipped = Cart.GetRotation() * FQuat(FVector::RightVector, 0.164);
							Cart = FTransform(Tipped, Cart.TransformPosition(Axle) - Tipped.RotateVector(Axle));
						}
					}
					return;
				}
			}
		}

		/** The yard behind a cottage: fenced round, with vegetables in it, and a shed, a hen house, a wood stack or hay. */
		void Garden(const FVector2D& P, const FVector2D& Facing, const FMeshDef& Def)
		{
			if (Rng.Unit() < 0.4f)
			{
				// Firewood stacked along the side of the house, in the dry under its eaves.
				const double Sg = Rng.Unit() < 0.5f ? 1.0 : -1.0;
				OnSlope(Find(EKind::Woodpile, Style, 0), P + Perp(Facing) * (Sg * (Def.Foot.Max.Y + 34.0)) + Facing * Rng.Range(-120.f, 60.f), Perp(Facing) * Sg, 2.0);
			}
			if (Rng.Unit() < 0.15f)
			{
				return;
			}
			const float Uf = Rng.Unit();
			const EKind FenceKind = Style == EStyle::Northern ? (Uf < 0.35f ? EKind::Wattle : EKind::Fence)
				: (Style == EStyle::Colonial ? (Uf < 0.3f ? EKind::Wattle : EKind::Picket) : (Uf < 0.5f ? EKind::Wattle : (Uf < 0.5f + 0.4f * S.Stone ? EKind::StoneWall : EKind::Fence)));
			const int32 Fm = Find(FenceKind, Style, 0);
			const FVector2D Y = Perp(Facing);
			const double Back = Def.Foot.Min.X - 100.0, Depth = 900.0;
			const double Half = Def.Foot.Max.Y + 100.0;
			const int32 Along = FMath::Max(1, FMath::RoundToInt32(Depth / 300.0));
			const int32 Across = FMath::Max(1, FMath::RoundToInt32(2.0 * Half / 300.0));
			const double Seg = 300.0;
			auto Put = [&](const FVector2D& At, const FVector2D& Dir, double Long)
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
				B.H = FVector2D(30.0, Long * 0.5);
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
				// (Drawn out a little to reach the next length's post.)
				L.Placed.Add({ Fm, FTransform(FQuat::FindBetweenNormals(FVector::UpVector, N) * YawQ(Fx), FVector(At, H(At) - 3.0), FVector(1.0, Long / 300.0, 1.0)) });
				L.Clearings.Add({ At, Fx, FVector2D(40.0, Long * 0.5), 0 });
			};
			for (int32 s = 0; s < 2; ++s)
			{
				const double Sy = s == 0 ? -Half : Half;
				for (int32 i = 0; i < Along; ++i)
				{
					Put(P + Facing * (Back - (i + 0.5) * Seg) + Y * Sy, Facing, Seg);
				}
			}
			for (int32 i = 0; i < Across; ++i)
			{
				Put(P + Facing * (Back - Along * Seg) + Y * (-Half + (i + 0.5) * (2.0 * Half / Across)), Y, 2.0 * Half / Across);
			}
			// The far end of it dug over for vegetables, right across if it is wide enough for two beds.
			const double Bed0 = Half - 190.0 - 45.0;
			const double Far0 = Back - Depth + 165.0;
			for (const double Sy : { -1.0, 1.0 })
			{
				if (Bed0 >= 200.0 || Sy > 0.0)
				{
					OnSlope(Find(EKind::VegBed, Style, Rng.Unit() < 0.3f ? 1 : 0), P + Facing * Far0 + Y * (Bed0 >= 200.0 ? Sy * Bed0 : 0.0), Facing, 5.0, true);
				}
			}
			// And by the house whatever they have.
			const float Up = Rng.Unit();
			const double Side1 = Rng.Unit() < 0.5f ? 1.0 : -1.0, Close = Back - Rng.Range(230.f, 300.f);
			const FVector2D Spot = P + Facing * Close + Y * (Side1 * FMath::Max(Half - 260.0, 0.0));
			if (Up < 0.3f)
			{
				Place(Find(EKind::Shed, Style, 0), Spot, Turn(Y * -Side1, Rng.Range(-12.f, 12.f)), 10.0, 60.0, true);
			}
			else if (Up < 0.5f)
			{
				Place(Find(EKind::Shed, Style, 1), Spot, Y * -Side1, 10.0, 70.0, true);
			}
			else if (Up < 0.65f && Style != EStyle::Colonial)
			{
				Place(Find(EKind::Haystack, Style, 0), Spot, Turn(Facing, Rng.Range(0.f, 360.f)), 10.0, 60.0, true);
			}
			else if (Up < 0.8f)
			{
				Place(Find(Rng.Unit() < 0.5f ? EKind::Barrels : EKind::Crates, Style, 0), Spot, Turn(Facing, Rng.Range(0.f, 360.f)), 10.0, 60.0, true);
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

		static double YawDeg(const FVector2D& Dir) { return FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X)); }

		/** Whether a vessel floats at P with her bow along Dir: the sea floor under all of her (Room times her size) at
		 *  least her draft and Spare (cm) under the mean sea. */
		bool Floats(EOceanShipType Type, const FVector2D& P, const FVector2D& Dir, double SpareCm, double Room = 1.0) const
		{
			const FOceanShipSpec& Sp = OceanShips::Spec(Type);
			const double Need = -(Sp.DraftM * 100.0 + SpareCm);
			const FVector2D Across = Perp(Dir);
			const double HL = Sp.LengthM * 50.0 * Room, HB = Sp.BeamM * 50.0 * Room;
			for (int32 i = -2; i <= 2; ++i)
			{
				for (int32 j = -1; j <= 1; ++j)
				{
					const FVector2D Q = P + Dir * (HL * i * 0.5) + Across * (HB * j);
					if (!InWorld(Q) || H(Q) > Need)
					{
						return false;
					}
				}
			}
			return true;
		}

		/** The room a vessel lying at P takes (Margin cm round her). */
		static FObb2 BerthBox(EOceanShipType Type, const FVector2D& P, const FVector2D& Dir, double Margin)
		{
			const FOceanShipSpec& Sp = OceanShips::Spec(Type);
			FObb2 B;
			B.C = P;
			B.Ax = Dir.GetSafeNormal();
			B.H = FVector2D(Sp.LengthM * 50.0 + Margin, Sp.BeamM * 50.0 + Margin);
			return B;
		}
		TArray<FObb2> BerthBoxes;
		bool BerthFree(EOceanShipType Type, const FVector2D& P, const FVector2D& Dir, double Margin = 30.0) const
		{
			const FObb2 B = BerthBox(Type, P, Dir, Margin);
			for (const FObb2& T : BerthBoxes)
			{
				if (B.Overlaps(T))
				{
					return false;
				}
			}
			for (const FObb2& T : Taken)
			{
				if (B.Overlaps(T))
				{
					return false;
				}
			}
			return true;
		}
		void AddBerth(EOceanShipType Type, const FVector2D& P, const FVector2D& Dir, bool bAnchored)
		{
			FOceanBerth B;
			B.Pos = P;
			B.Yaw = YawDeg(Dir);
			B.Ship = uint8(Type);
			B.FloorCm = H(P);
			B.bAnchored = bAnchored;
			L.Berths.Add(B);
			BerthBoxes.Add(BerthBox(Type, P, Dir, 0.0));
		}

		/** The water's edge along plan r, walking in from out at sea (false where it is not sea out there). */
		bool WaterEdge(double r, double& OutF) const
		{
			for (double f = -20000.0; f < 15000.0; f += 100.0)
			{
				const double G = H(W(f, r));
				if (f <= -20000.0 && G > -40.0)
				{
					return false;
				}
				if (G > 0.0)
				{
					OutF = f;
					return true;
				}
			}
			return false;
		}

		/**
		 * A pier out from the shore at plan r: its root where the ground has risen to its deck, then out on piles over the
		 * beach and the shallows until the water at its end is deep enough for the biggest of Ships (MaxSegments of 6 m at
		 * most). Not ruler-straight: each length runs a degree or two off the last, most bend once on their way out (towards
		 * deeper water, clear of what is built), and a village's or a town's ends in a head across it (an L or a T) where the
		 * ships lie. A hamlet's is a narrow landing stage. At the land end a planked ramp comes down to the ground. Boats tied
		 * up along it; alongside its end, NumShips ships: the biggest of Ships that floats there.
		 */
		void Pier(double r, int32 MaxSegments, int32 Boats, const TArray<EOceanShipType>& Ships, int32 NumShips)
		{
			double Edge = 0.0;
			if (!S.bCoastal || !WaterEdge(r, Edge))
			{
				return;
			}
			// The deck stands clear of the highest spring tide and the waves on it.
			constexpr double Deck = 280.0;
			double Root = Edge;
			while (Root < Edge + 4000.0 && H(W(Root, r)) < Deck - 30.0)
			{
				Root += 100.0;
			}
			NumShips = Ships.Num() > 0 ? NumShips : 0;
			const EOceanShipType Biggest = NumShips > 0 ? Ships[0] : EOceanShipType::Rowboat;
			const double Need = OceanShips::Spec(Biggest).DraftM * 100.0 + (NumShips > 0 ? 130.0 : 100.0);
			const int32 MinSegments = FMath::Max(2, FMath::CeilToInt32((Root - Edge) / 600.0) + 1);
			const bool bStage = S.Tier == EOceanSettlementTier::Hamlet;
			const double Wide = bStage ? 0.6 : 1.0; // (a hamlet's landing stage is narrow)
			const double HalfW = 200.0 * Wide;
			auto Piece = [&](bool bHead) { return Find(bHead ? EKind::PierHead : EKind::Pier, Style, Rng.RangeInt(0, NumVariants(bHead ? EKind::PierHead : EKind::Pier) - 1)); };
			auto Lay = [&](int32 Mesh, const FVector2D& At, const FVector2D& Dir, double LenScale)
			{
				// (The lengths lap a little; each a hair higher or lower than the last, so their boards do not fight.)
				const double Up = (L.Placed.Num() & 1) ? 0.5 : -0.5;
				L.Placed.Add({ Mesh, FTransform(YawQ(Dir), FVector(At, Deck + Up), FVector(LenScale * 1.035, Wide, 1.0)) });
				FObb2 B;
				B.C = At;
				B.Ax = Dir;
				B.H = FVector2D(300.0 * LenScale, HalfW + 5.0);
				Taken.Add(B);
				L.Clearings.Add({ At, Dir, FVector2D(300.0 * LenScale, HalfW + 40.0), 1 });
			};
			// (Clear of everything but its own lengths.)
			const int32 TakenBefore = Taken.Num();
			auto Clear = [&](const FVector2D& At, const FVector2D& Dir, double Ahead = 300.0, double Beside = 60.0)
			{
				FObb2 B;
				B.C = At + Dir * (Ahead - 300.0);
				B.Ax = Dir;
				B.H = FVector2D(Ahead, HalfW + Beside);
				for (int32 i = 0; i < TakenBefore; ++i)
				{
					if (B.Overlaps(Taken[i]))
					{
						return false;
					}
				}
				return InWorld(At);
			};
			// Out from the root, square to the shore at first.
			FVector2D Dir = -F;
			FVector2D At = W(Root - 250.0, r);
			const int32 BendAt = Rng.Unit() < (bStage ? 0.4f : 0.85f) ? Rng.RangeInt(2, 4) : -1;
			TArray<TPair<FVector2D, FVector2D>> Stem; // each length's middle and way
			for (int32 n = 0; n < MaxSegments; ++n)
			{
				const double Depth = -H(At + Dir * 300.0);
				bool bLast = n == MaxSegments - 1 || (n + 1 >= MinSegments && Depth >= Need);
				const FVector2D Joint = At + Dir * 300.0;
				FVector2D NextDir = Dir;
				// (Out from the shore, well clear of the other piers: ships lie between them.)
				auto Free = [&](const FVector2D& Try) { return n < 2 ? Clear(Joint + Try * 300.0, Try) : Clear(Joint + Try * 300.0, Try, 900.0, 900.0); };
				bool bFree = false;
				if (!bLast && n == BendAt)
				{
					// Of a bend either way, the one into deeper water whose way is clear.
					double Best = -1e30;
					for (const double Sign : { -1.0, 1.0 })
					{
						const FVector2D Try = Turn(Dir, Sign * Rng.Range(16.f, 30.f));
						const double Deep = -H(Joint + Try * 1200.0);
						if (Free(Try) && Deep > Best)
						{
							Best = Deep;
							NextDir = Try;
							bFree = true;
						}
					}
				}
				const bool bBend = bFree;
				if (!bLast && !bFree)
				{
					// Straight on, near enough; or as little aside as takes it past what is in its way; or it ends here.
					const double Kink = Rng.Range(-2.6f, 2.6f);
					for (const double Deg : { Kink, 10.0, -10.0, 20.0, -20.0, 32.0, -32.0 })
					{
						const FVector2D Try = Turn(Dir, Deg);
						if (Free(Try))
						{
							NextDir = Try;
							bFree = true;
							break;
						}
					}
				}
				bLast |= !bFree;
				Lay(Piece(bLast && bStage), At, Dir, 1.0);
				Stem.Add({ At, Dir });
				if (bLast)
				{
					break;
				}
				if (bBend || FVector2D::DotProduct(NextDir, Dir) < 0.996)
				{
					// The corner: a square of deck turned halfway, over the gap between the two.
					Lay(Piece(false), Joint, (Dir + NextDir).GetSafeNormal(), HalfW / 300.0);
				}
				Dir = NextDir;
				At = Joint + Dir * 300.0;
			}
			FVector2D Tip = At + Dir * 300.0;
			// The head across its end: an L or a T (not on a landing stage).
			const FVector2D Across = Perp(Dir);
			int32 HeadSide = 0; // 0 none, 1 or -1 an L that way, 2 a T
			if (!bStage && S.Tier >= EOceanSettlementTier::Village && Stem.Num() >= 3)
			{
				const int32 Arms = S.Tier >= EOceanSettlementTier::Town ? 2 : 1;
				const double Want = Rng.Unit() < (S.Tier >= EOceanSettlementTier::Town ? 0.75f : 0.5f) ? 2.0 : (Rng.Unit() < 0.5f ? 1.0 : -1.0);
				for (const double Side : { -1.0, 1.0 })
				{
					if (Want != 2.0 && Side != Want)
					{
						continue;
					}
					const FVector2D Base = Tip - Dir * HalfW;
					bool bAll = true;
					for (int32 k = 0; k < Arms && bAll; ++k)
					{
						const FVector2D Arm = Base + Across * Side * (HalfW + 300.0 + k * 600.0);
						bAll = Clear(Arm, Across) && -H(Arm) > Need * 0.7;
						if (bAll)
						{
							Lay(Piece(false), Arm, Across, 1.0);
						}
					}
					HeadSide = HeadSide == 0 ? int32(Side) : 2;
				}
			}
			PierTips.Add(Tip);
			// A ramp down to the ground at the land end, where it is lower than the deck: as long as it takes to be gentle.
			double RampLen = 300.0;
			for (int32 i = 0; i < 4; ++i)
			{
				RampLen = FMath::Clamp((Deck - H(W(Root + 50.0 + RampLen, r))) / 0.26, 250.0, 1000.0);
			}
			const double Drop = Deck - H(W(Root + 50.0 + RampLen, r));
			if (Drop > 380.0)
			{
				StepsDown(W(Root + 50.0, r), F, Deck, Deck - H(W(Root + 60.0, r)) + 4.0, 2.4 * Wide);
				RampLen = 300.0;
			}
			else if (Drop > 12.0)
			{
				L.Placed.Add({ Find(EKind::PierRamp, Style, 0), FTransform(YawQ(F), FVector(W(Root + 45.0, r), Deck), FVector(RampLen / 600.0, Wide, Drop / 100.0)) });
				FObb2 B;
				B.C = W(Root + 50.0 + RampLen * 0.5, r);
				B.Ax = F;
				B.H = FVector2D(RampLen * 0.5, HalfW + 10.0);
				Taken.Add(B);
			}
			L.Clearings.Add({ W(Root + 50.0 + RampLen * 0.5, r), F, FVector2D(RampLen * 0.5 + 60.0, HalfW + 30.0), 1 });
			// Ships at its end: along the head's seaward face if it has one, or else alongside the end, bow out to sea.
			const double FirstSide = Rng.Unit() < 0.5f ? 1.0 : -1.0;
			for (int32 k = 0; k < NumShips; ++k)
			{
				const double Side = k % 2 == 0 ? FirstSide : -FirstSide;
				for (const EOceanShipType T : Ships)
				{
					const FOceanShipSpec& Sp = OceanShips::Spec(T);
					FVector2D P, Bow;
					if (HeadSide == 2 || (HeadSide != 0 && k == 0))
					{
						const double Along = HeadSide == 2 ? Side : double(HeadSide);
						P = Tip + Dir * (Sp.BeamM * 50.0 + 70.0) + Across * Along * (Sp.LengthM * 25.0);
						Bow = Across * Along;
					}
					else if (HeadSide != 0)
					{
						// (An L's second ship alongside the stem, on the side away from its arm.)
						P = Tip - Dir * (Sp.LengthM * 25.0 + 2.0 * HalfW) - Across * double(HeadSide) * (HalfW + Sp.BeamM * 50.0 + 70.0);
						Bow = Dir;
					}
					else
					{
						P = Tip - Dir * (Sp.LengthM * 25.0) + Across * Side * (HalfW + Sp.BeamM * 50.0 + 70.0);
						Bow = Dir;
					}
					if (Floats(T, P, Bow, 100.0) && BerthFree(T, P, Bow))
					{
						AddBerth(T, P, Bow, false);
						break;
					}
				}
			}
			// Boats tied up along it, where there is water under them at half tide (at low water they settle on the sand).
			for (int32 b = 0; b < Boats && Stem.Num() > 1; ++b)
			{
				const EOceanShipType T = S.Tier >= EOceanSettlementTier::Village && Rng.Unit() < 0.4f ? EOceanShipType::Longboat : EOceanShipType::Rowboat;
				const FOceanShipSpec& Sp = OceanShips::Spec(T);
				for (int32 Try = 0; Try < 8; ++Try)
				{
					const TPair<FVector2D, FVector2D>& Seg = Stem[Rng.RangeInt(1, Stem.Num() - 1)];
					const double Side = Rng.Unit() < 0.5f ? 1.0 : -1.0;
					const FVector2D Way = Rng.Unit() < 0.5f ? Seg.Value : -Seg.Value;
					const FVector2D P = Seg.Key + Seg.Value * Rng.Range(-150.f, 150.f) + Perp(Seg.Value) * Side * (HalfW + Sp.BeamM * 50.0 + 45.0);
					if (H(P) < -(Sp.DraftM * 100.0 + 20.0) && BerthFree(T, P, Way))
					{
						AddBerth(T, P, Way, false);
						break;
					}
				}
			}
			Place(Find(Rng.Unit() < 0.5f ? EKind::Barrels : EKind::Crates, Style, 0), W(Root + 150.0 + RampLen, r + 420.0), F, 20.0, 200.0, false);
			// A track up from it, curving into the nearest lane there is ahead (or straight up, where none is near): where
			// nothing stands in the way.
			const FVector2D Foot = W(Root + RampLen + 60.0, r);
			FVector2D To = W(FMath::Max(Root + RampLen + 2400.0, 2500.0), r);
			double Nearest = 6000.0;
			for (const FLane& Ln : Lanes)
			{
				const double Len = (Ln.B - Ln.A).Size();
				for (double t = 0.0; t <= Len && Len > 1.0; t += 200.0)
				{
					const FVector2D P = Ln.A + (Ln.B - Ln.A) * (t / Len);
					const double Ahead = FVector2D::DotProduct(P - Foot, F), Beside = FMath::Abs(FVector2D::DotProduct(P - Foot, Perp(F)));
					const double Cost = Ahead + Beside * 1.6;
					if (Ahead > -Ln.Width * 0.5 && Ahead > Beside * 0.35 - Ln.Width * 0.5 && Cost < Nearest && InWorld(P) && H(P) > 90.0)
					{
						Nearest = Cost;
						To = P;
					}
				}
			}
			const double Way = (To - Foot).Size();
			const FVector2D Turn1 = Foot + (F * 0.7 + (To - Foot).GetSafeNormal() * 0.3).GetSafeNormal() * Way * 0.45;
			bool bClear = Way > 300.0; // (nearer than that, the ramp comes down on the lane itself)
			for (const TPair<FVector2D, FVector2D>& Leg : { TPair<FVector2D, FVector2D>(Foot, Turn1), TPair<FVector2D, FVector2D>(Turn1, To) })
			{
				FObb2 Track;
				Track.C = (Leg.Key + Leg.Value) * 0.5;
				Track.Ax = (Leg.Value - Leg.Key).GetSafeNormal();
				Track.H = FVector2D(FMath::Max((Leg.Value - Leg.Key).Size() * 0.5 - 40.0, 10.0), 190.0);
				for (const FObb2& T : Taken)
				{
					bClear &= !Track.Overlaps(T);
				}
			}
			if (bClear)
			{
				Lanes[AddLaneW(Foot, Turn1, 380.0, false)].bJoin = true;
				AddLaneW(Turn1, To, 380.0, false);
			}
		}

		/** Rowing boats drawn up on the sand above the water's edge, near plan r (the tide floats them off again). */
		void BeachBoats(double r, int32 Count)
		{
			if (!S.bCoastal)
			{
				return;
			}
			for (int32 b = 0; b < Count; ++b)
			{
				for (int32 Try = 0; Try < 8; ++Try)
				{
					const double Rr = r + Rng.Range(-2500.f, 2500.f);
					double Edge = 0.0;
					if (!WaterEdge(Rr, Edge))
					{
						continue;
					}
					const FVector2D P = W(Edge + Rng.Range(150.f, 450.f), Rr);
					const FVector2D Dir = Turn(F, Rng.Range(-25.f, 25.f));
					const double G = H(P);
					if (G > 10.0 && G < 150.0 && BerthFree(EOceanShipType::Rowboat, P, Dir, 60.0))
					{
						AddBerth(EOceanShipType::Rowboat, P, Dir, false);
						break;
					}
				}
			}
		}

		/** Ships at anchor off the harbour, beyond its piers, all lying the same way to the wind and the tide. */
		void Anchorage(int32 Count, const TArray<EOceanShipType>& Ships)
		{
			if (!S.bCoastal || Count <= 0 || Ships.Num() == 0)
			{
				return;
			}
			double Beyond = -2000.0;
			for (const FVector2D& T : PierTips)
			{
				Beyond = FMath::Min(Beyond, FVector2D::DotProduct(T - O, F));
			}
			const FVector2D Dir = Turn(-F, Rng.Range(40.f, 100.f) * (Rng.Unit() < 0.5f ? 1.f : -1.f));
			for (int32 k = 0; k < Count; ++k)
			{
				const EOceanShipType T = Ships[k % Ships.Num()];
				for (int32 Try = 0; Try < 24; ++Try)
				{
					const FVector2D P = W(Beyond - Rng.Range(3000.f, 30000.f), Rng.Range(-18000.f, 18000.f));
					if (Floats(T, P, Dir, 250.0, 1.6) && BerthFree(T, P, Dir, 1500.0))
					{
						AddBerth(T, P, Dir, true);
						break;
					}
				}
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
				for (double f = -16000.0; f < 8000.0; f += 100.0)
				{
					if (H(W(f, r)) > 30.0)
					{
						Edge = f;
						break;
					}
				}
				if (Edge < -1e29 || H(W(Edge - 1500.0, r)) > -250.0)
				{
					continue; // (a quay wants deep water at its foot: on a beach, the piers do instead)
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
			if (Lo < 120.0 || Hi - Lo > 300.0 || WetIn(C, F, FVector2D(Hf + 300.0, Hf + 300.0)))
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
							StepsDown(Foot, Out, Z, Z - G + 4.0, 2.6);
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

		/** A wooden bridge for a lane over a stream, from one bank to the other: false if it is too wide to bridge. */
		bool Bridge(const FVector2D& A, const FVector2D& B, double Width)
		{
			const double Span = FVector2D::Distance(A, B);
			if (Span > 3600.0 || Span < 100.0 || !InWorld(A) || !InWorld(B))
			{
				return false;
			}
			const FVector2D D = (B - A) / Span, N = Perp(D);
			double Deck = FMath::Max(H(A), H(B));
			double WaterZ = 0.0;
			for (int32 i = 1; i < 8; ++i)
			{
				const FVector2D P = FMath::Lerp(A, B, i / 8.0);
				if (Gen.GetWaterSurface(P.X, P.Y, WaterZ))
				{
					Deck = FMath::Max(Deck, WaterZ + 60.0);
				}
			}
			Deck += 8.0;
			const int32 Count = FMath::CeilToInt32(Span / 600.0);
			const int32 PierM = Find(EKind::Pier, Style, 0), RailM = Find(EKind::Fence, Style, 0);
			for (int32 i = 0; i < Count; ++i)
			{
				L.Placed.Add({ PierM, FTransform(YawQ(D), FVector(FMath::Lerp(A, B, (i + 0.5) / Count), Deck), FVector(Span / (Count * 600.0), Width / 400.0, 1.0)) });
			}
			// Rails either side (a fence runs along its Y).
			const int32 Rails = FMath::Max(1, FMath::RoundToInt32(Span / 300.0));
			for (int32 i = 0; i < Rails; ++i)
			{
				for (double Side : { -1.0, 1.0 })
				{
					L.Placed.Add({ RailM, FTransform(YawQ(N * Side), FVector(FMath::Lerp(A, B, (i + 0.5) / Rails) + N * (Side * (Width * 0.5 - 12.0)), Deck), FVector(1.0, Span / (Rails * 300.0), 1.0)) });
				}
			}
			// Steps down where a bank is lower than the deck.
			for (int32 e = 0; e < 2; ++e)
			{
				const FVector2D Way = e == 0 ? -D : D;
				const FVector2D End = e == 0 ? A : B;
				const double G = H(End + Way * 80.0);
				if (Deck - G > 38.0)
				{
					StepsDown(End, Way, Deck, Deck - G + 4.0, FMath::Max(Width / 180.0, 1.5));
				}
			}
			L.Clearings.Add({ (A + B) * 0.5, D, FVector2D(Span * 0.5 + 150.0, Width * 0.5 + 60.0), 1 });
			return true;
		}

		/** Paves the lanes where they pass buildings, bridges the streams, and keeps their paths for the people. */
		void PaveLanes()
		{
			for (int32 Li = 0; Li < Lanes.Num(); ++Li)
			{
				const FLane& Ln = Lanes[Li];
				const EKind LaneKind = Ln.bCobble ? EKind::LaneCobble : EKind::LaneDirt;
				const int32 Strips[2] = { Find(LaneKind, Style, LaneStrip), Find(LaneKind, Style, Ln.bCobble ? LaneStrip : LaneStripB) };
				const int32 Patch = Find(LaneKind, Style, LanePatch);
				const FVector2D Chord = (Ln.B - Ln.A).GetSafeNormal();
				const double Len = (Ln.B - Ln.A).Size();
				// A winding lane's pieces run into each other in a curve: through its bends, heading between the pieces either side.
				const bool bFrom = Li > 0 && Lanes[Li - 1].bJoin && Lanes[Li - 1].B.Equals(Ln.A, 1.0), bTo = Ln.bJoin && Lanes.IsValidIndex(Li + 1);
				const FVector2D T0 = (bFrom ? (Ln.B - Lanes[Li - 1].A).GetSafeNormal() : Chord) * Len, T1 = (bTo ? (Lanes[Li + 1].B - Ln.A).GetSafeNormal() : Chord) * Len;
				auto Along = [&](double t)
				{
					const double s = FMath::Clamp(t / FMath::Max(Len, 1.0), 0.0, 1.0), s2 = s * s, s3 = s2 * s;
					return Ln.A * (2.0 * s3 - 3.0 * s2 + 1.0) + T0 * (s3 - 2.0 * s2 + s) + Ln.B * (3.0 * s2 - 2.0 * s3) + T1 * (s3 - s2);
				};
				auto Heading = [&](double t)
				{
					const FVector2D V = Along(t + 40.0) - Along(t - 40.0);
					return V.SizeSquared() > 1.0 ? V.GetSafeNormal() : Chord;
				};
				TArray<FVector> Run;
				// (Grass grows in over a lane's edges; a street's cobbles are kept clear of it.)
				const double Bare = Ln.Width * 0.5 - (Ln.bCobble ? 25.0 : FMath::Min(Ln.Width * 0.13, 60.0));
				auto EndRun = [&]()
				{
					if (Run.Num() >= 2)
					{
						L.Paths.Add(TPair<FVector, FVector>(Run[0], Run.Last()));
						// Its ends round, not cut off square.
						const FVector2D In = FVector2D(Run[1] - Run[0]).GetSafeNormal(), Off = FVector2D(Run.Last() - Run.Last(1)).GetSafeNormal();
						LaneTile(Patch, FVector2D(Run[0]) - In * 130.0, In, Ln.Width * 1.04, Ln.Width * 1.04, true);
						LaneTile(Patch, FVector2D(Run.Last()) + Off * 130.0, Off, Ln.Width * 1.04, Ln.Width * 1.04, true);
					}
					Run.Reset();
				};
				double CrossFrom = -1.0; // (how far along the lane the near bank of a stream is, while it is in one)
				for (double t = 150.0; t < Len; t += 300.0)
				{
					const FVector2D P = Along(t), D = Heading(t);
					// (A town's main street and its waterfront are paved from end to end.)
					bool bNear = S.Tier >= EOceanSettlementTier::Town && Li <= 1;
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
					if (bNear && G > -300.0 && WetIn(P, D, FVector2D(150.0, Ln.Width * 0.35)))
					{
						CrossFrom = CrossFrom < 0.0 ? FMath::Max(t - 150.0, 0.0) : CrossFrom;
						continue;
					}
					if (CrossFrom >= 0.0)
					{
						if (!bNear || G < 90.0 || !Bridge(Along(CrossFrom), Along(t - 150.0), Ln.Width))
						{
							EndRun();
						}
						CrossFrom = -1.0;
					}
					if (!bNear || G < 90.0)
					{
						EndRun();
						continue;
					}
					// (No two lengths running the same: of two shapes, either way round, a little wider or narrower.)
					const uint32 Pick = FProcNoise::Hash(uint32(FMath::FloorToInt32(P.X / 50.0)), uint32(FMath::FloorToInt32(P.Y / 50.0)), 71u);
					if (!LaneTile(Strips[Pick & 1u], P, (Pick & 2u) ? D : -D, 330.0, Ln.Width * (Ln.bCobble ? 1.0 : 1.0 + 0.1 * double((Pick >> 4) & 3u) / 3.0)))
					{
						EndRun();
						continue;
					}
					L.Clearings.Add({ P, D, FVector2D(170.0, Bare), 0 });
					Run.Add(FVector(P, G));
				}
				const bool bPavedToEnd = Run.Num() > 0;
				EndRun();
				if (Ln.bJoin && bPavedToEnd && InWorld(Ln.B) && H(Ln.B) > 90.0 && !WetAt(Ln.B))
				{
					LaneTile(Patch, Ln.B, Heading(Len), Ln.Width * 1.12, Ln.Width * 1.12);
					L.Clearings.Add({ Ln.B, Heading(Len), FVector2D(Bare, Bare), 0 });
				}
			}
		}

		/**
		 * How well off the people living at a spot are: the bigger the place, the better off; better off nearer its middle;
		 * and one side of it is the better quarter (the other the poorer).
		 */
		EWealth WealthAt(const FVector2D& P)
		{
			static const double Base[] = { -0.12, 0.1, 0.2, 0.26 };
			const FVector2D Off = P - Center2;
			const double D = Off.Size() / FMath::Max(S.RadiusCm, 1.0);
			const double Quarter = Off.IsNearlyZero() ? 0.0 : FMath::Cos(FMath::Atan2(Off.Y, Off.X) - RichWay) * FMath::Min(D * 4.0, 1.0);
			// (A village's middle is no merchants' quarter: cottagers, and a farmer or two who does well.)
			const double Middle = S.Tier == EOceanSettlementTier::Village ? 0.2 : 0.4;
			const double V = Base[FMath::Clamp(int32(S.Tier), 0, 3)] + Middle * (1.0 - FMath::SmoothStep(0.05, 0.6, D)) + 0.25 * Quarter + Rng.Range(-0.15f, 0.15f);
			return V < 0.25 ? EWealth::Poor : (V < 0.5 ? EWealth::Middling : (V < 0.72 ? EWealth::WellOff : EWealth::Rich));
		}

		/** The house for a spot: its kind by the place and where in it (terraces in a town's middle, cottages on the edges), its
		 *  look by who lives there (hovels for the poor, stone and slate, and a mansion or two, for the rich). */
		int32 PickHouse(const FVector2D& P)
		{
			const double D = FVector2D::Distance(P, Center2) / FMath::Max(S.RadiusCm, 1.0);
			const float U = Rng.Unit();
			EKind K;
			switch (S.Tier)
			{
			case EOceanSettlementTier::Hamlet:
				K = EKind::Cottage;
				break;
			case EOceanSettlementTier::Village:
				K = D < 0.45 ? (U < 0.35f ? EKind::House : EKind::Cottage) : (U < 0.15f ? EKind::House : EKind::Cottage);
				break;
			case EOceanSettlementTier::Town:
				K = D < 0.4 ? (U < 0.45f ? EKind::Townhouse : (U < 0.9f ? EKind::House : EKind::Cottage))
					: (D < 0.7 ? (U < 0.12f ? EKind::Townhouse : (U < 0.65f ? EKind::House : EKind::Cottage)) : (U < 0.25f ? EKind::House : EKind::Cottage));
				break;
			default:
				K = D < 0.45 ? (U < 0.78f ? EKind::Townhouse : EKind::House)
					: (D < 0.75 ? (U < 0.35f ? EKind::Townhouse : (U < 0.85f ? EKind::House : EKind::Cottage)) : (U < 0.45f ? EKind::House : EKind::Cottage));
				break;
			}
			const EWealth Wl = WealthAt(P);
			const float U2 = Rng.Unit();
			switch (Wl)
			{
			case EWealth::Poor:
				// The poor in hovels (in a terrace, rooms in an old townhouse).
				if (K == EKind::Cottage || K == EKind::House)
				{
					K = U2 < 0.65f ? EKind::Hovel : EKind::Cottage;
				}
				else if (K == EKind::Townhouse && U2 < 0.4f)
				{
					K = EKind::Hovel; // (the back lanes of the poor quarter)
				}
				break;
			case EWealth::WellOff:
				if (K == EKind::Cottage && S.Tier >= EOceanSettlementTier::Village && U2 < 0.5f)
				{
					K = EKind::House;
				}
				break;
			case EWealth::Rich:
				// A mansion where there is room for one (the manor of a village; a few merchants' in a town or a city).
				if (S.Tier >= EOceanSettlementTier::Village && U2 < (K == EKind::Townhouse ? 0.2f : 0.6f))
				{
					K = EKind::Mansion; // (no more than so many of them: see BuildLots)
				}
				else if (K == EKind::Cottage)
				{
					K = EKind::House;
				}
				break;
			default:
				break;
			}
			// Built of what is at hand there (huts of boards under palm thatch only in the tropics).
			const OceanBuildings::FLocalStuff Local{ S.Woods, S.Stone, S.Clay, S.Dry };
			uint32 Skip = 0;
			if (Style == EStyle::Colonial && S.TempC < FProcWorldGenerator::TropicalMinC)
			{
				Skip = K == EKind::Hovel ? 1u : (K == EKind::Cottage ? (1u << 2) | (1u << 5) : 0u);
			}
			return FindForPlace(K, Style, Wl, Rng.NextUInt(), Local, Skip);
		}

		void Plan()
		{
			const bool bCoast = S.bCoastal;
			// It grows round its square, not round its site's middle (which is further inland).
			if (S.Tier != EOceanSettlementTier::Hamlet)
			{
				Center2 = W(S.Tier == EOceanSettlementTier::Village ? 6000.0 : (S.Tier == EOceanSettlementTier::Town ? 9500.0 : 14000.0), 0.0);
			}
			auto Pick = [this](const FVector2D& P) { return PickHouse(P); };
			switch (S.Tier)
			{
			case EOceanSettlementTier::Hamlet:
			{
				Cap = Rng.RangeInt(3, 6);
				const double Core = Rules(S.Tier).CoreCm;
				// Its track runs up past its middle (on a coast, from near the shore: but not across the low ground by the beach).
				const double Mid = FVector2D::DotProduct(Center2 - O, F);
				const double f0 = bCoast ? FMath::Max(1500.0, Mid - 3500.0) : Core * 0.3, f1 = f0 + 7500.0;
				const TArray<int32> Track = AddWinding(f0, 0, f1, Rng.Range(-1500.f, 1500.f), 350.0, false, 1200.0, 2500.0);
				const FLane& MidLane = Lanes[Track[Track.Num() / 2]];
				const FVector2D WellAt = (MidLane.A + MidLane.B) * 0.5 + Perp((MidLane.B - MidLane.A).GetSafeNormal()) * 550.0;
				Place(Find(EKind::Well, Style, 0), WellAt, F, 50.0, 150.0, true);
				L.Arrival = FVector(WellAt - Perp((MidLane.B - MidLane.A).GetSafeNormal()) * 350.0, 0.0);
				for (const int32 i : Track)
				{
					LotsAlong(Lanes[i], 1.0, Pick);
					LotsAlong(Lanes[i], -1.0, Pick);
				}
				BuildLots();
				if (Rng.Unit() < 0.35f)
				{
					PumpBy(Track);
				}
				Pier(0.0, 10, Rng.RangeInt(1, 2), {}, 0);
				BeachBoats(0.0, Rng.RangeInt(0, 2));
				break;
			}
			case EOceanSettlementTier::Village:
			{
				Cap = Rng.RangeInt(10, 20);
				// (Cobbled in the warm lands, and wherever the ground is sand: a track of earth would not show on it.)
				// (A warm land's village is cobbled round a paved square; elsewhere its lanes are trodden earth, winding with the lie
				// of the land, and they meet at a green with the well on it.)
				const bool bCob = Style == EStyle::Colonial;
				// (Each runs on through the middle in one line; they do not meet square.)
				TArray<int32> Main = AddWinding(1200.0, 0, 6000.0, 0, 500.0, bCob, 900.0, 2400.0);
				Lanes[Main.Last()].bJoin = true;
				Main.Append(AddWinding(6000.0, 0, 12500.0, Rng.Range(-2600.f, 2600.f), 450.0, bCob, 1300.0, 2400.0));
				const double Skew = Rng.Range(-1600.f, 1600.f);
				TArray<int32> Across = AddWinding(6000.0 + Skew, -6500.0, 6000.0, 0.0, 400.0, false, 1100.0, 2400.0);
				Lanes[Across.Last()].bJoin = true;
				Across.Append(AddWinding(6000.0, 0.0, 6000.0 - Skew * Rng.Range(0.2f, 1.f), 6500.0, 400.0, false, 1100.0, 2400.0));
				if (bCob)
				{
					AddSquare(6000.0, 0.0, 1100.0, true);
				}
				else
				{
					AddGreen(6000.0, 0.0, 1300.0);
				}
				Place(Find(EKind::Well, Style, 0), W(6000.0, bCob ? 0.0 : 600.0), F, 0.0, 200.0, false);
				L.Arrival = FVector(W(6000.0, 500.0), 0.0);
				SpecialOnHigh(EKind::Chapel, 6000.0, 0.0, 2900.0, 4800.0);
				OnLane(EKind::Tavern, Main[FMath::Min(1, Main.Num() - 1)], 300.0, -1.0, 250.0);
				Special(EKind::Windmill, 15000.0, Rng.Unit() < 0.5f ? 4000.0 : -4000.0, -F);
				if (bCoast)
				{
					OnLane(EKind::Warehouse, Across[0], 500.0, 1.0, 300.0);
				}
				for (const int32 i : Main)
				{
					LotsAlong(Lanes[i], 1.0, Pick);
					LotsAlong(Lanes[i], -1.0, Pick);
				}
				for (const int32 i : Across)
				{
					LotsAlong(Lanes[i], 1.0, Pick, 1500.0);
					LotsAlong(Lanes[i], -1.0, Pick, 1500.0);
				}
				BuildLots();
				PumpBy(Main);
				PumpBy(Across);
				const double Pr = Rng.Range(-1500.f, 1500.f);
				Pier(Pr, 24, Rng.RangeInt(2, 3), { EOceanShipType::Sloop, EOceanShipType::Longboat }, Rng.Unit() < 0.6f ? 1 : 0);
				BeachBoats(Pr, Rng.RangeInt(0, 2));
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
				AddLane(9500.0, -5500.0, 9500.0, -1800.0, 500.0, true);     // 7, 8 from the square to the streets either side
				AddLane(9500.0, 1800.0, 9500.0, 5500.0, 500.0, true);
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
				Pier(-2500.0, 45, 3, { EOceanShipType::Brigantine, EOceanShipType::Schooner, EOceanShipType::Sloop, EOceanShipType::Longboat }, 2);
				Pier(4500.0, 38, 2, { EOceanShipType::Schooner, EOceanShipType::Sloop, EOceanShipType::Longboat }, 1);
				Anchorage(Rng.RangeInt(0, 1), { EOceanShipType::Brigantine, EOceanShipType::Schooner });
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
				AddLane(13500.0, -5000.0, 13500.0, -2200.0, 600.0, true);      // from the square to the streets either side
				AddLane(13500.0, 2200.0, 13500.0, 5000.0, 600.0, true);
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
				Pier(-9000.0, 55, 4, { EOceanShipType::Frigate, EOceanShipType::Brigantine, EOceanShipType::Schooner, EOceanShipType::Sloop }, 2);
				Pier(1500.0, 50, 4, { EOceanShipType::Brigantine, EOceanShipType::Schooner, EOceanShipType::Sloop }, 2);
				Pier(12000.0, 55, 3, { EOceanShipType::Frigate, EOceanShipType::Brigantine, EOceanShipType::Schooner }, 2);
				Anchorage(Rng.RangeInt(2, 3), { EOceanShipType::Galleon, EOceanShipType::Frigate, EOceanShipType::Galleon, EOceanShipType::Brigantine });
				break;
			}
			}
			PaveLanes();
			if (L.Arrival.IsZero())
			{
				L.Arrival = FVector(Center2, 0.0);
			}
			// (Dry land to stand on: the nearest, if a stream runs through the middle of the place.)
			const FVector2D Wanted(L.Arrival);
			auto Good = [this](const FVector2D& P) { return InWorld(P) && H(P) > 110.0 && !WetIn(P, F, FVector2D(120.0, 120.0)); };
			for (int32 i = 1; i <= 160 && !Good(FVector2D(L.Arrival)); ++i)
			{
				const double A = i * 2.399963, Rr = 260.0 * FMath::Sqrt(double(i));
				const FVector2D P = Wanted + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Rr;
				bool bClear = true;
				for (const FObb2& T : Taken)
				{
					FObb2 Me;
					Me.C = P;
					Me.H = FVector2D(120.0, 120.0);
					bClear &= !Me.Overlaps(T);
				}
				if (bClear)
				{
					L.Arrival = FVector(P, 0.0);
				}
			}
			L.Arrival.Z = H(FVector2D(L.Arrival)) + 5.0;
			L.Middle = FVector(Center2, H(Center2));
			// The way to look from there: where the most houses are in view (near ones first, but none right in the face).
			double BestLook = -1.0;
			for (int32 k = 0; k < 36; ++k)
			{
				const double A = 2.0 * PI * k / 36.0;
				const FVector2D Way(FMath::Cos(A), FMath::Sin(A));
				double Seen = 0.0;
				for (const FOceanPlaced& P : L.Placed)
				{
					if (!Catalogue()[P.Mesh].bBuilding)
					{
						continue;
					}
					const FVector2D To = FVector2D(P.Transform.GetLocation()) - FVector2D(L.Arrival);
					const double Far = FMath::Max(To.Size(), 1.0);
					const double Facing = FVector2D::DotProduct(To / Far, Way);
					if (Facing > 0.75 && Far < 15000.0)
					{
						Seen += Far < 1000.0 ? -1.0 : Facing * FMath::Min(4000.0 / Far, 1.0);
					}
				}
				if (Seen > BestLook)
				{
					BestLook = Seen;
					L.ArrivalYaw = FMath::RadiansToDegrees(A);
				}
			}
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

double FOceanSettlementMap::LayOut(const FOceanSettlement& S, FOceanSettlementLayout& Out) const
{
	struct FTry
	{
		double Along, Back, Turn;
	};
	static const FTry Small[] = { { 0, 0, 0 }, { 4500, 0, 0 }, { -4500, 0, 0 }, { 0, 3000, 0 }, { 4500, 3000, 0 }, { -4500, 3000, 0 }, { 9000, 0, 0 }, { -9000, 0, 0 },
		{ 0, 6000, 0 }, { 4500, 6000, 0 }, { -4500, 6000, 0 }, { 9000, 3000, 0 }, { -9000, 3000, 0 } };
	static const FTry Big[] = { { 0, 0, 0 }, { 6000, 0, 0 }, { -6000, 0, 0 }, { 0, 2500, 0 } };
	static const FTry Inland[] = { { 0, 0, 0 }, { 0, 0, 90 }, { 0, 0, 45 }, { 0, 0, 135 }, { 5000, 0, 0 }, { -5000, 0, 0 }, { 0, 5000, 90 }, { 0, -5000, 90 },
		// (Further off, where a river runs through the middle of the site.)
		{ 9500, 0, 0 }, { -9500, 0, 0 }, { 0, 9500, 90 }, { 0, -9500, 90 }, { 8000, 8000, 45 }, { -8000, 8000, 45 }, { 8000, -8000, 45 }, { -8000, -8000, 45 } };
	const TArrayView<const FTry> Tries = !S.bCoastal ? MakeArrayView(Inland) : (S.Tier >= EOceanSettlementTier::Town ? MakeArrayView(Big) : MakeArrayView(Small));
	const FProcDetailScope FullDetail(0.0);
	double Best = -1.0;
	FString Why;
	for (const FTry& T : Tries)
	{
		FOceanSettlementLayout L;
		FPlanner Planner(Gen, S, L);
		if (!Planner.Shift(T.Along, T.Back, T.Turn))
		{
			continue;
		}
		Planner.Plan();
		const double Fit = FMath::Min(double(L.Buildings) / FMath::Max(Planner.Cap, 1), 1.0) - (Planner.bPoorMiddle ? 0.2 : 0.0) - (S.bCoastal && L.Berths.Num() == 0 ? 0.1 : 0.0);
		if (Fit > Best)
		{
			Best = Fit;
			Out = MoveTemp(L);
			Why = FString::Printf(TEXT("of %d wanted; lots in the way %d, too low (under 1.1 m) %d, too uneven %d, wet %d"), Planner.Cap, Planner.FailInTheWay, Planner.FailLow,
				Planner.FailUneven, Planner.FailWet);
		}
		if (Best >= 0.95)
		{
			break;
		}
	}
	if (Out.Buildings < 3)
	{
		UE_LOG(LogOceanSettlements, Log, TEXT("%s has only %d buildings %s"), *S.Describe(), Out.Buildings, *Why);
	}
	return Best;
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
	const double Fit = LayOut(S, *Layout);
	Layout->IndexClearings();
	Layout->BuildSeconds = FPlatformTime::Seconds() - T0;
	UE_LOG(LogOceanSettlements, Log, TEXT("Laid out %s (%s%s): %d buildings, %d pieces, %d clearings, %d boats and ships, fit %.2f, in %.0f ms"), *S.Describe(),
		S.Style == 0 ? TEXT("colonial") : (S.Style == 1 ? TEXT("timber") : TEXT("northern")), S.bCoastal ? TEXT(", on the coast") : TEXT(", inland"),
		Layout->Buildings, Layout->Placed.Num(), Layout->Clearings.Num(), Layout->Berths.Num(), Fit, Layout->BuildSeconds * 1000.0);
	{
		FWriteScopeLock W(LayoutLock);
		Layouts.Add(S.Id, Layout);
	}
	return Layout;
}

void FOceanSettlementMap::FilterFoliage(const FBox2D& CellBox, bool bTrees, TArray<TArray<FTransform>>& Instances, TArray<TArray<FVector2f>>* Slopes, bool bStones) const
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
			bool bOut = bStones && !OpenForWoods(Near, P.X, P.Y);
			for (const auto& Lay : Layouts2)
			{
				if (Lay.IsValid() && Lay->InClearing(P, bTrees, Pad))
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
