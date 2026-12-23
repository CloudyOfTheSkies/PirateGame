// The sea plants' and corals' models (OceanSeaPlants.h). Centimetres, X forward, Z up, the base at the origin. Vertex
// colours are sRGB albedo; their alpha is how far the vertex sways (0 at the root .. 1 at the free tip), read by
// M_OW_SeaPlants.

#include "OceanSeaPlants.h"
#include "ProcPlantMeshes.h"
#include "ProcWorldNoise.h"

namespace OceanSeaPlants
{
namespace
{
using FSec = FProcModelSection;
const FVector Up(0.0, 0.0, 1.0);

FColor Col(const FLinearColor& Linear, float Sway)
{
	FColor C = Linear.GetClamped().ToFColor(true);
	C.A = uint8(FMath::Clamp(Sway, 0.f, 1.f) * 255.f + 0.5f);
	return C;
}

FLinearColor Mix(const FLinearColor& A, const FLinearColor& B, float T)
{
	return A + (B - A) * FMath::Clamp(T, 0.f, 1.f);
}

FLinearColor Vary(const FLinearColor& C, FProcRandom& Rng, float Bright, float Hue)
{
	const float B = 1.f + Rng.Range(-Bright, Bright);
	FLinearColor O = C * B;
	O.R *= 1.f + Rng.Range(-Hue, Hue);
	O.B *= 1.f + Rng.Range(-Hue, Hue);
	O.A = 1.f;
	return O.GetClamped();
}

FVector Horizontal(float Angle)
{
	return FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
}

FVector RandomDisk(FProcRandom& Rng, float Radius)
{
	const float A = Rng.Range(0.f, 2.f * PI);
	const float R = Radius * FMath::Sqrt(Rng.Unit());
	return FVector(FMath::Cos(A) * R, FMath::Sin(A) * R, 0.0);
}

FVector RotateAbout(const FVector& V, const FVector& Axis, float Angle)
{
	return V.RotateAngleAxisRad(Angle, Axis.GetSafeNormal());
}

/** Vertex normals from the faces that use them (from FirstVert and FirstIndex on). */
void SmoothNormals(FSec& S, int32 FirstVert, int32 FirstIndex)
{
	const int32 Nv = S.Positions.Num() - FirstVert;
	TArray<FVector3f> Acc;
	Acc.SetNumZeroed(Nv);
	for (int32 t = FirstIndex; t + 2 < S.Indices.Num(); t += 3)
	{
		const int32 A = S.Indices[t], B = S.Indices[t + 1], C = S.Indices[t + 2];
		const FVector3f F = FVector3f::CrossProduct(S.Positions[C] - S.Positions[A], S.Positions[B] - S.Positions[A]);
		if (A >= FirstVert) Acc[A - FirstVert] += F;
		if (B >= FirstVert) Acc[B - FirstVert] += F;
		if (C >= FirstVert) Acc[C - FirstVert] += F;
	}
	for (int32 v = 0; v < Nv; ++v)
	{
		const FVector3f N = Acc[v].GetSafeNormal();
		S.Normals[FirstVert + v] = N.IsNearlyZero() ? FVector3f(0.f, 0.f, 1.f) : N;
	}
}

/**
 * A tube along a path (a radius and a colour at each point), Sides round, closed at its far end. Flat < 1 squashes its
 * cross-section along FlatUp (elkhorn's flat branches); it stays Radius wide across.
 */
void Tube(FSec& S, const TArray<FVector>& P, const TArray<float>& R, const TArray<FColor>& C, int32 Sides, float Flat = 1.f, const FVector& FlatUp = Up)
{
	const int32 N = P.Num();
	if (N < 2)
	{
		return;
	}
	const int32 First = S.Positions.Num();
	FVector T0 = (P[1] - P[0]).GetSafeNormal();
	FVector Ref = FVector::CrossProduct(T0, FMath::Abs(T0.Z) < 0.9 ? Up : FVector(1.0, 0.0, 0.0)).GetSafeNormal();
	for (int32 k = 0; k < N; ++k)
	{
		const FVector T = (P[FMath::Min(k + 1, N - 1)] - P[FMath::Max(k - 1, 0)]).GetSafeNormal();
		FVector A = Flat < 1.f ? FlatUp - T * FVector::DotProduct(FlatUp, T) : Ref - T * FVector::DotProduct(Ref, T);
		A = A.SizeSquared() > 1e-6 ? A.GetSafeNormal() : FVector::CrossProduct(T, FVector(1.0, 0.0, 0.0)).GetSafeNormal();
		Ref = A;
		const FVector B = FVector::CrossProduct(T, A);
		for (int32 a = 0; a < Sides; ++a)
		{
			const float Ang = 2.f * PI * a / Sides;
			const float Ca = FMath::Cos(Ang), Sa = FMath::Sin(Ang);
			const FVector Off = A * (Ca * R[k] * Flat) + B * (Sa * R[k]);
			const FVector Nrm = (A * (Ca / FMath::Max(Flat, 0.05f)) + B * Sa).GetSafeNormal();
			S.AddVertex(P[k] + Off, Nrm, FVector2D(float(a) / Sides, float(k) / (N - 1)), C[k]);
		}
	}
	for (int32 k = 0; k + 1 < N; ++k)
	{
		for (int32 a = 0; a < Sides; ++a)
		{
			const int32 V00 = First + k * Sides + a, V01 = First + k * Sides + (a + 1) % Sides;
			const int32 V10 = V00 + Sides, V11 = V01 + Sides;
			const FVector Mid = 0.5 * (P[k] + P[k + 1]);
			const FVector Out = FVector(S.Positions[V00] + S.Positions[V11]) * 0.5 - Mid;
			S.AddTriFacing(V00, V10, V11, Out);
			S.AddTriFacing(V00, V11, V01, Out);
		}
	}
	// The tip.
	const FVector Tl = (P[N - 1] - P[N - 2]).GetSafeNormal();
	const int32 Tip = S.AddVertex(P[N - 1] + Tl * R[N - 1] * 0.6f, Tl, FVector2D(0.5, 1.0), C[N - 1]);
	const int32 Last = First + (N - 1) * Sides;
	for (int32 a = 0; a < Sides; ++a)
	{
		S.AddTriFacing(Last + a, Last + (a + 1) % Sides, Tip, Tl);
	}
}

/** A flat strip along a path: HalfW across Side at each point (one-sided: its material draws both sides). */
void Ribbon(FSec& S, const TArray<FVector>& P, const TArray<FVector>& Side, const TArray<float>& HalfW, const TArray<FColor>& C)
{
	const int32 N = P.Num();
	if (N < 2)
	{
		return;
	}
	const int32 First = S.Positions.Num();
	for (int32 k = 0; k < N; ++k)
	{
		const FVector T = (P[FMath::Min(k + 1, N - 1)] - P[FMath::Max(k - 1, 0)]).GetSafeNormal();
		FVector Nrm = FVector::CrossProduct(Side[k], T).GetSafeNormal();
		if (Nrm.IsNearlyZero())
		{
			Nrm = Up;
		}
		S.AddVertex(P[k] - Side[k] * HalfW[k], Nrm, FVector2D(0.0, float(k) / (N - 1)), C[k]);
		S.AddVertex(P[k] + Side[k] * HalfW[k], Nrm, FVector2D(1.0, float(k) / (N - 1)), C[k]);
	}
	for (int32 k = 0; k + 1 < N; ++k)
	{
		const int32 L0 = First + 2 * k, R0 = L0 + 1, L1 = L0 + 2, R1 = L0 + 3;
		const FVector Face = FVector(S.Normals[L0] + S.Normals[L1]);
		S.AddTriFacing(L0, R0, R1, Face);
		if (HalfW[k + 1] > 0.001f)
		{
			S.AddTriFacing(L0, R1, L1, Face);
		}
	}
}

/** A small flat leaf: a diamond from Base along Dir, facing Norm. */
void Leaf(FSec& S, const FVector& Base, const FVector& Dir, const FVector& Norm, float Len, float HalfW, const FColor& C0, const FColor& C1)
{
	const FVector Side = FVector::CrossProduct(Norm, Dir).GetSafeNormal();
	const FVector Bend = Norm * HalfW * 0.3f;
	const int32 B = S.AddVertex(Base, Norm, FVector2D(0.5, 0.0), C0);
	const int32 L = S.AddVertex(Base + Dir * Len * 0.45f - Side * HalfW - Bend, Norm, FVector2D(0.0, 0.45), C0);
	const int32 R = S.AddVertex(Base + Dir * Len * 0.45f + Side * HalfW - Bend, Norm, FVector2D(1.0, 0.45), C0);
	const int32 T = S.AddVertex(Base + Dir * Len, Norm, FVector2D(0.5, 1.0), C1);
	S.AddTriFacing(B, L, T, Norm);
	S.AddTriFacing(B, T, R, Norm);
}

/** A small round bladder or bead (an octahedron, Radius across). */
void Bead(FSec& S, const FVector& C, float Radius, const FColor& Colour)
{
	const FVector D[6] = { FVector(1, 0, 0), FVector(-1, 0, 0), FVector(0, 1, 0), FVector(0, -1, 0), FVector(0, 0, 1), FVector(0, 0, -1) };
	const int32 First = S.Positions.Num();
	for (const FVector& Dd : D)
	{
		S.AddVertex(C + Dd * Radius, Dd, FVector2D(0.5, 0.5), Colour);
	}
	const int32 Faces[8][3] = { { 0, 2, 4 }, { 2, 1, 4 }, { 1, 3, 4 }, { 3, 0, 4 }, { 2, 0, 5 }, { 1, 2, 5 }, { 3, 1, 5 }, { 0, 3, 5 } };
	for (const auto& F : Faces)
	{
		const FVector Mid = (D[F[0]] + D[F[1]] + D[F[2]]) / 3.0;
		S.AddTriFacing(First + F[0], First + F[1], First + F[2], Mid);
	}
}

/**
 * A closed lumpy body: a sphere of Radii round Center, each direction's distance scaled by Shape(dir), Rings x Segs, with
 * smooth normals. Below BottomZ it is pressed flat (where it sits on the ground).
 */
void Blob(FSec& S, const FVector& Center, const FVector& Radii, int32 Rings, int32 Segs, TFunctionRef<float(const FVector&)> Shape,
	TFunctionRef<FColor(const FVector& Dir, float Shaped)> Colour, float BottomZ = -1e9f)
{
	const int32 First = S.Positions.Num();
	const int32 FirstIndex = S.Indices.Num();
	for (int32 r = 0; r <= Rings; ++r)
	{
		const float Th = PI * r / Rings;
		for (int32 s = 0; s < Segs; ++s)
		{
			const float Ph = 2.f * PI * s / Segs;
			const FVector Dir(FMath::Sin(Th) * FMath::Cos(Ph), FMath::Sin(Th) * FMath::Sin(Ph), FMath::Cos(Th));
			const float Sh = Shape(Dir);
			FVector P = Center + Dir * Radii * Sh;
			if (P.Z < BottomZ)
			{
				P.Z = BottomZ + (P.Z - BottomZ) * 0.15;
			}
			S.AddVertex(P, Dir, FVector2D(float(s) / Segs, float(r) / Rings), Colour(Dir, Sh));
		}
	}
	for (int32 r = 0; r < Rings; ++r)
	{
		for (int32 s = 0; s < Segs; ++s)
		{
			const int32 V00 = First + r * Segs + s, V01 = First + r * Segs + (s + 1) % Segs;
			const int32 V10 = V00 + Segs, V11 = V01 + Segs;
			const FVector Out = FVector(S.Positions[V00] + S.Positions[V11]) * 0.5 - Center;
			if (r > 0)
			{
				S.AddTriFacing(V00, V10, V01, Out);
			}
			if (r < Rings - 1)
			{
				S.AddTriFacing(V01, V10, V11, Out);
			}
		}
	}
	SmoothNormals(S, First, FirstIndex);
}

/**
 * A sheet over a disc: Rings x Sectors, its points from Point(r 0..1, angle), facing roughly Face, with smooth normals.
 * Returns the index of its first vertex (its edge ring is the last Sectors vertices).
 */
int32 Sheet(FSec& S, int32 Rings, int32 Sectors, TFunctionRef<FVector(float, float)> Point, TFunctionRef<FColor(float, float)> Colour, const FVector& Face)
{
	const int32 First = S.Positions.Num();
	const int32 FirstIndex = S.Indices.Num();
	S.AddVertex(Point(0.f, 0.f), Face, FVector2D(0.5, 0.5), Colour(0.f, 0.f));
	for (int32 r = 1; r <= Rings; ++r)
	{
		const float Rr = float(r) / Rings;
		for (int32 a = 0; a < Sectors; ++a)
		{
			const float Ang = 2.f * PI * a / Sectors;
			S.AddVertex(Point(Rr, Ang), Face, FVector2D(0.5 + 0.5 * Rr * FMath::Cos(Ang), 0.5 + 0.5 * Rr * FMath::Sin(Ang)), Colour(Rr, Ang));
		}
	}
	for (int32 a = 0; a < Sectors; ++a)
	{
		S.AddTriFacing(First, First + 1 + a, First + 1 + (a + 1) % Sectors, Face);
	}
	for (int32 r = 1; r < Rings; ++r)
	{
		for (int32 a = 0; a < Sectors; ++a)
		{
			const int32 V00 = First + 1 + (r - 1) * Sectors + a, V01 = First + 1 + (r - 1) * Sectors + (a + 1) % Sectors;
			const int32 V10 = V00 + Sectors, V11 = V01 + Sectors;
			S.AddTriFacing(V00, V10, V11, Face);
			S.AddTriFacing(V00, V11, V01, Face);
		}
	}
	SmoothNormals(S, First, FirstIndex);
	// (Smooth normals of a sheet whose triangles were turned to face Face all point that way.)
	return First;
}

/** A path of Points samples of a cubic Bezier. */
TArray<FVector> Bezier(const FVector& A, const FVector& B, const FVector& C, const FVector& D, int32 Points)
{
	TArray<FVector> Out;
	for (int32 k = 0; k < Points; ++k)
	{
		const float t = float(k) / (Points - 1), u = 1.f - t;
		Out.Add(A * (u * u * u) + B * (3.f * u * u * t) + C * (3.f * u * t * t) + D * (t * t * t));
	}
	return Out;
}

/** A lumpy stone (for the holdfasts of the kelps and the wracks' boulders). Returns its shape for putting things on it. */
void Stone(FSec& S, FProcRandom& Rng, const FVector& Center, const FVector& Radii, int32 Rings, int32 Segs, float BottomZ, const FLinearColor& Tone)
{
	FProcNoise Noise(int32(Rng.NextUInt() & 0x7FFFFFFF));
	const FLinearColor Dark = Tone * 0.55f, Pale = Tone * 1.25f;
	Blob(S, Center, Radii, Rings, Segs,
		[&](const FVector& D) { return 1.f + 0.16f * Noise.Fbm3(D.X * 1.7, D.Y * 1.7, D.Z * 1.7, 3) + 0.05f * Noise.Noise3(D.X * 6.0, D.Y * 6.0, D.Z * 6.0); },
		[&](const FVector& D, float Sh)
		{
			const float N = 0.5f + 0.5f * Noise.Noise3(D.X * 4.0 + 7.0, D.Y * 4.0, D.Z * 4.0);
			return Col(Mix(Mix(Dark, Tone, FMath::SmoothStep(-0.6f, 0.2f, float(D.Z))), Pale, N * 0.4f), 0.f);
		}, BottomZ);
}

// ---------------------------------------------------------------------------------------------------------
// Sea grass
// ---------------------------------------------------------------------------------------------------------

/** A strap-like blade of sea grass from Root, Len long, leaning along Lean. */
void GrassBlade(FSec& S, const FVector& Root, const FVector& Lean, float Len, float HalfW, float Bend, float Twist, const FLinearColor& C0,
	const FLinearColor& C1, float RoundTip)
{
	const int32 Segs = Len > 60.f ? 7 : 5;
	TArray<FVector> P, Sd;
	TArray<float> Hw;
	TArray<FColor> C;
	const FVector Side0 = FVector::CrossProduct(Up, Lean).GetSafeNormal();
	for (int32 k = 0; k <= Segs; ++k)
	{
		const float s = float(k) / Segs;
		const FVector Pos = Root + Up * (Len * s * (1.f - 0.4f * Bend * s)) + Lean * (Len * Bend * s * s);
		const FVector T = (Up * (1.f - 0.8f * Bend * s) + Lean * (2.f * Bend * s)).GetSafeNormal();
		FVector Side = Side0 * FMath::Cos(Twist * s) + Lean * FMath::Sin(Twist * s);
		Side = (Side - T * FVector::DotProduct(Side, T)).GetSafeNormal();
		P.Add(Pos);
		Sd.Add(Side);
		Hw.Add(k == Segs ? HalfW * RoundTip : HalfW);
		C.Add(Col(Mix(C0, C1, s), FMath::Pow(s, 1.2f)));
	}
	Ribbon(S, P, Sd, Hw, C);
}

FProcModel Eelgrass(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 747796405u + 11u);
	const int32 Shoots = Rng.RangeInt(7, 11);
	for (int32 sh = 0; sh < Shoots; ++sh)
	{
		const FVector Root = RandomDisk(Rng, 42.f) - Up * 2.0;
		const int32 Blades = Rng.RangeInt(3, 6);
		const float Lean0 = Rng.Range(0.f, 2.f * PI);
		for (int32 b = 0; b < Blades; ++b)
		{
			const bool bOld = Rng.Unit() < 0.2f;
			const FLinearColor Base = Vary(FLinearColor(0.04f, 0.095f, 0.03f), Rng, 0.15f, 0.1f);
			const FLinearColor Tip = bOld ? Vary(FLinearColor(0.15f, 0.14f, 0.05f), Rng, 0.15f, 0.1f) : Vary(FLinearColor(0.085f, 0.16f, 0.045f), Rng, 0.15f, 0.1f);
			GrassBlade(S, Root + RandomDisk(Rng, 2.f), Horizontal(Lean0 + Rng.Range(-0.6f, 0.6f)), Rng.Range(45.f, 110.f), Rng.Range(0.35f, 0.55f),
				Rng.Range(0.15f, 0.45f), Rng.Range(-1.5f, 1.5f), Base, Tip, 0.5f);
		}
	}
	return M;
}

FProcModel TurtleGrass(uint32 Seed, bool bManatee)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 2891336453u + 13u);
	// Shoots along two or three runners in the sand.
	const int32 Runners = Rng.RangeInt(2, 3);
	for (int32 ru = 0; ru < Runners; ++ru)
	{
		const FVector Start = RandomDisk(Rng, 20.f);
		const FVector Dir = Horizontal(Rng.Range(0.f, 2.f * PI));
		const int32 Shoots = Rng.RangeInt(4, 6);
		for (int32 sh = 0; sh < Shoots; ++sh)
		{
			const FVector Root = Start + Dir * (sh * Rng.Range(8.f, 13.f) - 25.f) + RandomDisk(Rng, 3.f) - Up * 1.5;
			const int32 Blades = Rng.RangeInt(2, 5);
			for (int32 b = 0; b < Blades; ++b)
			{
				const bool bThin = bManatee && Rng.Unit() < 0.5f;
				const FLinearColor Base = Vary(FLinearColor(0.06f, 0.17f, 0.035f), Rng, 0.15f, 0.1f);
				const FLinearColor Tip = Rng.Unit() < 0.3f ? Vary(FLinearColor(0.24f, 0.2f, 0.08f), Rng, 0.15f, 0.1f) : Vary(FLinearColor(0.11f, 0.25f, 0.055f), Rng, 0.15f, 0.1f);
				GrassBlade(S, Root, Horizontal(Rng.Range(0.f, 2.f * PI)), bThin ? Rng.Range(28.f, 50.f) : Rng.Range(12.f, 34.f), bThin ? 0.17f : Rng.Range(0.5f, 0.62f),
					Rng.Range(0.1f, 0.35f), Rng.Range(-0.6f, 0.6f), Base, Tip, bThin ? 0.6f : 0.75f);
			}
		}
	}
	return M;
}

// ---------------------------------------------------------------------------------------------------------
// Kelps
// ---------------------------------------------------------------------------------------------------------

/** A kelp blade: a ruffled strap from Base along Dir (Len long), its face towards Face. Sway from SwayBase up. */
void KelpBlade(FSec& S, FProcRandom& Rng, const FVector& Base, const FVector& Dir, const FVector& Face, float Len, float HalfW, float Ruffle,
	const FLinearColor& C0, const FLinearColor& C1, float SwayBase, float SwayGain)
{
	const int32 Segs = 6;
	const FVector Side = FVector::CrossProduct(Face, Dir).GetSafeNormal();
	const FVector Nf = FVector::CrossProduct(Dir, Side).GetSafeNormal();
	TArray<FVector> P, Sd;
	TArray<float> Hw;
	TArray<FColor> C;
	const float Ph = Rng.Range(0.f, 2.f * PI);
	for (int32 k = 0; k <= Segs; ++k)
	{
		const float s = float(k) / Segs;
		const float W = HalfW * FMath::Sin(FMath::Min(1.f, s * 1.15f + 0.12f) * PI * 0.92f + 0.08f);
		const FVector Droop = -Nf * (Len * 0.12f * s * s);
		P.Add(Base + Dir * (Len * s) + Droop + Nf * (Ruffle * FMath::Sin(k * 2.4f + Ph) * FMath::Min(1.f, s * 3.f)));
		Sd.Add((Side + Nf * (0.25f * FMath::Sin(k * 1.9f + Ph))).GetSafeNormal());
		Hw.Add(k == Segs ? 0.f : FMath::Max(W, 0.4f));
		C.Add(Col(Mix(C0, C1, s), FMath::Min(1.f, SwayBase + SwayGain * s)));
	}
	Ribbon(S, P, Sd, Hw, C);
}

/** Holdfast roots (haptera) clutching the top of a stone of radius StoneR, from the stipes' foot at FootZ. */
void Holdfast(FSec& S, FProcRandom& Rng, float FootZ, float StoneR, float StoneTop, int32 Count, const FLinearColor& Tone)
{
	for (int32 h = 0; h < Count; ++h)
	{
		const FVector Dir = Horizontal(Rng.Range(0.f, 2.f * PI));
		const float Reach = Rng.Range(0.35f, 0.75f) * StoneR;
		const FVector A = Dir * Rng.Range(1.f, 4.f) + Up * FootZ;
		const FVector D = Dir * Reach + Up * (StoneTop * FMath::Sqrt(FMath::Max(0.f, 1.f - FMath::Square(Reach / StoneR))) - 2.f);
		const TArray<FVector> P = Bezier(A, A + Dir * (Reach * 0.4f) + Up * 3.0, D + Up * 6.0, D, 5);
		const FColor C = Col(Vary(Tone, Rng, 0.15f, 0.05f), 0.f);
		Tube(S, P, { 1.6f, 1.4f, 1.2f, 1.f, 0.8f }, { C, C, C, C, C }, 4);
	}
}

FProcModel GiantKelp(uint32 Seed, float HeightCm)
{
	FProcModel M;
	M.Sections.SetNum(2); // (both first: a later SetNum could move the first)
	FSec& Weed = M.Section(0);
	FSec& Rock = M.Section(1);
	FProcRandom Rng(Seed * 668265263u + 23u);
	const float StoneR = Rng.Range(45.f, 60.f), StoneTop = Rng.Range(24.f, 32.f);
	Stone(Rock, Rng, FVector(0.0, 0.0, -6.0), FVector(StoneR, StoneR * Rng.Range(0.8f, 0.95f), StoneTop + 6.f), 8, 14, -10.f, FLinearColor(0.2f, 0.19f, 0.17f));
	const FLinearColor StipeCol(0.11f, 0.08f, 0.03f);
	Holdfast(Weed, Rng, StoneTop + 6.f, StoneR, StoneTop, Rng.RangeInt(10, 15), FLinearColor(0.1f, 0.07f, 0.025f));

	const FLinearColor BladeA = Vary(FLinearColor(0.2f, 0.14f, 0.035f), Rng, 0.1f, 0.05f);
	const FLinearColor BladeB = Vary(FLinearColor(0.3f, 0.22f, 0.06f), Rng, 0.1f, 0.05f);
	const int32 Stipes = Rng.RangeInt(3, 6);
	for (int32 st = 0; st < Stipes; ++st)
	{
		const FVector Foot = RandomDisk(Rng, 6.f) + Up * (StoneTop + 4.f);
		const float Rise = HeightCm * Rng.Range(0.88f, 0.98f) - Foot.Z;
		const FVector Lean = Horizontal(Rng.Range(0.f, 2.f * PI));
		const float Drift = Rng.Range(0.04f, 0.1f) * HeightCm;
		const float Ph = Rng.Range(0.f, 2.f * PI);
		// Up through the water, then the top lies over along the surface (the canopy).
		const int32 UpPts = FMath::Clamp(int32(Rise / 45.f), 8, 48);
		const float Run = Rng.Range(0.18f, 0.3f) * HeightCm;
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		TArray<float> SwayAt;
		for (int32 k = 0; k <= UpPts; ++k)
		{
			const float s = float(k) / UpPts;
			const FVector Wig = FVector(FMath::Sin(s * 7.f + Ph), FMath::Cos(s * 5.f + Ph), 0.0) * (18.0 * s);
			P.Add(Foot + Up * (Rise * s) + Lean * (Drift * s * s) + Wig);
		}
		const FVector Top = P.Last();
		const int32 RunPts = 6;
		for (int32 k = 1; k <= RunPts; ++k)
		{
			const float s = float(k) / RunPts;
			P.Add(Top + Lean * (Run * s) + Up * (25.0 * FMath::Sin(s * PI * 0.5f)));
		}
		for (int32 k = 0; k < P.Num(); ++k)
		{
			const float Sw = FMath::Clamp(float(P[k].Z) / HeightCm, 0.f, 1.f);
			R.Add(FMath::Lerp(1.1f, 0.7f, float(k) / (P.Num() - 1)));
			C.Add(Col(StipeCol, Sw));
			SwayAt.Add(Sw);
		}
		Tube(Weed, P, R, C, 5);
		// Blades all the way up, each held up by its gas bladder.
		const float Spacing = Rng.Range(38.f, 50.f);
		int32 Index = 0;
		float Along = 0.f;
		for (int32 k = 1; k < P.Num(); ++k)
		{
			const float SegLen = float(FVector::Distance(P[k - 1], P[k]));
			for (float d = Spacing - Along; d < SegLen; d += Spacing, ++Index)
			{
				const float t = d / SegLen;
				const FVector Q = FMath::Lerp(P[k - 1], P[k], t);
				if (Q.Z < 90.0)
				{
					continue;
				}
				const float Sw = FMath::Lerp(SwayAt[k - 1], SwayAt[k], t);
				const bool bCanopy = k > UpPts;
				const FVector Out = Horizontal(Index * 2.4f + Rng.Range(-0.4f, 0.4f));
				const FVector Dir = bCanopy ? (Out * 0.9 + Lean * 0.3).GetSafeNormal() : (Out * 0.75 + Up * Rng.Range(0.35f, 0.75f)).GetSafeNormal();
				const FVector Face = bCanopy ? Up : (Up - Dir * FVector::DotProduct(Up, Dir)).GetSafeNormal();
				Bead(Weed, Q + Out * 3.0, 2.2f, Col(BladeB * 1.15f, Sw));
				KelpBlade(Weed, Rng, Q + Out * 4.5, Dir, Face, Rng.Range(45.f, 75.f), Rng.Range(4.5f, 6.5f), 1.8f, BladeA, BladeB, Sw, 0.12f);
			}
			Along = FMath::Fmod(Along + SegLen, Spacing);
		}
	}
	return M;
}

FProcModel Oarweed(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(2); // (both first: a later SetNum could move the first)
	FSec& Weed = M.Section(0);
	FSec& Rock = M.Section(1);
	FProcRandom Rng(Seed * 1597334677u + 29u);
	const float StoneR = Rng.Range(28.f, 40.f), StoneTop = Rng.Range(14.f, 20.f);
	Stone(Rock, Rng, FVector(0.0, 0.0, -4.0), FVector(StoneR, StoneR * 0.85f, StoneTop + 4.f), 7, 12, -8.f, FLinearColor(0.21f, 0.2f, 0.18f));
	const int32 Plants = Rng.RangeInt(2, 4);
	const FVector Current = Horizontal(Rng.Range(0.f, 2.f * PI));
	for (int32 pl = 0; pl < Plants; ++pl)
	{
		const FVector Foot = RandomDisk(Rng, StoneR * 0.45f) + Up * (StoneTop + 1.0);
		Holdfast(Weed, Rng, float(Foot.Z) + 2.f, StoneR, StoneTop, 5, FLinearColor(0.12f, 0.08f, 0.03f));
		const float StipeH = Rng.Range(30.f, 60.f);
		const FVector Lean = (Current + Horizontal(Rng.Range(0.f, 2.f * PI)) * 0.4).GetSafeNormal();
		const TArray<FVector> P = Bezier(Foot, Foot + Up * (StipeH * 0.4), Foot + Up * (StipeH * 0.85) + Lean * 5.0, Foot + Up * StipeH + Lean * 10.0, 5);
		const FColor Sc0 = Col(FLinearColor(0.13f, 0.09f, 0.035f), 0.f), Sc1 = Col(FLinearColor(0.15f, 0.1f, 0.04f), 0.18f);
		Tube(Weed, P, { 1.4f, 1.3f, 1.2f, 1.1f, 1.f }, { Sc0, Sc0, Sc1, Sc1, Sc1 }, 5);
		// The blade, split into straps fanning out and streaming in the current.
		const FVector Top = P.Last();
		const int32 Straps = Rng.RangeInt(6, 9);
		const FLinearColor A = Vary(FLinearColor(0.19f, 0.13f, 0.045f), Rng, 0.1f, 0.05f), B = Vary(FLinearColor(0.27f, 0.2f, 0.07f), Rng, 0.1f, 0.05f);
		const FVector Side = FVector::CrossProduct(Up, Lean).GetSafeNormal();
		for (int32 s = 0; s < Straps; ++s)
		{
			const float Fan = (float(s) / (Straps - 1) - 0.5f) * 1.3f;
			const FVector Dir = (Lean * 0.75 + Up * 0.35 + Side * Fan).GetSafeNormal();
			const FVector Face = (Up - Dir * FVector::DotProduct(Up, Dir)).GetSafeNormal();
			KelpBlade(Weed, Rng, Top, Dir, Face, Rng.Range(60.f, 110.f), Rng.Range(2.6f, 3.8f), 1.f, A, B, 0.2f, 0.8f);
		}
	}
	return M;
}

// ---------------------------------------------------------------------------------------------------------
// Between the tides
// ---------------------------------------------------------------------------------------------------------

/** One branch of bladderwrack: a flat strap forking in two, with paired air bladders, swollen tips. */
void WrackBranch(FSec& S, FProcRandom& Rng, const FVector& At, const FVector& Dir, const FVector& Face, float Len, float HalfW, int32 Depth, int32 MaxDepth,
	const FVector& Root, float Reach, const FLinearColor& Tone)
{
	const FVector Side = FVector::CrossProduct(Face, Dir).GetSafeNormal();
	const FVector Mid = At + Dir * (Len * 0.5f) + Face * (Len * Rng.Range(-0.08f, 0.08f));
	const FVector End = At + Dir * Len;
	// (Its sway weight is how far along from the tuft's root it is: the material lays it that far down as the tide leaves.)
	auto Sw = [&](const FVector& P) { return FMath::Clamp(float(FVector::Dist(P, Root)) / Reach, 0.05f, 1.f); };
	const FLinearColor C = Tone * (0.9f + 0.1f * Depth);
	Ribbon(S, { At, Mid, End }, { Side, Side, Side }, { HalfW, HalfW * 0.95f, HalfW * 0.9f }, { Col(C, Sw(At)), Col(C, Sw(Mid)), Col(C, Sw(End)) });
	if (Depth >= 1)
	{
		const FColor Bc = Col(Tone * 1.2f, Sw(Mid));
		Bead(S, Mid + Side * (HalfW * 0.95f) + Face * 0.6, HalfW * 0.85f, Bc);
		Bead(S, Mid - Side * (HalfW * 0.95f) + Face * 0.6, HalfW * 0.85f, Bc);
	}
	if (Depth < MaxDepth)
	{
		for (int32 c = 0; c < 2; ++c)
		{
			const float Ang = (c == 0 ? 1.f : -1.f) * Rng.Range(0.3f, 0.5f);
			const FVector D2 = RotateAbout(Dir, Face, Ang);
			const FVector F2 = RotateAbout(Face, D2, Rng.Range(-0.3f, 0.3f));
			WrackBranch(S, Rng, End, D2, F2, Len * Rng.Range(0.72f, 0.88f), HalfW * 0.92f, Depth + 1, MaxDepth, Root, Reach, Tone);
		}
	}
	else
	{
		// The swollen fruiting tips.
		Bead(S, End + Dir * HalfW, HalfW * 1.25f, Col(FLinearColor(0.3f, 0.26f, 0.08f), Sw(End)));
	}
}

/** A tuft of bladderwrack growing from Root, standing up off the surface whose normal is N. */
void WrackTuft(FSec& S, FProcRandom& Rng, const FVector& Root, const FVector& N, int32 Thalli)
{
	const FLinearColor Tone = Vary(FLinearColor(0.17f, 0.14f, 0.045f), Rng, 0.12f, 0.06f);
	for (int32 t = 0; t < Thalli; ++t)
	{
		const FVector Out = Horizontal(Rng.Range(0.f, 2.f * PI));
		const FVector Dir = (N + Out * Rng.Range(0.3f, 0.8f) + Up * 0.4).GetSafeNormal();
		const FVector Face = FVector::CrossProduct(Dir, FVector::CrossProduct(Out, Dir)).GetSafeNormal();
		const float Len = Rng.Range(8.f, 13.f);
		const FVector At = Root + RandomDisk(Rng, 2.5f);
		WrackBranch(S, Rng, At, Dir, Face.IsNearlyZero() ? Out : Face, Len, Rng.Range(0.6f, 0.85f), 0, Rng.RangeInt(2, 3), At, Len * 3.f, Tone);
	}
}

FProcModel Wrack(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 3266489917u + 31u);
	const int32 Tufts = Rng.RangeInt(3, 5);
	for (int32 t = 0; t < Tufts; ++t)
	{
		WrackTuft(S, Rng, RandomDisk(Rng, 22.f), Up, Rng.RangeInt(4, 7));
	}
	return M;
}

FProcModel WrackRock(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(2); // (both first: a later SetNum could move the first)
	FSec& Rock = M.Section(0);
	FSec& Weed = M.Section(1);
	FProcRandom Rng(Seed * 374761393u + 37u);
	const FVector Radii(Rng.Range(60.f, 90.f), Rng.Range(50.f, 80.f), Rng.Range(38.f, 55.f));
	const FVector Center(0.0, 0.0, Radii.Z * 0.35);
	FProcNoise Noise(int32(Rng.NextUInt() & 0x7FFFFFFF));
	auto Shape = [&](const FVector& D) { return 1.f + 0.14f * Noise.Fbm3(D.X * 1.6, D.Y * 1.6, D.Z * 1.6, 3); };
	const FLinearColor Tone = Vary(FLinearColor(0.2f, 0.19f, 0.17f), Rng, 0.15f, 0.05f);
	Blob(Rock, Center, Radii, 12, 20, Shape,
		[&](const FVector& D, float Sh)
		{
			// Darker and greener low down, where the sea keeps it wet.
			const float N = 0.5f + 0.5f * Noise.Noise3(D.X * 5.0, D.Y * 5.0 + 3.0, D.Z * 5.0);
			return Col(Mix(Mix(Tone * FLinearColor(0.5f, 0.6f, 0.45f), Tone, FMath::SmoothStep(-0.4f, 0.4f, float(D.Z))), Tone * 1.3f, N * 0.35f), 0.f);
		}, -8.f);
	// Collision: the stone's shape.
	TArray<FVector> Hull;
	for (int32 i = 0; i < 40; ++i)
	{
		const float Th = FMath::Acos(1.f - 2.f * (i + 0.5f) / 40.f), Ph = i * 2.39996f;
		const FVector D(FMath::Sin(Th) * FMath::Cos(Ph), FMath::Sin(Th) * FMath::Sin(Ph), FMath::Cos(Th));
		FVector P = Center + D * Radii * Shape(D);
		P.Z = FMath::Max(P.Z, -8.0);
		Hull.Add(P);
	}
	M.ConvexHulls.Add(Hull);
	// The wrack hanging off its top and sides.
	const int32 Tufts = Rng.RangeInt(7, 12);
	for (int32 t = 0; t < Tufts; ++t)
	{
		const float Th = Rng.Range(0.f, 1.25f), Ph = Rng.Range(0.f, 2.f * PI);
		const FVector D(FMath::Sin(Th) * FMath::Cos(Ph), FMath::Sin(Th) * FMath::Sin(Ph), FMath::Cos(Th));
		const FVector P = Center + D * Radii * (Shape(D) - 0.03f);
		WrackTuft(Weed, Rng, P, D, Rng.RangeInt(3, 5));
	}
	return M;
}

FProcModel SeaLettuce(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 2246822519u + 41u);
	const int32 Sheets = Rng.RangeInt(4, 7);
	for (int32 sh = 0; sh < Sheets; ++sh)
	{
		const float R = Rng.Range(12.f, 24.f);
		const float Ph = Rng.Range(0.f, 2.f * PI), Ph2 = Rng.Range(0.f, 2.f * PI);
		const float Cup = Rng.Range(0.25f, 0.6f);
		const FVector Base = RandomDisk(Rng, 14.f);
		// Each sheet stands up at a slant from its foot.
		const FVector Out = Horizontal(Rng.Range(0.f, 2.f * PI));
		const FVector Axis = FVector::CrossProduct(Up, Out).GetSafeNormal();
		const float Tilt = Rng.Range(0.5f, 1.1f);
		const FLinearColor Inner = Vary(FLinearColor(0.14f, 0.4f, 0.07f), Rng, 0.12f, 0.08f), Edge = Vary(FLinearColor(0.24f, 0.55f, 0.11f), Rng, 0.12f, 0.08f);
		Sheet(S, 4, 18,
			[&](float r, float a)
			{
				const float Rim = 1.f + 0.25f * FMath::Sin(a * 3.f + Ph) + 0.1f * FMath::Sin(a * 7.f + Ph2);
				FVector P = Horizontal(a) * (r * R * Rim) + Out * (R * 0.9f);
				P.Z = R * Cup * r * r + FMath::Sin(a * 9.f + Ph2) * r * r * r * 3.5f;
				return Base + Up * 1.0 + RotateAbout(P, Axis, -Tilt);
			},
			[&](float r, float a) { return Col(Mix(Inner, Edge, r), FMath::Min(1.f, 0.2f + r * 0.8f)); },
			RotateAbout(Up, Axis, -Tilt));
	}
	return M;
}

// ---------------------------------------------------------------------------------------------------------
// Mangroves
// ---------------------------------------------------------------------------------------------------------

FProcModel Mangrove(uint32 Seed, float H, bool bYoung)
{
	FProcModel M;
	M.Sections.SetNum(2); // (both first: a later SetNum could move the first)
	FSec& Bark = M.Section(0);
	FSec& Leaves = M.Section(1);
	FProcRandom Rng(Seed * 3432918353u + 43u);
	const FLinearColor BarkCol = Vary(FLinearColor(0.11f, 0.095f, 0.075f), Rng, 0.1f, 0.05f);
	const FLinearColor RootCol = Vary(FLinearColor(0.15f, 0.125f, 0.095f), Rng, 0.1f, 0.05f);
	const FLinearColor MudCol(0.06f, 0.05f, 0.035f);
	const float Scale = H / 650.f;
	// The trunk stands on its arching prop roots, starting a little above the mud.
	const float Zb = (bYoung ? 45.f : Rng.Range(110.f, 160.f)) * FMath::Max(Scale, 0.6f);
	const float Zt = H * 0.55f;
	const FVector TrunkLean = Horizontal(Rng.Range(0.f, 2.f * PI)) * (H * 0.03f);
	const float TrunkR = bYoung ? 2.5f : Rng.Range(11.f, 16.f) * Scale;
	{
		const TArray<FVector> P = Bezier(Up * (Zb - 25.0), Up * (Zb + (Zt - Zb) * 0.3), Up * (Zb + (Zt - Zb) * 0.7) + TrunkLean * 0.5, Up * Zt + TrunkLean, 7);
		TArray<float> R;
		TArray<FColor> C;
		for (int32 k = 0; k < P.Num(); ++k)
		{
			R.Add(TrunkR * FMath::Lerp(1.f, 0.75f, float(k) / (P.Num() - 1)));
			C.Add(Col(BarkCol, 0.08f * k / (P.Num() - 1)));
		}
		Tube(Bark, P, R, C, bYoung ? 5 : 8);
	}
	auto TrunkAt = [&](float Z) { return Up * Z + TrunkLean * FMath::Clamp((Z - Zb) / (Zt - Zb), 0.f, 1.f); };
	// Prop roots arching out and down into the mud.
	const int32 Roots = bYoung ? Rng.RangeInt(3, 5) : Rng.RangeInt(9, 14);
	for (int32 r = 0; r < Roots; ++r)
	{
		const float Ang = 2.f * PI * (r + Rng.Range(-0.3f, 0.3f)) / Roots;
		const FVector Out = Horizontal(Ang);
		const float Z0 = Zb + Rng.Range(-10.f, bYoung ? 30.f : 130.f) * FMath::Max(Scale, 0.6f);
		const float L = (bYoung ? Rng.Range(40.f, 70.f) : Rng.Range(120.f, 240.f) * Scale) + Z0 * 0.5f;
		const FVector A = TrunkAt(Z0) + Out * (TrunkR * 0.7f);
		const FVector D = Out * L + Up * -25.0;
		const TArray<FVector> P = Bezier(A, A + Out * (L * 0.3f) + Up * (Z0 * 0.15f), Out * (L * 0.85f) + Up * (Z0 * 0.55f), D, bYoung ? 5 : 8);
		TArray<float> R;
		TArray<FColor> C;
		const float R0 = bYoung ? 1.6f : Rng.Range(3.5f, 5.f) * FMath::Max(Scale, 0.7f);
		for (int32 k = 0; k < P.Num(); ++k)
		{
			R.Add(R0 * FMath::Lerp(1.f, 0.7f, float(k) / (P.Num() - 1)));
			C.Add(Col(Mix(MudCol, RootCol, FMath::SmoothStep(10.f, 70.f, float(P[k].Z))), 0.f));
		}
		Tube(Bark, P, R, C, bYoung ? 4 : 6);
		// Some fork on their way down.
		if (!bYoung && Rng.Unit() < 0.45f)
		{
			const FVector F = P[P.Num() / 2];
			const FVector Side = FVector::CrossProduct(Up, Out).GetSafeNormal() * (Rng.Unit() < 0.5f ? 1.0 : -1.0);
			const FVector E = F + (Out * 0.6 + Side * 0.8).GetSafeNormal() * (L * 0.35f);
			const TArray<FVector> Q = Bezier(F, F + (Out + Side) * 20.0 + Up * 10.0, FVector(E.X, E.Y, F.Z * 0.4), FVector(E.X, E.Y, -25.0), 6);
			TArray<float> Rq;
			TArray<FColor> Cq;
			for (int32 k = 0; k < Q.Num(); ++k)
			{
				Rq.Add(R0 * 0.6f * FMath::Lerp(1.f, 0.75f, float(k) / (Q.Num() - 1)));
				Cq.Add(Col(Mix(MudCol, RootCol, FMath::SmoothStep(10.f, 70.f, float(Q[k].Z))), 0.f));
			}
			Tube(Bark, Q, Rq, Cq, 5);
		}
	}
	// Branches out to the crown, a few dropping roots of their own.
	const float CrownR = H * (bYoung ? 0.32f : 0.42f);
	const float CrownZ = H * 0.72f;
	TArray<FVector> Tips;
	const int32 Branches = bYoung ? 3 : Rng.RangeInt(5, 7);
	for (int32 b = 0; b < Branches; ++b)
	{
		const FVector Out = Horizontal(2.f * PI * (b + Rng.Range(-0.25f, 0.25f)) / Branches);
		const float Z0 = Zt * Rng.Range(0.78f, 1.f);
		const FVector A = TrunkAt(Z0);
		const FVector D = A + Out * (CrownR * Rng.Range(0.55f, 0.8f)) + Up * (CrownZ + H * Rng.Range(0.02f, 0.14f) - Z0);
		const TArray<FVector> P = Bezier(A, A + Out * (CrownR * 0.2f) + Up * (H * 0.06f), D - Out * (CrownR * 0.2f), D, 6);
		TArray<float> R;
		TArray<FColor> C;
		const float R0 = TrunkR * 0.5f;
		for (int32 k = 0; k < P.Num(); ++k)
		{
			const float s = float(k) / (P.Num() - 1);
			R.Add(R0 * FMath::Lerp(1.f, 0.45f, s));
			C.Add(Col(BarkCol, 0.08f + 0.2f * s));
		}
		Tube(Bark, P, R, C, bYoung ? 4 : 6);
		Tips.Add(D);
		Tips.Add(P[3]);
		if (!bYoung && Rng.Unit() < 0.5f)
		{
			const FVector F = P[2];
			const FColor Dc = Col(RootCol, 0.f);
			Tube(Bark, { F, FVector(F.X, F.Y, F.Z * 0.5), FVector(F.X, F.Y, -20.0) }, { 1.6f, 1.4f, 1.2f }, { Dc, Dc, Dc }, 4);
		}
	}
	// The crown: rosettes of thick glossy leaves at the ends of twigs, over a dome.
	// (Dense and dark: from a boat the crown has to read as one rounded mass of leaves.)
	const int32 Clusters = bYoung ? Rng.RangeInt(60, 80) : Rng.RangeInt(280, 340);
	const FLinearColor LeafA = Vary(FLinearColor(0.045f, 0.12f, 0.03f), Rng, 0.1f, 0.06f), LeafB = Vary(FLinearColor(0.085f, 0.19f, 0.045f), Rng, 0.1f, 0.06f);
	for (int32 c = 0; c < Clusters; ++c)
	{
		const float Ph = c * 2.39996f;
		const float V = (c + 0.5f) / Clusters;
		const float Th = FMath::Acos(1.f - V * 1.15f);
		const FVector Dir(FMath::Sin(Th) * FMath::Cos(Ph), FMath::Sin(Th) * FMath::Sin(Ph), FMath::Cos(Th));
		const FVector Cc = Up * CrownZ + TrunkLean + FVector(Dir.X * CrownR, Dir.Y * CrownR, Dir.Z * H * 0.24f) * Rng.Range(0.8f, 1.05f);
		// A twig from the nearest branch.
		FVector From = Tips[0];
		for (const FVector& T : Tips)
		{
			if (FVector::DistSquared(T, Cc) < FVector::DistSquared(From, Cc))
			{
				From = T;
			}
		}
		const float SwayC = FMath::Clamp(0.3f + 0.3f * float(Cc.Z) / H, 0.f, 1.f);
		const FColor Tc = Col(BarkCol * 1.1f, SwayC * 0.8f);
		Tube(Bark, { From, FMath::Lerp(From, Cc, 0.5f) + Up * 8.0, Cc }, { 1.4f, 1.f, 0.7f }, { Tc, Tc, Tc }, 3);
		const int32 N = Rng.RangeInt(12, 17);
		const FVector Outw = (Cc - Up * CrownZ).GetSafeNormal2D();
		for (int32 l = 0; l < N; ++l)
		{
			const bool bYellow = Rng.Unit() < 0.04f;
			const FVector D = (Horizontal(l * 2.6f + Rng.Range(-0.3f, 0.3f)) + Outw * 0.4 + Up * Rng.Range(0.1f, 0.6f)).GetSafeNormal();
			const FVector Nrm = (Up - D * FVector::DotProduct(Up, D) + Outw * 0.3).GetSafeNormal();
			const FLinearColor Lc = bYellow ? FLinearColor(0.42f, 0.36f, 0.06f) : Vary(Mix(LeafA, LeafB, Rng.Unit()), Rng, 0.08f, 0.05f);
			Leaf(Leaves, Cc + D * 1.5, D, Nrm, Rng.Range(15.f, 21.f), Rng.Range(4.5f, 6.f), Col(Lc * 0.85f, SwayC), Col(Lc, FMath::Min(1.f, SwayC + 0.15f)));
		}
	}
	// You can't walk through the roots and the trunk.
	if (!bYoung)
	{
		M.Capsules.Add({ FVector(0.0, 0.0, 150.0), FRotator::ZeroRotator, 70.f * FMath::Max(Scale, 0.8f), 200.f });
	}
	return M;
}

FProcModel MangrovePegs(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 2654435761u + 47u);
	const int32 N = Rng.RangeInt(35, 60);
	for (int32 i = 0; i < N; ++i)
	{
		const FVector B = RandomDisk(Rng, 75.f) - Up * 3.0;
		const float Hh = Rng.Range(10.f, 30.f);
		const FVector T = B + Up * Hh + RandomDisk(Rng, 2.5f);
		const FColor C0 = Col(FLinearColor(0.13f, 0.11f, 0.08f), 0.f), C1 = Col(Vary(FLinearColor(0.3f, 0.26f, 0.2f), Rng, 0.15f, 0.05f), 0.f);
		Tube(S, { B, FMath::Lerp(B, T, 0.5f), T }, { Rng.Range(0.7f, 1.f), 0.6f, 0.25f }, { C0, C1, C1 }, 4);
	}
	return M;
}

// ---------------------------------------------------------------------------------------------------------
// Sargassum
// ---------------------------------------------------------------------------------------------------------

FProcModel Sargassum(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 1103515245u + 53u);
	const float R = Rng.Range(70.f, 130.f);
	const int32 Clumps = Rng.RangeInt(8, 12);
	const FLinearColor StemC(0.33f, 0.2f, 0.05f);
	const FLinearColor LeafA = Vary(FLinearColor(0.42f, 0.28f, 0.07f), Rng, 0.1f, 0.06f), LeafB = Vary(FLinearColor(0.56f, 0.39f, 0.1f), Rng, 0.1f, 0.06f);
	const FLinearColor BerryC(0.47f, 0.3f, 0.07f);
	const float Sway = 0.35f;
	auto Flatten = [](FVector P) { P.Z = FMath::Clamp(P.Z, -24.0, 3.0); return P; };
	auto Dress = [&](const TArray<FVector>& P)
	{
		// Leaves and float bladders along a stem, every few centimetres.
		for (int32 k = 1; k < P.Num(); ++k)
		{
			const FVector D = P[k] - P[k - 1];
			const float L = float(D.Size());
			const FVector Dn = D.GetSafeNormal();
			for (float d = Rng.Range(0.f, 2.f); d < L; d += Rng.Range(2.2f, 3.6f))
			{
				const FVector Q = P[k - 1] + Dn * d;
				const FVector Out = (FVector::CrossProduct(Dn, Up).GetSafeNormal() * (Rng.Unit() < 0.5f ? 1.0 : -1.0) + Up * Rng.Range(-0.3f, 0.5f)).GetSafeNormal();
				if (Rng.Unit() < 0.55f)
				{
					const FVector Ld = (Out + Dn * 0.5).GetSafeNormal();
					const FLinearColor Lc = Mix(LeafA, LeafB, Rng.Unit());
					Leaf(S, Q, Ld, (Up - Ld * FVector::DotProduct(Up, Ld)).GetSafeNormal(), Rng.Range(2.6f, 4.2f), Rng.Range(0.45f, 0.7f), Col(Lc * 0.9f, Sway), Col(Lc, Sway));
				}
				else
				{
					Bead(S, Flatten(Q + Out * 0.9), Rng.Range(0.35f, 0.5f), Col(Vary(BerryC, Rng, 0.15f, 0.05f), Sway));
				}
			}
		}
	};
	for (int32 c = 0; c < Clumps; ++c)
	{
		const FVector Cc = RandomDisk(Rng, R * 0.75f) + Up * Rng.Range(-10.f, -2.f);
		const int32 Stems = Rng.RangeInt(5, 8);
		for (int32 st = 0; st < Stems; ++st)
		{
			const FVector Dir = Horizontal(Rng.Range(0.f, 2.f * PI));
			const float L = Rng.Range(20.f, 45.f);
			const float Ph = Rng.Range(0.f, 2.f * PI);
			TArray<FVector> P;
			for (int32 k = 0; k <= 5; ++k)
			{
				const float s = k / 5.f;
				const FVector Side = FVector::CrossProduct(Up, Dir);
				P.Add(Flatten(Cc + Dir * (L * s) + Side * (FMath::Sin(s * 4.f + Ph) * 4.0) + Up * (FMath::Sin(s * 3.f + Ph) * 5.0 + s * 4.0)));
			}
			const FColor Scl = Col(StemC, Sway);
			Tube(S, P, { 0.3f, 0.28f, 0.26f, 0.24f, 0.22f, 0.2f }, { Scl, Scl, Scl, Scl, Scl, Scl }, 3);
			Dress(P);
			// Side branches.
			const int32 Forks = Rng.RangeInt(1, 3);
			for (int32 b = 0; b < Forks; ++b)
			{
				const FVector From = P[Rng.RangeInt(1, 3)];
				const FVector D2 = RotateAbout(Dir, Up, Rng.Range(-1.2f, 1.2f));
				const float L2 = Rng.Range(8.f, 20.f);
				const TArray<FVector> Q = { From, Flatten(From + D2 * (L2 * 0.5f) + Up * 2.0), Flatten(From + D2 * L2 + Up * Rng.Range(-4.f, 3.f)) };
				Tube(S, Q, { 0.22f, 0.2f, 0.18f }, { Scl, Scl, Scl }, 3);
				Dress(Q);
			}
		}
	}
	return M;
}

// ---------------------------------------------------------------------------------------------------------
// Corals
// ---------------------------------------------------------------------------------------------------------

/**
 * Living coral colours (linear): mostly browns, tans and olive, with greens, purples, pinks and blues. Strong, because
 * the sea takes their red and its haze greys them on the way to the eye.
 */
FLinearColor CoralTone(FProcRandom& Rng, int32 Palette)
{
	static const FLinearColor Tones[] = {
		FLinearColor(0.5f, 0.3f, 0.1f),    // tan brown
		FLinearColor(0.4f, 0.37f, 0.08f),  // olive
		FLinearColor(0.62f, 0.44f, 0.08f), // mustard
		FLinearColor(0.45f, 0.18f, 0.38f), // purple
		FLinearColor(0.2f, 0.44f, 0.14f),  // green
		FLinearColor(0.24f, 0.3f, 0.58f),  // blue
		FLinearColor(0.62f, 0.24f, 0.3f),  // pink
	};
	return Vary(Tones[Palette % UE_ARRAY_COUNT(Tones)], Rng, 0.12f, 0.08f);
}

/**
 * The reef's own floor: a low, ragged pad of old coral rock and rubble, felted with algal turf, crusted pink with
 * coralline algae and dotted with small young colonies, which hides the sand over the crest and the spurs.
 */
FProcModel ReefBed(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 2654435761u + 97u);
	FProcNoise Noise(int32(Rng.NextUInt() & 0x7FFFFFFF));
	// (Mostly buried: it rises gently out of the sand, its top a jumble of lumps.)
	const FVector Radii(Rng.Range(170.f, 230.f), Rng.Range(140.f, 200.f), Rng.Range(45.f, 65.f));
	const FVector Center(0.0, 0.0, -Radii.Z * 0.62);
	auto Lumps = [&](const FVector& D)
	{
		// Dead heads and slabs (big lumps), then rubble (knobs), only on the top.
		const float Top = FMath::SmoothStep(0.25f, 0.6f, float(D.Z));
		return Top * (0.5f * FMath::Max(0.f, Noise.Fbm2(D.X * 4.5 - 2.0, D.Y * 4.5 + 6.0, 3)) + 0.14f * FMath::Abs(Noise.Noise3(D.X * 16.0, D.Y * 16.0, D.Z * 16.0)));
	};
	auto Shape = [&](const FVector& D)
	{
		// A ragged outline.
		return 1.f + 0.28f * Noise.Fbm2(D.X * 1.8 + 3.0, D.Y * 1.8, 3) + Lumps(D);
	};
	const FLinearColor Turf = Vary(FLinearColor(0.17f, 0.15f, 0.06f), Rng, 0.1f, 0.06f);
	const FLinearColor Rubble(0.4f, 0.36f, 0.28f), Coralline(0.52f, 0.22f, 0.32f), Crust = CoralTone(Rng, Rng.RangeInt(0, 6));
	Blob(S, Center, Radii, 30, 64, Shape,
		[&](const FVector& D, float Sh)
		{
			const float A = 0.5f + 0.5f * Noise.Noise3(D.X * 9.0 + 7.0, D.Y * 9.0, D.Z * 9.0);
			const float B = 0.5f + 0.5f * Noise.Noise3(D.X * 14.0, D.Y * 14.0 - 2.0, D.Z * 14.0);
			const float C = 0.5f + 0.5f * Noise.Noise3(D.X * 20.0 - 4.0, D.Y * 20.0, D.Z * 20.0);
			// Turf in the hollows, bare rubble on the lumps, crusts of pink coralline and of a coral.
			const float Up01 = FMath::Clamp(Lumps(D) * 4.f, 0.f, 1.f);
			FLinearColor Out = Mix(Turf, Rubble, FMath::Max(FMath::SmoothStep(0.5f, 0.7f, A), Up01 * 0.6f));
			Out = Mix(Out, Coralline, FMath::SmoothStep(0.62f, 0.72f, B));
			Out = Mix(Out, Crust, FMath::SmoothStep(0.66f, 0.74f, C));
			return Col(Out * (0.75f + 0.35f * Up01), 0.f);
		}, -4.f);
	// The top's height over a point (the direction whose shaped surface lies over it, found in a few steps).
	auto TopAt = [&](const FVector2D& P)
	{
		float Sh = 1.f;
		FVector D(0.0, 0.0, 1.0);
		for (int32 i = 0; i < 3; ++i)
		{
			const double Dx = P.X / (Radii.X * Sh), Dy = P.Y / (Radii.Y * Sh);
			D = FVector(Dx, Dy, FMath::Sqrt(FMath::Max(0.0, 1.0 - Dx * Dx - Dy * Dy)));
			Sh = Shape(D);
		}
		return Center.Z + Radii.Z * D.Z * Sh;
	};
	// Small colonies: knobs, cushions and short branching tufts.
	const int32 Colonies = Rng.RangeInt(12, 20);
	for (int32 c = 0; c < Colonies; ++c)
	{
		const FVector Dd = RandomDisk(Rng, 0.8f);
		const FVector2D P(Dd.X * Radii.X, Dd.Y * Radii.Y);
		const FVector At(P.X, P.Y, TopAt(P) - 2.0);
		const FLinearColor Tone = CoralTone(Rng, Rng.RangeInt(0, 6));
		if (Rng.Unit() < 0.65f)
		{
			const float Rc = Rng.Range(6.f, 16.f);
			FProcNoise N2(int32(Rng.NextUInt() & 0x7FFFFFFF));
			Blob(S, At, FVector(Rc, Rc * Rng.Range(0.8f, 1.f), Rc * Rng.Range(0.5f, 0.8f)), 6, 10,
				[&](const FVector& D) { return 1.f + 0.15f * N2.Noise3(D.X * 3.0, D.Y * 3.0, D.Z * 3.0); },
				[&](const FVector& D, float) { return Col(Tone * (0.8f + 0.3f * float(D.Z)), 0.f); }, float(At.Z) - Rc * 0.1f);
		}
		else
		{
			const FColor Cb = Col(Tone, 0.f), Ct = Col((Tone * 1.4f).GetClamped(), 0.f);
			const int32 Twigs = Rng.RangeInt(4, 7);
			for (int32 t = 0; t < Twigs; ++t)
			{
				const FVector Dir = (Up + RandomDisk(Rng, 0.9f)).GetSafeNormal();
				const float L = Rng.Range(6.f, 13.f);
				const FVector B = At + RandomDisk(Rng, 4.f);
				Tube(S, { B, B + Dir * (L * 0.5f), B + Dir * L }, { 1.3f, 1.1f, 0.9f }, { Cb, Cb, Ct }, 5);
			}
		}
	}
	// Loose rubble: broken branches lying about.
	const int32 Sticks = Rng.RangeInt(14, 24);
	for (int32 s = 0; s < Sticks; ++s)
	{
		const FVector Dd = RandomDisk(Rng, 0.85f);
		const FVector2D P(Dd.X * Radii.X, Dd.Y * Radii.Y);
		const FVector At(P.X, P.Y, TopAt(P) - 0.5);
		const FVector Dir = (Horizontal(Rng.Range(0.f, 2.f * PI)) + Up * Rng.Range(-0.1f, 0.2f)).GetSafeNormal();
		const float L = Rng.Range(8.f, 22.f);
		const FColor Rc = Col(Mix(Rubble, Coralline, Rng.Unit() * 0.5f) * Rng.Range(0.8f, 1.1f), 0.f);
		Tube(S, { At, At + Dir * (L * 0.5f), At + Dir * L }, { 1.6f, 1.5f, 1.3f }, { Rc, Rc, Rc }, 5);
	}
	return M;
}

FProcModel ReefRock(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(2); // (both first: a later SetNum could move the first)
	FSec& Rock = M.Section(0);
	FSec& Coral = M.Section(1);
	FProcRandom Rng(Seed * 2246822519u + 59u);
	FProcNoise Noise(int32(Rng.NextUInt() & 0x7FFFFFFF));
	const FVector Radii(Rng.Range(110.f, 160.f), Rng.Range(90.f, 140.f), Rng.Range(45.f, 80.f));
	const FVector Center(0.0, 0.0, -Radii.Z * 0.25);
	auto Shape = [&](const FVector& D)
	{
		return 1.f + 0.24f * Noise.Fbm3(D.X * 1.4, D.Y * 1.4, D.Z * 1.4, 4) + 0.06f * Noise.Noise3(D.X * 7.0, D.Y * 7.0, D.Z * 7.0);
	};
	const FLinearColor Lime(0.43f, 0.4f, 0.34f), Pink(0.52f, 0.3f, 0.34f), Turf(0.2f, 0.22f, 0.11f);
	Blob(Rock, Center, Radii, 16, 28, Shape,
		[&](const FVector& D, float Sh)
		{
			const float A = 0.5f + 0.5f * Noise.Noise3(D.X * 3.0 + 9.0, D.Y * 3.0, D.Z * 3.0);
			const float B = 0.5f + 0.5f * Noise.Noise3(D.X * 5.0, D.Y * 5.0 + 4.0, D.Z * 5.0);
			FLinearColor C = Mix(Lime, Pink, FMath::SmoothStep(0.55f, 0.75f, A));
			C = Mix(C, Turf, FMath::SmoothStep(0.3f, 0.8f, float(D.Z)) * FMath::SmoothStep(0.4f, 0.65f, B));
			return Col(C * (0.85f + 0.3f * Sh - 0.3f), 0.f);
		}, -15.f);
	// Small coral colonies on its top.
	const int32 Colonies = Rng.RangeInt(4, 9);
	for (int32 c = 0; c < Colonies; ++c)
	{
		const float Th = Rng.Range(0.f, 1.1f), Ph = Rng.Range(0.f, 2.f * PI);
		const FVector D(FMath::Sin(Th) * FMath::Cos(Ph), FMath::Sin(Th) * FMath::Sin(Ph), FMath::Cos(Th));
		const FVector P = Center + D * Radii * (Shape(D) - 0.02f);
		const float Rc = Rng.Range(8.f, 20.f);
		const FLinearColor Tone = CoralTone(Rng, Rng.RangeInt(0, 5));
		FProcNoise N2(int32(Rng.NextUInt() & 0x7FFFFFFF));
		Blob(Coral, P, FVector(Rc, Rc, Rc * Rng.Range(0.45f, 0.7f)), 6, 10,
			[&](const FVector& Dd) { return 1.f + 0.2f * N2.Noise3(Dd.X * 3.0, Dd.Y * 3.0, Dd.Z * 3.0); },
			[&](const FVector& Dd, float) { return Col(Tone * (0.8f + 0.3f * float(Dd.Z)), 0.f); }, float(P.Z) - Rc * 0.1f);
	}
	return M;
}

FProcModel TableCoral(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 2654435769u + 61u);
	FProcNoise Noise(int32(Rng.NextUInt() & 0x7FFFFFFF));
	const FLinearColor Base = CoralTone(Rng, Rng.RangeInt(0, 2));
	const FLinearColor Rim = Rng.Unit() < 0.5f ? FLinearColor(0.42f, 0.44f, 0.56f) : (Base * 1.5f).GetClamped();
	const float StalkH = Rng.Range(25.f, 50.f);
	{
		const FColor C0 = Col(Base * 0.6f, 0.f);
		Tube(S, { FVector(0, 0, -10), FVector(0, 0, StalkH * 0.5f), FVector(0, 0, StalkH + 3.f) }, { 9.f, 6.5f, 10.f }, { C0, C0, C0 }, 8);
	}
	const int32 Plates = Rng.RangeInt(1, 2);
	for (int32 pl = 0; pl < Plates; ++pl)
	{
		const FVector C = RandomDisk(Rng, pl == 0 ? 0.f : 20.f) + Up * (StalkH + pl * Rng.Range(10.f, 16.f));
		const float Rp = Rng.Range(60.f, 105.f) * (1.f - 0.3f * pl);
		const float Bowl = Rng.Range(4.f, 12.f);
		const float Ph = Rng.Range(0.f, 2.f * PI);
		auto Edge = [&](float a) { return 1.f + 0.11f * FMath::Sin(a * 3.f + Ph) + 0.06f * FMath::Sin(a * 7.f + Ph * 2.f); };
		auto Thick = [&](float r) { return FMath::Lerp(7.f, 2.5f, r); };
		// The top: a mat of fine upright branchlets (bumps), lifting a little to the rim.
		auto Top = [&](float r, float a)
		{
			const FVector P = Horizontal(a) * (r * Rp * Edge(a));
			const float Bumps = FMath::Abs(Noise.Noise2(P.X / 5.0, P.Y / 5.0)) * 2.4f * FMath::SmoothStep(0.05f, 0.25f, r);
			return C + P + Up * (Bowl * r * r + Bumps);
		};
		const int32 Rings = 12, Sectors = 56;
		const int32 TopFirst = Sheet(S, Rings, Sectors, Top,
			[&](float r, float a) { return Col(Mix(Base, Rim, FMath::SmoothStep(0.6f, 1.f, r)), 0.f); }, Up);
		const int32 BotFirst = Sheet(S, Rings, Sectors,
			[&](float r, float a) { return C + Horizontal(a) * (r * Rp * Edge(a) * 0.98f) + Up * (Bowl * r * r - Thick(r)); },
			[&](float r, float a) { return Col(Base * 0.55f, 0.f); }, -Up);
		// The rim joining them.
		const int32 TopEdge = TopFirst + 1 + (Rings - 1) * Sectors, BotEdge = BotFirst + 1 + (Rings - 1) * Sectors;
		for (int32 a = 0; a < Sectors; ++a)
		{
			const int32 T0 = TopEdge + a, T1 = TopEdge + (a + 1) % Sectors, B0 = BotEdge + a, B1 = BotEdge + (a + 1) % Sectors;
			const FVector Out = Horizontal(2.f * PI * (a + 0.5f) / Sectors);
			S.AddTriFacing(T0, B0, B1, Out);
			S.AddTriFacing(T0, B1, T1, Out);
		}
	}
	return M;
}

/** A branching coral (staghorn: round antlers up and out; elkhorn: Flat, broad palmate branches spreading low). */
void CoralBranch(FSec& S, FProcRandom& Rng, const FVector& At, const FVector& Dir, float Len, float R, int32 Depth, int32 MaxDepth, float Flat,
	const FLinearColor& Body, const FLinearColor& Tip, float SplitChance, float SpreadRad)
{
	const FVector Bend = (Up * (Flat < 1.f ? 0.08 : 0.15) + Horizontal(Rng.Range(0.f, 2.f * PI)) * 0.12).GetSafeNormal();
	const FVector Mid = At + Dir * (Len * 0.5f) + Bend * (Len * 0.08f);
	const FVector End = At + (Dir + Bend * 0.2).GetSafeNormal() * Len;
	const bool bLast = Depth >= MaxDepth;
	const float R1 = R * (bLast ? 0.75f : 0.88f);
	const FColor Cb = Col(Body, 0.f), Ct = Col(bLast ? Tip : Body, 0.f);
	// (It starts narrow inside the branch it grows from and swells over that one's end, so the joints don't show as steps.)
	const int32 Sides = Flat < 1.f ? 10 : 5;
	if (bLast)
	{
		Tube(S, { At - Dir * (R * 0.6f), At, Mid, End, End + (End - Mid).GetSafeNormal() * (R1 * 0.5f) }, { R * 0.7f, R, (R + R1) * 0.5f, R1, R1 * 0.6f }, { Cb, Cb, Cb, Ct, Ct }, Sides, Flat, Up);
		return;
	}
	Tube(S, { At - Dir * (R * 0.6f), At, Mid, End }, { R * 0.7f, R, (R + R1) * 0.5f, R1 }, { Cb, Cb, Cb, Ct }, Sides, Flat, Up);
	const FVector NewDir = (End - Mid).GetSafeNormal();
	const FVector Side = FVector::CrossProduct(NewDir, Up).GetSafeNormal();
	const int32 Kids = Rng.Unit() < SplitChance ? 2 : 1;
	for (int32 k = 0; k < Kids; ++k)
	{
		FVector D = NewDir;
		if (Kids == 2)
		{
			const float A = (k == 0 ? 1.f : -1.f) * Rng.Range(SpreadRad * 0.6f, SpreadRad);
			D = Flat < 1.f ? RotateAbout(NewDir, Up, A) : RotateAbout(NewDir, Side.IsNearlyZero() ? FVector(1.0, 0.0, 0.0) : Side, A);
			D = RotateAbout(D, NewDir, Rng.Range(-0.6f, 0.6f));
		}
		if (Flat >= 1.f)
		{
			D = (D + Up * 0.25).GetSafeNormal(); // staghorn reaches for the light
		}
		CoralBranch(S, Rng, End, D, Len * Rng.Range(0.75f, 0.92f), R1 * (Kids == 2 ? 0.92f : 1.02f), Depth + 1, MaxDepth, Flat, Body, Tip, SplitChance, SpreadRad);
	}
}

FProcModel Staghorn(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 3266489917u + 67u);
	const FLinearColor Body = CoralTone(Rng, Rng.Unit() < 0.7f ? 0 : 2);
	const FLinearColor Tip = Rng.Unit() < 0.5f ? FLinearColor(0.72f, 0.68f, 0.62f) : FLinearColor(0.55f, 0.48f, 0.62f);
	const int32 Primaries = Rng.RangeInt(6, 10);
	for (int32 p = 0; p < Primaries; ++p)
	{
		const FVector Out = Horizontal(2.f * PI * (p + Rng.Range(-0.3f, 0.3f)) / Primaries);
		const FVector Dir = (Out * Rng.Range(0.35f, 0.9f) + Up).GetSafeNormal();
		CoralBranch(S, Rng, RandomDisk(Rng, 12.f) - Up * 3.0, Dir, Rng.Range(14.f, 22.f), Rng.Range(1.7f, 2.2f), 0, Rng.RangeInt(3, 4), 1.f, Body, Tip, 0.6f, 0.75f);
	}
	return M;
}

FProcModel Elkhorn(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 2891336453u + 71u);
	const FLinearColor Body = Vary(FLinearColor(0.52f, 0.36f, 0.13f), Rng, 0.1f, 0.06f);
	const FLinearColor Tip = Vary(FLinearColor(0.7f, 0.58f, 0.4f), Rng, 0.08f, 0.04f);
	// A short, stout, flaring base, then broad flat branches spreading low like antlers, forking as they go (mostly to the
	// front, X, where the waves come from).
	const FColor Cb = Col(Body * 0.8f, 0.f);
	const float TrunkH = Rng.Range(12.f, 22.f);
	Tube(S, { FVector(0, 0, -12), FVector(0, 0, TrunkH * 0.5f), FVector(0, 0, TrunkH) }, { 16.f, 12.f, 13.f }, { Cb, Cb, Cb }, 12, 0.8f, Up);
	const int32 Primaries = Rng.RangeInt(4, 6);
	for (int32 p = 0; p < Primaries; ++p)
	{
		const float A = (float(p) / FMath::Max(Primaries - 1, 1) - 0.5f) * Rng.Range(2.4f, 3.4f) + Rng.Range(-0.2f, 0.2f);
		const FVector Dir = (Horizontal(A) + Up * Rng.Range(0.12f, 0.35f)).GetSafeNormal();
		CoralBranch(S, Rng, Up * (TrunkH - 5.f) + Horizontal(A) * 4.0, Dir, Rng.Range(20.f, 30.f), Rng.Range(10.f, 13.f), 0, 3, 0.4f, Body, Tip, 0.75f, 0.5f);
	}
	return M;
}

FProcModel BrainCoral(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 3735928559u + 73u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + 101);
	static const FLinearColor Tones[] = { FLinearColor(0.5f, 0.4f, 0.12f), FLinearColor(0.3f, 0.42f, 0.12f), FLinearColor(0.6f, 0.44f, 0.08f), FLinearColor(0.48f, 0.26f, 0.24f) };
	const FLinearColor Base = Vary(Tones[Rng.RangeInt(0, 3)], Rng, 0.1f, 0.06f);
	// (The grooves a contrasting tone: green valleys between tan ridges, as the living ones often have.)
	const FLinearColor Groove = Rng.Unit() < 0.5f ? Base * FLinearColor(0.45f, 0.42f, 0.4f) : Vary(FLinearColor(0.16f, 0.24f, 0.08f), Rng, 0.1f, 0.05f);
	const float R = Rng.Range(32.f, 65.f);
	const float Squash = Rng.Range(0.55f, 0.75f);
	const float Freq = Rng.Range(13.f, 17.f);
	auto Ridge = [&](const FVector& D)
	{
		const float N = Noise.Noise3(D.X * 2.1 + 10.0, D.Y * 2.1, D.Z * 2.1) + 0.5f * Noise.Noise3(D.X * 4.3, D.Y * 4.3 + 5.0, D.Z * 4.3);
		return FMath::SmoothStep(0.f, 0.55f, FMath::Abs(FMath::Sin(N * Freq)));
	};
	Blob(S, FVector(0.0, 0.0, -R * Squash * 0.12f), FVector(R, R, R * Squash), 36, 72,
		[&](const FVector& D) { return 1.f + Noise.Fbm3(D.X * 1.3, D.Y * 1.3, D.Z * 1.3, 3) * 0.1f - (1.f - Ridge(D)) * 2.6f / R; },
		[&](const FVector& D, float) { return Col(Mix(Groove, Base, Ridge(D)) * (0.85f + 0.2f * float(D.Z)), 0.f); }, -R * Squash * 0.12f);
	return M;
}

FProcModel MoundCoral(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 1664525u + 79u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + 211);
	static const int32 Palettes[] = { 0, 1, 2, 4 }; // browns, olive, mustard and green (a big one in blue or pink looks a toy)
	const FLinearColor Base = CoralTone(Rng, Palettes[Rng.RangeInt(0, 3)]) * 0.8f;
	const float R = Rng.Range(50.f, 105.f);
	const FVector Radii(R, R * Rng.Range(0.8f, 1.f), R * Rng.Range(0.6f, 0.85f));
	Blob(S, FVector(0.0, 0.0, -Radii.Z * 0.15f), Radii, 22, 40,
		[&](const FVector& D)
		{
			// Big lobes, and the knobbly surface of the colony.
			return 1.f + 0.22f * Noise.Fbm3(D.X * 1.5, D.Y * 1.5, D.Z * 1.5, 2) + 0.035f * FMath::Abs(Noise.Noise3(D.X * 14.0, D.Y * 14.0, D.Z * 14.0));
		},
		[&](const FVector& D, float Sh) { return Col(Base * (0.7f + 0.35f * float(D.Z) + 0.6f * (Sh - 1.f)), 0.f); }, -Radii.Z * 0.15f);
	return M;
}

FProcModel SeaFan(uint32 Seed)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 2166136261u + 83u);
	static const FLinearColor Tones[] = { FLinearColor(0.42f, 0.09f, 0.36f), FLinearColor(0.7f, 0.42f, 0.07f), FLinearColor(0.55f, 0.12f, 0.08f) };
	const FLinearColor Tone = Vary(Tones[Seed % 3], Rng, 0.1f, 0.06f);
	const FVector Side(0.0, 1.0, 0.0); // the fan's plane is Y-Z, across the current (X)
	const FVector Face(1.0, 0.0, 0.0);
	const float H = Rng.Range(45.f, 90.f);
	const FColor Sc = Col(Tone * 0.7f, 0.f);
	Tube(S, { FVector(0, 0, -4), FVector(0, 0, 4), FVector(0, 0, 10) }, { 2.2f, 1.8f, 1.5f }, { Sc, Sc, Sc }, 5);
	// A net of branches fanning out in the plane, cupped a little.
	TArray<FVector> Points;
	auto Cup = [&](const FVector& P) { return P + Face * (FMath::Square(float(P.Y) / H) * H * 0.12f); };
	TFunction<void(const FVector&, float, float, int32)> Grow = [&](const FVector& At, float Ang, float Len, int32 Depth)
	{
		const FVector Dir = Side * FMath::Sin(Ang) + Up * FMath::Cos(Ang);
		const FVector End = At + Dir * Len;
		const FVector Mid = (At + End) * 0.5 + Side * Rng.Range(-1.f, 1.f);
		const float Hw = FMath::Lerp(0.9f, 0.35f, FMath::Min(1.f, Depth / 5.f));
		auto Sw = [&](const FVector& P) { return FMath::Clamp(float(P.Z) / H, 0.f, 1.f) * 0.8f; };
		const FVector Pa = Cup(At), Pm = Cup(Mid), Pe = Cup(End);
		const FVector Across = FVector::CrossProduct(Face, (Pe - Pa).GetSafeNormal()).GetSafeNormal();
		Ribbon(S, { Pa, Pm, Pe }, { Across, Across, Across }, { Hw, Hw, Hw * 0.9f }, { Col(Tone, Sw(Pa)), Col(Tone, Sw(Pm)), Col(Tone * 1.15f, Sw(Pe)) });
		Points.Add(Pe);
		if (Depth < 6 && End.Z < H)
		{
			const int32 Kids = Rng.Unit() < 0.55f ? 2 : 1;
			for (int32 k = 0; k < Kids; ++k)
			{
				const float A2 = Ang + (Kids == 2 ? (k == 0 ? 1.f : -1.f) * Rng.Range(0.2f, 0.45f) : Rng.Range(-0.15f, 0.15f));
				Grow(End, FMath::Clamp(A2, -1.35f, 1.35f), Len * Rng.Range(0.8f, 0.95f), Depth + 1);
			}
		}
	};
	const int32 Mains = Rng.RangeInt(3, 5);
	for (int32 m = 0; m < Mains; ++m)
	{
		Grow(FVector(0, 0, 9), (float(m) / (Mains - 1) - 0.5f) * 1.4f, H * Rng.Range(0.16f, 0.22f), 0);
	}
	// Cross-links make the lattice.
	const int32 Links = Points.Num() / 2;
	for (int32 l = 0; l < Links; ++l)
	{
		const FVector A = Points[Rng.RangeInt(0, Points.Num() - 1)];
		const FVector* Best = nullptr;
		double BestD = 1e30;
		for (const FVector& B : Points)
		{
			const double D = FVector::DistSquared(A, B);
			if (D > 4.0 && D < BestD)
			{
				BestD = D;
				Best = &B;
			}
		}
		if (Best && BestD < FMath::Square(H * 0.15f))
		{
			const FVector Across = FVector::CrossProduct(Face, (*Best - A).GetSafeNormal()).GetSafeNormal();
			const FColor Lc = Col(Tone, FMath::Clamp(float(A.Z) / H, 0.f, 1.f) * 0.8f);
			Ribbon(S, { A, *Best }, { Across, Across }, { 0.35f, 0.35f }, { Lc, Lc });
		}
	}
	return M;
}

FProcModel SoftCoral(uint32 Seed, int32 Variant)
{
	FProcModel M;
	FSec& S = M.Section(0);
	FProcRandom Rng(Seed * 1013904223u + 89u);
	if (Variant == 0)
	{
		// Sea rods: a bush of thin upright stalks, swaying.
		const FLinearColor Tone = Rng.Unit() < 0.5f ? Vary(FLinearColor(0.3f, 0.12f, 0.22f), Rng, 0.1f, 0.05f) : Vary(FLinearColor(0.45f, 0.36f, 0.22f), Rng, 0.1f, 0.05f);
		const int32 Stalks = Rng.RangeInt(7, 12);
		const float H = Rng.Range(35.f, 80.f);
		for (int32 s = 0; s < Stalks; ++s)
		{
			const FVector B = RandomDisk(Rng, 10.f) - Up * 2.0;
			const FVector Lean = Horizontal(Rng.Range(0.f, 2.f * PI)) * Rng.Range(5.f, 18.f);
			const float Hh = H * Rng.Range(0.6f, 1.f);
			const TArray<FVector> P = Bezier(B, B + Up * (Hh * 0.35), B + Up * (Hh * 0.7) + Lean * 0.6, B + Up * Hh + Lean, 6);
			TArray<float> R;
			TArray<FColor> C;
			for (int32 k = 0; k < P.Num(); ++k)
			{
				const float t = float(k) / (P.Num() - 1);
				R.Add(FMath::Lerp(1.4f, 0.8f, t));
				C.Add(Col(Tone * (0.85f + 0.3f * t), t * 0.9f));
			}
			Tube(S, P, R, C, 5);
			if (Rng.Unit() < 0.5f)
			{
				const FVector F = P[2];
				const FVector E = F + (Up + Horizontal(Rng.Range(0.f, 2.f * PI)) * 0.5).GetSafeNormal() * (Hh * 0.4f);
				const FColor Fc = Col(Tone, 0.35f), Ec = Col(Tone * 1.1f, 0.75f);
				Tube(S, { F, FMath::Lerp(F, E, 0.5f) + Up * 2.0, E }, { 1.f, 0.9f, 0.7f }, { Fc, Fc, Ec }, 4);
			}
		}
	}
	else if (Variant == 1)
	{
		// A leather coral: a thick stalk under a fleshy, domed cap whose rim rolls into soft folds.
		static const FLinearColor Tones[] = { FLinearColor(0.34f, 0.27f, 0.14f), FLinearColor(0.25f, 0.28f, 0.13f), FLinearColor(0.38f, 0.25f, 0.17f) };
		const FLinearColor Tone = Vary(Tones[Rng.RangeInt(0, 2)], Rng, 0.1f, 0.06f);
		const FLinearColor Rim = (Tone * FLinearColor(1.25f, 1.2f, 1.1f)).GetClamped();
		const float StalkH = Rng.Range(10.f, 18.f), R = Rng.Range(22.f, 36.f);
		const float Ph = Rng.Range(0.f, 2.f * PI), Ph2 = Rng.Range(0.f, 2.f * PI);
		const int32 Folds = Rng.RangeInt(11, 15); // (many and uneven: a few big ones look like a starfish from above)
		const FColor Sc = Col(Tone * 1.15f, 0.f);
		Tube(S, { FVector(0, 0, -4), FVector(0, 0, StalkH * 0.5f), FVector(0, 0, StalkH) }, { 10.f, 8.5f, 11.f }, { Sc, Sc, Sc }, 12);
		const FVector C(0.0, 0.0, StalkH);
		// The cap's height: a dome, its rim rolling up and down in folds that grow towards the edge.
		auto Fold = [&](float r, float a)
		{
			const float Wave = FMath::Sin(a * Folds + Ph) * (0.7f + 0.3f * FMath::Sin(a * 2.f + Ph2)) + 0.4f * FMath::Sin(a * 5.f + Ph2);
			return R * 0.2f * (1.f - r * r) + Wave * FMath::Pow(r, 3.f) * R * 0.11f;
		};
		auto Edge = [&](float a) { return 1.f + 0.1f * FMath::Sin(a * 2.f + Ph2) + 0.05f * FMath::Sin(a * 3.f + Ph); };
		const int32 Rings = 9, Sectors = 72;
		const int32 TopFirst = Sheet(S, Rings, Sectors, [&](float r, float a) { return C + Horizontal(a) * (r * R * Edge(a)) + Up * (Fold(r, a) + 3.0); },
			[&](float r, float a) { return Col(Mix(Tone, Rim, FMath::SmoothStep(0.7f, 1.f, r)), r * 0.2f); }, Up);
		const int32 BotFirst = Sheet(S, Rings, Sectors, [&](float r, float a) { return C + Horizontal(a) * (r * R * Edge(a) * 0.985f) + Up * (Fold(r, a) - FMath::Lerp(4.f, 0.6f, r)); },
			[&](float r, float a) { return Col(Tone * 0.7f, r * 0.2f); }, -Up);
		// The rounded rim joining the top to the underside.
		const int32 TopEdge = TopFirst + 1 + (Rings - 1) * Sectors, BotEdge = BotFirst + 1 + (Rings - 1) * Sectors;
		for (int32 a = 0; a < Sectors; ++a)
		{
			const int32 T0 = TopEdge + a, T1 = TopEdge + (a + 1) % Sectors, B0 = BotEdge + a, B1 = BotEdge + (a + 1) % Sectors;
			const FVector Out = Horizontal(2.f * PI * (a + 0.5f) / Sectors);
			S.AddTriFacing(T0, B0, B1, Out);
			S.AddTriFacing(T0, B1, T1, Out);
		}
	}
	else
	{
		// A finger leather coral: a low mound bristling with short fingers.
		const FLinearColor Tone = Rng.Unit() < 0.5f ? Vary(FLinearColor(0.5f, 0.42f, 0.28f), Rng, 0.1f, 0.05f) : Vary(FLinearColor(0.3f, 0.38f, 0.24f), Rng, 0.1f, 0.05f);
		const float R = Rng.Range(20.f, 32.f);
		FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + 307);
		Blob(S, FVector(0.0, 0.0, -2.0), FVector(R, R, R * 0.4f), 8, 16, [&](const FVector& D) { return 1.f + 0.15f * Noise.Noise3(D.X * 2.0, D.Y * 2.0, D.Z * 2.0); },
			[&](const FVector& D, float) { return Col(Tone * 0.85f, 0.f); }, -2.f);
		const int32 Fingers = Rng.RangeInt(25, 40);
		for (int32 f = 0; f < Fingers; ++f)
		{
			const FVector B = RandomDisk(Rng, R * 0.8f);
			const float Zb = R * 0.4f * FMath::Sqrt(FMath::Max(0.f, 1.f - float(B.SizeSquared()) / (R * R))) - 3.f;
			const FVector Base(B.X, B.Y, Zb);
			const FVector Dir = (Up + B / R * 0.6 + RandomDisk(Rng, 0.3f)).GetSafeNormal();
			const float L = Rng.Range(7.f, 15.f);
			const FColor C0 = Col(Tone, 0.1f), C1 = Col(Tone * 1.15f, 0.35f);
			Tube(S, { Base, Base + Dir * (L * 0.5f), Base + Dir * L }, { 2.6f, 2.3f, 2.f }, { C0, C1, C1 }, 5);
		}
	}
	return M;
}
} // namespace

FProcModel BuildModel(EKind K, int32 Variant)
{
	const uint32 Seed = 9001u + uint32(K) * 131u + uint32(Variant) * 17u;
	switch (K)
	{
	case EKind::Eelgrass: return Eelgrass(Seed);
	case EKind::TurtleGrass: return TurtleGrass(Seed, Variant == 1);
	case EKind::GiantKelp:
	{
		static const float Heights[4] = { 600.f, 1000.f, 1500.f, 2100.f }; // OceanSeaPlants.cpp's KelpHeightsM
		return GiantKelp(Seed, Heights[FMath::Clamp(Variant, 0, 3)]);
	}
	case EKind::Oarweed: return Oarweed(Seed);
	case EKind::Wrack: return Wrack(Seed);
	case EKind::WrackRock: return WrackRock(Seed);
	case EKind::SeaLettuce: return SeaLettuce(Seed);
	case EKind::Mangrove:
	{
		static const float Heights[3] = { 520.f, 650.f, 800.f };
		return Mangrove(Seed, Heights[FMath::Clamp(Variant, 0, 2)], false);
	}
	case EKind::MangroveYoung: return Mangrove(Seed, Variant == 0 ? 150.f : 210.f, true);
	case EKind::MangrovePegs: return MangrovePegs(Seed);
	case EKind::Sargassum: return Sargassum(Seed);
	case EKind::ReefRock: return ReefRock(Seed);
	case EKind::ReefBed: return ReefBed(Seed);
	case EKind::TableCoral: return TableCoral(Seed);
	case EKind::Elkhorn: return Elkhorn(Seed);
	case EKind::BrainCoral: return BrainCoral(Seed);
	case EKind::MoundCoral: return MoundCoral(Seed);
	case EKind::Staghorn: return Staghorn(Seed);
	case EKind::SeaFan: return SeaFan(Seed);
	case EKind::SoftCoral: return SoftCoral(Seed, Variant);
	default: return FProcModel();
	}
}
} // namespace OceanSeaPlants
