#pragma once

// Geometry helpers for the building kit (OceanBuildingKit.cpp): boxes, slabs, prisms, cylinders and walls with openings,
// with UVs in metres along each face (what the building material's patterns are drawn on) and collision.

#include "CoreMinimal.h"
#include "Templates/UnrealTemplate.h"
#include "Algo/Reverse.h"
#include "OceanBuildingKit.h"
#include "ProcPlantMeshes.h"

namespace OceanBuildings
{
namespace Geo
{
	inline FColor As(const FColor& C, ESurf S)
	{
		FColor O = C;
		O.A = uint8(int32(S) * 16 + 8);
		return O;
	}
	/** A painted face: one of a palette (Paint), with plaster's look or boards'. */
	inline FColor Painted(EPaint P, bool bBoards)
	{
		return FColor(uint8(P), bBoards ? 255 : 0, 0, uint8(int32(ESurf::Paint) * 16 + 8));
	}
	inline FColor Tone(const FColor& C, float K)
	{
		if (C.A == uint8(int32(ESurf::Paint) * 16 + 8))
		{
			return C; // (a palette index, not a colour)
		}
		return FColor(uint8(FMath::Clamp(C.R * K, 0.f, 255.f)), uint8(FMath::Clamp(C.G * K, 0.f, 255.f)), uint8(FMath::Clamp(C.B * K, 0.f, 255.f)), C.A);
	}

	/** A place and a turn for furniture: X forward (into the room), Y to the left, Z up. */
	struct FFrame
	{
		FVector O = FVector::ZeroVector;
		double Yaw = 0.0; // degrees
		FFrame() = default;
		FFrame(const FVector& InO, double InYaw) : O(InO), Yaw(InYaw) {}
		FQuat Q() const { return FQuat(FVector::UpVector, FMath::DegreesToRadians(Yaw)); }
		FVector P(double X, double Y, double Z) const { return O + Q().RotateVector(FVector(X, Y, Z)); }
		FVector Dir(const FVector& V) const { return Q().RotateVector(V); }
		FFrame Sub(double X, double Y, double Z, double DYaw = 0.0) const { return FFrame(P(X, Y, Z), Yaw + DYaw); }
	};

	struct FKit
	{
		FProcModel& Model;
		FProcModelSection& S;

		explicit FKit(FProcModel& M) : Model(M), S(M.Section(0)) {}

		/** UVs in metres: across the face (horizontally) and up it (or along X and Y on a level face). */
		static FVector2D UVAt(const FVector& P, const FVector& N)
		{
			FVector T1 = FVector::CrossProduct(FVector::UpVector, N);
			if (T1.SizeSquared() < 1e-6)
			{
				T1 = FVector(1.0, 0.0, 0.0);
			}
			T1.Normalize();
			const FVector T2 = FVector::CrossProduct(N, T1).GetSafeNormal();
			return FVector2D(FVector::DotProduct(P, T1), FVector::DotProduct(P, T2)) * 0.01;
		}

		/** The way the grain runs in the beam being drawn (zero: across the face, as UVAt has it). */
		FVector Grain = FVector::ZeroVector;
		static bool IsTimber(const FColor& Col) { return Col.A / 16 == int32(ESurf::Timber); }
		/** UVs for a face of that colour: on timber, U runs along the grain. */
		FVector2D UVFor(const FVector& P, const FVector& N, const FColor& Col) const
		{
			if (IsTimber(Col) && !Grain.IsNearlyZero())
			{
				const FVector T1 = (Grain - N * FVector::DotProduct(Grain, N));
				if (T1.SizeSquared() > 0.05)
				{
					const FVector T = T1.GetSafeNormal();
					return FVector2D(FVector::DotProduct(P, T), FVector::DotProduct(P, FVector::CrossProduct(N, T))) * 0.01;
				}
			}
			return UVAt(P, N);
		}

		/** A flat convex polygon facing N. */
		void Poly(TArrayView<const FVector> P, const FVector& N, const FColor& Col)
		{
			const int32 Base = S.Positions.Num();
			for (const FVector& V : P)
			{
				S.AddVertex(V, N, UVFor(V, N, Col), Col);
			}
			for (int32 i = 1; i + 1 < P.Num(); ++i)
			{
				S.AddTriFacing(Base, Base + i, Base + i + 1, N);
			}
		}
		void Quad(const FVector& A, const FVector& B, const FVector& C, const FVector& D, const FVector& N, const FColor& Col)
		{
			const FVector P[4] = { A, B, C, D };
			Poly(P, N, Col);
		}
		void Tri(const FVector& A, const FVector& B, const FVector& C, const FVector& N, const FColor& Col)
		{
			const FVector P[3] = { A, B, C };
			Poly(P, N, Col);
		}
		/**
		 * A smooth sheet of NU by NV points (P[u * NV + v]) on the side Up points to: its points shared between its squares, so
		 * it is shaded round. UVs as on a level or upright face facing Up; Col gives each point's colour (one surface for all).
		 */
		void Sheet(const TArray<FVector>& P, int32 NU, int32 NV, const FVector& Up, TFunctionRef<FColor(int32, int32)> Col)
		{
			TArray<int32> Ids;
			Ids.SetNum(P.Num());
			for (int32 u = 0; u < NU; ++u)
			{
				for (int32 v = 0; v < NV; ++v)
				{
					const FVector Du = P[FMath::Min(u + 1, NU - 1) * NV + v] - P[FMath::Max(u - 1, 0) * NV + v];
					const FVector Dv = P[u * NV + FMath::Min(v + 1, NV - 1)] - P[u * NV + FMath::Max(v - 1, 0)];
					FVector N = FVector::CrossProduct(Du, Dv).GetSafeNormal();
					N = N.IsNearlyZero() ? Up : (FVector::DotProduct(N, Up) < 0.0 ? -N : N);
					const FVector& At = P[u * NV + v];
					Ids[u * NV + v] = S.AddVertex(At, N, UVAt(At, Up), Col(u, v));
				}
			}
			for (int32 u = 0; u + 1 < NU; ++u)
			{
				for (int32 v = 0; v + 1 < NV; ++v)
				{
					const int32 A = Ids[u * NV + v], B = Ids[u * NV + v + 1], C = Ids[(u + 1) * NV + v + 1], D = Ids[(u + 1) * NV + v];
					S.AddTriFacing(A, B, C, Up);
					S.AddTriFacing(A, C, D, Up);
				}
			}
		}
		/** The same polygon facing both ways (thin cloth, a sail). */
		void PolyBoth(TArrayView<const FVector> P, const FVector& N, const FColor& Col)
		{
			Poly(P, N, Col);
			// (A little behind it: Nanite keeps only one of two triangles in the same place.)
			TArray<FVector> R;
			for (const FVector& V : P)
			{
				R.Add(V - N * 0.6);
			}
			Algo::Reverse(R);
			Poly(R, -N, Col);
		}

		/**
		 * A box turned by Q round its centre. Faces 0 -X, 1 +X, 2 -Y, 3 +Y, 4 -Z, 5 +Z (in its own axes), each its own
		 * colour; Skip: a bit per face left out.
		 */
		void OBB(const FVector& Ctr, const FQuat& Q, const FVector& H, const FColor* Cols, uint8 Skip = 0)
		{
			auto C = [&](double X, double Y, double Z) { return Ctr + Q.RotateVector(FVector(X * H.X, Y * H.Y, Z * H.Z)); };
			const FVector Ax = Q.GetAxisX(), Ay = Q.GetAxisY(), Az = Q.GetAxisZ();
			const TGuardValue<FVector> Along(Grain, H.X >= H.Y && H.X >= H.Z ? Ax : (H.Y >= H.Z ? Ay : Az));
			if (!(Skip & 1)) Quad(C(-1, -1, -1), C(-1, 1, -1), C(-1, 1, 1), C(-1, -1, 1), -Ax, Cols[0]);
			if (!(Skip & 2)) Quad(C(1, -1, -1), C(1, 1, -1), C(1, 1, 1), C(1, -1, 1), Ax, Cols[1]);
			if (!(Skip & 4)) Quad(C(-1, -1, -1), C(1, -1, -1), C(1, -1, 1), C(-1, -1, 1), -Ay, Cols[2]);
			if (!(Skip & 8)) Quad(C(-1, 1, -1), C(1, 1, -1), C(1, 1, 1), C(-1, 1, 1), Ay, Cols[3]);
			if (!(Skip & 16)) Quad(C(-1, -1, -1), C(1, -1, -1), C(1, 1, -1), C(-1, 1, -1), -Az, Cols[4]);
			if (!(Skip & 32)) Quad(C(-1, -1, 1), C(1, -1, 1), C(1, 1, 1), C(-1, 1, 1), Az, Cols[5]);
		}
		void OBB(const FVector& Ctr, const FQuat& Q, const FVector& H, const FColor& Col, uint8 Skip = 0)
		{
			const FColor Cols[6] = { Col, Col, Col, Col, Col, Col };
			OBB(Ctr, Q, H, Cols, Skip);
		}
		void Box(const FVector& Mn, const FVector& Mx, const FColor& Col, uint8 Skip = 0)
		{
			OBB((Mn + Mx) * 0.5, FQuat::Identity, (Mx - Mn) * 0.5, Col, Skip);
		}
		void Box(const FVector& Mn, const FVector& Mx, const FColor* Cols, uint8 Skip = 0)
		{
			OBB((Mn + Mx) * 0.5, FQuat::Identity, (Mx - Mn) * 0.5, Cols, Skip);
		}
		/** A box in a frame: Mn and Mx in the frame's axes. */
		void Piece(const FFrame& F, const FVector& Mn, const FVector& Mx, const FColor& Col, bool bCollide = false, uint8 Skip = 0)
		{
			const FVector Mid = (Mn + Mx) * 0.5;
			OBB(F.P(Mid.X, Mid.Y, Mid.Z), F.Q(), (Mx - Mn) * 0.5, Col, Skip);
			if (bCollide)
			{
				CollideFramed(F, Mn, Mx);
			}
		}

		/**
		 * A cylinder (or cone, or frustum) up its own Z from Base, turned by Q: R0 at the bottom, R1 at the top, smooth
		 * sides; caps if asked.
		 */
		void Cyl(const FVector& Base, const FQuat& Q, double R0, double R1, double H, int32 Sides, const FColor& Col, bool bTop = true, bool bBottom = false,
			double Phase = 0.0, bool bSmooth = true)
		{
			const FVector Up = Q.GetAxisZ();
			const double Slope = (R0 - R1) / FMath::Max(H, 1.0);
			const TGuardValue<FVector> Along(Grain, Up);
			// (On timber the grain runs up the pole: U along it.)
			auto Uv = [bTimber = IsTimber(Col)](double Round, double High) { return bTimber ? FVector2D(High, Round) : FVector2D(Round, High); };
			TArray<int32> Lo, Hi;
			for (int32 i = 0; i <= Sides; ++i)
			{
				const double A = Phase + 2.0 * PI * i / Sides;
				const FVector Out = Q.RotateVector(FVector(FMath::Cos(A), FMath::Sin(A), 0.0));
				const FVector N = (Out + Up * Slope).GetSafeNormal();
				const FVector P0 = Base + Out * R0, P1 = Base + Up * H + Out * R1;
				if (bSmooth)
				{
					Lo.Add(S.AddVertex(P0, N, Uv(double(i) / Sides * 2.0 * PI * FMath::Max(R0, R1) * 0.01, 0.0), Col));
					Hi.Add(S.AddVertex(P1, N, Uv(double(i) / Sides * 2.0 * PI * FMath::Max(R0, R1) * 0.01, H * 0.01), Col));
				}
				else
				{
					Lo.Add(-1);
					Hi.Add(-1);
				}
			}
			for (int32 i = 0; i < Sides; ++i)
			{
				const double A = Phase + 2.0 * PI * (i + 0.5) / Sides;
				const FVector Out = Q.RotateVector(FVector(FMath::Cos(A), FMath::Sin(A), 0.0));
				if (bSmooth)
				{
					S.AddTriFacing(Lo[i], Lo[i + 1], Hi[i + 1], Out);
					S.AddTriFacing(Lo[i], Hi[i + 1], Hi[i], Out);
				}
				else
				{
					const double A0 = Phase + 2.0 * PI * i / Sides, A1 = Phase + 2.0 * PI * (i + 1) / Sides;
					const FVector O0 = Q.RotateVector(FVector(FMath::Cos(A0), FMath::Sin(A0), 0.0)), O1 = Q.RotateVector(FVector(FMath::Cos(A1), FMath::Sin(A1), 0.0));
					const FVector N = (Out + Up * Slope).GetSafeNormal();
					Quad(Base + O0 * R0, Base + O1 * R0, Base + Up * H + O1 * R1, Base + Up * H + O0 * R1, N, Col);
				}
			}
			auto Cap = [&](double Z, double R, const FVector& N)
			{
				if (R <= 0.5)
				{
					return;
				}
				TArray<FVector> P;
				for (int32 i = 0; i < Sides; ++i)
				{
					const double A = Phase + 2.0 * PI * i / Sides;
					P.Add(Base + Up * Z + Q.RotateVector(FVector(FMath::Cos(A), FMath::Sin(A), 0.0)) * R);
				}
				Poly(P, N, Col);
			};
			if (bTop)
			{
				Cap(H, R1, Up);
			}
			if (bBottom)
			{
				Cap(0.0, R0, -Up);
			}
		}
		/** A cylinder lying from A to B. */
		void Rod(const FVector& A, const FVector& B, double R, int32 Sides, const FColor& Col, bool bCaps = true)
		{
			const FVector D = B - A;
			const FQuat Q = FQuat::FindBetweenNormals(FVector::UpVector, D.GetSafeNormal());
			Cyl(A, Q, R, R, D.Size(), Sides, Col, bCaps, bCaps);
		}
		/** A thin box from A to B (a beam, a brace), W wide (across, level) and T thick. */
		void Beam(const FVector& A, const FVector& B, double W, double T, const FColor& Col)
		{
			const FVector D = B - A;
			const double L = D.Size();
			if (L < 1.0)
			{
				return;
			}
			const FVector X = D / L;
			FVector Y = FVector::CrossProduct(FVector::UpVector, X);
			if (Y.SizeSquared() < 1e-4)
			{
				Y = FVector(0.0, 1.0, 0.0);
			}
			Y.Normalize();
			const FVector Z = FVector::CrossProduct(X, Y);
			const FQuat Q(FMatrix(X, Y, Z, FVector::ZeroVector));
			OBB((A + B) * 0.5, Q, FVector(L * 0.5, W * 0.5, T * 0.5), Col);
		}

		// --- collision ---
		void Collide(const FVector& Mn, const FVector& Mx)
		{
			Model.Boxes.Add(FBox(FVector::Min(Mn, Mx), FVector::Max(Mn, Mx)));
		}
		void Hull(TArray<FVector> Pts)
		{
			Model.ConvexHulls.Add(MoveTemp(Pts));
		}
		/** A box in a frame: an axis-aligned box if the frame is square to the axes, a hull if not. */
		void CollideFramed(const FFrame& F, const FVector& Mn, const FVector& Mx)
		{
			TArray<FVector> Pts;
			for (int32 i = 0; i < 8; ++i)
			{
				Pts.Add(F.P((i & 1) ? Mx.X : Mn.X, (i & 2) ? Mx.Y : Mn.Y, (i & 4) ? Mx.Z : Mn.Z));
			}
			const double Turn = FMath::Fmod(FMath::Abs(F.Yaw), 90.0);
			if (Turn < 0.01 || Turn > 89.99)
			{
				FBox B(Pts);
				Collide(B.Min, B.Max);
			}
			else
			{
				Hull(MoveTemp(Pts));
			}
		}
	};

	/** An opening in a wall: along the wall from A0 to A1, from Z0 up to Z1. */
	struct FOpening
	{
		double A0 = 0.0, A1 = 0.0, Z0 = 0.0, Z1 = 0.0;
		enum EType : uint8 { Door, Window, Glazed, Arch, BigDoor } Type = Window;
		bool bShutters = false;
		bool bGrille = false;
		bool bLattice = false; // a church's leaded lattice in place of the mullion and transom
	};

	/** How a wall looks: its outside, its inside, and the sides of its openings. */
	struct FWallLook
	{
		FColor Out, In, Reveal;
	};

	/**
	 * A straight wall, Axis 1: running along Y (its face looks along X), Axis 0: along X. Its outer face is at Plane,
	 * facing Sign (+1 or -1) along the other axis; T thick (inwards), from A0 to A1 along it and from Z0 up to Z1.
	 * The openings are cut out of it (nothing is put in them here). bTop: draw its top (seen from inside under an open
	 * roof). bEnds: draw its ends.
	 */
	inline void Wall(FKit& K, int32 Axis, double Plane, double Sign, double T, double A0, double A1, double Z0, double Z1,
		TArrayView<const FOpening> Ops, const FWallLook& L, bool bTop = true, bool bEnds = false)
	{
		const double N0 = FMath::Min(Plane, Plane - Sign * T), N1 = FMath::Max(Plane, Plane - Sign * T);
		auto P = [Axis](double A, double N, double Z) { return Axis == 1 ? FVector(N, A, Z) : FVector(A, N, Z); };
		TArray<double> As = { A0, A1 }, Zs = { Z0, Z1 };
		for (const FOpening& O : Ops)
		{
			As.Add(FMath::Clamp(O.A0, A0, A1));
			As.Add(FMath::Clamp(O.A1, A0, A1));
			Zs.Add(FMath::Clamp(O.Z0, Z0, Z1));
			Zs.Add(FMath::Clamp(O.Z1, Z0, Z1));
		}
		As.Sort();
		Zs.Sort();
		auto Unique = [](TArray<double>& V)
		{
			TArray<double> O;
			for (double X : V)
			{
				if (O.Num() == 0 || X - O.Last() > 0.5)
				{
					O.Add(X);
				}
			}
			V = MoveTemp(O);
		};
		Unique(As);
		Unique(Zs);
		// Which faces of a box are which: the outer, the inner, and the rest.
		int32 OutFace, InFace;
		if (Axis == 1)
		{
			OutFace = Sign > 0 ? 1 : 0;
			InFace = Sign > 0 ? 0 : 1;
		}
		else
		{
			OutFace = Sign > 0 ? 3 : 2;
			InFace = Sign > 0 ? 2 : 3;
		}
		const int32 EndLo = Axis == 1 ? 2 : 0, EndHi = Axis == 1 ? 3 : 1;
		for (int32 i = 0; i + 1 < As.Num(); ++i)
		{
			const double a0 = As[i], a1 = As[i + 1], am = (a0 + a1) * 0.5;
			int32 j = 0;
			while (j + 1 < Zs.Num())
			{
				auto Solid = [&](int32 Row)
				{
					const double zm = (Zs[Row] + Zs[Row + 1]) * 0.5;
					for (const FOpening& O : Ops)
					{
						if (am > O.A0 && am < O.A1 && zm > O.Z0 && zm < O.Z1)
						{
							return false;
						}
					}
					return true;
				};
				if (!Solid(j))
				{
					++j;
					continue;
				}
				int32 k = j;
				while (k + 1 < Zs.Num() - 1 && Solid(k + 1))
				{
					++k;
				}
				const double z0 = Zs[j], z1 = Zs[k + 1];
				FColor Cols[6] = { L.Reveal, L.Reveal, L.Reveal, L.Reveal, L.Reveal, L.Reveal };
				Cols[OutFace] = L.Out;
				Cols[InFace] = L.In;
				uint8 Skip = 0;
				if (z0 <= Z0 + 0.5)
				{
					Skip |= 16;
				}
				if (z1 >= Z1 - 0.5 && !bTop)
				{
					Skip |= 32;
				}
				if (!bEnds && a0 <= A0 + 0.5)
				{
					Skip |= uint8(1 << EndLo);
				}
				if (!bEnds && a1 >= A1 - 0.5)
				{
					Skip |= uint8(1 << EndHi);
				}
				const FVector Mn = P(a0, N0, z0), Mx = P(a1, N1, z1);
				K.Box(FVector::Min(Mn, Mx), FVector::Max(Mn, Mx), Cols, Skip);
				j = k + 1;
			}
		}
	}

	/** The wall's collision: whole but for its doorways (windows are solid: nobody climbs through them). */
	inline void WallCollision(FKit& K, int32 Axis, double Plane, double Sign, double T, double A0, double A1, double Z0, double Z1, TArrayView<const FOpening> Ops)
	{
		const double N0 = FMath::Min(Plane, Plane - Sign * T), N1 = FMath::Max(Plane, Plane - Sign * T);
		auto P = [Axis](double A, double N, double Z) { return Axis == 1 ? FVector(N, A, Z) : FVector(A, N, Z); };
		TArray<const FOpening*> Doors;
		for (const FOpening& O : Ops)
		{
			if (O.Type == FOpening::Door || O.Type == FOpening::Arch || O.Type == FOpening::BigDoor)
			{
				Doors.Add(&O);
			}
		}
		Doors.Sort([](const FOpening& L, const FOpening& R) { return L.A0 < R.A0; });
		double At = A0;
		for (const FOpening* D : Doors)
		{
			if (D->A0 > At + 1.0)
			{
				K.Collide(P(At, N0, Z0), P(D->A0, N1, Z1));
			}
			if (D->Z1 < Z1 - 1.0)
			{
				K.Collide(P(D->A0, N0, D->Z1), P(D->A1, N1, Z1));
			}
			At = FMath::Max(At, D->A1);
		}
		if (A1 > At + 1.0)
		{
			K.Collide(P(At, N0, Z0), P(A1, N1, Z1));
		}
	}

	/**
	 * A roof over the rectangle X0..X1, Y0..Y1 (the walls' outsides), its eaves at Ze where they meet the walls.
	 * RidgeAxis 0: the ridge runs along X, 1: along Y. Hip 0: gable ends, 1: hipped all round (a pyramid on a square).
	 * The slabs are T thick, their tops Top, their undersides Under; the eaves hang Overhang out past the walls and the
	 * gable ends Verge (VergeLo / VergeHi at the low and high end along the ridge, if they differ). Returns the ridge
	 * height. Adds a hull over it for collision.
	 */
	struct FRoofShape
	{
		double X0 = 0, X1 = 0, Y0 = 0, Y1 = 0, Ze = 0;
		int32 RidgeAxis = 1;
		double Pitch = 45.0, Hip = 0.0, Overhang = 40.0, VergeLo = 30.0, VergeHi = 30.0, T = 18.0;
	};
	inline double Roof(FKit& K, const FRoofShape& R, const FColor& Top, const FColor& Under, const FColor& Edge, bool bCollide = true,
		double* OutRidge0 = nullptr, double* OutRidge1 = nullptr)
	{
		// (a, b): along the ridge and across it.
		const bool bX = R.RidgeAxis == 0;
		const double a0 = bX ? R.X0 : R.Y0, a1 = bX ? R.X1 : R.Y1;
		const double b0 = bX ? R.Y0 : R.X0, b1 = bX ? R.Y1 : R.X1;
		auto P = [bX](double A, double B, double Z) { return bX ? FVector(A, B, Z) : FVector(B, A, Z); };
		const double Tan = FMath::Tan(FMath::DegreesToRadians(R.Pitch));
		const double Hb = (b1 - b0) * 0.5, Bm = (b0 + b1) * 0.5;
		const double Zr = R.Ze + Hb * Tan;
		const double Ov = R.Overhang;
		const double Zeave = R.Ze - Ov * Tan;
		const double Down = R.T / FMath::Cos(FMath::DegreesToRadians(R.Pitch)); // (straight down through the slab)
		const bool bHip = R.Hip > 0.0;
		double HipLen = R.Hip * Hb;
		HipLen = FMath::Min(HipLen, (a1 - a0) * 0.5);
		const double ea0 = bHip ? a0 - Ov : a0 - R.VergeLo, ea1 = bHip ? a1 + Ov : a1 + R.VergeHi;
		const double ra0 = bHip ? a0 + HipLen : ea0, ra1 = bHip ? a1 - HipLen : ea1;
		const double eb0 = b0 - Ov, eb1 = b1 + Ov;
		if (OutRidge0)
		{
			*OutRidge0 = ra0;
		}
		if (OutRidge1)
		{
			*OutRidge1 = ra1;
		}
		// One slab: its top face, its underside (straight below) and the edges named in Edges (bit i: from point i to i+1).
		auto Slab = [&](TArrayView<const FVector> Pts, uint8 Edges)
		{
			const FVector N = FVector::CrossProduct(Pts[1] - Pts[0], Pts[2] - Pts[0]).GetSafeNormal();
			const FVector Nup = N.Z < 0.0 ? -N : N;
			K.Poly(Pts, Nup, Top);
			TArray<FVector> Low;
			for (const FVector& V : Pts)
			{
				Low.Add(V - FVector(0.0, 0.0, Down));
			}
			K.Poly(Low, -Nup, Under);
			const int32 Num = Pts.Num();
			FVector Mid = FVector::ZeroVector;
			for (const FVector& V : Pts)
			{
				Mid += V / Num;
			}
			for (int32 i = 0; i < Num; ++i)
			{
				if (!(Edges & (1 << i)))
				{
					continue;
				}
				const int32 j = (i + 1) % Num;
				FVector Out = (Pts[i] + Pts[j]) * 0.5 - Mid;
				Out.Z = 0.0;
				K.Quad(Pts[i], Pts[j], Low[j], Low[i], Out.GetSafeNormal(), Edge);
			}
		};
		{
			// The low-b slope: eave edge (0-1), then up to the ridge (2-3); edges: eave, and the verges on a gable.
			const FVector S0[4] = { P(ea0, eb0, Zeave), P(ea1, eb0, Zeave), P(ra1, Bm, Zr), P(ra0, Bm, Zr) };
			Slab(S0, bHip ? 0b0001 : 0b1011);
			const FVector S1[4] = { P(ea0, eb1, Zeave), P(ea1, eb1, Zeave), P(ra1, Bm, Zr), P(ra0, Bm, Zr) };
			Slab(S1, bHip ? 0b0001 : 0b1011);
		}
		if (bHip)
		{
			const FVector H0[3] = { P(ea0, eb0, Zeave), P(ea0, eb1, Zeave), P(ra0, Bm, Zr) };
			Slab(H0, 0b001);
			const FVector H1[3] = { P(ea1, eb0, Zeave), P(ea1, eb1, Zeave), P(ra1, Bm, Zr) };
			Slab(H1, 0b001);
		}
		if (bCollide)
		{
			K.Hull({ P(ea0, eb0, Zeave), P(ea1, eb0, Zeave), P(ea0, eb1, Zeave), P(ea1, eb1, Zeave), P(ra0, Bm, Zr), P(ra1, Bm, Zr),
				P(a0, b0, R.Ze - 5.0), P(a1, b0, R.Ze - 5.0), P(a0, b1, R.Ze - 5.0), P(a1, b1, R.Ze - 5.0) });
		}
		return Zr;
	}

	/** How a roof's covering is shaped (RoofSkin). */
	struct FRoofSkin
	{
		/** Thatch or turf: one thick smooth layer with its eaves and verges rolled over. Otherwise courses of tiles or slates. */
		bool bSoft = false;
		double Course = 22.0;   // hard: the courses' spacing up the slope (cm)
		double Step = 1.8;      // hard: how far each course's lower edge stands proud of the one below (cm)
		double Round = 0.85;    // soft: the eaves' roll, as a share of the thickness
		double Bulge = 3.0;     // soft: how far the middle of a slope swells (cm)
		bool bRidge = false;    // thatch: a thick saddle of straw (or palm) laid over the ridge
		bool bScallops = false; // ... cut in scallops along its foot and pegged down with crossed hazel rods
		double Lift = 0.0;      // soft: how far the layer stands above the roof's plane (and so above the walls' tops)
	};
	/** Roof (above) with depth: the same shape and collision, its covering as Skin has it. */
	double RoofSkin(FKit& K, const FRoofShape& R, const FRoofSkin& Skin, const FColor& Top, const FColor& Under, const FColor& Edge, bool bCollide = true,
		double* OutRidge0 = nullptr, double* OutRidge1 = nullptr);

	/** How a building has settled with the years (Age). */
	struct FAging
	{
		int32 RidgeAxis = 1;
		double Top = 0.0, Zr = 0.0, R0 = 0.0, R1 = 0.0; // the walls' top, the ridge's height and its ends along RidgeAxis
		double Sag = 0.0;                             // cm the ridge sags in its middle
		FVector2D Lean = FVector2D::ZeroVector;       // cm it leans per metre up
		double Lumps = 0.0;                           // cm: thatch and turf lie unevenly
		uint32 Seed = 1;
	};
	/** Bends the vertices from FirstVertex on (a sagging ridge, a slight lean, lumpy thatch) and works out their normals again. */
	void Age(FProcModelSection& S, int32 FirstVertex, const FAging& A);

	/** The triangle of wall under a gable (Axis, Plane, Sign, T as for Wall), from A0 to A1 at Zb up to its apex at Za. */
	inline void Gable(FKit& K, int32 Axis, double Plane, double Sign, double T, double A0, double A1, double Zb, double Za, const FWallLook& L)
	{
		auto P = [Axis](double A, double N, double Z) { return Axis == 1 ? FVector(N, A, Z) : FVector(A, N, Z); };
		const FVector Nout = Axis == 1 ? FVector(Sign, 0.0, 0.0) : FVector(0.0, Sign, 0.0);
		const double Ni = Plane - Sign * T, Am = (A0 + A1) * 0.5;
		K.Tri(P(A0, Plane, Zb), P(A1, Plane, Zb), P(Am, Plane, Za), Nout, L.Out);
		K.Tri(P(A0, Ni, Zb), P(A1, Ni, Zb), P(Am, Ni, Za), -Nout, L.In);
	}

	// --- shared colours ---
	inline FColor Wood() { return Surf(112, 78, 48, ESurf::Timber); }
	inline FColor DarkWood() { return Surf(80, 56, 36, ESurf::Timber); }
	inline FColor Boards() { return Surf(136, 100, 62, ESurf::Planks); }
	inline FColor IronCol() { return Surf(52, 50, 48, ESurf::Iron); }
	inline FColor Flame() { return Surf(255, 168, 72, ESurf::Fire); }
	inline FColor StoneCol() { return Surf(160, 154, 142, ESurf::Ashlar); }
	inline FColor RubbleCol() { return Surf(136, 130, 120, ESurf::Rubble); }
	inline FColor Linen() { return Surf(228, 220, 198, ESurf::Cloth); }
	inline FColor Sacking() { return Surf(190, 164, 116, ESurf::Cloth); }

	/** What a room is furnished as. */
	enum class EFurnish : uint8 { None, Cottage, Parlour, Shop, Tavern, Chapel, Church, Warehouse, Barracks, Mill };

	/** A room to furnish: its inside (cm), where its door is on its +X wall, and where its hearth is. */
	struct FRoom
	{
		double X0 = 0, X1 = 0, Y0 = 0, Y1 = 0;
		double DoorY = 0, DoorW = 130;
		int32 HearthSide = -1; // -1 none, 0 on the Y0 wall, 1 on the Y1 wall
		double HearthX = 0;
		double Ceiling = 270;  // the room's height
		uint32 Seed = 1;
		EStyle Style = EStyle::Timber;
		bool bBuildHearth = true; // false: the house built it already (with its chimney), keep clear of it
	};

	/** The fireplace against a side wall (the frame's X looks into the room, its O on the wall at the floor) and its chimney breast up to ChimneyTop. */
	void Hearth(FKit& K, const FFrame& F, double Width, double ChimneyTop, bool bPot);
	/** A lantern on a bracket out from a wall (the frame's X looks out of the wall, O on its face). */
	void WallLantern(FKit& K, const FFrame& F);
	/** Everything in a room. */
	void Furnish(FKit& K, EFurnish What, const FRoom& R);

	// Pieces of furniture (the frame on the floor where the piece stands, its X its front).
	void Table(FKit& K, const FFrame& F, double L, double W, bool bCandle);
	void Stool(FKit& K, const FFrame& F);
	void Chair(FKit& K, const FFrame& F);
	void Bench(FKit& K, const FFrame& F, double L);
	void Barrel(FKit& K, const FVector& Base, double Scale, bool bLying, double Yaw = 0.0);
	void Crate(FKit& K, const FFrame& F, double Size);
	void Sack(FKit& K, const FFrame& F);
	void Candle(FKit& K, const FVector& At);
	/** A gilt cross on a wall (the frame on the wall at its middle, X out of the wall). */
	void Cross(FKit& K, const FFrame& F, double H);

	/** The footprint, height and far stand-ins of the pieces BuildPart makes. */
	void PartInfo(EKind Kind, int32 Variant, FMeshDef& Def);

	/** The other pieces of the catalogue (the fort, the harbour, the streets): see OceanBuildingParts.cpp. */
	void BuildPart(FKit& K, EKind Kind, EStyle Style, int32 Variant);

	/** The yards' and gardens' pieces (OceanBuildingYard.cpp): false for any other kind. */
	bool BuildYardPart(FKit& K, EKind Kind, int32 Variant);
	bool YardPartInfo(EKind Kind, int32 Variant, FMeshDef& Def);
}
}
