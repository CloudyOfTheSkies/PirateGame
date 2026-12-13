#include "OceanShips.h"

#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

// ----------------------------------------------------------------------------------------------------
// The kinds of ship
// ----------------------------------------------------------------------------------------------------

namespace OceanShips
{
	static TArray<FOceanShipSpec> MakeSpecs()
	{
		TArray<FOceanShipSpec> Out;
		auto Add = [&Out](EOceanShipType Type, const TCHAR* Name, const TCHAR* Text) -> FOceanShipSpec&
		{
			FOceanShipSpec& S = Out.AddDefaulted_GetRef();
			S.Type = Type;
			S.Name = Name;
			S.Description = Text;
			return S;
		};
		{
			FOceanShipSpec& S = Add(EOceanShipType::Sloop, TEXT("Sloop"),
				TEXT("A single mast with a big fore-and-aft mainsail and headsails. Fast and nimble, she slips through shallow water where bigger, faster navy ships cannot follow."));
			S.TopSpeedKnots = 12.f; S.TurnDegPerSec = 11.f; S.ClosestToWindDeg = 45.f;
			S.Cannons = 10; S.Crew = 75; S.CargoTons = 90; S.Hull = 100;
			S.LengthM = 20.f; S.BeamM = 6.2f; S.DraftM = 2.4f; S.FreeboardM = 1.6f;
			S.MastAt = { 0.6f }; S.MastHeightM = { 22.f }; S.MastRig = { EOceanShipRig::ForeAndAft };
			S.GunPortsPerSide = 5; S.HullColor = FLinearColor(0.10f, 0.07f, 0.05f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Schooner, TEXT("Schooner"),
				TEXT("Two masts and a narrow hull under a great spread of fore-and-aft sail: quick, weatherly, and the favourite of crews raiding along the coast."));
			S.TopSpeedKnots = 11.5f; S.TurnDegPerSec = 9.f; S.ClosestToWindDeg = 45.f;
			S.Cannons = 8; S.Crew = 75; S.CargoTons = 120; S.Hull = 110;
			S.LengthM = 26.f; S.BeamM = 6.4f; S.DraftM = 2.8f; S.FreeboardM = 1.7f;
			S.MastAt = { 0.68f, 0.38f }; S.MastHeightM = { 22.f, 25.f }; S.MastRig = { EOceanShipRig::ForeAndAft, EOceanShipRig::ForeAndAft };
			S.GunPortsPerSide = 4; S.HullColor = FLinearColor(0.05f, 0.09f, 0.08f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Brigantine, TEXT("Brigantine"),
				TEXT("Two masts: square sails on the foremast and a fore-and-aft mainsail. Nearly as handy as a sloop, bigger, and able to carry far more."));
			S.TopSpeedKnots = 10.5f; S.TurnDegPerSec = 7.5f; S.ClosestToWindDeg = 52.f;
			S.Cannons = 14; S.Crew = 100; S.CargoTons = 180; S.Hull = 150;
			S.LengthM = 30.f; S.BeamM = 8.f; S.DraftM = 3.4f; S.FreeboardM = 2.f;
			S.MastAt = { 0.7f, 0.36f }; S.MastHeightM = { 26.f, 28.f }; S.MastRig = { EOceanShipRig::Square, EOceanShipRig::ForeAndAft };
			S.GunPortsPerSide = 7; S.HullColor = FLinearColor(0.14f, 0.07f, 0.04f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Frigate, TEXT("Frigate"),
				TEXT("Three square-rigged masts and a row of guns down each side: the big, hard-hitting flagship of the most feared captains."));
			S.TopSpeedKnots = 11.f; S.TurnDegPerSec = 5.f; S.ClosestToWindDeg = 60.f;
			S.Cannons = 32; S.Crew = 250; S.CargoTons = 400; S.Hull = 320;
			S.LengthM = 44.f; S.BeamM = 11.5f; S.DraftM = 4.8f; S.FreeboardM = 3.f;
			S.MastAt = { 0.76f, 0.5f, 0.24f }; S.MastHeightM = { 36.f, 42.f, 30.f };
			S.MastRig = { EOceanShipRig::Square, EOceanShipRig::Square, EOceanShipRig::Square };
			S.SternCastle = 0.18f; S.SternCastleM = 1.6f; S.Forecastle = 0.1f;
			S.GunPortsPerSide = 16; S.HullColor = FLinearColor(0.06f, 0.05f, 0.04f); S.StripeColor = FLinearColor(0.62f, 0.48f, 0.14f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Galleon, TEXT("Galleon"),
				TEXT("A great high-sterned cargo ship, built to carry treasure rather than to fight: slow, deep laden, and the prize every pirate hopes to take."));
			S.TopSpeedKnots = 7.5f; S.TurnDegPerSec = 3.5f; S.ClosestToWindDeg = 65.f;
			S.Cannons = 24; S.Crew = 200; S.CargoTons = 800; S.Hull = 380;
			S.LengthM = 50.f; S.BeamM = 14.f; S.DraftM = 6.f; S.FreeboardM = 3.4f;
			S.MastAt = { 0.74f, 0.5f, 0.22f }; S.MastHeightM = { 34.f, 40.f, 26.f };
			S.MastRig = { EOceanShipRig::Square, EOceanShipRig::Square, EOceanShipRig::Lateen };
			S.SternCastle = 0.28f; S.SternCastleM = 4.5f; S.Forecastle = 0.16f;
			S.GunPortsPerSide = 12; S.HullColor = FLinearColor(0.22f, 0.10f, 0.05f); S.StripeColor = FLinearColor(0.75f, 0.56f, 0.12f);
		}
		return Out;
	}

	const TArray<FOceanShipSpec>& All()
	{
		static const TArray<FOceanShipSpec> Specs = MakeSpecs();
		return Specs;
	}

	const FOceanShipSpec& Spec(EOceanShipType Type)
	{
		const TArray<FOceanShipSpec>& Specs = All();
		return Specs[FMath::Clamp(int32(Type), 0, Specs.Num() - 1)];
	}
}

// ----------------------------------------------------------------------------------------------------
// The model
// ----------------------------------------------------------------------------------------------------

namespace OceanShipModel
{
	/** Flat-shaded triangles for one section of the model. */
	struct FPart
	{
		TArray<FVector> V;
		TArray<int32> T;
		TArray<FVector> N;

		/** A triangle, turned to face away from Inside. */
		void Tri(FVector A, FVector B, FVector C, const FVector& Inside)
		{
			FVector Nrm = FVector::CrossProduct(C - A, B - A);
			if (Nrm.SizeSquared() < 1e-6)
			{
				return;
			}
			Nrm.Normalize();
			if (FVector::DotProduct(Nrm, (A + B + C) / 3.0 - Inside) < 0.0)
			{
				Swap(B, C);
				Nrm = -Nrm;
			}
			const int32 I = V.Num();
			V.Append({ A, B, C });
			N.Append({ Nrm, Nrm, Nrm });
			T.Append({ I, I + 1, I + 2 });
		}
		/** A triangle drawn from both sides (sails). */
		void TwoSided(const FVector& A, const FVector& B, const FVector& C)
		{
			const FVector Nrm = FVector::CrossProduct(C - A, B - A).GetSafeNormal();
			const FVector Mid = (A + B + C) / 3.0;
			Tri(A, B, C, Mid - Nrm);
			Tri(A, B, C, Mid + Nrm);
		}
		void Quad(const FVector& A, const FVector& B, const FVector& C, const FVector& D, const FVector& Inside)
		{
			Tri(A, B, C, Inside);
			Tri(A, C, D, Inside);
		}
		/** A round spar from A to B. */
		void Spar(const FVector& A, const FVector& B, double Radius, int32 Sides = 8)
		{
			const FVector Axis = (B - A).GetSafeNormal();
			const FVector U = FVector::CrossProduct(Axis, FMath::Abs(Axis.Z) > 0.9 ? FVector::ForwardVector : FVector::UpVector).GetSafeNormal();
			const FVector W = FVector::CrossProduct(Axis, U);
			for (int32 k = 0; k < Sides; ++k)
			{
				const double A0 = 2.0 * PI * k / Sides, A1 = 2.0 * PI * (k + 1) / Sides;
				const FVector O0 = (U * FMath::Cos(A0) + W * FMath::Sin(A0)) * Radius, O1 = (U * FMath::Cos(A1) + W * FMath::Sin(A1)) * Radius;
				Quad(A + O0, A + O1, B + O1, B + O0, (A + B) * 0.5);
			}
		}
		/** A sail: the patch between four corners, bellied out along Belly in the middle. */
		void Sail(const FVector& P00, const FVector& P10, const FVector& P11, const FVector& P01, const FVector& Belly)
		{
			constexpr int32 Nu = 5, Nv = 4;
			auto At = [&](int32 i, int32 j)
			{
				const double U = double(i) / Nu, Vv = double(j) / Nv;
				const FVector P = FMath::Lerp(FMath::Lerp(P00, P10, U), FMath::Lerp(P01, P11, U), Vv);
				return P + Belly * (FMath::Sin(PI * U) * FMath::Sin(PI * Vv));
			};
			for (int32 j = 0; j < Nv; ++j)
			{
				for (int32 i = 0; i < Nu; ++i)
				{
					TwoSided(At(i, j), At(i + 1, j), At(i + 1, j + 1));
					TwoSided(At(i, j), At(i + 1, j + 1), At(i, j + 1));
				}
			}
		}
	};
}

AOceanShip::AOceanShip()
{
	PrimaryActorTick.bCanEverTick = false;
	Model = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Model"));
	RootComponent = Model;
	Model->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	PaintMaterial = Material.Object;
}

void AOceanShip::SetShipType(EOceanShipType InType)
{
	Type = InType;
	BuildModel();
}

void AOceanShip::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	BuildModel();
}

void AOceanShip::BuildModel()
{
	using OceanShipModel::FPart;
	const FOceanShipSpec& S = GetSpec();
	enum { Hull, Bottom, Wood, Canvas, Trim, Black, NumParts };
	FPart P[NumParts];

	const double L = S.LengthM * 100.0, B = S.BeamM * 100.0, D = S.DraftM * 100.0, F = S.FreeboardM * 100.0;
	auto X = [L](double T) { return -L * 0.5 + T * L; };
	// Half the width at a station (0 stern .. 1 bow): a broad transom, fullest a little aft of the middle, a fine bow.
	auto HalfWidth = [B](double T)
	{
		if (T < 0.45)
		{
			return B * 0.5 * FMath::Lerp(0.7, 1.0, FMath::Sin(T / 0.45 * HALF_PI));
		}
		const double U = (T - 0.45) / 0.55;
		return B * 0.5 * FMath::Sqrt(FMath::Max(1.0 - FMath::Pow(U, 2.2), 0.0));
	};
	auto Keel = [D](double T) { return -D * (T > 0.85 ? FMath::Lerp(1.0, 0.15, (T - 0.85) / 0.15) : (T < 0.08 ? FMath::Lerp(0.7, 1.0, T / 0.08) : 1.0)); };
	// The deck edge: rising towards both ends (the sheer), and up over the stern castle and the forecastle.
	auto Top = [&](double T)
	{
		double Z = F * (1.0 + 0.3 * FMath::Square(2.0 * T - 1.0));
		if (S.SternCastle > 0.f)
		{
			Z += S.SternCastleM * 100.0 * (1.0 - FMath::SmoothStep(S.SternCastle - 0.04, S.SternCastle + 0.01, T));
		}
		if (S.Forecastle > 0.f)
		{
			Z += F * 0.45 * FMath::SmoothStep(1.0 - S.Forecastle - 0.03, 1.0 - S.Forecastle + 0.01, T);
		}
		return Z;
	};
	// A point on the hull: station T, S from the deck edge (0) down to the keel (1), on the starboard (+1) or port side.
	auto HullAt = [&](double T, double Sd, double Side)
	{
		const double Zt = Top(T), Zk = Keel(T);
		return FVector(X(T), Side * HalfWidth(T) * FMath::Pow(FMath::Max(1.0 - Sd * Sd * Sd, 0.0), 0.4), FMath::Lerp(Zt, Zk, Sd));
	};

	// The hull: rings of points from the port deck edge down round the keel and up to the starboard one.
	constexpr int32 Stations = 28, Down = 8;
	auto Ring = [&](double T, TArray<FVector>& Out)
	{
		Out.Reset();
		for (int32 j = 0; j <= Down; ++j)
		{
			Out.Add(HullAt(T, double(j) / Down, -1.0));
		}
		for (int32 j = Down - 1; j >= 0; --j)
		{
			Out.Add(HullAt(T, double(j) / Down, 1.0));
		}
	};
	TArray<FVector> R0, R1;
	Ring(0.0, R0);
	for (int32 i = 0; i < Stations; ++i)
	{
		const double T1 = double(i + 1) / Stations;
		Ring(T1, R1);
		const FVector Inside(X((double(i) + 0.5) / Stations), 0.0, (Top(T1) + Keel(T1)) * 0.5);
		for (int32 j = 0; j + 1 < R0.Num(); ++j)
		{
			const FVector Mid = (R0[j] + R0[j + 1] + R1[j] + R1[j + 1]) * 0.25;
			// Below the waterline the bottom's colour; a gold stripe along the top of the sides.
			const double Zt = Top(T1);
			const int32 Which = Mid.Z < 0.0 ? Bottom : (Mid.Z > Zt - F * 0.35 && Mid.Z < Zt - F * 0.2 ? Trim : Hull);
			P[Which].Quad(R0[j], R0[j + 1], R1[j + 1], R1[j], Inside);
		}
		Swap(R0, R1);
	}
	// The transom across the stern.
	{
		TArray<FVector> St;
		Ring(0.0, St);
		const FVector C(X(0.0), 0.0, (Top(0.0) + Keel(0.0)) * 0.5);
		const FVector Inside = C + FVector(100.0, 0.0, 0.0);
		for (int32 j = 0; j + 1 < St.Num(); ++j)
		{
			P[Hull].Tri(C, St[j], St[j + 1], Inside);
		}
		P[Hull].Tri(C, St.Last(), St[0], Inside);
	}
	// The deck, a little below the edge (the bulwarks stand above it).
	const double Bulwark = 70.0;
	for (int32 i = 0; i < Stations; ++i)
	{
		const double T0 = double(i) / Stations, T1 = double(i + 1) / Stations;
		const double W0 = HalfWidth(T0) * 0.97, W1 = HalfWidth(T1) * 0.97;
		const double Z0 = Top(T0) - Bulwark, Z1 = Top(T1) - Bulwark;
		const FVector Below(X((T0 + T1) * 0.5), 0.0, FMath::Min(Z0, Z1) - 100.0);
		P[Wood].Quad(FVector(X(T0), -W0, Z0), FVector(X(T1), -W1, Z1), FVector(X(T1), W1, Z1), FVector(X(T0), W0, Z0), Below);
	}
	// Gun ports down each side, between the waterline and the stripe.
	for (int32 k = 0; k < S.GunPortsPerSide; ++k)
	{
		const double T = 0.18 + 0.62 * (k + 0.5) / FMath::Max(S.GunPortsPerSide, 1);
		const double Z = FMath::Min(F * 0.45, Top(T) - F * 0.5);
		const double Hs = FMath::Clamp(F * 0.16, 22.0, 40.0);
		for (double Side : { -1.0, 1.0 })
		{
			const double Y = Side * (HalfWidth(T) + 2.0);
			const FVector Inside(X(T), 0.0, Z);
			P[Black].Quad(FVector(X(T) - Hs, Y, Z - Hs), FVector(X(T) + Hs, Y, Z - Hs), FVector(X(T) + Hs, Y, Z + Hs), FVector(X(T) - Hs, Y, Z + Hs), Inside);
		}
	}

	// The bowsprit.
	const FVector BowTip(X(1.0) + 0.24 * L, 0.0, Top(1.0) + 0.09 * L);
	const double SparR = FMath::Max(0.011 * L, 14.0);
	P[Wood].Spar(FVector(X(0.93), 0.0, Top(0.93) - Bulwark), BowTip, SparR * 0.75);

	// The masts and their sails (with a little wind on the starboard quarter: the sails belly out to port and forward).
	const int32 NumMasts = FMath::Min3(S.MastAt.Num(), S.MastHeightM.Num(), S.MastRig.Num());
	for (int32 m = 0; m < NumMasts; ++m)
	{
		const double T = S.MastAt[m], Mx = X(T), Deck = Top(T) - Bulwark, H = S.MastHeightM[m] * 100.0;
		const FVector Foot(Mx, 0.0, Deck), Head(Mx, 0.0, Deck + H);
		P[Wood].Spar(Foot, Head, SparR * (m == 0 ? 1.0 : 1.1));
		switch (S.MastRig[m])
		{
		case EOceanShipRig::Square:
		{
			// Course, topsail and topgallant, each on its yard and narrower going up.
			const double Levels[4] = { 0.14, 0.42, 0.68, 0.88 };
			const double Widths[3] = { 1.75, 1.45, 1.05 };
			for (int32 k = 0; k < 3; ++k)
			{
				const double Zb = Deck + H * Levels[k], Zt = Deck + H * Levels[k + 1] - 40.0;
				const double Wt = B * Widths[k] * 0.5, Wb = B * (k == 0 ? Widths[0] * 1.05 : Widths[k - 1] * 0.95) * 0.5;
				const double Fx = Mx + 60.0;
				P[Wood].Spar(FVector(Fx - 20.0, -Wt * 1.08, Zt + 20.0), FVector(Fx - 20.0, Wt * 1.08, Zt + 20.0), SparR * 0.6);
				P[Canvas].Sail(FVector(Fx, -Wb, Zb), FVector(Fx, Wb, Zb), FVector(Fx, Wt, Zt), FVector(Fx, -Wt, Zt), FVector(0.09 * (Wt + Wb), 0.0, 0.0));
			}
			break;
		}
		case EOceanShipRig::ForeAndAft:
		{
			// A gaff mainsail: up the mast, out along the boom, and up to the gaff's peak; a gaff topsail over it.
			const double Room = Mx - X(0.0);
			const double Boom = FMath::Min(0.42 * L, Room + 0.12 * L);
			const double Z0 = Deck + 160.0, Z1 = Deck + H * 0.66;
			const FVector Tack(Mx - 30.0, 0.0, Z0), Clew(Mx - Boom, 0.0, Z0 + 40.0), Throat(Mx - 30.0, 0.0, Z1), Peak(Mx - Boom * 0.82, 0.0, Z1 + H * 0.2);
			P[Wood].Spar(Tack + FVector(0, 0, -20), Clew + FVector(0, 0, -20), SparR * 0.6);
			P[Wood].Spar(Throat + FVector(0, 0, 20), Peak + FVector(0, 0, 20), SparR * 0.5);
			P[Canvas].Sail(Tack, Clew, Peak, Throat, FVector(0.0, -0.07 * Boom, 0.0));
			P[Canvas].Sail(Throat + FVector(0, 0, 40), Peak + FVector(0, 0, 40), FVector(Mx - 30.0, 0.0, Deck + H * 0.95), FVector(Mx - 30.0, 0.0, Deck + H * 0.95),
				FVector(0.0, -0.04 * Boom, 0.0));
			break;
		}
		case EOceanShipRig::Lateen:
		{
			// One long slanting yard, low forward and high aft, with a triangle of sail under it.
			const FVector Fore(Mx + 0.12 * L, 0.0, Deck + H * 0.3), Aft(Mx - 0.2 * L, 0.0, Deck + H * 0.98);
			P[Wood].Spar(Fore, Aft, SparR * 0.5);
			const FVector Foot2(Mx - 0.16 * L, 0.0, Deck + 180.0);
			P[Canvas].Sail(Fore, Foot2, Foot2, Aft, FVector(0.0, -0.06 * L, 0.0));
			break;
		}
		}
	}
	// A jib from the bowsprit to the foremast.
	if (NumMasts > 0)
	{
		const double Mx = X(S.MastAt[0]), Deck = Top(S.MastAt[0]) - Bulwark, H = S.MastHeightM[0] * 100.0;
		const FVector Stay(Mx + 20.0, 0.0, Deck + H * 0.8), Foot(X(0.96), 0.0, Top(0.96) + 60.0);
		P[Canvas].Sail(BowTip, Foot, Foot, Stay, FVector(0.0, -0.05 * L, 0.0));
		// The black flag at the top of the tallest mast.
		int32 Tallest = 0;
		for (int32 m = 1; m < NumMasts; ++m)
		{
			Tallest = S.MastHeightM[m] > S.MastHeightM[Tallest] ? m : Tallest;
		}
		const double Fx = X(S.MastAt[Tallest]), Fz = Top(S.MastAt[Tallest]) - Bulwark + S.MastHeightM[Tallest] * 100.0;
		P[Black].Sail(FVector(Fx, 0.0, Fz - 160.0), FVector(Fx - 240.0, 0.0, Fz - 160.0), FVector(Fx - 240.0, 0.0, Fz), FVector(Fx, 0.0, Fz), FVector(0.0, -20.0, 0.0));
	}

	// Into the mesh, a section (and a colour) each.
	const FLinearColor Colors[NumParts] = { S.HullColor, FLinearColor(0.22f, 0.06f, 0.04f), FLinearColor(0.42f, 0.27f, 0.13f), FLinearColor(0.86f, 0.80f, 0.66f),
		S.StripeColor, FLinearColor(0.02f, 0.02f, 0.02f) };
	Model->ClearAllMeshSections();
	for (int32 k = 0; k < NumParts; ++k)
	{
		if (P[k].V.Num() == 0)
		{
			continue;
		}
		TArray<FVector2D> UV;
		UV.SetNumZeroed(P[k].V.Num());
		Model->CreateMeshSection(k, P[k].V, P[k].T, P[k].N, UV, TArray<FColor>(), TArray<FProcMeshTangent>(), false);
		if (PaintMaterial)
		{
			UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(PaintMaterial, this);
			M->SetVectorParameterValue(TEXT("Color"), Colors[k]);
			Model->SetMaterial(k, M);
		}
	}
}
