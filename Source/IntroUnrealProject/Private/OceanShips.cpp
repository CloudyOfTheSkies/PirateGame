#include "OceanShips.h"

#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"
#include "Templates/Function.h"
#include "Engine/CollisionProfile.h"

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
				TEXT("A great high-sterned cargo ship with two rows of guns down each side and bunks for fifty below them. Built to carry treasure rather than to fight: slow, deep laden, and the prize every pirate hopes to take."));
			S.TopSpeedKnots = 7.5f; S.TurnDegPerSec = 3.5f; S.ClosestToWindDeg = 65.f;
			S.Cannons = 40; S.Crew = 200; S.CargoTons = 800; S.Hull = 380;
			S.LengthM = 50.f; S.BeamM = 14.f; S.DraftM = 6.f; S.FreeboardM = 6.f;
			S.MastAt = { 0.74f, 0.5f, 0.22f }; S.MastHeightM = { 34.f, 40.f, 26.f };
			S.MastRig = { EOceanShipRig::Square, EOceanShipRig::Square, EOceanShipRig::Lateen };
			S.SternCastle = 0.28f; S.SternCastleM = 4.5f; S.Forecastle = 0.16f;
			S.GunPortsPerSide = 10; S.GunDecks = 2; S.Bunks = 50;
			S.HullColor = FLinearColor(0.22f, 0.10f, 0.05f); S.StripeColor = FLinearColor(0.75f, 0.56f, 0.12f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Rowboat, TEXT("Rowing boat"),
				TEXT("A little open boat pulled with two pairs of oars: a fisherman's, or a ship's jolly boat to row ashore in."));
			S.TopSpeedKnots = 4.f; S.TurnDegPerSec = 30.f; S.ClosestToWindDeg = 90.f;
			S.Cannons = 0; S.Crew = 4; S.CargoTons = 1; S.Hull = 10;
			S.LengthM = 4.2f; S.BeamM = 1.5f; S.DraftM = 0.3f; S.FreeboardM = 0.55f;
			S.HullColor = FLinearColor(0.34f, 0.22f, 0.12f); S.StripeColor = FLinearColor(0.80f, 0.78f, 0.70f);
		}
		{
			FOceanShipSpec& S = Add(EOceanShipType::Longboat, TEXT("Longboat"),
				TEXT("A big open boat with six oars a side and a lugsail on a mast she can strike: a ship's boat for landing parties, or a fishing boat."));
			S.TopSpeedKnots = 6.f; S.TurnDegPerSec = 18.f; S.ClosestToWindDeg = 70.f;
			S.Cannons = 0; S.Crew = 14; S.CargoTons = 4; S.Hull = 25;
			S.LengthM = 8.f; S.BeamM = 2.2f; S.DraftM = 0.55f; S.FreeboardM = 0.75f;
			S.HullColor = FLinearColor(0.28f, 0.17f, 0.09f); S.StripeColor = FLinearColor(0.55f, 0.13f, 0.09f);
		}
		return Out;
	}

	void DeckBoats(EOceanShipType Type, TArray<EOceanShipType>& Out)
	{
		Out.Reset();
		switch (Type)
		{
		case EOceanShipType::Schooner: Out = { EOceanShipType::Rowboat }; break;
		case EOceanShipType::Brigantine: Out = { EOceanShipType::Longboat }; break;
		case EOceanShipType::Frigate: Out = { EOceanShipType::Longboat, EOceanShipType::Rowboat }; break;
		case EOceanShipType::Galleon: Out = { EOceanShipType::Longboat, EOceanShipType::Longboat }; break;
		default: break;
		}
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
		/** A quad seen from both sides (a flag, a port lid). */
		void Quad2(const FVector& A, const FVector& B, const FVector& C, const FVector& D)
		{
			TwoSided(A, B, C);
			TwoSided(A, C, D);
		}
		/** Two directions square to Axis. */
		static void Across(const FVector& Axis, FVector& U, FVector& W)
		{
			U = FVector::CrossProduct(Axis, FMath::Abs(Axis.Z) > 0.9 ? FVector::ForwardVector : FVector::UpVector).GetSafeNormal();
			W = FVector::CrossProduct(Axis, U);
		}
		/** A round spar (or rope, or gun barrel) from A to B, tapering from RA to RB, closed at the ends if asked. */
		void Spar(const FVector& A, const FVector& B, double RA, double RB = -1.0, int32 Sides = 8, bool bCaps = false)
		{
			RB = RB < 0.0 ? RA : RB;
			const FVector Axis = (B - A).GetSafeNormal();
			if (Axis.IsNearlyZero())
			{
				return;
			}
			FVector U, W;
			Across(Axis, U, W);
			const FVector Mid = (A + B) * 0.5;
			for (int32 k = 0; k < Sides; ++k)
			{
				const double A0 = 2.0 * PI * k / Sides, A1 = 2.0 * PI * (k + 1) / Sides;
				const FVector O0 = U * FMath::Cos(A0) + W * FMath::Sin(A0), O1 = U * FMath::Cos(A1) + W * FMath::Sin(A1);
				Quad(A + O0 * RA, A + O1 * RA, B + O1 * RB, B + O0 * RB, Mid);
				if (bCaps)
				{
					Tri(A, A + O0 * RA, A + O1 * RA, A + Axis * 10.0);
					Tri(B, B + O0 * RB, B + O1 * RB, B - Axis * 10.0);
				}
			}
		}
		/** An open tube seen from inside and out (a crow's nest). */
		void Tube(const FVector& A, const FVector& B, double R, int32 Sides = 12)
		{
			const FVector Axis = (B - A).GetSafeNormal();
			FVector U, W;
			Across(Axis, U, W);
			const FVector Mid = (A + B) * 0.5;
			for (int32 k = 0; k < Sides; ++k)
			{
				const double A0 = 2.0 * PI * k / Sides, A1 = 2.0 * PI * (k + 1) / Sides;
				const FVector O0 = (U * FMath::Cos(A0) + W * FMath::Sin(A0)) * R, O1 = (U * FMath::Cos(A1) + W * FMath::Sin(A1)) * R;
				const FVector QMid = Mid + (O0 + O1) * 0.5;
				Quad(A + O0, A + O1, B + O1, B + O0, Mid);
				Quad(A + O0, A + O1, B + O1, B + O0, QMid * 2.0 - Mid);
			}
		}
		/** A box, its edges along X, Y and Z. */
		void Box(const FVector& C, const FVector& E)
		{
			const FVector P[8] = {
				C + FVector(-E.X, -E.Y, -E.Z), C + FVector(E.X, -E.Y, -E.Z), C + FVector(E.X, E.Y, -E.Z), C + FVector(-E.X, E.Y, -E.Z),
				C + FVector(-E.X, -E.Y, E.Z), C + FVector(E.X, -E.Y, E.Z), C + FVector(E.X, E.Y, E.Z), C + FVector(-E.X, E.Y, E.Z) };
			Quad(P[0], P[1], P[2], P[3], C);
			Quad(P[4], P[5], P[6], P[7], C);
			Quad(P[0], P[1], P[5], P[4], C);
			Quad(P[1], P[2], P[6], P[5], C);
			Quad(P[2], P[3], P[7], P[6], C);
			Quad(P[3], P[0], P[4], P[7], C);
		}
		/** A flat disc facing along Normal. */
		void Disc(const FVector& C, const FVector& Normal, double R, int32 Sides = 10)
		{
			FVector U, W;
			Across(Normal.GetSafeNormal(), U, W);
			for (int32 k = 0; k < Sides; ++k)
			{
				const double A0 = 2.0 * PI * k / Sides, A1 = 2.0 * PI * (k + 1) / Sides;
				Tri(C, C + (U * FMath::Cos(A0) + W * FMath::Sin(A0)) * R, C + (U * FMath::Cos(A1) + W * FMath::Sin(A1)) * R, C - Normal * 10.0);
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
	// Solid to walk on (the hull, decks, castles, masts and guns: not the sails, rigging or glass), from complex collision.
	Model->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Model->bUseComplexAsSimpleCollision = true;
	Model->bUseAsyncCooking = true;
	Model->SetCanEverAffectNavigation(false);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	PaintMaterial = Material.Object;
}

void AOceanShip::SetShipType(EOceanShipType InType, bool bInFurled)
{
	Type = InType;
	bFurled = bInFurled;
	BuildModel();
}

void AOceanShip::SetCutaway(bool bInCutaway)
{
	bCutaway = bInCutaway;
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
	enum { Hull, HullDark, Bottom, Wood, WoodAlt, DarkWood, Canvas, Trim, Black, Iron, Rope, Glass, Red, White, Wool, NumParts };
	FPart P[NumParts];

	// Into the mesh, a section (and a colour) each.
	auto Emit = [&]()
	{
		const FLinearColor Colors[NumParts] = {
			S.HullColor, S.HullColor * 0.78f, FLinearColor(0.22f, 0.06f, 0.04f), FLinearColor(0.42f, 0.27f, 0.13f), FLinearColor(0.36f, 0.23f, 0.11f),
			FLinearColor(0.17f, 0.10f, 0.05f), FLinearColor(0.86f, 0.80f, 0.66f), S.StripeColor, FLinearColor(0.02f, 0.02f, 0.02f),
			FLinearColor(0.05f, 0.05f, 0.055f), FLinearColor(0.20f, 0.15f, 0.09f), FLinearColor(0.95f, 0.78f, 0.35f), FLinearColor(0.35f, 0.05f, 0.03f),
			FLinearColor(0.90f, 0.88f, 0.82f), FLinearColor(0.22f, 0.24f, 0.33f) };
		Model->ClearAllMeshSections();
		for (int32 k = 0; k < NumParts; ++k)
		{
			if (P[k].V.Num() == 0)
			{
				continue;
			}
			TArray<FVector2D> UV;
			UV.SetNumZeroed(P[k].V.Num());
			const bool bSolid = k != Canvas && k != Rope && k != Glass && k != White && k != Wool && k != Black;
			Model->CreateMeshSection(k, P[k].V, P[k].T, P[k].N, UV, TArray<FColor>(), TArray<FProcMeshTangent>(), bSolid);
			if (PaintMaterial)
			{
				UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(PaintMaterial, this);
				M->SetVectorParameterValue(TEXT("Color"), Colors[k]);
				Model->SetMaterial(k, M);
			}
		}
	};

	// --- An open boat (the rowing boats and longboats, and the boats a ship carries on deck), her waterline's middle at
	// Origin, bow along +X: planked inside and out with a painted top strake, a gunwale, floorboards, thwarts to sit on,
	// oars laid along them, and (a longboat) a mast with the lugsail furled on its yard and a rudder.
	auto OpenBoat = [&P](const FVector& Origin, double Lb, double Bb, double Db, double Fb, bool bMast)
	{
		auto Xb = [Lb](double T) { return -Lb * 0.5 + T * Lb; };
		auto Half = [Bb](double T)
		{
			if (T < 0.4)
			{
				return Bb * 0.5 * FMath::Lerp(0.62, 1.0, FMath::Sin(T / 0.4 * HALF_PI));
			}
			const double U = (T - 0.4) / 0.6;
			return Bb * 0.5 * FMath::Sqrt(FMath::Max(1.0 - U * U, 0.0));
		};
		auto Keel = [Db](double T) { return -Db * (T > 0.8 ? FMath::Lerp(1.0, 0.1, (T - 0.8) / 0.2) : (T < 0.06 ? FMath::Lerp(0.75, 1.0, T / 0.06) : 1.0)); };
		auto Top = [Fb](double T) { return Fb * (1.0 + 0.35 * FMath::Square(2.0 * T - 1.0)); };
		auto At = [&](double T, double Sd, double Side)
		{
			return Origin + FVector(Xb(T), Side * Half(T) * FMath::Pow(FMath::Max(1.0 - Sd * Sd * Sd, 0.0), 0.45), FMath::Lerp(Top(T), Keel(T), Sd));
		};
		auto HalfZ = [&](double T, double Z)
		{
			const double Zt = Top(T), Zk = Keel(T);
			if (Z <= Zk)
			{
				return 0.0;
			}
			const double Sd = FMath::Clamp((Zt - Z) / FMath::Max(Zt - Zk, 1.0), 0.0, 1.0);
			return Half(T) * FMath::Pow(FMath::Max(1.0 - Sd * Sd * Sd, 0.0), 0.45);
		};
		constexpr int32 Ns = 18, Nd = 6;
		auto Ring = [&](double T, TArray<FVector>& Out)
		{
			Out.Reset();
			for (int32 j = 0; j <= Nd; ++j)
			{
				Out.Add(At(T, double(j) / Nd, -1.0));
			}
			for (int32 j = Nd - 1; j >= 0; --j)
			{
				Out.Add(At(T, double(j) / Nd, 1.0));
			}
		};
		// The hull, planked in strakes outside (the top one painted) and plain wood inside.
		{
			TArray<FVector> R0, R1;
			Ring(0.0, R0);
			for (int32 i = 0; i < Ns; ++i)
			{
				const double T1 = double(i + 1) / Ns;
				Ring(T1, R1);
				const FVector Inside = Origin + FVector(Xb((i + 0.5) / Ns), 0.0, (Top(T1) + Keel(T1)) * 0.5);
				for (int32 j = 0; j + 1 < R0.Num(); ++j)
				{
					const FVector Mid = (R0[j] + R0[j + 1] + R1[j] + R1[j + 1]) * 0.25;
					const int32 Strake = FMath::Min(j, R0.Num() - 2 - j);
					const int32 Which = Strake == 0 ? Trim : (Mid.Z < Origin.Z ? Bottom : (Strake % 2 ? HullDark : Hull));
					P[Which].Quad(R0[j], R0[j + 1], R1[j + 1], R1[j], Inside);
					P[WoodAlt].Quad(R0[j], R0[j + 1], R1[j + 1], R1[j], Mid * 2.0 - Inside);
				}
				Swap(R0, R1);
			}
			// The transom.
			TArray<FVector> St;
			Ring(0.0, St);
			const FVector C = Origin + FVector(Xb(0.0), 0.0, (Top(0.0) + Keel(0.0)) * 0.5);
			for (int32 j = 0; j < St.Num(); ++j)
			{
				const FVector& A = St[j];
				const FVector& Bv = St[(j + 1) % St.Num()];
				P[Hull].Tri(C, A, Bv, C + FVector(100.0, 0.0, 0.0));
				P[WoodAlt].Tri(C, A, Bv, C - FVector(100.0, 0.0, 0.0));
			}
		}
		// The gunwales, the keel and the stem.
		for (double Side : { -1.0, 1.0 })
		{
			for (int32 i = 0; i < Ns; ++i)
			{
				P[DarkWood].Spar(At(double(i) / Ns, 0.0, Side) + FVector(0.0, 0.0, 2.0), At(double(i + 1) / Ns, 0.0, Side) + FVector(0.0, 0.0, 2.0), 3.5, 3.5, 4);
			}
		}
		P[DarkWood].Box(Origin + FVector(Xb(0.43), 0.0, -Db - 3.0), FVector(Lb * 0.37, 4.0, 4.0));
		P[DarkWood].Spar(Origin + FVector(Xb(0.8), 0.0, Keel(0.8) - 2.0), Origin + FVector(Xb(1.0) + 4.0, 0.0, Keel(1.0)), 5.0, 5.0, 6);
		P[DarkWood].Spar(Origin + FVector(Xb(1.0) + 4.0, 0.0, Keel(1.0)), Origin + FVector(Xb(1.0) + 8.0, 0.0, Top(1.0) + 12.0), 5.0, 4.0, 6);
		// Floorboards, the thwarts and the stern seat.
		const double Zf = -Db * 0.45, Zt = Fb * 0.45;
		const double Wf = FMath::Min(HalfZ(0.15, Zf), HalfZ(0.78, Zf)) * 0.9;
		if (Wf > 8.0)
		{
			P[WoodAlt].Box(Origin + FVector(Xb(0.46), 0.0, Zf), FVector(Lb * 0.33, Wf, 1.5));
		}
		const int32 NT = bMast ? 5 : 3;
		for (int32 k = 0; k < NT; ++k)
		{
			const double T = FMath::Lerp(0.22, 0.74, double(k) / (NT - 1));
			const double Hw = HalfZ(T, Zt) - 1.0;
			if (Hw > 10.0)
			{
				P[Wood].Box(Origin + FVector(Xb(T), 0.0, Zt), FVector(11.0, Hw, 2.0));
			}
		}
		const double Hs = HalfZ(0.07, Zt) - 2.0;
		if (Hs > 10.0)
		{
			P[Wood].Box(Origin + FVector(Xb(0.07), 0.0, Zt), FVector(Lb * 0.05, Hs, 2.0));
		}
		// Oars laid fore and aft on the thwarts.
		const int32 NO = bMast ? 6 : 2;
		const double OarL = Lb * 0.72;
		for (int32 k = 0; k < NO; ++k)
		{
			const double Side = (k % 2) ? 1.0 : -1.0;
			const double Y = Side * (Bb * 0.1 + (k / 2) * 9.0);
			const double Zo = Zt + 4.5 + (k / 2) * 5.0;
			const FVector A = Origin + FVector(Xb(0.12), Y, Zo), Bo = A + FVector(OarL, 0.0, 0.0);
			P[Wood].Spar(A, Bo, 2.6, 2.2, 5);
			P[Wood].Box(Bo - FVector(OarL * 0.09, 0.0, 0.0), FVector(OarL * 0.09, 7.0, 1.0));
		}
		if (bMast)
		{
			// The mast, and the yard hoisted to its head with the sail furled along it; the rudder.
			const double Hm = Lb * 0.75;
			const FVector Foot = Origin + FVector(Xb(0.7), 0.0, Zf);
			P[Wood].Spar(Foot, Foot + FVector(0.0, 0.0, Hm), 6.0, 4.0, 6);
			const FVector Y0 = Foot + FVector(Lb * 0.12, 0.0, Hm * 0.78), Y1 = Foot + FVector(-Lb * 0.38, 0.0, Hm * 0.98);
			P[Wood].Spar(Y0, Y1, 3.5, 3.0, 5);
			P[Canvas].Spar(Y0 + FVector(-Lb * 0.03, 0.0, -9.0), Y1 + FVector(Lb * 0.03, 0.0, -9.0), 10.0, 7.0, 6, true);
			P[DarkWood].Box(Origin + FVector(Xb(0.0) - 6.0, 0.0, (Keel(0.0) + Top(0.0)) * 0.5 - 8.0), FVector(3.0, 2.5, (Top(0.0) - Keel(0.0)) * 0.5 + 4.0));
		}
	};

	if (OceanShips::IsOpenBoat(Type))
	{
		BunksBuilt = 0;
		OpenBoat(FVector::ZeroVector, S.LengthM * 100.0, S.BeamM * 100.0, S.DraftM * 100.0, S.FreeboardM * 100.0, Type == EOceanShipType::Longboat);
		Emit();
		return;
	}

	const double L = S.LengthM * 100.0, B = S.BeamM * 100.0, D = S.DraftM * 100.0, F = S.FreeboardM * 100.0;
	auto X = [L](double T) { return -L * 0.5 + T * L; };
	auto TOf = [L](double Xcm) { return (Xcm + L * 0.5) / L; };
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
	auto TopMain = [F](double T) { return F * (1.0 + 0.3 * FMath::Square(2.0 * T - 1.0)); };
	auto Top = [&](double T)
	{
		double Z = TopMain(T);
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
	// Half the width of the hull at a station and a height.
	auto HalfAtZ = [&](double T, double Z)
	{
		const double Zt = Top(T), Zk = Keel(T);
		if (Z <= Zk)
		{
			return 0.0;
		}
		const double Sd = FMath::Clamp((Zt - Z) / FMath::Max(Zt - Zk, 1.0), 0.0, 1.0);
		return HalfWidth(T) * FMath::Pow(FMath::Max(1.0 - Sd * Sd * Sd, 0.0), 0.4);
	};

	// The decks: the open (weather) deck under the bulwarks, then the covered gun decks, then the berth deck.
	const double Bulwark = FMath::Clamp(F * 0.35, 80.0, 110.0);
	const double DeckH = 210.0;
	const int32 GunDecks = FMath::Max(S.GunDecks, 0);
	const bool bBerth = S.Bunks > 0;
	auto DeckZ = [&](double T) { return Top(T) - Bulwark; };
	auto MainDeckZ = [&](double T) { return TopMain(T) - Bulwark; };
	// The floor a row of guns stands on (row 0 the lowest).
	auto GunFloorZ = [&](int32 Row, double T) { return GunDecks == 0 ? DeckZ(T) : MainDeckZ(T) - (GunDecks - Row) * DeckH; };
	auto BerthZ = [&](double T) { return MainDeckZ(T) - (GunDecks + 1) * DeckH; };
	// The cutaway leaves out the starboard side above the lowest deck inside.
	auto IsCut = [&](const FVector& At)
	{
		if (!bCutaway || At.Y <= 1.0)
		{
			return false;
		}
		const double T = TOf(At.X);
		const double Floor = bBerth ? BerthZ(T) : (GunDecks > 0 ? GunFloorZ(0, T) : -D * 0.5);
		return At.Z > Floor - 40.0;
	};
	const double SparR = FMath::Max(0.011 * L, 14.0);

	// --- The hull: rings of points from the port deck edge down round the keel and up to the starboard one. The planks
	// run in strakes of two shades; the inside is planked too (seen over the bulwarks and in the cutaway).
	constexpr int32 Stations = 40, Down = 14;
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
	{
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
				if (IsCut(Mid))
				{
					continue;
				}
				const int32 Which = Mid.Z < 0.0 ? Bottom : (j % 2 ? HullDark : Hull);
				P[Which].Quad(R0[j], R0[j + 1], R1[j + 1], R1[j], Inside);
				P[DarkWood].Quad(R0[j], R0[j + 1], R1[j + 1], R1[j], Mid * 2.0 - Inside);
			}
			Swap(R0, R1);
		}
	}
	// The transom across the stern.
	{
		TArray<FVector> St;
		Ring(0.0, St);
		const FVector C(X(0.0), 0.0, (Top(0.0) + Keel(0.0)) * 0.5);
		for (int32 j = 0; j < St.Num(); ++j)
		{
			const FVector& A = St[j];
			const FVector& Bv = St[(j + 1) % St.Num()];
			if (IsCut((A + Bv + C) / 3.0))
			{
				continue;
			}
			P[Hull].Tri(C, A, Bv, C + FVector(100.0, 0.0, 0.0));
			P[DarkWood].Tri(C, A, Bv, C - FVector(100.0, 0.0, 0.0));
		}
	}
	// Bands along the sides, standing a little proud of the planks: wales, the gilded stripe, the cap rail.
	auto Band = [&](int32 Part, TFunctionRef<double(double)> Zc, double HalfH, double Out, double T0, double T1)
	{
		constexpr int32 N = 48;
		for (int32 i = 0; i < N; ++i)
		{
			const double Ta = FMath::Lerp(T0, T1, double(i) / N), Tb = FMath::Lerp(T0, T1, double(i + 1) / N);
			const double Za = Zc(Ta), Zb = Zc(Tb);
			for (double Side : { -1.0, 1.0 })
			{
				auto Pt = [&](double T, double Z) { return FVector(X(T), Side * (HalfAtZ(T, Z) + Out), Z); };
				const FVector A = Pt(Ta, Za - HalfH), Bv = Pt(Tb, Zb - HalfH), C = Pt(Tb, Zb + HalfH), Dv = Pt(Ta, Za + HalfH);
				if (IsCut((A + C) * 0.5))
				{
					continue;
				}
				P[Part].Quad(A, Bv, C, Dv, FVector(X((Ta + Tb) * 0.5), 0.0, (Za + Zb) * 0.5));
			}
		}
	};
	Band(Black, [&](double T) { return GunDecks > 0 ? GunFloorZ(0, T) - 30.0 : F * 0.3; }, 14.0, 5.0, 0.01, 0.97);
	if (GunDecks >= 2)
	{
		Band(Black, [&](double T) { return GunFloorZ(1, T) - 22.0; }, 12.0, 5.0, 0.01, 0.97);
	}
	Band(Black, [&](double T) { return MainDeckZ(T) - 18.0; }, 11.0, 5.0, 0.01, 0.97);
	Band(Trim, [&](double T) { return Top(T) - 30.0; }, 8.0, 4.0, 0.0, 0.99);
	Band(DarkWood, [&](double T) { return Top(T) - 4.0; }, 6.0, 7.0, 0.0, 0.99);

	// --- The open deck, planked fore and aft, a little below the edge (the bulwarks stand above it).
	const int32 Planks = FMath::Max(8, FMath::RoundToInt32(B / 32.0));
	for (int32 i = 0; i < Stations; ++i)
	{
		const double T0 = double(i) / Stations, T1 = double(i + 1) / Stations;
		const double Z0 = DeckZ(T0), Z1 = DeckZ(T1);
		const double W0 = HalfAtZ(T0, Z0), W1 = HalfAtZ(T1, Z1);
		const FVector Below(X((T0 + T1) * 0.5), 0.0, FMath::Min(Z0, Z1) - 100.0);
		for (int32 k = 0; k < Planks; ++k)
		{
			const double Y0 = FMath::Lerp(-1.0, 1.0, double(k) / Planks), Y1 = FMath::Lerp(-1.0, 1.0, double(k + 1) / Planks);
			P[k % 2 ? Wood : WoodAlt].Quad(FVector(X(T0), Y0 * W0, Z0), FVector(X(T1), Y0 * W1, Z1), FVector(X(T1), Y1 * W1, Z1), FVector(X(T0), Y1 * W0, Z0), Below);
		}
		// Its underside, the ceiling of the deck below.
		P[DarkWood].Quad(FVector(X(T0), -W0, Z0), FVector(X(T1), -W1, Z1), FVector(X(T1), W1, Z1), FVector(X(T0), W0, Z0), Below + FVector(0.0, 0.0, 400.0));
	}
	// The decks inside: the gun decks and the berth deck, planked on top and dark underneath.
	auto Floor = [&](TFunctionRef<double(double)> Zf)
	{
		for (int32 i = 0; i < Stations; ++i)
		{
			const double T0 = double(i) / Stations, T1 = double(i + 1) / Stations;
			const double Z0 = Zf(T0), Z1 = Zf(T1);
			const double W0 = HalfAtZ(T0, Z0) - 3.0, W1 = HalfAtZ(T1, Z1) - 3.0;
			if (W0 < 30.0 || W1 < 30.0)
			{
				continue;
			}
			const FVector A(X(T0), -W0, Z0), Bv(X(T1), -W1, Z1), C(X(T1), W1, Z1), Dv(X(T0), W0, Z0);
			const FVector Mid = (A + C) * 0.5;
			P[WoodAlt].Quad(A, Bv, C, Dv, Mid - FVector(0.0, 0.0, 100.0));
			P[DarkWood].Quad(A, Bv, C, Dv, Mid + FVector(0.0, 0.0, 100.0));
		}
	};
	for (int32 Row = 0; Row < GunDecks; ++Row)
	{
		Floor([&](double T) { return GunFloorZ(Row, T); });
	}
	if (bBerth)
	{
		Floor(BerthZ);
	}

	// Bulkheads across the ship where the deck steps up to the stern castle and the forecastle: a door and windows.
	auto Bulkhead = [&](double Tw, double Zlo, double Zhi, double Facing)
	{
		const double W = HalfWidth(Tw) * 0.98, Xw = X(Tw);
		const FVector Behind(Xw - Facing * 100.0, 0.0, (Zlo + Zhi) * 0.5);
		P[Hull].Quad(FVector(Xw, -W, Zlo), FVector(Xw, W, Zlo), FVector(Xw, W, Zhi), FVector(Xw, -W, Zhi), Behind);
		const double Xf = Xw + Facing * 2.0, Dh = FMath::Min(190.0, Zhi - Zlo - 25.0);
		P[Black].Quad(FVector(Xf, -45.0, Zlo), FVector(Xf, 45.0, Zlo), FVector(Xf, 45.0, Zlo + Dh), FVector(Xf, -45.0, Zlo + Dh), Behind);
		P[Trim].Quad(FVector(Xf, -W, Zhi - 14.0), FVector(Xf, W, Zhi - 14.0), FVector(Xf, W, Zhi), FVector(Xf, -W, Zhi), Behind);
		if (Zhi - Zlo > 170.0)
		{
			for (double Side : { -1.0, 1.0 })
			{
				const double Yw = Side * W * 0.55, Zw = Zlo + FMath::Min(130.0, (Zhi - Zlo) * 0.6);
				P[Glass].Quad(FVector(Xf, Yw - 25.0, Zw - 25.0), FVector(Xf, Yw + 25.0, Zw - 25.0), FVector(Xf, Yw + 25.0, Zw + 25.0), FVector(Xf, Yw - 25.0, Zw + 25.0), Behind);
			}
		}
	};
	if (S.SternCastle > 0.f)
	{
		Bulkhead(S.SternCastle + 0.012, MainDeckZ(S.SternCastle + 0.012), DeckZ(S.SternCastle - 0.045), 1.0);
	}
	if (S.Forecastle > 0.f)
	{
		const double Tf = 1.0 - S.Forecastle - 0.032;
		Bulkhead(Tf, MainDeckZ(Tf), DeckZ(1.0 - S.Forecastle + 0.015), -1.0);
	}

	// --- The guns: a row down each side on every gun deck (or one row on the open deck), each a cannon on its
	// carriage run out through its port. Covered ports have their lids swung up; the rows are staggered.
	const int32 Rows = GunDecks > 0 ? GunDecks : (S.GunPortsPerSide > 0 ? 1 : 0);
	const double BarrelR = FMath::Clamp(B * 0.012, 8.0, 16.0), BarrelL = FMath::Clamp(B * 0.17, 140.0, 250.0);
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		const bool bCovered = GunDecks > 0;
		const double PortUp = bCovered ? 80.0 : Bulwark * 0.5;
		const double Hs = bCovered ? FMath::Clamp(BarrelR * 2.6, 26.0, 38.0) : FMath::Min(Bulwark * 0.3, BarrelR * 2.4);
		const int32 N = FMath::Max(S.GunPortsPerSide, 1);
		for (int32 k = 0; k < S.GunPortsPerSide; ++k)
		{
			const double T = 0.18 + 0.62 * (k + 0.5) / N + (Row % 2 ? 0.31 / N : 0.0);
			const double Zf = GunFloorZ(Row, T), Zp = Zf + PortUp;
			for (double Side : { -1.0, 1.0 })
			{
				const double Yh = HalfAtZ(T, Zp);
				if (Yh < BarrelL * 0.8)
				{
					continue;
				}
				const FVector Out(0.0, Side, 0.0);
				const double Xp = X(T);
				if (!IsCut(FVector(Xp, Side * Yh, Zp)))
				{
					const FVector In(Xp, 0.0, Zp);
					P[Black].Quad(FVector(Xp - Hs, Side * (Yh + 2.0), Zp - Hs), FVector(Xp + Hs, Side * (Yh + 2.0), Zp - Hs),
						FVector(Xp + Hs, Side * (Yh + 2.0), Zp + Hs), FVector(Xp - Hs, Side * (Yh + 2.0), Zp + Hs), In);
					if (bCovered)
					{
						const double Ang = FMath::DegreesToRadians(115.0);
						const FVector H0(Xp - Hs, Side * (Yh + 3.0), Zp + Hs), H1(Xp + Hs, Side * (Yh + 3.0), Zp + Hs);
						const FVector Swing = (Out * FMath::Sin(Ang) - FVector::UpVector * FMath::Cos(Ang)) * (2.0 * Hs);
						P[Red].Quad2(H0, H1, H1 + Swing, H0 + Swing);
					}
				}
				const FVector Muzzle(Xp, Side * (Yh + BarrelL * 0.28), Zp - 4.0), Breech(Xp, Side * (Yh - BarrelL * 0.72), Zp - 4.0);
				P[Iron].Spar(Breech, Muzzle, BarrelR * 1.25, BarrelR * 0.85, 10, true);
				P[Iron].Spar(Muzzle - Out * 12.0, Muzzle, BarrelR * 1.05, BarrelR * 1.05, 10);
				P[Black].Disc(Muzzle + Out * 0.6, Out, BarrelR * 0.6, 8);
				P[Iron].Spar(Breech - Out * BarrelR * 0.9, Breech, BarrelR * 0.45, BarrelR * 0.6, 6, true);
				// The carriage, on four little wheels.
				const double Cy = Side * (Yh - BarrelL * 0.5);
				const double Ch = FMath::Max(Zp - 4.0 - BarrelR - Zf, 16.0);
				P[Red].Box(FVector(Xp, Cy, Zf + 6.0 + Ch * 0.5), FVector(BarrelR * 1.9, BarrelL * 0.3, FMath::Max(Ch * 0.5 - 4.0, 4.0)));
				const double Tr = FMath::Min(14.0, Ch * 0.45);
				for (double Dx : { -1.0, 1.0 })
				{
					for (double Dy : { -1.0, 1.0 })
					{
						const FVector C(Xp + Dx * (BarrelR * 1.9 + 5.0), Cy + Dy * BarrelL * 0.2, Zf + Tr);
						P[DarkWood].Spar(C - FVector(5.0, 0.0, 0.0), C + FVector(5.0, 0.0, 0.0), Tr, Tr, 8, true);
					}
				}
			}
		}
	}

	// --- The bunks: stacks of three along both sides of the berth deck, out from amidships fore and aft by turns,
	// each with a board, a lip on the walkway side, a blanket and a pillow.
	BunksBuilt = 0;
	if (bBerth)
	{
		const double BunkL = 190.0, BunkW = 75.0, Gap = 22.0;
		const double Tiers[3] = { 22.0, 82.0, 142.0 };
		const double Step = (BunkL + Gap) / L;
		int32 Left = S.Bunks;
		for (int32 n = 0; n < 80 && Left > 0; ++n)
		{
			const double T = 0.5 + (n % 2 ? -1.0 : 1.0) * ((n + 1) / 2) * Step;
			if (T < 0.08 || T > 0.9)
			{
				continue;
			}
			const double Zb = BerthZ(T);
			const double Room = FMath::Min(HalfAtZ(T - 0.5 * BunkL / L, Zb + Tiers[0]), HalfAtZ(T + 0.5 * BunkL / L, Zb + Tiers[0]));
			const double Yc = Room - 18.0 - BunkW * 0.5;
			if (Yc < BunkW + 40.0)
			{
				continue;
			}
			const double Xc = X(T);
			for (double Side : { -1.0, 1.0 })
			{
				if (Left <= 0)
				{
					break;
				}
				const int32 Here = FMath::Min(Left, 3);
				Left -= Here;
				BunksBuilt += Here;
				const double Y = Side * Yc;
				const double PostH = Tiers[Here - 1] + 40.0;
				for (double Dx : { -1.0, 1.0 })
				{
					for (double Dy : { -1.0, 1.0 })
					{
						P[DarkWood].Box(FVector(Xc + Dx * (BunkL * 0.5 - 3.0), Y + Dy * (BunkW * 0.5 - 3.0), Zb + PostH * 0.5), FVector(3.0, 3.0, PostH * 0.5));
					}
				}
				for (int32 k = 0; k < Here; ++k)
				{
					const double Zt = Zb + Tiers[k];
					P[WoodAlt].Box(FVector(Xc, Y, Zt), FVector(BunkL * 0.5, BunkW * 0.5, 3.0));
					P[DarkWood].Box(FVector(Xc, Y - Side * (BunkW * 0.5 - 2.0), Zt + 9.0), FVector(BunkL * 0.5, 2.0, 9.0));
					P[Wool].Box(FVector(Xc - 10.0, Y, Zt + 8.0), FVector(BunkL * 0.5 - 22.0, BunkW * 0.5 - 6.0, 5.0));
					P[White].Box(FVector(Xc + BunkL * 0.5 - 24.0, Y, Zt + 9.0), FVector(14.0, BunkW * 0.5 - 10.0, 6.0));
				}
			}
		}
		// Lanterns hung from the beams down the middle of the berth deck.
		for (double T : { 0.38, 0.5, 0.62 })
		{
			const double Zc = BerthZ(T) + DeckH - 45.0;
			P[Black].Spar(FVector(X(T), 0.0, Zc + 45.0), FVector(X(T), 0.0, Zc + 14.0), 1.5, 1.5, 4);
			P[Glass].Box(FVector(X(T), 0.0, Zc), FVector(9.0, 9.0, 13.0));
		}
	}

	// --- Keel, stem, figurehead and rudder.
	P[DarkWood].Box(FVector(X(0.47), 0.0, -D - 10.0), FVector(L * 0.39, 12.0, 14.0));
	P[DarkWood].Spar(FVector(X(0.86), 0.0, Keel(0.86) - 5.0), FVector(X(1.0) + 8.0, 0.0, Keel(1.0)), 12.0, 12.0, 6);
	P[DarkWood].Spar(FVector(X(1.0) + 8.0, 0.0, Keel(1.0)), FVector(X(1.0) + 14.0, 0.0, Top(1.0) + 10.0), 12.0, 10.0, 6);
	P[Trim].Spar(FVector(X(1.0) + 8.0, 0.0, Top(1.0) * 0.5), FVector(X(1.0) + 0.035 * L, 0.0, Top(1.0) * 0.85), 0.006 * L + 10.0, 0.004 * L + 6.0, 8, true);
	P[DarkWood].Box(FVector(X(0.0) - 0.012 * L, 0.0, (Keel(0.0) + F * 0.4) * 0.5), FVector(0.012 * L, 7.0, (F * 0.4 - Keel(0.0)) * 0.5));

	// --- Stern windows (gilded frames, warm light) and the castle's lanterns.
	{
		const int32 WinRows = S.SternCastle > 0.f ? (S.SternCastleM > 3.f ? 2 : 1) : (S.LengthM >= 28.f ? 1 : 0);
		const double Xs = X(0.0) - 2.0;
		for (int32 r = 0; r < WinRows; ++r)
		{
			const double Zw = Top(0.0) - 110.0 - r * 150.0;
			const double Half = HalfAtZ(0.0, Zw) * 0.8;
			const int32 N = FMath::Clamp(int32(2.0 * Half / 85.0), 2, 9);
			for (int32 i = 0; i < N; ++i)
			{
				const double Yw = FMath::Lerp(-Half, Half, (i + 0.5) / N);
				const FVector In(Xs + 100.0, Yw, Zw);
				if (IsCut(FVector(Xs, Yw, Zw)))
				{
					continue;
				}
				P[Trim].Quad(FVector(Xs, Yw - 32.0, Zw - 40.0), FVector(Xs, Yw + 32.0, Zw - 40.0), FVector(Xs, Yw + 32.0, Zw + 40.0), FVector(Xs, Yw - 32.0, Zw + 40.0), In);
				P[Glass].Quad(FVector(Xs - 1.0, Yw - 24.0, Zw - 32.0), FVector(Xs - 1.0, Yw + 24.0, Zw - 32.0), FVector(Xs - 1.0, Yw + 24.0, Zw + 32.0), FVector(Xs - 1.0, Yw - 24.0, Zw + 32.0), In);
			}
		}
		if (S.SternCastle > 0.f)
		{
			for (double Yl : { -0.55, 0.0, 0.55 })
			{
				const FVector Base(X(0.0) + 15.0, Yl * HalfWidth(0.0), Top(0.0));
				P[Black].Spar(Base, Base + FVector(0.0, 0.0, 34.0), 3.0, 3.0, 6);
				P[Glass].Box(Base + FVector(0.0, 0.0, 52.0), FVector(13.0, 13.0, 18.0));
				P[Trim].Spar(Base + FVector(0.0, 0.0, 70.0), Base + FVector(0.0, 0.0, 92.0), 16.0, 2.0, 8, true);
			}
		}
	}

	// --- Anchors hanging from the catheads at the bow.
	for (double Side : { -1.0, 1.0 })
	{
		const double Ta = 0.9, Zc = Top(Ta) - 20.0, Hw = HalfAtZ(Ta, Zc);
		const double Al = FMath::Clamp(L * 0.05, 120.0, 260.0);
		P[DarkWood].Box(FVector(X(Ta), Side * (Hw + 30.0), Zc), FVector(12.0, 40.0, 12.0));
		const FVector Eye(X(Ta), Side * (Hw + 70.0), Zc - 14.0), Crown = Eye - FVector(0.0, 0.0, Al);
		P[Iron].Spar(Eye, Crown, Al * 0.035, Al * 0.035, 6, true);
		P[DarkWood].Spar(Eye + FVector(0.0, -Al * 0.22, -10.0), Eye + FVector(0.0, Al * 0.22, -10.0), Al * 0.03, Al * 0.03, 6, true);
		for (double Dx : { -1.0, 1.0 })
		{
			const FVector Tip = Crown + FVector(Dx * Al * 0.38, 0.0, Al * 0.28);
			P[Iron].Spar(Crown, Tip, Al * 0.03, Al * 0.025, 6, true);
			P[Iron].TwoSided(Tip, Tip + FVector(-Dx * Al * 0.17, 0.0, -Al * 0.03), Tip + FVector(-Dx * Al * 0.05, 0.0, -Al * 0.16));
		}
	}

	// --- Deck fittings: hatches between the masts, a capstan, and the wheel (a tiller on the small ships).
	const int32 NumMasts = FMath::Min3(S.MastAt.Num(), S.MastHeightM.Num(), S.MastRig.Num());
	// The boats she carries: one midway between each pair of masts (on chocks over the hatch), where there is room clear
	// of the castles.
	TArray<TPair<double, EOceanShipType>> OnDeck;
	{
		TArray<EOceanShipType> Carried;
		OceanShips::DeckBoats(Type, Carried);
		for (int32 b = 0; b < Carried.Num() && b + 1 < NumMasts; ++b)
		{
			const FOceanShipSpec& Bs = OceanShips::Spec(Carried[b]);
			const double Tm = (S.MastAt[b] + S.MastAt[b + 1]) * 0.5;
			const double Half = Bs.LengthM * 50.0 / L;
			if (Half + 120.0 / L > FMath::Abs(S.MastAt[b] - S.MastAt[b + 1]) * 0.5 || (S.SternCastle > 0.f && Tm - Half < S.SternCastle + 0.03)
				|| (S.Forecastle > 0.f && Tm + Half > 1.0 - S.Forecastle - 0.04))
			{
				continue;
			}
			OnDeck.Emplace(Tm, Carried[b]);
		}
	}
	{
		TArray<double> Hatches;
		for (int32 m = 0; m + 1 < NumMasts; ++m)
		{
			Hatches.Add((S.MastAt[m] + S.MastAt[m + 1]) * 0.5);
		}
		if (NumMasts == 1)
		{
			Hatches.Add(S.MastAt[0] - 0.16);
		}
		const double Hx = FMath::Min(0.035 * L, 110.0), Hy = FMath::Min(B * 0.12, 90.0);
		for (double T : Hatches)
		{
			const double Zd = DeckZ(T);
			P[DarkWood].Box(FVector(X(T), 0.0, Zd + 12.0), FVector(Hx, Hy, 12.0));
			P[Black].Quad(FVector(X(T) - Hx + 8.0, -Hy + 8.0, Zd + 24.5), FVector(X(T) + Hx - 8.0, -Hy + 8.0, Zd + 24.5),
				FVector(X(T) + Hx - 8.0, Hy - 8.0, Zd + 24.5), FVector(X(T) - Hx + 8.0, Hy - 8.0, Zd + 24.5), FVector(X(T), 0.0, Zd));
			for (int32 g = -2; g <= 2; ++g)
			{
				P[Wood].Box(FVector(X(T) + g * Hx * 0.33, 0.0, Zd + 25.0), FVector(2.5, Hy - 8.0, 2.0));
				P[Wood].Box(FVector(X(T), g * Hy * 0.33, Zd + 25.5), FVector(Hx - 8.0, 2.5, 2.0));
			}
		}
		if (S.LengthM >= 28.f)
		{
			// The capstan where the deck is clearest of masts, hatches and bulkheads.
			double Best = 0.4, BestGap = -1.0;
			for (double T = 0.15; T <= 0.85; T += 0.005)
			{
				double Gap = 1.0;
				for (int32 m = 0; m < NumMasts; ++m)
				{
					Gap = FMath::Min(Gap, FMath::Abs(T - S.MastAt[m]));
				}
				for (double H : Hatches)
				{
					Gap = FMath::Min(Gap, FMath::Abs(T - H) - 0.02);
				}
				for (const TPair<double, EOceanShipType>& Bt : OnDeck)
				{
					Gap = FMath::Min(Gap, FMath::Abs(T - Bt.Key) - (OceanShips::Spec(Bt.Value).LengthM * 50.0 + 150.0) / L);
				}
				if (S.SternCastle > 0.f)
				{
					Gap = T < S.SternCastle + 0.03 ? -1.0 : FMath::Min(Gap, T - S.SternCastle - 0.03);
				}
				if (S.Forecastle > 0.f && T > 1.0 - S.Forecastle - 0.05)
				{
					Gap = -1.0;
				}
				if (Gap > BestGap)
				{
					BestGap = Gap;
					Best = T;
				}
			}
			const FVector C(X(Best), 0.0, DeckZ(Best));
			P[DarkWood].Spar(C, C + FVector(0.0, 0.0, 85.0), 30.0, 26.0, 10, true);
			P[Wood].Spar(C + FVector(0.0, 0.0, 85.0), C + FVector(0.0, 0.0, 100.0), 40.0, 40.0, 10, true);
			for (int32 k = 0; k < 6; ++k)
			{
				const double A = k * PI / 3.0;
				P[Wood].Spar(C + FVector(0.0, 0.0, 93.0), C + FVector(FMath::Cos(A) * 120.0, FMath::Sin(A) * 120.0, 93.0), 4.0, 3.5, 5);
			}
			// The wheel: on the stern castle, or near the stern; a rim, eight spokes and a gilded hub.
			const double Tw = S.SternCastle > 0.f ? FMath::Max(S.SternCastle - 0.08, 0.06) : 0.1;
			const double Zd = DeckZ(Tw);
			const FVector W(X(Tw), 0.0, Zd + 110.0);
			P[DarkWood].Box(FVector(X(Tw) - 12.0, 0.0, Zd + 50.0), FVector(10.0, 16.0, 50.0));
			constexpr double Rw = 62.0;
			for (int32 k = 0; k < 16; ++k)
			{
				const double A0 = k * PI / 8.0, A1 = (k + 1) * PI / 8.0;
				P[Wood].Spar(W + FVector(0.0, FMath::Cos(A0), FMath::Sin(A0)) * Rw, W + FVector(0.0, FMath::Cos(A1), FMath::Sin(A1)) * Rw, 3.5, 3.5, 4);
			}
			for (int32 k = 0; k < 8; ++k)
			{
				const double A = k * PI / 4.0;
				P[Wood].Spar(W, W + FVector(0.0, FMath::Cos(A), FMath::Sin(A)) * (Rw + 16.0), 2.5, 2.0, 4);
			}
			P[Trim].Spar(W - FVector(6.0, 0.0, 0.0), W + FVector(6.0, 0.0, 0.0), 9.0, 9.0, 8, true);
		}
		else
		{
			P[Wood].Spar(FVector(X(0.0) + 10.0, 0.0, DeckZ(0.02) + 70.0), FVector(X(0.0) + 0.13 * L, 0.0, DeckZ(0.1) + 80.0), 7.0, 5.0, 6, true);
		}
	}

	// --- Her boats, on their chocks.
	for (const TPair<double, EOceanShipType>& Bt : OnDeck)
	{
		const FOceanShipSpec& Bs = OceanShips::Spec(Bt.Value);
		const double Zd = DeckZ(Bt.Key);
		constexpr double Chock = 45.0;
		for (double Dx : { -0.28, 0.28 })
		{
			P[DarkWood].Box(FVector(X(Bt.Key) + Dx * Bs.LengthM * 100.0, 0.0, Zd + Chock * 0.5), FVector(12.0, Bs.BeamM * 30.0, Chock * 0.5));
		}
		OpenBoat(FVector(X(Bt.Key), 0.0, Zd + Chock + Bs.DraftM * 100.0), Bs.LengthM * 100.0, Bs.BeamM * 100.0, Bs.DraftM * 100.0, Bs.FreeboardM * 100.0,
			Bt.Value == EOceanShipType::Longboat);
	}

	// --- The bowsprit and jib-boom, with the bobstay down to the stem.
	const FVector BowBase(X(0.93), 0.0, DeckZ(0.93));
	const FVector BowTip(X(1.0) + 0.17 * L, 0.0, Top(1.0) + 0.065 * L);
	const FVector BowDir = (BowTip - BowBase).GetSafeNormal();
	const FVector JibTip = BowTip + BowDir * 0.1 * L;
	P[Wood].Spar(BowBase, BowTip, SparR * 0.8, SparR * 0.6);
	P[Wood].Spar(BowTip - BowDir * 0.05 * L, JibTip, SparR * 0.45, SparR * 0.3);
	P[Rope].Spar(BowTip, FVector(X(1.0) + 10.0, 0.0, Top(1.0) * 0.25), 2.5, 2.5, 4);

	// --- The masts, their tops, shrouds and ratlines, stays and sails (with a little wind on the starboard quarter:
	// the sails belly out to port and forward).
	// A sail set between its four corners, or rolled up along the spar (or down on the bowsprit) from FurlA to FurlB.
	auto Sail = [&](const FVector& P00, const FVector& P10, const FVector& P11, const FVector& P01, const FVector& Belly, const FVector& FurlA, const FVector& FurlB)
	{
		if (!bFurled)
		{
			P[Canvas].Sail(P00, P10, P11, P01, Belly);
			return;
		}
		const double Rf = FMath::Clamp(SparR * 0.9, 12.0, 26.0);
		const FVector Mid = (FurlA + FurlB) * 0.5;
		P[Canvas].Spar(FMath::Lerp(FurlA, FurlB, 0.04), Mid, Rf * 0.6, Rf, 8, true);
		P[Canvas].Spar(Mid, FMath::Lerp(FurlA, FurlB, 0.96), Rf, Rf * 0.6, 8, true);
		// (Tied with gaskets.)
		const int32 Ties = FMath::Max(3, FMath::RoundToInt32((FurlB - FurlA).Size() / 160.0));
		const FVector Along = (FurlB - FurlA).GetSafeNormal() * 3.0;
		for (int32 k = 0; k < Ties; ++k)
		{
			const double U = (k + 0.5) / Ties;
			const FVector At = FMath::Lerp(FurlA, FurlB, U);
			const double R = Rf * FMath::Lerp(1.0, 0.6, FMath::Abs(U * 2.0 - 1.0)) + 1.5;
			P[Rope].Spar(At - Along, At + Along, R, R, 8);
		}
	};
	int32 Tallest = 0;
	for (int32 m = 1; m < NumMasts; ++m)
	{
		Tallest = S.MastHeightM[m] > S.MastHeightM[Tallest] ? m : Tallest;
	}
	for (int32 m = 0; m < NumMasts; ++m)
	{
		const double T = S.MastAt[m], Mx = X(T), Deck = DeckZ(T), H = S.MastHeightM[m] * 100.0;
		const double R0 = SparR * (m == Tallest ? 1.15 : 1.0);
		const EOceanShipRig Rig = S.MastRig[m];
		const bool bSquare = Rig == EOceanShipRig::Square;
		const double TopAt = Deck + H * (bSquare ? 0.6 : 0.72);
		// Lower mast, topmast and (square rig) topgallant, each thinner, overlapping at the tops.
		P[Wood].Spar(FVector(Mx, 0.0, Deck - 10.0), FVector(Mx, 0.0, TopAt + 60.0), R0, R0 * 0.85);
		if (bSquare)
		{
			P[Wood].Spar(FVector(Mx, 0.0, TopAt - 60.0), FVector(Mx, 0.0, Deck + H * 0.86), R0 * 0.7, R0 * 0.55);
			P[Wood].Spar(FVector(Mx, 0.0, Deck + H * 0.83), FVector(Mx, 0.0, Deck + H), R0 * 0.45, R0 * 0.3);
			P[Wood].Box(FVector(Mx - 10.0, 0.0, TopAt), FVector(B * 0.13, B * 0.17, 6.0));
		}
		else
		{
			P[Wood].Spar(FVector(Mx, 0.0, TopAt - 60.0), FVector(Mx, 0.0, Deck + H), R0 * 0.65, R0 * 0.35);
			P[Wood].Box(FVector(Mx, 0.0, TopAt), FVector(R0 * 1.5, B * 0.12, 5.0));
		}
		// A crow's nest high on the tallest mast.
		if (m == Tallest)
		{
			const FVector Cn(Mx, 0.0, Deck + H * 0.86);
			P[Wood].Tube(Cn, Cn + FVector(0.0, 0.0, 85.0), 52.0);
			P[Wood].Disc(Cn, -FVector::UpVector, 52.0, 12);
			P[Wood].Disc(Cn + FVector(0.0, 0.0, 2.0), FVector::UpVector, 52.0, 12);
		}
		// Shrouds from just under the top down to the chains on each side, with ratlines to climb by.
		{
			const int32 NS = H > 3000.0 ? 5 : (H > 2400.0 ? 4 : 3);
			const double Hook = TopAt - 30.0;
			const double Spacing = FMath::Clamp(L * 0.018, 55.0, 95.0);
			for (double Side : { -1.0, 1.0 })
			{
				TArray<FVector> Lo, Hi;
				for (int32 s = 0; s < NS; ++s)
				{
					const double Xs = Mx + 30.0 - s * Spacing;
					const double Ts = TOf(Xs);
					const double Zc = Top(Ts) - 30.0;
					Lo.Add(FVector(Xs, Side * (HalfAtZ(Ts, Zc) + 30.0), Zc));
					Hi.Add(FVector(Mx - 15.0, Side * R0 * 1.1, Hook));
					P[Rope].Spar(Lo.Last(), Hi.Last(), 2.6, 2.6, 4);
				}
				// The chain-wale: a plank outside the hull where the shrouds come down.
				const double Zw = Lo[0].Z - 4.0;
				P[DarkWood].Box(FVector((Lo[0].X + Lo.Last().X) * 0.5, Side * (HalfAtZ(TOf(Lo[0].X), Zw) + 16.0), Zw),
					FVector(FMath::Abs(Lo[0].X - Lo.Last().X) * 0.5 + 25.0, 18.0, 5.0));
				if (Rig != EOceanShipRig::Lateen)
				{
					for (double Z = Lo[0].Z + 50.0; Z < Hook - 60.0; Z += 40.0)
					{
						auto AtZ = [&](int32 i) { return FMath::Lerp(Lo[i], Hi[i], (Z - Lo[i].Z) / (Hi[i].Z - Lo[i].Z)); };
						for (int32 s = 0; s + 1 < NS; ++s)
						{
							P[Rope].Spar(AtZ(s), AtZ(s + 1), 1.3, 1.3, 3);
						}
					}
				}
			}
		}
		// The stay forward (to the bowsprit, or the foot of the mast ahead) and a backstay down to each rail.
		const FVector Head(Mx, 0.0, Deck + H * 0.97);
		P[Rope].Spar(Head, m == 0 ? BowTip : FVector(X(S.MastAt[m - 1]), 0.0, DeckZ(S.MastAt[m - 1]) + 120.0), 3.2, 3.2, 4);
		for (double Side : { -1.0, 1.0 })
		{
			const double Tb = FMath::Max(T - 0.09, 0.02), Zb = Top(Tb) - 30.0;
			P[Rope].Spar(Head - FVector(0.0, 0.0, 40.0), FVector(X(Tb), Side * (HalfAtZ(Tb, Zb) + 20.0), Zb), 2.4, 2.4, 4);
		}

		switch (Rig)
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
				P[Wood].Spar(FVector(Fx - 20.0, -Wt * 1.08, Zt + 20.0), FVector(Fx - 20.0, Wt * 1.08, Zt + 20.0), SparR * 0.6, SparR * 0.6);
				Sail(FVector(Fx, -Wb, Zb), FVector(Fx, Wb, Zb), FVector(Fx, Wt, Zt), FVector(Fx, -Wt, Zt), FVector(0.09 * (Wt + Wb), 0.0, 0.0),
					FVector(Fx - 10.0, -Wt, Zt + 20.0 + SparR), FVector(Fx - 10.0, Wt, Zt + 20.0 + SparR));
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
			P[Wood].Spar(Tack + FVector(0, 0, -20), Clew + FVector(0, 0, -20), SparR * 0.6, SparR * 0.6);
			P[Wood].Spar(Throat + FVector(0, 0, 20), Peak + FVector(0, 0, 20), SparR * 0.5, SparR * 0.5);
			Sail(Tack, Clew, Peak, Throat, FVector(0.0, -0.07 * Boom, 0.0), Tack + FVector(0, 0, SparR), Clew + FVector(0, 0, SparR));
			if (!bFurled) // (the topsail is sent down)
			{
				P[Canvas].Sail(Throat + FVector(0, 0, 40), Peak + FVector(0, 0, 40), FVector(Mx - 30.0, 0.0, Deck + H * 0.95), FVector(Mx - 30.0, 0.0, Deck + H * 0.95),
					FVector(0.0, -0.04 * Boom, 0.0));
			}
			break;
		}
		case EOceanShipRig::Lateen:
		{
			// One long slanting yard, low forward and high aft, with a triangle of sail under it.
			const FVector Fore(Mx + 0.12 * L, 0.0, Deck + H * 0.3), Aft(Mx - 0.2 * L, 0.0, Deck + H * 0.98);
			P[Wood].Spar(Fore, Aft, SparR * 0.5, SparR * 0.5);
			const FVector Foot2(Mx - 0.16 * L, 0.0, Deck + 180.0);
			Sail(Fore, Foot2, Foot2, Aft, FVector(0.0, -0.06 * L, 0.0), Fore - FVector(0, 0, SparR), Aft - FVector(0, 0, SparR));
			break;
		}
		}
	}
	if (NumMasts > 0)
	{
		// Headsails: a jib out to the jib-boom and a staysail inside it.
		const double Mx = X(S.MastAt[0]), Deck = DeckZ(S.MastAt[0]), H = S.MastHeightM[0] * 100.0;
		const FVector Foot(X(0.96), 0.0, Top(0.96) + 60.0);
		Sail(JibTip, Foot, Foot, FVector(Mx + 20.0, 0.0, Deck + H * 0.8), FVector(0.0, -0.05 * L, 0.0), JibTip + FVector(0, 0, SparR), FMath::Lerp(JibTip, BowTip, 0.9) + FVector(0, 0, SparR));
		const FVector Foot2(X(0.88), 0.0, Top(0.88) + 50.0);
		Sail(BowTip, Foot2, Foot2, FVector(Mx + 20.0, 0.0, Deck + H * 0.55), FVector(0.0, -0.04 * L, 0.0), BowTip + FVector(0, 0, SparR), FMath::Lerp(BowTip, BowBase, 0.6) + FVector(0, 0, SparR));

		// The black flag at the top of the tallest mast: a skull and crossbones on both faces.
		const double Fx = X(S.MastAt[Tallest]), Fz = DeckZ(S.MastAt[Tallest]) + S.MastHeightM[Tallest] * 100.0 + 10.0;
		const double Fw = FMath::Clamp(L * 0.055, 180.0, 300.0), Fh = Fw * 0.66;
		// (In harbour, a merchant's plain red one.)
		P[bFurled ? Red : Black].Quad2(FVector(Fx, 0.0, Fz - Fh), FVector(Fx - Fw, 0.0, Fz - Fh), FVector(Fx - Fw, 0.0, Fz), FVector(Fx, 0.0, Fz));
		for (double Face : { -1.0, 1.0 })
		{
			if (bFurled)
			{
				break;
			}
			const FVector Nrm(0.0, Face, 0.0);
			const FVector C(Fx - Fw * 0.5, Face * 1.5, Fz - Fh * 0.45);
			P[White].Disc(C + FVector(0.0, 0.0, Fh * 0.08), Nrm, Fh * 0.17, 12);
			P[White].Quad(C + FVector(-Fh * 0.1, 0.0, -Fh * 0.14), C + FVector(Fh * 0.1, 0.0, -Fh * 0.14), C + FVector(Fh * 0.1, 0.0, -Fh * 0.02),
				C + FVector(-Fh * 0.1, 0.0, -Fh * 0.02), C - Nrm * 10.0);
			for (double Ex : { -1.0, 1.0 })
			{
				P[Black].Disc(C + FVector(Ex * Fh * 0.065, Face * 0.5, Fh * 0.1), Nrm, Fh * 0.045, 8);
			}
			const FVector Cb = C - FVector(0.0, 0.0, Fh * 0.27);
			for (double Sg : { -1.0, 1.0 })
			{
				const FVector Dir(FMath::Cos(PI / 5.0), 0.0, Sg * FMath::Sin(PI / 5.0));
				const FVector Perp(-Dir.Z, 0.0, Dir.X);
				const double Hl = Fh * 0.32, Hw = Fh * 0.035;
				const FVector Bc = Cb + Nrm * 0.3 * (Sg + 1.0);
				P[White].Quad(Bc - Dir * Hl - Perp * Hw, Bc + Dir * Hl - Perp * Hw, Bc + Dir * Hl + Perp * Hw, Bc - Dir * Hl + Perp * Hw, Bc - Nrm * 10.0);
			}
		}
	}

	Emit();
}

void AOceanShip::GetBoardingSpots(TArray<FVector>& Out) const
{
	// Between the masts (clear of them and the hatches on the centreline), the middle of the ship first, a man's height
	// over the deck: dropped there, a sailor lands on the planks.
	const FOceanShipSpec& S = GetSpec();
	const double L = S.LengthM * 100.0, B = S.BeamM * 100.0, F = S.FreeboardM * 100.0;
	if (OceanShips::IsOpenBoat(Type))
	{
		// Just over her gunwales amidships: dropped there, a sailor lands among the thwarts.
		for (const double T : { 0.42, 0.55, 0.3 })
		{
			Out.Add(GetActorTransform().TransformPosition(FVector(-L * 0.5 + T * L, 0.0, F + 110.0)));
		}
		return;
	}
	TArray<float> Masts = S.MastAt;
	Masts.Sort();
	TArray<double> Ts;
	for (int32 i = 0; i + 1 < Masts.Num(); ++i)
	{
		Ts.Add(0.5 * (Masts[i] + Masts[i + 1]));
	}
	Ts.Add(Masts.Num() > 0 ? FMath::Max(double(Masts[0]) - 0.07, 0.2) : 0.5);
	Ts.Add(Masts.Num() > 0 ? FMath::Min(double(Masts.Last()) + 0.07, 0.8) : 0.4);
	Ts.Sort([](double A, double Bt) { return FMath::Abs(A - 0.5) < FMath::Abs(Bt - 0.5); });
	const FTransform& Xf = GetActorTransform();
	for (const double T : Ts)
	{
		double Z = F * (1.0 + 0.3 * FMath::Square(2.0 * T - 1.0)) + 150.0;
		if (S.SternCastle > 0.f && T < S.SternCastle)
		{
			Z += S.SternCastleM * 100.0;
		}
		if (S.Forecastle > 0.f && T > 1.0 - S.Forecastle)
		{
			Z += F * 0.45;
		}
		for (const double Side : { 0.0, 0.2, -0.2 })
		{
			Out.Add(Xf.TransformPosition(FVector(-L * 0.5 + T * L, Side * B, Z)));
		}
	}
}
