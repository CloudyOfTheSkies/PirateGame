#include "OceanShipModels.h"

#include "OceanBuildingKit.h"

// The ships' models (see OceanShipModels.h). The faces are drawn by M_OW_Buildings, so the kinds of face here must stay
// the buildings' own (OceanBuildingKit.h).
static_assert(int32(OceanBuildings::ESurf::Planks) == int32(OceanShipModels::Kit::ESurf::Planks), "ship faces follow the buildings' surfaces");
static_assert(int32(OceanBuildings::ESurf::Timber) == int32(OceanShipModels::Kit::ESurf::Timber), "ship faces follow the buildings' surfaces");
static_assert(int32(OceanBuildings::ESurf::Glass) == int32(OceanShipModels::Kit::ESurf::Glass), "ship faces follow the buildings' surfaces");
static_assert(int32(OceanBuildings::ESurf::Iron) == int32(OceanShipModels::Kit::ESurf::Iron), "ship faces follow the buildings' surfaces");
static_assert(int32(OceanBuildings::ESurf::Cloth) == int32(OceanShipModels::Kit::ESurf::Cloth), "ship faces follow the buildings' surfaces");
static_assert(int32(OceanBuildings::ESurf::Fire) == int32(OceanShipModels::Kit::ESurf::Fire), "ship faces follow the buildings' surfaces");

namespace OceanShipModels
{
const TCHAR* MeshDir = TEXT("/Game/OceanWorld/Meshes/Ships");

const TCHAR* SailSetName(ESailSet S)
{
	switch (S)
	{
	case ESailSet::Furled: return TEXT("Furled");
	case ESailSet::Half: return TEXT("Half");
	default: return TEXT("Full");
	}
}

namespace
{
	const TCHAR* TypeName(EOceanShipType T)
	{
		static const TCHAR* Names[] = { TEXT("Sloop"), TEXT("Schooner"), TEXT("Brigantine"), TEXT("Frigate"), TEXT("Galleon"), TEXT("Rowboat"), TEXT("Longboat") };
		return Names[FMath::Clamp(int32(T), 0, int32(UE_ARRAY_COUNT(Names)) - 1)];
	}
}

FString HullName(EOceanShipType Type) { return FString::Printf(TEXT("SM_OW_Ship_%s_Hull"), TypeName(Type)); }
FString RigName(EOceanShipType Type, int32 Rig, ESailSet Sails) { return FString::Printf(TEXT("SM_OW_Ship_%s_Rig%d_%s"), TypeName(Type), Rig, SailSetName(Sails)); }
FString HeadsailsName(EOceanShipType Type, ESailSet Sails) { return FString::Printf(TEXT("SM_OW_Ship_%s_Head_%s"), TypeName(Type), SailSetName(Sails)); }
FString FlagName(bool bPirate) { return bPirate ? TEXT("SM_OW_Ship_Flag_Black") : TEXT("SM_OW_Ship_Flag_Ensign"); }
FString WheelName() { return TEXT("SM_OW_Ship_Wheel"); }
FString TillerName() { return TEXT("SM_OW_Ship_Tiller"); }
FString MeshPath(const FString& Name) { return FString(MeshDir) / Name + TEXT(".") + Name; }

namespace Kit
{
FColor Col(uint8 R, uint8 G, uint8 B, ESurf S)
{
	return FColor(R, G, B, uint8(int32(S) * 16 + 8));
}
}

// ----------------------------------------------------------------------------------------------------
// The hull's shape
// ----------------------------------------------------------------------------------------------------

FHull::FHull(EOceanShipType InType)
	: Type(InType)
	, S(OceanShips::Spec(InType))
{
	L = S.LengthM * 100.0;
	B = S.BeamM * 100.0;
	D = S.DraftM * 100.0;
	F = S.FreeboardM * 100.0;
	bBoat = OceanShips::IsOpenBoat(Type);
	QuarterT = S.SternCastle;
	QuarterH = S.SternCastleM * 100.0;
	PoopT = S.PoopDeck;
	PoopH = S.PoopM * 100.0;
	ForeT = S.Forecastle > 0.f ? 1.0 - S.Forecastle : 1.0;
	ForeH = S.ForecastleM * 100.0;
	Bulwark = bBoat ? 0.0 : FMath::Clamp(F * 0.4, 92.0, 112.0);
	Tumble = bBoat ? 0.0 : FMath::GetMappedRangeValueClamped(FVector2D(20.0, 50.0), FVector2D(0.06, 0.13), double(S.LengthM));
	MaxBeamZ = bBoat ? F * 0.85 : F * 0.22;
}

double FHull::HalfWidth(double T) const
{
	T = FMath::Clamp(T, 0.0, 1.0);
	// A broad transom (a little one on a boat), fullest a little aft of the middle, and a bow as bluff as she is slow.
	const double Transom = bBoat ? 0.42 : (Type == EOceanShipType::Galleon ? 0.7 : 0.62);
	if (T < 0.42)
	{
		return B * 0.5 * FMath::Lerp(Transom, 1.0, FMath::Pow(FMath::Sin(T / 0.42 * HALF_PI), 0.85));
	}
	double Pf = 1.9;
	switch (Type)
	{
	case EOceanShipType::Galleon: Pf = 2.7; break;
	case EOceanShipType::Frigate: Pf = 2.2; break;
	case EOceanShipType::Brigantine: Pf = 2.1; break;
	case EOceanShipType::Schooner: Pf = 1.75; break;
	default: break;
	}
	const double U = (T - 0.42) / 0.58;
	return B * 0.5 * FMath::Pow(FMath::Max(1.0 - FMath::Pow(U, Pf), 0.0), 0.55);
}

double FHull::Keel(double T) const
{
	T = FMath::Clamp(T, 0.0, 1.0);
	// Drawing a little more water aft; the forefoot rounds up into the stem.
	if (T > 0.8)
	{
		const double U = (T - 0.8) / 0.2;
		const double Low = D * 0.97, High = D * (bBoat ? 0.2 : 0.08);
		return -FMath::Lerp(Low, High, 1.0 - FMath::Sqrt(FMath::Max(1.0 - U * U, 0.0)));
	}
	return -D * (1.0 - 0.03 * T / 0.8);
}

double FHull::TopMain(double T) const
{
	return F * (1.0 + (bBoat ? 0.35 : 0.18) * FMath::Square(2.0 * FMath::Clamp(T, 0.0, 1.0) - 1.0));
}

double FHull::Top(double T) const
{
	double Z = TopMain(T);
	constexpr double E = 0.008;
	if (QuarterT > 0.0)
	{
		Z += QuarterH * (1.0 - FMath::SmoothStep(QuarterT, QuarterT + E, T));
	}
	if (PoopT > 0.0)
	{
		Z += PoopH * (1.0 - FMath::SmoothStep(PoopT, PoopT + E, T));
	}
	if (ForeT < 1.0)
	{
		Z += ForeH * FMath::SmoothStep(ForeT - E, ForeT, T);
	}
	return Z;
}

double FHull::DeckZ(double T) const
{
	if (bBoat)
	{
		return -D * 0.42;
	}
	double Z = TopMain(T) - Bulwark;
	if (QuarterT > 0.0 && T < QuarterT)
	{
		Z += QuarterH;
	}
	if (PoopT > 0.0 && T < PoopT)
	{
		Z += PoopH;
	}
	if (ForeT < 1.0 && T > ForeT)
	{
		Z += ForeH;
	}
	return Z;
}

double FHull::HalfAtZ(double T, double Z) const
{
	T = FMath::Clamp(T, 0.0, 1.0);
	const double Zk = Keel(T);
	if (Z <= Zk)
	{
		return 0.0;
	}
	const double Hw = HalfWidth(T);
	const double Zm = FMath::Max(MaxBeamZ, Zk + 1.0);
	double W = 1.0;
	if (Z >= Zm)
	{
		// Tumblehome: the sides lean in above the widest point (going on up the castles).
		const double V = FMath::Clamp((Z - Zm) / FMath::Max(TopMain(T) - Zm, 1.0), 0.0, 2.0);
		W = FMath::Max(1.0 - Tumble * V * V, 0.62);
	}
	else
	{
		// The sections: round and full amidships, a hollow run aft, a sharper entry forward.
		double Mid = bBoat ? 1.9 : 2.5;
		Mid = Type == EOceanShipType::Galleon ? 2.9 : (Type == EOceanShipType::Schooner || Type == EOceanShipType::Sloop ? 2.0 : Mid);
		const double Aft = FMath::SmoothStep(0.0, 1.0, FMath::Clamp(T / 0.32, 0.0, 1.0));
		const double Fore = FMath::SmoothStep(0.0, 1.0, FMath::Clamp((T - 0.6) / 0.4, 0.0, 1.0));
		const double N = FMath::Lerp(FMath::Lerp(0.8, Mid, Aft), 1.15, Fore);
		const double U = (Zm - Z) / (Zm - Zk);
		W = FMath::Pow(FMath::Max(1.0 - FMath::Pow(U, N), 0.0), 1.0 / N);
	}
	// Under the transom the run closes in to the sternpost.
	const double Ztb = bBoat ? -D * 0.3 : MaxBeamZ - 30.0;
	if (Z < Ztb && T < 0.15)
	{
		const double Deep = FMath::Clamp((Ztb - Z) / (bBoat ? 15.0 : 80.0), 0.0, 1.0);
		const double Along = FMath::Sqrt(FMath::Clamp(T / 0.15, 0.0, 1.0));
		W *= FMath::Lerp(1.0, FMath::Lerp(0.03, 1.0, Along), Deep);
	}
	return Hw * W;
}

void FHull::Steps(TArray<double>& Out) const
{
	Out.Reset();
	if (PoopT > 0.0)
	{
		Out.Add(PoopT);
	}
	if (QuarterT > 0.0)
	{
		Out.Add(QuarterT);
	}
	if (ForeT < 1.0)
	{
		Out.Add(ForeT);
	}
	Out.Sort();
}

// ----------------------------------------------------------------------------------------------------
// Drawing
// ----------------------------------------------------------------------------------------------------

namespace
{
	using Kit::ESurf;
	FColor C(uint8 R, uint8 G, uint8 B, ESurf S) { return Kit::Col(R, G, B, S); }
	FColor Tone(const FColor& In, double K)
	{
		return FColor(uint8(FMath::Clamp(In.R * K, 0.0, 255.0)), uint8(FMath::Clamp(In.G * K, 0.0, 255.0)), uint8(FMath::Clamp(In.B * K, 0.0, 255.0)), In.A);
	}
	FColor FromLinear(const FLinearColor& L, ESurf S)
	{
		// (The specs' colours are written as sRGB values.)
		return C(uint8(FMath::Clamp(L.R * 255.f, 0.f, 255.f)), uint8(FMath::Clamp(L.G * 255.f, 0.f, 255.f)), uint8(FMath::Clamp(L.B * 255.f, 0.f, 255.f)), S);
	}

	/** Faces into one section of a model (positions through Xf), and its collision. */
	struct FMesh
	{
		FProcModel& M;
		FTransform Xf = FTransform::Identity;
		explicit FMesh(FProcModel& InM) : M(InM) { M.Section(0); }
		FProcModelSection& Sec() { return M.Sections[0]; }

		int32 Vert(const FVector& P, const FVector& N, const FVector2D& UV, const FColor& Col)
		{
			return Sec().AddVertex(Xf.TransformPosition(P), Xf.TransformVectorNoScale(N), UV, Col);
		}
		void Tri(int32 A, int32 B, int32 Cc, const FVector& LocalDir)
		{
			Sec().AddTriFacing(A, B, Cc, Xf.TransformVectorNoScale(LocalDir));
		}
		/** U along UHint (as near as the face allows), W across it: the face's own metres. */
		static void Basis(const FVector& N, const FVector& UHint, FVector& U, FVector& W)
		{
			U = UHint - N * FVector::DotProduct(UHint, N);
			if (U.SizeSquared() < 1e-4)
			{
				U = FVector::CrossProduct(N, FMath::Abs(N.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector);
			}
			U.Normalize();
			W = FVector::CrossProduct(N, U);
		}
		/** A flat convex polygon facing Out. */
		void Poly(TArrayView<const FVector> P, const FVector& Out, const FColor& Col, const FVector& UHint = FVector::ForwardVector)
		{
			if (P.Num() < 3)
			{
				return;
			}
			FVector N = FVector::ZeroVector;
			for (int32 i = 1; i + 1 < P.Num(); ++i)
			{
				N += FVector::CrossProduct(P[i] - P[0], P[i + 1] - P[0]);
			}
			if (N.SizeSquared() < 1e-8)
			{
				return;
			}
			N.Normalize();
			if (FVector::DotProduct(N, Out) < 0.0)
			{
				N = -N;
			}
			FVector U, W;
			Basis(N, UHint, U, W);
			TArray<int32, TInlineAllocator<12>> Idx;
			for (const FVector& Q : P)
			{
				Idx.Add(Vert(Q, N, FVector2D(FVector::DotProduct(Q, U), FVector::DotProduct(Q, W)) / 100.0, Col));
			}
			for (int32 i = 1; i + 1 < Idx.Num(); ++i)
			{
				Tri(Idx[0], Idx[i], Idx[i + 1], N);
			}
		}
		void Quad(const FVector& A, const FVector& B, const FVector& Cc, const FVector& D, const FVector& Out, const FColor& Col, const FVector& UHint = FVector::ForwardVector)
		{
			const FVector P[4] = { A, B, Cc, D };
			Poly(P, Out, Col, UHint);
		}
		/** Both faces of a thin sheet (a flag, a port lid). */
		void Sheet(const FVector& A, const FVector& B, const FVector& Cc, const FVector& D, const FVector& Front, const FColor& ColFront, const FColor& ColBack,
			const FVector& UHint = FVector::ForwardVector)
		{
			Quad(A, B, Cc, D, Front, ColFront, UHint);
			Quad(A, B, Cc, D, -Front, ColBack, UHint);
		}
		/** A box turned by Q, its grain along its longest side. */
		void Box(const FVector& Cn, const FVector& E, const FColor& Col, const FQuat& Q = FQuat::Identity)
		{
			FVector P[8];
			for (int32 k = 0; k < 8; ++k)
			{
				P[k] = Cn + Q.RotateVector(FVector((k & 1) ? E.X : -E.X, (k & 2) ? E.Y : -E.Y, (k & 4) ? E.Z : -E.Z));
			}
			const FVector Ax = Q.GetAxisX(), Ay = Q.GetAxisY(), Az = Q.GetAxisZ();
			const FVector Grain = (E.X >= E.Y && E.X >= E.Z) ? Ax : (E.Y >= E.Z ? Ay : Az);
			Quad(P[0], P[2], P[6], P[4], -Ax, Col, Grain);
			Quad(P[1], P[3], P[7], P[5], Ax, Col, Grain);
			Quad(P[0], P[1], P[5], P[4], -Ay, Col, Grain);
			Quad(P[2], P[3], P[7], P[6], Ay, Col, Grain);
			Quad(P[0], P[1], P[3], P[2], -Az, Col, Grain);
			Quad(P[4], P[5], P[7], P[6], Az, Col, Grain);
		}
		/** A box from A to B (its length along AB), W wide and H high, turned so H is as near up as it can be. */
		void Beam(const FVector& A, const FVector& B, double W, double H, const FColor& Col)
		{
			const FVector Dir = (B - A).GetSafeNormal();
			if (Dir.IsNearlyZero())
			{
				return;
			}
			const FQuat Q = FRotationMatrix::MakeFromXZ(Dir, FMath::Abs(Dir.Z) > 0.95 ? FVector::ForwardVector : FVector::UpVector).ToQuat();
			Box((A + B) * 0.5, FVector((B - A).Size() * 0.5, W * 0.5, H * 0.5), Col, Q);
		}
		void Disc(const FVector& Cn, const FVector& Normal, double R, int32 Sides, const FColor& Col)
		{
			const FVector N = Normal.GetSafeNormal();
			FVector U, W;
			Basis(N, FMath::Abs(N.Z) > 0.9 ? FVector::ForwardVector : FVector::UpVector, U, W);
			const int32 Mid = Vert(Cn, N, FVector2D::ZeroVector, Col);
			TArray<int32, TInlineAllocator<24>> Ring;
			for (int32 k = 0; k <= Sides; ++k)
			{
				const double A = 2.0 * PI * k / Sides;
				const FVector O = U * FMath::Cos(A) + W * FMath::Sin(A);
				Ring.Add(Vert(Cn + O * R, N, FVector2D(FMath::Cos(A), FMath::Sin(A)) * (R / 100.0), Col));
			}
			for (int32 k = 0; k < Sides; ++k)
			{
				Tri(Mid, Ring[k], Ring[k + 1], N);
			}
		}
		/** A round spar (a mast, a yard, a rope, a gun's barrel) from A to B, tapering from RA to RB. */
		void Spar(const FVector& A, const FVector& B, double RA, double RB, int32 Sides, const FColor& Col, bool bCaps = false)
		{
			const FVector Axis = B - A;
			const double Len = Axis.Size();
			if (Len < 0.05)
			{
				return;
			}
			const FVector Dir = Axis / Len;
			FVector U, W;
			Basis(Dir, FMath::Abs(Dir.Z) > 0.9 ? FVector::ForwardVector : FVector::UpVector, U, W);
			const double Slope = (RA - RB) / Len;
			TArray<int32, TInlineAllocator<34>> Ia, Ib;
			for (int32 k = 0; k <= Sides; ++k)
			{
				const double Ang = 2.0 * PI * k / Sides;
				const FVector O = U * FMath::Cos(Ang) + W * FMath::Sin(Ang);
				const FVector N = (O + Dir * Slope).GetSafeNormal();
				const double Around = Ang * (RA + RB) * 0.5 / 100.0;
				Ia.Add(Vert(A + O * RA, N, FVector2D(0.0, Around), Col));
				Ib.Add(Vert(B + O * RB, N, FVector2D(Len / 100.0, Around), Col));
			}
			for (int32 k = 0; k < Sides; ++k)
			{
				const double Ang = 2.0 * PI * (k + 0.5) / Sides;
				const FVector O = U * FMath::Cos(Ang) + W * FMath::Sin(Ang);
				Tri(Ia[k], Ia[k + 1], Ib[k + 1], O);
				Tri(Ia[k], Ib[k + 1], Ib[k], O);
			}
			if (bCaps)
			{
				Disc(A, -Dir, RA, Sides, Col);
				Disc(B, Dir, RB, Sides, Col);
			}
		}
		/** A rope through these points (sagging lines, footropes). */
		void Rope(TArrayView<const FVector> P, double R, const FColor& Col)
		{
			for (int32 i = 0; i + 1 < P.Num(); ++i)
			{
				Spar(P[i], P[i + 1], R, R, 4, Col);
			}
		}
		/** A rope from A to B sagging Sag in the middle. */
		void Hang(const FVector& A, const FVector& B, double Sag, double R, const FColor& Col, int32 Segments = 6)
		{
			TArray<FVector, TInlineAllocator<16>> P;
			for (int32 i = 0; i <= Segments; ++i)
			{
				const double U = double(i) / Segments;
				P.Add(FMath::Lerp(A, B, U) - FVector(0.0, 0.0, Sag * 4.0 * U * (1.0 - U)));
			}
			Rope(P, R, Col);
		}
		/**
		 * A sail between its four corners (P00-P10 the foot, P01-P11 the head), bellied out along Belly, both faces, in
		 * cloths running up it, a shade apart. bLooseFoot: the foot bellies too (a square sail's).
		 */
		void Sail(const FVector& P00, const FVector& P10, const FVector& P11, const FVector& P01, const FVector& Belly, const FColor& Col, bool bLooseFoot, int32 Nv = 6)
		{
			const double Wide = FMath::Max((P10 - P00).Size(), (P11 - P01).Size());
			const int32 Cloths = FMath::Clamp(FMath::RoundToInt32(Wide / 75.0), 3, 26);
			auto At = [&](double U, double V)
			{
				const FVector P = FMath::Lerp(FMath::Lerp(P00, P10, U), FMath::Lerp(P01, P11, U), V);
				const double Bv = bLooseFoot ? FMath::Sin(PI * FMath::Lerp(0.12, 1.0, V)) : FMath::Sin(PI * V);
				return P + Belly * (FMath::Sin(PI * U) * Bv);
			};
			const FVector Front = Belly.IsNearlyZero() ? FVector::CrossProduct(P10 - P00, P01 - P00).GetSafeNormal() : Belly.GetSafeNormal();
			const FVector Across = (P10 - P00).GetSafeNormal();
			for (int32 c = 0; c < Cloths; ++c)
			{
				// (Each cloth a shade lighter or darker than the next.)
				const FColor Cc = Tone(Col, (c % 2) ? 0.97 : 1.02);
				for (int32 Face = 0; Face < 2; ++Face)
				{
					const double Sign = Face == 0 ? 1.0 : -1.0;
					TArray<int32, TInlineAllocator<32>> Idx;
					for (int32 j = 0; j <= Nv; ++j)
					{
						for (int32 e = 0; e < 2; ++e)
						{
							const double U = double(c + e) / Cloths, V = double(j) / Nv;
							const FVector P = At(U, V);
							FVector N = FVector::CrossProduct(At(FMath::Min(U + 0.01, 1.0), V) - At(FMath::Max(U - 0.01, 0.0), V),
								At(U, FMath::Min(V + 0.01, 1.0)) - At(U, FMath::Max(V - 0.01, 0.0))).GetSafeNormal();
							if (N.IsNearlyZero())
							{
								N = Front;
							}
							if (FVector::DotProduct(N, Front) * Sign < 0.0)
							{
								N = -N;
							}
							const FVector2D UV(FVector::DotProduct(P, Across) / 100.0, V * (P01 - P00).Size() / 100.0);
							Idx.Add(Vert(P, N, UV, Cc));
						}
					}
					for (int32 j = 0; j < Nv; ++j)
					{
						const int32 A = j * 2, Bq = j * 2 + 1, Cq = j * 2 + 3, Dq = j * 2 + 2;
						Tri(Idx[A], Idx[Bq], Idx[Cq], Front * Sign);
						Tri(Idx[A], Idx[Cq], Idx[Dq], Front * Sign);
					}
				}
			}
		}
		/** A sail furled along a spar from A to B: a roll of canvas tied with gaskets. */
		void Furl(const FVector& A, const FVector& B, double R, const FColor& Canvas, const FColor& RopeCol)
		{
			const FVector Mid = (A + B) * 0.5;
			Spar(FMath::Lerp(A, B, 0.03), Mid, R * 0.55, R, 8, Canvas, true);
			Spar(Mid, FMath::Lerp(A, B, 0.97), R, R * 0.55, 8, Canvas, true);
			const int32 Ties = FMath::Max(3, FMath::RoundToInt32((B - A).Size() / 150.0));
			const FVector Along = (B - A).GetSafeNormal() * 3.0;
			for (int32 k = 0; k < Ties; ++k)
			{
				const double U = (k + 0.5) / Ties;
				const FVector P = FMath::Lerp(A, B, U);
				const double Rr = R * FMath::Lerp(1.0, 0.55, FMath::Abs(U * 2.0 - 1.0)) + 1.2;
				Spar(P - Along, P + Along, Rr, Rr, 8, RopeCol);
			}
		}

		// --- collision ---
		void Convex(TArrayView<const FVector> P)
		{
			TArray<FVector>& Hull = M.ConvexHulls.AddDefaulted_GetRef();
			for (const FVector& Q : P)
			{
				Hull.Add(Xf.TransformPosition(Q));
			}
		}
		void CBox(const FVector& Cn, const FVector& E, const FQuat& Q = FQuat::Identity)
		{
			FVector P[8];
			for (int32 k = 0; k < 8; ++k)
			{
				P[k] = Cn + Q.RotateVector(FVector((k & 1) ? E.X : -E.X, (k & 2) ? E.Y : -E.Y, (k & 4) ? E.Z : -E.Z));
			}
			Convex(P);
		}
		void CCapsule(const FVector& A, const FVector& B, double R)
		{
			const FVector Dir = (B - A).GetSafeNormal();
			FProcModel::FCapsule Cap;
			Cap.Center = Xf.TransformPosition((A + B) * 0.5);
			Cap.Rotation = (Xf.GetRotation() * FRotationMatrix::MakeFromZ(Dir).ToQuat()).Rotator();
			Cap.Radius = float(R);
			Cap.Length = float(FMath::Max((B - A).Size() - 2.0 * R, 1.0));
			M.Capsules.Add(Cap);
		}
	};

	// ------------------------------------------------------------------------------------------------
	// How each kind of ship is painted and fitted out
	// ------------------------------------------------------------------------------------------------

	struct FStyle
	{
		FColor Bottom, Wood, Upper, Trim, Wale, Inner, Deck, Spar, Dark, Iron, Gilt, Canvas, Tarred, Hemp, Red, Glass, Flame;
		bool bGallery = false;          // an open stern gallery
		bool bQuarterGalleries = false; // the bays on her quarters
		bool bBeakhead = false;         // the head: a platform before the bow, with rails to the figurehead
		bool bSpritsail = false;        // a square sail under the bowsprit
		bool bSpritTopmast = false;     // and a little mast at its end with a sail of its own
		bool bFlyingJib = false;
		int32 Lanterns = 0;             // on the taffrail
		int32 QuarterGuns = 0;          // a side, on the open quarterdeck
		bool bWhiteStuff = false;       // tallow and sulphur on her bottom (a man-of-war's), else tar
		bool bRedInside = false;        // the bulwarks red inside (a man-of-war's)
	};

	FStyle StyleOf(EOceanShipType T)
	{
		FStyle St;
		St.Wood = C(156, 108, 64, ESurf::Planks);
		St.Bottom = C(54, 42, 34, ESurf::Planks);
		St.Wale = C(30, 26, 23, ESurf::Planks);
		St.Upper = C(42, 54, 46, ESurf::Planks);
		St.Trim = C(186, 146, 70, ESurf::Planks);
		St.Inner = C(150, 108, 70, ESurf::Planks);
		St.Deck = C(176, 146, 108, ESurf::Planks);
		St.Spar = C(150, 112, 70, ESurf::Timber);
		St.Dark = C(64, 46, 32, ESurf::Timber);
		St.Iron = C(38, 37, 36, ESurf::Iron);
		St.Gilt = C(214, 166, 64, ESurf::Iron);
		St.Canvas = C(232, 222, 198, ESurf::Cloth);
		St.Tarred = C(36, 30, 24, ESurf::Timber);
		St.Hemp = C(150, 124, 86, ESurf::Timber);
		St.Red = C(140, 40, 30, ESurf::Planks);
		St.Glass = C(120, 130, 120, ESurf::Glass);
		St.Flame = C(255, 176, 80, ESurf::Fire);
		switch (T)
		{
		case EOceanShipType::Sloop:
			St.Upper = C(36, 50, 40, ESurf::Planks);
			break;
		case EOceanShipType::Schooner:
			St.Upper = C(34, 52, 74, ESurf::Planks);
			St.Trim = C(214, 196, 150, ESurf::Planks);
			break;
		case EOceanShipType::Brigantine:
			St.Upper = C(108, 38, 28, ESurf::Planks);
			St.Lanterns = 1;
			break;
		case EOceanShipType::Frigate:
			St.Upper = C(40, 60, 100, ESurf::Planks);
			St.Trim = St.Gilt;
			St.Bottom = C(214, 204, 180, ESurf::Planks);
			St.bWhiteStuff = true;
			St.bRedInside = true;
			St.bGallery = true;
			St.bBeakhead = true;
			St.bSpritsail = true;
			St.bFlyingJib = true;
			St.Lanterns = 1;
			St.QuarterGuns = 4;
			break;
		case EOceanShipType::Galleon:
			St.Upper = C(120, 36, 28, ESurf::Planks);
			St.Trim = St.Gilt;
			St.Wood = C(140, 92, 54, ESurf::Planks);
			St.Bottom = C(206, 196, 172, ESurf::Planks);
			St.bWhiteStuff = true;
			St.bRedInside = true;
			St.bGallery = true;
			St.bQuarterGalleries = true;
			St.bBeakhead = true;
			St.bSpritsail = true;
			St.bSpritTopmast = true;
			St.bFlyingJib = true;
			St.Lanterns = 3;
			break;
		default:
			break;
		}
		if (St.bRedInside)
		{
			St.Inner = C(132, 44, 34, ESurf::Planks);
		}
		return St;
	}

	/** What each rig is. */
	enum class ERig : uint8 { Square, Gaff, Lateen, Lug, Topsail };
	struct FRigDef
	{
		int32 Mast = 0;
		ERig Kind = ERig::Square;
	};
	void RigsOf(EOceanShipType T, TArray<FRigDef>& Out)
	{
		Out.Reset();
		switch (T)
		{
		case EOceanShipType::Sloop: Out = { { 0, ERig::Gaff }, { 0, ERig::Topsail } }; break;
		case EOceanShipType::Schooner: Out = { { 0, ERig::Gaff }, { 1, ERig::Gaff } }; break;
		case EOceanShipType::Brigantine: Out = { { 0, ERig::Square }, { 1, ERig::Gaff } }; break;
		case EOceanShipType::Frigate: Out = { { 0, ERig::Square }, { 1, ERig::Square }, { 2, ERig::Lateen }, { 2, ERig::Topsail } }; break;
		case EOceanShipType::Galleon: Out = { { 0, ERig::Square }, { 1, ERig::Square }, { 2, ERig::Lateen } }; break;
		case EOceanShipType::Longboat: Out = { { 0, ERig::Lug } }; break;
		default: break;
		}
	}

	/** Where things are on a hull (the same numbers for the model and its layout). */
	struct FPlan
	{
		const FHull& H;
		FStyle St;
		int32 NumMasts = 0;
		TArray<double> MastT, MastH; // station, height above the deck (cm)
		TArray<bool> MastSquare;     // square-rigged (a top and a topgallant), else a pole mast with crosstrees
		double SparR = 14.0;         // the mainmast's radius at the deck
		double RopeR = 2.5;
		double WheelT = 0.1;
		double BowLen = 0.0;
		FVector BowBase, BowTip, JibTip;

		explicit FPlan(const FHull& InH) : H(InH), St(StyleOf(InH.Type))
		{
			const FOceanShipSpec& S = H.S;
			NumMasts = FMath::Min3(S.MastAt.Num(), S.MastHeightM.Num(), S.MastRig.Num());
			for (int32 m = 0; m < NumMasts; ++m)
			{
				MastT.Add(S.MastAt[m]);
				MastH.Add(S.MastHeightM[m] * 100.0);
				MastSquare.Add(S.MastRig[m] == EOceanShipRig::Square || (S.MastRig[m] == EOceanShipRig::Lateen && H.Type == EOceanShipType::Frigate));
			}
			if (NumMasts == 0 && H.Type == EOceanShipType::Longboat)
			{
				// The longboat's lugsail mast, stepped through the second thwart (drawn with her rig: she can strike it).
				NumMasts = 1;
				MastT.Add(0.63);
				MastH.Add(H.L * 0.72);
				MastSquare.Add(false);
			}
			SparR = FMath::Max(0.008 * H.L, 13.0);
			RopeR = H.bBoat ? 1.0 : 1.6 + 0.0006 * H.L;
			if (H.bBoat)
			{
				WheelT = 0.0;
			}
			else if (H.PoopT > 0.0)
			{
				WheelT = (H.PoopT + H.QuarterT) * 0.5;
			}
			else if (H.QuarterT > 0.0)
			{
				WheelT = H.QuarterT - (H.L > 3500.0 ? 0.06 : 0.075);
			}
			else
			{
				WheelT = 0.11;
			}
			// The bowsprit: out over the stem, steeved up, and the jib-boom beyond it.
			const double Steeve = FMath::DegreesToRadians(H.Type == EOceanShipType::Galleon ? 32.0 : (H.L > 3500.0 ? 26.0 : 18.0));
			BowBase = FVector(H.X(0.9), 0.0, H.DeckZ(0.9) + 40.0);
			BowLen = H.L * (H.L > 3500.0 ? 0.3 : 0.36);
			const FVector Dir(FMath::Cos(Steeve), 0.0, FMath::Sin(Steeve));
			// (Long enough to reach well past the stem.)
			BowTip = FVector(H.X(1.0), 0.0, BowBase.Z + (H.X(1.0) - BowBase.X) * FMath::Tan(Steeve)) + Dir * BowLen;
			JibTip = BowTip + Dir * BowLen * 0.6;
		}
		double MastX(int32 m) const { return H.X(MastT[m]); }
		double MastDeck(int32 m) const { return H.DeckZ(MastT[m]); }
		double MastR(int32 m) const
		{
			double Tallest = 0.0;
			for (double V : MastH)
			{
				Tallest = FMath::Max(Tallest, V);
			}
			return SparR * (MastH[m] >= Tallest - 1.0 ? 1.0 : 0.85);
		}
		/** Heights up a mast (above its deck): the lower masthead (the top or the crosstrees), the topmast's head, the whole. */
		double LowerHead(int32 m) const { return MastH[m] * (MastSquare[m] ? 0.5 : 0.64); }
		double TopmastHead(int32 m) const { return MastH[m] * (MastSquare[m] ? 0.8 : 1.0); }
		/** The half-width of the top (or the crosstrees). */
		double TopHalf(int32 m) const { return MastSquare[m] ? H.B * 0.17 : H.B * 0.09; }
		/** Where the shrouds come down: the channel's middle (station) and its height. */
		double ChannelZ(int32 m) const { return H.TopMain(MastT[m]) - 28.0 + ((H.ForeT < 1.0 && MastT[m] > H.ForeT) ? H.ForeH : 0.0) + ((H.QuarterT > 0.0 && MastT[m] < H.QuarterT) ? H.QuarterH : 0.0); }
		int32 NumShrouds(int32 m) const { return MastH[m] > 3400.0 ? 5 : (MastH[m] > 2500.0 ? 4 : 3); }
		double ShroudSpacing() const { return FMath::Clamp(H.L * 0.018, 50.0, 90.0); }
		/** The lower ends of a mast's shrouds on one side (the upper deadeyes). */
		void ShroudFeet(int32 m, double Side, TArray<FVector>& Out) const
		{
			Out.Reset();
			const double Zc = ChannelZ(m);
			for (int32 s = 0; s < NumShrouds(m); ++s)
			{
				const double Xs = MastX(m) + 25.0 - s * ShroudSpacing();
				const double Ts = H.TOf(Xs);
				Out.Add(FVector(Xs, Side * (H.HalfAtZ(Ts, Zc) + ChannelOut()), Zc + 62.0));
			}
		}
		double ChannelOut() const { return FMath::Clamp(H.B * 0.06, 30.0, 70.0); }
	};

	// ------------------------------------------------------------------------------------------------
	// The hull
	// ------------------------------------------------------------------------------------------------

	/** Stations from T0 to T1, closer together towards both ends. */
	double StationT(double T0, double T1, int32 i, int32 N)
	{
		const double U = double(i) / N;
		return FMath::Lerp(T0, T1, FMath::Lerp(U, 0.5 - 0.5 * FMath::Cos(PI * U), 0.45));
	}

	/**
	 * The planking between the heights Z0(T) and Z1(T), from T0 to T1, on one side: a smooth sheet, Inset in from the
	 * outside (negative: standing proud), seen from outside or (bInside) from within, with holes where Keep says no.
	 */
	void Skin(FMesh& K, const FHull& H, double T0, double T1, TFunctionRef<double(double)> Z0, TFunctionRef<double(double)> Z1, double Side, const FColor& Col,
		double Inset, bool bInside, int32 Nt, int32 Nz, TFunctionRef<bool(double, double, double)> Keep)
	{
		const double Girth = (H.F + H.D + H.B * 0.5) / 100.0;
		auto Pt = [&](double T, double Z) { return FVector(H.X(T), Side * FMath::Max(H.HalfAtZ(T, Z) - Inset, 0.0), Z); };
		// Which way the sheet faces, from a point amidships.
		double Flip = 1.0;
		{
			const double Tm = FMath::Clamp((T0 + T1) * 0.5, 0.05, 0.95), Zm = (Z0(Tm) + Z1(Tm)) * 0.5;
			const FVector N = FVector::CrossProduct(Pt(Tm + 0.002, Zm) - Pt(Tm - 0.002, Zm), Pt(Tm, Zm + 2.0) - Pt(Tm, Zm - 2.0));
			Flip = (FVector::DotProduct(N, FVector(0.0, Side, 0.0)) < 0.0) ? -1.0 : 1.0;
			Flip *= bInside ? -1.0 : 1.0;
		}
		TArray<int32> Idx;
		TArray<FVector> Nrm;
		Idx.SetNum((Nt + 1) * (Nz + 1));
		Nrm.SetNum((Nt + 1) * (Nz + 1));
		TArray<double> Ts;
		for (int32 i = 0; i <= Nt; ++i)
		{
			Ts.Add(StationT(T0, T1, i, Nt));
		}
		for (int32 i = 0; i <= Nt; ++i)
		{
			const double T = Ts[i];
			const double Za = Z0(T), Zb = Z1(T);
			for (int32 j = 0; j <= Nz; ++j)
			{
				const double Z = FMath::Lerp(Za, Zb, double(j) / Nz);
				const FVector P = Pt(T, Z);
				FVector N = FVector::CrossProduct(Pt(T + 0.002, Z) - Pt(T - 0.002, Z), Pt(T, Z + 2.0) - Pt(T, Z - 2.0)).GetSafeNormal() * Flip;
				if (N.IsNearlyZero())
				{
					N = FVector(0.0, Side * (bInside ? -1.0 : 1.0), 0.0);
				}
				const double V = (Z - H.Keel(T)) / FMath::Max(H.Top(T) - H.Keel(T), 1.0) * Girth; // (from the keel up: the material's grime is at the foot)
				const int32 k = i * (Nz + 1) + j;
				Nrm[k] = N;
				Idx[k] = K.Vert(P, N, FVector2D(P.X / 100.0, V), Col);
			}
		}
		for (int32 i = 0; i < Nt; ++i)
		{
			for (int32 j = 0; j < Nz; ++j)
			{
				const int32 A = i * (Nz + 1) + j, Bq = (i + 1) * (Nz + 1) + j, Cq = Bq + 1, Dq = A + 1;
				const double Tm = (Ts[i] + Ts[i + 1]) * 0.5;
				const double Zm = FMath::Lerp(Z0(Tm), Z1(Tm), (double(j) + 0.5) / Nz);
				if (!Keep(Tm, Zm, Side))
				{
					continue;
				}
				const FVector Dir = Nrm[A] + Nrm[Bq] + Nrm[Cq] + Nrm[Dq];
				K.Tri(Idx[A], Idx[Bq], Idx[Cq], Dir);
				K.Tri(Idx[A], Idx[Cq], Idx[Dq], Dir);
			}
		}
	}
	bool KeepAll(double, double, double) { return true; }

	/** A band standing proud of the planking (a wale, a moulding): its face and its top and bottom edges. */
	void Band(FMesh& K, const FHull& H, double T0, double T1, TFunctionRef<double(double)> Zc, double HalfH, double Proud, const FColor& Col, int32 Nt)
	{
		for (double Side : { -1.0, 1.0 })
		{
			Skin(K, H, T0, T1, [&](double T) { return Zc(T) - HalfH; }, [&](double T) { return Zc(T) + HalfH; }, Side, Col, -Proud, false, Nt, 1, KeepAll);
			for (double Edge : { -1.0, 1.0 })
			{
				for (int32 i = 0; i < Nt; ++i)
				{
					const double Ta = StationT(T0, T1, i, Nt), Tb = StationT(T0, T1, i + 1, Nt);
					const double Za = Zc(Ta) + Edge * HalfH, Zb = Zc(Tb) + Edge * HalfH;
					const FVector A(H.X(Ta), Side * H.HalfAtZ(Ta, Za), Za), Bq(H.X(Tb), Side * H.HalfAtZ(Tb, Zb), Zb);
					const FVector Ao(H.X(Ta), Side * (H.HalfAtZ(Ta, Za) + Proud), Za), Bo(H.X(Tb), Side * (H.HalfAtZ(Tb, Zb) + Proud), Zb);
					K.Quad(A, Bq, Bo, Ao, FVector(0.0, Side * 0.2, Edge), Col);
				}
			}
		}
	}

	/** The rail along the top of the side: a cap over the bulwark (or a boat's gunwale), both sides. */
	void CapRail(FMesh& K, const FHull& H, double Inner, double Thick, const FColor& Col, int32 Nt)
	{
		for (double Side : { -1.0, 1.0 })
		{
			for (int32 i = 0; i < Nt; ++i)
			{
				const double Ta = StationT(0.0, 1.0, i, Nt), Tb = StationT(0.0, 1.0, i + 1, Nt);
				const double Za = H.Top(Ta), Zb = H.Top(Tb);
				const double Oa = H.HalfAtZ(Ta, Za) + 3.0, Ob = H.HalfAtZ(Tb, Zb) + 3.0;
				const double Ia = FMath::Max(Oa - Inner - 6.0, 0.0), Ib = FMath::Max(Ob - Inner - 6.0, 0.0);
				const FVector A0(H.X(Ta), Side * Ia, Za + Thick), A1(H.X(Ta), Side * Oa, Za + Thick), B0(H.X(Tb), Side * Ib, Zb + Thick), B1(H.X(Tb), Side * Ob, Zb + Thick);
				K.Quad(A0, A1, B1, B0, FVector::UpVector, Col);
				K.Quad(A1, B1, FVector(B1.X, B1.Y, Zb - Thick), FVector(A1.X, A1.Y, Za - Thick), FVector(0.0, Side, 0.0), Col);
				K.Quad(A0, B0, FVector(B0.X, B0.Y, Zb - Thick), FVector(A0.X, A0.Y, Za - Thick), FVector(0.0, -Side, 0.0), Col);
			}
		}
	}

	/** The transom across the stern, closing the planking from Zlo up to the rail; painted above Zpaint. */
	void Transom(FMesh& K, const FHull& H, double Zlo, double Zpaint, const FColor& Low, const FColor& High, double Inset, bool bInside)
	{
		constexpr int32 N = 14;
		const double Zhi = H.Top(0.0);
		for (int32 j = 0; j < N; ++j)
		{
			const double Za = FMath::Lerp(Zlo, Zhi, double(j) / N), Zb = FMath::Lerp(Zlo, Zhi, double(j + 1) / N);
			const double Wa = FMath::Max(H.HalfAtZ(0.0, Za) - Inset, 0.0), Wb = FMath::Max(H.HalfAtZ(0.0, Zb) - Inset, 0.0);
			const double X = H.X(0.0) + (bInside ? Inset : 0.0);
			K.Quad(FVector(X, -Wa, Za), FVector(X, Wa, Za), FVector(X, Wb, Zb), FVector(X, -Wb, Zb), FVector(bInside ? 1.0 : -1.0, 0.0, 0.0),
				(Za + Zb) * 0.5 > Zpaint ? High : Low, FVector::RightVector);
		}
	}

	/** The cannon: its trunnions at P, pointing along Dir (level); on its carriage with the deck FloorZ under it. */
	void DrawCannon(FMesh& K, const FVector& P, const FVector& Dir, double Len, double R, bool bCarriage, double FloorZ, const FColor& IronC, const FColor& Wood)
	{
		const FVector Muzzle = P + Dir * Len * 0.62, Breech = P - Dir * Len * 0.38;
		K.Spar(Breech, Muzzle, R * 1.3, R * 0.85, 10, IronC, true);
		K.Spar(Muzzle - Dir * R * 1.4, Muzzle, R * 1.08, R * 1.08, 10, IronC);
		K.Spar(Breech + Dir * Len * 0.25, Breech + Dir * Len * 0.25 + Dir * R * 0.6, R * 1.32, R * 1.32, 10, IronC);
		K.Disc(Muzzle + Dir * 0.6, Dir, R * 0.55, 8, C(8, 8, 8, ESurf::Iron));
		K.Spar(Breech - Dir * R * 0.9, Breech, R * 0.45, R * 0.65, 6, IronC, true);
		const FVector Side = FVector::CrossProduct(FVector::UpVector, Dir).GetSafeNormal();
		K.Spar(P - Side * R * 1.75, P + Side * R * 1.75, R * 0.35, R * 0.35, 6, IronC, true);
		if (!bCarriage)
		{
			return;
		}
		// The carriage: two cheeks stepped down to the rear, the bed between them, and four trucks.
		const double Hc = P.Z - FloorZ;
		if (Hc < 8.0)
		{
			return;
		}
		const FQuat Q = FRotationMatrix::MakeFromXZ(Dir, FVector::UpVector).ToQuat();
		for (double S : { -1.0, 1.0 })
		{
			K.Box(P - Dir * Len * 0.12 + Side * S * R * 1.6 + FVector(0.0, 0.0, -Hc * 0.42), FVector(Len * 0.26, 3.5, Hc * 0.42), Wood, Q);
		}
		K.Box(P - Dir * Len * 0.12 + FVector(0.0, 0.0, -Hc * 0.72), FVector(Len * 0.24, R * 1.6, 3.0), Wood, Q);
		const double Tr = FMath::Min(Hc * 0.3, 16.0);
		for (double A : { -0.32, 0.12 })
		{
			const FVector Axle = P + Dir * Len * A + FVector(0.0, 0.0, FloorZ - P.Z + Tr);
			for (double S : { -1.0, 1.0 })
			{
				K.Spar(Axle + Side * S * (R * 1.6 + 2.0), Axle + Side * S * (R * 1.6 + 9.0), Tr, Tr, 8, Wood, true);
			}
		}
	}

	/** A cask on its side or standing: bulging staves and iron hoops. Xf's origin at its middle, its axis along X. */
	void DrawCask(FMesh& K, double Len, double R, const FColor& Wood, const FColor& IronC)
	{
		constexpr int32 N = 6;
		for (int32 i = 0; i < N; ++i)
		{
			const double A = double(i) / N, Bv = double(i + 1) / N;
			const double Ra = R * (0.82 + 0.18 * FMath::Sin(PI * A)), Rb = R * (0.82 + 0.18 * FMath::Sin(PI * Bv));
			K.Spar(FVector(Len * (A - 0.5), 0.0, 0.0), FVector(Len * (Bv - 0.5), 0.0, 0.0), Ra, Rb, 12, Wood);
		}
		K.Disc(FVector(-Len * 0.5, 0.0, 0.0), -FVector::ForwardVector, R * 0.82, 12, Wood);
		K.Disc(FVector(Len * 0.5, 0.0, 0.0), FVector::ForwardVector, R * 0.82, 12, Wood);
		for (double U : { 0.08, 0.3, 0.7, 0.92 })
		{
			const double Rh = R * (0.82 + 0.18 * FMath::Sin(PI * U)) + 0.6;
			K.Spar(FVector(Len * (U - 0.5) - 2.0, 0.0, 0.0), FVector(Len * (U - 0.5) + 2.0, 0.0, 0.0), Rh, Rh, 12, IronC);
		}
	}

	/** A sea chest (or a treasure chest): a box, a rounded lid (open, with gold in it), iron bands. Xf's origin under its middle. */
	void DrawChest(FMesh& K, double Size, const FColor& Wood, const FColor& IronC, bool bOpen)
	{
		const double Lx = Size, Wy = Size * 0.6, Hz = Size * 0.45;
		K.Box(FVector(0.0, 0.0, Hz * 0.5), FVector(Lx * 0.5, Wy * 0.5, Hz * 0.5), Wood);
		for (double U : { -0.32, 0.32 })
		{
			K.Box(FVector(Lx * U, 0.0, Hz * 0.5), FVector(2.0, Wy * 0.5 + 0.8, Hz * 0.5 + 0.8), IronC);
		}
		const FVector Hinge(0.0, -Wy * 0.5, Hz);
		const FQuat Q = bOpen ? FQuat(FVector::ForwardVector, FMath::DegreesToRadians(-105.0)) : FQuat::Identity;
		constexpr int32 Ns = 6;
		for (int32 k = 0; k < Ns; ++k)
		{
			const double A0 = PI * k / Ns, A1 = PI * (k + 1) / Ns;
			auto P = [&](double X, double A) { return Hinge + Q.RotateVector(FVector(X, Wy * 0.5 - Wy * 0.5 * FMath::Cos(A), Wy * 0.3 * FMath::Sin(A))); };
			const FVector Out = Q.RotateVector(FVector(0.0, -FMath::Cos((A0 + A1) * 0.5), FMath::Sin((A0 + A1) * 0.5)));
			K.Quad(P(-Lx * 0.5, A0), P(Lx * 0.5, A0), P(Lx * 0.5, A1), P(-Lx * 0.5, A1), Out, Wood);
		}
		if (bOpen)
		{
			// Gold heaped in it.
			const FColor Gold = C(236, 182, 60, ESurf::Iron);
			K.Box(FVector(0.0, 0.0, Hz - 3.0), FVector(Lx * 0.46, Wy * 0.46, 3.0), Gold);
			for (int32 k = 0; k < 9; ++k)
			{
				const double X = (k % 3 - 1) * Lx * 0.28, Y = (k / 3 - 1) * Wy * 0.26;
				K.Disc(FVector(X, Y, Hz + 1.0 + (k % 2) * 2.0), FVector(0.1 * (k % 3 - 1), 0.12, 1.0), Size * 0.08, 8, Gold);
			}
		}
	}

	/** An anchor hanging by its ring at Eye, its shank down, its arms along Along. */
	void Anchor(FMesh& K, const FVector& Eye, const FVector& Along, double Len, const FColor& IronC, const FColor& Wood)
	{
		const FVector Crown = Eye - FVector(0.0, 0.0, Len);
		K.Spar(Eye, Crown, Len * 0.035, Len * 0.04, 6, IronC, true);
		K.Spar(Eye - Along.GetSafeNormal() * Len * 0.0 + FVector(0.0, 0.0, -10.0) + FVector::CrossProduct(Along, FVector::UpVector).GetSafeNormal() * Len * 0.25,
			Eye + FVector(0.0, 0.0, -10.0) - FVector::CrossProduct(Along, FVector::UpVector).GetSafeNormal() * Len * 0.25, Len * 0.03, Len * 0.03, 6, Wood, true);
		for (double S : { -1.0, 1.0 })
		{
			const FVector Tip = Crown + Along.GetSafeNormal() * S * Len * 0.36 + FVector(0.0, 0.0, Len * 0.26);
			K.Spar(Crown, Tip, Len * 0.035, Len * 0.026, 6, IronC, true);
			const FVector Fl = Tip + FVector(0.0, 0.0, -Len * 0.02);
			const FVector Side = FVector::CrossProduct(Along, FVector::UpVector).GetSafeNormal();
			K.Sheet(Fl - Side * Len * 0.06, Fl + Side * Len * 0.06, Fl + Side * Len * 0.04 - Along.GetSafeNormal() * S * Len * 0.12 - FVector(0, 0, Len * 0.08),
				Fl - Side * Len * 0.04 - Along.GetSafeNormal() * S * Len * 0.12 - FVector(0, 0, Len * 0.08), Along * S, IronC, IronC);
		}
	}

	/**
	 * An open boat (a ship's boat, a fisherman's): planked inside and out with a painted top strake, a gunwale,
	 * floorboards, thwarts and stern sheets, oars along the thwarts, a rudder. Drawn in K's frame (her waterline's middle
	 * at its origin); bSolid: with collision to stand in and to swim against.
	 */
	void OpenBoat(FMesh& K, const FHull& H, const FStyle& St, bool bSolid)
	{
		const FColor Stripe = FromLinear(H.S.StripeColor, ESurf::Planks);
		const FColor Inside = Tone(St.Wood, 0.85);
		const double Wl = 0.0;
		constexpr int32 Nt = 30;
		for (double Side : { -1.0, 1.0 })
		{
			Skin(K, H, 0.0, 1.0, [&](double T) { return H.Keel(T); }, [&](double) { return Wl + 4.0; }, Side, St.Bottom, 0.0, false, Nt, 4, KeepAll);
			Skin(K, H, 0.0, 1.0, [&](double) { return Wl + 4.0; }, [&](double T) { return H.Top(T) - 9.0; }, Side, St.Wood, 0.0, false, Nt, 3, KeepAll);
			Skin(K, H, 0.0, 1.0, [&](double T) { return H.Top(T) - 9.0; }, [&](double T) { return H.Top(T); }, Side, Stripe, 0.0, false, Nt, 1, KeepAll);
			Skin(K, H, 0.0, 1.0, [&](double T) { return H.Keel(T) + 3.0; }, [&](double T) { return H.Top(T); }, Side, Inside, 2.5, true, Nt, 5, KeepAll);
		}
		Transom(K, H, H.Keel(0.0), H.Top(0.0) - 9.0, St.Wood, Stripe, 0.0, false);
		Transom(K, H, H.Keel(0.0), 1e9, Inside, Inside, 2.5, true);
		CapRail(K, H, 3.0, 2.5, St.Dark, 26);
		// Keel, stem and sternpost.
		K.Box(FVector(H.X(0.42), 0.0, H.Keel(0.42) - 2.5), FVector(H.L * 0.39, 2.5, 3.0), St.Dark);
		{
			FVector Prev(H.X(0.8), 0.0, H.Keel(0.8) - 2.0);
			for (int32 i = 1; i <= 6; ++i)
			{
				const double T = FMath::Lerp(0.8, 1.0, i / 6.0);
				const FVector P(H.X(T) + 2.0, 0.0, H.Keel(T) - 2.0);
				K.Beam(Prev, P, 5.0, 5.0, St.Dark);
				Prev = P;
			}
			K.Beam(Prev, FVector(H.X(1.0) + 3.0, 0.0, H.Top(1.0) + 8.0), 5.0, 5.0, St.Dark);
		}
		K.Box(FVector(H.X(0.0) - 2.0, 0.0, (H.Keel(0.0) + H.Top(0.0)) * 0.5), FVector(2.5, 3.0, (H.Top(0.0) - H.Keel(0.0)) * 0.5), St.Dark);
		// The rudder hung on the transom.
		{
			const double Rw = FMath::Max(H.L * 0.07, 22.0);
			const double Z0 = H.Keel(0.0) - 6.0, Z1 = H.Top(0.0) + 4.0;
			K.Box(FVector(H.X(0.0) - 5.0 - Rw * 0.5, 0.0, (Z0 + Z1 * 0.4) * 0.5), FVector(Rw * 0.5, 1.8, (Z1 * 0.4 - Z0) * 0.5), St.Wood);
			K.Box(FVector(H.X(0.0) - 6.0, 0.0, (Z0 + Z1) * 0.5), FVector(2.5, 2.5, (Z1 - Z0) * 0.5), St.Dark);
		}
		// Floorboards, the thwarts and the stern sheets.
		const double Zf = H.DeckZ(0.5);
		const double Zt = Zf + FMath::Max(H.F + H.D * 0.42 - 26.0, 18.0) * 0.55;
		const bool bLong = H.Type == EOceanShipType::Longboat;
		{
			const double Wf = FMath::Min(H.HalfAtZ(0.16, Zf), H.HalfAtZ(0.8, Zf)) - 3.0;
			if (Wf > 6.0)
			{
				for (int32 k = -2; k <= 2; ++k)
				{
					K.Box(FVector(H.X(0.48), k * Wf * 0.4, Zf), FVector(H.L * 0.32, Wf * 0.18, 1.2), Inside);
				}
				if (bSolid)
				{
					K.CBox(FVector(H.X(0.48), 0.0, Zf - 6.0), FVector(H.L * 0.34, Wf, 7.0));
				}
			}
		}
		const int32 NT = bLong ? 5 : 3;
		for (int32 k = 0; k < NT; ++k)
		{
			const double T = FMath::Lerp(0.24, 0.76, double(k) / (NT - 1));
			const double Hw = H.HalfAtZ(T, Zt) - 3.0;
			if (Hw > 8.0)
			{
				K.Box(FVector(H.X(T), 0.0, Zt), FVector(10.0, Hw, 1.8), St.Wood);
				if (bSolid)
				{
					K.CBox(FVector(H.X(T), 0.0, Zt), FVector(10.0, Hw, 2.0));
				}
			}
		}
		{
			const double Hs = H.HalfAtZ(0.06, Zt) - 3.0;
			if (Hs > 8.0)
			{
				K.Box(FVector(H.X(0.07), 0.0, Zt), FVector(H.L * 0.055, Hs, 1.8), St.Wood);
			}
		}
		// Oars laid fore and aft on the thwarts.
		const int32 NO = bLong ? 6 : 2;
		const double OarL = H.L * 0.72;
		for (int32 k = 0; k < NO; ++k)
		{
			const double Side = (k % 2) ? 1.0 : -1.0;
			const FVector A(H.X(0.12), Side * (H.B * 0.1 + (k / 2) * 8.0), Zt + 4.0 + (k / 2) * 4.0);
			const FVector Bo = A + FVector(OarL, 0.0, 0.0);
			K.Spar(A, Bo, 2.4, 2.0, 5, St.Spar);
			K.Box(Bo - FVector(OarL * 0.09, 0.0, 0.0), FVector(OarL * 0.09, 6.5, 0.9), St.Spar);
		}
		if (bSolid)
		{
			// The hull below the floorboards, and the sides up to the gunwale, to stand in and to swim against.
			constexpr int32 Nc = 8;
			for (int32 i = 0; i < Nc; ++i)
			{
				const double Ta = FMath::Lerp(0.02, 0.97, double(i) / Nc), Tb = FMath::Lerp(0.02, 0.97, double(i + 1) / Nc);
				TArray<FVector> Pts;
				for (double T : { Ta, Tb })
				{
					for (int32 j = 0; j <= 4; ++j)
					{
						const double Z = FMath::Lerp(Zf - 2.0, H.Keel(T), j / 4.0);
						const double W = H.HalfAtZ(T, Z);
						Pts.Add(FVector(H.X(T), -W, Z));
						Pts.Add(FVector(H.X(T), W, Z));
					}
				}
				K.Convex(Pts);
				for (double Side : { -1.0, 1.0 })
				{
					TArray<FVector> Wall;
					for (double T : { Ta, Tb })
					{
						for (double Z : { Zf, H.Top(T) })
						{
							const double W = H.HalfAtZ(T, Z);
							Wall.Add(FVector(H.X(T), Side * W, Z));
							Wall.Add(FVector(H.X(T), Side * FMath::Max(W - 5.0, 0.0), Z));
						}
					}
					K.Convex(Wall);
				}
			}
		}
	}

	/** Steps up from a lower deck to a higher one: treads and stringers, and a ramp for walking up them. */
	void Stairs(FMesh& K, const FVector& Foot, const FVector& Head, double Width, const FColor& Wood, const FColor& Dark)
	{
		const FVector Run(Head.X - Foot.X, 0.0, 0.0);
		const double Rise = Head.Z - Foot.Z;
		const int32 N = FMath::Max(2, FMath::RoundToInt32(Rise / 24.0));
		const FVector Side(0.0, Width * 0.5, 0.0);
		for (int32 i = 1; i <= N; ++i)
		{
			const double U = double(i) / N;
			const FVector P = Foot + Run * (U - 0.5 / N) + FVector(0.0, 0.0, Rise * U - 2.5);
			K.Box(P, FVector(FMath::Abs(Run.X) * 0.5 / N + 3.0, Width * 0.5, 2.5), Wood);
		}
		for (double S : { -1.0, 1.0 })
		{
			K.Beam(Foot + Side * S + FVector(0.0, 0.0, 6.0), Head + Side * S + FVector(0.0, 0.0, -6.0), 5.0, 16.0, Dark);
			// A handrail.
			K.Spar(Foot + Side * S + FVector(0.0, 0.0, 95.0), Head + Side * S + FVector(0.0, 0.0, 95.0), 2.5, 2.5, 6, Dark);
			K.Spar(Foot + Side * S, Foot + Side * S + FVector(0.0, 0.0, 95.0), 2.5, 2.5, 6, Dark);
		}
		// (A ramp under the treads: walking up it is walking up the steps.)
		const FVector Pts[6] = { Foot - Side, Foot + Side, Head - Side, Head + Side, Head - Side - FVector(0.0, 0.0, Rise), Head + Side - FVector(0.0, 0.0, Rise) };
		K.Convex(Pts);
	}

	/** A rail of balusters with a cap, from A to B (across a deck's edge or a gallery). */
	void Balustrade(FMesh& K, const FVector& A, const FVector& B, double Height, const FColor& Wood, const FColor& Cap, bool bCollide)
	{
		const int32 N = FMath::Max(2, FMath::RoundToInt32((B - A).Size() / 22.0));
		for (int32 i = 0; i <= N; ++i)
		{
			const FVector P = FMath::Lerp(A, B, double(i) / N);
			K.Spar(P, P + FVector(0.0, 0.0, Height * 0.45), 2.2, 3.6, 6, Wood);
			K.Spar(P + FVector(0.0, 0.0, Height * 0.45), P + FVector(0.0, 0.0, Height), 3.6, 2.2, 6, Wood);
		}
		K.Beam(A + FVector(0.0, 0.0, Height + 3.0), B + FVector(0.0, 0.0, Height + 3.0), 9.0, 6.0, Cap);
		K.Beam(A + FVector(0.0, 0.0, 2.0), B + FVector(0.0, 0.0, 2.0), 8.0, 5.0, Cap);
		if (bCollide)
		{
			const FVector Dir = (B - A).GetSafeNormal();
			const FQuat Q = FRotationMatrix::MakeFromXZ(Dir, FVector::UpVector).ToQuat();
			K.CBox((A + B) * 0.5 + FVector(0.0, 0.0, Height * 0.5 + 3.0), FVector((B - A).Size() * 0.5, 5.0, Height * 0.5 + 3.0), Q);
		}
	}

	/** A window: a gilt or painted frame and its glass (lit at night), on a face looking along Out. */
	void Window(FMesh& K, const FVector& Mid, const FVector& Out, const FVector& Across, double W, double Hh, const FColor& Frame, const FColor& GlassC)
	{
		const FVector Up = FVector::CrossProduct(Out, Across).GetSafeNormal() * (FVector::CrossProduct(Out, Across).Z < 0.0 ? -1.0 : 1.0);
		const FVector A = Across.GetSafeNormal();
		auto R = [&](double U, double V, double D) { return Mid + A * U + Up * V + Out * D; };
		K.Quad(R(-W * 0.5 - 5.0, -Hh * 0.5 - 5.0, 1.0), R(W * 0.5 + 5.0, -Hh * 0.5 - 5.0, 1.0), R(W * 0.5 + 5.0, Hh * 0.5 + 5.0, 1.0), R(-W * 0.5 - 5.0, Hh * 0.5 + 5.0, 1.0), Out, Frame, A);
		K.Quad(R(-W * 0.5, -Hh * 0.5, 2.0), R(W * 0.5, -Hh * 0.5, 2.0), R(W * 0.5, Hh * 0.5, 2.0), R(-W * 0.5, Hh * 0.5, 2.0), Out, GlassC, A);
		// The glazing bars.
		K.Quad(R(-1.5, -Hh * 0.5, 2.6), R(1.5, -Hh * 0.5, 2.6), R(1.5, Hh * 0.5, 2.6), R(-1.5, Hh * 0.5, 2.6), Out, Frame, A);
		K.Quad(R(-W * 0.5, -1.5, 2.6), R(W * 0.5, -1.5, 2.6), R(W * 0.5, 1.5, 2.6), R(-W * 0.5, 1.5, 2.6), Out, Frame, A);
	}
}

// ----------------------------------------------------------------------------------------------------
// Layout
// ----------------------------------------------------------------------------------------------------

const FLayout& Layout(EOceanShipType Type)
{
	static FLayout Cache[int32(EOceanShipType::Count)];
	static bool bMade[int32(EOceanShipType::Count)] = {};
	const int32 Index = FMath::Clamp(int32(Type), 0, int32(EOceanShipType::Count) - 1);
	if (bMade[Index])
	{
		return Cache[Index];
	}
	bMade[Index] = true;
	FLayout& Out = Cache[Index];
	const FHull H(Type);
	const FPlan P(H);
	for (int32 m = 0; m < P.NumMasts; ++m)
	{
		Out.MastFoot.Add(FVector(P.MastX(m), 0.0, P.MastDeck(m)));
		Out.MastHeight.Add(P.MastH[m]);
		Out.MastSquare.Add(P.MastSquare[m]);
	}
	TArray<FRigDef> Rigs;
	RigsOf(Type, Rigs);
	for (const FRigDef& R : Rigs)
	{
		Out.RigMast.Add(R.Mast);
		Out.RigSquare.Add(R.Kind == ERig::Square || R.Kind == ERig::Topsail);
		Out.RigFoot.Add(Out.MastFoot.IsValidIndex(R.Mast) ? Out.MastFoot[R.Mast] : FVector::ZeroVector);
	}
	Out.NumRigs = Rigs.Num();
	Out.bHeadsails = !H.bBoat;
	if (H.bBoat)
	{
		Out.bTiller = true;
		Out.Wheel = FVector(H.X(0.0) - 6.0, 0.0, H.Top(0.0) + 2.0);
		Out.WheelScale = H.L * 0.2 / 100.0;
		Out.Helm = FVector(H.X(0.1), 0.0, H.DeckZ(0.1));
		Out.FlagScale = 0.0;
	}
	else
	{
		const double Zd = H.DeckZ(P.WheelT);
		const double Scale = H.L > 3500.0 ? 1.2 : 1.0;
		Out.Wheel = FVector(H.X(P.WheelT), 0.0, Zd + 62.0 * Scale + 48.0);
		Out.WheelScale = Scale;
		Out.Helm = FVector(H.X(P.WheelT) - 62.0, 0.0, Zd);
		int32 Tallest = 0;
		for (int32 m = 1; m < P.NumMasts; ++m)
		{
			Tallest = P.MastH[m] > P.MastH[Tallest] ? m : Tallest;
		}
		Out.Masthead = P.NumMasts > 0 ? FVector(P.MastX(Tallest), 0.0, P.MastDeck(Tallest) + P.MastH[Tallest] + 6.0) : FVector::ZeroVector;
		Out.EnsignStaff = FVector(H.X(0.0) - 70.0, 0.0, H.Top(0.0) + FMath::Clamp(H.L * 0.07, 220.0, 420.0));
		Out.FlagScale = FMath::Clamp(H.L * 0.00055, 1.1, 2.8);
	}
	return Out;
}

// ----------------------------------------------------------------------------------------------------
// The hull model
// ----------------------------------------------------------------------------------------------------

FProcModel BuildHull(EOceanShipType Type)
{
	FProcModel Model;
	FMesh K(Model);
	const FHull H(Type);
	const FPlan P(H);
	const FStyle& St = P.St;
	const FOceanShipSpec& S = H.S;
	if (H.bBoat)
	{
		OpenBoat(K, H, St, true);
		return Model;
	}
	constexpr int32 Nt = 44;
	TArray<double> Steps;
	H.Steps(Steps);
	// The deck's spans between the steps up to the castles.
	TArray<TPair<double, double>> Spans;
	{
		double T0 = 0.0;
		for (double Sx : Steps)
		{
			Spans.Emplace(T0, Sx);
			T0 = Sx;
		}
		Spans.Emplace(T0, 1.0);
	}
	auto SpanDeck = [&](const TPair<double, double>& Sp, double T) { return H.DeckZ(FMath::Clamp(T, Sp.Key + 1e-5, Sp.Value - 1e-5)); };

	// --- The planking outside: the bottom, the sides (bright wood) up to the upper wale, and the upper works painted.
	const double Zbot = 25.0;
	const int32 GunDecks = FMath::Max(S.GunDecks, 0);
	constexpr double DeckH = 190.0;
	auto MainDeck = [&](double T) { return H.TopMain(T) - H.Bulwark; };
	auto GunFloor = [&](int32 Row, double T) { return GunDecks == 0 ? H.DeckZ(T) : MainDeck(T) - (GunDecks - Row) * DeckH; };
	// The wales: a heavy band below each row of covered guns, and one under the main deck's ports.
	TArray<TFunction<double(double)>> Wales;
	if (GunDecks > 0)
	{
		for (int32 r = 0; r < GunDecks; ++r)
		{
			Wales.Add([=, &H](double T) { return H.TopMain(T) - H.Bulwark - (GunDecks - r) * DeckH - 22.0; });
		}
	}
	else
	{
		Wales.Add([&H](double T) { return FMath::Max(H.TopMain(T) - H.Bulwark - 55.0, H.F * 0.3); });
	}
	Wales.Add([&H](double T) { return H.TopMain(T) - H.Bulwark - 14.0; });
	auto UpperFrom = [&](double T) { return Wales.Last()(T) + 12.0; };
	for (double Side : { -1.0, 1.0 })
	{
		Skin(K, H, 0.0, 1.0, [&](double T) { return H.Keel(T); }, [&](double) { return Zbot; }, Side, St.Bottom, 0.0, false, Nt, 10, KeepAll);
		Skin(K, H, 0.0, 1.0, [&](double) { return Zbot; }, UpperFrom, Side, St.Wood, 0.0, false, Nt, 6, KeepAll);
		Skin(K, H, 0.0, 1.0, UpperFrom, [&](double T) { return H.Top(T); }, Side, St.Upper, 0.0, false, Nt, 5, KeepAll);
	}
	for (const TFunction<double(double)>& Wz : Wales)
	{
		Band(K, H, 0.0, 0.99, Wz, 11.0, 6.0, St.Wale, Nt);
	}
	// A moulding (painted, or gilt on the great ships) along the upper works, and a rubbing strake at the waterline's top.
	Band(K, H, 0.0, 0.98, [&H](double T) { return H.Top(T) - 22.0; }, 4.0, 3.0, St.Trim, Nt);
	Band(K, H, 0.0, 0.99, [&](double) { return Zbot + 2.0; }, 3.0, 1.5, Tone(St.Bottom, 0.8), Nt);

	// --- Inside the bulwarks, the cap rail on top, the waist's planked deck, and each castle's deck.
	for (const TPair<double, double>& Sp : Spans)
	{
		for (double Side : { -1.0, 1.0 })
		{
			Skin(K, H, Sp.Key, Sp.Value, [&](double T) { return SpanDeck(Sp, T) - 4.0; }, [&](double T) { return H.Top(T); }, Side, St.Inner, 14.0, true, 16, 2, KeepAll);
		}
		// The deck: planks fore and aft.
		constexpr int32 Nd = 16;
		for (int32 i = 0; i < Nd; ++i)
		{
			const double Ta = FMath::Lerp(Sp.Key, Sp.Value, double(i) / Nd), Tb = FMath::Lerp(Sp.Key, Sp.Value, double(i + 1) / Nd);
			const double Za = SpanDeck(Sp, Ta), Zb = SpanDeck(Sp, Tb);
			const double Wa = FMath::Max(H.HalfAtZ(Ta, Za) - 14.0, 0.0), Wb = FMath::Max(H.HalfAtZ(Tb, Zb) - 14.0, 0.0);
			if (Wa < 1.0 && Wb < 1.0)
			{
				continue;
			}
			K.Quad(FVector(H.X(Ta), -Wa, Za), FVector(H.X(Tb), -Wb, Zb), FVector(H.X(Tb), Wb, Zb), FVector(H.X(Ta), Wa, Za), FVector::UpVector, St.Deck);
		}
		// The collision: the hull below this deck, a slab per few stations, and the bulwarks along its sides.
		constexpr int32 Nc = 6;
		const int32 NcHere = FMath::Max(1, FMath::RoundToInt32(Nc * (Sp.Value - Sp.Key) / 0.25));
		for (int32 i = 0; i < NcHere; ++i)
		{
			const double Ta = FMath::Lerp(Sp.Key, Sp.Value, double(i) / NcHere), Tb = FMath::Lerp(Sp.Key, Sp.Value, double(i + 1) / NcHere);
			TArray<FVector> Pts;
			for (double T : { Ta, Tb })
			{
				const double Zd = SpanDeck(Sp, T);
				for (int32 j = 0; j <= 5; ++j)
				{
					const double Z = FMath::Lerp(Zd, H.Keel(T), j / 5.0);
					const double W = H.HalfAtZ(T, Z);
					Pts.Add(FVector(H.X(T), -W, Z));
					Pts.Add(FVector(H.X(T), W, Z));
				}
			}
			K.Convex(Pts);
			for (double Side : { -1.0, 1.0 })
			{
				TArray<FVector> Wall;
				for (double T : { Ta, Tb })
				{
					const double Zd = SpanDeck(Sp, T) - 10.0, Zt = H.Top(T) + 6.0;
					for (double Z : { Zd, Zt })
					{
						const double W = H.HalfAtZ(T, FMath::Min(Z, H.Top(T)));
						Wall.Add(FVector(H.X(T), Side * (W + 4.0), Z));
						Wall.Add(FVector(H.X(T), Side * FMath::Max(W - 16.0, 0.0), Z));
					}
				}
				K.Convex(Wall);
			}
		}
	}
	CapRail(K, H, 14.0, 4.0, St.Dark, 60);

	// --- The castles' fronts: a bulkhead across, with a door and windows (and a rail along the top with steps up).
	auto Break = [&](double Tb, double Zlo, double Zhi, double Facing, bool bWithStairs)
	{
		const double Xb = H.X(Tb);
		const double W = H.HalfAtZ(Tb, Zhi) - 14.0;
		const FVector Out(Facing, 0.0, 0.0);
		K.Quad(FVector(Xb, -W, Zlo - 4.0), FVector(Xb, W, Zlo - 4.0), FVector(Xb, W, Zhi), FVector(Xb, -W, Zhi), Out, St.Upper, FVector::RightVector);
		const double Xf = Xb + Facing * 1.5;
		const double Dh = FMath::Min(185.0, Zhi - Zlo - 12.0);
		if (Dh > 100.0)
		{
			K.Quad(FVector(Xf, -42.0, Zlo), FVector(Xf, 42.0, Zlo), FVector(Xf, 42.0, Zlo + Dh), FVector(Xf, -42.0, Zlo + Dh), Out, St.Dark, FVector::UpVector);
			for (double Sd : { -1.0, 1.0 })
			{
				Window(K, FVector(Xf, Sd * W * 0.62, Zlo + FMath::Min(125.0, (Zhi - Zlo) * 0.62)), Out, FVector::RightVector, 44.0, 40.0, St.Trim, St.Glass);
			}
		}
		K.Quad(FVector(Xf, -W, Zhi - 10.0), FVector(Xf, W, Zhi - 10.0), FVector(Xf, W, Zhi), FVector(Xf, -W, Zhi), Out, St.Trim, FVector::RightVector);
		// The breastwork rail along the higher deck's edge, open where the steps come up.
		const double StairY = FMath::Min(H.B * 0.24, W - 70.0);
		const double Gap = 52.0;
		const double Xr = Xb - Facing * 8.0;
		if (bWithStairs)
		{
			Balustrade(K, FVector(Xr, -W, Zhi), FVector(Xr, -StairY - Gap, Zhi), 85.0, St.Spar, St.Dark, true);
			Balustrade(K, FVector(Xr, -StairY + Gap, Zhi), FVector(Xr, StairY - Gap, Zhi), 85.0, St.Spar, St.Dark, true);
			Balustrade(K, FVector(Xr, StairY + Gap, Zhi), FVector(Xr, W, Zhi), 85.0, St.Spar, St.Dark, true);
			const double Run = (Zhi - Zlo) / FMath::Tan(FMath::DegreesToRadians(36.0));
			for (double Sd : { -1.0, 1.0 })
			{
				Stairs(K, FVector(Xb + Facing * Run, Sd * StairY, Zlo), FVector(Xb, Sd * StairY, Zhi), 2.0 * Gap - 14.0, St.Deck, St.Dark);
			}
		}
		else
		{
			Balustrade(K, FVector(Xr, -W, Zhi), FVector(Xr, W, Zhi), 85.0, St.Spar, St.Dark, true);
		}
	};
	if (H.QuarterT > 0.0)
	{
		Break(H.QuarterT, H.DeckZ(H.QuarterT + 1e-4), H.DeckZ(H.QuarterT - 1e-4), 1.0, true);
	}
	if (H.PoopT > 0.0)
	{
		Break(H.PoopT, H.DeckZ(H.PoopT + 1e-4), H.DeckZ(H.PoopT - 1e-4), 1.0, true);
	}
	if (H.ForeT < 1.0)
	{
		Break(H.ForeT, H.DeckZ(H.ForeT - 1e-4), H.DeckZ(H.ForeT + 1e-4), -1.0, true);
	}

	// --- The stern: the transom (painted above the counter, windows across it), the galleries, the taffrail and lanterns.
	{
		const double Zcounter = H.MaxBeamZ - 30.0;
		Transom(K, H, Zcounter - 80.0, Zcounter + 40.0, St.Wood, St.Upper, 0.0, false);
		Transom(K, H, H.DeckZ(0.001) - 4.0, 1e9, St.Inner, St.Inner, 14.0, true);
		const double Xs = H.X(0.0);
		{
			const double Wc = H.HalfAtZ(0.0, Zcounter + 40.0);
			K.Beam(FVector(Xs - 4.0, -Wc, Zcounter + 40.0), FVector(Xs - 4.0, Wc, Zcounter + 40.0), 10.0, 12.0, St.Trim);
		}
		// Rows of stern windows: one for each deck with a cabin behind it.
		TArray<double> Rows;
		Rows.Add(H.DeckZ(0.001) - 105.0);
		if (H.QuarterT > 0.0 && H.PoopT > 0.0)
		{
			Rows.Add(H.DeckZ(0.001) - H.PoopH - 105.0);
		}
		for (int32 r = 0; r < Rows.Num(); ++r)
		{
			const double Zw = Rows[r];
			if (Zw < Zcounter + 60.0)
			{
				continue;
			}
			const double Half = H.HalfAtZ(0.0, Zw) * 0.78;
			const int32 N = FMath::Clamp(int32(2.0 * Half / 95.0), 2, 9);
			for (int32 i = 0; i < N; ++i)
			{
				const double Yw = FMath::Lerp(-Half, Half, (i + 0.5) / N);
				Window(K, FVector(Xs - 1.0, Yw, Zw), -FVector::ForwardVector, FVector::RightVector, 56.0, 70.0, St.Trim, St.Glass);
			}
			if (St.bGallery && r == 0)
			{
				// An open gallery across the stern under the windows' row above: a floor, balusters and a rail.
				const double Zg = Zw - 50.0, Depth = FMath::Clamp(H.L * 0.02, 60.0, 110.0);
				const double Wg = H.HalfAtZ(0.0, Zg) * 0.96;
				K.Box(FVector(Xs - Depth * 0.5, 0.0, Zg - 5.0), FVector(Depth * 0.5, Wg, 5.0), St.Dark);
				Balustrade(K, FVector(Xs - Depth, -Wg, Zg), FVector(Xs - Depth, Wg, Zg), 80.0, St.Trim, St.Upper, false);
				for (double Sd : { -1.0, 1.0 })
				{
					Balustrade(K, FVector(Xs - Depth, Sd * Wg, Zg), FVector(Xs, Sd * Wg, Zg), 80.0, St.Trim, St.Upper, false);
				}
				K.Box(FVector(Xs - Depth * 0.5, 0.0, Zw + 52.0), FVector(Depth * 0.55, Wg + 4.0, 4.0), St.Upper);
			}
		}
		if (St.bQuarterGalleries)
		{
			// The quarter galleries: glazed bays out over each quarter, with a little domed roof.
			for (double Sd : { -1.0, 1.0 })
			{
				const double T0 = 0.008, T1 = 0.075;
				const double Z0 = Rows[0] - 70.0, Z1 = Rows[0] + 70.0;
				const double Yo = H.HalfAtZ(0.04, Rows[0]);
				const double Out = 55.0;
				const FVector A(H.X(T0), Sd * Yo, Z0), Bq(H.X(T1), Sd * Yo, Z0);
				K.Box(FVector((H.X(T0) + H.X(T1)) * 0.5, Sd * (Yo + Out * 0.5), (Z0 + Z1) * 0.5), FVector((H.X(T1) - H.X(T0)) * 0.5, Out * 0.5, (Z1 - Z0) * 0.5), St.Upper);
				for (int32 w = 0; w < 3; ++w)
				{
					const double Xw = FMath::Lerp(H.X(T0), H.X(T1), (w + 0.5) / 3.0);
					Window(K, FVector(Xw, Sd * (Yo + Out + 0.5), (Z0 + Z1) * 0.5), FVector(0.0, Sd, 0.0), FVector::ForwardVector, 38.0, 70.0, St.Trim, St.Glass);
				}
				K.Spar(FVector((A.X + Bq.X) * 0.5, Sd * (Yo + Out * 0.5), Z1), FVector((A.X + Bq.X) * 0.5, Sd * (Yo + Out * 0.4), Z1 + 45.0), (H.X(T1) - H.X(T0)) * 0.45, 6.0, 10, St.Trim, true);
				K.Spar(FVector((A.X + Bq.X) * 0.5, Sd * (Yo + Out * 0.5), Z0), FVector((A.X + Bq.X) * 0.5, Sd * (Yo + Out * 0.2), Z0 - 55.0), (H.X(T1) - H.X(T0)) * 0.45, 6.0, 10, St.Trim, true);
			}
		}
		// The taffrail, carved (gilt on the great ships), and the lanterns on it.
		const double Zt = H.Top(0.0);
		const double Wt = H.HalfAtZ(0.0, Zt);
		K.Beam(FVector(Xs - 4.0, -Wt, Zt + 10.0), FVector(Xs - 4.0, Wt, Zt + 10.0), 12.0, 26.0, St.Trim);
		for (int32 l = 0; l < St.Lanterns; ++l)
		{
			const double Yl = St.Lanterns == 1 ? 0.0 : FMath::Lerp(-Wt * 0.6, Wt * 0.6, double(l) / (St.Lanterns - 1));
			const double Big = St.Lanterns == 3 && l == 1 ? 1.35 : 1.0;
			const FVector Base(Xs - 20.0, Yl, Zt + 22.0);
			K.Spar(Base + FVector(18.0, 0.0, 0.0), Base + FVector(-12.0, 0.0, 30.0), 3.0, 3.0, 6, St.Iron);
			const FVector Lc = Base + FVector(-14.0, 0.0, 64.0 * Big);
			K.Spar(Lc - FVector(0.0, 0.0, 30.0 * Big), Lc + FVector(0.0, 0.0, 24.0 * Big), 15.0 * Big, 19.0 * Big, 8, St.Flame, true);
			for (int32 b = 0; b < 4; ++b)
			{
				const double A = b * HALF_PI + PI * 0.25;
				const FVector O(FMath::Cos(A) * 19.0 * Big, FMath::Sin(A) * 19.0 * Big, 0.0);
				K.Spar(Lc + O * 0.8 - FVector(0.0, 0.0, 30.0 * Big), Lc + O + FVector(0.0, 0.0, 24.0 * Big), 1.6, 1.6, 4, St.Gilt);
			}
			K.Spar(Lc + FVector(0.0, 0.0, 24.0 * Big), Lc + FVector(0.0, 0.0, 50.0 * Big), 21.0 * Big, 2.0, 8, St.Gilt, true);
		}
		// The ensign staff (the ensign is a flag of its own).
		const FLayout& Lay = Layout(Type);
		K.Spar(FVector(Xs + 10.0, 0.0, Zt - 30.0), Lay.EnsignStaff + FVector(0.0, 0.0, 10.0), 5.5, 3.0, 6, St.Spar, true);
		K.Spar(Lay.EnsignStaff + FVector(0.0, 0.0, 10.0), Lay.EnsignStaff + FVector(0.0, 0.0, 18.0), 5.0, 5.0, 6, St.Gilt, true);
	}

	// --- Keel, sternpost, rudder, stem, and (the great ships) the head and the figurehead.
	K.Box(FVector(H.X(0.41), 0.0, H.Keel(0.41) - 9.0), FVector(H.L * 0.4, 10.0, 10.0), St.Dark);
	{
		FVector Prev(H.X(0.8), 0.0, H.Keel(0.8) - 9.0);
		for (int32 i = 1; i <= 8; ++i)
		{
			const double T = FMath::Lerp(0.8, 1.0, i / 8.0);
			const FVector Pt(H.X(T) + 6.0, 0.0, H.Keel(T) - 9.0 * (1.0 - i / 8.0));
			K.Beam(Prev, Pt, 18.0, 18.0, St.Dark);
			Prev = Pt;
		}
		K.Beam(Prev, FVector(H.X(1.0) + 12.0, 0.0, H.Top(1.0) + 25.0), 18.0, 22.0, St.Dark);
	}
	{
		const double Zr0 = H.Keel(0.0) - 8.0, Zr1 = H.Top(0.0) - 40.0;
		K.Box(FVector(H.X(0.0) - 6.0, 0.0, (Zr0 + H.MaxBeamZ) * 0.5), FVector(8.0, 10.0, (H.MaxBeamZ - Zr0) * 0.5), St.Dark);
		const double Rw = FMath::Clamp(H.L * 0.035, 60.0, 170.0);
		const double Zrt = H.MaxBeamZ - 40.0;
		K.Box(FVector(H.X(0.0) - 14.0 - Rw * 0.5, 0.0, (Zr0 + Zrt) * 0.5), FVector(Rw * 0.5, 7.0, (Zrt - Zr0) * 0.5), Tone(St.Bottom, 0.95));
		K.Box(FVector(H.X(0.0) - 14.0, 0.0, (Zrt + Zr1) * 0.5), FVector(8.0, 8.0, (Zr1 - Zrt) * 0.5), St.Dark);
		for (int32 k = 0; k < 4; ++k)
		{
			const double Zp = FMath::Lerp(Zr0 + 30.0, Zrt - 20.0, k / 3.0);
			K.Box(FVector(H.X(0.0) - 8.0 - Rw * 0.3, 0.0, Zp), FVector(Rw * 0.32, 8.2, 3.0), St.Iron);
		}
	}
	if (St.bBeakhead)
	{
		// The head: a grating platform out before the bow under the bowsprit, the head rails sweeping up to the
		// figurehead, a gilt lion on the stem.
		const double Zh = H.Top(1.0) - 60.0;
		const double Xh = H.X(1.0);
		const double Lh = FMath::Clamp(H.L * 0.07, 200.0, 420.0);
		const double Wh = H.B * 0.16;
		K.Box(FVector(Xh + Lh * 0.45, 0.0, Zh - 30.0), FVector(Lh * 0.45, Wh, 4.0), St.Dark);
		for (int32 g = -3; g <= 3; ++g)
		{
			K.Box(FVector(Xh + Lh * 0.45, g * Wh / 3.5, Zh - 25.0), FVector(Lh * 0.43, 1.5, 1.2), St.Spar);
		}
		for (double Sd : { -1.0, 1.0 })
		{
			FVector Prev(H.X(0.965), Sd * H.HalfAtZ(0.965, Zh + 20.0), Zh + 20.0);
			for (int32 i = 1; i <= 5; ++i)
			{
				const double U = i / 5.0;
				const FVector Pt(FMath::Lerp(Prev.X, Xh + Lh * 0.95, U), Sd * Wh * (1.0 - U) * 1.1, Zh + 20.0 - 60.0 * U + 50.0 * U * U);
				K.Spar(Prev, Pt, 5.0, 5.0, 6, St.Trim);
				Prev = Pt;
			}
		}
		// The lion: a gilt body on the stem with a head and a mane.
		const FVector Fig(Xh + Lh, 0.0, Zh - 10.0);
		K.Spar(FVector(Xh + Lh * 0.6, 0.0, Zh - 70.0), Fig, Lh * 0.09, Lh * 0.12, 10, St.Gilt, true);
		K.Spar(Fig, Fig + FVector(Lh * 0.12, 0.0, Lh * 0.12), Lh * 0.13, Lh * 0.09, 10, St.Gilt, true);
		K.Disc(Fig + FVector(Lh * 0.13, 0.0, Lh * 0.13), FVector(1.0, 0.0, 0.7), Lh * 0.15, 12, St.Gilt);
	}
	else
	{
		// A plainer figurehead: a carved scroll on the stem head.
		K.Spar(FVector(H.X(1.0) + 10.0, 0.0, H.Top(1.0) * 0.55), FVector(H.X(1.0) + H.L * 0.03, 0.0, H.Top(1.0) * 0.9), H.L * 0.004 + 8.0, H.L * 0.003 + 4.0, 8, St.Trim, true);
	}
	// Hawse holes either side of the stem.
	for (double Sd : { -1.0, 1.0 })
	{
		const double Th = 0.965, Zh = H.MaxBeamZ + 50.0;
		K.Disc(FVector(H.X(Th), Sd * (H.HalfAtZ(Th, Zh) + 2.0), Zh), FVector(0.4, Sd, 0.0), FMath::Clamp(H.L * 0.004, 8.0, 20.0), 10, C(10, 10, 10, ESurf::Iron));
	}

	// --- Gun ports, with their lids swung up and the guns run out; the guns of the open deck on their carriages.
	{
		const double BarrelR = FMath::Clamp(H.B * 0.011, 7.0, 13.0), BarrelL = FMath::Clamp(H.B * 0.2, 140.0, 260.0);
		auto Ports = [&](int32 Row, bool bCovered, double T0, double T1, int32 N)
		{
			if (N <= 0)
			{
				return;
			}
			const double Up = bCovered ? 72.0 : H.Bulwark * 0.48;
			const double Hs = bCovered ? FMath::Clamp(BarrelR * 2.8, 26.0, 36.0) : FMath::Min(H.Bulwark * 0.3, BarrelR * 2.5);
			for (int32 k = 0; k < N; ++k)
			{
				double T = FMath::Lerp(T0, T1, (k + 0.5) / N) + (Row % 2 ? 0.25 * (T1 - T0) / N : 0.0);
				// (Clear of the channels.)
				for (int32 m = 0; m < P.NumMasts; ++m)
				{
					const double Tm = P.MastT[m] - 0.02;
					if (FMath::Abs(T - Tm) < 0.025)
					{
						T = Tm + (T < Tm ? -0.025 : 0.025);
					}
				}
				const double Zf = bCovered ? GunFloor(Row, T) : H.DeckZ(T);
				const double Zp = Zf + Up;
				for (double Side : { -1.0, 1.0 })
				{
					const double Yh = H.HalfAtZ(T, Zp);
					if (Yh < BarrelL * 0.6)
					{
						continue;
					}
					const double Xp = H.X(T);
					const FVector Out(0.0, Side, 0.0);
					// The port: dark inside, a square on the side.
					const double Ta = H.TOf(Xp - Hs), Tb = H.TOf(Xp + Hs);
					auto On = [&](double Tq, double Zq, double Off) { return FVector(H.X(Tq), Side * (H.HalfAtZ(Tq, Zq) + Off), Zq); };
					K.Quad(On(Ta, Zp - Hs, 1.5), On(Tb, Zp - Hs, 1.5), On(Tb, Zp + Hs, 1.5), On(Ta, Zp + Hs, 1.5), Out, C(14, 11, 9, ESurf::Timber));
					if (!bCovered)
					{
						K.Quad(FVector(Xp - Hs, Side * (Yh - 15.5), Zp - Hs), FVector(Xp + Hs, Side * (Yh - 15.5), Zp - Hs), FVector(Xp + Hs, Side * (Yh - 15.5), Zp + Hs),
							FVector(Xp - Hs, Side * (Yh - 15.5), Zp + Hs), -Out, C(14, 11, 9, ESurf::Timber));
					}
					// The lid, hinged at the top, swung up and out; painted like the side outside and red within.
					const double Ang = FMath::DegreesToRadians(110.0);
					const FVector H0 = On(Ta, Zp + Hs, 2.5), H1 = On(Tb, Zp + Hs, 2.5);
					const FVector Swing = (Out * FMath::Sin(Ang) - FVector::UpVector * FMath::Cos(Ang)) * (2.0 * Hs);
					const FColor Outside = Zp + Hs > UpperFrom(T) ? St.Upper : St.Wood;
					FVector RedN = FVector::CrossProduct(H1 - H0, Swing).GetSafeNormal();
					RedN = RedN.Z > 0.0 ? -RedN : RedN;
					K.Sheet(H0, H1, H1 + Swing, H0 + Swing, RedN, St.Red, Outside);
					// The gun, run out through it.
					const FVector Trunnion(Xp, Side * (Yh - BarrelL * 0.3), Zp - 2.0);
					DrawCannon(K, Trunnion, Out, BarrelL, BarrelR, !bCovered, Zf, St.Iron, St.Red);
					if (!bCovered)
					{
						K.CBox(FVector(Xp, Side * (Yh - BarrelL * 0.45), Zf + (Zp - Zf) * 0.4), FVector(BarrelR * 2.2, BarrelL * 0.35, (Zp - Zf) * 0.4));
					}
				}
			}
		};
		const int32 Rows = GunDecks > 0 ? GunDecks : (S.GunPortsPerSide > 0 ? 1 : 0);
		for (int32 r = 0; r < Rows; ++r)
		{
			const double T0 = GunDecks > 0 ? 0.12 : FMath::Max(0.16, H.QuarterT + 0.03);
			const double T1 = GunDecks > 0 ? 0.86 : FMath::Min(0.82, H.ForeT - 0.03);
			Ports(r, GunDecks > 0, T0, T1, S.GunPortsPerSide);
		}
		if (St.QuarterGuns > 0 && H.QuarterT > 0.0)
		{
			Ports(0, false, 0.05, H.QuarterT - 0.07, St.QuarterGuns);
		}
	}

	// --- Masts: the lower mast, its top (or crosstrees) and cap, the topmast, and the topgallant mast; the shrouds and
	// ratlines, the channels and deadeyes they come down to, the futtock shrouds, the backstays and the stays.
	auto MastTop = [&](int32 m) { return P.MastDeck(m) + P.LowerHead(m); };
	auto TopmastTop = [&](int32 m) { return P.MastDeck(m) + P.TopmastHead(m); };
	for (int32 m = 0; m < P.NumMasts; ++m)
	{
		const double Mx = P.MastX(m), Deck = P.MastDeck(m), Hm = P.MastH[m], R0 = P.MastR(m);
		const double Zl = MastTop(m), Zt = TopmastTop(m);
		const bool bSq = P.MastSquare[m];
		K.Spar(FVector(Mx, 0.0, Deck - 20.0), FVector(Mx, 0.0, Zl + Hm * 0.06), R0, R0 * 0.82, 12, St.Spar);
		K.Spar(FVector(Mx, 0.0, Deck), FVector(Mx, 0.0, Deck + 30.0), R0 * 1.25, R0 * 1.1, 12, St.Dark); // (the partners' wedges)
		K.CCapsule(FVector(Mx, 0.0, Deck), FVector(Mx, 0.0, Deck + 260.0), R0 + 2.0);
		// Iron bands round the lower mast.
		for (int32 b = 1; b <= 4; ++b)
		{
			const double Zb = FMath::Lerp(Deck + 120.0, Zl - 80.0, b / 5.0);
			K.Spar(FVector(Mx, 0.0, Zb - 3.0), FVector(Mx, 0.0, Zb + 3.0), R0 * 0.93 + 1.0, R0 * 0.93 + 1.0, 12, St.Iron);
		}
		const double Th = P.TopHalf(m);
		if (bSq)
		{
			// The top: a platform round the masthead, its rim, and the cap over the masthead.
			K.Box(FVector(Mx - Th * 0.15, 0.0, Zl), FVector(Th * 0.75, Th, 5.0), St.Dark);
			K.Box(FVector(Mx - Th * 0.15, 0.0, Zl + 9.0), FVector(Th * 0.75, Th, 4.0), St.Spar);
			K.Box(FVector(Mx + Th * 0.62, 0.0, Zl + 9.0), FVector(4.0, Th * 0.9, 4.0), St.Dark);
		}
		else
		{
			// Crosstrees: two bars athwart on the trestletrees.
			for (double Dx : { -1.0, 1.0 })
			{
				K.Box(FVector(Mx + Dx * R0 * 1.1, 0.0, Zl), FVector(4.0, Th, 4.0), St.Dark);
			}
			K.Box(FVector(Mx, 0.0, Zl - 6.0), FVector(R0 * 2.2, R0 * 0.5, 4.0), St.Dark);
		}
		K.Box(FVector(Mx + R0 * 0.6, 0.0, Zl + Hm * 0.06 + 6.0), FVector(R0 * 1.9, R0 * 1.15, 7.0), St.Dark);
		// The topmast, before the lower masthead, through the cap; the topgallant mast over it.
		const double Rt = R0 * 0.62;
		const double Xt = Mx + R0 * 1.4;
		K.Spar(FVector(Xt, 0.0, Zl - 30.0), FVector(Xt, 0.0, Zt + (bSq ? Hm * 0.05 : 0.0)), Rt, bSq ? Rt * 0.75 : Rt * 0.45, 10, St.Spar, !bSq);
		if (bSq)
		{
			// The topmast's crosstrees and cap, and the topgallant mast to the truck.
			for (double Dx : { -1.0, 1.0 })
			{
				K.Box(FVector(Xt + Dx * Rt * 1.2, 0.0, Zt), FVector(3.0, Th * 0.55, 3.0), St.Dark);
			}
			K.Box(FVector(Xt + Rt * 0.6, 0.0, Zt + Hm * 0.05 + 5.0), FVector(Rt * 1.9, Rt * 1.15, 5.0), St.Dark);
			const double Xg = Xt + Rt * 1.3;
			K.Spar(FVector(Xg, 0.0, Zt - 20.0), FVector(Xg, 0.0, Deck + Hm), Rt * 0.55, Rt * 0.3, 8, St.Spar);
			K.Spar(FVector(Xg, 0.0, Deck + Hm), FVector(Xg, 0.0, Deck + Hm + 10.0), Rt * 0.55, Rt * 0.55, 8, St.Dark, true);
		}

		// The channel on each side, its deadeyes and chain plates, and the shrouds up from it.
		const double Zc = P.ChannelZ(m);
		for (double Side : { -1.0, 1.0 })
		{
			TArray<FVector> Feet;
			P.ShroudFeet(m, Side, Feet);
			const double X0 = Feet[0].X + 40.0, X1 = Feet.Last().X - 40.0;
			const double Tc = H.TOf((X0 + X1) * 0.5);
			const double Yc = H.HalfAtZ(Tc, Zc);
			K.Box(FVector((X0 + X1) * 0.5, Side * (Yc + P.ChannelOut() * 0.5), Zc), FVector((X0 - X1) * 0.5, P.ChannelOut() * 0.5 + 3.0, 5.0), St.Dark);
			const double Ry = FMath::Clamp(H.L * 0.0035, 7.0, 15.0);
			for (const FVector& Ft : Feet)
			{
				const FVector Lower(Ft.X, Ft.Y, Zc + 14.0);
				K.Spar(Lower - FVector(0.0, Ry * 0.35, 0.0), Lower + FVector(0.0, Ry * 0.35, 0.0), Ry, Ry, 10, St.Tarred, true);
				K.Spar(Ft - FVector(0.0, Ry * 0.35, 0.0), Ft + FVector(0.0, Ry * 0.35, 0.0), Ry, Ry, 10, St.Tarred, true);
				for (double Dx : { -0.4, 0.0, 0.4 })
				{
					K.Spar(Lower + FVector(Dx * Ry, 0.0, Ry * 0.6), Ft + FVector(Dx * Ry, 0.0, -Ry * 0.6), 1.0, 1.0, 4, St.Hemp);
				}
				// The chain plate, down the side from the lower deadeye.
				const double Tq = H.TOf(Ft.X);
				const FVector Cp0(Ft.X, Side * (H.HalfAtZ(Tq, Zc - 10.0) + 4.0), Zc - 6.0), Cp1(Ft.X - 18.0, Side * (H.HalfAtZ(Tq, Zc - 110.0) + 4.0), Zc - 110.0);
				K.Beam(Cp0, Cp1, 5.0, 1.8, St.Iron);
				K.Beam(Lower - FVector(0.0, 0.0, Ry), Cp0 + FVector(0.0, Side * (P.ChannelOut() - 4.0), 4.0) - FVector(0.0, Side * 1.0, 0.0), 2.5, 2.5, St.Iron);
			}
			// The lower shrouds, up to the masthead under the top, with ratlines to climb by.
			const double Hook = Zl - 25.0;
			TArray<FVector> Hi;
			for (int32 s = 0; s < Feet.Num(); ++s)
			{
				Hi.Add(FVector(Mx - R0 * 0.3 - s * 4.0, Side * R0 * 1.05, Hook - s * 6.0));
				K.Spar(Feet[s] + FVector(0.0, 0.0, Ry), Hi[s], P.RopeR, P.RopeR, 5, St.Tarred);
			}
			for (double Z = Feet[0].Z + 45.0; Z < Hook - 60.0; Z += 38.0)
			{
				for (int32 s = 0; s + 1 < Feet.Num(); ++s)
				{
					auto AtZ = [&](int32 i) { return FMath::Lerp(Feet[i], Hi[i], (Z - Feet[i].Z) / (Hi[i].Z - Feet[i].Z)); };
					K.Spar(AtZ(s), AtZ(s + 1), P.RopeR * 0.45, P.RopeR * 0.45, 3, St.Tarred);
				}
			}
			// Futtock shrouds from the top's rim down to the mast, then the topmast shrouds from the rim up.
			const FVector Rim(Mx - Th * 0.2, Side * Th * 0.92, Zl + 6.0);
			for (int32 f = -1; f <= 1; ++f)
			{
				K.Spar(Rim + FVector(f * 18.0, 0.0, 0.0), FVector(Mx + f * 8.0, Side * R0 * 1.1, Zl - Hm * 0.05), P.RopeR * 0.8, P.RopeR * 0.8, 4, St.Tarred);
			}
			TArray<FVector> TLo, THi;
			const int32 NTs = bSq ? 3 : 2;
			for (int32 s = 0; s < NTs; ++s)
			{
				TLo.Add(Rim + FVector(20.0 - s * 26.0, 0.0, 0.0));
				THi.Add(FVector(Xt - Rt * 0.3, Side * Rt * 1.05, Zt - 15.0));
				K.Spar(TLo[s], THi[s], P.RopeR * 0.75, P.RopeR * 0.75, 4, St.Tarred);
			}
			for (double Z = Rim.Z + 40.0; Z < Zt - 80.0; Z += 38.0)
			{
				for (int32 s = 0; s + 1 < NTs; ++s)
				{
					auto AtZ = [&](int32 i) { return FMath::Lerp(TLo[i], THi[i], (Z - TLo[i].Z) / (THi[i].Z - TLo[i].Z)); };
					K.Spar(AtZ(s), AtZ(s + 1), P.RopeR * 0.4, P.RopeR * 0.4, 3, St.Tarred);
				}
			}
			// Backstays from the topmast head (and the topgallant's) down to the channel's after end.
			const FVector Aft = Feet.Last() + FVector(-30.0, 0.0, 0.0);
			K.Spar(FVector(Xt, Side * Rt, Zt - 5.0), Aft, P.RopeR * 0.85, P.RopeR * 0.85, 4, St.Tarred);
			if (bSq)
			{
				K.Spar(FVector(Xt + Rt * 1.3, Side * Rt * 0.6, Deck + Hm * 0.97), Aft + FVector(-25.0, 0.0, 0.0), P.RopeR * 0.7, P.RopeR * 0.7, 4, St.Tarred);
			}
		}
	}
	// The stays: each mast's forward to the next mast (or the bowsprit and jib-boom), from the lower masthead, the topmast's and the topgallant's.
	for (int32 m = 0; m < P.NumMasts; ++m)
	{
		const double Mx = P.MastX(m), Deck = P.MastDeck(m), Hm = P.MastH[m], R0 = P.MastR(m);
		const FVector Lower(Mx + R0, 0.0, MastTop(m) - 10.0), Upper(Mx + R0 * 2.0, 0.0, TopmastTop(m) - 10.0), Gallant(Mx + R0 * 2.4, 0.0, Deck + Hm * 0.97);
		if (m == 0)
		{
			K.Spar(Lower, FMath::Lerp(P.BowBase, P.BowTip, 0.35) + FVector(0.0, 0.0, P.SparR * 0.6), P.RopeR * 1.4, P.RopeR * 1.4, 5, St.Tarred);
			K.Spar(Upper, P.BowTip + FVector(0.0, 0.0, P.SparR * 0.4), P.RopeR * 1.0, P.RopeR * 1.0, 5, St.Tarred);
			if (P.MastSquare[m])
			{
				K.Spar(Gallant, P.JibTip, P.RopeR * 0.7, P.RopeR * 0.7, 4, St.Tarred);
			}
		}
		else
		{
			const double Fx = P.MastX(m - 1), Fd = P.MastDeck(m - 1);
			K.Spar(Lower, FVector(Fx - P.MastR(m - 1) * 1.2, 0.0, FMath::Max(Fd + 80.0, Lower.Z - (Lower.X - Fx) * 1.4)), P.RopeR * 1.3, P.RopeR * 1.3, 5, St.Tarred);
			K.Spar(Upper, FVector(Fx, 0.0, MastTop(m - 1) + 20.0), P.RopeR * 0.9, P.RopeR * 0.9, 4, St.Tarred);
			if (P.MastSquare[m] && P.MastSquare[m - 1])
			{
				K.Spar(Gallant, FVector(Fx + P.MastR(m - 1) * 1.4, 0.0, TopmastTop(m - 1)), P.RopeR * 0.7, P.RopeR * 0.7, 4, St.Tarred);
			}
		}
	}

	// --- The bowsprit and jib-boom, the bobstay and the gammoning; the sprit topmast on the galleon's bowsprit end.
	{
		K.Spar(P.BowBase, P.BowTip, P.SparR * 0.95, P.SparR * 0.65, 10, St.Spar);
		const FVector Dir = (P.BowTip - P.BowBase).GetSafeNormal();
		K.Spar(P.BowTip - Dir * P.BowLen * 0.45 + FVector(0.0, 0.0, P.SparR * 0.75), P.JibTip, P.SparR * 0.45, P.SparR * 0.28, 8, St.Spar, true);
		K.Box(P.BowTip + FVector(0.0, 0.0, P.SparR * 0.3), FVector(P.SparR * 0.9, P.SparR * 0.8, P.SparR * 0.9), St.Dark);
		const FVector Gam = FMath::Lerp(P.BowBase, P.BowTip, 0.42);
		for (int32 g = 0; g < 4; ++g)
		{
			const FVector At = Gam + Dir * (g * 7.0);
			K.Spar(At - FVector(0.0, 0.0, P.SparR * 0.95), At + FVector(0.0, 0.0, P.SparR * 0.95), P.SparR * 0.98, P.SparR * 0.98, 10, St.Hemp);
		}
		K.Spar(FMath::Lerp(P.BowBase, P.BowTip, 0.7), FVector(H.X(1.0) + 10.0, 0.0, H.MaxBeamZ * 0.3), P.RopeR * 1.3, P.RopeR * 1.3, 5, St.Tarred);
		if (St.bSpritTopmast)
		{
			const FVector Foot = P.BowTip + FVector(0.0, 0.0, P.SparR * 0.8);
			K.Spar(Foot, Foot + FVector(0.0, 0.0, H.L * 0.12), P.SparR * 0.4, P.SparR * 0.22, 8, St.Spar, true);
			K.Box(Foot + FVector(0.0, 0.0, H.L * 0.06), FVector(P.SparR * 1.5, P.SparR * 1.5, 3.0), St.Dark);
		}
		// Catheads with the anchors hanging from them.
		for (double Side : { -1.0, 1.0 })
		{
			const double Ta = 0.91, Zc = H.Top(Ta) - 18.0, Hw = H.HalfAtZ(Ta, Zc);
			const double Al = FMath::Clamp(H.L * 0.05, 110.0, 250.0);
			K.Beam(FVector(H.X(Ta) - 20.0, Side * (Hw - 40.0), Zc), FVector(H.X(Ta) + 10.0, Side * (Hw + 55.0), Zc + 8.0), 14.0, 14.0, St.Dark);
			Anchor(K, FVector(H.X(Ta) + 8.0, Side * (Hw + 52.0), Zc - 12.0), FVector::ForwardVector, Al, St.Iron, St.Dark);
		}
	}

	// --- On deck: the hatches (gratings), the capstan, the bitts, the pumps, the wheel's barrel and the binnacle, the
	// galley chimney, the bell, and the boats on their chocks.
	{
		TArray<double> Hatches;
		for (int32 m = 0; m + 1 < P.NumMasts; ++m)
		{
			Hatches.Add((P.MastT[m] + P.MastT[m + 1]) * 0.5);
		}
		if (P.NumMasts == 1)
		{
			Hatches.Add(P.MastT[0] - 0.17);
			Hatches.Add(P.MastT[0] + 0.12);
		}
		const double Hx = FMath::Min(0.03 * H.L, 100.0), Hy = FMath::Min(H.B * 0.11, 85.0);
		TArray<double> HatchUsed;
		for (double T : Hatches)
		{
			if ((H.QuarterT > 0.0 && T < H.QuarterT + 0.03) || (H.ForeT < 1.0 && T > H.ForeT - 0.03) || FMath::Abs(T - P.WheelT) < 0.04)
			{
				continue;
			}
			HatchUsed.Add(T);
			const double Zd = H.DeckZ(T);
			K.Box(FVector(H.X(T), 0.0, Zd + 12.0), FVector(Hx, Hy, 12.0), St.Dark);
			K.Quad(FVector(H.X(T) - Hx + 7.0, -Hy + 7.0, Zd + 24.5), FVector(H.X(T) + Hx - 7.0, -Hy + 7.0, Zd + 24.5), FVector(H.X(T) + Hx - 7.0, Hy - 7.0, Zd + 24.5),
				FVector(H.X(T) - Hx + 7.0, Hy - 7.0, Zd + 24.5), FVector::UpVector, C(12, 10, 8, ESurf::Timber));
			for (int32 g = -3; g <= 3; ++g)
			{
				K.Box(FVector(H.X(T) + g * Hx * 0.27, 0.0, Zd + 25.0), FVector(2.2, Hy - 7.0, 1.8), St.Spar);
				K.Box(FVector(H.X(T), g * Hy * 0.27, Zd + 25.5), FVector(Hx - 7.0, 2.2, 1.8), St.Spar);
			}
			K.CBox(FVector(H.X(T), 0.0, Zd + 13.0), FVector(Hx, Hy, 13.0));
		}
		// The boats she carries: one midway between each pair of masts, on chocks over the hatch, where there is room.
		TArray<EOceanShipType> Carried;
		OceanShips::DeckBoats(Type, Carried);
		TArray<TPair<double, EOceanShipType>> OnDeck;
		for (int32 b = 0; b < Carried.Num() && b + 1 < P.NumMasts; ++b)
		{
			const FOceanShipSpec& Bs = OceanShips::Spec(Carried[b]);
			const double Tm = (P.MastT[b] + P.MastT[b + 1]) * 0.5;
			const double Half = Bs.LengthM * 50.0 / H.L;
			if (Half + 110.0 / H.L > FMath::Abs(P.MastT[b] - P.MastT[b + 1]) * 0.5 || (H.QuarterT > 0.0 && Tm - Half < H.QuarterT + 0.02)
				|| (H.ForeT < 1.0 && Tm + Half > H.ForeT - 0.02))
			{
				continue;
			}
			OnDeck.Emplace(Tm, Carried[b]);
		}
		for (const TPair<double, EOceanShipType>& Bt : OnDeck)
		{
			const FHull Bh(Bt.Value);
			const double Zd = H.DeckZ(Bt.Key);
			constexpr double Chock = 50.0;
			for (double Dx : { -0.28, 0.28 })
			{
				K.Box(FVector(H.X(Bt.Key) + Dx * Bh.L, 0.0, Zd + Chock * 0.5), FVector(10.0, Bh.B * 0.3, Chock * 0.5), St.Dark);
			}
			const FTransform Was = K.Xf;
			K.Xf = FTransform(FVector(H.X(Bt.Key), 0.0, Zd + Chock + Bh.D)) * Was;
			OpenBoat(K, Bh, StyleOf(Bt.Value), false);
			K.Xf = Was;
			K.CBox(FVector(H.X(Bt.Key), 0.0, Zd + (Chock + Bh.D + Bh.F) * 0.5), FVector(Bh.L * 0.45, Bh.B * 0.45, (Chock + Bh.D + Bh.F) * 0.5));
		}
		if (H.L >= 2800.0)
		{
			// The capstan where the deck is clearest of masts, hatches, boats and the castles' fronts.
			double Best = 0.4, BestGap = -1.0;
			for (double T = 0.12; T <= 0.85; T += 0.005)
			{
				double Gap = 1.0;
				for (int32 m = 0; m < P.NumMasts; ++m)
				{
					Gap = FMath::Min(Gap, FMath::Abs(T - P.MastT[m]));
				}
				for (double Ht : HatchUsed)
				{
					Gap = FMath::Min(Gap, FMath::Abs(T - Ht) - 0.025);
				}
				for (const TPair<double, EOceanShipType>& Bt : OnDeck)
				{
					Gap = FMath::Min(Gap, FMath::Abs(T - Bt.Key) - (OceanShips::Spec(Bt.Value).LengthM * 50.0 + 150.0) / H.L);
				}
				for (double Sx : Steps)
				{
					Gap = FMath::Min(Gap, FMath::Abs(T - Sx) - 0.08);
				}
				Gap = FMath::Min(Gap, FMath::Abs(T - P.WheelT) - 0.05);
				if (Gap > BestGap)
				{
					BestGap = Gap;
					Best = T;
				}
			}
			const FVector Cp(H.X(Best), 0.0, H.DeckZ(Best));
			K.Spar(Cp, Cp + FVector(0.0, 0.0, 85.0), 30.0, 25.0, 12, St.Dark, true);
			K.Spar(Cp + FVector(0.0, 0.0, 85.0), Cp + FVector(0.0, 0.0, 102.0), 42.0, 42.0, 12, St.Spar, true);
			for (int32 k = 0; k < 8; ++k)
			{
				const double A = k * PI / 4.0;
				K.Box(Cp + FVector(0.0, 0.0, 55.0) + FVector(FMath::Cos(A), FMath::Sin(A), 0.0) * 28.0, FVector(5.0, 3.0, 28.0), St.Spar, FQuat(FVector::UpVector, A));
			}
			// Two bars shipped in it, ready to heave on.
			for (int32 k = 0; k < 2; ++k)
			{
				const double A = k * HALF_PI + 0.3;
				K.Spar(Cp + FVector(0.0, 0.0, 94.0) - FVector(FMath::Cos(A), FMath::Sin(A), 0.0) * 160.0, Cp + FVector(0.0, 0.0, 94.0) + FVector(FMath::Cos(A), FMath::Sin(A), 0.0) * 160.0,
					4.0, 4.0, 6, St.Spar);
			}
			K.CCapsule(Cp, Cp + FVector(0.0, 0.0, 100.0), 42.0);
		}
		// The riding bitts aft of the foremast: two posts and a crosspiece.
		if (P.NumMasts > 0 && H.L >= 2400.0)
		{
			const double Tb = P.MastT[0] - 0.045;
			const double Zd = H.DeckZ(Tb);
			for (double Sd : { -1.0, 1.0 })
			{
				K.Box(FVector(H.X(Tb), Sd * 40.0, Zd + 55.0), FVector(11.0, 11.0, 55.0), St.Dark);
			}
			K.Box(FVector(H.X(Tb) + 12.0, 0.0, Zd + 75.0), FVector(6.0, 60.0, 9.0), St.Dark);
			K.CBox(FVector(H.X(Tb), 0.0, Zd + 55.0), FVector(13.0, 52.0, 55.0));
		}
		// The pumps by the mainmast.
		if (P.NumMasts > 1)
		{
			const int32 Main = 1;
			const double Tp = P.MastT[Main] - 0.035;
			const double Zd = H.DeckZ(Tp);
			for (double Sd : { -1.0, 1.0 })
			{
				const FVector Pp(H.X(Tp), Sd * H.B * 0.12, Zd);
				K.Spar(Pp, Pp + FVector(0.0, 0.0, 95.0), 11.0, 10.0, 8, St.Dark, true);
				K.Spar(Pp + FVector(0.0, 0.0, 90.0), Pp + FVector(60.0, 0.0, 115.0), 3.0, 2.5, 6, St.Spar);
			}
		}
		// The wheel's barrel (the wheel itself is a part of its own) and the binnacle before it.
		const FLayout& Lay = Layout(Type);
		{
			const double Zd = H.DeckZ(P.WheelT);
			const FVector Wc = Lay.Wheel;
			const double Ws = Lay.WheelScale;
			// The axle runs forward from the wheel through two standards, with the barrel the tiller ropes wind on between them.
			const double Fwd = 100.0 * Ws;
			K.Spar(Wc + FVector(10.0, 0.0, 0.0), Wc + FVector(Fwd + 14.0, 0.0, 0.0), 4.0, 4.0, 8, St.Iron, true);
			K.Spar(Wc + FVector(22.0, 0.0, 0.0), Wc + FVector(Fwd - 8.0, 0.0, 0.0), 15.0 * Ws, 15.0 * Ws, 12, St.Dark, true);
			for (double Dx : { 12.0, Fwd + 4.0 })
			{
				K.Box(FVector(Wc.X + Dx, 0.0, (Zd + Wc.Z) * 0.5), FVector(6.0, 9.0, (Wc.Z - Zd) * 0.5 + 6.0), St.Dark);
				K.Box(FVector(Wc.X + Dx, 0.0, Zd + 4.0), FVector(10.0, 26.0 * Ws, 4.0), St.Dark);
			}
			K.CBox(FVector(Wc.X + (Fwd + 16.0) * 0.5, 0.0, (Zd + Wc.Z) * 0.5), FVector((Fwd + 10.0) * 0.5, 20.0 * Ws, (Wc.Z - Zd) * 0.5));
			const FVector Bn(Wc.X + Fwd + 75.0, 0.0, Zd);
			K.Box(Bn + FVector(0.0, 0.0, 50.0), FVector(26.0, 34.0, 50.0), St.Dark);
			K.Box(Bn + FVector(0.0, 0.0, 104.0), FVector(28.0, 36.0, 4.0), St.Trim);
			K.Spar(Bn + FVector(0.0, 0.0, 108.0), Bn + FVector(0.0, 0.0, 122.0), 14.0, 10.0, 8, St.Glass, true);
			K.CBox(Bn + FVector(0.0, 0.0, 55.0), FVector(26.0, 34.0, 55.0));
			// The steering ropes from the barrel down through the deck.
			for (double Sd : { -1.0, 1.0 })
			{
				K.Spar(Wc + FVector(Fwd * 0.5, Sd * 13.0 * Ws, -6.0), FVector(Wc.X + Fwd * 0.5 + Sd * 20.0, Sd * 30.0 * Ws, Zd), 1.2, 1.2, 4, St.Hemp);
			}
		}
		// The galley chimney and the bell, forward.
		if (P.NumMasts > 0)
		{
			const double Tg = FMath::Min(P.MastT[0] + 0.06, 0.88);
			const double Zd = H.DeckZ(Tg);
			K.Spar(FVector(H.X(Tg), H.B * 0.1, Zd), FVector(H.X(Tg), H.B * 0.1, Zd + 150.0), 13.0, 11.0, 8, St.Iron);
			K.Spar(FVector(H.X(Tg), H.B * 0.1, Zd + 150.0), FVector(H.X(Tg) - 18.0, H.B * 0.1, Zd + 175.0), 11.0, 11.0, 8, St.Iron, true);
			if (H.ForeT < 1.0)
			{
				const FVector Bell(H.X(H.ForeT) + 25.0, 0.0, H.DeckZ(H.ForeT + 0.001));
				for (double Sd : { -1.0, 1.0 })
				{
					K.Box(Bell + FVector(0.0, Sd * 32.0, 60.0), FVector(6.0, 6.0, 60.0), St.Spar);
				}
				K.Box(Bell + FVector(0.0, 0.0, 124.0), FVector(14.0, 40.0, 6.0), St.Upper);
				K.Spar(Bell + FVector(0.0, 0.0, 112.0), Bell + FVector(0.0, 0.0, 82.0), 9.0, 17.0, 12, St.Gilt, true);
			}
		}
	}
	return Model;
}

// ----------------------------------------------------------------------------------------------------
// Rigs: yards and sails, each in its mast's frame
// ----------------------------------------------------------------------------------------------------

FProcModel BuildRig(EOceanShipType Type, int32 RigIndex, ESailSet Sails)
{
	FProcModel Model;
	FMesh K(Model);
	const FHull H(Type);
	const FPlan P(H);
	const FStyle& St = P.St;
	TArray<FRigDef> Rigs;
	RigsOf(Type, Rigs);
	if (!Rigs.IsValidIndex(RigIndex) || !P.MastT.IsValidIndex(Rigs[RigIndex].Mast))
	{
		return Model;
	}
	const FRigDef Def = Rigs[RigIndex];
	const int32 m = Def.Mast;
	const double Hm = P.MastH[m], R0 = P.MastR(m);
	const double Lower = P.LowerHead(m), Topmast = P.TopmastHead(m);
	const double YardR = FMath::Max(P.SparR * 0.55, 5.0);
	const double Rf = FMath::Clamp(P.SparR * 0.8, 9.0, 24.0);
	const FColor Canvas = St.Canvas;
	// The deck at the mast's foot is the origin; how high the deck's rail is there (the courses stop above it).
	const double Rail = H.Top(P.MastT[m]) - H.DeckZ(P.MastT[m]);

	/** A yard across the mast at Z, HalfLen each side, Fx before the mast; its footrope; its sail furled on it if bFurl. */
	auto Yard = [&](double Z, double HalfLen, double Fx, double R, bool bFurl)
	{
		K.Spar(FVector(Fx, -HalfLen, Z), FVector(Fx, 0.0, Z), R * 0.55, R, 10, St.Spar, true);
		K.Spar(FVector(Fx, 0.0, Z), FVector(Fx, HalfLen, Z), R, R * 0.55, 10, St.Spar, true);
		K.Box(FVector(Fx - R * 0.6, 0.0, Z), FVector(R * 0.9, R * 1.4, R * 0.9), St.Dark); // the slings and parrel
		for (double S : { -1.0, 1.0 })
		{
			K.Hang(FVector(Fx + R * 0.4, S * HalfLen * 0.92, Z - R), FVector(Fx + R * 0.4, S * R * 2.0, Z - R), 45.0, 1.1, St.Tarred, 5);
		}
		if (bFurl)
		{
			K.Furl(FVector(Fx + R * 0.3, -HalfLen * 0.9, Z + R * 0.9), FVector(Fx + R * 0.3, HalfLen * 0.9, Z + R * 0.9), Rf, Canvas, St.Hemp);
		}
	};

	switch (Def.Kind)
	{
	case ERig::Square:
	{
		// Course, topsail and topgallant, each on its yard, narrower going up. Half sail: the topsail alone.
		const double Zy[3] = { Lower - 30.0, Topmast - 50.0, Hm * 0.95 };
		const double Hl[3] = { H.B * 1.0, H.B * 0.76, H.B * 0.5 };
		const double Fx = R0 * 1.8 + YardR;
		const double CourseFoot = FMath::Max(Rail + 160.0, Hm * 0.12);
		for (int32 k = 0; k < 3; ++k)
		{
			const bool bSet = Sails == ESailSet::Full || (Sails == ESailSet::Half && k == 1);
			const double Fxk = Fx + k * R0 * 0.3;
			Yard(Zy[k], Hl[k], Fxk, YardR * (1.0 - 0.18 * k), !bSet);
			if (!bSet)
			{
				continue;
			}
			const double Zt = Zy[k] - YardR;
			const double Zb = k == 0 ? CourseFoot : Zy[k - 1] + YardR * 1.5;
			const double Wt = Hl[k] * 0.94, Wb = k == 0 ? Hl[0] * 0.98 : Hl[k - 1] * 0.92;
			const double Belly = 0.12 * (Wt + Wb);
			K.Sail(FVector(Fxk + 6.0, -Wb, Zb), FVector(Fxk + 6.0, Wb, Zb), FVector(Fxk + 4.0, Wt, Zt), FVector(Fxk + 4.0, -Wt, Zt), FVector(Belly, 0.0, 0.0), Canvas, true);
			// The sheets and clewlines from the clews.
			for (double S : { -1.0, 1.0 })
			{
				const FVector Clew(Fxk + 6.0 + Belly * 0.25, S * Wb, Zb);
				if (k == 0)
				{
					K.Spar(Clew, Clew + FVector(-H.B * 0.5, S * -H.B * 0.15, -FMath::Max(Zb - Rail, 50.0)), 1.4, 1.4, 4, St.Hemp);
				}
				K.Spar(Clew, FVector(Fxk, S * Hl[k] * 0.45, Zt), 1.0, 1.0, 3, St.Hemp);
			}
		}
		break;
	}
	case ERig::Topsail:
	{
		// A square topsail high on a fore-and-aft (or lateen) mast, sheeted to a spreading yard at the crosstrees.
		const double Zs = Lower + 10.0, Zy = Hm * 0.9;
		const double Hs = H.B * 0.55, Hy = H.B * 0.42;
		const double Fx = R0 * 1.4 + YardR * 0.8 + (P.MastSquare[m] ? R0 * 1.4 : 0.0);
		K.Spar(FVector(Fx, -Hs, Zs), FVector(Fx, Hs, Zs), YardR * 0.6, YardR * 0.6, 8, St.Spar, true);
		const bool bSet = Sails != ESailSet::Furled;
		Yard(Zy, Hy, Fx, YardR * 0.8, !bSet);
		if (bSet)
		{
			K.Sail(FVector(Fx + 6.0, -Hs * 0.95, Zs + YardR), FVector(Fx + 6.0, Hs * 0.95, Zs + YardR), FVector(Fx + 4.0, Hy * 0.94, Zy - YardR), FVector(Fx + 4.0, -Hy * 0.94, Zy - YardR),
				FVector(0.12 * (Hs + Hy), 0.0, 0.0), Canvas, true);
		}
		break;
	}
	case ERig::Gaff:
	{
		// A gaff mainsail: up the mast on its hoops, out along the boom and up to the gaff's peak; a gaff topsail over it.
		const double Room = P.MastX(m) - H.X(0.0);
		const double Next = m + 1 < P.NumMasts ? P.MastX(m) - P.MastX(m + 1) - 120.0 : Room + H.L * 0.08;
		const double Boom = FMath::Min(FMath::Min(0.44 * H.L, Next), Room + H.L * 0.1);
		const double Zb = FMath::Max(Rail + 95.0, 190.0);
		const double Zg = Lower - 40.0;
		const double Gaff = Boom * 0.62;
		const double Peak = FMath::DegreesToRadians(30.0);
		const double Xm = -R0 - 4.0;
		// Half sail: two reefs taken in (the gaff lowered a third of the way); furled: the gaff down on the boom.
		const double Zthroat = Sails == ESailSet::Full ? Zg : (Sails == ESailSet::Half ? Zb + (Zg - Zb) * 0.62 : Zb + 70.0);
		const double PeakAng = Sails == ESailSet::Furled ? FMath::DegreesToRadians(8.0) : Peak;
		const FVector Tack(Xm, 0.0, Zb + YardR), Clew(Xm - Boom * 0.97, 0.0, Zb + YardR + 10.0);
		const FVector Throat(Xm, 0.0, Zthroat - YardR), PeakP = Throat + FVector(-FMath::Cos(PeakAng), 0.0, FMath::Sin(PeakAng)) * Gaff * 0.97;
		K.Spar(FVector(Xm, 0.0, Zb), FVector(Xm - Boom, 0.0, Zb), YardR, YardR * 0.75, 10, St.Spar, true);
		K.Spar(FVector(Xm, 0.0, Zthroat), FVector(Xm, 0.0, Zthroat) + FVector(-FMath::Cos(PeakAng), 0.0, FMath::Sin(PeakAng)) * Gaff, YardR * 0.85, YardR * 0.6, 10, St.Spar, true);
		// The jaws round the mast.
		for (double Z : { Zb, Zthroat })
		{
			for (double S : { -1.0, 1.0 })
			{
				K.Box(FVector(Xm + R0 * 0.5, S * (R0 + 4.0), Z), FVector(R0 * 0.8, 3.0, YardR * 0.8), St.Dark);
			}
		}
		// The sheet from the boom's end down to the taffrail (or the deck), and the topping lift to the masthead.
		K.Spar(FVector(Xm - Boom * 0.9, 0.0, Zb), FVector(Xm - Boom * 0.9, 0.0, -Rail * 0.0 + 30.0), 1.6, 1.6, 4, St.Hemp);
		K.Spar(FVector(Xm - Boom * 0.98, 0.0, Zb), FVector(Xm, 0.0, Topmast * 0.98), 1.2, 1.2, 4, St.Hemp);
		if (Sails == ESailSet::Furled)
		{
			K.Furl(Tack + FVector(-20.0, 0.0, YardR * 0.6), Clew + FVector(20.0, 0.0, YardR * 0.6), Rf * 1.1, Canvas, St.Hemp);
		}
		else
		{
			K.Sail(Tack, Clew, PeakP, Throat, FVector(0.0, -0.07 * Boom, 0.0), Canvas, false);
			// The hoops on the luff.
			for (double Z = Tack.Z + 50.0; Z < Throat.Z; Z += 70.0)
			{
				K.Spar(FVector(0.0, 0.0, Z - 2.0), FVector(0.0, 0.0, Z + 2.0), R0 + 3.0, R0 + 3.0, 10, St.Dark);
			}
			if (Sails == ESailSet::Half)
			{
				// The reefed foot: a row of points along it.
				for (int32 k = 1; k < 10; ++k)
				{
					const FVector At = FMath::Lerp(Tack, Clew, k / 10.0) + FVector(0.0, 0.0, 6.0);
					K.Spar(At + FVector(0.0, -6.0, 0.0), At + FVector(0.0, 6.0, -8.0), 0.8, 0.8, 3, St.Hemp);
				}
			}
		}
		if (Sails == ESailSet::Full)
		{
			// The gaff topsail, between the gaff and the topmast head.
			const FVector Head(Xm + R0 * 0.5, 0.0, Topmast * 0.97);
			K.Sail(Throat + FVector(-15.0, 0.0, YardR * 2.0), PeakP + FVector(10.0, 0.0, YardR * 2.0), Head, Head, FVector(0.0, -0.04 * Boom, 0.0), Canvas, false, 5);
		}
		break;
	}
	case ERig::Lateen:
	{
		// One long slanting yard, low forward and high aft, slung at the lower masthead, with a triangle of sail under it.
		const double Zs = Lower * 0.86;
		const FVector Sling(R0 * 1.6, 0.0, Zs);
		const FVector Fore = Sling + FVector(0.15 * H.L, 0.0, -Zs * 0.55), Aft = Sling + FVector(-0.2 * H.L, 0.0, Hm * 0.36);
		K.Spar(Fore, Sling, YardR * 0.55, YardR * 0.85, 10, St.Spar, true);
		K.Spar(Sling, Aft, YardR * 0.85, YardR * 0.45, 10, St.Spar, true);
		K.Box(Sling, FVector(R0 * 1.3, R0 * 1.3, R0 * 0.8), St.Dark);
		if (Sails == ESailSet::Furled)
		{
			K.Furl(FMath::Lerp(Fore, Aft, 0.04) - FVector(0.0, 0.0, YardR * 1.5), FMath::Lerp(Fore, Aft, 0.96) - FVector(0.0, 0.0, YardR * 1.5), Rf, Canvas, St.Hemp);
		}
		else
		{
			const double Brail = Sails == ESailSet::Half ? 0.6 : 1.0;
			const FVector Clew = FMath::Lerp(FMath::Lerp(Fore, Aft, 0.6), FVector(-0.17 * H.L, 0.0, FMath::Max(Rail + 90.0, 160.0)), Brail);
			K.Sail(Fore - FVector(0.0, 0.0, YardR), Clew, Aft - FVector(0.0, 0.0, YardR), Aft - FVector(0.0, 0.0, YardR), FVector(0.0, -0.06 * H.L * Brail, 0.0), Canvas, false);
			K.Spar(Clew, FVector(Clew.X - 60.0, 0.0, 40.0), 1.4, 1.4, 4, St.Hemp);
		}
		break;
	}
	case ERig::Lug:
	{
		// A boat's lugsail: its yard slung near the masthead, the sail down to the gunwale.
		const double Hb = Hm;
		// The mast itself (the boat's hull has none), from the floorboards up, and its halyard.
		K.Spar(FVector(0.0, 0.0, -4.0), FVector(0.0, 0.0, Hb), 5.5, 3.2, 8, St.Spar, true);
		K.Spar(FVector(2.0, 3.0, Hb * 0.97), FVector(6.0, 4.0, 30.0), 0.9, 0.9, 4, St.Hemp);
		const FVector Y0(H.L * 0.12, 0.0, Hb * 0.78), Y1(-H.L * 0.38, 0.0, Hb * 0.98);
		K.Spar(Y0, Y1, 3.5, 3.0, 6, St.Spar, true);
		if (Sails == ESailSet::Furled)
		{
			K.Furl(Y0 + FVector(-H.L * 0.03, 0.0, -9.0), Y1 + FVector(H.L * 0.03, 0.0, -9.0), 9.0, Canvas, St.Hemp);
		}
		else
		{
			const double Foot = Sails == ESailSet::Half ? Hb * 0.4 : H.F * 0.4 + 10.0;
			K.Sail(FVector(H.L * 0.1, 0.0, Foot), FVector(-H.L * 0.42, 0.0, Foot + 10.0), Y1 - FVector(0.0, 0.0, 4.0), Y0 - FVector(0.0, 0.0, 4.0), FVector(0.0, -0.06 * H.L, 0.0), Canvas, false, 4);
		}
		break;
	}
	}
	return Model;
}

// ----------------------------------------------------------------------------------------------------
// Headsails (in the hull's frame, drawn for a wind from starboard: bellied out to port)
// ----------------------------------------------------------------------------------------------------

FProcModel BuildHeadsails(EOceanShipType Type, ESailSet Sails)
{
	FProcModel Model;
	FMesh K(Model);
	const FHull H(Type);
	const FPlan P(H);
	const FStyle& St = P.St;
	if (H.bBoat || P.NumMasts == 0)
	{
		return Model;
	}
	const double Mx = P.MastX(0), Deck = P.MastDeck(0), Hm = P.MastH[0], R0 = P.MastR(0);
	const FVector LowerHead(Mx + R0, 0.0, Deck + P.LowerHead(0) - 10.0), TopHead(Mx + R0 * 2.0, 0.0, Deck + P.TopmastHead(0) - 10.0);
	const FVector GallantHead(Mx + R0 * 2.4, 0.0, Deck + Hm * 0.97);
	const FVector StayFoot = FMath::Lerp(P.BowBase, P.BowTip, 0.35) + FVector(0.0, 0.0, P.SparR * 0.6);
	const FVector Lee(0.0, -1.0, 0.0);
	const double Rf = FMath::Clamp(P.SparR * 0.6, 7.0, 18.0);
	auto Jib = [&](const FVector& Tack, const FVector& StayTop, double Up, double ClewBack, double ClewZ, double Out)
	{
		const FVector Head = FMath::Lerp(Tack, StayTop, Up);
		const FVector Clew(Tack.X - ClewBack, -Out, ClewZ);
		K.Sail(Tack, Clew, Head, Head, Lee * ((Clew - Tack).Size() * 0.09), St.Canvas, false, 6);
		K.Spar(Clew, Clew + FVector(-H.L * 0.08, -H.B * 0.25, -FMath::Max(ClewZ - H.Top(0.9) - 20.0, 30.0)), 1.3, 1.3, 4, St.Hemp);
	};
	const bool bSquareFore = P.MastSquare[0];
	if (Sails != ESailSet::Furled)
	{
		// The fore staysail and the jib (and the flying jib, out on the jib-boom).
		Jib(StayFoot, LowerHead, 0.72, (StayFoot.X - Mx) * 0.62, H.DeckZ(0.85) + 230.0, H.B * 0.16);
		Jib(P.BowTip + FVector(0.0, 0.0, P.SparR * 0.4), TopHead, 0.78, (P.BowTip.X - Mx) * 0.55, H.DeckZ(0.9) + 280.0, H.B * 0.2);
	}
	else
	{
		K.Furl(FMath::Lerp(StayFoot, LowerHead, 0.02), FMath::Lerp(StayFoot, LowerHead, 0.14), Rf, St.Canvas, St.Hemp);
		const FVector Dir = (P.JibTip - P.BowTip).GetSafeNormal();
		K.Furl(P.BowTip + FVector(0.0, 0.0, P.SparR * 0.9), P.BowTip + Dir * ((P.JibTip - P.BowTip).Size() * 0.55) + FVector(0.0, 0.0, P.SparR * 0.6), Rf * 0.8, St.Canvas, St.Hemp);
	}
	if (Sails == ESailSet::Full && (P.St.bFlyingJib || bSquareFore))
	{
		Jib(P.JibTip, GallantHead, 0.8, (P.JibTip.X - Mx) * 0.4, H.DeckZ(0.95) + 520.0, H.B * 0.2);
	}
	if (St.bSpritsail)
	{
		// The spritsail, hung from its yard under the bowsprit; the sprit topsail on the galleon's sprit topmast.
		const FVector Yc = FMath::Lerp(P.BowBase, P.BowTip, 0.78) - FVector(0.0, 0.0, P.SparR * 1.6);
		const double Hl = H.B * 0.42;
		const double YR = FMath::Max(P.SparR * 0.4, 5.0);
		K.Spar(Yc - FVector(0.0, Hl, 0.0), Yc + FVector(0.0, Hl, 0.0), YR * 0.6, YR * 0.6, 8, St.Spar, true);
		K.Spar(Yc, Yc + FVector(0.0, 0.0, P.SparR * 1.4), 2.5, 2.5, 4, St.Hemp);
		if (Sails == ESailSet::Full)
		{
			const double Drop = FMath::Clamp(Yc.Z - H.MaxBeamZ - 140.0, 120.0, H.B * 0.45);
			K.Sail(Yc + FVector(10.0, -Hl * 1.05, -Drop), Yc + FVector(10.0, Hl * 1.05, -Drop), Yc + FVector(4.0, Hl * 0.95, -YR), Yc + FVector(4.0, -Hl * 0.95, -YR),
				FVector(0.15 * Hl, 0.0, 0.0), St.Canvas, true, 5);
		}
		else
		{
			K.Furl(Yc + FVector(4.0, -Hl * 0.9, YR), Yc + FVector(4.0, Hl * 0.9, YR), Rf, St.Canvas, St.Hemp);
		}
		if (St.bSpritTopmast)
		{
			const FVector Foot = P.BowTip + FVector(0.0, 0.0, P.SparR * 0.8);
			const double Hs = H.L * 0.12;
			const FVector Ys = Foot + FVector(R0 * 0.6, 0.0, Hs * 0.92);
			const double Hl2 = H.B * 0.22;
			K.Spar(Ys - FVector(0.0, Hl2, 0.0), Ys + FVector(0.0, Hl2, 0.0), YR * 0.45, YR * 0.45, 8, St.Spar, true);
			if (Sails == ESailSet::Full)
			{
				K.Sail(Foot + FVector(R0 * 0.8, -Hl2 * 1.2, Hs * 0.12), Foot + FVector(R0 * 0.8, Hl2 * 1.2, Hs * 0.12), Ys + FVector(4.0, Hl2 * 0.95, -YR), Ys + FVector(4.0, -Hl2 * 0.95, -YR),
					FVector(0.12 * Hl2, 0.0, 0.0), St.Canvas, true, 4);
			}
			else
			{
				K.Furl(Ys + FVector(4.0, -Hl2 * 0.9, YR), Ys + FVector(4.0, Hl2 * 0.9, YR), Rf * 0.7, St.Canvas, St.Hemp);
			}
		}
	}
	return Model;
}

// ----------------------------------------------------------------------------------------------------
// Flags, the wheel and the tiller
// ----------------------------------------------------------------------------------------------------

FProcModel BuildFlag(bool bPirate)
{
	FProcModel Model;
	FMesh K(Model);
	constexpr double Len = 100.0, Hgt = 66.0;
	constexpr int32 Nu = 10;
	// The cloth flies out along -X with a ripple in it.
	auto At = [&](double U, double V)
	{
		const double Ripple = 7.0 * U * FMath::Sin(U * 2.6 * PI + 0.6) + 2.0 * U * FMath::Sin(V * PI * 1.2 + U * 7.0);
		return FVector(-U * Len, Ripple, -V * Hgt + 3.0 * U);
	};
	auto Patch = [&](double U0, double U1, double V0, double V1, const FColor& Col, double Lift)
	{
		const int32 N = FMath::Max(1, FMath::RoundToInt32((U1 - U0) * Nu));
		for (int32 i = 0; i < N; ++i)
		{
			const double Ua = FMath::Lerp(U0, U1, double(i) / N), Ub = FMath::Lerp(U0, U1, double(i + 1) / N);
			for (double Face : { -1.0, 1.0 })
			{
				const FVector Off(0.0, Face * Lift, 0.0);
				K.Quad(At(Ua, V0) + Off, At(Ub, V0) + Off, At(Ub, V1) + Off, At(Ua, V1) + Off, FVector(0.0, Face, 0.0), Col);
			}
		}
	};
	const FColor Cloth = bPirate ? C(14, 13, 12, ESurf::Cloth) : C(170, 30, 26, ESurf::Cloth);
	Patch(0.0, 1.0, 0.0, 1.0, Cloth, 0.0);
	if (bPirate)
	{
		// A skull and crossbones, on both faces.
		const FColor Bone = C(236, 232, 220, ESurf::Cloth);
		Patch(0.42, 0.58, 0.22, 0.42, Bone, 0.4);   // the skull
		Patch(0.45, 0.55, 0.42, 0.5, Bone, 0.4);    // its jaw
		Patch(0.455, 0.485, 0.3, 0.34, Cloth, 0.8); // the eyes
		Patch(0.515, 0.545, 0.3, 0.34, Cloth, 0.8);
		for (int32 b = 0; b < 2; ++b)
		{
			// The crossed bones: short slanting steps of white.
			for (int32 k = 0; k < 8; ++k)
			{
				const double U = 0.32 + k * 0.045;
				const double V = b == 0 ? 0.56 + k * 0.035 : 0.84 - k * 0.035;
				Patch(U, U + 0.05, V, V + 0.05, Bone, 0.4);
			}
		}
	}
	else
	{
		// The red ensign: the union in its upper canton (a blue field, the white saltire, the red cross on white).
		const FColor Blue = C(24, 34, 92, ESurf::Cloth), White = C(236, 232, 222, ESurf::Cloth), Red = C(186, 30, 30, ESurf::Cloth);
		Patch(0.0, 0.48, 0.0, 0.5, Blue, 0.4);
		for (int32 k = 0; k < 6; ++k)
		{
			const double U = k * 0.08, V0 = k * 0.083;
			Patch(U, U + 0.08, V0, V0 + 0.09, White, 0.6);
			Patch(U, U + 0.08, 0.41 - V0, 0.5 - V0, White, 0.6);
		}
		Patch(0.0, 0.48, 0.19, 0.31, White, 0.8);
		Patch(0.19, 0.29, 0.0, 0.5, White, 0.8);
		Patch(0.0, 0.48, 0.22, 0.28, Red, 1.0);
		Patch(0.21, 0.27, 0.0, 0.5, Red, 1.0);
	}
	// The halyard's toggle at the hoist.
	K.Spar(FVector(1.0, 0.0, 4.0), FVector(1.0, 0.0, -Hgt - 4.0), 0.8, 0.8, 4, C(150, 124, 86, ESurf::Timber));
	return Model;
}

FProcModel BuildWheel()
{
	FProcModel Model;
	FMesh K(Model);
	const FColor Wood = C(122, 78, 42, ESurf::Timber), Brass = C(214, 170, 80, ESurf::Iron);
	constexpr double Rw = 62.0;
	for (int32 k = 0; k < 24; ++k)
	{
		const double A0 = k * PI / 12.0, A1 = (k + 1) * PI / 12.0;
		for (double Dx : { -2.5, 2.5 })
		{
			K.Spar(FVector(Dx, FMath::Cos(A0) * Rw, FMath::Sin(A0) * Rw), FVector(Dx, FMath::Cos(A1) * Rw, FMath::Sin(A1) * Rw), 2.4, 2.4, 5, Wood);
		}
	}
	for (int32 k = 0; k < 8; ++k)
	{
		const double A = k * PI / 4.0;
		const FVector Dir(0.0, FMath::Cos(A), FMath::Sin(A));
		K.Spar(Dir * 8.0, Dir * Rw, 2.6, 2.0, 6, Wood);
		// The handles beyond the rim.
		K.Spar(Dir * Rw, Dir * (Rw + 9.0), 2.4, 2.6, 6, Wood);
		K.Spar(Dir * (Rw + 9.0), Dir * (Rw + 19.0), 2.6, 1.8, 6, Wood, true);
	}
	K.Spar(FVector(-9.0, 0.0, 0.0), FVector(9.0, 0.0, 0.0), 10.0, 10.0, 12, Wood, true);
	K.Spar(FVector(9.0, 0.0, 0.0), FVector(11.0, 0.0, 0.0), 6.0, 6.0, 10, Brass, true);
	return Model;
}

FProcModel BuildTiller()
{
	FProcModel Model;
	FMesh K(Model);
	const FColor Wood = C(132, 92, 54, ESurf::Timber);
	K.Spar(FVector(0.0, 0.0, 0.0), FVector(55.0, 0.0, 9.0), 4.5, 3.6, 8, Wood);
	K.Spar(FVector(55.0, 0.0, 9.0), FVector(100.0, 0.0, 14.0), 3.6, 2.6, 8, Wood, true);
	K.Box(FVector(-2.0, 0.0, -6.0), FVector(6.0, 5.0, 8.0), C(64, 46, 32, ESurf::Timber));
	return Model;
}

// ----------------------------------------------------------------------------------------------------
// The kit, for the wrecks
// ----------------------------------------------------------------------------------------------------

namespace Kit
{
void Planking(FProcModel& M, const FHull& H, const FTransform& Xf, double T0, double T1, const FColor& Col, TFunctionRef<bool(double, double, double)> Keep, bool bInside)
{
	FMesh K(M);
	K.Xf = Xf;
	for (double Side : { -1.0, 1.0 })
	{
		Skin(K, H, T0, T1, [&](double T) { return H.Keel(T); }, [&](double T) { return H.Top(T); }, Side, Col, bInside ? 7.0 : 0.0, bInside, 36, 16, Keep);
	}
}

void Frames(FProcModel& M, const FHull& H, const FTransform& Xf, double T0, double T1, double Spacing, const FColor& Col, TFunctionRef<bool(double)> Keep)
{
	FMesh K(M);
	K.Xf = Xf;
	const int32 N = FMath::Max(1, FMath::RoundToInt32((T1 - T0) * H.L / Spacing));
	for (int32 i = 0; i <= N; ++i)
	{
		const double T = FMath::Lerp(T0, T1, double(i) / N);
		if (!Keep(T))
		{
			continue;
		}
		// A rib up each side from the keel to the top timber (some broken off short).
		const double Top = H.Top(T) - (i % 3 == 1 ? (H.Top(T) - H.Keel(T)) * 0.35 : 0.0);
		for (double Side : { -1.0, 1.0 })
		{
			FVector Prev(H.X(T), 0.0, H.Keel(T) + 8.0);
			for (int32 j = 1; j <= 7; ++j)
			{
				const double Z = FMath::Lerp(H.Keel(T) + 8.0, Top, j / 7.0);
				const FVector Pt(H.X(T), Side * FMath::Max(H.HalfAtZ(T, Z) - 9.0, 0.0), Z);
				K.Beam(Prev, Pt, 14.0, 16.0, Col);
				Prev = Pt;
			}
		}
	}
	// The keelson along the middle.
	K.Beam(FVector(H.X(T0), 0.0, H.Keel(T0) + 14.0), FVector(H.X(T1), 0.0, H.Keel(T1) + 14.0), 22.0, 20.0, Col);
}

void Cannon(FProcModel& M, const FTransform& Xf, double Length, const FColor& IronC, bool bCarriage)
{
	FMesh K(M);
	K.Xf = Xf;
	const double R = Length * 0.055;
	DrawCannon(K, FVector(0.0, 0.0, bCarriage ? R * 3.5 : R * 1.3), FVector::ForwardVector, Length, R, bCarriage, 0.0, IronC, C(92, 58, 38, ESurf::Timber));
}

void Barrel(FProcModel& M, const FTransform& Xf, double Height, const FColor& Wood)
{
	FMesh K(M);
	K.Xf = Xf;
	DrawCask(K, Height, Height * 0.36, Wood, C(46, 40, 34, ESurf::Iron));
}

void Chest(FProcModel& M, const FTransform& Xf, double Size, const FColor& Wood, bool bOpen)
{
	FMesh K(M);
	K.Xf = Xf;
	DrawChest(K, Size, Wood, C(46, 40, 34, ESurf::Iron), bOpen);
}

void Spar(FProcModel& M, const FVector& A, const FVector& B, double RA, double RB, int32 Sides, const FColor& Col, bool bCaps)
{
	FMesh K(M);
	K.Spar(A, B, RA, RB, Sides, Col, bCaps);
}

void Box(FProcModel& M, const FTransform& Xf, const FVector& Extent, const FColor& Col)
{
	FMesh K(M);
	K.Xf = Xf;
	K.Box(FVector::ZeroVector, Extent, Col);
}

void CollideBox(FProcModel& M, const FTransform& Xf, const FVector& Extent)
{
	FMesh K(M);
	K.Xf = Xf;
	K.CBox(FVector::ZeroVector, Extent);
}
}
}
