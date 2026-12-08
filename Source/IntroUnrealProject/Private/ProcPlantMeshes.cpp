#include "ProcPlantMeshes.h"

// Conventions used throughout:
//  * Centimetres, Z up, the plant's root at the origin (slightly sunk so it never floats on slopes).
//  * A triangle's front face is the side its normal (C-A)x(B-A) points to (Unreal's winding).
//  * Thin parts (leaves, blades, petals) are emitted with both windings sharing one set of vertices, so they
//    light the same from either side with a one-sided material (no flipped dark backsides).
//  * Vertex colour RGB is the albedo (sRGB), alpha is how much the vertex moves in the wind or current.

void FProcModelSection::AddTriFacing(int32 A, int32 B, int32 C, const FVector& Dir)
{
	const FVector PA(Positions[A]);
	const FVector PB(Positions[B]);
	const FVector PC(Positions[C]);
	const FVector Face = FVector::CrossProduct(PC - PA, PB - PA);
	if (FVector::DotProduct(Face, Dir) < 0.0)
	{
		Swap(B, C);
	}
	Indices.Add(A);
	Indices.Add(B);
	Indices.Add(C);
}

namespace
{
using FSection = FProcModelSection;

const FVector Up(0.0, 0.0, 1.0);

FColor MakeColor(const FLinearColor& Linear, float Alpha)
{
	FColor C = Linear.GetClamped().ToFColor(true);
	C.A = uint8(FMath::Clamp(Alpha, 0.f, 1.f) * 255.f + 0.5f);
	return C;
}

FLinearColor Vary(const FLinearColor& Base, FProcRandom& Rng, float Brightness, float Hue)
{
	const float B = 1.f + Rng.Range(-Brightness, Brightness);
	return FLinearColor(
		Base.R * B * (1.f + Rng.Range(-Hue, Hue)),
		Base.G * B * (1.f + Rng.Range(-Hue, Hue)),
		Base.B * B * (1.f + Rng.Range(-Hue, Hue)));
}

FLinearColor LerpColor(const FLinearColor& A, const FLinearColor& B, float T)
{
	return A + (B - A) * T;
}

void AddTri(FSection& S, int32 A, int32 B, int32 C)
{
	S.AddTriFacing(A, B, C, FVector(S.Normals[A] + S.Normals[B] + S.Normals[C]));
}

/** Both windings: visible from either side, lit by the shared vertex normals. */
void AddTriBoth(FSection& S, int32 A, int32 B, int32 C)
{
	S.Indices.Add(A);
	S.Indices.Add(B);
	S.Indices.Add(C);
	S.Indices.Add(A);
	S.Indices.Add(C);
	S.Indices.Add(B);
}

FVector AnyPerpendicular(const FVector& D)
{
	return FVector::CrossProduct(D, FMath::Abs(D.Z) < 0.95 ? Up : FVector::ForwardVector).GetSafeNormal();
}

FVector RandomUnit(FProcRandom& Rng)
{
	const float Z = Rng.Range(-1.f, 1.f);
	const float A = Rng.Range(0.f, 2.f * PI);
	const float R = FMath::Sqrt(FMath::Max(0.f, 1.f - Z * Z));
	return FVector(R * FMath::Cos(A), R * FMath::Sin(A), Z);
}

FVector RandomDisk(FProcRandom& Rng, float Radius)
{
	const float A = Rng.Range(0.f, 2.f * PI);
	const float R = Radius * FMath::Sqrt(Rng.Unit());
	return FVector(R * FMath::Cos(A), R * FMath::Sin(A), 0.0);
}

FVector Horizontal(float Yaw)
{
	return FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0);
}

FVector RotateAround(const FVector& V, const FVector& Axis, float Angle)
{
	return FQuat(Axis.GetSafeNormal(), Angle).RotateVector(V);
}

/** A generalized cylinder along a polyline: one ring per point, per-ring radius and colour. */
void AddTube(FSection& S, TConstArrayView<FVector> P, TConstArrayView<float> R, TConstArrayView<FColor> C, int32 Sides, float UVScale = 0.01f)
{
	const int32 N = P.Num();
	if (N < 2)
	{
		return;
	}
	TArray<FVector> T;
	T.SetNum(N);
	for (int32 i = 0; i < N; ++i)
	{
		T[i] = (P[FMath::Min(i + 1, N - 1)] - P[FMath::Max(i - 1, 0)]).GetSafeNormal();
	}
	// Parallel transport the ring frame so the tube never twists.
	FVector Nrm = AnyPerpendicular(T[0]);
	const int32 Base = S.Positions.Num();
	double V = 0.0;
	// The bark texture wraps round a whole number of times, about as wide as it is tall on thick trunks.
	const float Around = FMath::Max(1.f, FMath::RoundToFloat(2.f * PI * R[0] * UVScale));
	for (int32 i = 0; i < N; ++i)
	{
		if (i > 0)
		{
			Nrm = FQuat::FindBetweenNormals(T[i - 1], T[i]).RotateVector(Nrm);
			Nrm = (Nrm - T[i] * FVector::DotProduct(Nrm, T[i])).GetSafeNormal();
			V += FVector::Dist(P[i], P[i - 1]) * UVScale;
		}
		const FVector B = FVector::CrossProduct(T[i], Nrm);
		for (int32 s = 0; s <= Sides; ++s)
		{
			const float A = 2.f * PI * s / Sides;
			const FVector Dir = Nrm * FMath::Cos(A) + B * FMath::Sin(A);
			S.AddVertex(P[i] + Dir * R[i], Dir, FVector2D(Around * float(s) / Sides, V), C[i]);
		}
	}
	const int32 Row = Sides + 1;
	for (int32 i = 0; i + 1 < N; ++i)
	{
		for (int32 s = 0; s < Sides; ++s)
		{
			const int32 A = Base + i * Row + s;
			const int32 Bv = A + 1;
			const int32 Cv = A + Row;
			const int32 D = Cv + 1;
			AddTri(S, A, Cv, Bv);
			AddTri(S, Bv, Cv, D);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------
// Indexed meshes with computed smooth normals (blobs, rocks, coral plates)
// ---------------------------------------------------------------------------------------------------------

struct FRawMesh
{
	TArray<FVector> P;
	TArray<FColor> C;
	TArray<FIntVector> T;

	int32 Add(const FVector& Pos, const FColor& Col)
	{
		P.Add(Pos);
		C.Add(Col);
		return P.Num() - 1;
	}
	void Tri(int32 A, int32 B, int32 Cc, const FVector& Dir)
	{
		const FVector Face = FVector::CrossProduct(P[Cc] - P[A], P[B] - P[A]);
		if (FVector::DotProduct(Face, Dir) < 0.0)
		{
			Swap(B, Cc);
		}
		T.Add(FIntVector(A, B, Cc));
	}
	void Emit(FSection& S, float UVScale = 0.01f) const
	{
		TArray<FVector> N;
		N.Init(FVector::ZeroVector, P.Num());
		for (const FIntVector& Tr : T)
		{
			const FVector Face = FVector::CrossProduct(P[Tr.Z] - P[Tr.X], P[Tr.Y] - P[Tr.X]);
			N[Tr.X] += Face;
			N[Tr.Y] += Face;
			N[Tr.Z] += Face;
		}
		const int32 Base = S.Positions.Num();
		for (int32 i = 0; i < P.Num(); ++i)
		{
			const FVector Nn = N[i].IsNearlyZero() ? Up : N[i];
			// Planar UVs from the dominant axis keep texels square enough for detail maps.
			const FVector A = Nn.GetAbs();
			const FVector2D UV = A.Z >= A.X && A.Z >= A.Y ? FVector2D(P[i].X, P[i].Y) : (A.X >= A.Y ? FVector2D(P[i].Y, P[i].Z) : FVector2D(P[i].X, P[i].Z));
			S.AddVertex(P[i], Nn, UV * UVScale, C[i]);
		}
		for (const FIntVector& Tr : T)
		{
			S.Indices.Add(Base + Tr.X);
			S.Indices.Add(Base + Tr.Y);
			S.Indices.Add(Base + Tr.Z);
		}
	}
};

struct FIcoMesh
{
	TArray<FVector> V;
	TArray<FIntVector> T;
};

/** Unit icosphere, every triangle facing outwards. */
FIcoMesh MakeIcosphere(int32 Subdiv)
{
	FIcoMesh M;
	const double G = (1.0 + FMath::Sqrt(5.0)) / 2.0;
	const FVector Corners[12] = {
		FVector(-1, G, 0), FVector(1, G, 0), FVector(-1, -G, 0), FVector(1, -G, 0),
		FVector(0, -1, G), FVector(0, 1, G), FVector(0, -1, -G), FVector(0, 1, -G),
		FVector(G, 0, -1), FVector(G, 0, 1), FVector(-G, 0, -1), FVector(-G, 0, 1) };
	for (const FVector& Corner : Corners)
	{
		M.V.Add(Corner.GetSafeNormal());
	}
	const int32 Faces[20][3] = {
		{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
		{3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1} };
	for (const auto& F : Faces)
	{
		M.T.Add(FIntVector(F[0], F[1], F[2]));
	}
	for (int32 Level = 0; Level < Subdiv; ++Level)
	{
		TMap<uint64, int32> Mid;
		auto GetMid = [&M, &Mid](int32 A, int32 B)
		{
			const uint64 Key = (uint64(FMath::Min(A, B)) << 32) | uint64(FMath::Max(A, B));
			if (const int32* Found = Mid.Find(Key))
			{
				return *Found;
			}
			const FVector NewV = ((M.V[A] + M.V[B]) * 0.5).GetSafeNormal();
			const int32 Index = M.V.Add(NewV);
			Mid.Add(Key, Index);
			return Index;
		};
		TArray<FIntVector> NewT;
		NewT.Reserve(M.T.Num() * 4);
		for (const FIntVector& Tr : M.T)
		{
			const int32 A = GetMid(Tr.X, Tr.Y);
			const int32 B = GetMid(Tr.Y, Tr.Z);
			const int32 C = GetMid(Tr.Z, Tr.X);
			NewT.Add(FIntVector(Tr.X, A, C));
			NewT.Add(FIntVector(Tr.Y, B, A));
			NewT.Add(FIntVector(Tr.Z, C, B));
			NewT.Add(FIntVector(A, B, C));
		}
		M.T = MoveTemp(NewT);
	}
	for (FIntVector& Tr : M.T)
	{
		const FVector Face = FVector::CrossProduct(M.V[Tr.Z] - M.V[Tr.X], M.V[Tr.Y] - M.V[Tr.X]);
		if (FVector::DotProduct(Face, M.V[Tr.X] + M.V[Tr.Y] + M.V[Tr.Z]) < 0.0)
		{
			Swap(Tr.Y, Tr.Z);
		}
	}
	return M;
}

/** A smooth ellipsoid blob (coconuts, bulbs, bladders, branch tips). */
void AddBlob(FSection& S, const FVector& Center, const FVector& Radii, int32 Subdiv, const FColor& Color)
{
	const FIcoMesh Ico = MakeIcosphere(Subdiv);
	FRawMesh Raw;
	for (const FVector& V : Ico.V)
	{
		Raw.Add(Center + V * Radii, Color);
	}
	Raw.T = Ico.T;
	Raw.Emit(S);
}

// ---------------------------------------------------------------------------------------------------------
// Leaves and blades
// ---------------------------------------------------------------------------------------------------------

/**
 * Leaf outlines. Each is a list of stations from the stalk (v = 0) to the tip (v = 1) with the half width of the
 * blade there (w, 1 = the widest); lobes and teeth are stations that jut out between ones that cut in. Every kind
 * of tree and plant sets its own with a FLeafShapeScope while it is built.
 */
enum class ELeafShape : uint8
{
	Diamond,    // a plain kite (petal-less odds and ends)
	Oval,       // beech, saplings: smooth, pointed tip
	Obovate,    // bushes: widest towards the rounded tip
	OakLobed,   // oak: rounded lobes down both sides
	Palmate,    // maple: pointed lobes spreading from the stalk
	Serrated,   // birch: small, triangular, toothed edge
	Lanceolate, // willow, desert shrubs: long and narrow
	Deltoid,    // poplar: broad heart-shaped base
	Petal,      // flowers: rounded spoon
	Scale,      // cypress sprays
	Pinnate,    // acacia: a stalk with pairs of tiny leaflets
	Runcinate,  // dandelion: deep jagged lobes pointing back towards the stalk
	Spiny,      // thistle: many sharp teeth
	Round,      // clover leaflet: about as wide as long, blunt tip
};

struct FLeafProfile
{
	int32 Num = 0;
	const float* V = nullptr;
	const float* W = nullptr;
};

FLeafProfile GetLeafProfile(ELeafShape Shape)
{
	static const float DiamondV[] = { 0.f, 0.42f, 1.f };
	static const float DiamondW[] = { 0.f, 1.f, 0.f };
	static const float OvalV[] = { 0.f, 0.08f, 0.22f, 0.42f, 0.62f, 0.8f, 0.93f, 1.f };
	static const float OvalW[] = { 0.12f, 0.55f, 0.86f, 1.f, 0.92f, 0.66f, 0.3f, 0.f };
	static const float ObovateV[] = { 0.f, 0.15f, 0.38f, 0.6f, 0.78f, 0.9f, 0.97f, 1.f };
	static const float ObovateW[] = { 0.1f, 0.42f, 0.72f, 0.95f, 1.f, 0.82f, 0.45f, 0.f };
	static const float OakV[] = { 0.f, 0.07f, 0.15f, 0.24f, 0.33f, 0.42f, 0.52f, 0.62f, 0.72f, 0.82f, 0.91f, 1.f };
	static const float OakW[] = { 0.12f, 0.5f, 0.28f, 0.78f, 0.42f, 0.95f, 0.48f, 0.88f, 0.4f, 0.65f, 0.3f, 0.f };
	static const float PalmateV[] = { 0.f, 0.06f, 0.16f, 0.26f, 0.36f, 0.48f, 0.6f, 0.72f, 0.84f, 1.f };
	static const float PalmateW[] = { 0.3f, 0.95f, 0.75f, 1.f, 0.35f, 0.72f, 0.28f, 0.45f, 0.22f, 0.f };
	static const float SerratedV[] = { 0.f, 0.08f, 0.18f, 0.28f, 0.38f, 0.5f, 0.62f, 0.74f, 0.87f, 1.f };
	static const float SerratedW[] = { 0.25f, 0.8f, 1.f, 0.84f, 0.92f, 0.7f, 0.74f, 0.48f, 0.4f, 0.f };
	static const float LanceV[] = { 0.f, 0.12f, 0.3f, 0.55f, 0.78f, 0.92f, 1.f };
	static const float LanceW[] = { 0.15f, 0.65f, 0.95f, 1.f, 0.7f, 0.35f, 0.f };
	static const float DeltoidV[] = { 0.f, 0.05f, 0.14f, 0.3f, 0.5f, 0.7f, 0.86f, 1.f };
	static const float DeltoidW[] = { 0.55f, 0.92f, 1.f, 0.85f, 0.6f, 0.36f, 0.16f, 0.f };
	static const float PetalV[] = { 0.f, 0.25f, 0.55f, 0.8f, 0.93f, 1.f };
	static const float PetalW[] = { 0.15f, 0.7f, 1.f, 0.92f, 0.6f, 0.f };
	static const float ScaleV[] = { 0.f, 0.2f, 0.45f, 0.7f, 0.88f, 1.f };
	static const float ScaleW[] = { 0.3f, 0.85f, 1.f, 0.75f, 0.4f, 0.f };
	// Each lobe's point sits just above the notch below it, so the teeth hook back towards the stalk.
	static const float RuncinateV[] = { 0.f, 0.1f, 0.13f, 0.24f, 0.27f, 0.39f, 0.42f, 0.55f, 0.58f, 0.72f, 0.76f, 0.9f, 1.f };
	static const float RuncinateW[] = { 0.06f, 0.18f, 0.62f, 0.22f, 0.75f, 0.26f, 0.85f, 0.3f, 0.92f, 0.34f, 1.f, 0.55f, 0.f };
	static const float SpinyV[] = { 0.f, 0.06f, 0.1f, 0.17f, 0.21f, 0.29f, 0.33f, 0.41f, 0.45f, 0.53f, 0.57f, 0.65f, 0.69f, 0.77f, 0.81f, 0.89f, 1.f };
	static const float SpinyW[] = { 0.1f, 0.75f, 0.32f, 0.95f, 0.42f, 1.f, 0.48f, 1.f, 0.48f, 0.95f, 0.44f, 0.85f, 0.38f, 0.7f, 0.28f, 0.45f, 0.f };
	static const float RoundV[] = { 0.f, 0.12f, 0.3f, 0.5f, 0.7f, 0.86f, 0.95f, 1.f };
	static const float RoundW[] = { 0.12f, 0.6f, 0.88f, 1.f, 0.98f, 0.85f, 0.6f, 0.32f };
	switch (Shape)
	{
	case ELeafShape::Runcinate: return { UE_ARRAY_COUNT(RuncinateV), RuncinateV, RuncinateW };
	case ELeafShape::Spiny: return { UE_ARRAY_COUNT(SpinyV), SpinyV, SpinyW };
	case ELeafShape::Round: return { UE_ARRAY_COUNT(RoundV), RoundV, RoundW };
	case ELeafShape::Oval: return { UE_ARRAY_COUNT(OvalV), OvalV, OvalW };
	case ELeafShape::Obovate: return { UE_ARRAY_COUNT(ObovateV), ObovateV, ObovateW };
	case ELeafShape::OakLobed: return { UE_ARRAY_COUNT(OakV), OakV, OakW };
	case ELeafShape::Palmate: return { UE_ARRAY_COUNT(PalmateV), PalmateV, PalmateW };
	case ELeafShape::Serrated: return { UE_ARRAY_COUNT(SerratedV), SerratedV, SerratedW };
	case ELeafShape::Lanceolate: return { UE_ARRAY_COUNT(LanceV), LanceV, LanceW };
	case ELeafShape::Deltoid: return { UE_ARRAY_COUNT(DeltoidV), DeltoidV, DeltoidW };
	case ELeafShape::Petal: return { UE_ARRAY_COUNT(PetalV), PetalV, PetalW };
	case ELeafShape::Scale: return { UE_ARRAY_COUNT(ScaleV), ScaleV, ScaleW };
	default: return { UE_ARRAY_COUNT(DiamondV), DiamondV, DiamondW };
	}
}

/** The leaf outline AddLeaf draws (set per species while a plant is built). */
thread_local ELeafShape GLeafShape = ELeafShape::Diamond;

struct FLeafShapeScope
{
	ELeafShape Previous;
	explicit FLeafShapeScope(ELeafShape Shape) : Previous(GLeafShape) { GLeafShape = Shape; }
	~FLeafShapeScope() { GLeafShape = Previous; }
};

/** One leaf blade of the given outline: folded along its midrib, edges drooping a little. UV u across, v along. */
void AddShapedLeaf(FSection& S, ELeafShape Shape, const FVector& Base, const FVector& Along, const FVector& FaceNormal, float Length, float Width,
	const FVector& ShadeNormal, const FColor& Color, const FColor& TipColor)
{
	const FVector Side = FVector::CrossProduct(FaceNormal, Along).GetSafeNormal();
	const FLeafProfile P = GetLeafProfile(Shape);
	int32 PrevM = -1, PrevL = -1, PrevR = -1;
	auto Tri = [&S](int32 A, int32 B, int32 C)
	{
		if (A != B && B != C && A != C)
		{
			AddTriBoth(S, A, B, C);
		}
	};
	for (int32 i = 0; i < P.Num; ++i)
	{
		const float V = P.V[i];
		const float W = P.W[i];
		const FVector C = Base + Along * Length * V;
		const FColor Col = V > 0.7f ? TipColor : Color;
		const int32 M = S.AddVertex(C + FaceNormal * Width * 0.06f * W, ShadeNormal, FVector2D(0.5, V), Col);
		int32 L = M, R = M;
		if (W > 0.001f)
		{
			const FVector Edge = Side * Width * 0.5f * W;
			const FVector Droop = -FaceNormal * Width * 0.12f * W;
			L = S.AddVertex(C + Edge + Droop, ShadeNormal, FVector2D(0.5 + 0.5 * W, V), Col);
			R = S.AddVertex(C - Edge + Droop, ShadeNormal, FVector2D(0.5 - 0.5 * W, V), Col);
		}
		if (PrevM >= 0)
		{
			Tri(PrevM, PrevL, L);
			Tri(PrevM, L, M);
			Tri(PrevM, M, R);
			Tri(PrevM, R, PrevR);
		}
		PrevM = M;
		PrevL = L;
		PrevR = R;
	}
}

/** A compound leaf: a stalk with pairs of tiny leaflets (acacia). */
void AddCompoundLeaf(FSection& S, const FVector& Base, const FVector& Along, const FVector& FaceNormal, float Length, float Width,
	const FVector& ShadeNormal, const FColor& Color, const FColor& TipColor)
{
	const FVector Side = FVector::CrossProduct(FaceNormal, Along).GetSafeNormal();
	const int32 Pairs = 6;
	const float Leaflet = Width * 0.55f;
	for (int32 k = 0; k < Pairs; ++k)
	{
		const float V = 0.2f + 0.8f * k / (Pairs - 1);
		const FVector At = Base + Along * Length * V;
		const FColor Col = V > 0.7f ? TipColor : Color;
		for (int32 Sign = -1; Sign <= 1; Sign += 2)
		{
			const FVector Dir = (Side * float(Sign) + Along * 0.55f).GetSafeNormal();
			AddShapedLeaf(S, ELeafShape::Diamond, At, Dir, FaceNormal, Leaflet * (1.f - 0.3f * V), Leaflet * 0.45f, ShadeNormal, Col, Col);
		}
	}
	AddShapedLeaf(S, ELeafShape::Diamond, Base + Along * Length * 0.95f, Along, FaceNormal, Leaflet * 0.8f, Leaflet * 0.4f, ShadeNormal, TipColor, TipColor);
}

/** A leaf in the current plant's outline (see FLeafShapeScope), folded slightly along its midrib. */
void AddLeaf(FSection& S, const FVector& Base, const FVector& Along, const FVector& FaceNormal, float Length, float Width,
	const FVector& ShadeNormal, const FColor& Color, const FColor& TipColor)
{
	if (GLeafShape == ELeafShape::Pinnate)
	{
		AddCompoundLeaf(S, Base, Along, FaceNormal, Length, Width, ShadeNormal, Color, TipColor);
		return;
	}
	AddShapedLeaf(S, GLeafShape, Base, Along, FaceNormal, Length, Width, ShadeNormal, Color, TipColor);
}

/**
 * A ball of leaves around Center. Their normals point away from ShadeCenter (blended with the cluster's own
 * centre), the usual trick that makes a canopy light like one soft volume instead of thousands of cards.
 */
void AddLeafCluster(FSection& S, FProcRandom& Rng, const FVector& Center, float Radius, int32 Count, float LeafLength,
	const FLinearColor& BaseColor, const FVector& ShadeCenter, float ShadeRadius, float Sway, float GroundZ = -1e9f)
{
	const FLinearColor Tint = Vary(BaseColor, Rng, 0.12f, 0.08f);
	for (int32 i = 0; i < Count; ++i)
	{
		const FVector Dir = RandomUnit(Rng);
		const float R = Radius * FMath::Sqrt(Rng.Range(0.1f, 1.f));
		FVector P = Center + Dir * R * FVector(1.0, 1.0, 0.8);
		P.Z = FMath::Max<double>(P.Z, GroundZ);
		const FVector FromShade = P - ShadeCenter;
		const FVector Shade = ((P - Center).GetSafeNormal() * 0.4 + FromShade.GetSafeNormal() * 0.6 + Up * 0.3).GetSafeNormal();
		const FVector Along = (RandomUnit(Rng) + Shade * 0.5 - Up * 0.35).GetSafeNormal();
		FVector Face = Shade - Along * FVector::DotProduct(Shade, Along);
		Face = Face.IsNearlyZero() ? AnyPerpendicular(Along) : Face.GetSafeNormal();
		Face = RotateAround(Face, Along, Rng.Range(-0.6f, 0.6f));

		// Leaves deep inside the crown get less sky: darken them as cheap ambient occlusion.
		const float Depth = FMath::Clamp(float(FromShade.Size() / FMath::Max(ShadeRadius, 1.f)), 0.f, 1.f);
		const float Light = FMath::Lerp(0.45f, 1.05f, Depth) * Rng.Range(0.85f, 1.15f);
		const FLinearColor Col = Tint * Light;
		const FLinearColor Tip = LerpColor(Col, FLinearColor(Col.R * 1.35f + 0.01f, Col.G * 1.25f, Col.B * 0.8f), 0.6f);
		const float Len = LeafLength * Rng.Range(0.75f, 1.25f);
		AddLeaf(S, P - Along * Len * 0.3f, Along, Face, Len, Len * Rng.Range(0.5f, 0.7f), Shade,
			MakeColor(Col, Sway), MakeColor(Tip, FMath::Min(1.f, Sway + 0.15f)));
	}
}

struct FBlade
{
	FVector Base = FVector::ZeroVector;
	FVector Side = FVector(1, 0, 0);
	FVector Lean = FVector(0, 1, 0); // horizontal direction the blade bends towards
	float Height = 50.f;
	float Width = 3.f;
	float Curve = 0.4f;     // how far it bends over, as a fraction of its height
	float Taper = 1.f;      // 1 = pointed tip, 0 = ribbon of constant width
	float Twist = 0.f;      // radians over the length
	float Ruffle = 0.f;     // wavy edges (kelp), centimetres
	int32 Segments = 4;
	FLinearColor BaseColor = FLinearColor(0.05f, 0.09f, 0.02f);
	FLinearColor TipColor = FLinearColor(0.16f, 0.22f, 0.06f);
	float SwayBase = 0.f;
	float SwayTip = 1.f;
	float UpNormal = 0.65f; // how much the shading normal leans to straight up
};

void AddBlade(FSection& S, const FBlade& B)
{
	int32 PrevL = -1;
	int32 PrevR = -1;
	for (int32 k = 0; k <= B.Segments; ++k)
	{
		const float s = float(k) / B.Segments;
		const FVector P = B.Base + Up * B.Height * s * (1.f - 0.35f * B.Curve * s) + B.Lean * B.Height * B.Curve * s * s;
		const FVector Side = RotateAround(B.Side, Up, B.Twist * s);
		const FVector Tangent = (Up * (1.f - 0.7f * B.Curve * s) + B.Lean * 2.f * B.Curve * s).GetSafeNormal();
		FVector FaceN = FVector::CrossProduct(Side, Tangent).GetSafeNormal();
		if (FVector::DotProduct(FaceN, B.Lean) < 0.0)
		{
			FaceN = -FaceN;
		}
		const FVector Shade = (FaceN * (1.f - B.UpNormal) + Up * B.UpNormal).GetSafeNormal();
		const float Taper = B.Taper > 0.f ? 1.f - B.Taper * FMath::Pow(s, 1.6f) : 1.f - 0.25f * s;
		const float W = B.Width * FMath::Max(Taper, 0.f) * (k == 0 ? 0.8f : 1.f);
		const FVector Ruffle = FaceN * B.Ruffle * FMath::Sin(k * 2.7f) * FMath::Min(1.f, s * 4.f);
		const FColor Col = MakeColor(LerpColor(B.BaseColor, B.TipColor, s), FMath::Lerp(B.SwayBase, B.SwayTip, FMath::Pow(s, 1.3f)));
		const int32 L = S.AddVertex(P - Side * W * 0.5f + Ruffle, Shade, FVector2D(0.0, s), Col);
		const int32 R = S.AddVertex(P + Side * W * 0.5f - Ruffle, Shade, FVector2D(1.0, s), Col);
		if (PrevL >= 0)
		{
			AddTriBoth(S, PrevL, PrevR, R);
			if (W > 0.01f)
			{
				AddTriBoth(S, PrevL, R, L);
			}
		}
		PrevL = L;
		PrevR = R;
	}
}

// ---------------------------------------------------------------------------------------------------------
// Branching (broadleaf trees and branch coral)
// ---------------------------------------------------------------------------------------------------------

struct FTreeContext
{
	FSection* Bark = nullptr;
	FSection* Leaves = nullptr;
	FProcRandom* Rng = nullptr;
	FLinearColor BarkColor;
	FLinearColor LeafColor;
	FVector CrownCenter;
	float CrownRadius = 400.f;
	float Height = 1000.f;
	int32 MaxDepth = 3;
	float LeafSize = 50.f;
	int32 LeavesPerCluster = 30;
	float ClusterRadius = 110.f;
};

void GrowTreeBranch(FTreeContext& Ctx, const FVector& Start, const FVector& Direction, float Length, float Radius, int32 Depth)
{
	FProcRandom& Rng = *Ctx.Rng;
	const int32 Segs = Depth == 0 ? 7 : (Depth == 1 ? 5 : 3);
	TArray<FVector> P;
	TArray<float> R;
	TArray<FColor> C;
	FVector Pos = Start;
	FVector D = Direction.GetSafeNormal();
	if (Depth == 0)
	{
		// Root flare: a wide ring under the ground and a slightly wide one just above it.
		P.Add(Pos - Up * 60.f);
		R.Add(Radius * 1.7f);
		C.Add(MakeColor(Ctx.BarkColor * 0.8f, 0.f));
		P.Add(Pos + Up * 25.f);
		R.Add(Radius * 1.3f);
		C.Add(MakeColor(Ctx.BarkColor * 0.9f, 0.f));
		Pos += Up * 80.f;
	}
	for (int32 i = 0; i <= Segs; ++i)
	{
		const float t = float(i) / Segs;
		P.Add(Pos);
		R.Add(Radius * FMath::Lerp(1.f, Depth == Ctx.MaxDepth ? 0.25f : 0.6f, t));
		const float Sway = FMath::Clamp(Depth * 0.14f + t * 0.12f, 0.f, 0.6f);
		C.Add(MakeColor(Ctx.BarkColor * Rng.Range(0.9f, 1.1f), Sway));
		// Wander a little, branches reach up towards the light, the trunk mostly straight.
		D = (D + RandomUnit(Rng) * (Depth == 0 ? 0.06f : 0.2f) + Up * (Depth == 0 ? 0.04f : 0.08f)).GetSafeNormal();
		Pos += D * Length / Segs;
	}
	AddTube(*Ctx.Bark, P, R, C, Depth == 0 ? 10 : FMath::Max(4, 8 - Depth * 2));

	const int32 First = Depth == 0 ? 2 : 0; // ignore the flare rings when picking points along the branch
	const int32 Last = P.Num() - 1;
	const FVector Tip = P[Last];
	if (Depth < Ctx.MaxDepth)
	{
		const int32 NumChildren = Depth == 0 ? Rng.RangeInt(4, 6) : Rng.RangeInt(2, 3);
		const float Angle0 = Rng.Range(0.f, 2.f * PI);
		for (int32 k = 0; k < NumChildren; ++k)
		{
			const float t = Depth == 0
				? FMath::Lerp(0.5f, 0.92f, (k + Rng.Unit()) / NumChildren)
				: Rng.Range(0.35f, 0.95f);
			const float F = First + t * (Last - First);
			const int32 Seg = FMath::Min(int32(F), Last - 1);
			const FVector At = FMath::Lerp(P[Seg], P[Seg + 1], F - Seg);
			const FVector ParentDir = (P[Seg + 1] - P[Seg]).GetSafeNormal();
			const float Spread = FMath::DegreesToRadians(Depth == 0 ? Rng.Range(42.f, 62.f) : Rng.Range(28.f, 50.f));
			const FVector Axis = RotateAround(AnyPerpendicular(ParentDir), ParentDir, Angle0 + k * 2.39996f);
			FVector ChildDir = RotateAround(ParentDir, Axis, Spread);
			ChildDir = (ChildDir + Up * 0.2f).GetSafeNormal();
			const float ChildLength = Depth == 0
				? Length * Rng.Range(0.42f, 0.55f) * (1.1f - 0.3f * t)
				: Length * Rng.Range(0.55f, 0.72f) * (1.15f - 0.35f * t);
			const float ChildRadius = R[Seg] * Rng.Range(0.5f, 0.66f);
			GrowTreeBranch(Ctx, At, ChildDir, ChildLength, ChildRadius, Depth + 1);
		}
	}
	if (Depth >= 1 || Depth == Ctx.MaxDepth)
	{
		const float Scale = Depth == Ctx.MaxDepth ? 1.f : 1.25f;
		AddLeafCluster(*Ctx.Leaves, Rng, Tip + D * Ctx.ClusterRadius * 0.25f, Ctx.ClusterRadius * Scale, int32(Ctx.LeavesPerCluster * Scale),
			Ctx.LeafSize, Ctx.LeafColor, Ctx.CrownCenter, Ctx.CrownRadius, 0.55f);
		if (Depth == Ctx.MaxDepth)
		{
			const FVector Mid = P[FMath::Max(1, Last / 2)];
			AddLeafCluster(*Ctx.Leaves, Rng, Mid, Ctx.ClusterRadius * 0.85f, Ctx.LeavesPerCluster * 2 / 3,
				Ctx.LeafSize, Ctx.LeafColor, Ctx.CrownCenter, Ctx.CrownRadius, 0.5f);
		}
	}
	else if (Depth == 0)
	{
		AddLeafCluster(*Ctx.Leaves, Rng, Tip + Up * Ctx.ClusterRadius * 0.4f, Ctx.ClusterRadius * 1.6f, Ctx.LeavesPerCluster * 2,
			Ctx.LeafSize, Ctx.LeafColor, Ctx.CrownCenter, Ctx.CrownRadius, 0.5f);
	}
}

/** Pine branch: a drooping fern-like frond with jagged (needle tuft) edges. */
void AddPineFrond(FSection& S, FProcRandom& Rng, const FVector& Root, const FVector& Out, float Length, float Width, float Droop,
	const FLinearColor& Inner, const FLinearColor& Outer, float Sway, float Lift)
{
	const FVector Side = FVector::CrossProduct(Up, Out).GetSafeNormal();
	const int32 Stations = 8;
	int32 PrevC = -1;
	int32 PrevL = -1;
	int32 PrevR = -1;
	for (int32 k = 0; k <= Stations; ++k)
	{
		const float s = float(k) / Stations;
		const FVector Q = Root + Out * Length * s + Up * (Length * (0.1f * s - Droop * s * s) + Lift);
		const float Envelope = FMath::Sin(FMath::Min(s * 1.25f + 0.08f, 1.f) * PI * 0.5f) * (1.f - 0.85f * FMath::Pow(s, 1.5f));
		const float W = Width * Envelope * (k % 2 == 0 ? 1.f : 0.6f) * Rng.Range(0.85f, 1.1f);
		const FVector Shade = (Up * 0.75f + Out * 0.45f).GetSafeNormal();
		const FColor CenterCol = MakeColor(LerpColor(Inner, Outer, s * 0.6f), Sway * s);
		const FColor EdgeCol = MakeColor(LerpColor(Inner, Outer, 0.3f + s * 0.7f), Sway * s);
		const int32 C = S.AddVertex(Q + Up * W * 0.12f, Shade, FVector2D(0.5, s), CenterCol);
		const int32 L = S.AddVertex(Q - Side * W * 0.5f - Up * W * 0.18f, (Shade - Side * 0.35f).GetSafeNormal(), FVector2D(0.0, s), EdgeCol);
		const int32 R = S.AddVertex(Q + Side * W * 0.5f - Up * W * 0.18f, (Shade + Side * 0.35f).GetSafeNormal(), FVector2D(1.0, s), EdgeCol);
		if (PrevC >= 0)
		{
			AddTriBoth(S, PrevC, PrevL, C);
			AddTriBoth(S, PrevL, L, C);
			AddTriBoth(S, PrevC, C, PrevR);
			AddTriBoth(S, PrevR, C, R);
		}
		PrevC = C;
		PrevL = L;
		PrevR = R;
	}
}

void AddCoralBranch(FSection& S, FProcRandom& Rng, const FVector& Start, const FVector& Direction, float Length, float Radius,
	int32 Depth, int32 MaxDepth, const FLinearColor& Base, const FLinearColor& Tip)
{
	TArray<FVector> P;
	TArray<float> R;
	TArray<FColor> C;
	FVector Pos = Start;
	FVector D = Direction.GetSafeNormal();
	const int32 Segs = 4;
	for (int32 i = 0; i <= Segs; ++i)
	{
		const float t = float(i) / Segs;
		const float Global = (Depth + t) / (MaxDepth + 1);
		P.Add(Pos);
		R.Add(Radius * FMath::Lerp(1.f, 0.8f, t));
		C.Add(MakeColor(LerpColor(Base, Tip, Global * Global), 0.f));
		D = (D + RandomUnit(Rng) * 0.25f + Up * 0.18f).GetSafeNormal();
		Pos += D * Length / Segs;
	}
	AddTube(S, P, R, C, 7);
	if (Depth >= MaxDepth)
	{
		AddBlob(S, P.Last(), FVector(R.Last() * 1.2f), 1, MakeColor(Tip * 1.15f, 0.f));
		return;
	}
	const int32 Children = Rng.RangeInt(2, 3);
	const float Angle0 = Rng.Range(0.f, 2.f * PI);
	for (int32 k = 0; k < Children; ++k)
	{
		const FVector At = k == 0 ? P.Last() : P[Rng.RangeInt(2, Segs)];
		const FVector Axis = RotateAround(AnyPerpendicular(D), D, Angle0 + k * 2.39996f);
		const FVector ChildDir = RotateAround(D, Axis, FMath::DegreesToRadians(Rng.Range(22.f, 45.f)));
		AddCoralBranch(S, Rng, At, ChildDir, Length * Rng.Range(0.65f, 0.85f), R.Last() * Rng.Range(0.75f, 0.9f), Depth + 1, MaxDepth, Base, Tip);
	}
}

FLinearColor CoralColor(int32 Palette)
{
	switch (Palette & 3)
	{
	case 0: return FLinearColor(0.72f, 0.20f, 0.05f);  // orange
	case 1: return FLinearColor(0.70f, 0.17f, 0.32f);  // pink
	case 2: return FLinearColor(0.28f, 0.09f, 0.52f);  // purple
	default: return FLinearColor(0.78f, 0.58f, 0.08f); // yellow
	}
}

FVector CapsuleAlong(const FVector& A, const FVector& B, FRotator& OutRotation, float& OutLength)
{
	const FVector Axis = B - A;
	OutLength = Axis.Size();
	OutRotation = FRotationMatrix::MakeFromZ(Axis.GetSafeNormal()).Rotator();
	return (A + B) * 0.5;
}
} // namespace

// =========================================================================================================
// Trees
// =========================================================================================================

FProcModel ProcPlants::BroadleafTree(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(2);
	FProcRandom Rng(Seed * 747796405u + 2891336453u);
	FTreeContext Ctx;
	Ctx.Bark = &M.Sections[0];
	Ctx.Leaves = &M.Sections[1];
	Ctx.Rng = &Rng;
	Ctx.Height = Rng.Range(900.f, 1450.f);
	Ctx.BarkColor = Vary(FLinearColor(0.10f, 0.08f, 0.06f), Rng, 0.2f, 0.06f);
	static const FLinearColor LeafTones[] = {
		FLinearColor(0.070f, 0.150f, 0.028f), FLinearColor(0.055f, 0.120f, 0.030f),
		FLinearColor(0.095f, 0.165f, 0.030f), FLinearColor(0.120f, 0.150f, 0.030f) };
	Ctx.LeafColor = Vary(LeafTones[Rng.RangeInt(0, 3)], Rng, 0.1f, 0.06f);
	Ctx.CrownCenter = FVector(0, 0, Ctx.Height * 0.66f);
	Ctx.CrownRadius = Ctx.Height * 0.36f;
	Ctx.MaxDepth = 3;
	Ctx.LeafSize = Ctx.Height * 0.05f;
	Ctx.LeavesPerCluster = 30;
	Ctx.ClusterRadius = Ctx.Height * 0.085f;

	const float TrunkRadius = Ctx.Height * Rng.Range(0.019f, 0.025f);
	const FVector Lean = FVector(Rng.Range(-1.f, 1.f), Rng.Range(-1.f, 1.f), 0.0) * 0.08;
	GrowTreeBranch(Ctx, FVector::ZeroVector, (Up + Lean).GetSafeNormal(), Ctx.Height * 0.72f, TrunkRadius, 0);

	FProcModel::FCapsule Trunk;
	Trunk.Center = FVector(0, 0, Ctx.Height * 0.22f);
	Trunk.Rotation = FRotator::ZeroRotator;
	Trunk.Radius = TrunkRadius * 1.1f;
	Trunk.Length = Ctx.Height * 0.4f;
	M.Capsules.Add(Trunk);
	return M;
}

FProcModel ProcPlants::PineTree(uint32 Seed, bool bSnowy)
{
	FProcModel M;
	M.Sections.SetNum(2);
	FSection& Bark = M.Sections[0];
	FSection& Needles = M.Sections[1];
	FProcRandom Rng(Seed * 2654435761u + 97u + (bSnowy ? 1013u : 0u));
	const float H = Rng.Range(1100.f, 1900.f);
	const float TrunkRadius = H * Rng.Range(0.015f, 0.019f);
	const float MaxCrown = H * Rng.Range(0.19f, 0.24f);
	const float CrownBase = H * Rng.Range(0.10f, 0.2f);
	const FLinearColor BarkCol = Vary(FLinearColor(0.085f, 0.055f, 0.04f), Rng, 0.15f, 0.05f);
	const FLinearColor Inner = Vary(FLinearColor(0.036f, 0.075f, 0.034f), Rng, 0.12f, 0.06f);
	const FLinearColor Outer = Vary(FLinearColor(0.080f, 0.155f, 0.050f), Rng, 0.12f, 0.08f);
	const FLinearColor Snow(0.80f, 0.84f, 0.90f);

	// Trunk
	{
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		const FVector Wobble(Rng.Range(-1.f, 1.f), Rng.Range(-1.f, 1.f), 0.f);
		const int32 Rings = 10;
		P.Add(FVector(0, 0, -60));
		R.Add(TrunkRadius * 1.6f);
		C.Add(MakeColor(BarkCol * 0.8f, 0.f));
		for (int32 i = 0; i <= Rings; ++i)
		{
			const float t = float(i) / Rings;
			P.Add(FVector(0, 0, FMath::Lerp(20.f, H, t)) + Wobble * FMath::Sin(t * 3.f) * 12.f);
			R.Add(TrunkRadius * FMath::Lerp(i == 0 ? 1.25f : 1.f, 0.08f, t));
			C.Add(MakeColor(BarkCol * Rng.Range(0.9f, 1.1f), t * 0.3f));
		}
		AddTube(Bark, P, R, C, 9);
	}

	// A dark inner cone fills the gaps between the fronds.
	{
		TArray<FVector> P = { FVector(0, 0, CrownBase - 30.f), FVector(0, 0, FMath::Lerp(CrownBase, H, 0.5f)), FVector(0, 0, H * 0.98f) };
		TArray<float> R = { MaxCrown * 0.45f, MaxCrown * 0.25f, 6.f };
		const FColor Dark = MakeColor(Inner * 0.7f, 0.1f);
		TArray<FColor> C = { Dark, Dark, Dark };
		AddTube(Needles, P, R, C, 10);
	}

	// Dense whorls of branches all the way up (close up, the dark inner cone should barely show between them).
	const int32 Tiers = Rng.RangeInt(16, 21);
	for (int32 i = 0; i < Tiers; ++i)
	{
		const float t = FMath::Clamp((i + Rng.Range(-0.2f, 0.2f)) / Tiers, 0.f, 0.97f);
		const float Z = FMath::Lerp(CrownBase, H * 0.97f, t);
		const float TierRadius = MaxCrown * FMath::Pow(1.f - t, 0.95f) * Rng.Range(0.85f, 1.1f) + 40.f;
		const int32 Fronds = FMath::Max(6, int32(FMath::Lerp(14.f, 6.f, t)));
		const float Yaw0 = Rng.Range(0.f, 2.f * PI);
		for (int32 f = 0; f < Fronds; ++f)
		{
			const float Yaw = Yaw0 + 2.f * PI * (f + Rng.Range(-0.25f, 0.25f)) / Fronds;
			const FVector Out = Horizontal(Yaw);
			const float Len = TierRadius * Rng.Range(0.85f, 1.1f);
			const float Droop = Rng.Range(0.15f, 0.32f);
			const float Width = Len * 0.5f + 30.f;
			const float Sway = 0.25f + 0.35f * t;
			AddPineFrond(Needles, Rng, FVector(0, 0, Z), Out, Len, Width, Droop, Inner, Outer, Sway, 0.f);
			if (bSnowy)
			{
				// Snow lies on top of the branch: a narrower, paler copy just above it. From below the green frond hides it.
				AddPineFrond(Needles, Rng, FVector(0, 0, Z) + Out * Len * 0.04f, Out, Len * 0.85f, Width * 0.72f, Droop, Snow * 0.9f, Snow, Sway, 6.f + Len * 0.015f);
			}
		}
	}
	if (bSnowy)
	{
		AddBlob(Needles, FVector(0, 0, H * 0.985f), FVector(14.f, 14.f, 22.f), 1, MakeColor(Snow, 0.4f));
	}

	FProcModel::FCapsule Trunk;
	Trunk.Center = FVector(0, 0, H * 0.35f);
	Trunk.Rotation = FRotator::ZeroRotator;
	Trunk.Radius = TrunkRadius * 1.1f;
	Trunk.Length = H * 0.65f;
	M.Capsules.Add(Trunk);
	return M;
}

namespace
{
/** Coconut palm, or (bDate) a straight date palm with a dense crown of stiff blue-green fronds and a skirt of dead ones. */
FProcModel PalmImpl(uint32 Seed, bool bDate)
{
	FProcModel M;
	M.Sections.SetNum(2);
	FSection& Bark = M.Sections[0];
	FSection& Fronds = M.Sections[1];
	FProcRandom Rng(Seed * 1597334677u + (bDate ? 991u : 3u));
	const float H = bDate ? Rng.Range(800.f, 1400.f) : Rng.Range(650.f, 1100.f);
	const FVector BendDir = Horizontal(Rng.Range(0.f, 2.f * PI));
	const float Bend = H * (bDate ? Rng.Range(0.f, 0.04f) : Rng.Range(0.08f, 0.24f));
	const FVector P0(0, 0, -50);
	const FVector P1(0, 0, H * 0.5f);
	const FVector Top = BendDir * Bend + Up * H;
	auto Curve = [&](float t) { return P0 * ((1 - t) * (1 - t)) + P1 * (2 * (1 - t) * t) + Top * (t * t); };

	// Ringed trunk
	{
		const int32 Rings = FMath::Max(12, int32(H / 22.f));
		const float R0 = bDate ? Rng.Range(26.f, 32.f) : Rng.Range(19.f, 25.f);
		const float R1 = R0 * (bDate ? 0.85f : 0.7f);
		const FLinearColor Light = Vary(bDate ? FLinearColor(0.20f, 0.15f, 0.09f) : FLinearColor(0.17f, 0.13f, 0.085f), Rng, 0.1f, 0.04f);
		const FLinearColor Dark = Light * (bDate ? 0.5f : 0.65f);
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		for (int32 i = 0; i <= Rings; ++i)
		{
			const float t = float(i) / Rings;
			P.Add(Curve(t));
			float Rad = FMath::Lerp(R0, R1, t) * (i % 2 == 0 ? 1.07f : 0.97f);
			if (i < 3)
			{
				Rad *= (i == 0 ? 1.7f : (i == 1 ? 1.3f : 1.1f));
			}
			R.Add(Rad);
			C.Add(MakeColor(i % 2 == 0 ? Light : Dark, t * t * 0.35f));
		}
		AddTube(Bark, P, R, C, 10);
		const FVector Mid = Curve(0.5f);
		FProcModel::FCapsule Lower;
		Lower.Center = CapsuleAlong(FVector(0, 0, 0), Mid, Lower.Rotation, Lower.Length);
		Lower.Radius = R0;
		M.Capsules.Add(Lower);
		FProcModel::FCapsule Upper;
		Upper.Center = CapsuleAlong(Mid, Top, Upper.Rotation, Upper.Length);
		Upper.Radius = R1;
		M.Capsules.Add(Upper);
	}

	// Crown knob and coconuts
	AddBlob(Bark, Top + Up * 8.f, FVector(26.f, 26.f, 30.f), 2, MakeColor(FLinearColor(0.12f, 0.12f, 0.05f), 0.35f));
	if (bDate)
	{
		// Bunches of dates hanging under the crown.
		const int32 Bunches = Rng.RangeInt(2, 4);
		for (int32 b = 0; b < Bunches; ++b)
		{
			const FVector Hang = Top + Horizontal(Rng.Range(0.f, 2.f * PI)) * Rng.Range(25.f, 40.f) - Up * Rng.Range(30.f, 50.f);
			for (int32 n = 0; n < 14; ++n)
			{
				const float Rad = Rng.Range(3.f, 4.5f);
				AddBlob(Bark, Hang + RandomUnit(Rng) * FVector(14.f, 14.f, 22.f), FVector(Rad, Rad, Rad * 1.5f), 0, MakeColor(Vary(FLinearColor(0.55f, 0.24f, 0.05f), Rng, 0.2f, 0.1f), 0.35f));
			}
		}
	}
	else
	{
		const int32 Nuts = Rng.RangeInt(3, 6);
		for (int32 n = 0; n < Nuts; ++n)
		{
			const FVector Off = Horizontal(Rng.Range(0.f, 2.f * PI)) * Rng.Range(18.f, 26.f) - Up * Rng.Range(14.f, 30.f);
			const float Rad = Rng.Range(10.f, 13.f);
			AddBlob(Bark, Top + Off, FVector(Rad, Rad, Rad * 1.1f), 1, MakeColor(Vary(FLinearColor(0.13f, 0.12f, 0.03f), Rng, 0.2f, 0.1f), 0.35f));
		}
	}

	// Fronds: an arching rib with drooping leaflets in a V on either side.
	const int32 Living = bDate ? Rng.RangeInt(20, 28) : Rng.RangeInt(8, 11);
	const int32 NumFronds = Living + (bDate ? Rng.RangeInt(6, 10) : 0);
	const float Yaw0 = Rng.Range(0.f, 2.f * PI);
	for (int32 f = 0; f < NumFronds; ++f)
	{
		const bool bSkirt = f >= Living; // date palms keep a skirt of dead fronds hanging down
		const float Yaw = Yaw0 + 2.f * PI * (f + Rng.Range(-0.2f, 0.2f)) / (bSkirt ? NumFronds - Living : Living) + (bSkirt ? 0.3f : 0.f);
		const FVector HDir = Horizontal(Yaw);
		const float Elev = FMath::DegreesToRadians(bSkirt ? Rng.Range(-78.f, -55.f) : (bDate ? Rng.Range(15.f, 70.f) : Rng.Range(8.f, 50.f)));
		const float L = bDate ? Rng.Range(300.f, 420.f) : Rng.Range(330.f, 480.f);
		const float Droop = bSkirt ? 0.05f : (bDate ? Rng.Range(0.25f, 0.45f) : Rng.Range(0.55f, 0.85f));
		const bool bDead = bSkirt || Rng.Unit() < (bDate ? 0.04f : 0.12f);
		const FLinearColor Live = bDate ? FLinearColor(0.065f, 0.10f, 0.06f) : FLinearColor(0.075f, 0.14f, 0.025f);
		const FLinearColor Base = bDead ? FLinearColor(0.15f, 0.10f, 0.045f) : Vary(Live, Rng, 0.15f, 0.08f);
		const FLinearColor TipCol = bDead ? FLinearColor(0.2f, 0.14f, 0.06f) : LerpColor(Base, bDate ? FLinearColor(0.12f, 0.14f, 0.08f) : FLinearColor(0.17f, 0.18f, 0.04f), 0.6f);
		auto Rib = [&](float s) { return Top + HDir * (L * s * FMath::Cos(Elev)) + Up * (L * s * FMath::Sin(Elev) - Droop * L * s * s); };

		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		const int32 Stations = 12;
		for (int32 k = 0; k <= Stations; ++k)
		{
			const float s = float(k) / Stations;
			P.Add(Rib(s));
			R.Add(FMath::Lerp(3.5f, 0.8f, s));
			C.Add(MakeColor(LerpColor(Base * 0.8f, TipCol, s), 0.35f + 0.65f * s));
		}
		AddTube(Fronds, P, R, C, 4);

		const float LeafMax = bDate ? Rng.Range(55.f, 80.f) : Rng.Range(80.f, 115.f);
		const int32 Leaflets = bDate ? 32 : 26;
		for (int32 k = 0; k < Leaflets; ++k)
		{
			const float s = FMath::Lerp(0.1f, 0.97f, float(k) / (Leaflets - 1));
			const FVector Q = Rib(s);
			const FVector T = (Rib(FMath::Min(s + 0.02f, 1.f)) - Rib(FMath::Max(s - 0.02f, 0.f))).GetSafeNormal();
			const FVector Side = FVector::CrossProduct(T, Up).GetSafeNormal();
			const float Len = LeafMax * FMath::Pow(FMath::Sin(PI * (0.08f + 0.92f * s)), 0.7f) + 12.f;
			const float W = bDate ? Rng.Range(4.f, 6.f) : Rng.Range(7.f, 10.f);
			for (int32 Sign = -1; Sign <= 1; Sign += 2)
			{
				const FVector Dir = (Side * Sign + T * 0.45f - Up * Rng.Range(0.35f, 0.7f)).GetSafeNormal();
				const FVector TipP = Q + Dir * Len - Up * Len * 0.12f;
				const FVector FaceUp = FVector::CrossProduct(T, Dir).GetSafeNormal() * (FVector::CrossProduct(T, Dir).Z >= 0 ? 1.f : -1.f);
				const FVector Shade = (FaceUp * 0.6f + Up * 0.5f).GetSafeNormal();
				const float Sway = 0.4f + 0.6f * s;
				const FColor BaseC = MakeColor(LerpColor(Base, TipCol, s * 0.5f), Sway);
				const FColor TipC = MakeColor(LerpColor(Base, TipCol, 0.4f + s * 0.6f), FMath::Min(1.f, Sway + 0.1f));
				const int32 B0 = Fronds.AddVertex(Q - T * W * 0.5f, Shade, FVector2D(0, 0), BaseC);
				const int32 B1 = Fronds.AddVertex(Q + T * W * 0.5f, Shade, FVector2D(1, 0), BaseC);
				const int32 M0 = Fronds.AddVertex(Q + Dir * Len * 0.5f - T * W * 0.45f, Shade, FVector2D(0, 0.5), BaseC);
				const int32 M1 = Fronds.AddVertex(Q + Dir * Len * 0.5f + T * W * 0.45f, Shade, FVector2D(1, 0.5), BaseC);
				const int32 Tp = Fronds.AddVertex(TipP, Shade, FVector2D(0.5, 1), TipC);
				AddTriBoth(Fronds, B0, B1, M1);
				AddTriBoth(Fronds, B0, M1, M0);
				AddTriBoth(Fronds, M0, M1, Tp);
			}
		}
	}
	return M;
}
} // namespace

FProcModel ProcPlants::PalmTree(uint32 Seed)
{
	return PalmImpl(Seed, false);
}

// =========================================================================================================
// Undergrowth
// =========================================================================================================

FProcModel ProcPlants::Bush(uint32 Seed)
{
	// Three kinds of bush: round-tipped, oval and toothed leaves.
	static const ELeafShape BushLeaves[] = { ELeafShape::Obovate, ELeafShape::Oval, ELeafShape::Serrated };
	FLeafShapeScope LeafShape(BushLeaves[Seed % 3u]);
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 3266489917u + 11u);
	const float Size = Rng.Range(70.f, 150.f);
	const float H = Size * Rng.Range(0.75f, 1.1f);
	static const FLinearColor Tones[] = {
		FLinearColor(0.055f, 0.12f, 0.025f), FLinearColor(0.04f, 0.085f, 0.03f), FLinearColor(0.09f, 0.13f, 0.03f) };
	const FLinearColor LeafCol = Vary(Tones[Rng.RangeInt(0, 2)], Rng, 0.12f, 0.08f);
	const FLinearColor StemCol(0.07f, 0.05f, 0.03f);
	const FVector ShadeCenter(0, 0, H * 0.3f);

	const int32 Blobs = Rng.RangeInt(3, 6);
	for (int32 b = 0; b < Blobs; ++b)
	{
		const FVector Center = RandomDisk(Rng, Size * 0.45f) + Up * H * Rng.Range(0.35f, 0.65f);
		const float Radius = Size * Rng.Range(0.42f, 0.6f);
		// A stem from the ground up into the blob.
		TArray<FVector> P = { RandomDisk(Rng, 8.f) - Up * 10.f, FMath::Lerp(FVector(0, 0, 0), Center, 0.5f) + RandomDisk(Rng, 6.f), Center };
		TArray<float> R = { 2.5f, 1.8f, 1.0f };
		TArray<FColor> C = { MakeColor(StemCol, 0.f), MakeColor(StemCol, 0.2f), MakeColor(StemCol, 0.35f) };
		AddTube(S, P, R, C, 4);
		const int32 Count = FMath::Clamp(int32(70.f * FMath::Square(Radius / 70.f)), 30, 110);
		AddLeafCluster(S, Rng, Center, Radius, Count, Rng.Range(22.f, 32.f), LeafCol, ShadeCenter, Size * 0.8f, 0.45f, 4.f);
	}
	return M;
}

FProcModel ProcPlants::GrassClump(uint32 Seed, int32 Style)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 2246822519u + 5u + uint32(Style) * 131u);
	// 0 meadow, 1 tall with seed heads, 2 dry straw, 3 short alpine turf.
	const float Radius = Style == 3 ? Rng.Range(16.f, 26.f) : Rng.Range(25.f, 42.f);
	const int32 Blades = Style == 1 ? Rng.RangeInt(14, 22) : (Style == 3 ? Rng.RangeInt(30, 44) : Rng.RangeInt(22, 36));
	const float HMin = Style == 1 ? 55.f : (Style == 2 ? 30.f : (Style == 3 ? 9.f : 28.f));
	const float HMax = Style == 1 ? 110.f : (Style == 2 ? 62.f : (Style == 3 ? 24.f : 70.f));
	FLinearColor BaseCol(0.035f, 0.07f, 0.018f), TipCol(0.13f, 0.20f, 0.05f);
	if (Style == 1)
	{
		BaseCol = FLinearColor(0.04f, 0.075f, 0.02f);
		TipCol = FLinearColor(0.16f, 0.19f, 0.06f);
	}
	else if (Style == 2)
	{
		BaseCol = FLinearColor(0.09f, 0.08f, 0.03f);
		TipCol = FLinearColor(0.30f, 0.25f, 0.11f);
	}
	else if (Style == 3)
	{
		BaseCol = FLinearColor(0.045f, 0.06f, 0.02f);
		TipCol = FLinearColor(0.15f, 0.16f, 0.07f);
	}
	for (int32 i = 0; i < Blades; ++i)
	{
		FBlade B;
		const FVector Pos = RandomDisk(Rng, Radius);
		B.Base = Pos - Up * 3.f;
		const float Dist = Pos.Size() / Radius;
		B.Height = Rng.Range(HMin, HMax) * (1.f - 0.35f * Dist);
		B.Width = Style == 3 ? Rng.Range(1.6f, 2.6f) : Rng.Range(2.5f, 4.5f);
		B.Lean = (Pos.GetSafeNormal2D() * 0.8f + Horizontal(Rng.Range(0.f, 2.f * PI)) * 0.6f).GetSafeNormal2D();
		if (B.Lean.IsNearlyZero())
		{
			B.Lean = FVector(1, 0, 0);
		}
		B.Side = FVector::CrossProduct(Up, B.Lean).GetSafeNormal();
		B.Side = RotateAround(B.Side, Up, Rng.Range(-0.5f, 0.5f));
		B.Curve = Style == 2 ? Rng.Range(0.3f, 0.75f) : Rng.Range(0.15f, 0.55f);
		B.Twist = Rng.Range(-0.6f, 0.6f);
		B.Segments = Style == 3 ? 3 : 4;
		B.BaseColor = Vary(BaseCol, Rng, 0.15f, 0.08f);
		B.TipColor = Vary(TipCol, Rng, 0.15f, 0.1f);
		B.SwayTip = 1.f;
		AddBlade(S, B);
	}
	if (Style == 1 || Style == 2)
	{
		// Seed heads on thin stalks.
		const int32 Heads = Style == 1 ? Rng.RangeInt(5, 10) : Rng.RangeInt(2, 5);
		const FLinearColor Straw = Style == 1 ? FLinearColor(0.24f, 0.22f, 0.11f) : FLinearColor(0.33f, 0.28f, 0.14f);
		for (int32 h = 0; h < Heads; ++h)
		{
			FBlade B;
			B.Base = RandomDisk(Rng, Radius * 0.6f) - Up * 2.f;
			B.Lean = Horizontal(Rng.Range(0.f, 2.f * PI));
			B.Side = FVector::CrossProduct(Up, B.Lean).GetSafeNormal();
			B.Height = HMax * Rng.Range(1.0f, 1.3f);
			B.Width = 0.6f;
			B.Taper = 0.f;
			B.Curve = Rng.Range(0.1f, 0.3f);
			B.Segments = 3;
			B.BaseColor = BaseCol;
			B.TipColor = Straw;
			AddBlade(S, B);
			const FVector Head = B.Base + Up * B.Height * (1.f - 0.35f * B.Curve) + B.Lean * B.Height * B.Curve;
			const FVector Along = (Up + B.Lean * 0.4f).GetSafeNormal();
			const float Len = Rng.Range(9.f, 14.f);
			AddLeaf(S, Head - Along * 2.f, Along, AnyPerpendicular(Along), Len, 2.2f, Up, MakeColor(Straw * 0.9f, 1.f), MakeColor(Straw * 1.15f, 1.f));
			AddLeaf(S, Head - Along * 2.f, Along, RotateAround(AnyPerpendicular(Along), Along, 1.57f), Len, 2.2f, Up, MakeColor(Straw * 0.9f, 1.f), MakeColor(Straw * 1.15f, 1.f));
		}
	}
	return M;
}

FProcModel ProcPlants::FlowerClump(uint32 Seed, int32 Palette)
{
	FLeafShapeScope LeafShape(ELeafShape::Petal);
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 3323198485u + 17u + Palette * 101u);
	static const FLinearColor Petals[] = {
		FLinearColor(0.85f, 0.85f, 0.80f), FLinearColor(0.70f, 0.04f, 0.02f), FLinearColor(0.32f, 0.10f, 0.65f), FLinearColor(0.92f, 0.70f, 0.04f) };
	static const FLinearColor Centers[] = {
		FLinearColor(0.85f, 0.55f, 0.03f), FLinearColor(0.03f, 0.02f, 0.02f), FLinearColor(0.85f, 0.75f, 0.15f), FLinearColor(0.35f, 0.15f, 0.02f) };
	const FLinearColor PetalCol = Petals[Palette & 3];
	const FLinearColor CenterCol = Centers[Palette & 3];
	const FLinearColor Stem(0.04f, 0.08f, 0.02f);

	// A few leaves at the base.
	const int32 Leaves = Rng.RangeInt(5, 9);
	for (int32 i = 0; i < Leaves; ++i)
	{
		FBlade B;
		B.Base = RandomDisk(Rng, 12.f) - Up * 2.f;
		B.Lean = Horizontal(Rng.Range(0.f, 2.f * PI));
		B.Side = FVector::CrossProduct(Up, B.Lean).GetSafeNormal();
		B.Height = Rng.Range(12.f, 22.f);
		B.Width = Rng.Range(3.f, 5.f);
		B.Curve = Rng.Range(0.4f, 0.8f);
		B.BaseColor = Stem;
		B.TipColor = Stem * 1.6f;
		AddBlade(S, B);
	}

	const int32 Stems = Rng.RangeInt(5, 11);
	for (int32 i = 0; i < Stems; ++i)
	{
		FBlade B;
		B.Base = RandomDisk(Rng, 18.f) - Up * 2.f;
		B.Lean = Horizontal(Rng.Range(0.f, 2.f * PI));
		B.Side = FVector::CrossProduct(Up, B.Lean).GetSafeNormal();
		B.Height = Rng.Range(25.f, 50.f);
		B.Width = 0.8f;
		B.Taper = 0.f;
		B.Curve = Rng.Range(0.05f, 0.25f);
		B.Segments = 3;
		B.BaseColor = Stem;
		B.TipColor = Stem * 1.3f;
		AddBlade(S, B);

		// The head sits on the stem's tip (same path formula as AddBlade at s = 1), facing up and out.
		const FVector Head = B.Base + Up * B.Height * (1.f - 0.35f * B.Curve) + B.Lean * B.Height * B.Curve;
		const FVector Facing = (Up + B.Lean * 0.5f + RandomUnit(Rng) * 0.2f).GetSafeNormal();
		const FVector A1 = AnyPerpendicular(Facing);
		const int32 NumPetals = Rng.RangeInt(5, 8);
		const float PetalLen = Rng.Range(3.5f, 5.5f);
		const FLinearColor ThisPetal = Vary(PetalCol, Rng, 0.1f, 0.05f);
		for (int32 p = 0; p < NumPetals; ++p)
		{
			const FVector Radial = RotateAround(A1, Facing, 2.f * PI * p / NumPetals);
			const FVector Along = (Radial + Facing * 0.35f).GetSafeNormal();
			const FVector Face = (Facing - Along * FVector::DotProduct(Facing, Along)).GetSafeNormal();
			AddLeaf(S, Head, Along, Face, PetalLen, PetalLen * 0.55f, Facing, MakeColor(ThisPetal * 0.85f, 1.f), MakeColor(ThisPetal, 1.f));
		}
		AddBlob(S, Head + Facing * 0.6f, FVector(1.3f, 1.3f, 0.8f), 1, MakeColor(CenterCol, 1.f));
	}
	return M;
}

// =========================================================================================================
// Underwater
// =========================================================================================================

FProcModel ProcPlants::Kelp(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 668265263u + 23u);
	const float H = Rng.Range(450.f, 850.f);
	const FLinearColor StemCol(0.12f, 0.08f, 0.02f);
	const FLinearColor BladeBase = Vary(FLinearColor(0.17f, 0.11f, 0.025f), Rng, 0.1f, 0.06f);
	const FLinearColor BladeTip = Vary(FLinearColor(0.28f, 0.20f, 0.05f), Rng, 0.1f, 0.06f);

	AddBlob(S, FVector(0, 0, -4), FVector(14.f, 14.f, 9.f), 1, MakeColor(StemCol * 0.7f, 0.f));

	const int32 Stipes = Rng.RangeInt(2, 4);
	for (int32 st = 0; st < Stipes; ++st)
	{
		const FVector Base = RandomDisk(Rng, 6.f);
		const float Len = H * Rng.Range(0.75f, 1.05f);
		const float Phase = Rng.Range(0.f, 2.f * PI);
		const float Freq = Rng.Range(1.f, 2.2f);
		const FVector Drift = Horizontal(Rng.Range(0.f, 2.f * PI)) * Rng.Range(20.f, 60.f);
		auto Path = [&](float s)
		{
			return Base + Up * Len * s + Drift * s * s + FVector(FMath::Sin(s * PI * Freq + Phase), FMath::Cos(s * PI * Freq * 0.8f + Phase), 0.f) * 25.f * s;
		};
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		const int32 Points = 12;
		for (int32 k = 0; k <= Points; ++k)
		{
			const float s = float(k) / Points;
			P.Add(Path(s));
			R.Add(FMath::Lerp(1.8f, 1.0f, s));
			C.Add(MakeColor(StemCol, s));
		}
		AddTube(S, P, R, C, 4);

		// Blades alternate up the stipe, each hanging from a little gas bladder that holds it up.
		const float Spacing = Rng.Range(28.f, 38.f);
		int32 Index = 0;
		for (float Z = Len * 0.12f; Z < Len * 0.97f; Z += Spacing, ++Index)
		{
			const float s = Z / Len;
			const FVector Q = Path(s);
			const float Yaw = Index * 2.4f + Rng.Range(-0.4f, 0.4f);
			FBlade B;
			B.Base = Q;
			B.Lean = Horizontal(Yaw);
			B.Side = FVector::CrossProduct(Up, B.Lean).GetSafeNormal();
			B.Height = Rng.Range(55.f, 95.f);
			B.Width = Rng.Range(9.f, 14.f);
			B.Curve = Rng.Range(0.35f, 0.7f);
			B.Taper = 0.85f;
			B.Ruffle = 1.6f;
			B.Segments = 6;
			B.Twist = Rng.Range(-0.8f, 0.8f);
			B.BaseColor = BladeBase;
			B.TipColor = BladeTip;
			B.SwayBase = s;
			B.SwayTip = FMath::Min(1.f, s + 0.1f);
			B.UpNormal = 0.45f;
			AddBlade(S, B);
			AddBlob(S, Q + B.Lean * 3.f, FVector(2.6f, 2.6f, 3.4f), 0, MakeColor(BladeBase * 1.2f, s));
		}
		// A canopy of longer blades spreading at the top.
		const FVector TopP = Path(1.f);
		const int32 Canopy = Rng.RangeInt(4, 6);
		for (int32 c = 0; c < Canopy; ++c)
		{
			FBlade B;
			B.Base = TopP;
			B.Lean = Horizontal(c * 2.f * PI / Canopy + Rng.Range(-0.3f, 0.3f));
			B.Side = FVector::CrossProduct(Up, B.Lean).GetSafeNormal();
			B.Height = Rng.Range(60.f, 100.f);
			B.Width = Rng.Range(11.f, 16.f);
			B.Curve = Rng.Range(0.8f, 1.2f);
			B.Taper = 0.8f;
			B.Ruffle = 2.f;
			B.Segments = 6;
			B.BaseColor = BladeBase;
			B.TipColor = BladeTip;
			B.SwayBase = 1.f;
			B.SwayTip = 1.f;
			B.UpNormal = 0.5f;
			AddBlade(S, B);
		}
	}
	return M;
}

FProcModel ProcPlants::Seagrass(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 374761393u + 29u);
	const int32 Blades = Rng.RangeInt(14, 26);
	const float Radius = Rng.Range(18.f, 30.f);
	for (int32 i = 0; i < Blades; ++i)
	{
		FBlade B;
		B.Base = RandomDisk(Rng, Radius) - Up * 2.f;
		B.Lean = Horizontal(Rng.Range(0.f, 2.f * PI));
		B.Side = FVector::CrossProduct(Up, B.Lean).GetSafeNormal();
		B.Height = Rng.Range(40.f, 100.f);
		B.Width = Rng.Range(1.1f, 1.7f);
		B.Curve = Rng.Range(0.2f, 0.5f);
		B.Taper = 0.f;
		B.Twist = Rng.Range(-1.f, 1.f);
		B.Segments = 6;
		B.BaseColor = Vary(FLinearColor(0.035f, 0.09f, 0.03f), Rng, 0.15f, 0.08f);
		B.TipColor = Vary(FLinearColor(0.09f, 0.15f, 0.04f), Rng, 0.15f, 0.1f);
		B.UpNormal = 0.55f;
		AddBlade(S, B);
	}
	return M;
}

FProcModel ProcPlants::BranchCoral(uint32 Seed, int32 Palette)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 2166136261u + 31u + Palette * 7u);
	const FLinearColor Base = Vary(CoralColor(Palette), Rng, 0.12f, 0.08f) * 0.75f;
	const FLinearColor Tip = (Base * 1.5f + FLinearColor(0.08f, 0.08f, 0.08f)).GetClamped();
	AddBlob(S, FVector(0, 0, -2), FVector(11.f, 11.f, 6.f), 2, MakeColor(Base * 0.8f, 0.f));
	const int32 Primaries = Rng.RangeInt(3, 6);
	for (int32 i = 0; i < Primaries; ++i)
	{
		const FVector Dir = (Horizontal(2.f * PI * i / Primaries + Rng.Range(-0.3f, 0.3f)) * Rng.Range(0.35f, 0.8f) + Up).GetSafeNormal();
		AddCoralBranch(S, Rng, RandomDisk(Rng, 4.f), Dir, Rng.Range(20.f, 28.f), Rng.Range(3.2f, 4.2f), 0, 3, Base, Tip);
	}
	return M;
}

FProcModel ProcPlants::BrainCoral(uint32 Seed, int32 Palette)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 3735928559u + 37u + Palette * 13u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF));
	static const FLinearColor Tones[] = {
		FLinearColor(0.42f, 0.38f, 0.18f), FLinearColor(0.62f, 0.25f, 0.32f), FLinearColor(0.25f, 0.45f, 0.20f), FLinearColor(0.55f, 0.42f, 0.12f) };
	const FLinearColor Base = Vary(Tones[Palette & 3], Rng, 0.1f, 0.06f);
	const FLinearColor Groove = Base * 0.35f;
	const float R = Rng.Range(35.f, 65.f);
	const float Squash = Rng.Range(0.6f, 0.8f);
	const float Freq = Rng.Range(12.f, 16.f);

	const FIcoMesh Ico = MakeIcosphere(5);
	FRawMesh Raw;
	Raw.P.Reserve(Ico.V.Num());
	for (const FVector& V : Ico.V)
	{
		const float Lump = Noise.Fbm3(V.X * 1.3, V.Y * 1.3, V.Z * 1.3, 3) * 0.12f;
		const float N = Noise.Noise3(V.X * 2.1 + 10.0, V.Y * 2.1, V.Z * 2.1) + 0.5f * Noise.Noise3(V.X * 4.3, V.Y * 4.3 + 5.0, V.Z * 4.3);
		// Zero crossings of a sine of smooth noise are the meandering valleys of a brain coral.
		const float Ridge = FMath::SmoothStep(0.f, 0.55f, FMath::Abs(FMath::Sin(N * Freq)));
		FVector P = V * (R * (1.f + Lump) - (1.f - Ridge) * 2.5f);
		P.Z *= Squash;
		const float BottomZ = -0.12f * R;
		if (P.Z < BottomZ)
		{
			P.Z = BottomZ + (P.Z - BottomZ) * 0.15f;
		}
		const float Light = Rng.Range(0.95f, 1.05f);
		Raw.Add(P, MakeColor(LerpColor(Groove, Base, Ridge) * Light, 0.f));
	}
	Raw.T = Ico.T;
	Raw.Emit(S);
	return M;
}

FProcModel ProcPlants::TableCoral(uint32 Seed, int32 Palette)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 2654435769u + 41u + Palette * 17u);
	const FLinearColor Base = Vary(CoralColor(Palette + 1), Rng, 0.12f, 0.08f) * 0.8f;
	const float StalkH = Rng.Range(20.f, 40.f);
	{
		TArray<FVector> P = { FVector(0, 0, -10), FVector(0, 0, StalkH * 0.5f), FVector(0, 0, StalkH + 4.f) };
		TArray<float> R = { 8.f, 6.f, 5.f };
		const FColor C0 = MakeColor(Base * 0.6f, 0.f);
		TArray<FColor> C = { C0, C0, C0 };
		AddTube(S, P, R, C, 8);
	}
	const int32 Plates = Rng.RangeInt(1, 3);
	for (int32 pl = 0; pl < Plates; ++pl)
	{
		const FVector Center = RandomDisk(Rng, pl == 0 ? 0.f : 18.f) + Up * (StalkH + pl * Rng.Range(8.f, 14.f));
		const float Rp = Rng.Range(45.f, 85.f) * (1.f - 0.25f * pl);
		const float Bowl = Rng.Range(6.f, 16.f);
		const float Phase = Rng.Range(0.f, 2.f * PI);
		const int32 Rings = 7;
		const int32 Sectors = 44;
		FRawMesh Raw;
		// Edge radius per sector, a lumpy outline.
		TArray<float> Edge;
		for (int32 a = 0; a < Sectors; ++a)
		{
			const float Ang = 2.f * PI * a / Sectors;
			Edge.Add(1.f + 0.12f * FMath::Sin(Ang * 3.f + Phase) + 0.07f * FMath::Sin(Ang * 7.f + Phase * 2.f) + Rng.Range(-0.03f, 0.03f));
		}
		auto Surface = [&](int32 Ring, int32 Sector, float Offset)
		{
			const float r = float(Ring) / Rings;
			const float Ang = 2.f * PI * Sector / Sectors;
			const float Rad = Rp * r * Edge[Sector % Sectors];
			const float Z = Bowl * r * r + 2.f * FMath::Sin(Ang * 3.f + Phase) * r + Offset * (1.f - 0.5f * r);
			return Center + FVector(FMath::Cos(Ang) * Rad, FMath::Sin(Ang) * Rad, Z);
		};
		const FLinearColor TopCol = Base;
		const FLinearColor BottomCol = Base * 0.45f;
		const FLinearColor RimCol = (Base * 1.5f + FLinearColor(0.1f, 0.1f, 0.1f)).GetClamped();
		// Grid: [surface][ring][sector], ring 0 is a single centre vertex.
		auto BuildSurface = [&](float Offset, bool bTop)
		{
			TArray<int32> Ids;
			Ids.Add(Raw.Add(Surface(0, 0, Offset), MakeColor(bTop ? TopCol : BottomCol, 0.f)));
			for (int32 ring = 1; ring <= Rings; ++ring)
			{
				for (int32 a = 0; a < Sectors; ++a)
				{
					const float r = float(ring) / Rings;
					const FLinearColor Col = bTop ? LerpColor(TopCol, RimCol, FMath::Pow(r, 4.f)) : BottomCol;
					Ids.Add(Raw.Add(Surface(ring, a, Offset), MakeColor(Col * Rng.Range(0.92f, 1.08f), 0.f)));
				}
			}
			auto Id = [&](int32 ring, int32 a) { return ring == 0 ? Ids[0] : Ids[1 + (ring - 1) * Sectors + (a % Sectors)]; };
			const FVector Dir = bTop ? Up : -Up;
			for (int32 a = 0; a < Sectors; ++a)
			{
				Raw.Tri(Id(0, 0), Id(1, a), Id(1, a + 1), Dir);
			}
			for (int32 ring = 1; ring < Rings; ++ring)
			{
				for (int32 a = 0; a < Sectors; ++a)
				{
					Raw.Tri(Id(ring, a), Id(ring + 1, a), Id(ring + 1, a + 1), Dir);
					Raw.Tri(Id(ring, a), Id(ring + 1, a + 1), Id(ring, a + 1), Dir);
				}
			}
			TArray<int32> Outer;
			for (int32 a = 0; a < Sectors; ++a)
			{
				Outer.Add(Id(Rings, a));
			}
			return Outer;
		};
		const TArray<int32> TopRim = BuildSurface(0.f, true);
		const TArray<int32> BottomRim = BuildSurface(-3.5f, false);
		for (int32 a = 0; a < Sectors; ++a)
		{
			const int32 b = (a + 1) % Sectors;
			const FVector Out = (Raw.P[TopRim[a]] - Center).GetSafeNormal2D();
			Raw.Tri(TopRim[a], BottomRim[a], BottomRim[b], Out);
			Raw.Tri(TopRim[a], BottomRim[b], TopRim[b], Out);
		}
		Raw.Emit(S);
	}
	return M;
}

FProcModel ProcPlants::GlowPlant(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 1103515245u + 12345u);
	static const FLinearColor Glows[] = {
		FLinearColor(0.05f, 0.75f, 1.0f), FLinearColor(0.2f, 1.0f, 0.35f), FLinearColor(0.55f, 0.25f, 1.0f), FLinearColor(1.0f, 0.25f, 0.6f) };
	const FLinearColor Glow = Glows[Rng.RangeInt(0, 3)];
	const FLinearColor Stalk(0.025f, 0.05f, 0.06f);

	const int32 Leaves = Rng.RangeInt(3, 6);
	for (int32 i = 0; i < Leaves; ++i)
	{
		FBlade B;
		B.Base = RandomDisk(Rng, 6.f) - Up * 2.f;
		B.Lean = Horizontal(Rng.Range(0.f, 2.f * PI));
		B.Side = FVector::CrossProduct(Up, B.Lean).GetSafeNormal();
		B.Height = Rng.Range(10.f, 18.f);
		B.Width = Rng.Range(4.f, 6.f);
		B.Curve = Rng.Range(0.6f, 1.f);
		B.BaseColor = Stalk;
		B.TipColor = Stalk * 1.5f;
		B.SwayTip = 0.f;
		AddBlade(S, B);
	}
	const int32 Stalks = Rng.RangeInt(4, 8);
	for (int32 i = 0; i < Stalks; ++i)
	{
		const FVector Base = RandomDisk(Rng, 12.f) - Up * 2.f;
		const float H = Rng.Range(20.f, 55.f);
		const FVector Lean = Base.GetSafeNormal2D() * Rng.Range(4.f, 14.f) + RandomDisk(Rng, 5.f);
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		for (int32 k = 0; k <= 5; ++k)
		{
			const float s = k / 5.f;
			P.Add(Base + Up * H * s + Lean * s * s);
			R.Add(FMath::Lerp(1.1f, 0.6f, s));
			C.Add(MakeColor(LerpColor(Stalk, Glow * 0.4f, s * s), s * s * 0.25f));
		}
		AddTube(S, P, R, C, 5);
		const float BulbR = Rng.Range(3.5f, 6.5f);
		AddBlob(S, P.Last() + Up * BulbR * 0.8f, FVector(BulbR, BulbR, BulbR * 1.3f), 2, MakeColor(Glow, 1.f));
	}
	const int32 Beads = Rng.RangeInt(3, 7);
	for (int32 i = 0; i < Beads; ++i)
	{
		AddBlob(S, RandomDisk(Rng, 22.f) + Up * 0.5f, FVector(Rng.Range(1.f, 2.f)), 1, MakeColor(Glow, 0.8f));
	}
	return M;
}

FProcModel ProcPlants::Rock(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 2971215073u + 43u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + 77);
	const FVector Scale = FVector(Rng.Range(0.9f, 1.2f), Rng.Range(0.7f, 1.0f), Rng.Range(0.5f, 0.8f)) * 100.0;
	struct FCut { FVector N; float D; };
	TArray<FCut> Cuts;
	const int32 NumCuts = Rng.RangeInt(5, 9);
	for (int32 i = 0; i < NumCuts; ++i)
	{
		FVector N = RandomUnit(Rng);
		N.Z *= 0.6f; // mostly steep faces, a few tilted ones
		Cuts.Add({ N.GetSafeNormal(), Rng.Range(0.55f, 0.85f) });
	}
	const FLinearColor Base = Vary(FLinearColor(0.20f, 0.19f, 0.175f), Rng, 0.15f, 0.04f);

	const FIcoMesh Ico = MakeIcosphere(4);
	FRawMesh Raw;
	for (const FVector& V : Ico.V)
	{
		FVector P = V * (1.f + Noise.Fbm3(V.X * 1.6, V.Y * 1.6, V.Z * 1.6, 4) * 0.2f);
		float Cut = 0.f;
		for (const FCut& C : Cuts)
		{
			const float Dist = FVector::DotProduct(P, C.N);
			if (Dist > C.D)
			{
				P -= C.N * (Dist - C.D) * 0.93f;
				Cut = FMath::Max(Cut, Dist - C.D);
			}
		}
		P += V * Noise.Fbm3(V.X * 7.0, V.Y * 7.0, V.Z * 7.0, 3) * 0.025f;
		FVector Pos = P * Scale;
		const float Bottom = -0.3f * Scale.Z;
		if (Pos.Z < Bottom)
		{
			Pos.Z = Bottom + (Pos.Z - Bottom) * 0.25f;
		}
		Pos.Z += Scale.Z * 0.2f;
		// Fresh fractured faces are a bit lighter than the weathered, rounded parts.
		const float Tone = 0.8f + 0.35f * FMath::Clamp(Cut * 6.f, 0.f, 1.f) + 0.25f * Noise.Noise3(V.X * 3.0, V.Y * 3.0 + 9.0, V.Z * 3.0);
		Raw.Add(Pos, MakeColor(Base * Tone, 0.f));
	}
	Raw.T = Ico.T;
	Raw.Emit(S);

	TArray<FVector> Hull;
	for (int32 i = 0; i < Raw.P.Num(); i += 6)
	{
		Hull.Add(Raw.P[i]);
	}
	M.ConvexHulls.Add(MoveTemp(Hull));
	return M;
}

// =========================================================================================================
// Tree species
// =========================================================================================================

namespace
{
/** Like AddLeafCluster with a chosen vertical squash (flat acacia layers, tall cypress tufts) and leaf hang. */
void AddLeafClusterEx(FSection& S, FProcRandom& Rng, const FVector& Center, float Radius, int32 Count, float LeafLength,
	const FLinearColor& BaseColor, const FVector& ShadeCenter, float ShadeRadius, float Sway, float Squash, float HangDown = 0.35f)
{
	const FLinearColor Tint = Vary(BaseColor, Rng, 0.12f, 0.08f);
	for (int32 i = 0; i < Count; ++i)
	{
		const FVector Dir = RandomUnit(Rng);
		const float R = Radius * FMath::Sqrt(Rng.Range(0.1f, 1.f));
		const FVector P = Center + Dir * R * FVector(1.0, 1.0, Squash);
		const FVector FromShade = P - ShadeCenter;
		const FVector Shade = ((P - Center).GetSafeNormal() * 0.4 + FromShade.GetSafeNormal() * 0.6 + Up * 0.3).GetSafeNormal();
		const FVector Along = (RandomUnit(Rng) + Shade * 0.5 - Up * HangDown).GetSafeNormal();
		FVector Face = Shade - Along * FVector::DotProduct(Shade, Along);
		Face = Face.IsNearlyZero() ? AnyPerpendicular(Along) : Face.GetSafeNormal();
		Face = RotateAround(Face, Along, Rng.Range(-0.6f, 0.6f));
		const float Depth = FMath::Clamp(float(FromShade.Size() / FMath::Max(ShadeRadius, 1.f)), 0.f, 1.f);
		const float Light = FMath::Lerp(0.45f, 1.05f, Depth) * Rng.Range(0.85f, 1.15f);
		const FLinearColor Col = Tint * Light;
		const FLinearColor Tip = LerpColor(Col, FLinearColor(Col.R * 1.35f + 0.01f, Col.G * 1.25f, Col.B * 0.8f), 0.6f);
		const float Len = LeafLength * Rng.Range(0.75f, 1.25f);
		AddLeaf(S, P - Along * Len * 0.3f, Along, Face, Len, Len * Rng.Range(0.5f, 0.7f), Shade, MakeColor(Col, Sway), MakeColor(Tip, FMath::Min(1.f, Sway + 0.15f)));
	}
}

/** Shape of one kind of branching tree. Lengths and sizes are fractions of the tree's height. */
struct FTreeStyle
{
	float TrunkRadius = 0.022f;
	float TrunkLength = 0.72f;
	int32 MaxDepth = 3;
	int32 PrimaryMin = 4, PrimaryMax = 6;
	int32 ChildMin = 2, ChildMax = 3;
	float BranchStart = 0.5f, BranchEnd = 0.92f;
	float SpreadMin = 42.f, SpreadMax = 62.f;
	float SubSpreadMin = 28.f, SubSpreadMax = 50.f;
	float PrimaryLength = 0.48f;
	float ChildLength = 0.63f;
	float UpBias = 0.08f;   // keeps steering branches upwards (negative: they droop)
	float BranchUp = 0.2f;  // tilt of a new branch towards the sky
	float Wander = 0.2f;
	float TrunkWander = 0.06f;
	float TipTaper = 0.25f;
	bool bLeaves = true;
	bool bWeeping = false;
	int32 BarkPattern = 0;  // 0 rough, 1 birch, 2 smooth
	FLinearColor Bark = FLinearColor(0.10f, 0.08f, 0.06f);
	float LeafSize = 0.05f;
	int32 LeavesPerCluster = 30;
	float ClusterRadius = 0.085f;
	float ClusterSquash = 0.8f;
	float CrownZ = 0.66f;
	float CrownR = 0.36f;
	float BrokenTips = 0.f;
};

struct FStyledTree
{
	const FTreeStyle* St = nullptr;
	FSection* Bark = nullptr;
	FSection* Leaves = nullptr;
	FProcRandom* Rng = nullptr;
	float Height = 1000.f;
	FVector CrownCenter;
	float CrownRadius = 300.f;
	FLinearColor BarkColor;
	FLinearColor LeafColor;
};

FColor BarkRingColor(const FStyledTree& T, float Along, int32 Depth, float Sway)
{
	FProcRandom& Rng = *T.Rng;
	FLinearColor C = T.BarkColor * Rng.Range(0.88f, 1.12f);
	if (T.St->BarkPattern == 1)
	{
		// Birch: chalk white with dark bands, dark and furrowed at the foot, reddish twigs.
		C = Rng.Unit() < 0.26f ? FLinearColor(0.07f, 0.065f, 0.06f) : FLinearColor(0.70f, 0.68f, 0.63f) * Rng.Range(0.9f, 1.05f);
		if (Depth == 0 && Along < 0.14f)
		{
			C = LerpColor(FLinearColor(0.10f, 0.09f, 0.08f), C, Along / 0.14f);
		}
		if (Depth >= 2)
		{
			C = LerpColor(C, FLinearColor(0.20f, 0.13f, 0.10f), 0.7f);
		}
	}
	return MakeColor(C, Sway);
}

/** Hanging willow curtain: narrow leaves along a twig that falls from Start towards the ground. */
void AddWillowStrand(FSection& S, FProcRandom& Rng, const FVector& Start, float Length, const FLinearColor& Col)
{
	const FVector Drift = Horizontal(Rng.Range(0.f, 2.f * PI)) * Rng.Range(0.05f, 0.18f);
	const FVector Out = Horizontal(Rng.Range(0.f, 2.f * PI));
	const int32 N = FMath::Max(6, int32(Length / 13.f));
	const FLinearColor Tint = Vary(Col, Rng, 0.1f, 0.06f);
	for (int32 k = 1; k <= N; ++k)
	{
		const float s = float(k) / N;
		const FVector P = Start + Out * Length * 0.12f * FMath::Sin(s * PI) + Drift * Length * s - Up * Length * s;
		const FVector Along = (-Up * 0.85f + RandomUnit(Rng) * 0.45f).GetSafeNormal();
		const FVector Face = AnyPerpendicular(Along);
		const FVector Shade = (Out * 0.6f + Up * 0.5f).GetSafeNormal();
		const float Len = Rng.Range(9.f, 14.f);
		const FLinearColor C = Tint * Rng.Range(0.8f, 1.15f) * FMath::Lerp(1.f, 0.8f, s);
		AddLeaf(S, P, Along, Face, Len, Len * 0.28f, Shade, MakeColor(C, 0.6f + 0.4f * s), MakeColor(C * 1.2f, 1.f));
	}
}

void GrowStyled(FStyledTree& T, const FVector& Start, const FVector& Direction, float Length, float Radius, int32 Depth)
{
	const FTreeStyle& St = *T.St;
	FProcRandom& Rng = *T.Rng;
	const int32 Segs = Depth == 0 ? (St.BarkPattern == 1 ? 14 : 8) : (Depth == 1 ? 5 : 3);
	TArray<FVector> P;
	TArray<float> R;
	TArray<FColor> C;
	FVector Pos = Start;
	FVector D = Direction.GetSafeNormal();
	if (Depth == 0)
	{
		P.Add(Pos - Up * 60.f);
		R.Add(Radius * 1.75f);
		C.Add(BarkRingColor(T, 0.f, 0, 0.f));
		P.Add(Pos + Up * 25.f);
		R.Add(Radius * 1.3f);
		C.Add(BarkRingColor(T, 0.f, 0, 0.f));
		Pos += Up * 80.f;
	}
	for (int32 i = 0; i <= Segs; ++i)
	{
		const float t = float(i) / Segs;
		P.Add(Pos);
		R.Add(Radius * FMath::Lerp(1.f, Depth == St.MaxDepth ? St.TipTaper : 0.6f, t));
		const float Sway = FMath::Clamp(Depth * 0.14f + t * 0.12f, 0.f, 0.6f);
		C.Add(BarkRingColor(T, t, Depth, Sway));
		D = (D + RandomUnit(Rng) * (Depth == 0 ? St.TrunkWander : St.Wander) + Up * (Depth == 0 ? 0.04f : St.UpBias)).GetSafeNormal();
		Pos += D * Length / Segs;
	}
	AddTube(*T.Bark, P, R, C, Depth == 0 ? 10 : FMath::Max(4, 8 - Depth * 2));

	const int32 First = Depth == 0 ? 2 : 0;
	const int32 Last = P.Num() - 1;
	const FVector Tip = P[Last];
	if (Depth < St.MaxDepth)
	{
		const int32 NumChildren = Depth == 0 ? Rng.RangeInt(St.PrimaryMin, St.PrimaryMax) : Rng.RangeInt(St.ChildMin, St.ChildMax);
		const float Angle0 = Rng.Range(0.f, 2.f * PI);
		for (int32 k = 0; k < NumChildren; ++k)
		{
			const float t = Depth == 0 ? FMath::Lerp(St.BranchStart, St.BranchEnd, (k + Rng.Unit()) / NumChildren) : Rng.Range(0.35f, 0.95f);
			const float F = First + t * (Last - First);
			const int32 Seg = FMath::Min(int32(F), Last - 1);
			const FVector At = FMath::Lerp(P[Seg], P[Seg + 1], F - Seg);
			const FVector ParentDir = (P[Seg + 1] - P[Seg]).GetSafeNormal();
			const float Spread = FMath::DegreesToRadians(Depth == 0 ? Rng.Range(St.SpreadMin, St.SpreadMax) : Rng.Range(St.SubSpreadMin, St.SubSpreadMax));
			const FVector Axis = RotateAround(AnyPerpendicular(ParentDir), ParentDir, Angle0 + k * 2.39996f);
			const FVector ChildDir = (RotateAround(ParentDir, Axis, Spread) + Up * St.BranchUp).GetSafeNormal();
			float ChildLength = Depth == 0
				? Length * St.PrimaryLength * Rng.Range(0.85f, 1.15f) * (1.1f - 0.3f * t)
				: Length * St.ChildLength * Rng.Range(0.85f, 1.12f) * (1.15f - 0.35f * t);
			if (St.BrokenTips > 0.f && Rng.Unit() < St.BrokenTips)
			{
				ChildLength *= 0.4f; // snapped off
			}
			GrowStyled(T, At, ChildDir, ChildLength, R[Seg] * Rng.Range(0.5f, 0.66f), Depth + 1);
		}
	}
	if (!St.bLeaves)
	{
		return;
	}
	const float ClR = St.ClusterRadius * T.Height;
	const float LeafLen = St.LeafSize * T.Height;
	if (Depth >= 1)
	{
		const float Scale = Depth == St.MaxDepth ? 1.f : 1.25f;
		AddLeafClusterEx(*T.Leaves, Rng, Tip + D * ClR * 0.25f, ClR * Scale, int32(St.LeavesPerCluster * Scale), LeafLen, T.LeafColor, T.CrownCenter,
			T.CrownRadius, 0.55f, St.ClusterSquash);
		if (Depth == St.MaxDepth)
		{
			const FVector Mid = P[FMath::Max(1, Last / 2)];
			AddLeafClusterEx(*T.Leaves, Rng, Mid, ClR * 0.85f, St.LeavesPerCluster * 2 / 3, LeafLen, T.LeafColor, T.CrownCenter, T.CrownRadius, 0.5f,
				St.ClusterSquash);
		}
		if (St.bWeeping)
		{
			const int32 Strands = Depth == St.MaxDepth ? Rng.RangeInt(4, 6) : Rng.RangeInt(2, 3);
			for (int32 s = 0; s < Strands; ++s)
			{
				const FVector From = FMath::Lerp(P[Last / 2], Tip, Rng.Unit()) + RandomDisk(Rng, ClR * 0.5f);
				AddWillowStrand(*T.Leaves, Rng, From, FMath::Min(float(From.Z) - 40.f, T.Height * Rng.Range(0.25f, 0.55f)), T.LeafColor);
			}
		}
	}
	else if (Depth == 0)
	{
		AddLeafClusterEx(*T.Leaves, Rng, Tip + Up * ClR * 0.4f, ClR * 1.6f, St.LeavesPerCluster * 2, LeafLen, T.LeafColor, T.CrownCenter, T.CrownRadius,
			0.5f, St.ClusterSquash);
	}
}

FProcModel StyledTree(const FTreeStyle& St, uint32 Seed, float Hmin, float Hmax, TConstArrayView<FLinearColor> Tones)
{
	FProcModel M;
	M.Sections.SetNum(2);
	FProcRandom Rng(Seed * 747796405u + 2891336453u);
	FStyledTree T;
	T.St = &St;
	T.Bark = &M.Sections[0];
	T.Leaves = &M.Sections[1];
	T.Rng = &Rng;
	T.Height = Rng.Range(Hmin, Hmax);
	T.BarkColor = Vary(St.Bark, Rng, 0.15f, 0.05f);
	T.LeafColor = Tones.Num() > 0 ? Vary(Tones[Rng.RangeInt(0, Tones.Num() - 1)], Rng, 0.1f, 0.06f) : FLinearColor::Black;
	T.CrownCenter = FVector(0, 0, T.Height * St.CrownZ);
	T.CrownRadius = T.Height * St.CrownR;
	const float TrunkRadius = T.Height * St.TrunkRadius * Rng.Range(0.85f, 1.15f);
	const FVector Lean = FVector(Rng.Range(-1.f, 1.f), Rng.Range(-1.f, 1.f), 0.0) * 0.08;
	GrowStyled(T, FVector::ZeroVector, (Up + Lean).GetSafeNormal(), T.Height * St.TrunkLength, TrunkRadius, 0);

	FProcModel::FCapsule Trunk;
	Trunk.Center = FVector(0, 0, T.Height * St.TrunkLength * 0.35f);
	Trunk.Rotation = FRotator::ZeroRotator;
	Trunk.Radius = TrunkRadius * 1.1f;
	Trunk.Length = T.Height * St.TrunkLength * 0.6f;
	M.Capsules.Add(Trunk);
	return M;
}

/** Poplar (light green, tall) or cypress (dark green flame): leaf clusters packed into a narrow column. */
FProcModel ColumnTree(uint32 Seed, bool bCypress)
{
	FProcModel M;
	M.Sections.SetNum(2);
	FSection& Bark = M.Sections[0];
	FSection& Leaves = M.Sections[1];
	FProcRandom Rng(Seed * 2246822519u + (bCypress ? 77u : 55u));
	const float H = bCypress ? Rng.Range(900.f, 1500.f) : Rng.Range(1500.f, 2400.f);
	const float Rmax = H * (bCypress ? Rng.Range(0.11f, 0.14f) : Rng.Range(0.09f, 0.12f));
	const FLinearColor BarkCol = Vary(bCypress ? FLinearColor(0.13f, 0.08f, 0.05f) : FLinearColor(0.19f, 0.18f, 0.15f), Rng, 0.12f, 0.05f);
	const FLinearColor Leaf = Vary(bCypress ? FLinearColor(0.028f, 0.058f, 0.025f) : FLinearColor(0.085f, 0.15f, 0.035f), Rng, 0.1f, 0.06f);
	auto Envelope = [&](float t)
	{
		return bCypress ? Rmax * FMath::Pow(1.f - t, 0.85f) * FMath::Clamp(t / 0.12f, 0.f, 1.f)
			: Rmax * FMath::Pow(FMath::Sin(PI * t), 0.5f) * (1.f - 0.35f * t);
	};
	{
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		const float R0 = H * 0.012f;
		for (int32 i = 0; i <= 8; ++i)
		{
			const float t = i / 8.f;
			P.Add(FVector(0, 0, FMath::Lerp(-60.f, H * 0.97f, t)) + RandomDisk(Rng, 4.f));
			R.Add(R0 * FMath::Lerp(i == 0 ? 1.6f : 1.f, 0.1f, t));
			C.Add(MakeColor(BarkCol * Rng.Range(0.9f, 1.1f), t * 0.3f));
		}
		AddTube(Bark, P, R, C, 8);
	}
	// Short branches angled steeply upwards.
	const int32 Branches = Rng.RangeInt(10, 16);
	for (int32 b = 0; b < Branches; ++b)
	{
		const float t = Rng.Range(0.08f, 0.85f);
		const FVector From(0, 0, t * H);
		const FVector Dir = (Horizontal(Rng.Range(0.f, 2.f * PI)) * 0.4f + Up).GetSafeNormal();
		const FVector To = From + Dir * FMath::Max(Envelope(t), 60.f) * 1.6f;
		TArray<FVector> P = { From, FMath::Lerp(From, To, 0.5f), To };
		TArray<float> R = { H * 0.004f, H * 0.003f, H * 0.0015f };
		const FColor Bc = MakeColor(BarkCol, 0.3f);
		TArray<FColor> C = { Bc, Bc, Bc };
		AddTube(Bark, P, R, C, 4);
	}
	// Fewer, slightly bigger leaves than before now that each one is a shaped blade rather than a diamond.
	const int32 Clusters = Rng.RangeInt(95, 125);
	const float LeafLen = (bCypress ? Rng.Range(22.f, 28.f) : Rng.Range(34.f, 44.f)) * 1.15f;
	for (int32 k = 0; k < Clusters; ++k)
	{
		const float t = FMath::Lerp(0.06f, 0.98f, FMath::Pow(Rng.Unit(), 0.85f));
		const float E = Envelope(t);
		const float A = Rng.Range(0.f, 2.f * PI);
		const float Rr = E * FMath::Sqrt(Rng.Range(0.1f, 1.f));
		const FVector Center(FMath::Cos(A) * Rr, FMath::Sin(A) * Rr, t * H);
		const float ClR = FMath::Max(E, Rmax * 0.35f) * Rng.Range(0.5f, 0.75f);
		AddLeafClusterEx(Leaves, Rng, Center, ClR, Rng.RangeInt(30, 40), LeafLen, Leaf, FVector(0, 0, t * H), E + 1.f, 0.35f + 0.3f * t, 1.15f, 0.1f);
	}
	FProcModel::FCapsule Trunk;
	Trunk.Center = FVector(0, 0, H * 0.3f);
	Trunk.Rotation = FRotator::ZeroRotator;
	Trunk.Radius = H * 0.015f;
	Trunk.Length = H * 0.5f;
	M.Capsules.Add(Trunk);
	return M;
}

/** A pom-pom of short needle sprays pointing out in all directions (pine branch ends). */
void AddNeedleTuft(FSection& S, FProcRandom& Rng, const FVector& Center, float Size, const FLinearColor& Inner, const FLinearColor& Outer, float Sway)
{
	const int32 N = Rng.RangeInt(16, 24);
	for (int32 i = 0; i < N; ++i)
	{
		const FVector Out = Horizontal(Rng.Range(0.f, 2.f * PI));
		const float Len = Size * Rng.Range(0.6f, 1.f);
		AddPineFrond(S, Rng, Center + RandomUnit(Rng) * Size * 0.15f, Out, Len, Len * 0.55f + 10.f, Rng.Range(-0.6f, 0.25f), Inner, Outer, Sway, Rng.Range(-Size * 0.2f, Size * 0.25f));
	}
}

/** Scots pine: a tall bare trunk, orange higher up, with a high irregular crown of needle clumps. */
FProcModel ScotsPine(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(2);
	FSection& Bark = M.Sections[0];
	FSection& Needles = M.Sections[1];
	FProcRandom Rng(Seed * 3266489917u + 71u);
	const float H = Rng.Range(1400.f, 2200.f);
	const float R0 = H * Rng.Range(0.014f, 0.018f);
	const FLinearColor Lower = Vary(FLinearColor(0.09f, 0.07f, 0.055f), Rng, 0.12f, 0.05f);
	const FLinearColor Upper = Vary(FLinearColor(0.32f, 0.15f, 0.07f), Rng, 0.12f, 0.06f);
	const FLinearColor Inner = Vary(FLinearColor(0.025f, 0.05f, 0.03f), Rng, 0.12f, 0.06f);
	const FLinearColor Outer = Vary(FLinearColor(0.05f, 0.09f, 0.045f), Rng, 0.12f, 0.06f);
	const FVector Wobble(Rng.Range(-1.f, 1.f), Rng.Range(-1.f, 1.f), 0.f);
	auto TrunkAt = [&](float t) { return FVector(0, 0, FMath::Lerp(0.f, H, t)) + Wobble * FMath::Sin(t * 5.f) * 25.f * t; };
	{
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		P.Add(FVector(0, 0, -60));
		R.Add(R0 * 1.6f);
		C.Add(MakeColor(Lower * 0.8f, 0.f));
		for (int32 i = 0; i <= 14; ++i)
		{
			const float t = i / 14.f;
			P.Add(TrunkAt(t));
			R.Add(R0 * FMath::Lerp(i == 0 ? 1.25f : 1.f, 0.12f, t));
			C.Add(MakeColor(LerpColor(Lower, Upper, FMath::SmoothStep(0.4f, 0.7f, t)) * Rng.Range(0.9f, 1.1f), t * 0.3f));
		}
		AddTube(Bark, P, R, C, 9);
	}
	const float CrownBase = Rng.Range(0.55f, 0.7f);
	const int32 Branches = Rng.RangeInt(9, 15);
	for (int32 b = 0; b < Branches; ++b)
	{
		const float t = FMath::Clamp(FMath::Lerp(CrownBase, 0.95f, (b + Rng.Unit()) / Branches), 0.f, 0.96f);
		const FVector From = TrunkAt(t);
		const float Yaw = b * 2.39996f + Rng.Range(-0.4f, 0.4f);
		const float Elev = FMath::DegreesToRadians(Rng.Range(5.f, 35.f));
		const float Len = H * Rng.Range(0.09f, 0.2f) * (1.15f - 0.6f * (t - CrownBase) / (1.f - CrownBase));
		const FVector Dir = Horizontal(Yaw) * FMath::Cos(Elev) + Up * FMath::Sin(Elev);
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		for (int32 k = 0; k <= 4; ++k)
		{
			const float s = k / 4.f;
			P.Add(From + Dir * Len * s + Up * Len * 0.25f * s * s);
			R.Add(R0 * 0.32f * FMath::Lerp(1.f, 0.3f, s));
			C.Add(MakeColor(Upper * Rng.Range(0.85f, 1.05f), 0.2f + 0.3f * s));
		}
		AddTube(Bark, P, R, C, 5);
		const float Tuft = Rng.Range(120.f, 180.f);
		AddNeedleTuft(Needles, Rng, P.Last(), Tuft, Inner, Outer, 0.5f);
		if (Len > 200.f)
		{
			AddNeedleTuft(Needles, Rng, P[2] + Up * 15.f, Tuft * 0.8f, Inner, Outer, 0.4f);
		}
	}
	AddNeedleTuft(Needles, Rng, TrunkAt(1.f), Rng.Range(140.f, 190.f), Inner, Outer, 0.5f);

	FProcModel::FCapsule Trunk;
	Trunk.Center = FVector(0, 0, H * 0.35f);
	Trunk.Rotation = FRotator::ZeroRotator;
	Trunk.Radius = R0 * 1.1f;
	Trunk.Length = H * 0.65f;
	M.Capsules.Add(Trunk);
	return M;
}
} // namespace

FProcModel ProcPlants::Tree(EProcTreeSpecies Species, uint32 Seed)
{
	// Each species grows its own kind of leaf.
	ELeafShape Shape = ELeafShape::Oval;
	switch (Species)
	{
	case EProcTreeSpecies::Oak: Shape = ELeafShape::OakLobed; break;
	case EProcTreeSpecies::Maple: Shape = ELeafShape::Palmate; break;
	case EProcTreeSpecies::Birch: Shape = ELeafShape::Serrated; break;
	case EProcTreeSpecies::Beech: Shape = ELeafShape::Oval; break;
	case EProcTreeSpecies::Willow: Shape = ELeafShape::Lanceolate; break;
	case EProcTreeSpecies::Poplar: Shape = ELeafShape::Deltoid; break;
	case EProcTreeSpecies::Cypress: Shape = ELeafShape::Scale; break;
	case EProcTreeSpecies::Acacia: Shape = ELeafShape::Pinnate; break;
	case EProcTreeSpecies::Sapling: Shape = (Seed & 1u) ? ELeafShape::Serrated : ELeafShape::Oval; break;
	default: break;
	}
	FLeafShapeScope LeafShape(Shape);
	switch (Species)
	{
	case EProcTreeSpecies::Spruce: return PineTree(Seed, false);
	case EProcTreeSpecies::SnowySpruce: return PineTree(Seed, true);
	case EProcTreeSpecies::CoconutPalm: return PalmTree(Seed);
	case EProcTreeSpecies::DatePalm: return PalmImpl(Seed, true);
	case EProcTreeSpecies::Poplar: return ColumnTree(Seed, false);
	case EProcTreeSpecies::Cypress: return ColumnTree(Seed, true);
	case EProcTreeSpecies::Pine: return ScotsPine(Seed);
	default: break;
	}
	FTreeStyle St;
	float Hmin = 900.f, Hmax = 1450.f;
	TArray<FLinearColor> Tones;
	const uint32 S = Seed * 31u + uint32(Species) * 7919u;
	switch (Species)
	{
	case EProcTreeSpecies::Oak:
		Hmin = 900.f; Hmax = 1400.f;
		St.TrunkRadius = 0.032f; St.TrunkLength = 0.42f; St.PrimaryMin = 4; St.PrimaryMax = 6; St.BranchStart = 0.55f; St.BranchEnd = 1.f;
		St.SpreadMin = 55.f; St.SpreadMax = 80.f; St.PrimaryLength = 1.05f; St.ChildLength = 0.66f; St.UpBias = 0.03f; St.BranchUp = 0.12f;
		St.Wander = 0.32f; St.TrunkWander = 0.1f; St.Bark = FLinearColor(0.085f, 0.072f, 0.058f);
		St.LeafSize = 0.042f; St.LeavesPerCluster = 34; St.ClusterRadius = 0.1f; St.ClusterSquash = 0.7f; St.CrownZ = 0.62f; St.CrownR = 0.45f;
		Tones = { FLinearColor(0.045f, 0.10f, 0.022f), FLinearColor(0.055f, 0.11f, 0.028f), FLinearColor(0.07f, 0.12f, 0.025f) };
		break;
	case EProcTreeSpecies::Maple:
		Hmin = 900.f; Hmax = 1450.f;
		Tones = { FLinearColor(0.070f, 0.150f, 0.028f), FLinearColor(0.055f, 0.120f, 0.030f), FLinearColor(0.095f, 0.165f, 0.030f), FLinearColor(0.120f, 0.150f, 0.030f) };
		break;
	case EProcTreeSpecies::Birch:
		Hmin = 1000.f; Hmax = 1600.f;
		St.TrunkRadius = 0.012f; St.TrunkLength = 0.9f; St.PrimaryMin = 7; St.PrimaryMax = 10; St.BranchStart = 0.35f; St.BranchEnd = 0.95f;
		St.SpreadMin = 28.f; St.SpreadMax = 45.f; St.PrimaryLength = 0.32f; St.ChildLength = 0.6f; St.UpBias = 0.1f; St.BranchUp = 0.25f;
		St.BarkPattern = 1; St.LeafSize = 0.028f; St.LeavesPerCluster = 26; St.ClusterRadius = 0.055f; St.CrownZ = 0.65f; St.CrownR = 0.22f;
		Tones = { FLinearColor(0.11f, 0.18f, 0.035f), FLinearColor(0.13f, 0.19f, 0.04f), FLinearColor(0.10f, 0.16f, 0.04f) };
		break;
	case EProcTreeSpecies::Beech:
		Hmin = 1400.f; Hmax = 2000.f;
		St.TrunkRadius = 0.018f; St.TrunkLength = 0.8f; St.PrimaryMin = 5; St.PrimaryMax = 7; St.BranchStart = 0.45f; St.BranchEnd = 0.95f;
		St.SpreadMin = 30.f; St.SpreadMax = 48.f; St.PrimaryLength = 0.42f; St.UpBias = 0.14f; St.BranchUp = 0.25f;
		St.BarkPattern = 2; St.Bark = FLinearColor(0.21f, 0.20f, 0.18f); St.LeafSize = 0.035f; St.LeavesPerCluster = 34; St.ClusterRadius = 0.07f;
		St.CrownZ = 0.7f; St.CrownR = 0.3f;
		Tones = { FLinearColor(0.065f, 0.13f, 0.03f), FLinearColor(0.075f, 0.14f, 0.028f) };
		break;
	case EProcTreeSpecies::Willow:
		Hmin = 900.f; Hmax = 1300.f;
		St.TrunkRadius = 0.03f; St.TrunkLength = 0.35f; St.MaxDepth = 2; St.PrimaryMin = 5; St.PrimaryMax = 7; St.BranchStart = 0.6f; St.BranchEnd = 1.f;
		St.SpreadMin = 35.f; St.SpreadMax = 60.f; St.PrimaryLength = 1.5f; St.ChildLength = 0.6f; St.UpBias = 0.06f; St.BranchUp = 0.3f; St.Wander = 0.25f;
		St.bWeeping = true; St.Bark = FLinearColor(0.08f, 0.07f, 0.055f); St.LeafSize = 0.012f; St.LeavesPerCluster = 26; St.ClusterRadius = 0.06f;
		St.CrownZ = 0.6f; St.CrownR = 0.4f;
		Tones = { FLinearColor(0.11f, 0.16f, 0.045f), FLinearColor(0.13f, 0.17f, 0.05f) };
		break;
	case EProcTreeSpecies::Acacia:
		Hmin = 600.f; Hmax = 950.f;
		St.TrunkRadius = 0.026f; St.TrunkLength = 0.38f; St.PrimaryMin = 2; St.PrimaryMax = 4; St.BranchStart = 0.75f; St.BranchEnd = 1.f;
		St.SpreadMin = 25.f; St.SpreadMax = 45.f; St.PrimaryLength = 1.4f; St.ChildLength = 0.7f; St.SubSpreadMin = 45.f; St.SubSpreadMax = 75.f;
		St.UpBias = 0.02f; St.BranchUp = 0.05f; St.Wander = 0.25f; St.Bark = FLinearColor(0.15f, 0.12f, 0.095f);
		St.LeafSize = 0.026f; St.LeavesPerCluster = 40; St.ClusterRadius = 0.13f; St.ClusterSquash = 0.3f; St.CrownZ = 0.85f; St.CrownR = 0.5f;
		Tones = { FLinearColor(0.08f, 0.11f, 0.028f), FLinearColor(0.10f, 0.12f, 0.03f) };
		break;
	case EProcTreeSpecies::DeadTree:
		Hmin = 700.f; Hmax = 1300.f;
		St.TrunkRadius = 0.024f; St.TrunkLength = 0.6f; St.bLeaves = false; St.BrokenTips = 0.35f; St.Wander = 0.3f;
		St.Bark = FLinearColor(0.16f, 0.15f, 0.14f);
		break;
	case EProcTreeSpecies::Sapling:
		Hmin = 280.f; Hmax = 480.f;
		St.TrunkRadius = 0.015f; St.MaxDepth = 2; St.PrimaryMin = 3; St.PrimaryMax = 5; St.LeafSize = 0.07f; St.LeavesPerCluster = 22;
		St.ClusterRadius = 0.11f;
		Tones = { FLinearColor(0.08f, 0.16f, 0.03f), FLinearColor(0.10f, 0.17f, 0.035f) };
		break;
	default:
		break;
	}
	return StyledTree(St, S, Hmin, Hmax, Tones);
}

// =========================================================================================================
// Stones
// =========================================================================================================

namespace
{
/** Every few vertices of a raw mesh as a convex hull for collision. */
void AddRawHull(FProcModel& M, const FRawMesh& Raw, int32 Every = 6)
{
	TArray<FVector> Hull;
	for (int32 i = 0; i < Raw.P.Num(); i += Every)
	{
		Hull.Add(Raw.P[i]);
	}
	M.ConvexHulls.Add(MoveTemp(Hull));
}

/** A lumpy icosphere boulder cut by a few planes (Soft near 1 = sharp blocky faces, lower = rounded). */
void CarveBoulder(FProcRandom& Rng, const FProcNoise& Noise, const FIcoMesh& Ico, const FVector& Scale, int32 Cuts, float CutDepthMin,
	float Soft, float Lumps, TArray<FVector>& OutPos)
{
	struct FCut { FVector N; float D; };
	TArray<FCut> Planes;
	for (int32 i = 0; i < Cuts; ++i)
	{
		FVector N = RandomUnit(Rng);
		N.Z *= 0.6f;
		Planes.Add({ N.GetSafeNormal(), Rng.Range(CutDepthMin, CutDepthMin + 0.3f) });
	}
	OutPos.Reset();
	for (const FVector& V : Ico.V)
	{
		FVector P = V * (1.f + Noise.Fbm3(V.X * 1.6, V.Y * 1.6, V.Z * 1.6, 4) * Lumps);
		for (const FCut& C : Planes)
		{
			const float Dist = FVector::DotProduct(P, C.N);
			if (Dist > C.D)
			{
				P -= C.N * (Dist - C.D) * Soft;
			}
		}
		P += V * Noise.Fbm3(V.X * 7.0, V.Y * 7.0, V.Z * 7.0, 3) * 0.025f;
		FVector Pos = P * Scale;
		const float Bottom = -0.3f * Scale.Z;
		if (Pos.Z < Bottom)
		{
			Pos.Z = Bottom + (Pos.Z - Bottom) * 0.25f;
		}
		Pos.Z += Scale.Z * 0.2f;
		OutPos.Add(Pos);
	}
}

FProcModel GraniteBoulder(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FProcRandom Rng(Seed * 2654435761u + 1001u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + 1301);
	const FVector Scale = FVector(Rng.Range(0.9f, 1.3f), Rng.Range(0.75f, 1.1f), Rng.Range(0.55f, 0.85f)) * Rng.Range(70.f, 110.f);
	const FIcoMesh Ico = MakeIcosphere(5);
	TArray<FVector> Pos;
	CarveBoulder(Rng, Noise, Ico, Scale, Rng.RangeInt(3, 5), 0.6f, 0.6f, 0.22f, Pos);
	const FLinearColor Base = Vary(FLinearColor(0.40f, 0.36f, 0.34f), Rng, 0.12f, 0.05f);
	FRawMesh Raw;
	for (int32 i = 0; i < Pos.Num(); ++i)
	{
		const FVector& V = Ico.V[i];
		// Feldspar, mica and quartz speckles, lichen on the top.
		const float r = Rng.Unit();
		FLinearColor C = Base * (0.85f + 0.3f * Noise.Noise3(V.X * 4.0, V.Y * 4.0, V.Z * 4.0 + 7.0));
		if (r < 0.14f)
		{
			C = FLinearColor(0.10f, 0.10f, 0.11f);
		}
		else if (r > 0.92f)
		{
			C = FLinearColor(0.62f, 0.60f, 0.57f);
		}
		if (V.Z > 0.35f && Noise.Noise3(V.X * 5.0 + 3.0, V.Y * 5.0, V.Z * 5.0) > 0.25f)
		{
			C = LerpColor(C, FLinearColor(0.33f, 0.34f, 0.13f), 0.7f);
		}
		Raw.Add(Pos[i], MakeColor(C, 0.f));
	}
	Raw.T = Ico.T;
	Raw.Emit(M.Sections[0]);
	AddRawHull(M, Raw, 10);
	return M;
}

FProcModel MossyLimestone(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FProcRandom Rng(Seed * 2246822519u + 2003u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + 2207);
	const FVector Scale = FVector(Rng.Range(0.9f, 1.4f), Rng.Range(0.7f, 1.1f), Rng.Range(0.5f, 0.85f)) * Rng.Range(60.f, 95.f);
	const FIcoMesh Ico = MakeIcosphere(4);
	TArray<FVector> Pos;
	CarveBoulder(Rng, Noise, Ico, Scale, Rng.RangeInt(6, 9), 0.5f, 0.93f, 0.15f, Pos);
	const FLinearColor Stone = Vary(FLinearColor(0.46f, 0.45f, 0.41f), Rng, 0.1f, 0.04f);
	const FLinearColor Moss = Vary(FLinearColor(0.07f, 0.12f, 0.025f), Rng, 0.15f, 0.08f);
	FRawMesh Raw;
	for (int32 i = 0; i < Pos.Num(); ++i)
	{
		const FVector& V = Ico.V[i];
		const float Pits = Noise.Fbm3(V.X * 6.0, V.Y * 6.0, V.Z * 6.0, 3);
		FLinearColor C = Stone * (0.85f + 0.25f * Pits) * (Pits < -0.25f ? 0.6f : 1.f);
		const float MossW = FMath::SmoothStep(0.25f, 0.65f, float(V.Z) + 0.35f * Noise.Fbm3(V.X * 2.5 + 9.0, V.Y * 2.5, V.Z * 2.5, 3));
		C = LerpColor(C, Moss * Rng.Range(0.85f, 1.15f), MossW);
		Raw.Add(Pos[i], MakeColor(C, 0.f));
	}
	Raw.T = Ico.T;
	Raw.Emit(M.Sections[0]);
	AddRawHull(M, Raw);
	return M;
}

FProcModel SandstoneRock(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FProcRandom Rng(Seed * 3266489917u + 3001u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + 3301);
	const FVector Scale = FVector(Rng.Range(1.f, 1.6f), Rng.Range(0.8f, 1.3f), Rng.Range(0.6f, 1.0f)) * Rng.Range(80.f, 140.f);
	const FIcoMesh Ico = MakeIcosphere(5);
	TArray<FVector> Pos;
	CarveBoulder(Rng, Noise, Ico, Scale, Rng.RangeInt(8, 11), 0.42f, 0.96f, 0.1f, Pos);
	// A flat, slightly tilted top like a small butte.
	const float TopZ = Scale.Z * Rng.Range(0.75f, 0.95f);
	const FVector2D TopTilt(Rng.Range(-0.08f, 0.08f), Rng.Range(-0.08f, 0.08f));
	for (FVector& P : Pos)
	{
		const float Top = TopZ + float(FVector2D::DotProduct(FVector2D(P.X, P.Y), TopTilt)) + Noise.Noise3(P.X * 0.03, P.Y * 0.03, 3.3) * 4.f;
		if (P.Z > Top)
		{
			P.Z = Top + (P.Z - Top) * 0.08f;
		}
	}
	const float Band = Rng.Range(9.f, 16.f);
	const FLinearColor Cream = Vary(FLinearColor(0.62f, 0.47f, 0.32f), Rng, 0.08f, 0.04f);
	const FLinearColor Red = Vary(FLinearColor(0.45f, 0.22f, 0.12f), Rng, 0.1f, 0.05f);
	const FLinearColor Orange = Vary(FLinearColor(0.56f, 0.33f, 0.17f), Rng, 0.1f, 0.05f);
	FRawMesh Raw;
	for (int32 i = 0; i < Pos.Num(); ++i)
	{
		FVector P = Pos[i];
		// Ledges where softer layers weathered back.
		const float Layer = P.Z / Band + 0.4f * Noise.Noise3(P.X * 0.01, P.Y * 0.01, 1.7);
		const float F = Layer - FMath::FloorToFloat(Layer);
		const float Inset = FMath::SmoothStep(0.55f, 0.85f, F) * 0.06f;
		P.X *= 1.f - Inset;
		P.Y *= 1.f - Inset;
		const float Stripe = 0.5f + 0.5f * FMath::Sin(Layer * PI + Noise.Noise3(P.X * 0.02, P.Y * 0.02, 5.5) * 2.f);
		FLinearColor C = LerpColor(LerpColor(Red, Orange, Stripe), Cream, 0.35f * FMath::SmoothStep(0.6f, 0.9f, 0.5f + 0.5f * FMath::Sin(Layer * 1.3f + 2.f)));
		C *= 0.88f + 0.24f * Noise.Noise3(P.X * 0.03, P.Y * 0.03, P.Z * 0.03);
		Raw.Add(P, MakeColor(C, 0.f));
	}
	Raw.T = Ico.T;
	Raw.Emit(M.Sections[0]);
	AddRawHull(M, Raw, 10);
	return M;
}

/** Flat-shaded prism or slab from a polygon outline: separate vertices per face keep the edges sharp. */
void AddPrism(FSection& S, const TArray<FVector2D>& Outline, float Z0, const TArray<float>& TopZ, const FColor& Side, const FColor& Top, bool bBottom)
{
	const int32 N = Outline.Num();
	FVector2D Center(0, 0);
	double TopCenter = 0.0;
	for (int32 i = 0; i < N; ++i)
	{
		Center += Outline[i];
		TopCenter += TopZ[i];
	}
	Center /= N;
	TopCenter /= N;
	{
		const FVector A(Outline[0], TopZ[0]), B(Outline[1], TopZ[1]), C(Outline[2], TopZ[2]);
		FVector Nrm = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
		if (Nrm.Z < 0.0)
		{
			Nrm = -Nrm;
		}
		const int32 Ci = S.AddVertex(FVector(Center, TopCenter), Nrm, Center * 0.01, Top);
		TArray<int32> Ring;
		for (int32 i = 0; i < N; ++i)
		{
			Ring.Add(S.AddVertex(FVector(Outline[i], TopZ[i]), Nrm, Outline[i] * 0.01, Top));
		}
		for (int32 i = 0; i < N; ++i)
		{
			S.AddTriFacing(Ci, Ring[i], Ring[(i + 1) % N], Nrm);
		}
	}
	if (bBottom)
	{
		const int32 Ci = S.AddVertex(FVector(Center, Z0), -Up, Center * 0.01, Side);
		TArray<int32> Ring;
		for (int32 i = 0; i < N; ++i)
		{
			Ring.Add(S.AddVertex(FVector(Outline[i], Z0), -Up, Outline[i] * 0.01, Side));
		}
		for (int32 i = 0; i < N; ++i)
		{
			S.AddTriFacing(Ci, Ring[i], Ring[(i + 1) % N], -Up);
		}
	}
	for (int32 i = 0; i < N; ++i)
	{
		const int32 j = (i + 1) % N;
		const FVector A(Outline[i], Z0), B(Outline[j], Z0), C(Outline[j], TopZ[j]), D(Outline[i], TopZ[i]);
		const FVector Mid2D(FVector2D((Outline[i] + Outline[j]) * 0.5 - Center), 0.0);
		FVector Nrm = FVector::CrossProduct(B - A, Up).GetSafeNormal();
		if (FVector::DotProduct(Nrm, Mid2D) < 0.0)
		{
			Nrm = -Nrm;
		}
		const float L = float(FVector::Dist(A, B)) * 0.01f;
		const int32 a = S.AddVertex(A, Nrm, FVector2D(0, Z0 * 0.01f), Side);
		const int32 b = S.AddVertex(B, Nrm, FVector2D(L, Z0 * 0.01f), Side);
		const int32 c = S.AddVertex(C, Nrm, FVector2D(L, TopZ[j] * 0.01f), Side);
		const int32 d = S.AddVertex(D, Nrm, FVector2D(0, TopZ[i] * 0.01f), Side);
		S.AddTriFacing(a, b, c, Nrm);
		S.AddTriFacing(a, c, d, Nrm);
	}
}

FProcModel SlateSlabs(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 1597334677u + 4001u);
	const int32 Layers = Rng.RangeInt(2, 4);
	const float R = Rng.Range(50.f, 90.f);
	const float Aspect = Rng.Range(0.55f, 0.85f);
	const FLinearColor Base = Vary(FLinearColor(0.12f, 0.13f, 0.15f), Rng, 0.12f, 0.05f);
	float Z = -6.f;
	TArray<FVector> Hull;
	for (int32 l = 0; l < Layers; ++l)
	{
		const float Thick = Rng.Range(6.f, 16.f);
		const FVector2D Off(Rng.Range(-20.f, 20.f), Rng.Range(-15.f, 15.f));
		const float Rot = Rng.Range(-0.4f, 0.4f);
		const float Rl = R * FMath::Lerp(1.f, 0.6f, float(l) / Layers) * Rng.Range(0.85f, 1.1f);
		const int32 K = Rng.RangeInt(8, 12);
		TArray<FVector2D> Outline;
		TArray<float> TopZ;
		const FVector2D Tilt(Rng.Range(-0.06f, 0.06f), Rng.Range(-0.06f, 0.06f));
		for (int32 k = 0; k < K; ++k)
		{
			const float A = 2.f * PI * (k + Rng.Range(-0.3f, 0.3f)) / K + Rot;
			const float Rr = Rl * Rng.Range(0.7f, 1.05f);
			const FVector2D P = Off + FVector2D(FMath::Cos(A) * Rr, FMath::Sin(A) * Rr * Aspect);
			Outline.Add(P);
			TopZ.Add(Z + Thick + float(FVector2D::DotProduct(P, Tilt)));
			Hull.Add(FVector(P, Z));
			Hull.Add(FVector(P, TopZ.Last()));
		}
		const FLinearColor C = Base * Rng.Range(0.85f, 1.15f);
		const FLinearColor TopC = Rng.Unit() < 0.3f ? LerpColor(C, FLinearColor(0.22f, 0.12f, 0.07f), 0.5f) : C * 1.12f;
		AddPrism(S, Outline, Z, TopZ, MakeColor(C * 0.85f, 0.f), MakeColor(TopC, 0.f), l == 0);
		Z += Thick * Rng.Range(0.7f, 0.95f);
	}
	M.ConvexHulls.Add(MoveTemp(Hull));
	return M;
}

FProcModel BasaltColumns(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 668265263u + 5003u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + 5507);
	const float Rc = Rng.Range(17.f, 25.f);
	const float Hbase = Rng.Range(80.f, 170.f);
	const FVector2D TiltDir = FVector2D(Rng.Range(-1.f, 1.f), Rng.Range(-1.f, 1.f)).GetSafeNormal();
	const FLinearColor Dark = Vary(FLinearColor(0.075f, 0.075f, 0.08f), Rng, 0.15f, 0.04f);
	TArray<FVector> Hull;
	// Hexagonal packing: axial coordinates within two rings, a ragged subset of them.
	for (int32 q = -2; q <= 2; ++q)
	{
		for (int32 r = -2; r <= 2; ++r)
		{
			if (FMath::Abs(q + r) > 2 || (FMath::Abs(q) + FMath::Abs(r) > 0 && Rng.Unit() < 0.3f))
			{
				continue;
			}
			const FVector2D C(Rc * 1.732f * (q + r * 0.5f), Rc * 1.5f * r);
			const float H = Hbase * (0.45f + 0.7f * (Noise.Noise2(C.X * 0.02, C.Y * 0.02) * 0.5f + 0.5f)) * (1.f - 0.15f * float(C.Size()) / (Rc * 4.f));
			TArray<FVector2D> Outline;
			TArray<float> TopZ;
			for (int32 k = 0; k < 6; ++k)
			{
				const float A = PI / 6.f + k * PI / 3.f;
				const FVector2D P = C + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Rc * Rng.Range(0.9f, 0.98f);
				Outline.Add(P);
				TopZ.Add(H + float(FVector2D::DotProduct(P - C, TiltDir)) * 0.25f);
				Hull.Add(FVector(P, -20.f));
				Hull.Add(FVector(P, TopZ.Last()));
			}
			const FLinearColor Col = Dark * Rng.Range(0.8f, 1.25f);
			AddPrism(S, Outline, -20.f, TopZ, MakeColor(Col, 0.f), MakeColor(Col * 1.5f + FLinearColor(0.02f, 0.02f, 0.02f), 0.f), false);
		}
	}
	M.ConvexHulls.Add(MoveTemp(Hull));
	return M;
}
} // namespace

FProcModel ProcPlants::Stone(EProcStoneType Type, uint32 Seed)
{
	switch (Type)
	{
	case EProcStoneType::Granite: return GraniteBoulder(Seed);
	case EProcStoneType::Slate: return SlateSlabs(Seed);
	case EProcStoneType::Sandstone: return SandstoneRock(Seed);
	case EProcStoneType::Basalt: return BasaltColumns(Seed);
	default: return MossyLimestone(Seed);
	}
}

// =========================================================================================================
// Sticks, logs and driftwood
// =========================================================================================================

namespace
{
/** Recolours the vertices added since Start: moss on the upward-facing side. */
void TintUpFacing(FSection& S, int32 Start, const FLinearColor& Top, float Amount, const FProcNoise& Noise)
{
	for (int32 i = Start; i < S.Positions.Num(); ++i)
	{
		const FVector P(S.Positions[i]);
		const float W = FMath::SmoothStep(0.15f, 0.75f, S.Normals[i].Z + 0.35f * Noise.Noise3(P.X * 0.02, P.Y * 0.02, P.Z * 0.02)) * Amount;
		const FLinearColor Old = FLinearColor::FromSRGBColor(S.Colors[i]);
		const uint8 A = S.Colors[i].A;
		S.Colors[i] = MakeColor(LerpColor(Old, Top, W), A / 255.f);
	}
}

/** A wandering branch lying on the ground. */
void AddLyingBranch(FSection& S, FProcRandom& Rng, const FVector& Start, const FVector& Dir, float Length, float Radius, const FLinearColor& Col, int32 Depth)
{
	TArray<FVector> P;
	TArray<float> R;
	TArray<FColor> C;
	FVector D = Dir.GetSafeNormal();
	FVector Pos = Start;
	const int32 Segs = 5;
	for (int32 i = 0; i <= Segs; ++i)
	{
		const float t = float(i) / Segs;
		P.Add(Pos);
		R.Add(Radius * FMath::Lerp(1.f, 0.55f, t));
		C.Add(MakeColor(i == Segs ? FLinearColor(0.32f, 0.25f, 0.17f) : Col * Rng.Range(0.85f, 1.1f), 0.f));
		D = (D + FVector(Rng.Range(-0.25f, 0.25f), Rng.Range(-0.25f, 0.25f), 0.f)).GetSafeNormal();
		Pos += D * Length / Segs;
		Pos.Z = FMath::Max(Pos.Z, double(Radius) * 0.6);
	}
	AddTube(S, P, R, C, 6);
	if (Depth < 1)
	{
		const int32 Forks = Rng.RangeInt(1, 2);
		for (int32 f = 0; f < Forks; ++f)
		{
			const int32 At = Rng.RangeInt(1, Segs - 2);
			const FVector Side = FVector::CrossProduct(Up, D).GetSafeNormal() * (Rng.Unit() < 0.5f ? 1.f : -1.f);
			AddLyingBranch(S, Rng, P[At], (D + Side * Rng.Range(0.5f, 1.f)).GetSafeNormal(), Length * Rng.Range(0.3f, 0.5f), R[At] * 0.6f, Col, Depth + 1);
		}
	}
}
} // namespace

FProcModel ProcPlants::Stick(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FProcRandom Rng(Seed * 374761393u + 6007u);
	const float L = Rng.Range(60.f, 160.f);
	const float R = Rng.Range(1.8f, 4.f);
	const FLinearColor Col = Vary(FLinearColor(0.12f, 0.09f, 0.065f), Rng, 0.15f, 0.06f);
	AddLyingBranch(M.Sections[0], Rng, FVector(-L * 0.5f, 0, R * 0.7f), FVector(1, 0, 0), L, R, Col, 0);
	return M;
}

FProcModel ProcPlants::FallenLog(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 2971215073u + 7001u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + 7307);
	const float L = Rng.Range(380.f, 700.f);
	const float R = Rng.Range(18.f, 34.f);
	const FLinearColor BarkCol = Vary(FLinearColor(0.09f, 0.075f, 0.06f), Rng, 0.15f, 0.05f);
	TArray<FVector> P;
	TArray<float> Rad;
	TArray<FColor> C;
	const int32 Rings = 12;
	const float Phase = Rng.Range(0.f, 6.f);
	for (int32 i = 0; i <= Rings; ++i)
	{
		const float t = float(i) / Rings;
		P.Add(FVector(FMath::Lerp(-L * 0.5f, L * 0.5f, t), FMath::Sin(t * 3.f + Phase) * 12.f, R * 0.85f));
		Rad.Add(R * FMath::Lerp(1.08f, 0.82f, t) * Rng.Range(0.95f, 1.05f));
		C.Add(MakeColor(BarkCol * Rng.Range(0.85f, 1.1f), 0.f));
	}
	const int32 Start = S.Positions.Num();
	AddTube(S, P, Rad, C, 12);
	// A couple of snapped-off branch stubs.
	const int32 Stubs = Rng.RangeInt(1, 3);
	for (int32 b = 0; b < Stubs; ++b)
	{
		const int32 At = Rng.RangeInt(3, Rings - 2);
		const FVector Dir = FVector(Rng.Range(-0.4f, 0.4f), Rng.Unit() < 0.5f ? 1.f : -1.f, Rng.Range(0.2f, 1.f)).GetSafeNormal();
		TArray<FVector> Bp = { P[At], P[At] + Dir * (Rad[At] + Rng.Range(20.f, 50.f)) };
		TArray<float> Br = { Rad[At] * 0.3f, Rad[At] * 0.2f };
		TArray<FColor> Bc = { MakeColor(BarkCol, 0.f), MakeColor(FLinearColor(0.3f, 0.23f, 0.15f), 0.f) };
		AddTube(S, Bp, Br, Bc, 6);
	}
	TintUpFacing(S, Start, Vary(FLinearColor(0.06f, 0.11f, 0.025f), Rng, 0.15f, 0.06f), 0.9f, Noise);
	// Cut ends: pale wood.
	for (int32 End = 0; End < 2; ++End)
	{
		const FVector Center = End == 0 ? P[0] : P.Last();
		const FVector Axis = (End == 0 ? P[0] - P[1] : P.Last() - P[Rings - 1]).GetSafeNormal();
		const float Re = End == 0 ? Rad[0] : Rad.Last();
		const FVector A1 = AnyPerpendicular(Axis);
		const FVector A2 = FVector::CrossProduct(Axis, A1);
		const int32 Ci = S.AddVertex(Center, Axis, FVector2D(0.5, 0.5), MakeColor(FLinearColor(0.22f, 0.16f, 0.10f), 0.f));
		TArray<int32> Ring;
		for (int32 k = 0; k < 12; ++k)
		{
			const float A = 2.f * PI * k / 12;
			Ring.Add(S.AddVertex(Center + (A1 * FMath::Cos(A) + A2 * FMath::Sin(A)) * Re, Axis, FVector2D(0, 0), MakeColor(FLinearColor(0.32f, 0.24f, 0.15f), 0.f)));
		}
		for (int32 k = 0; k < 12; ++k)
		{
			S.AddTriFacing(Ci, Ring[k], Ring[(k + 1) % 12], Axis);
		}
	}
	FProcModel::FCapsule Cap;
	Cap.Center = FVector(0, 0, R * 0.85f);
	Cap.Rotation = FRotator(90.f, 0.f, 0.f);
	Cap.Radius = R;
	Cap.Length = L - 2.f * R;
	M.Capsules.Add(Cap);
	return M;
}

FProcModel ProcPlants::Driftwood(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 1103515245u + 8009u);
	const float L = Rng.Range(200.f, 480.f);
	const float R = Rng.Range(8.f, 20.f);
	const FLinearColor Bleached = Vary(FLinearColor(0.58f, 0.56f, 0.52f), Rng, 0.1f, 0.04f);
	TArray<FVector> P;
	TArray<float> Rad;
	TArray<FColor> C;
	const int32 Rings = 14;
	const float Phase = Rng.Range(0.f, 2.f * PI);
	for (int32 i = 0; i <= Rings; ++i)
	{
		const float t = float(i) / Rings;
		P.Add(FVector(FMath::Lerp(-L * 0.5f, L * 0.5f, t), FMath::Sin(t * 4.f + Phase) * R * 1.5f, R * 0.7f + FMath::Sin(t * 7.f + Phase) * R * 0.15f));
		Rad.Add(R * FMath::Lerp(1.15f, 0.55f, t) * (i % 3 == 0 ? Rng.Range(1.0f, 1.2f) : Rng.Range(0.88f, 1.f)));
		C.Add(MakeColor(Bleached * (Rng.Unit() < 0.15f ? 0.65f : Rng.Range(0.9f, 1.05f)), 0.f));
	}
	AddTube(S, P, Rad, C, 8);
	// Worn roots fanning out from the thick end.
	const int32 Roots = Rng.RangeInt(4, 7);
	for (int32 r = 0; r < Roots; ++r)
	{
		const float A = Rng.Range(-1.6f, 1.6f);
		const FVector Dir = FVector(-FMath::Cos(A), FMath::Sin(A), Rng.Range(-0.1f, 0.5f)).GetSafeNormal();
		const float Lr = L * Rng.Range(0.12f, 0.3f);
		TArray<FVector> Rp;
		TArray<float> Rr;
		TArray<FColor> Rc;
		FVector Pos = P[0];
		FVector D = Dir;
		for (int32 k = 0; k <= 4; ++k)
		{
			Rp.Add(Pos);
			Rr.Add(Rad[0] * 0.5f * FMath::Lerp(1.f, 0.2f, k / 4.f));
			Rc.Add(MakeColor(Bleached * Rng.Range(0.85f, 1.f), 0.f));
			D = (D + RandomUnit(Rng) * 0.3f).GetSafeNormal();
			Pos += D * Lr / 4.f;
			Pos.Z = FMath::Max(Pos.Z, 3.0);
		}
		AddTube(S, Rp, Rr, Rc, 5);
	}
	FProcModel::FCapsule Cap;
	Cap.Center = FVector(0, 0, R * 0.7f);
	Cap.Rotation = FRotator(90.f, 0.f, 0.f);
	Cap.Radius = R;
	Cap.Length = FMath::Max(L - 2.f * R, 10.f);
	M.Capsules.Add(Cap);
	return M;
}

// =========================================================================================================
// Desert plants
// =========================================================================================================

namespace
{
/** A tube with Ribs ridges along it (cacti); the ridge crests are a little lighter. */
void AddRibbedTube(FSection& S, TConstArrayView<FVector> P, TConstArrayView<float> R, TConstArrayView<FLinearColor> C, int32 Ribs, float RibDepth)
{
	const int32 N = P.Num();
	const int32 Sides = Ribs * 4;
	TArray<FVector> T;
	T.SetNum(N);
	for (int32 i = 0; i < N; ++i)
	{
		T[i] = (P[FMath::Min(i + 1, N - 1)] - P[FMath::Max(i - 1, 0)]).GetSafeNormal();
	}
	FVector Nrm = AnyPerpendicular(T[0]);
	const int32 Base = S.Positions.Num();
	for (int32 i = 0; i < N; ++i)
	{
		if (i > 0)
		{
			Nrm = FQuat::FindBetweenNormals(T[i - 1], T[i]).RotateVector(Nrm);
			Nrm = (Nrm - T[i] * FVector::DotProduct(Nrm, T[i])).GetSafeNormal();
		}
		const FVector B = FVector::CrossProduct(T[i], Nrm);
		auto Ring = [&](float A)
		{
			const float Rr = R[i] * (1.f - RibDepth * (0.5f - 0.5f * FMath::Cos(Ribs * A)));
			return P[i] + (Nrm * FMath::Cos(A) + B * FMath::Sin(A)) * Rr;
		};
		for (int32 s = 0; s <= Sides; ++s)
		{
			const float A = 2.f * PI * s / Sides;
			const float Da = PI / Sides;
			const FVector Pos = Ring(A);
			const FVector Around = Ring(A + Da) - Ring(A - Da);
			const FVector Radial = Nrm * FMath::Cos(A) + B * FMath::Sin(A);
			FVector Normal = FVector::CrossProduct(Around, T[i]).GetSafeNormal();
			if (FVector::DotProduct(Normal, Radial) < 0.0)
			{
				Normal = -Normal;
			}
			if (R[i] < 0.5f || Normal.IsNearlyZero())
			{
				Normal = T[i]; // the closing point of a dome
			}
			const float Crest = 0.5f + 0.5f * FMath::Cos(Ribs * A);
			S.AddVertex(Pos, Normal, FVector2D(float(s) / Sides, i * 0.1f), MakeColor(C[i] * FMath::Lerp(0.78f, 1.18f, Crest), 0.f));
		}
	}
	const int32 Row = Sides + 1;
	for (int32 i = 0; i + 1 < N; ++i)
	{
		for (int32 s = 0; s < Sides; ++s)
		{
			const int32 A = Base + i * Row + s;
			AddTri(S, A, A + Row, A + 1);
			AddTri(S, A + 1, A + Row, A + Row + 1);
		}
	}
}

/** A ribbed column along a path, browner at the foot, with a rounded top. */
void AddCactusStem(FSection& S, const TArray<FVector>& Path, float Radius, const FLinearColor& Col, int32 Ribs, float RibDepth, float BaseTint)
{
	TArray<FVector> P = Path;
	TArray<float> R;
	TArray<FLinearColor> C;
	for (int32 i = 0; i < P.Num(); ++i)
	{
		const float t = float(i) / (P.Num() - 1);
		R.Add(Radius * (1.f - 0.12f * t));
		C.Add(LerpColor(FLinearColor(0.15f, 0.14f, 0.08f), Col, FMath::Clamp(t * 4.f + (1.f - BaseTint), 0.f, 1.f)));
	}
	const FVector Dir = (P.Last() - P[P.Num() - 2]).GetSafeNormal();
	const FVector Top = P.Last();
	const float Rt = R.Last();
	for (int32 k = 1; k <= 4; ++k)
	{
		const float a = k / 4.f * PI * 0.5f;
		P.Add(Top + Dir * Rt * FMath::Sin(a));
		R.Add(FMath::Max(Rt * FMath::Cos(a), 0.1f));
		C.Add(Col * 1.05f);
	}
	AddRibbedTube(S, P, R, C, Ribs, RibDepth);
}

/** An ellipsoid with arbitrary axes (cactus pads, fruit). */
void AddOrientedBlob(FSection& S, const FVector& Center, const FVector& Ax, const FVector& Ay, const FVector& Az, int32 Subdiv, const FColor& Color)
{
	const FIcoMesh Ico = MakeIcosphere(Subdiv);
	FRawMesh Raw;
	for (const FVector& V : Ico.V)
	{
		Raw.Add(Center + Ax * V.X + Ay * V.Y + Az * V.Z, Color);
	}
	Raw.T = Ico.T;
	Raw.Emit(S);
}

void AddPad(FSection& S, FProcRandom& Rng, const FVector& Base, const FVector& PadUp, const FVector& PadSide, float Size, int32 Depth, const FLinearColor& Col)
{
	const FVector Normal = FVector::CrossProduct(PadUp, PadSide).GetSafeNormal();
	const float H = Size * Rng.Range(0.9f, 1.15f);
	const float W = Size * Rng.Range(0.7f, 0.85f);
	const FVector Center = Base + PadUp * H * 0.5f;
	AddOrientedBlob(S, Center, PadSide * W * 0.5f, Normal * Size * 0.09f, PadUp * H * 0.5f, 2, MakeColor(Col * Rng.Range(0.85f, 1.12f), 0.f));
	if (Depth >= 3 || (Depth >= 1 && Rng.Unit() < 0.25f))
	{
		// Fruit along the top edge.
		const int32 Fruit = Rng.RangeInt(0, 3);
		for (int32 f = 0; f < Fruit; ++f)
		{
			const float A = Rng.Range(-0.8f, 0.8f);
			const FVector At = Center + PadUp * FMath::Cos(A) * H * 0.5f + PadSide * FMath::Sin(A) * W * 0.5f;
			AddOrientedBlob(S, At + PadUp * 3.f, PadSide * 2.8f, Normal * 2.8f, PadUp * 4.2f, 1, MakeColor(FLinearColor(0.42f, 0.05f, 0.12f), 0.f));
		}
		return;
	}
	const int32 Children = Rng.RangeInt(1, 3);
	for (int32 c = 0; c < Children; ++c)
	{
		const float A = Rng.Range(-0.9f, 0.9f);
		const FVector At = Center + PadUp * FMath::Cos(A) * H * 0.45f + PadSide * FMath::Sin(A) * W * 0.45f;
		FVector NewUp = (PadUp * FMath::Cos(A) + PadSide * FMath::Sin(A) * 1.2f).GetSafeNormal();
		NewUp = RotateAround(NewUp, Up, Rng.Range(-0.6f, 0.6f));
		NewUp = (NewUp + Up * 0.4f).GetSafeNormal();
		const FVector NewSide = RotateAround(FVector::CrossProduct(NewUp, Normal).GetSafeNormal(), NewUp, Rng.Range(-0.8f, 0.8f));
		AddPad(S, Rng, At - NewUp * Size * 0.12f, NewUp, NewSide, Size * Rng.Range(0.8f, 0.95f), Depth + 1, Col);
	}
}
} // namespace

FProcModel ProcPlants::Cactus(EProcCactusType Type, uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 2654435769u + 9001u + uint32(Type) * 97u);
	const FLinearColor Green = Vary(FLinearColor(0.085f, 0.15f, 0.06f), Rng, 0.12f, 0.06f);
	switch (Type)
	{
	case EProcCactusType::Saguaro:
	{
		const float H = Rng.Range(300.f, 700.f);
		const float R = Rng.Range(22.f, 34.f);
		const int32 Ribs = Rng.RangeInt(14, 20);
		TArray<FVector> Main;
		for (int32 i = 0; i <= 10; ++i)
		{
			Main.Add(FVector(0, 0, FMath::Lerp(-40.f, H - R, i / 10.f)) + FVector(FMath::Sin(i * 0.7f), FMath::Cos(i * 0.5f), 0.f) * 3.f);
		}
		AddCactusStem(S, Main, R, Green, Ribs, 0.08f, 1.f);
		FProcModel::FCapsule Cap;
		Cap.Center = FVector(0, 0, H * 0.5f);
		Cap.Rotation = FRotator::ZeroRotator;
		Cap.Radius = R;
		Cap.Length = H - 2.f * R;
		M.Capsules.Add(Cap);
		const float Roll = Rng.Unit();
		const int32 Arms = Roll < 0.15f ? 0 : (Roll < 0.4f ? 1 : (Roll < 0.75f ? 2 : (Roll < 0.95f ? 3 : 4)));
		const float Yaw0 = Rng.Range(0.f, 2.f * PI);
		for (int32 a = 0; a < Arms; ++a)
		{
			const FVector Out = Horizontal(Yaw0 + a * (2.f * PI / FMath::Max(Arms, 1)) + Rng.Range(-0.5f, 0.5f));
			const float Z0 = H * Rng.Range(0.35f, 0.62f);
			const float Reach = Rng.Range(35.f, 60.f);
			const float Bend = Rng.Range(30.f, 45.f);
			const float Rise = FMath::Max(FMath::Min(Rng.Range(80.f, 250.f), H - Z0), 40.f);
			const float Ra = R * Rng.Range(0.62f, 0.75f);
			TArray<FVector> Arm;
			Arm.Add(FVector(0, 0, Z0) + Out * R * 0.5f);
			Arm.Add(FVector(0, 0, Z0) + Out * (R + Reach * 0.6f));
			for (int32 k = 0; k <= 4; ++k)
			{
				const float A = k / 4.f * PI * 0.5f;
				Arm.Add(FVector(0, 0, Z0 + Bend * FMath::Sin(A)) + Out * (R + Reach + Bend * (1.f - FMath::Cos(A))));
			}
			for (int32 k = 1; k <= 4; ++k)
			{
				Arm.Add(FVector(0, 0, Z0 + Bend + Rise * k / 4.f) + Out * (R + Reach + Bend));
			}
			AddCactusStem(S, Arm, Ra, Green * Rng.Range(0.9f, 1.1f), Ribs - 2, 0.08f, 0.f);
			FProcModel::FCapsule ArmCap;
			ArmCap.Center = FVector(0, 0, Z0 + Bend + Rise * 0.5f) + Out * (R + Reach + Bend);
			ArmCap.Rotation = FRotator::ZeroRotator;
			ArmCap.Radius = Ra;
			ArmCap.Length = FMath::Max(Rise - Ra, 10.f);
			M.Capsules.Add(ArmCap);
		}
		if (Rng.Unit() < 0.4f)
		{
			for (int32 f = 0; f < 5; ++f)
			{
				AddBlob(S, FVector(0, 0, H - R * 0.2f) + Horizontal(f * 1.26f) * R * 0.55f, FVector(6.f, 6.f, 4.f), 1, MakeColor(FLinearColor(0.85f, 0.84f, 0.72f), 0.f));
			}
		}
		break;
	}
	case EProcCactusType::Barrel:
	{
		const float R = Rng.Range(25.f, 42.f);
		const float H = R * Rng.Range(0.9f, 1.6f);
		const int32 Ribs = Rng.RangeInt(16, 22);
		TArray<FVector> P;
		TArray<float> Rr;
		TArray<FLinearColor> C;
		const FLinearColor Body = Vary(FLinearColor(0.12f, 0.16f, 0.06f), Rng, 0.12f, 0.06f);
		for (int32 i = 0; i <= 10; ++i)
		{
			const float t = i / 10.f;
			P.Add(FVector(0, 0, FMath::Lerp(-8.f, H, t)));
			const float Prof = FMath::Sqrt(FMath::Max(1.f - FMath::Square(t * 1.15f - 0.45f) * 1.6f, 0.f));
			Rr.Add(i == 10 ? 0.1f : FMath::Max(R * Prof, 4.f));
			C.Add(Body);
		}
		AddRibbedTube(S, P, Rr, C, Ribs, 0.14f);
		const FLinearColor Flower = Rng.Unit() < 0.5f ? FLinearColor(0.85f, 0.6f, 0.08f) : FLinearColor(0.7f, 0.15f, 0.08f);
		const int32 Flowers = Rng.RangeInt(6, 12);
		for (int32 f = 0; f < Flowers; ++f)
		{
			AddBlob(S, FVector(0, 0, H * 0.97f) + Horizontal(f * 2.f * PI / Flowers) * R * 0.3f, FVector(5.f, 5.f, 4.f), 1, MakeColor(Flower, 0.f));
		}
		FProcModel::FCapsule Cap;
		Cap.Center = FVector(0, 0, H * 0.5f);
		Cap.Rotation = FRotator::ZeroRotator;
		Cap.Radius = R * 0.9f;
		Cap.Length = FMath::Max(H - 2.f * R * 0.9f, 1.f);
		M.Capsules.Add(Cap);
		break;
	}
	case EProcCactusType::PricklyPear:
	{
		const FLinearColor PadCol = Vary(FLinearColor(0.12f, 0.19f, 0.07f), Rng, 0.12f, 0.06f);
		const int32 Clumps = Rng.RangeInt(1, 3);
		for (int32 c = 0; c < Clumps; ++c)
		{
			const FVector Base = RandomDisk(Rng, 40.f) - Up * 4.f;
			const FVector Side = Horizontal(Rng.Range(0.f, 2.f * PI));
			const FVector PadUp = (Up + Side * Rng.Range(-0.25f, 0.25f)).GetSafeNormal();
			const FVector PadSide = FVector::CrossProduct(PadUp, FVector::CrossProduct(Side, PadUp)).GetSafeNormal();
			AddPad(S, Rng, Base, PadUp, PadSide.IsNearlyZero() ? AnyPerpendicular(PadUp) : PadSide, Rng.Range(28.f, 38.f), 0, PadCol);
		}
		break;
	}
	default: // Organ pipe
	{
		const int32 Stems = Rng.RangeInt(6, 13);
		for (int32 St = 0; St < Stems; ++St)
		{
			const FVector Out = Horizontal(Rng.Range(0.f, 2.f * PI));
			const float H = Rng.Range(150.f, 380.f);
			const float R = Rng.Range(9.f, 13.f);
			const float Lean = Rng.Range(0.15f, 0.45f);
			TArray<FVector> Path;
			for (int32 k = 0; k <= 8; ++k)
			{
				const float t = k / 8.f;
				Path.Add(Out * (10.f + H * Lean * FMath::Sqrt(t) * 0.35f) + Up * FMath::Lerp(-20.f, H, t));
			}
			AddCactusStem(S, Path, R, Green * Rng.Range(0.88f, 1.12f), Rng.RangeInt(10, 14), 0.1f, 1.f);
			if (H > 250.f)
			{
				FProcModel::FCapsule Cap;
				Cap.Center = Out * (10.f + H * Lean * 0.25f) + Up * H * 0.5f;
				Cap.Rotation = FRotator::ZeroRotator;
				Cap.Radius = R;
				Cap.Length = H - 2.f * R;
				M.Capsules.Add(Cap);
			}
		}
		break;
	}
	}
	return M;
}

FProcModel ProcPlants::DesertShrub(uint32 Seed)
{
	FLeafShapeScope LeafShape(ELeafShape::Lanceolate);
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 3735928559u + 9901u);
	const FLinearColor Twig = Vary(FLinearColor(0.20f, 0.17f, 0.13f), Rng, 0.12f, 0.05f);
	const FLinearColor Leaf = Vary(FLinearColor(0.13f, 0.14f, 0.075f), Rng, 0.15f, 0.06f);
	const float Size = Rng.Range(50.f, 100.f);
	const int32 Twigs = Rng.RangeInt(12, 20);
	for (int32 t = 0; t < Twigs; ++t)
	{
		FVector D = (Horizontal(Rng.Range(0.f, 2.f * PI)) * Rng.Range(0.4f, 1.f) + Up).GetSafeNormal();
		FVector Pos = RandomDisk(Rng, 6.f) - Up * 4.f;
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		const float L = Size * Rng.Range(0.6f, 1.1f);
		for (int32 k = 0; k <= 3; ++k)
		{
			P.Add(Pos);
			R.Add(FMath::Lerp(1.3f, 0.4f, k / 3.f));
			C.Add(MakeColor(Twig * Rng.Range(0.85f, 1.1f), k * 0.1f));
			D = (D + RandomUnit(Rng) * 0.35f).GetSafeNormal();
			Pos += D * L / 3.f;
		}
		AddTube(S, P, R, C, 3);
		if (Rng.Unit() < 0.6f)
		{
			AddLeafClusterEx(S, Rng, P.Last(), Size * 0.15f, Rng.RangeInt(4, 8), 4.5f, Leaf, FVector(0, 0, Size * 0.4f), Size, 0.3f, 0.8f);
		}
	}
	return M;
}

// =========================================================================================================
// Shipwrecks
// =========================================================================================================

namespace
{
struct FHull
{
	float Length = 2500.f;
	float Beam = 700.f;
	float Depth = 380.f;
	float U0 = 0.f, U1 = 1.f; // the part of the hull that is left
	float Holes = 0.25f;      // share of missing planks
	int32 Rows = 12;
	int32 Stations = 44;

	float HalfWidth(float U) const { return Beam * 0.5f * FMath::Pow(FMath::Sin(PI * (0.15f + 0.85f * U)), 0.6f); }
	float TopZ(float U) const { return Depth * (1.f + 0.22f * FMath::Square(2.f * U - 1.f)); }
	float KeelZ(float U) const { return Depth * 0.4f * FMath::Square(FMath::Max(0.f, (FMath::Abs(2.f * U - 1.f) - 0.55f) / 0.45f)); }
	/** Point on the hull: U along (stern 0 .. bow 1), T up the side (keel 0 .. gunwale 1), Side -1 / +1. */
	FVector At(float U, float T, float Side, float Inset = 0.f) const
	{
		const float Theta = T * PI * 0.5f;
		const float W = FMath::Max(HalfWidth(U) - Inset, 0.f);
		const float Z = KeelZ(U) + (TopZ(U) - KeelZ(U)) * (1.f - FMath::Cos(Theta)) + Inset;
		return FVector((U - 0.5f) * Length, Side * W * FMath::Pow(FMath::Sin(Theta), 0.7f), Z);
	}
	FVector OutNormal(float U, float T, float Side) const
	{
		const float E = 0.01f;
		const FVector Du = At(FMath::Min(U + E, 1.f), T, Side) - At(FMath::Max(U - E, 0.f), T, Side);
		const FVector Dt = At(U, FMath::Min(T + E, 1.f), Side) - At(U, FMath::Max(T - E, 0.f), Side);
		FVector N = FVector::CrossProduct(Du, Dt).GetSafeNormal();
		if (N.Y * Side < 0.0 || (FMath::Abs(N.Y) < 0.05 && N.Z > 0.0))
		{
			N = -N;
		}
		return N;
	}
};

FLinearColor WreckWood(FProcRandom& Rng, const FLinearColor& Base, const FVector& Normal)
{
	// Old dark wood; algae on what faces up, a few pale barnacle crusts.
	FLinearColor C = Base * Rng.Range(0.8f, 1.15f);
	C = LerpColor(C, FLinearColor(0.06f, 0.10f, 0.045f), FMath::Clamp(float(Normal.Z) * 0.8f, 0.f, 0.7f));
	if (Rng.Unit() < 0.05f)
	{
		C = LerpColor(C, FLinearColor(0.38f, 0.36f, 0.32f), 0.6f);
	}
	return C;
}

void BuildHull(FSection& S, FProcRandom& Rng, const FProcNoise& Noise, const FHull& H, const FLinearColor& Wood)
{
	const float Thick = 9.f;
	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		for (int32 Row = 0; Row < H.Rows; ++Row)
		{
			const float T0 = float(Row) / H.Rows, T1 = float(Row + 1) / H.Rows;
			// Where this plank row ends at the broken-off ends.
			const float RowU0 = H.U0 > 0.f ? H.U0 + Rng.Range(0.f, 0.06f) : 0.f;
			const float RowU1 = H.U1 < 1.f ? H.U1 - Rng.Range(0.f, 0.06f) : 1.f;
			const FLinearColor RowCol = Wood * Rng.Range(0.82f, 1.12f);
			for (int32 St = 0; St < H.Stations; ++St)
			{
				const float Ua = float(St) / H.Stations, Ub = float(St + 1) / H.Stations;
				if (Ub <= RowU0 || Ua >= RowU1)
				{
					continue;
				}
				// Clusters of missing planks.
				if (Noise.Noise2(Ua * 9.0 + Side * 5.3, Row * 0.6 + 2.1) > 0.45f - H.Holes)
				{
					continue;
				}
				const float U0 = FMath::Max(Ua, RowU0), U1 = FMath::Min(Ub, RowU1);
				for (int32 Surface = 0; Surface < 2; ++Surface)
				{
					const float Inset = Surface == 0 ? 0.f : Thick;
					const FVector C00 = H.At(U0, T0, Side, Inset), C10 = H.At(U1, T0, Side, Inset), C01 = H.At(U0, T1, Side, Inset), C11 = H.At(U1, T1, Side, Inset);
					FVector N = H.OutNormal((U0 + U1) * 0.5f, (T0 + T1) * 0.5f, Side);
					if (Surface == 1)
					{
						N = -N;
					}
					const FColor Col = MakeColor(WreckWood(Rng, RowCol * (Surface == 1 ? 0.75f : 1.f), N), 0.f);
					const float Ul = (U0 - 0.5f) * H.Length / 200.f, Ur = (U1 - 0.5f) * H.Length / 200.f;
					const int32 A = S.AddVertex(C00, N, FVector2D(Ul, 0.05f), Col);
					const int32 B = S.AddVertex(C10, N, FVector2D(Ur, 0.05f), Col);
					const int32 C = S.AddVertex(C11, N, FVector2D(Ur, 0.95f), Col);
					const int32 D = S.AddVertex(C01, N, FVector2D(Ul, 0.95f), Col);
					S.AddTriFacing(A, B, C, N);
					S.AddTriFacing(A, C, D, N);
				}
			}
		}
	}
	// Ribs every ~90 cm, some broken off short.
	const int32 Ribs = FMath::Max(4, int32(H.Length * (H.U1 - H.U0) / 90.f));
	for (int32 r = 0; r <= Ribs; ++r)
	{
		const float U = FMath::Lerp(H.U0 + 0.02f, H.U1 - 0.02f, float(r) / Ribs);
		const float TopT = Rng.Unit() < 0.3f ? Rng.Range(0.4f, 0.8f) : 1.06f;
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		for (int32 k = -8; k <= 8; ++k)
		{
			const float T = FMath::Abs(float(k)) / 8.f * TopT;
			P.Add(H.At(U, T, k < 0 ? -1.f : 1.f, Thick + 7.f));
			R.Add(7.f);
			C.Add(MakeColor(WreckWood(Rng, Wood * 0.8f, Up * 0.3f), 0.f));
		}
		AddTube(S, P, R, C, 5);
	}
	// Keel.
	{
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		for (int32 k = 0; k <= 10; ++k)
		{
			const float U = FMath::Lerp(H.U0, H.U1, k / 10.f);
			P.Add(H.At(U, 0.f, 1.f) - FVector(0, 0, 8.f));
			R.Add(13.f);
			C.Add(MakeColor(Wood * 0.7f, 0.f));
		}
		AddTube(S, P, R, C, 6);
	}
}

void AddBarrel(FSection& S, FProcRandom& Rng, const FVector& Center, const FVector& Axis, const FLinearColor& Wood)
{
	TArray<FVector> P;
	TArray<float> R;
	TArray<FColor> C;
	const float L = Rng.Range(70.f, 95.f);
	for (int32 k = 0; k <= 6; ++k)
	{
		const float t = k / 6.f;
		P.Add(Center + Axis * (t - 0.5f) * L);
		R.Add(26.f + 6.f * FMath::Sin(t * PI));
		C.Add(MakeColor(k == 1 || k == 5 ? FLinearColor(0.12f, 0.08f, 0.05f) : Wood * 0.9f, 0.f));
	}
	AddTube(S, P, R, C, 10);
}
} // namespace

FProcModel ProcPlants::Shipwreck(uint32 Seed, int32 Kind)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 1664525u + 1013904223u + uint32(Kind) * 7u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + Kind * 101);
	const FLinearColor Wood = Vary(FLinearColor(0.13f, 0.105f, 0.075f), Rng, 0.15f, 0.06f);
	FHull H;
	if (Kind == 1)
	{
		// A small rowing boat.
		H.Length = Rng.Range(600.f, 800.f);
		H.Beam = Rng.Range(200.f, 240.f);
		H.Depth = Rng.Range(85.f, 110.f);
		H.Rows = 7;
		H.Stations = 24;
		H.Holes = 0.1f;
	}
	else
	{
		H.Length = Rng.Range(2200.f, 3000.f);
		H.Beam = H.Length * Rng.Range(0.24f, 0.28f);
		H.Depth = H.Beam * Rng.Range(0.5f, 0.6f);
		H.Holes = Rng.Range(0.18f, 0.32f);
		if (Kind == 2)
		{
			H.U0 = Rng.Range(0.42f, 0.55f); // only the bow half is left
		}
		else
		{
			H.U1 = Rng.Range(0.78f, 0.95f); // the bow has broken away
		}
	}
	BuildHull(S, Rng, Noise, H, Wood);

	if (Kind == 1)
	{
		// Thwarts (seats).
		for (int32 t = 0; t < 3; ++t)
		{
			const float U = 0.3f + 0.2f * t;
			const float Z = H.TopZ(U) * 0.75f;
			const float W = H.HalfWidth(U) * 0.92f;
			const float X = (U - 0.5f) * H.Length;
			TArray<FVector2D> Outline = { FVector2D(X - 12.f, -W), FVector2D(X + 12.f, -W), FVector2D(X + 12.f, W), FVector2D(X - 12.f, W) };
			TArray<float> TopZ = { Z + 4.f, Z + 4.f, Z + 4.f, Z + 4.f };
			const FColor C = MakeColor(WreckWood(Rng, Wood, Up), 0.f);
			AddPrism(S, Outline, Z, TopZ, C, C, true);
		}
		return M;
	}

	// Deck planks across the waist, many missing.
	const float DeckU0 = FMath::Max(H.U0 + 0.05f, 0.12f), DeckU1 = FMath::Min(H.U1 - 0.08f, 0.82f);
	const int32 Planks = int32(H.Beam / 22.f);
	for (int32 p = 0; p < Planks; ++p)
	{
		const float Y = -H.Beam * 0.5f + (p + 0.5f) * 22.f;
		const float Ua = DeckU0 + Rng.Range(0.f, 0.1f), Ub = DeckU1 - Rng.Range(0.f, 0.15f);
		const bool bMissing = Rng.Unit() < 0.4f;
		if (bMissing || Ub <= Ua)
		{
			continue;
		}
		const float Z = H.Depth * 0.88f;
		const float Wmin = FMath::Min(H.HalfWidth(Ua), H.HalfWidth(Ub)) - 15.f;
		if (FMath::Abs(Y) + 11.f > Wmin)
		{
			continue;
		}
		TArray<FVector2D> Outline = { FVector2D((Ua - 0.5f) * H.Length, Y - 10.f), FVector2D((Ub - 0.5f) * H.Length, Y - 10.f),
			FVector2D((Ub - 0.5f) * H.Length, Y + 10.f), FVector2D((Ua - 0.5f) * H.Length, Y + 10.f) };
		TArray<float> TopZ = { Z + 6.f, Z + 6.f, Z + 6.f, Z + 6.f };
		const FColor C = MakeColor(WreckWood(Rng, Wood * 1.1f, Up), 0.f);
		AddPrism(S, Outline, Z, TopZ, C, C, true);
	}
	// Broken mast stumps, and a fallen mast with its yard lying beside the hull.
	const float MastU[2] = { 0.36f, 0.62f };
	for (int32 m = 0; m < 2; ++m)
	{
		if (MastU[m] < H.U0 + 0.05f || MastU[m] > H.U1 - 0.05f)
		{
			continue;
		}
		const float X = (MastU[m] - 0.5f) * H.Length;
		const float Top = H.Depth + Rng.Range(150.f, 450.f);
		TArray<FVector> P = { FVector(X, 0, 20.f), FVector(X, 0, Top * 0.5f), FVector(X, Rng.Range(-10.f, 10.f), Top) };
		TArray<float> R = { 24.f, 22.f, 19.f };
		const FColor C = MakeColor(Wood * 0.85f, 0.f);
		TArray<FColor> Cs = { C, C, MakeColor(FLinearColor(0.3f, 0.23f, 0.15f), 0.f) };
		AddTube(S, P, R, Cs, 8);
	}
	{
		const float Side = Rng.Unit() < 0.5f ? 1.f : -1.f;
		const float Ang = Rng.Range(-0.35f, 0.35f);
		const FVector Dir(FMath::Cos(Ang), FMath::Sin(Ang) * Side, 0.f);
		const FVector Start(Rng.Range(-0.3f, 0.1f) * H.Length, Side * (H.Beam * 0.5f + 120.f), 40.f);
		const float L = H.Length * Rng.Range(0.35f, 0.5f);
		TArray<FVector> P = { Start, Start + Dir * L * 0.5f, Start + Dir * L };
		TArray<float> R = { 20.f, 18.f, 13.f };
		const FColor C = MakeColor(WreckWood(Rng, Wood, Up), 0.f);
		TArray<FColor> Cs = { C, C, C };
		AddTube(S, P, R, Cs, 8);
		const FVector YardMid = Start + Dir * L * 0.7f;
		const FVector YardDir = FVector::CrossProduct(Dir, Up).GetSafeNormal();
		TArray<FVector> Yp = { YardMid - YardDir * 350.f + FVector(0, 0, 15.f), YardMid + FVector(0, 0, 30.f), YardMid + YardDir * 350.f + FVector(0, 0, 10.f) };
		TArray<float> Yr = { 9.f, 12.f, 9.f };
		AddTube(S, Yp, Yr, Cs, 6);
	}
	// Cargo barrels spilled around.
	const int32 Barrels = Rng.RangeInt(2, 5);
	for (int32 b = 0; b < Barrels; ++b)
	{
		const FVector At(Rng.Range(-0.4f, 0.4f) * H.Length, (Rng.Unit() < 0.5f ? -1.f : 1.f) * Rng.Range(H.Beam * 0.6f, H.Beam * 1.2f), 25.f);
		AddBarrel(S, Rng, At, Horizontal(Rng.Range(0.f, 2.f * PI)), Wood * 1.2f);
	}
	return M;
}

void ProcPlants::WoodGrainTexture(int32 Size, TArray<FColor>& OutPixels)
{
	// Sums of waves with whole-number frequencies tile seamlessly: long grain lines along U, wavy and knotted.
	FProcRandom Rng(31337u);
	struct FWave { float Ku, Kv, Amp, Phase; };
	TArray<FWave> Waves;
	for (int32 i = 0; i < 24; ++i)
	{
		Waves.Add({ float(Rng.RangeInt(0, 3)), float(Rng.RangeInt(6, 48)), Rng.Range(0.2f, 1.f) / (1.f + i * 0.15f), Rng.Range(0.f, 2.f * PI) });
	}
	OutPixels.SetNumUninitialized(Size * Size);
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			const float U = 2.f * PI * X / Size, V = 2.f * PI * Y / Size;
			const float Warp = 0.6f * FMath::Sin(U * 2.f + 1.3f) + 0.4f * FMath::Sin(U * 5.f + V + 0.4f);
			float G = 0.f, Norm = 0.f;
			for (const FWave& W : Waves)
			{
				G += W.Amp * FMath::Sin(W.Ku * U + W.Kv * V + Warp * W.Kv * 0.02f + W.Phase);
				Norm += W.Amp;
			}
			G = G / Norm;
			const float Fibre = 0.5f + 0.5f * FMath::Sin(V * 157.f + FMath::Sin(U * 9.f) * 2.f);
			const float Val = FMath::Clamp(0.55f + 0.7f * G * FMath::Abs(G) + 0.08f * (Fibre - 0.5f), 0.f, 1.f);
			const uint8 B = uint8(Val * 255.f);
			OutPixels[Y * Size + X] = FColor(B, B, B, 255);
		}
	}
}

// =========================================================================================================
// Meadow floor: lawn patches, weeds and small stones
// =========================================================================================================

namespace
{
/** A thin stalk (a ribbon of nearly constant width). Returns its tip; OutDir is the way it points there. */
FVector AddStalk(FSection& S, FProcRandom& Rng, const FVector& Base, float Height, float Width, float CurveMax,
	const FLinearColor& BaseCol, const FLinearColor& TipCol, FVector& OutDir)
{
	FBlade B;
	B.Base = Base - Up * 1.f;
	B.Lean = Horizontal(Rng.Range(0.f, 2.f * PI));
	B.Side = FVector::CrossProduct(Up, B.Lean).GetSafeNormal();
	B.Height = Height;
	B.Width = Width;
	B.Taper = 0.f;
	B.Curve = Rng.Range(0.03f, CurveMax);
	B.Segments = 3;
	B.BaseColor = BaseCol;
	B.TipColor = TipCol;
	B.SwayTip = 1.f;
	AddBlade(S, B);
	// The same path formula as AddBlade at s = 1.
	OutDir = (Up * (1.f - 0.7f * B.Curve) + B.Lean * 2.f * B.Curve).GetSafeNormal();
	return B.Base + Up * B.Height * (1.f - 0.35f * B.Curve) + B.Lean * B.Height * B.Curve;
}

/** Leaves spreading from one point at the ground, each turned on by the golden angle from the last. */
void AddRosette(FSection& S, FProcRandom& Rng, ELeafShape Shape, int32 Count, float LenMin, float LenMax, float WidthRatio,
	float RiseMin, float RiseMax, const FLinearColor& Col)
{
	FLeafShapeScope Scope(Shape);
	const float Yaw0 = Rng.Range(0.f, 2.f * PI);
	for (int32 i = 0; i < Count; ++i)
	{
		const FVector Out = Horizontal(Yaw0 + i * 2.39996f + Rng.Range(-0.25f, 0.25f));
		const FVector Along = (Out + Up * Rng.Range(RiseMin, RiseMax)).GetSafeNormal();
		FVector Face = FVector::CrossProduct(Along, FVector::CrossProduct(Up, Out)).GetSafeNormal();
		if (Face.Z < 0.0)
		{
			Face = -Face;
		}
		Face = RotateAround(Face, Along, Rng.Range(-0.3f, 0.3f));
		const float Len = Rng.Range(LenMin, LenMax);
		const FLinearColor C = Vary(Col, Rng, 0.12f, 0.06f);
		AddLeaf(S, Out + Up * 1.f, Along, Face, Len, Len * WidthRatio, (Face + Up).GetSafeNormal(), MakeColor(C * 0.75f, 0.1f), MakeColor(C * 1.1f, 0.3f));
	}
}

/** Three round leaflets on a thin stalk (clover). */
void AddTrefoil(FSection& S, FProcRandom& Rng, const FVector& Base, float StalkHeight, float LeafLength, const FLinearColor& Col)
{
	FVector Dir;
	const FVector Top = AddStalk(S, Rng, Base, StalkHeight, 0.35f, 0.3f, Col * 0.55f, Col * 0.8f, Dir);
	FLeafShapeScope Shape(ELeafShape::Round);
	const float Yaw0 = Rng.Range(0.f, 2.f * PI);
	const FVector Tilt = (Up + RandomUnit(Rng) * 0.2f).GetSafeNormal();
	for (int32 l = 0; l < 3; ++l)
	{
		const FVector Out = Horizontal(Yaw0 + l * (2.f * PI / 3.f) + Rng.Range(-0.15f, 0.15f));
		const FVector Along = (Out + Tilt * 0.15f).GetSafeNormal();
		FVector Face = Tilt - Along * FVector::DotProduct(Tilt, Along);
		Face = Face.IsNearlyZero() ? Up : Face.GetSafeNormal();
		const FLinearColor C = Vary(Col, Rng, 0.1f, 0.05f);
		AddLeaf(S, Top, Along, Face, LeafLength, LeafLength * 0.95f, Tilt, MakeColor(C, 0.5f), MakeColor(C * 1.12f, 0.6f));
	}
}

/** A ring of narrow petals round At, opening towards Facing (Cup lifts them out of the flat). */
void AddPetalRing(FSection& S, FProcRandom& Rng, const FVector& At, const FVector& Facing, int32 Petals, float PetalLen, float PetalWidth,
	const FLinearColor& PetalCol, float Cup)
{
	FLeafShapeScope Shape(ELeafShape::Petal);
	const FVector A1 = AnyPerpendicular(Facing);
	for (int32 p = 0; p < Petals; ++p)
	{
		const FVector Radial = RotateAround(A1, Facing, 2.f * PI * (p + Rng.Range(-0.2f, 0.2f)) / Petals);
		const FVector Along = (Radial + Facing * Cup).GetSafeNormal();
		const FVector Face = (Facing - Along * FVector::DotProduct(Facing, Along)).GetSafeNormal();
		const FLinearColor C = Vary(PetalCol, Rng, 0.08f, 0.04f);
		AddLeaf(S, At, Along, Face, PetalLen, PetalWidth, Facing, MakeColor(C * 0.9f, 1.f), MakeColor(C, 1.f));
	}
}

/** A stem wandering up from the ground (Points + 1 rings, thinning towards the top). */
void AddStem(FSection& S, FProcRandom& Rng, float Height, float R0, float R1, const FLinearColor& Col0, const FLinearColor& Col1, int32 Points, TArray<FVector>& OutP)
{
	TArray<float> R;
	TArray<FColor> C;
	OutP.Reset();
	const FVector Drift = RandomDisk(Rng, 0.12f);
	for (int32 k = 0; k <= Points; ++k)
	{
		const float t = float(k) / Points;
		OutP.Add(FVector(Drift.X * t * Height, Drift.Y * t * Height, Height * t - 2.f) + (k > 0 ? RandomDisk(Rng, 0.8f) : FVector::ZeroVector));
		R.Add(FMath::Lerp(R0, R1, t));
		C.Add(MakeColor(LerpColor(Col0, Col1, t), 0.4f * t));
	}
	AddTube(S, OutP, R, C, 5);
}
} // namespace

FProcModel ProcPlants::GrassTurf(uint32 Seed, int32 Style)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 2654435761u + 77u + uint32(Style) * 977u);
	const float Radius = 70.f;
	const int32 Blades = Style == 2 ? 200 : 165;
	float HMin = 14.f, HMax = 42.f;
	FLinearColor BaseCol(0.03f, 0.06f, 0.015f), TipCol(0.12f, 0.19f, 0.045f);
	if (Style == 1)
	{
		HMin = 16.f;
		HMax = 46.f;
		BaseCol = FLinearColor(0.08f, 0.07f, 0.03f);
		TipCol = FLinearColor(0.30f, 0.25f, 0.11f);
	}
	else if (Style == 2)
	{
		HMin = 6.f;
		HMax = 18.f;
		BaseCol = FLinearColor(0.04f, 0.055f, 0.02f);
		TipCol = FLinearColor(0.14f, 0.16f, 0.07f);
	}
	else if (Style == 3)
	{
		HMin = 10.f;
		HMax = 30.f;
	}
	// Tussocks: the height swells and dips across the patch, and it thins out at the rim so the overlap of
	// neighbouring patches doesn't show as rings.
	const float Ph1 = Rng.Range(0.f, 2.f * PI), Ph2 = Rng.Range(0.f, 2.f * PI);
	for (int32 i = 0; i < Blades; ++i)
	{
		const FVector Pos = RandomDisk(Rng, Radius);
		const float Rim = float(Pos.Size()) / Radius;
		const float Tussock = 0.8f + 0.2f * FMath::Sin(float(Pos.X) * 0.09f + Ph1) * FMath::Cos(float(Pos.Y) * 0.08f + Ph2);
		FBlade B;
		B.Base = Pos - Up * 2.f;
		B.Height = Rng.Range(HMin, HMax) * Tussock * (1.f - 0.3f * Rim * Rim);
		B.Width = Style == 2 ? Rng.Range(1.f, 1.7f) : Rng.Range(1.4f, 2.8f);
		B.Lean = Horizontal(Rng.Range(0.f, 2.f * PI));
		B.Side = RotateAround(FVector::CrossProduct(Up, B.Lean).GetSafeNormal(), Up, Rng.Range(-0.6f, 0.6f));
		B.Curve = Rng.Range(0.1f, Style == 1 ? 0.6f : 0.45f);
		B.Twist = Rng.Range(-0.5f, 0.5f);
		B.Segments = B.Height < 22.f ? 2 : 3;
		// A few blades already dead and straw-coloured, a few fresh and bright.
		const float Kind = Rng.Unit();
		FLinearColor Bc = BaseCol, Tc = TipCol;
		if (Kind < 0.07f)
		{
			Bc = FLinearColor(0.09f, 0.08f, 0.04f);
			Tc = FLinearColor(0.27f, 0.23f, 0.12f);
		}
		else if (Kind > 0.9f)
		{
			Tc = TipCol * 1.25f;
		}
		B.BaseColor = Vary(Bc, Rng, 0.15f, 0.08f);
		B.TipColor = Vary(Tc, Rng, 0.15f, 0.1f);
		B.SwayTip = 0.8f;
		AddBlade(S, B);
	}
	if (Style == 3)
	{
		// Clover among the short grass.
		const FLinearColor Clover = Vary(FLinearColor(0.035f, 0.085f, 0.03f), Rng, 0.1f, 0.05f);
		const int32 Count = Rng.RangeInt(10, 16);
		for (int32 i = 0; i < Count; ++i)
		{
			AddTrefoil(S, Rng, RandomDisk(Rng, Radius * 0.85f), Rng.Range(4.f, 10.f), Rng.Range(1.3f, 2.1f), Clover);
		}
	}
	else if (Style == 1)
	{
		// Dry grass gone to seed.
		const int32 Heads = Rng.RangeInt(4, 8);
		const FLinearColor Straw(0.33f, 0.28f, 0.14f);
		for (int32 h = 0; h < Heads; ++h)
		{
			FVector Dir;
			const FVector Head = AddStalk(S, Rng, RandomDisk(Rng, Radius * 0.7f), HMax * Rng.Range(1.1f, 1.45f), 0.5f, 0.3f, BaseCol, Straw, Dir);
			const float Len = Rng.Range(6.f, 10.f);
			const FVector Side = AnyPerpendicular(Dir);
			AddLeaf(S, Head - Dir * 2.f, Dir, Side, Len, 1.8f, Up, MakeColor(Straw * 0.9f, 1.f), MakeColor(Straw * 1.15f, 1.f));
			AddLeaf(S, Head - Dir * 2.f, Dir, RotateAround(Side, Dir, 1.57f), Len, 1.8f, Up, MakeColor(Straw * 0.9f, 1.f), MakeColor(Straw * 1.15f, 1.f));
		}
	}
	return M;
}

FProcModel ProcPlants::Weed(EProcWeedType Type, uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 3266489917u + 101u + uint32(Type) * 7919u);
	switch (Type)
	{
	case EProcWeedType::Dandelion:
	{
		const FLinearColor Leaf = Vary(FLinearColor(0.045f, 0.1f, 0.02f), Rng, 0.12f, 0.06f);
		AddRosette(S, Rng, ELeafShape::Runcinate, Rng.RangeInt(7, 11), 10.f, 19.f, 0.32f, 0.08f, 0.35f, Leaf);
		const int32 Stalks = Rng.RangeInt(1, 3);
		for (int32 i = 0; i < Stalks; ++i)
		{
			const bool bClock = Rng.Unit() < 0.3f;
			FVector Dir;
			const FVector Tip = AddStalk(S, Rng, RandomDisk(Rng, 3.f), Rng.Range(24.f, 42.f) * (bClock ? 1.15f : 1.f), 0.5f, 0.2f,
				FLinearColor(0.08f, 0.11f, 0.04f), FLinearColor(0.12f, 0.14f, 0.06f), Dir);
			if (bClock)
			{
				// A seed clock: a pale fluffy ball.
				AddBlob(S, Tip + Dir * 1.8f, FVector(2.1f, 2.1f, 2.1f), 2, MakeColor(FLinearColor(0.72f, 0.72f, 0.68f), 1.f));
			}
			else
			{
				const FVector Facing = (Dir + Up * 0.6f).GetSafeNormal();
				const FLinearColor Yellow(0.85f, 0.55f, 0.02f);
				AddBlob(S, Tip - Facing * 0.4f, FVector(0.9f, 0.9f, 0.7f), 1, MakeColor(FLinearColor(0.07f, 0.1f, 0.03f), 1.f));
				AddPetalRing(S, Rng, Tip, Facing, 20, 1.9f, 0.55f, Yellow, 0.25f);
				AddPetalRing(S, Rng, Tip + Facing * 0.3f, Facing, 13, 1.2f, 0.5f, Yellow * 1.05f, 0.6f);
				AddBlob(S, Tip + Facing * 0.5f, FVector(0.7f, 0.7f, 0.4f), 1, MakeColor(Yellow * 0.85f, 1.f));
			}
		}
		break;
	}
	case EProcWeedType::Clover:
	{
		const FLinearColor Clover = Vary(FLinearColor(0.035f, 0.085f, 0.03f), Rng, 0.1f, 0.05f);
		const int32 Count = Rng.RangeInt(12, 20);
		for (int32 i = 0; i < Count; ++i)
		{
			AddTrefoil(S, Rng, RandomDisk(Rng, 14.f), Rng.Range(6.f, 16.f), Rng.Range(1.5f, 2.3f), Clover);
		}
		const int32 Heads = Rng.RangeInt(2, 4);
		const bool bPink = Rng.Unit() < 0.35f;
		const FLinearColor Flower = bPink ? FLinearColor(0.62f, 0.22f, 0.32f) : FLinearColor(0.78f, 0.76f, 0.68f);
		for (int32 i = 0; i < Heads; ++i)
		{
			FVector Dir;
			const FVector Tip = AddStalk(S, Rng, RandomDisk(Rng, 10.f), Rng.Range(18.f, 28.f), 0.4f, 0.2f, Clover * 0.7f, Clover, Dir);
			const FVector Ball = Tip + Dir * 0.9f;
			AddBlob(S, Ball, FVector(1.f, 1.f, 1.1f), 1, MakeColor(Flower * 0.8f, 1.f));
			// Florets all round the ball.
			FLeafShapeScope Shape(ELeafShape::Lanceolate);
			for (int32 f = 0; f < 14; ++f)
			{
				const FVector Out = (RandomUnit(Rng) + Dir * 0.5f).GetSafeNormal();
				AddLeaf(S, Ball + Out * 0.5f, Out, AnyPerpendicular(Out), 1.1f, 0.4f, Out, MakeColor(Flower, 1.f), MakeColor(Flower * 1.1f, 1.f));
			}
		}
		break;
	}
	case EProcWeedType::Plantain:
	{
		const FLinearColor Dark = Vary(FLinearColor(0.035f, 0.075f, 0.02f), Rng, 0.1f, 0.05f);
		AddRosette(S, Rng, ELeafShape::Oval, Rng.RangeInt(5, 8), 9.f, 17.f, 0.5f, 0.15f, 0.5f, Dark);
		const int32 Spikes = Rng.RangeInt(2, 5);
		for (int32 i = 0; i < Spikes; ++i)
		{
			FVector Dir;
			const FVector Tip = AddStalk(S, Rng, RandomDisk(Rng, 3.f), Rng.Range(30.f, 50.f), 0.4f, 0.25f, FLinearColor(0.06f, 0.08f, 0.03f), FLinearColor(0.09f, 0.1f, 0.05f), Dir);
			// The seed spike: brown with a pale ring of flowers part way up.
			const float Len = Rng.Range(2.5f, 5.f);
			const TArray<FVector> P = { Tip - Dir * Len * 0.2f, Tip + Dir * Len * 0.5f, Tip + Dir * Len };
			const TArray<float> R = { 0.5f, 0.55f, 0.25f };
			const TArray<FColor> C = { MakeColor(FLinearColor(0.12f, 0.09f, 0.05f), 1.f), MakeColor(FLinearColor(0.32f, 0.3f, 0.22f), 1.f), MakeColor(FLinearColor(0.12f, 0.09f, 0.05f), 1.f) };
			AddTube(S, P, R, C, 5);
		}
		break;
	}
	case EProcWeedType::Thistle:
	{
		const FLinearColor Grey = Vary(FLinearColor(0.05f, 0.085f, 0.035f), Rng, 0.1f, 0.05f);
		AddRosette(S, Rng, ELeafShape::Spiny, Rng.RangeInt(5, 8), 14.f, 26.f, 0.32f, 0.15f, 0.45f, Grey);
		TArray<FVector> P;
		AddStem(S, Rng, Rng.Range(40.f, 85.f), 0.75f, 0.4f, Grey * 0.8f, Grey * 1.1f, 4, P);
		{
			// Spiny leaves up the stem, smaller higher up.
			FLeafShapeScope Shape(ELeafShape::Spiny);
			const int32 Leaves = Rng.RangeInt(5, 8);
			for (int32 l = 0; l < Leaves; ++l)
			{
				const float t = 0.15f + 0.7f * l / Leaves;
				const FVector At = FMath::Lerp(P[0], P.Last(), t);
				const FVector Out = Horizontal(l * 2.39996f + Rng.Range(-0.3f, 0.3f));
				const FVector Along = (Out + Up * Rng.Range(0.3f, 0.8f)).GetSafeNormal();
				FVector Face = FVector::CrossProduct(Along, FVector::CrossProduct(Up, Out)).GetSafeNormal();
				if (Face.Z < 0.0)
				{
					Face = -Face;
				}
				const float Len = FMath::Lerp(15.f, 6.f, t) * Rng.Range(0.85f, 1.15f);
				AddLeaf(S, At, Along, Face, Len, Len * 0.32f, (Face + Up).GetSafeNormal(), MakeColor(Grey * 0.8f, 0.3f), MakeColor(Grey * 1.05f, 0.5f));
			}
		}
		// The main flower head on top and one or two on short side branches: a green bulb with a purple tuft.
		const int32 Heads = Rng.RangeInt(1, 3);
		const FColor StemCol = MakeColor(Grey, 0.4f);
		for (int32 h = 0; h < Heads; ++h)
		{
			FVector Top = P.Last();
			FVector Dir = (P.Last() - P[P.Num() - 2]).GetSafeNormal();
			if (h > 0)
			{
				const FVector From = FMath::Lerp(P[P.Num() - 2], P.Last(), Rng.Range(0.2f, 0.7f));
				Dir = (Horizontal(Rng.Range(0.f, 2.f * PI)) * 0.7f + Up).GetSafeNormal();
				const float L = Rng.Range(7.f, 14.f);
				Top = From + Dir * L;
				const TArray<FVector> BP = { From, From + Dir * L * 0.5f, Top };
				const TArray<float> BR = { 0.4f, 0.35f, 0.3f };
				const TArray<FColor> BC = { StemCol, StemCol, StemCol };
				AddTube(S, BP, BR, BC, 4);
			}
			AddBlob(S, Top + Dir * 1.2f, FVector(1.5f, 1.5f, 1.6f), 1, MakeColor(FLinearColor(0.07f, 0.1f, 0.04f), 0.5f));
			for (int32 f = 0; f < 18; ++f)
			{
				FBlade B;
				const FVector Off = RandomDisk(Rng, 0.9f);
				B.Base = Top + Dir * 2.3f + Off;
				B.Lean = Off.IsNearlyZero() ? FVector(1, 0, 0) : Off.GetSafeNormal2D();
				B.Side = FVector::CrossProduct(Up, B.Lean).GetSafeNormal();
				B.Height = Rng.Range(1.6f, 2.6f);
				B.Width = 0.35f;
				B.Curve = Rng.Range(0.2f, 0.5f);
				B.Segments = 2;
				B.BaseColor = FLinearColor(0.3f, 0.06f, 0.3f);
				B.TipColor = FLinearColor(0.55f, 0.15f, 0.5f);
				B.SwayBase = 0.5f;
				B.SwayTip = 0.5f;
				AddBlade(S, B);
			}
		}
		break;
	}
	default: // Dock
	{
		const FLinearColor Leaf = Vary(FLinearColor(0.045f, 0.085f, 0.022f), Rng, 0.12f, 0.06f);
		AddRosette(S, Rng, ELeafShape::Lanceolate, Rng.RangeInt(5, 7), 18.f, 32.f, 0.28f, 0.25f, 0.65f, Leaf);
		const FLinearColor StemA(0.09f, 0.08f, 0.03f), StemB(0.18f, 0.07f, 0.03f);
		TArray<FVector> P;
		AddStem(S, Rng, Rng.Range(55.f, 100.f), 0.8f, 0.3f, StemA, StemB, 5, P);
		// Clusters of rusty seeds up the top of the stem and its side branches.
		auto Seeds = [&](const FVector& From, const FVector& To, int32 Count)
		{
			for (int32 i = 0; i < Count; ++i)
			{
				const FVector At = FMath::Lerp(From, To, double(Rng.Unit())) + RandomUnit(Rng) * 0.7f;
				const FLinearColor Col = Rng.Unit() < 0.5f ? FLinearColor(0.24f, 0.08f, 0.03f) : FLinearColor(0.32f, 0.15f, 0.05f);
				const float R = Rng.Range(0.45f, 0.7f);
				AddBlob(S, At, FVector(R, R, R), 0, MakeColor(Col, 0.6f));
			}
		};
		Seeds(P[3], P[5], 26);
		const int32 Branches = Rng.RangeInt(3, 5);
		const FColor BranchCol = MakeColor(StemB, 0.5f);
		for (int32 b = 0; b < Branches; ++b)
		{
			const FVector From = FMath::Lerp(P[2], P[4], double(Rng.Unit()));
			const FVector Dir = (Horizontal(Rng.Range(0.f, 2.f * PI)) * 0.55f + Up).GetSafeNormal();
			const float L = Rng.Range(10.f, 20.f);
			const TArray<FVector> BP = { From, From + Dir * L };
			const TArray<float> BR = { 0.35f, 0.2f };
			const TArray<FColor> BC = { BranchCol, BranchCol };
			AddTube(S, BP, BR, BC, 4);
			Seeds(From + Dir * L * 0.3f, From + Dir * L, 12);
		}
		// Two or three smaller leaves low on the stem.
		FLeafShapeScope Shape(ELeafShape::Lanceolate);
		const int32 Leaves = Rng.RangeInt(2, 3);
		for (int32 l = 0; l < Leaves; ++l)
		{
			const FVector At = FMath::Lerp(P[0], P[2], double(0.3f + 0.3f * l));
			const FVector Out = Horizontal(l * 2.39996f + Rng.Range(0.f, 1.f));
			const FVector Along = (Out + Up * 0.7f).GetSafeNormal();
			FVector Face = FVector::CrossProduct(Along, FVector::CrossProduct(Up, Out)).GetSafeNormal();
			if (Face.Z < 0.0)
			{
				Face = -Face;
			}
			const float Len = Rng.Range(9.f, 15.f);
			AddLeaf(S, At, Along, Face, Len, Len * 0.28f, (Face + Up).GetSafeNormal(), MakeColor(Leaf * 0.8f, 0.3f), MakeColor(Leaf, 0.5f));
		}
		break;
	}
	}
	return M;
}

FProcModel ProcPlants::FieldStone(uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FProcRandom Rng(Seed * 2654435761u + 4049u);
	FProcNoise Noise(int32(Seed & 0x7FFFFFFF) + 4111);
	const FIcoMesh Ico = MakeIcosphere(3);
	// 0 speckled grey granite, 1 brown flint broken into facets, 2 pale limestone with yellow lichen.
	const int32 Kind = int32(Seed % 3u);
	static const FLinearColor Bases[] = { FLinearColor(0.17f, 0.16f, 0.15f), FLinearColor(0.15f, 0.11f, 0.075f), FLinearColor(0.25f, 0.24f, 0.21f) };
	FRawMesh Raw;
	auto AddStone = [&](const FVector& Offset, float Size)
	{
		const FVector Scale = FVector(Rng.Range(1.f, 1.5f), Rng.Range(0.75f, 1.1f), Rng.Range(0.5f, 0.85f)) * Size;
		TArray<FVector> Pos;
		CarveBoulder(Rng, Noise, Ico, Scale, Kind == 1 ? Rng.RangeInt(4, 6) : Rng.RangeInt(2, 4), Kind == 1 ? 0.45f : 0.6f, Kind == 1 ? 0.85f : 0.5f, 0.18f, Pos);
		const FLinearColor Base = Vary(Bases[Kind], Rng, 0.12f, 0.05f);
		const FQuat Yaw(Up, Rng.Range(0.f, 2.f * PI));
		const int32 First = Raw.P.Num();
		for (int32 i = 0; i < Pos.Num(); ++i)
		{
			const FVector& V = Ico.V[i];
			FLinearColor C = Base * (0.85f + 0.3f * Noise.Noise3(V.X * 4.0, V.Y * 4.0, V.Z * 4.0 + 7.0));
			const float r = Rng.Unit();
			if (Kind == 0 && r < 0.12f)
			{
				C = FLinearColor(0.05f, 0.05f, 0.055f);
			}
			else if (Kind == 0 && r > 0.93f)
			{
				C = FLinearColor(0.3f, 0.29f, 0.27f);
			}
			// Lichen and moss on top.
			if (V.Z > 0.3f && Noise.Noise3(V.X * 5.0 + 3.0, V.Y * 5.0, V.Z * 5.0) > 0.3f)
			{
				C = LerpColor(C, Kind == 2 ? FLinearColor(0.32f, 0.26f, 0.07f) : FLinearColor(0.07f, 0.1f, 0.03f), 0.65f);
			}
			Raw.Add(Offset + Yaw.RotateVector(Pos[i]), MakeColor(C, 0.f));
		}
		for (const FIntVector& T : Ico.T)
		{
			Raw.T.Add(FIntVector(First + T.X, First + T.Y, First + T.Z));
		}
	};
	const float Size = Rng.Range(6.f, 22.f);
	AddStone(FVector::ZeroVector, Size);
	if (Rng.Unit() < 0.4f)
	{
		AddStone(Horizontal(Rng.Range(0.f, 2.f * PI)) * Size * Rng.Range(1.4f, 1.9f), Size * Rng.Range(0.35f, 0.6f));
	}
	// Texture detail to suit a small stone (the rock material is made for boulders).
	Raw.Emit(M.Sections[0], 0.06f);
	return M;
}
