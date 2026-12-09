#include "ProcPirate.h"

#if WITH_EDITOR

#include "ReferenceSkeleton.h"
#include "Async/ParallelFor.h"
#include "HAL/PlatformTime.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogProcPirate, Log, All);

// Conventions: component space of the mannequin, centimetres, Z up. "Left", "Fwd" and "Up" are the character's
// own directions, found from its bones. A triangle's front face is the side (C-A)x(B-A) points to (Unreal's winding).

namespace ProcPirate
{
namespace
{
using FV = FVector3f;

// ---------------------------------------------------------------------------------------------------------
// Distance functions (after Inigo Quilez)
// ---------------------------------------------------------------------------------------------------------

float Saturate(float X)
{
	return FMath::Clamp(X, 0.f, 1.f);
}

float SmoothStep(float A, float B, float X)
{
	const float T = Saturate((X - A) / (B - A));
	return T * T * (3.f - 2.f * T);
}

/** Polynomial smooth minimum: the union of two shapes, filleted over a band K wide. */
float SMin(float A, float B, float K)
{
	if (K <= 0.f)
	{
		return FMath::Min(A, B);
	}
	const float H = FMath::Max(K - FMath::Abs(A - B), 0.f) / K;
	return FMath::Min(A, B) - H * H * K * 0.25f;
}

float SMax(float A, float B, float K)
{
	return -SMin(-A, -B, K);
}

/** A capsule whose radius goes from R1 at A to R2 at B. */
float RoundCone(const FV& P, const FV& A, const FV& B, float R1, float R2)
{
	const FV BA = B - A;
	const float L2 = BA | BA;
	const float RR = R1 - R2;
	const float A2 = L2 - RR * RR;
	if (L2 < 1e-6f || A2 < 1e-4f)
	{
		return FMath::Min((P - A).Size() - R1, (P - B).Size() - R2);
	}
	const float IL2 = 1.f / L2;
	const FV PA = P - A;
	const float Y = PA | BA;
	const float Z = Y - L2;
	const FV XV = PA * L2 - BA * Y;
	const float X2 = XV | XV;
	const float Y2 = Y * Y * L2;
	const float Z2 = Z * Z * L2;
	const float K = FMath::Sign(RR) * RR * RR * X2;
	if (FMath::Sign(Z) * A2 * Z2 > K)
	{
		return FMath::Sqrt(X2 + Z2) * IL2 - R2;
	}
	if (FMath::Sign(Y) * A2 * Y2 < K)
	{
		return FMath::Sqrt(X2 + Y2) * IL2 - R1;
	}
	return (FMath::Sqrt(X2 * A2 * IL2) + Y * RR) * IL2 - R1;
}

/** Ellipsoid with radii R round the origin (a close bound, not exact). */
float Ellipsoid(const FV& L, const FV& R)
{
	const FV Q(L.X / R.X, L.Y / R.Y, L.Z / R.Z);
	const float K0 = Q.Size();
	const FV Q2(Q.X / R.X, Q.Y / R.Y, Q.Z / R.Z);
	const float K1 = Q2.Size();
	if (K1 < 1e-6f)
	{
		return -FMath::Min3(R.X, R.Y, R.Z);
	}
	return K0 * (K0 - 1.f) / K1;
}

float RoundBox(const FV& L, const FV& Half, float Round)
{
	const FV Q(FMath::Abs(L.X) - Half.X + Round, FMath::Abs(L.Y) - Half.Y + Round, FMath::Abs(L.Z) - Half.Z + Round);
	const FV M(FMath::Max(Q.X, 0.f), FMath::Max(Q.Y, 0.f), FMath::Max(Q.Z, 0.f));
	return M.Size() + FMath::Min(FMath::Max3(Q.X, Q.Y, Q.Z), 0.f) - Round;
}

/** 2D equilateral triangle with a corner towards +Y; R is half its side. */
float Triangle2D(float X, float Y, float R)
{
	const float K = FMath::Sqrt(3.f);
	X = FMath::Abs(X) - R;
	Y = Y + R / K;
	if (X + K * Y > 0.f)
	{
		const float NX = (X - K * Y) * 0.5f;
		const float NY = (-K * X - Y) * 0.5f;
		X = NX;
		Y = NY;
	}
	X -= FMath::Clamp(X, -2.f * R, 0.f);
	return -FMath::Sqrt(X * X + Y * Y) * FMath::Sign(Y);
}

float Segment2D(float X, float Y, float AX, float AY, float BX, float BY)
{
	const float PX = X - AX, PY = Y - AY, DX = BX - AX, DY = BY - AY;
	const float H = Saturate((PX * DX + PY * DY) / (DX * DX + DY * DY));
	return FMath::Sqrt(FMath::Square(PX - DX * H) + FMath::Square(PY - DY * H));
}

float Hash(int32 X, int32 Y, int32 Z)
{
	uint32 H = uint32(X) * 73856093u ^ uint32(Y) * 19349663u ^ uint32(Z) * 83492791u;
	H ^= H >> 13;
	H *= 0x5bd1e995u;
	H ^= H >> 15;
	return float(H & 0xFFFFFFu) / float(0xFFFFFF);
}

/** Smooth value noise in [0, 1]. */
float Noise(const FV& P)
{
	const int32 X = FMath::FloorToInt(P.X), Y = FMath::FloorToInt(P.Y), Z = FMath::FloorToInt(P.Z);
	const float FX = P.X - X, FY = P.Y - Y, FZ = P.Z - Z;
	const float UX = FX * FX * (3.f - 2.f * FX), UY = FY * FY * (3.f - 2.f * FY), UZ = FZ * FZ * (3.f - 2.f * FZ);
	auto L = [](float A, float B, float T) { return A + (B - A) * T; };
	const float A = L(L(Hash(X, Y, Z), Hash(X + 1, Y, Z), UX), L(Hash(X, Y + 1, Z), Hash(X + 1, Y + 1, Z), UX), UY);
	const float B = L(L(Hash(X, Y, Z + 1), Hash(X + 1, Y, Z + 1), UX), L(Hash(X, Y + 1, Z + 1), Hash(X + 1, Y + 1, Z + 1), UX), UY);
	return L(A, B, UZ);
}

float Fbm(const FV& P, int32 Octaves)
{
	float Sum = 0.f, Amp = 0.5f, Norm = 0.f;
	FV Q = P;
	for (int32 i = 0; i < Octaves; ++i)
	{
		Sum += Noise(Q) * Amp;
		Norm += Amp;
		Amp *= 0.5f;
		Q = Q * 2.03f + FV(17.1f, 3.7f, 9.2f);
	}
	return Sum / Norm;
}

// ---------------------------------------------------------------------------------------------------------
// Parts
// ---------------------------------------------------------------------------------------------------------

/** Skinning groups: a point blends only the bones of shapes in its nearest shape's group, or the group's parent or children. */
enum EGroup : uint8
{
	GPelvis, GChest, GNeck, GHead, GArmL, GArmR, GHandL, GHandR, GLegL, GLegR,
	GFingerL0, GFingerR0 = GFingerL0 + 5, GNum = GFingerR0 + 5
};

uint8 GroupParent(uint8 G)
{
	switch (G)
	{
	case GChest: return 255;
	case GPelvis: return GChest;
	case GNeck: return GChest;
	case GHead: return GNeck;
	case GArmL: return GChest;
	case GArmR: return GChest;
	case GHandL: return GArmL;
	case GHandR: return GArmR;
	case GLegL: return GPelvis;
	case GLegR: return GPelvis;
	default: return G < GFingerR0 ? uint8(GHandL) : uint8(GHandR);
	}
}

bool Compatible(uint8 A, uint8 B)
{
	return A == B || GroupParent(A) == B || GroupParent(B) == A;
}

/** What a surface is made of (picks its colour and material). */
enum ETag : uint8
{
	TSkin, TLips, TShirt, TTrousers, TBoot, TSole, TCoat, TCuff, TLining, TGold, TLeather, TBlack, TFelt, THair,
	TEye, TSteel, TWood, TRibbon, TBone, TBraid, TNail, TScarf
};

FColor Code(uint8 R, uint8 G, uint8 B, float Rough, bool bMetal = false)
{
	const uint8 A = uint8(FMath::RoundToInt(Saturate(Rough) * 127.f) + (bMetal ? 128 : 0));
	return FColor(R, G, B, A);
}

FColor TagColor(uint8 Tag)
{
	switch (Tag)
	{
	case TSkin: return Code(206, 148, 112, 0.55f);
	case TLips: return Code(158, 88, 78, 0.45f);
	case TShirt: return Code(226, 218, 196, 0.85f);
	case TTrousers: return Code(66, 50, 42, 0.85f);
	case TBoot: return Code(40, 28, 22, 0.38f);
	case TSole: return Code(24, 19, 17, 0.75f);
	case TCoat: return Code(126, 20, 24, 0.75f);
	case TCuff: return Code(26, 32, 58, 0.7f);
	case TLining: return Code(150, 112, 52, 0.45f);
	case TGold: return Code(224, 172, 68, 0.32f, true);
	case TLeather: return Code(86, 52, 30, 0.55f);
	case TBlack: return Code(20, 19, 20, 0.5f);
	case TFelt: return Code(30, 28, 30, 0.85f);
	case THair: return Code(36, 27, 21, 0.65f);
	case TEye: return Code(236, 230, 220, 0.15f);
	case TSteel: return Code(178, 180, 186, 0.3f, true);
	case TWood: return Code(66, 38, 22, 0.6f);
	case TRibbon: return Code(140, 24, 30, 0.6f);
	case TBone: return Code(232, 226, 204, 0.6f);
	case TBraid: return Code(214, 162, 62, 0.4f, true);
	case TNail: return Code(198, 150, 134, 0.3f);
	case TScarf: return Code(30, 38, 70, 0.8f);
	default: return Code(255, 0, 255, 0.5f);
	}
}

/** The material's surface detail for a tag (see M_OW_Pirate): 0 smooth, 1 skin, 2 wool, 3 cotton, 4 leather, 5 felt,
 *  6 hair, 7 satin, 8 metal, 9 braid, 10 wood. */
uint8 TagSurface(uint8 Tag)
{
	switch (Tag)
	{
	case TSkin: case TLips: return 1;
	case TCoat: case TCuff: return 2;
	case TShirt: case TTrousers: case TScarf: return 3;
	case TBoot: case TSole: case TLeather: case TBlack: return 4;
	case TFelt: return 5;
	case THair: return 6;
	case TLining: case TRibbon: return 7;
	case TGold: case TSteel: return 8;
	case TBraid: return 9;
	case TWood: return 10;
	default: return 0;
	}
}

/** Blends two colours, keeping the first one's material code. */
FColor Mix(const FColor& A, const FColor& B, float T)
{
	T = Saturate(T);
	return FColor(uint8(FMath::RoundToInt(FMath::Lerp(float(A.R), float(B.R), T))), uint8(FMath::RoundToInt(FMath::Lerp(float(A.G), float(B.G), T))),
		uint8(FMath::RoundToInt(FMath::Lerp(float(A.B), float(B.B), T))), A.A);
}

/** Weathered skin: a little blotchy and sunburnt. */
FColor SkinColor(const FV& P)
{
	return Mix(TagColor(TSkin), Code(188, 118, 92, 0.55f), 0.45f * Noise(P * 0.45f) + 0.2f * Noise(P * 1.7f));
}

/** A soft groove (positive: into the surface), Width wide round Dist = 0. */
float Groove(float Dist, float Width, float Depth)
{
	return Depth * FMath::Exp(-FMath::Square(Dist / Width));
}

struct FFrame
{
	FV O = FV::ZeroVector;
	FV X = FV(1, 0, 0);
	FV Y = FV(0, 1, 0);
	FV Z = FV(0, 0, 1);

	FV Local(const FV& P) const
	{
		const FV D = P - O;
		return FV(D | X, D | Y, D | Z);
	}
	FV World(const FV& L) const
	{
		return O + X * L.X + Y * L.Y + Z * L.Z;
	}
};

/** A frame whose X runs from A to B. */
FFrame AlongFrame(const FV& Origin, const FV& A, const FV& B)
{
	FFrame F;
	F.O = Origin;
	F.X = (B - A).GetSafeNormal();
	const FV Ref = FMath::Abs(F.X.Z) < 0.9f ? FV(0, 0, 1) : FV(0, 1, 0);
	F.Y = (Ref ^ F.X).GetSafeNormal();
	F.Z = F.X ^ F.Y;
	return F;
}

/** A frame whose Z is the given normal. */
FFrame NormalFrame(const FV& Origin, const FV& N)
{
	FFrame F;
	F.O = Origin;
	F.Z = N.GetSafeNormal();
	const FV Ref = FMath::Abs(F.Z.Z) < 0.9f ? FV(0, 0, 1) : FV(0, 1, 0);
	F.X = (Ref ^ F.Z).GetSafeNormal();
	F.Y = F.Z ^ F.X;
	return F;
}

enum class EShape : uint8
{
	Cone,
	Ellipsoid,
	Box,
	Torus
};

struct FPrim
{
	EShape Shape = EShape::Cone;
	FV A = FV::ZeroVector, B = FV::ZeroVector;
	float R1 = 1.f, R2 = 1.f;           // cone radii at A and B; torus: ring radius and tube radius (ring in the frame's XY plane)
	FFrame F;
	FV Size = FV(1.f);                  // ellipsoid radii, box half size
	float Round = 0.f;
	float K = 0.f;                      // smooth union (or cut) band
	bool bCut = false;
	uint8 Tag = TSkin;
	int32 Bone = INDEX_NONE;            // skinning (shapes of the rig only)
	uint8 Group = GChest;
	float Soft = 3.f;                   // how far (cm) weights fade past the nearest shape
	FV BC = FV::ZeroVector;             // bounding sphere
	float BR = 0.f;

	float Eval(const FV& P) const
	{
		switch (Shape)
		{
		case EShape::Cone: return RoundCone(P, A, B, R1, R2);
		case EShape::Ellipsoid: return Ellipsoid(F.Local(P), Size);
		case EShape::Box: return RoundBox(F.Local(P), Size, Round);
		case EShape::Torus:
		{
			const FV L = F.Local(P);
			const float Q = FMath::Sqrt(L.X * L.X + L.Y * L.Y) - R1;
			return FMath::Sqrt(Q * Q + L.Z * L.Z) - R2;
		}
		}
		return 1e9f;
	}
	void UpdateBounds()
	{
		switch (Shape)
		{
		case EShape::Cone: BC = (A + B) * 0.5f; BR = (B - A).Size() * 0.5f + FMath::Max(R1, R2); break;
		case EShape::Ellipsoid: BC = F.O; BR = Size.GetMax(); break;
		case EShape::Box: BC = F.O; BR = Size.Size(); break;
		case EShape::Torus: BC = F.O; BR = R1 + R2; break;
		}
	}
	FPrim& Rig(int32 InBone, uint8 InGroup, float InSoft)
	{
		Bone = InBone;
		Group = InGroup;
		Soft = InSoft;
		return *this;
	}
	FPrim& Cut()
	{
		bCut = true;
		return *this;
	}
	FPrim& WithTag(uint8 InTag)
	{
		Tag = InTag;
		return *this;
	}
};

FPrim Cone(const FV& A, const FV& B, float R1, float R2, float K, uint8 Tag)
{
	FPrim P;
	P.Shape = EShape::Cone;
	P.A = A;
	P.B = B;
	P.R1 = R1;
	P.R2 = R2;
	P.K = K;
	P.Tag = Tag;
	P.UpdateBounds();
	return P;
}

FPrim Ell(const FFrame& F, const FV& Radii, float K, uint8 Tag)
{
	FPrim P;
	P.Shape = EShape::Ellipsoid;
	P.F = F;
	P.Size = Radii;
	P.K = K;
	P.Tag = Tag;
	P.UpdateBounds();
	return P;
}

FPrim Box(const FFrame& F, const FV& Half, float Round, float K, uint8 Tag)
{
	FPrim P;
	P.Shape = EShape::Box;
	P.F = F;
	P.Size = Half;
	P.Round = Round;
	P.K = K;
	P.Tag = Tag;
	P.UpdateBounds();
	return P;
}

FPrim Torus(const FFrame& F, float Ring, float Tube, float K, uint8 Tag)
{
	FPrim P;
	P.Shape = EShape::Torus;
	P.F = F;
	P.R1 = Ring;
	P.R2 = Tube;
	P.K = K;
	P.Tag = Tag;
	P.UpdateBounds();
	return P;
}

/** An ellipsoid lying along A-B, centred at T of the way, HalfLen long each way and R1 x R2 across. */
FPrim Spindle(const FV& A, const FV& B, float T, float HalfLen, float R1, float R2, float K, uint8 Tag)
{
	return Ell(AlongFrame(FMath::Lerp(A, B, T), A, B), FV(HalfLen, R1, R2), K, Tag);
}

/** The union (and cuts) of a list of shapes, in order: a cut carves everything before it. */
float EvalPrims(const TArray<FPrim>& Prims, const FV& P, uint8* OutTag = nullptr)
{
	float D = 1e9f;
	float Best = 1e9f;
	uint8 Tag = TSkin;
	for (const FPrim& Pr : Prims)
	{
		const float SphereD = (P - Pr.BC).Size() - Pr.BR;
		if (Pr.bCut)
		{
			if (SphereD > Pr.K - D)
			{
				continue;
			}
			D = SMax(D, -Pr.Eval(P), Pr.K);
		}
		else
		{
			if (SphereD > D + Pr.K && SphereD > Best)
			{
				continue;
			}
			const float Dp = Pr.Eval(P);
			if (Dp < Best)
			{
				Best = Dp;
				Tag = Pr.Tag;
			}
			D = SMin(D, Dp, Pr.K);
		}
	}
	if (OutTag)
	{
		*OutTag = Tag;
	}
	return D;
}

/** Bone weights of one vertex while it is being worked out. */
struct FSkin
{
	int32 Bone[8];
	float W[8];
	int32 Num = 0;

	void Add(int32 B, float Wt)
	{
		if (B == INDEX_NONE || Wt <= 0.f)
		{
			return;
		}
		for (int32 i = 0; i < Num; ++i)
		{
			if (Bone[i] == B)
			{
				W[i] += Wt;
				return;
			}
		}
		if (Num < 8)
		{
			Bone[Num] = B;
			W[Num] = Wt;
			++Num;
			return;
		}
		int32 Min = 0;
		for (int32 i = 1; i < Num; ++i)
		{
			Min = W[i] < W[Min] ? i : Min;
		}
		if (Wt > W[Min])
		{
			Bone[Min] = B;
			W[Min] = Wt;
		}
	}
	void Blend(const FSkin& Other, float T)
	{
		for (int32 i = 0; i < Num; ++i)
		{
			W[i] *= 1.f - T;
		}
		for (int32 i = 0; i < Other.Num; ++i)
		{
			Add(Other.Bone[i], Other.W[i] * T);
		}
	}
	/** Keeps the strongest four, drops the faint ones and normalizes. */
	void Finish()
	{
		for (int32 i = 1; i < Num; ++i)
		{
			for (int32 j = i; j > 0 && W[j] > W[j - 1]; --j)
			{
				Swap(W[j], W[j - 1]);
				Swap(Bone[j], Bone[j - 1]);
			}
		}
		Num = FMath::Min(Num, FMesh::MaxInfluences);
		float Sum = 0.f;
		for (int32 i = 0; i < Num; ++i)
		{
			Sum += W[i];
		}
		int32 Kept = 0;
		for (int32 i = 0; i < Num; ++i)
		{
			if (W[i] >= Sum * 0.04f)
			{
				Bone[Kept] = Bone[i];
				W[Kept] = W[i];
				++Kept;
			}
		}
		Num = Kept;
		Sum = 0.f;
		for (int32 i = 0; i < Num; ++i)
		{
			Sum += W[i];
		}
		for (int32 i = 0; i < Num; ++i)
		{
			W[i] /= Sum;
		}
	}
	static FSkin Rigid(int32 B)
	{
		FSkin S;
		S.Add(B, 1.f);
		return S;
	}
};

/** Every shape that belongs to a bone; a point's weights come from the shapes nearest it. */
struct FRig
{
	TArray<FPrim> Prims;

	/** Exclude: a mask of groups (1 << group) to leave out. */
	void Weights(const FV& P, FSkin& Out, uint32 Exclude = 0) const
	{
		TArray<float, TInlineAllocator<192>> D;
		D.SetNumUninitialized(Prims.Num());
		int32 Near = 0;
		float Best = TNumericLimits<float>::Max();
		for (int32 i = 0; i < Prims.Num(); ++i)
		{
			D[i] = (Exclude & (1u << Prims[i].Group)) ? TNumericLimits<float>::Max() : Prims[i].Eval(P);
			if (D[i] < Best)
			{
				Best = D[i];
				Near = i;
			}
		}
		const uint8 G = Prims[Near].Group;
		for (int32 i = 0; i < Prims.Num(); ++i)
		{
			if (!Compatible(G, Prims[i].Group) || (Exclude & (1u << Prims[i].Group)))
			{
				continue;
			}
			// Gaussian falloff: a broad blend across a joint, little leaking further off.
			const float X = (D[i] - Best) / Prims[i].Soft;
			if (X < 3.f)
			{
				Out.Add(Prims[i].Bone, FMath::Exp(-X * X));
			}
		}
		Out.Finish();
	}
};

struct FPiece
{
	FString Name;
	float Cell = 1.f;
	TArray<FPrim> Prims;
	/** Reshapes the prims' distance (displacement, extra shapes, cuts); may change the tag. */
	TFunction<float(const FV& P, float D, uint8& Tag)> Shape;
	/** Used instead of the prims when set. */
	TFunction<float(const FV& P, uint8& Tag)> Sdf;
	/** Colour for a surface point (default: the tag's colour); may change the tag (what the surface is made of). */
	TFunction<FColor(const FV& P, const FV& N, uint8& Tag)> Paint;
	/** Skinning (default: the rig's weights at the point). */
	TFunction<void(const FV& P, FSkin& W)> Skin;
	/** Sampling box (default: the prims' bounds plus Margin). */
	FBox3f Box = FBox3f(ForceInit);
	float Margin = 1.5f;
	/** Bump the colour with a little noise (cloth, hair). */
	float ColorNoise = 0.06f;
	/** Triangles to simplify the piece down to (0: keep them all). */
	int32 Budget = 0;
	/** How deep inside other parts a surface must lie to be dropped. */
	float BuryDepth = 0.6f;

	float Eval(const FV& P, uint8& Tag) const
	{
		Tag = TSkin;
		float D = Sdf ? Sdf(P, Tag) : EvalPrims(Prims, P, &Tag);
		if (Shape)
		{
			D = Shape(P, D, Tag);
		}
		return D;
	}
	float Eval(const FV& P) const
	{
		uint8 Tag;
		return Eval(P, Tag);
	}
	FV Grad(const FV& P, float E) const
	{
		return FV(Eval(P + FV(E, 0, 0)) - Eval(P - FV(E, 0, 0)), Eval(P + FV(0, E, 0)) - Eval(P - FV(0, E, 0)),
			Eval(P + FV(0, 0, E)) - Eval(P - FV(0, 0, E))) / (2.f * E);
	}
	FBox3f Bounds() const
	{
		if (Box.IsValid)
		{
			return Box;
		}
		FBox3f B(ForceInit);
		for (const FPrim& Pr : Prims)
		{
			if (!Pr.bCut)
			{
				B += FBox3f(Pr.BC - FV(Pr.BR), Pr.BC + FV(Pr.BR));
			}
		}
		return B.ExpandBy(Margin);
	}
};

// ---------------------------------------------------------------------------------------------------------
// Surface nets
// ---------------------------------------------------------------------------------------------------------

struct FPieceMesh
{
	TArray<FV> P;
	TArray<FV> N;
	TArray<uint8> Tag;
	TArray<uint32> Idx;
};

/** Drops loose fragments (from displacement noise, or left when buried surfaces go) smaller than 0.25% of the part. */
void DropSpecks(FPieceMesh& Out)
{
	TArray<int32> Parent;
	Parent.SetNumUninitialized(Out.P.Num());
	for (int32 i = 0; i < Parent.Num(); ++i)
	{
		Parent[i] = i;
	}
	auto Find = [&](int32 X)
	{
		while (Parent[X] != X)
		{
			Parent[X] = Parent[Parent[X]];
			X = Parent[X];
		}
		return X;
	};
	for (int32 t = 0; t < Out.Idx.Num(); t += 3)
	{
		const int32 A = Find(int32(Out.Idx[t]));
		Parent[Find(int32(Out.Idx[t + 1]))] = A;
		Parent[Find(int32(Out.Idx[t + 2]))] = A;
	}
	TMap<int32, int32> CompSize;
	for (int32 t = 0; t < Out.Idx.Num(); t += 3)
	{
		CompSize.FindOrAdd(Find(int32(Out.Idx[t])))++;
	}
	const int32 MinTris = FMath::Max(40, Out.Idx.Num() / 3 / 400);
	TArray<uint32> Kept;
	Kept.Reserve(Out.Idx.Num());
	for (int32 t = 0; t < Out.Idx.Num(); t += 3)
	{
		if (CompSize[Find(int32(Out.Idx[t]))] >= MinTris)
		{
			Kept.Append(&Out.Idx[t], 3);
		}
	}
	Out.Idx = MoveTemp(Kept);
}

void Polygonize(const FPiece& Pc, FPieceMesh& Out)
{
	const FBox3f Box = Pc.Bounds();
	const float H = Pc.Cell;
	const FV Org = Box.Min - FV(H);
	const FV Size = Box.GetSize() + FV(2.f * H);
	const int32 NX = FMath::CeilToInt(Size.X / H) + 1;
	const int32 NY = FMath::CeilToInt(Size.Y / H) + 1;
	const int32 NZ = FMath::CeilToInt(Size.Z / H) + 1;
	const int64 Total = int64(NX) * NY * NZ;
	if (Total > 60000000)
	{
		UE_LOG(LogProcPirate, Error, TEXT("%s: grid %dx%dx%d is too big"), *Pc.Name, NX, NY, NZ);
		return;
	}
	auto GI = [&](int32 X, int32 Y, int32 Z) { return (int64(Z) * NY + Y) * NX + X; };
	TArray<float> F;
	F.SetNumUninitialized(Total);
	ParallelFor(NZ, [&](int32 Z)
	{
		for (int32 Y = 0; Y < NY; ++Y)
		{
			for (int32 X = 0; X < NX; ++X)
			{
				float D = Pc.Eval(Org + FV(X * H, Y * H, Z * H));
				// The outer layer is always outside, so every surface closes inside the box.
				if (X == 0 || Y == 0 || Z == 0 || X == NX - 1 || Y == NY - 1 || Z == NZ - 1)
				{
					D = FMath::Max(D, 0.5f * H);
				}
				F[GI(X, Y, Z)] = D;
			}
		}
	});

	// One vertex in every cell the surface passes through, at the mean of its edge crossings.
	const int32 CX = NX - 1, CY = NY - 1, CZ = NZ - 1;
	auto CI = [&](int32 X, int32 Y, int32 Z) { return (int64(Z) * CY + Y) * CX + X; };
	TArray<int32> CellVert;
	CellVert.Init(INDEX_NONE, int64(CX) * CY * CZ);
	static const int32 EdgeA[12] = { 0, 2, 4, 6, 0, 1, 4, 5, 0, 1, 2, 3 };
	static const int32 EdgeB[12] = { 1, 3, 5, 7, 2, 3, 6, 7, 4, 5, 6, 7 };
	TArray<FV> CellMin;
	for (int32 Z = 0; Z < CZ; ++Z)
	{
		for (int32 Y = 0; Y < CY; ++Y)
		{
			for (int32 X = 0; X < CX; ++X)
			{
				float V[8];
				int32 Mask = 0;
				for (int32 c = 0; c < 8; ++c)
				{
					V[c] = F[GI(X + (c & 1), Y + ((c >> 1) & 1), Z + ((c >> 2) & 1))];
					Mask |= V[c] < 0.f ? (1 << c) : 0;
				}
				if (Mask == 0 || Mask == 255)
				{
					continue;
				}
				FV Sum = FV::ZeroVector;
				int32 Count = 0;
				for (int32 e = 0; e < 12; ++e)
				{
					const int32 A = EdgeA[e], B = EdgeB[e];
					if ((V[A] < 0.f) != (V[B] < 0.f))
					{
						const float T = V[A] / (V[A] - V[B]);
						const FV PA(float(A & 1), float((A >> 1) & 1), float((A >> 2) & 1));
						const FV PB(float(B & 1), float((B >> 1) & 1), float((B >> 2) & 1));
						Sum += PA + (PB - PA) * T;
						++Count;
					}
				}
				const FV Cell = Org + FV(X * H, Y * H, Z * H);
				CellVert[CI(X, Y, Z)] = Out.P.Add(Cell + Sum / float(Count) * H);
				CellMin.Add(Cell);
			}
		}
	}

	// Pull each vertex onto the surface (staying near its cell) and take the gradient as its normal.
	Out.N.SetNumUninitialized(Out.P.Num());
	Out.Tag.SetNumUninitialized(Out.P.Num());
	ParallelFor(Out.P.Num(), [&](int32 i)
	{
		FV P = Out.P[i];
		const FV Lo = CellMin[i] - FV(0.3f * H), Hi = CellMin[i] + FV(1.3f * H);
		for (int32 It = 0; It < 2; ++It)
		{
			const float D = Pc.Eval(P);
			const FV G = Pc.Grad(P, 0.1f * H);
			const float G2 = G.SizeSquared();
			if (G2 < 1e-8f)
			{
				break;
			}
			P -= G * (D / G2);
			P = FV(FMath::Clamp(P.X, Lo.X, Hi.X), FMath::Clamp(P.Y, Lo.Y, Hi.Y), FMath::Clamp(P.Z, Lo.Z, Hi.Z));
		}
		Out.P[i] = P;
		FV N = Pc.Grad(P, 0.25f * H);
		Out.N[i] = N.GetSafeNormal(1e-8f, FV(0, 0, 1));
		uint8 Tag;
		Pc.Eval(P, Tag);
		Out.Tag[i] = Tag;
	});

	// A quad across every grid edge the surface crosses, joining the four cells round it.
	auto Emit = [&](int32 A, int32 B, int32 C, int32 D, const FV& Outward)
	{
		const FV& PA = Out.P[A];
		const FV& PB = Out.P[B];
		const FV& PC = Out.P[C];
		const FV& PD = Out.P[D];
		int32 T[6];
		if ((PA - PC).SizeSquared() <= (PB - PD).SizeSquared())
		{
			T[0] = A; T[1] = B; T[2] = C; T[3] = A; T[4] = C; T[5] = D;
		}
		else
		{
			T[0] = A; T[1] = B; T[2] = D; T[3] = B; T[4] = C; T[5] = D;
		}
		for (int32 t = 0; t < 6; t += 3)
		{
			int32 I0 = T[t], I1 = T[t + 1], I2 = T[t + 2];
			const FV Nf = (Out.P[I2] - Out.P[I0]) ^ (Out.P[I1] - Out.P[I0]);
			if (Nf.SizeSquared() < 1e-10f)
			{
				continue;
			}
			if ((Nf | Outward) < 0.f)
			{
				Swap(I1, I2);
			}
			Out.Idx.Add(I0);
			Out.Idx.Add(I1);
			Out.Idx.Add(I2);
		}
	};
	for (int32 Z = 0; Z < NZ; ++Z)
	{
		for (int32 Y = 0; Y < NY; ++Y)
		{
			for (int32 X = 0; X < NX; ++X)
			{
				const float F0 = F[GI(X, Y, Z)];
				const bool bIn = F0 < 0.f;
				const float S = bIn ? 1.f : -1.f;
				if (X + 1 < NX && Y >= 1 && Z >= 1 && Y < CY && Z < CZ && X < CX && (F[GI(X + 1, Y, Z)] < 0.f) != bIn)
				{
					Emit(CellVert[CI(X, Y - 1, Z - 1)], CellVert[CI(X, Y, Z - 1)], CellVert[CI(X, Y, Z)], CellVert[CI(X, Y - 1, Z)], FV(S, 0, 0));
				}
				if (Y + 1 < NY && X >= 1 && Z >= 1 && X < CX && Z < CZ && Y < CY && (F[GI(X, Y + 1, Z)] < 0.f) != bIn)
				{
					Emit(CellVert[CI(X - 1, Y, Z - 1)], CellVert[CI(X, Y, Z - 1)], CellVert[CI(X, Y, Z)], CellVert[CI(X - 1, Y, Z)], FV(0, S, 0));
				}
				if (Z + 1 < NZ && X >= 1 && Y >= 1 && X < CX && Y < CY && Z < CZ && (F[GI(X, Y, Z + 1)] < 0.f) != bIn)
				{
					Emit(CellVert[CI(X - 1, Y - 1, Z)], CellVert[CI(X, Y - 1, Z)], CellVert[CI(X, Y, Z)], CellVert[CI(X - 1, Y, Z)], FV(0, 0, S));
				}
			}
		}
	}

	DropSpecks(Out);
}

// ---------------------------------------------------------------------------------------------------------
// The skeleton
// ---------------------------------------------------------------------------------------------------------

void ComponentPose(const FReferenceSkeleton& Ref, TArray<FTransform>& Comp)
{
	const TArray<FTransform>& Local = Ref.GetRefBonePose();
	Comp.SetNum(Local.Num());
	for (int32 i = 0; i < Local.Num(); ++i)
	{
		const int32 Parent = Ref.GetParentIndex(i);
		Comp[i] = Parent == INDEX_NONE ? Local[i] : Local[i] * Comp[Parent];
	}
}

/** The character's left and forward directions in its reference pose. */
void BodyAxes(const FReferenceSkeleton& Ref, const TArray<FTransform>& Comp, FV& Left, FV& Fwd)
{
	auto P = [&](const TCHAR* Name)
	{
		const int32 I = Ref.FindBoneIndex(FName(Name));
		return I == INDEX_NONE ? FV::ZeroVector : FV(Comp[I].GetLocation());
	};
	Left = P(TEXT("thigh_l")) - P(TEXT("thigh_r"));
	Left.Z = 0.f;
	Left = Left.GetSafeNormal(1e-6f, FV(1, 0, 0));
	Fwd = P(TEXT("ball_l")) - P(TEXT("foot_l")) + P(TEXT("ball_r")) - P(TEXT("foot_r"));
	Fwd.Z = 0.f;
	Fwd = (Fwd - Left * (Fwd | Left)).GetSafeNormal(1e-6f, FV(0, 1, 0));
}

struct FBuild
{
	const FReferenceSkeleton& Ref;
	TArray<FTransform> Comp;
	FV Left, Fwd, Up = FV(0, 0, 1);
	FRig Rig;

	explicit FBuild(const FReferenceSkeleton& InRef) : Ref(InRef)
	{
		ComponentPose(Ref, Comp);
		BodyAxes(Ref, Comp, Left, Fwd);
	}
	int32 Bone(const FString& Name) const
	{
		return Ref.FindBoneIndex(FName(*Name));
	}
	bool Has(const FString& Name) const
	{
		return Bone(Name) != INDEX_NONE;
	}
	FV J(const FString& Name) const
	{
		const int32 I = Bone(Name);
		if (I == INDEX_NONE)
		{
			UE_LOG(LogProcPirate, Warning, TEXT("No bone %s"), *Name);
			return FV::ZeroVector;
		}
		return FV(Comp[I].GetLocation());
	}
	FV Off(const FV& Base, float L, float F, float U) const
	{
		return Base + Left * L + Fwd * F + Up * U;
	}
	FFrame Frame(const FV& O) const
	{
		FFrame F;
		F.O = O;
		F.X = Left;
		F.Y = Fwd;
		F.Z = Up;
		return F;
	}
	void Add(FPiece& Pc, const FPrim& Pr)
	{
		Pc.Prims.Add(Pr);
		if (Pr.Bone != INDEX_NONE && !Pr.bCut)
		{
			Rig.Prims.Add(Pr);
		}
	}
};

FString Sd(const TCHAR* Base, int32 S)
{
	return FString::Printf(TEXT("%s_%s"), Base, S > 0 ? TEXT("l") : TEXT("r"));
}

/** Walks from Start along Dir until it reaches the piece's surface. */
bool ProjectOnto(const FPiece& Pc, const FV& Start, const FV& Dir, FV& Hit, FV& Normal)
{
	FV P = Start;
	for (int32 i = 0; i < 300; ++i)
	{
		const float D = Pc.Eval(P);
		if (D < 0.02f)
		{
			Hit = P;
			Normal = Pc.Grad(P, 0.05f).GetSafeNormal();
			return true;
		}
		P += Dir * FMath::Max(D * 0.8f, 0.02f);
		if (((P - Start) | Dir) > 120.f)
		{
			break;
		}
	}
	return false;
}

// ---------------------------------------------------------------------------------------------------------
// Simplification: quadric edge collapses. A vertex merges into a neighbour, which keeps its own position,
// normal, colour and weights, so colour borders stay sharp and no attribute is invented. Collapses that would
// flip a triangle, make a sliver or pinch the surface are refused; vertices on open edges never move.
// ---------------------------------------------------------------------------------------------------------

struct FQuadric
{
	double A[10] = {};

	void AddPlane(const FVector& N, double D)
	{
		A[0] += N.X * N.X; A[1] += N.X * N.Y; A[2] += N.X * N.Z; A[3] += N.X * D;
		A[4] += N.Y * N.Y; A[5] += N.Y * N.Z; A[6] += N.Y * D;
		A[7] += N.Z * N.Z; A[8] += N.Z * D;
		A[9] += D * D;
	}
	void Add(const FQuadric& O)
	{
		for (int32 i = 0; i < 10; ++i)
		{
			A[i] += O.A[i];
		}
	}
	double Eval(const FV& P) const
	{
		const double X = P.X, Y = P.Y, Z = P.Z;
		return A[0] * X * X + 2 * A[1] * X * Y + 2 * A[2] * X * Z + 2 * A[3] * X + A[4] * Y * Y + 2 * A[5] * Y * Z + 2 * A[6] * Y
			+ A[7] * Z * Z + 2 * A[8] * Z + A[9];
	}
};

/** Returns the largest collapse cost used. */
float Decimate(FPieceMesh& M, const TArray<FColor>& Col, int32 Target, float MaxCost, bool bKeepBorders)
{
	const int32 NV = M.P.Num();
	const int32 NT = M.Idx.Num() / 3;
	int32 Alive = NT;
	if (Alive <= Target)
	{
		return 0.f;
	}
	TArray<TArray<int32, TInlineAllocator<8>>> VT;
	VT.SetNum(NV);
	for (int32 t = 0; t < NT; ++t)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			VT[M.Idx[3 * t + k]].Add(t);
		}
	}
	TArray<uint8> TDead, VDead, Fixed;
	TDead.SetNumZeroed(NT);
	VDead.SetNumZeroed(NV);
	Fixed.SetNumZeroed(NV);
	auto Key = [](uint32 A, uint32 B) { return A < B ? (uint64(A) << 32) | B : (uint64(B) << 32) | A; };
	{
		TMap<uint64, int32> EdgeCount;
		EdgeCount.Reserve(NT * 3 / 2 + 16);
		for (int32 t = 0; t < NT; ++t)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				EdgeCount.FindOrAdd(Key(M.Idx[3 * t + k], M.Idx[3 * t + (k + 1) % 3]))++;
			}
		}
		for (int32 t = 0; t < NT; ++t)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				const uint32 A = M.Idx[3 * t + k], B = M.Idx[3 * t + (k + 1) % 3];
				if (EdgeCount[Key(A, B)] != 2)
				{
					Fixed[A] = Fixed[B] = 1;
				}
			}
		}
	}
	// Vertices on a colour or material border stay, so the triangles along it stay small and the border sharp.
	auto SameLook = [&](int32 A, int32 B)
	{
		const FColor& X = Col[A];
		const FColor& Y = Col[B];
		return X.A == Y.A && M.Tag[A] == M.Tag[B] && FMath::Max3(FMath::Abs(X.R - Y.R), FMath::Abs(X.G - Y.G), FMath::Abs(X.B - Y.B)) <= 36;
	};
	for (int32 t = 0; t < NT && bKeepBorders; ++t)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			const uint32 A = M.Idx[3 * t + k], B = M.Idx[3 * t + (k + 1) % 3];
			if (!SameLook(A, B))
			{
				Fixed[A] = Fixed[B] = 1;
			}
		}
	}
	TArray<FQuadric> Q;
	Q.SetNum(NV);
	for (int32 t = 0; t < NT; ++t)
	{
		const FVector A(M.P[M.Idx[3 * t]]), B(M.P[M.Idx[3 * t + 1]]), C(M.P[M.Idx[3 * t + 2]]);
		const FVector N = ((C - A) ^ (B - A)).GetSafeNormal();
		if (N.IsNearlyZero())
		{
			continue;
		}
		const double D = -(N | A);
		for (int32 k = 0; k < 3; ++k)
		{
			Q[M.Idx[3 * t + k]].AddPlane(N, D);
		}
	}
	struct FCand
	{
		float Cost;
		int32 V, U;
		uint32 SV, SU;
	};
	auto Less = [](const FCand& A, const FCand& B) { return A.Cost < B.Cost; };
	TArray<uint32> Stamp;
	Stamp.SetNumZeroed(NV);
	auto Cost = [&](int32 V, int32 U)
	{
		if (Fixed[V])
		{
			return 1e30f;
		}
		FQuadric S = Q[V];
		S.Add(Q[U]);
		double E = FMath::Max(S.Eval(M.P[U]), 0.0);
		const FColor& X = Col[V];
		const FColor& Y = Col[U];
		const int32 Diff = FMath::Max3(FMath::Abs(X.R - Y.R), FMath::Abs(X.G - Y.G), FMath::Abs(X.B - Y.B));
		if (Diff > 36 || X.A != Y.A || M.Tag[V] != M.Tag[U])
		{
			E += 1.0 + Diff * 0.01;
		}
		E += (1.0 - (M.N[V] | M.N[U])) * 0.02;
		return float(E);
	};
	TArray<FCand> Heap;
	Heap.Reserve(NT * 6);
	for (int32 t = 0; t < NT; ++t)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 A = M.Idx[3 * t + k], B = M.Idx[3 * t + (k + 1) % 3];
			for (int32 Dir = 0; Dir < 2; ++Dir)
			{
				const int32 V = Dir ? B : A, U = Dir ? A : B;
				const float C = Cost(V, U);
				if (C < 1e29f)
				{
					Heap.Add({ C, V, U, 0, 0 });
				}
			}
		}
	}
	Heap.Heapify(Less);
	float Worst = 0.f;
	TArray<int32, TInlineAllocator<32>> NbV, NbU, Opp;
	while (Alive > Target && Heap.Num() > 0)
	{
		FCand Cd;
		Heap.HeapPop(Cd, Less, EAllowShrinking::No);
		if (Cd.Cost > MaxCost)
		{
			break;
		}
		const int32 V = Cd.V, U = Cd.U;
		if (VDead[V] || VDead[U] || Stamp[V] != Cd.SV || Stamp[U] != Cd.SU)
		{
			continue;
		}
		// The two vertices must share exactly the neighbours across the edge (else the surface would pinch).
		NbV.Reset();
		NbU.Reset();
		Opp.Reset();
		bool bEdge = false;
		for (int32 t : VT[V])
		{
			if (TDead[t])
			{
				continue;
			}
			const uint32* T = &M.Idx[3 * t];
			const bool bHasU = T[0] == uint32(U) || T[1] == uint32(U) || T[2] == uint32(U);
			bEdge |= bHasU;
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 X = T[k];
				if (X != V && X != U)
				{
					NbV.AddUnique(X);
					if (bHasU)
					{
						Opp.AddUnique(X);
					}
				}
			}
		}
		if (!bEdge)
		{
			continue;
		}
		for (int32 t : VT[U])
		{
			if (TDead[t])
			{
				continue;
			}
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 X = M.Idx[3 * t + k];
				if (X != V && X != U)
				{
					NbU.AddUnique(X);
				}
			}
		}
		int32 Shared = 0;
		for (int32 X : NbV)
		{
			Shared += NbU.Contains(X) ? 1 : 0;
		}
		if (Shared != Opp.Num())
		{
			continue;
		}
		bool bOk = true;
		for (int32 t : VT[V])
		{
			if (TDead[t])
			{
				continue;
			}
			const uint32* T = &M.Idx[3 * t];
			if (T[0] == uint32(U) || T[1] == uint32(U) || T[2] == uint32(U))
			{
				continue;
			}
			FV Old[3], New[3];
			for (int32 k = 0; k < 3; ++k)
			{
				Old[k] = M.P[T[k]];
				New[k] = T[k] == uint32(V) ? M.P[U] : Old[k];
			}
			const FV No = (Old[2] - Old[0]) ^ (Old[1] - Old[0]);
			const FV Nn = (New[2] - New[0]) ^ (New[1] - New[0]);
			const float L2 = (New[1] - New[0]).SizeSquared() + (New[2] - New[1]).SizeSquared() + (New[0] - New[2]).SizeSquared();
			if (Nn.SizeSquared() < 1e-12f || (No.GetSafeNormal() | Nn.GetSafeNormal()) < 0.3f || 3.4641f * Nn.Size() / L2 < 0.06f)
			{
				bOk = false;
				break;
			}
		}
		if (!bOk)
		{
			continue;
		}
		for (int32 t : VT[V])
		{
			if (TDead[t])
			{
				continue;
			}
			uint32* T = &M.Idx[3 * t];
			if (T[0] == uint32(U) || T[1] == uint32(U) || T[2] == uint32(U))
			{
				TDead[t] = 1;
				--Alive;
				continue;
			}
			for (int32 k = 0; k < 3; ++k)
			{
				if (T[k] == uint32(V))
				{
					T[k] = U;
				}
			}
			VT[U].Add(t);
		}
		VDead[V] = 1;
		VT[V].Reset();
		Q[U].Add(Q[V]);
		++Stamp[U];
		Worst = FMath::Max(Worst, Cd.Cost);
		VT[U].RemoveAll([&](int32 t) { return TDead[t] != 0; });
		NbU.Reset();
		for (int32 t : VT[U])
		{
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 X = M.Idx[3 * t + k];
				if (X != U)
				{
					NbU.AddUnique(X);
				}
			}
		}
		for (int32 X : NbU)
		{
			for (int32 Dir = 0; Dir < 2; ++Dir)
			{
				const int32 A = Dir ? X : U, B = Dir ? U : X;
				const float C = Cost(A, B);
				if (C < 1e29f)
				{
					Heap.HeapPush({ C, A, B, Stamp[A], Stamp[B] }, Less);
				}
			}
		}
	}
	TArray<uint32> Kept;
	Kept.Reserve(Alive * 3);
	for (int32 t = 0; t < NT; ++t)
	{
		if (!TDead[t])
		{
			Kept.Append(&M.Idx[3 * t], 3);
		}
	}
	M.Idx = MoveTemp(Kept);
	return Worst;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// The pirate
// ---------------------------------------------------------------------------------------------------------

bool Generate(const FReferenceSkeleton& Ref, TArray<FMesh>& OutLODs)
{
	const double T0 = FPlatformTime::Seconds();
	FBuild B(Ref);
	static const TCHAR* Required[] = {
		TEXT("pelvis"), TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03"), TEXT("spine_04"), TEXT("spine_05"), TEXT("neck_01"), TEXT("head"),
		TEXT("clavicle_l"), TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l"), TEXT("ball_l"),
		TEXT("clavicle_r"), TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"), TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r"), TEXT("ball_r") };
	for (const TCHAR* Name : Required)
	{
		if (!B.Has(Name))
		{
			UE_LOG(LogProcPirate, Error, TEXT("The skeleton has no bone %s"), Name);
			return false;
		}
	}
	const FV L = B.Left, F = B.Fwd, Up = B.Up;
	UE_LOG(LogProcPirate, Display, TEXT("Character axes: left %s, forward %s"), *L.ToString(), *F.ToString());

	const FV Pel = B.J(TEXT("pelvis")), S1 = B.J(TEXT("spine_01")), S2 = B.J(TEXT("spine_02")), S3 = B.J(TEXT("spine_03"));
	const FV S4 = B.J(TEXT("spine_04")), S5 = B.J(TEXT("spine_05")), N1 = B.J(TEXT("neck_01")), Hd = B.J(TEXT("head"));
	const bool bNeck2 = B.Has(TEXT("neck_02"));
	const FV N2 = bNeck2 ? B.J(TEXT("neck_02")) : (N1 + Hd) * 0.5f;
	const int32 BPel = B.Bone(TEXT("pelvis")), BS1 = B.Bone(TEXT("spine_01")), BS2 = B.Bone(TEXT("spine_02")), BS3 = B.Bone(TEXT("spine_03"));
	const int32 BS4 = B.Bone(TEXT("spine_04")), BS5 = B.Bone(TEXT("spine_05")), BN1 = B.Bone(TEXT("neck_01")), BHead = B.Bone(TEXT("head"));
	const int32 BN2 = bNeck2 ? B.Bone(TEXT("neck_02")) : BN1;

	// Landmarks
	const float BeltZ = FMath::Lerp(Pel.Z, S2.Z, 0.55f);
	const float KneeZ = B.J(TEXT("calf_l")).Z;
	const FV SkirtC = B.Off(Pel, 0.f, 1.5f, 0.f);
	const float SkirtTopZ = Pel.Z + 2.f;
	const float HemZ = KneeZ - 3.f;
	const float NeckZ = S5.Z + 4.f;
	// Half width of the coat's front opening at a height.
	auto OpenWidth = [=](float Z)
	{
		if (Z >= S4.Z)
		{
			return FMath::GetMappedRangeValueClamped(FVector2f(S4.Z, NeckZ), FVector2f(6.5f, 5.f), Z);
		}
		if (Z >= BeltZ)
		{
			return FMath::GetMappedRangeValueClamped(FVector2f(BeltZ, S4.Z), FVector2f(8.5f, 6.5f), Z);
		}
		return FMath::GetMappedRangeValueClamped(FVector2f(HemZ, BeltZ), FVector2f(16.f, 8.5f), Z);
	};
	// The arms, for the sleeves' details: shoulder, elbow, wrist and direction of each.
	FV ArmUA[2], ArmLA[2], ArmHA[2], ArmUpDir[2], ArmDir[2];
	for (int32 k = 0; k < 2; ++k)
	{
		const int32 S = k == 0 ? 1 : -1;
		ArmUA[k] = B.J(Sd(TEXT("upperarm"), S));
		ArmLA[k] = B.J(Sd(TEXT("lowerarm"), S));
		ArmHA[k] = B.J(Sd(TEXT("hand"), S));
		ArmUpDir[k] = (ArmLA[k] - ArmUA[k]).GetSafeNormal();
		ArmDir[k] = (ArmHA[k] - ArmLA[k]).GetSafeNormal();
	}

	TArray<FPiece> Pieces;

	// --- The body: torso, neck, legs and boots (the arms only steer the skinning) --------------------------------
	auto TorsoPrims = [&](float G, bool bRig)
	{
		TArray<FPrim> P;
		P.Add(Ell(B.Frame(B.Off(Pel, 0.f, 1.5f, 0.5f)), FV(15.5f + G, 12.f + G, 11.f + G), 0.f, TTrousers).Rig(BPel, GPelvis, 4.f));
		P.Add(Ell(B.Frame(B.Off(S1, 0.f, 2.5f, 1.f)), FV(15.5f + G, 12.5f + G, 10.f + G), 7.f, TShirt).Rig(BS1, GPelvis, 4.f));
		P.Add(Ell(B.Frame(B.Off(FMath::Lerp(S1, S2, 0.6f), 0.f, 4.5f, -1.f)), FV(16.f + G, 12.5f + G, 12.5f + G), 8.f, TShirt).Rig(BS2, GPelvis, 4.f));
		P.Add(Ell(B.Frame(B.Off(S3, 0.f, 3.f, 0.f)), FV(16.5f + G, 12.5f + G, 11.f + G), 8.f, TShirt).Rig(BS3, GChest, 4.f));
		P.Add(Ell(B.Frame(B.Off(S4, 0.f, 3.f, 0.f)), FV(17.5f + G, 12.f + G, 12.f + G), 8.f, TShirt).Rig(BS4, GChest, 4.f));
		P.Add(Ell(B.Frame(B.Off(S5, 0.f, 1.5f, -1.f)), FV(18.5f + G, 10.5f + G, 9.5f + G), 7.f, TShirt).Rig(BS5, GChest, 4.f));
		for (int32 S : { 1, -1 })
		{
			P.Add(Cone(B.J(Sd(TEXT("clavicle"), S)), B.J(Sd(TEXT("upperarm"), S)), 5.f + G, 6.2f + G, 5.f, TShirt).Rig(B.Bone(Sd(TEXT("clavicle"), S)), GChest, 4.f));
		}
		if (!bRig)
		{
			for (FPrim& Pr : P)
			{
				Pr.Bone = INDEX_NONE;
			}
		}
		return P;
	};
	auto ArmPrims = [&](int32 S, float G, bool bRig)
	{
		const FV UA = B.J(Sd(TEXT("upperarm"), S)), LA = B.J(Sd(TEXT("lowerarm"), S)), HA = B.J(Sd(TEXT("hand"), S));
		const uint8 GA = S > 0 ? GArmL : GArmR;
		const int32 BUA = B.Bone(Sd(TEXT("upperarm"), S)), BLA = B.Bone(Sd(TEXT("lowerarm"), S));
		TArray<FPrim> P;
		P.Add(Spindle(UA, LA, 0.18f, 9.f + G, 6.6f + G, 6.2f + G, 4.f, TShirt).Rig(BUA, GA, 3.5f));
		P.Add(Cone(UA, LA, 5.6f + G, 4.4f + G, 4.f, TShirt).Rig(BUA, GA, 3.5f));
		P.Add(Cone(LA, HA, 4.5f + G, 3.2f + G, 3.f, TShirt).Rig(BLA, GA, 3.f));
		if (!bRig)
		{
			for (FPrim& Pr : P)
			{
				Pr.Bone = INDEX_NONE;
			}
		}
		return P;
	};

	const float VBottom = S4.Z + 2.f;
	// Inside the open neck of the shirt (positive) or outside it (negative), in centimetres.
	auto ShirtV = [=](const FV& P)
	{
		const FV R = P - S5;
		return (R | F) > 0.f ? (P.Z - VBottom) * 0.55f - FMath::Abs(R | L) : -100.f;
	};
	{
		FPiece Body;
		Body.Name = TEXT("Body");
		Body.Cell = 0.45f;
		Body.Budget = 40000;
		for (const FPrim& Pr : TorsoPrims(0.f, true))
		{
			B.Add(Body, Pr);
		}
		B.Add(Body, Cone(B.Off(S5, 0.f, 0.5f, 3.f), N2, 6.6f, 5.7f, 5.f, TSkin).Rig(BN1, GNeck, 3.f));
		B.Add(Body, Cone(N2, B.Off(Hd, 0.f, 1.f, 4.f), 5.7f, 5.4f, 3.f, TSkin).Rig(BN2, GNeck, 3.f));
		for (int32 S : { 1, -1 })
		{
			for (const FPrim& Pr : ArmPrims(S, 0.f, true))
			{
				B.Rig.Prims.Add(Pr);
			}
			const FV TH = B.J(Sd(TEXT("thigh"), S)), CA = B.J(Sd(TEXT("calf"), S)), FO = B.J(Sd(TEXT("foot"), S)), BA = B.J(Sd(TEXT("ball"), S));
			const int32 BTH = B.Bone(Sd(TEXT("thigh"), S)), BCA = B.Bone(Sd(TEXT("calf"), S)), BFO = B.Bone(Sd(TEXT("foot"), S)), BBA = B.Bone(Sd(TEXT("ball"), S));
			const uint8 GL = S > 0 ? GLegL : GLegR;
			const FV DL = (FO - CA).GetSafeNormal();
			B.Add(Body, Cone(TH, CA, 8.6f, 6.f, 6.f, TTrousers).Rig(BTH, GL, 4.f));
			B.Add(Body, Spindle(TH, CA, 0.35f, 16.f, 8.2f, 8.6f, 4.f, TTrousers).Rig(BTH, GL, 4.f));
			B.Add(Body, Cone(CA, FO, 5.8f, 4.1f, 3.f, TBoot).Rig(BCA, GL, 3.f));
			// Boots: a shaft to below the knee, a wide folded top with a rolled edge, the foot, the toe and a heel.
			B.Add(Body, Cone(CA + DL * 6.f, B.Off(FO, 0.f, -0.5f, 2.5f), 6.2f, 4.9f, 1.f, TBoot).Rig(BCA, GL, 3.f));
			B.Add(Body, Cone(CA + DL * 6.5f, CA - DL * 3.5f, 6.9f, 7.7f, 0.8f, TBoot).Rig(BCA, GL, 3.f));
			B.Add(Body, Torus(NormalFrame(CA - DL * 3.3f, DL), 7.45f, 0.5f, 0.3f, TBoot).Rig(BCA, GL, 3.f));
			B.Add(Body, Cone(B.Off(FO, 0.f, -1.f, -1.f), B.Off(BA, 0.f, 1.f, 0.5f), 4.9f, 4.2f, 2.f, TBoot).Rig(BFO, GL, 2.5f));
			B.Add(Body, Cone(BA, B.Off(BA, 0.f, 6.5f, 0.2f), 4.f, 3.3f, 1.5f, TBoot).Rig(BBA, GL, 2.f));
			B.Add(Body, Box(B.Frame(FV(FO.X, FO.Y, 2.2f) - F * 2.5f), FV(3.7f, 4.f, 2.3f), 0.6f, 1.f, TSole).Rig(BFO, GL, 2.5f));
		}
		Body.Shape = [=](const FV& P, float D, uint8& Tag)
		{
			D = SMax(D, -P.Z, 0.4f); // flat soles on the ground
			if (FMath::Abs(D) > 2.f)
			{
				return D;
			}
			if (Tag == TBoot || Tag == TSole)
			{
				// A welt where the upper meets the sole, and creases round the ankle.
				D -= 0.3f * SmoothStep(2.1f, 1.7f, P.Z) * SmoothStep(0.2f, 0.6f, P.Z);
				D += 0.12f * FMath::Sin(P.Z * 2.4f + Noise(P * 0.5f) * 2.f) * SmoothStep(6.f, 9.f, P.Z) * SmoothStep(20.f, 15.f, P.Z);
				return D;
			}
			if (Tag == TSkin)
			{
				return D;
			}
			if (P.Z < BeltZ - 1.f)
			{
				// Trousers: soft folds, bunched round the knees.
				const float Knee = SmoothStep(14.f, 0.f, FMath::Abs(P.Z - KneeZ - 8.f));
				return D + (0.3f + 0.25f * Knee) * (Noise(FV(P.X * 0.3f, P.Y * 0.3f, P.Z * 0.75f)) - 0.5f) * 2.f;
			}
			// Shirt: hanging folds; the skin of the open neck lies under the cloth, with a ruffle along its edges.
			float Out = D + 0.3f * (Noise(FV(P.X * 0.5f, P.Y * 0.5f, P.Z * 0.12f)) - 0.5f) * 2.f;
			const float V = ShirtV(P);
			if (V > -2.f)
			{
				Out += 0.3f * SmoothStep(-0.3f, 0.3f, V);
				Out -= 0.4f * FMath::Exp(-FMath::Square((V + 0.7f) / 0.5f)) * (0.6f + 0.4f * FMath::Sin(P.Z * 3.5f));
			}
			return Out;
		};
		const FRig* RigPtr = &B.Rig;
		const int32 BThL = B.Bone(TEXT("thigh_l")), BThR = B.Bone(TEXT("thigh_r"));
		Body.Skin = [=](const FV& P, FSkin& W)
		{
			RigPtr->Weights(P, W);
			// Between the legs each side only sees its own thigh; blend to an even mix across the middle.
			const float Mid = SmoothStep(6.f, 0.f, FMath::Abs((P - Pel) | L)) * SmoothStep(Pel.Z - 26.f, Pel.Z - 16.f, P.Z) * SmoothStep(Pel.Z, Pel.Z - 6.f, P.Z);
			if (Mid > 0.f)
			{
				FSkin Even;
				Even.Add(BPel, 0.5f);
				Even.Add(BThL, 0.25f);
				Even.Add(BThR, 0.25f);
				W.Blend(Even, Mid);
				W.Finish();
			}
		};
		Body.Paint = [=](const FV& P, const FV& N, uint8& Tag)
		{
			if (Tag == TBoot || Tag == TSole)
			{
				Tag = P.Z < 1.9f || Tag == TSole ? TSole : TBoot;
				return TagColor(Tag);
			}
			if (Tag == TSkin)
			{
				return SkinColor(P);
			}
			if (P.Z < BeltZ - 1.f)
			{
				Tag = TTrousers;
				return TagColor(Tag);
			}
			if (ShirtV(P) > 0.f)
			{
				// A weathered, hairy chest.
				Tag = TSkin;
				const float Hairy = SmoothStep(0.55f, 0.8f, Noise(FV(P.X * 2.4f, P.Y * 2.4f, P.Z * 1.2f))) * SmoothStep(VBottom, VBottom + 10.f, P.Z);
				return Mix(SkinColor(P), TagColor(THair), Hairy * 0.35f);
			}
			Tag = TShirt;
			return TagColor(Tag);
		};
		Pieces.Add(MoveTemp(Body));
	}

	// --- The head (designed at the mannequin's scale, then made a little bigger, as cartoon heads are) ----------
	const float HS = 1.12f;
	const FFrame HF = B.Frame(Hd);
	auto HP = [&](float l, float f, float u) { return HF.World(FV(l, f, u) * HS); };
	auto HEll = [&](const FV& C, float RL, float RF, float RU, float K, uint8 Tag) { return Ell(B.Frame(C), FV(RL, RF, RU) * HS, K * HS, Tag); };
	auto HCone = [&](const FV& A, const FV& Bp, float R1, float R2, float K, uint8 Tag) { return Cone(A, Bp, R1 * HS, R2 * HS, K * HS, Tag); };
	// A point in head design units: X left, Y forward, Z up from the head bone.
	auto HQ = [=](const FV& P) { const FV R = (P - Hd) / HS; return FV(R | L, R | F, R | Up); };
	{
		FPiece Head;
		Head.Name = TEXT("Head");
		Head.Cell = 0.18f;
		Head.ColorNoise = 0.03f;
		Head.Budget = 40000;
		B.Add(Head, HEll(HP(0.f, -0.5f, 10.f), 8.f, 9.8f, 10.6f, 0.f, TSkin).Rig(BHead, GHead, 3.f));
		B.Add(Head, HEll(HP(0.f, 3.6f, 3.f), 6.7f, 7.1f, 6.7f, 5.f, TSkin).Rig(BHead, GHead, 3.f));
		B.Add(Head, HEll(HP(0.f, 7.2f, 0.6f), 3.f, 2.4f, 2.6f, 2.5f, TSkin));
		for (int32 S : { 1, -1 })
		{
			B.Add(Head, HEll(HP(3.9f * S, 6.3f, 7.f), 3.f, 2.8f, 2.4f, 3.f, TSkin));
			// Ears, with lobes; nostril wings; bags under the eyes.
			B.Add(Head, HEll(HP(8.05f * S, -0.2f, 8.f), 0.75f, 2.1f, 3.f, 1.f, TSkin));
			B.Add(Head, HEll(HP(8.f * S, 0.25f, 5.35f), 0.55f, 0.85f, 0.9f, 0.45f, TSkin));
			B.Add(Head, HEll(HP(1.3f * S, 10.2f, 7.3f), 1.f, 1.1f, 0.85f, 0.8f, TSkin));
			B.Add(Head, HEll(HP(3.2f * S, 8.85f, 8.55f), 1.3f, 0.55f, 0.45f, 0.45f, TSkin));
		}
		B.Add(Head, HEll(HP(0.f, 7.6f, 11.8f), 5.8f, 2.f, 1.5f, 2.5f, TSkin));
		B.Add(Head, HCone(HP(0.f, 8.9f, 11.f), HP(0.f, 11.2f, 7.9f), 0.95f, 1.5f, 1.5f, TSkin));
		B.Add(Head, HEll(HP(0.f, 11.f, 7.6f), 1.55f, 1.45f, 1.25f, 1.f, TSkin));
		// Lips, and the line between them.
		B.Add(Head, HEll(HP(0.f, 9.25f, 5.25f), 2.3f, 1.f, 0.75f, 0.6f, TLips));
		B.Add(Head, HEll(HP(0.f, 9.f, 4.35f), 2.f, 1.f, 0.7f, 0.6f, TLips));
		B.Add(Head, HEll(HP(0.f, 10.f, 4.8f), 2.1f, 1.f, 0.18f, 0.2f, TLips).Cut());
		// Eyelids round each eyeball, then almond-shaped openings; nostrils; the bowls of the ears.
		for (int32 S : { 1, -1 })
		{
			B.Add(Head, HEll(HP(3.2f * S, 8.f, 9.9f), 1.5f, 1.42f, 1.48f, 0.5f, TSkin));
		}
		for (int32 S : { 1, -1 })
		{
			B.Add(Head, HEll(HP(3.2f * S, 9.4f, 9.85f), 1.25f, 1.6f, 0.62f, 0.35f, TSkin).Cut());
			B.Add(Head, HEll(HP(0.72f * S, 10.6f, 6.95f), 0.36f, 0.5f, 0.3f, 0.15f, TSkin).Cut());
			B.Add(Head, HEll(HP(8.75f * S, 0.1f, 7.7f), 0.55f, 1.f, 1.35f, 0.3f, TSkin).Cut());
		}
		// Lines of a face that has squinted at the sea for years.
		Head.Shape = [=](const FV& P, float D, uint8& Tag)
		{
			if (FMath::Abs(D) > 0.8f)
			{
				return D;
			}
			const FV Q = HQ(P);
			if (Q.Y < 4.f)
			{
				return D;
			}
			float G = 0.f;
			if (Q.Z > 12.4f && Q.Z < 15.6f)
			{
				const float Wave = Q.Z + 0.15f * FMath::Sin(Q.X * 0.9f);
				G += SmoothStep(5.2f, 3.f, FMath::Abs(Q.X)) * (Groove(Wave - 13.3f, 0.13f, 0.07f) + Groove(Wave - 14.25f, 0.13f, 0.055f));
			}
			for (int32 S : { 1, -1 })
			{
				G += Groove(Segment2D(Q.X, Q.Z, 0.4f * S, 11.2f, 0.65f * S, 12.7f), 0.1f, 0.06f);
				G += Groove(Segment2D(Q.X * S, Q.Z, 1.95f, 7.3f, 3.15f, 4.2f), 0.2f, 0.13f);
				// Creased upper lids.
				const float R = FMath::Sqrt(FMath::Square(Q.X - 3.2f * S) + FMath::Square(Q.Z - 9.9f));
				G += Groove(R - 1.78f, 0.09f, 0.06f) * SmoothStep(9.9f, 10.4f, Q.Z);
			}
			// Crow's feet at the corner of the left eye.
			for (int32 i = 0; i < 3; ++i)
			{
				G += Groove(Segment2D(Q.X, Q.Z, 4.75f, 9.85f + (i - 1) * 0.15f, 5.9f, 9.85f + (i - 1) * 0.6f), 0.07f, 0.045f);
			}
			G += Groove(FMath::Abs(Q.X) - 0.32f, 0.12f, 0.04f) * SmoothStep(5.4f, 5.8f, Q.Z) * SmoothStep(7.1f, 6.7f, Q.Z); // philtrum
			return D + G * HS;
		};
		Head.Paint = [=](const FV& P, const FV& N, uint8& Tag)
		{
			if (Tag == TLips)
			{
				return TagColor(TLips);
			}
			const FV Q = HQ(P);
			for (int32 S : { 1, -1 })
			{
				if (FMath::Abs(Ellipsoid(Q - FV(3.2f * S, 9.4f, 9.85f), FV(1.25f, 1.6f, 0.62f))) < 0.09f)
				{
					return Code(62, 36, 30, 0.5f); // lash line
				}
			}
			// A red nose, ruddy cheeks and ears.
			float Red = SmoothStep(1.8f, 0.3f, (Q - FV(0.f, 11.f, 7.6f)).Size());
			for (int32 S : { 1, -1 })
			{
				Red += 0.7f * SmoothStep(2.6f, 0.4f, (Q - FV(4.2f * S, 7.4f, 6.9f)).Size());
			}
			Red += 0.6f * SmoothStep(7.2f, 7.8f, FMath::Abs(Q.X));
			return Mix(SkinColor(P), Code(196, 108, 92, 0.5f), Saturate(Red) * 0.6f);
		};
		Pieces.Add(MoveTemp(Head));
	}

	// --- The left eye (the right one is under the patch) ---------------------------------------------------------
	{
		FPiece Eye;
		Eye.Name = TEXT("Eye");
		Eye.Cell = 0.07f;
		Eye.ColorNoise = 0.f;
		Eye.Budget = 2500;
		const FV C = HP(3.2f, 8.f, 9.9f);
		B.Add(Eye, HCone(C, C, 1.22f, 1.22f, 0.f, TEye));
		B.Add(Eye, Ell(B.Frame(C + F * (0.62f * HS)), FV(0.72f, 0.42f, 0.72f) * HS, 0.25f * HS, TEye)); // cornea
		Eye.Paint = [=](const FV& P, const FV& N, uint8& Tag)
		{
			const FV Dir = (P - C).GetSafeNormal();
			const float Cos = Dir | F;
			if (Cos > 0.962f)
			{
				return Code(10, 9, 9, 0.05f);
			}
			if (Cos > 0.865f)
			{
				// Iris: radial fibres, darker at its rim.
				const float Phi = FMath::Atan2(Dir | Up, Dir | L);
				const float Fibre = 0.82f + 0.18f * FMath::Sin(Phi * 31.f) * FMath::Sin(Phi * 7.f + 1.3f);
				const float Rim = SmoothStep(0.885f, 0.87f, Cos);
				const FColor Iris = Mix(Code(88, 104, 70, 0.08f), Code(40, 50, 36, 0.08f), Rim * 0.8f);
				return Code(uint8(Iris.R * Fibre), uint8(Iris.G * Fibre), uint8(Iris.B * Fibre), 0.08f);
			}
			// The white, a little bloodshot towards the corners.
			return Mix(TagColor(TEye), Code(214, 170, 160, 0.1f), SmoothStep(0.6f, 0.2f, Cos) * 0.5f);
		};
		Eye.Skin = [=](const FV& P, FSkin& W) { W = FSkin::Rigid(BHead); };
		Pieces.Add(MoveTemp(Eye));
	}

	// --- The eye patch and its strap -----------------------------------------------------------------------------
	{
		FPiece Patch;
		Patch.Name = TEXT("EyePatch");
		Patch.Cell = 0.13f;
		Patch.ColorNoise = 0.02f;
		Patch.Budget = 6000;
		B.Add(Patch, HEll(HP(-3.25f, 9.35f, 10.f), 2.35f, 0.75f, 1.95f, 0.f, TBlack));
		const FV Pa = HP(-3.25f, 9.4f, 11.2f), Pb = HP(8.6f, 0.5f, 16.5f), Pc = HP(-1.f, -10.6f, 10.f);
		const FV Np = ((Pb - Pa) ^ (Pc - Pa)).GetSafeNormal();
		// The strap lies on the head's own surface (above the left eyebrow); the patch has a stitched border.
		const FPiece HeadCopy = *Pieces.FindByPredicate([](const FPiece& Pc) { return Pc.Name == TEXT("Head"); });
		Patch.Shape = [=](const FV& P, float D, uint8& Tag)
		{
			const FV Q = HQ(P) - FV(-3.25f, 9.35f, 10.f);
			if (FMath::Abs(D) < 0.5f && Q.Y > 0.f)
			{
				const float E = FMath::Sqrt(FMath::Square(Q.X / 2.35f) + FMath::Square(Q.Z / 1.95f));
				D += Groove(E - 0.84f, 0.03f, 0.05f);
			}
			const float Shell = FMath::Abs(HeadCopy.Eval(P) - 0.3f) - 0.28f;
			const float Strap = SMax(Shell, FMath::Abs((P - Pa) | Np) - 0.5f * HS, 0.12f);
			Tag = TBlack;
			return SMin(D, Strap, 0.3f);
		};
		FBox3f PatchBox(ForceInit);
		PatchBox += HP(-11.f, -13.f, -1.f);
		PatchBox += HP(11.f, 13.f, 23.f);
		Patch.Box = PatchBox;
		Patch.Skin = [=](const FV& P, FSkin& W) { W = FSkin::Rigid(BHead); };
		Pieces.Add(MoveTemp(Patch));
	}

	// --- Hair, beard, moustache and eyebrows ---------------------------------------------------------------
	{
		FPiece Hair;
		Hair.Name = TEXT("Hair");
		Hair.Cell = 0.17f;
		Hair.ColorNoise = 0.08f;
		Hair.Budget = 45000;
		// Hair under the skin goes, so strands poking through near the beard's edge become loose specks, then are dropped.
		Hair.BuryDepth = 0.05f;
		// The back of the head, cut off in front of the ears.
		B.Add(Hair, HEll(HP(0.f, -3.6f, 8.6f), 8.45f, 7.4f, 8.8f, 0.f, THair));
		B.Add(Hair, Box(B.Frame(HP(0.f, 9.4f, 9.f)), FV(14.f, 10.f, 14.f) * HS, 0.f, 1.f, THair).Cut());
		// A short queue tied with a ribbon.
		B.Add(Hair, HCone(HP(0.f, -9.2f, 6.5f), HP(0.f, -10.f, -3.5f), 2.7f, 1.6f, 2.f, THair));
		B.Add(Hair, HCone(HP(0.f, -9.45f, 3.5f), HP(0.f, -9.65f, 2.f), 2.55f, 2.4f, 0.f, TRibbon));
		// Beard along the jaw and on the chin (leaving the lips), with a pointed end that hides the throat.
		B.Add(Hair, HEll(HP(0.f, 7.f, 0.2f), 4.8f, 3.6f, 4.8f, 0.f, THair));
		for (int32 S : { 1, -1 })
		{
			B.Add(Hair, HEll(HP(5.f * S, 3.2f, 2.4f), 2.5f, 4.8f, 4.f, 2.5f, THair));
			B.Add(Hair, HEll(HP(6.9f * S, 1.6f, 6.8f), 1.3f, 1.8f, 3.6f, 2.f, THair));
		}
		B.Add(Hair, HCone(HP(0.f, 7.4f, -1.5f), HP(0.f, 6.8f, -8.f), 4.2f, 2.2f, 3.f, THair));
		// Moustache drooping into the beard; eyebrows, low and bushy at the nose.
		for (int32 S : { 1, -1 })
		{
			B.Add(Hair, HCone(HP(0.3f * S, 10.55f, 6.15f), HP(3.f * S, 10.f, 5.3f), 0.9f, 0.75f, 0.6f, THair));
			B.Add(Hair, HCone(HP(3.f * S, 10.f, 5.3f), HP(4.9f * S, 8.6f, 4.f), 0.8f, 0.6f, 0.4f, THair));
			B.Add(Hair, HCone(HP(4.9f * S, 8.6f, 4.f), HP(5.5f * S, 7.6f, 2.6f), 0.6f, 0.45f, 0.3f, THair));
			B.Add(Hair, HCone(HP(1.f * S, 9.9f, 11.85f), HP(4.9f * S, 9.f, 12.5f), 0.68f, 0.5f, 0.4f, THair));
		}
		// Clumps and strands, stretched along the hair's fall; gentler on the moustache and brows, which are thin.
		Hair.Shape = [=](const FV& P, float D, uint8& Tag)
		{
			if (D > 1.5f)
			{
				return D;
			}
			const FV Q = HQ(P);
			const float Thin = SmoothStep(5.5f, 7.f, Q.Y) * SmoothStep(2.f, 3.5f, Q.Z);
			const float Clumps = Fbm(FV(P.X * 0.9f, P.Y * 0.9f, P.Z * 0.28f), 2) - 0.5f;
			const float Strands = Noise(FV(P.X * 4.f, P.Y * 4.f, P.Z * 0.6f)) - 0.5f;
			return D + FMath::Lerp(0.45f, 0.15f, Thin) * Clumps + FMath::Lerp(0.16f, 0.1f, Thin) * Strands;
		};
		// Grizzled: grey streaks through the black.
		Hair.Paint = [](const FV& P, const FV& N, uint8& Tag)
		{
			if (Tag == TRibbon)
			{
				return TagColor(TRibbon);
			}
			const float Grey = SmoothStep(0.6f, 0.82f, Noise(FV(P.X * 2.2f, P.Y * 2.2f, P.Z * 0.5f)));
			return Mix(TagColor(THair), Code(118, 108, 98, 0.6f), Grey * 0.75f);
		};
		Hair.Skin = [=](const FV& P, FSkin& W) { W = FSkin::Rigid(BHead); };
		Pieces.Add(MoveTemp(Hair));
	}

	// --- Earring -------------------------------------------------------------------------------------------
	{
		FPiece Ring;
		Ring.Name = TEXT("Earring");
		Ring.Cell = 0.06f;
		Ring.ColorNoise = 0.f;
		Ring.Budget = 2500;
		FFrame RF;
		RF.O = HP(8.35f, 0.3f, 4.2f);
		RF.X = F;
		RF.Y = Up;
		RF.Z = L;
		B.Add(Ring, Torus(RF, 0.95f * HS, 0.22f * HS, 0.f, TGold));
		Ring.Skin = [=](const FV& P, FSkin& W) { W = FSkin::Rigid(BHead); };
		Pieces.Add(MoveTemp(Ring));
	}

	// --- A spotted neckerchief, knotted at the throat -------------------------------------------------------------
	{
		FPiece Scarf;
		Scarf.Name = TEXT("Kerchief");
		Scarf.Cell = 0.2f;
		Scarf.ColorNoise = 0.05f;
		Scarf.Budget = 12000;
		B.Add(Scarf, Cone(B.Off(S5, 0.f, 0.8f, 6.f), B.Off(N2, 0.f, 0.6f, -3.f), 7.3f, 6.8f, 0.f, TScarf));
		const FV Knot = B.Off(FMath::Lerp(S5, N2, 0.38f), 0.f, 6.4f, 0.f);
		for (int32 S : { 1, -1 })
		{
			B.Add(Scarf, Ell(B.Frame(Knot + L * (0.7f * S)), FV(1.5f, 1.4f, 1.6f), 0.6f, TScarf));
			const FV End = B.Off(Knot, 1.8f * S, 1.2f, -8.f);
			B.Add(Scarf, Spindle(Knot, End, 0.5f, 4.2f, 1.7f, 0.55f, 0.5f, TScarf));
		}
		Scarf.Shape = [](const FV& P, float D, uint8& Tag)
		{
			return FMath::Abs(D) < 1.5f ? D + 0.22f * (Noise(FV(P.X * 0.8f, P.Y * 0.8f, P.Z * 0.3f)) - 0.5f) * 2.f : D;
		};
		Scarf.Paint = [](const FV& P, const FV& N, uint8& Tag)
		{
			const FV G = P * 0.6f;
			const FV Fr(G.X - FMath::RoundToFloat(G.X), G.Y - FMath::RoundToFloat(G.Y), G.Z - FMath::RoundToFloat(G.Z));
			return Fr.Size() < 0.17f ? Code(214, 208, 192, 0.7f) : TagColor(TScarf);
		};
		Pieces.Add(MoveTemp(Scarf));
	}

	// --- The tricorn hat: felt walls and crown, a twisted gold cord on the brim, a band, a rosette, a skull badge ----
	{
		FPiece Hat;
		Hat.Name = TEXT("Hat");
		Hat.Cell = 0.19f;
		Hat.ColorNoise = 0.05f;
		Hat.Budget = 38000;
		const FV HatO = HP(0.f, -0.6f, 15.2f);
		// Hat space, in the head's design units.
		auto Local = [=](const FV& P) { const FV R = (P - HatO) / HS; return FV(R | L, R | F, R | Up); };
		auto Wall = [](const FV& Q, float& T, float& Hw, float& Ang)
		{
			const float Rt = 19.f * (1.f + 0.012f * FMath::Max(Q.Z, 0.f));
			T = Triangle2D(Q.X, Q.Y, Rt - 5.f) - 3.f;
			Ang = FMath::Atan2(Q.Y, Q.X);
			Hw = 4.6f + 3.2f * (0.5f - 0.5f * FMath::Cos(3.f * (Ang - HALF_PI))) + 0.2f * FMath::Sin(Ang * 5.f + 1.f);
		};
		// Skull and crossbones (design units on the front of the crown); Holes: eyes, nose and teeth.
		auto Badge = [](float X, float Z, float& Holes)
		{
			const float U = X / 1.25f, V = (Z - 7.6f) / 1.25f;
			const float SkullHead = FMath::Sqrt(U * U + FMath::Square(V - 0.4f)) - 1.75f;
			const float Jaw = FMath::Max(FMath::Abs(U) - 1.05f, FMath::Abs(V + 1.35f) - 0.75f);
			const float Bones = FMath::Min(Segment2D(U, V, -2.6f, -3.3f, 2.6f, -1.1f), Segment2D(U, V, 2.6f, -3.3f, -2.6f, -1.1f)) - 0.32f;
			const float Knobs = FMath::Min(FMath::Min(Segment2D(U, V, -2.9f, -3.0f, -2.5f, -3.6f), Segment2D(U, V, 2.9f, -3.0f, 2.5f, -3.6f)),
				FMath::Min(Segment2D(U, V, -2.9f, -1.4f, -2.5f, -0.8f), Segment2D(U, V, 2.9f, -1.4f, 2.5f, -0.8f))) - 0.3f;
			const float Skull = FMath::Min(SkullHead, Jaw);
			Holes = FMath::Max(Skull, FMath::Min(FMath::Min(FMath::Sqrt(FMath::Square(FMath::Abs(U) - 0.7f) + FMath::Square(V - 0.25f)) - 0.5f,
				FMath::Sqrt(U * U + FMath::Square(V + 0.6f)) - 0.22f), FMath::Abs(V + 1.55f) - 0.08f)) * 1.25f;
			return FMath::Min(FMath::Min(Skull, Bones), Knobs) * 1.25f;
		};
		// A ribbon rosette (cockade) on the left wall.
		const FV RosC(12.4f * FMath::Cos(PI * 5.f / 6.f), 12.4f * FMath::Sin(PI * 5.f / 6.f), 4.2f);
		const FV RosN(FMath::Cos(PI * 5.f / 6.f), FMath::Sin(PI * 5.f / 6.f), 0.f);
		auto Rosette = [=](const FV& Q, float& Button)
		{
			const FV R = Q - RosC;
			const float H = R | RosN;
			const FV InPlane = R - RosN * H;
			const float Rho = InPlane.Size();
			const float Phi = FMath::Atan2(InPlane.Z, InPlane | FV(-RosN.Y, RosN.X, 0.f));
			Button = (R - RosN * 0.5f).Size() - 0.6f;
			return FMath::Max(FMath::Abs(H) - (0.35f + 0.12f * FMath::Sin(Phi * 16.f)) * SmoothStep(2.3f, 0.6f, Rho), Rho - 2.1f);
		};
		auto Cord = [](const FV& Q, float T, float Hw, float Ang)
		{
			const float Twist = FMath::Atan2(Q.Z - Hw, T);
			return FMath::Sqrt(T * T + FMath::Square(Q.Z - Hw + 0.1f)) - (0.55f + 0.09f * FMath::Sin(Ang * 150.f + Twist * 2.f));
		};
		Hat.Sdf = [=](const FV& P, uint8& Tag)
		{
			const FV Q = Local(P);
			float Crown = Ellipsoid(FV(Q.X, Q.Y, Q.Z - 3.8f), FV(9.3f, 10.6f, 8.8f));
			float T, Hw, Ang;
			Wall(Q, T, Hw, Ang);
			Tag = TFelt;
			if (FMath::Abs(Crown) < 1.f)
			{
				// Raised band round the crown, embossed badge on its front.
				Crown -= 0.18f * SmoothStep(0.45f, 0.65f, Q.Z) * SmoothStep(2.75f, 2.55f, Q.Z);
				if (Q.Y > 4.f)
				{
					float Holes;
					const float Bd = Badge(Q.X, Q.Z, Holes);
					Crown -= 0.22f * SmoothStep(0.1f, -0.1f, Bd) - 0.3f * SmoothStep(0.08f, -0.08f, Holes);
				}
			}
			const float Walls = SMax(FMath::Abs(T) - 0.45f, FMath::Max(-Q.Z, Q.Z - Hw), 0.5f);
			const float Floor = FMath::Max(T, FMath::Abs(Q.Z - 0.35f) - 0.45f);
			float D = SMin(SMin(Crown, Walls, 1.2f), Floor, 1.f);
			D = SMin(D, Cord(Q, T, Hw, Ang), 0.15f);
			float Button;
			D = SMin(D, Rosette(Q, Button), 0.2f);
			D = FMath::Min(D, Button);
			D = SMax(D, -(Q.Z + 0.2f), 0.3f);
			return D * HS;
		};
		Hat.Paint = [=](const FV& P, const FV& N, uint8& Tag)
		{
			const FV Q = Local(P);
			float T, Hw, Ang;
			Wall(Q, T, Hw, Ang);
			float Button;
			const float Ros = Rosette(Q, Button);
			if (Button < 0.08f)
			{
				Tag = TGold;
			}
			else if (Ros < 0.08f)
			{
				Tag = TRibbon;
			}
			else if (Cord(Q, T, Hw, Ang) < 0.1f)
			{
				Tag = TBraid;
			}
			else
			{
				const float Crown = Ellipsoid(FV(Q.X, Q.Y, Q.Z - 3.8f), FV(9.3f, 10.6f, 8.8f));
				Tag = TFelt;
				if (FMath::Abs(Crown) < 0.45f && T < -1.f)
				{
					float Holes;
					const float Bd = Badge(Q.X, Q.Z, Holes);
					if (Q.Z > 0.5f && Q.Z < 2.7f)
					{
						Tag = TRibbon;
					}
					else if (Q.Y > 4.f && Bd < 0.f)
					{
						Tag = Holes < 0.f ? TBlack : TBone;
					}
				}
			}
			return TagColor(Tag);
		};
		FBox3f HatBox(ForceInit);
		for (int32 c = 0; c < 8; ++c)
		{
			HatBox += HatO + (L * ((c & 1) ? 26.f : -26.f) + F * ((c & 2) ? 26.f : -26.f) + Up * ((c & 4) ? 14.f : -2.f)) * HS;
		}
		Hat.Box = HatBox;
		Hat.Skin = [=](const FV& P, FSkin& W) { W = FSkin::Rigid(BHead); };
		Pieces.Add(MoveTemp(Hat));
	}

	// --- Hands: knuckles, nails, creased joints and a gold ring ----------------------------------------------------
	for (int32 S : { 1, -1 })
	{
		FPiece Hand;
		Hand.Name = S > 0 ? TEXT("HandL") : TEXT("HandR");
		Hand.Cell = 0.14f;
		Hand.ColorNoise = 0.03f;
		Hand.Budget = 18000;
		const FV HA = B.J(Sd(TEXT("hand"), S)), LA = B.J(Sd(TEXT("lowerarm"), S));
		const FV AD = (HA - LA).GetSafeNormal();
		const int32 BHand = B.Bone(Sd(TEXT("hand"), S));
		const uint8 GH = S > 0 ? GHandL : GHandR;
		const uint8 GF0 = S > 0 ? GFingerL0 : GFingerR0;
		B.Add(Hand, Cone(HA - AD * 5.5f, HA + AD * 0.8f, 2.75f, 2.55f, 0.f, TSkin).Rig(BHand, GH, 2.f));
		static const TCHAR* Fingers[4] = { TEXT("index"), TEXT("middle"), TEXT("ring"), TEXT("pinky") };
		static const float Radii[4][4] = { { 1.05f, 0.97f, 0.88f, 0.78f }, { 1.1f, 1.f, 0.9f, 0.8f }, { 1.05f, 0.95f, 0.85f, 0.75f }, { 0.92f, 0.84f, 0.76f, 0.66f } };
		// Which way the palm faces: the fingers curl towards it.
		FV Curl = FV::ZeroVector;
		for (int32 f = 0; f < 4; ++f)
		{
			const FString Base = Fingers[f];
			const FString A = Sd(*(Base + TEXT("_01")), S), Bn = Sd(*(Base + TEXT("_02")), S), Cn = Sd(*(Base + TEXT("_03")), S);
			if (B.Has(A) && B.Has(Bn) && B.Has(Cn))
			{
				Curl += (B.J(Cn) - B.J(Bn)).GetSafeNormal() - (B.J(Bn) - B.J(A)).GetSafeNormal();
			}
		}
		const FV PalmDir = Curl.GetSafeNormal();
		TArray<FV> Joints, JointDir, JointBack;
		auto AddNail = [&](const FV& J, const FV& Tip, float R, int32 Bone, uint8 G)
		{
			const FV Dir = (Tip - J).GetSafeNormal();
			const FV Back = -(PalmDir - Dir * (PalmDir | Dir)).GetSafeNormal();
			FFrame NF;
			NF.O = FMath::Lerp(J, Tip, 0.6f) + Back * (R * 0.8f);
			NF.X = Dir;
			NF.Z = Back;
			NF.Y = NF.Z ^ NF.X;
			B.Add(Hand, Ell(NF, FV((Tip - J).Size() * 0.42f, R * 0.72f, 0.16f), 0.12f, TNail).Rig(Bone, G, 0.5f));
		};
		for (int32 f = 0; f < 4; ++f)
		{
			const FString Base = Fingers[f];
			const FString N1s = Sd(*(Base + TEXT("_01")), S), N2s = Sd(*(Base + TEXT("_02")), S), N3s = Sd(*(Base + TEXT("_03")), S);
			if (!B.Has(N1s) || !B.Has(N2s) || !B.Has(N3s))
			{
				continue;
			}
			const FV J1 = B.J(N1s), J2 = B.J(N2s), J3 = B.J(N3s);
			const FV Tip = J3 + (J3 - J2) * 0.85f;
			const FString Meta = Sd(*(Base + TEXT("_metacarpal")), S);
			const bool bMeta = B.Has(Meta);
			const FV M = bMeta ? B.J(Meta) : HA;
			const int32 BMeta = bMeta ? B.Bone(Meta) : BHand;
			const uint8 G = uint8(GF0 + 1 + f);
			B.Add(Hand, Cone(M, J1, 1.45f, 1.3f, 1.2f, TSkin).Rig(BMeta, GH, 1.5f));
			B.Add(Hand, Cone(J1, J2, Radii[f][0], Radii[f][1], 0.5f, TSkin).Rig(B.Bone(N1s), G, 0.7f));
			B.Add(Hand, Cone(J2, J3, Radii[f][1], Radii[f][2], 0.4f, TSkin).Rig(B.Bone(N2s), G, 0.6f));
			B.Add(Hand, Cone(J3, Tip, Radii[f][2], Radii[f][3], 0.3f, TSkin).Rig(B.Bone(N3s), G, 0.5f));
			// Knuckle
			const FV D1 = (J2 - J1).GetSafeNormal();
			const FV Back1 = -(PalmDir - D1 * (PalmDir | D1)).GetSafeNormal();
			B.Add(Hand, Ell(NormalFrame(J1 + Back1 * (Radii[f][0] * 0.5f), Back1), FV(0.62f, 0.62f, 0.5f), 0.35f, TSkin).Rig(BMeta, GH, 1.5f));
			AddNail(J3, Tip, Radii[f][2], B.Bone(N3s), G);
			for (const FV& J : { J2, J3 })
			{
				Joints.Add(J);
				JointDir.Add(J == J2 ? D1 : (J3 - J2).GetSafeNormal());
				JointBack.Add(Back1);
			}
			if (f == 2 && S > 0)
			{
				// A gold ring on the left ring finger.
				B.Add(Hand, Torus(NormalFrame(FMath::Lerp(J1, J2, 0.42f), D1), FMath::Lerp(Radii[f][0], Radii[f][1], 0.42f) + 0.12f, 0.17f, 0.08f, TGold)
					.Rig(B.Bone(N1s), G, 0.6f));
			}
		}
		const FString T1s = Sd(TEXT("thumb_01"), S), T2s = Sd(TEXT("thumb_02"), S), T3s = Sd(TEXT("thumb_03"), S);
		if (B.Has(T1s) && B.Has(T2s) && B.Has(T3s))
		{
			const FV T1 = B.J(T1s), T2 = B.J(T2s), T3 = B.J(T3s);
			const FV Tip = T3 + (T3 - T2) * 0.9f;
			B.Add(Hand, Cone(FMath::Lerp(HA, T1, 0.25f), T1, 1.75f, 1.5f, 1.2f, TSkin).Rig(BHand, GH, 1.5f));
			B.Add(Hand, Cone(T1, T2, 1.4f, 1.2f, 0.5f, TSkin).Rig(B.Bone(T1s), GF0, 0.7f));
			B.Add(Hand, Cone(T2, T3, 1.2f, 1.05f, 0.4f, TSkin).Rig(B.Bone(T2s), GF0, 0.6f));
			B.Add(Hand, Cone(T3, Tip, 1.05f, 0.88f, 0.3f, TSkin).Rig(B.Bone(T3s), GF0, 0.5f));
			AddNail(T3, Tip, 1.05f, B.Bone(T3s), GF0);
		}
		if (B.Has(Sd(TEXT("index_01"), S)) && B.Has(Sd(TEXT("pinky_01"), S)))
		{
			const FV I1 = B.J(Sd(TEXT("index_01"), S)), P1 = B.J(Sd(TEXT("pinky_01"), S));
			const FV Knuckles = (I1 + P1) * 0.5f;
			FFrame PF = AlongFrame(FMath::Lerp(HA, Knuckles, 0.55f), HA, Knuckles);
			const FV Across = I1 - P1;
			PF.Y = (Across - PF.X * (Across | PF.X)).GetSafeNormal();
			PF.Z = PF.X ^ PF.Y;
			B.Add(Hand, Box(PF, FV((Knuckles - HA).Size() * 0.5f, Across.Size() * 0.5f + 0.7f, 1.35f), 1.f, 1.f, TSkin).Rig(BHand, GH, 1.5f));
		}
		// Creases across the backs of the finger joints.
		Hand.Shape = [Joints, JointDir, JointBack](const FV& P, float D, uint8& Tag)
		{
			if (FMath::Abs(D) > 0.4f || Tag != TSkin)
			{
				return D;
			}
			for (int32 i = 0; i < Joints.Num(); ++i)
			{
				const FV R = P - Joints[i];
				if (R.SizeSquared() < 2.2f && (R | JointBack[i]) > 0.f)
				{
					const float Sa = R | JointDir[i];
					D += Groove(Sa - 0.12f, 0.035f, 0.03f) + Groove(Sa + 0.12f, 0.035f, 0.025f);
				}
			}
			return D;
		};
		Hand.Paint = [](const FV& P, const FV& N, uint8& Tag)
		{
			return Tag == TNail ? TagColor(TNail) : Tag == TGold ? TagColor(TGold) : SkinColor(P);
		};
		Pieces.Add(MoveTemp(Hand));
	}

	// --- The coat: the torso and arms grown by a couple of centimetres, a flared skirt to the knee with its folds,
	// a collar, turned-back cuffs and lapels, raised gold braid, seams, open down the front with a vent at the back ---
	const float CoatGrow = 2.f;
	// Clothes follow the arms but not the hands and fingers, which bend inside the cuffs.
	uint32 NoHands = (1u << GHandL) | (1u << GHandR);
	for (int32 g = GFingerL0; g < GNum; ++g)
	{
		NoHands |= 1u << g;
	}
	// Coat-space helpers, shared by the shape and the paint.
	auto LapelWidth = [=](float Z) { return 4.5f * SmoothStep(BeltZ + 4.f, S4.Z, Z) * SmoothStep(NeckZ + 3.f, NeckZ - 1.f, Z); };
	auto CuffBand = [=](const FV& P)
	{
		float Best = 0.f;
		for (int32 k = 0; k < 2; ++k)
		{
			const FV C = FMath::Lerp(ArmLA[k], ArmHA[k], 0.45f);
			const float T = (P - C) | ArmDir[k];
			const float Radial = ((P - C) - ArmDir[k] * T).Size();
			Best = FMath::Max(Best, SmoothStep(1.1f, 0.8f, FMath::Abs(T - 0.55f)) * (Radial < 9.f ? 1.f : 0.f));
		}
		return Best;
	};
	{
		FPiece Coat;
		Coat.Name = TEXT("Coat");
		Coat.Cell = 0.4f;
		Coat.Budget = 60000;
		for (FPrim Pr : TorsoPrims(CoatGrow, false))
		{
			Pr.Tag = TCoat;
			B.Add(Coat, Pr);
		}
		for (int32 S : { 1, -1 })
		{
			for (FPrim Pr : ArmPrims(S, 1.8f, false))
			{
				Pr.Tag = TCoat;
				B.Add(Coat, Pr);
			}
		}
		B.Add(Coat, Cone(B.Off(S5, 0.f, -1.5f, 2.f), B.Off(S5, 0.f, -3.f, 9.f), 9.2f, 8.4f, 2.f, TCoat));
		B.Add(Coat, Cone(B.Off(S5, 0.f, 0.5f, -2.f), B.Off(Hd, 0.f, 0.f, 6.f), 7.6f, 7.f, 0.6f, TCoat).Cut());
		for (int32 S : { 1, -1 })
		{
			const FV LA = B.J(Sd(TEXT("lowerarm"), S)), HA = B.J(Sd(TEXT("hand"), S));
			const FV AD = (HA - LA).GetSafeNormal();
			B.Add(Coat, Cone(FMath::Lerp(LA, HA, 0.45f), HA + AD * 0.8f, 6.f, 7.f, 0.5f, TCuff));
			B.Add(Coat, Cone(HA - AD * 4.f, HA + AD * 8.f, 3.9f, 4.6f, 1.2f, TCuff).Cut());
			// A rolled edge round the opening.
			B.Add(Coat, Torus(NormalFrame(HA + AD * 0.7f, AD), 4.7f, 0.6f, 0.4f, TCuff));
		}
		Coat.Shape = [=](const FV& P, float D, uint8& Tag)
		{
			const FV R = P - SkirtC;
			const float U = R | L, V = R | F, Z = P.Z;
			const float T = Saturate((Z - HemZ) / (SkirtTopZ - HemZ));
			const float Rx = FMath::Lerp(24.f, 17.5f, T), Ry = FMath::Lerp(20.f, 14.f, T);
			const float E = (FMath::Sqrt(FMath::Square(U / Rx) + FMath::Square(V / Ry)) - 1.f) * FMath::Min(Rx, Ry);
			const float Skirt = FMath::Max(FMath::Abs(E + 1.1f) - 1.1f, FMath::Max(HemZ - Z, Z - (SkirtTopZ + 4.f)));
			if (Skirt < D)
			{
				Tag = TCoat;
			}
			D = SMin(D, Skirt, 2.5f);
			const float Vent = FMath::Max(FMath::Abs(U) - 0.7f, FMath::Max(V + 4.f, Z - (HemZ + 24.f)));
			D = FMath::Max(D, -Vent);
			const float Open = FMath::Max(FMath::Abs(U) - OpenWidth(Z), 3.f - V);
			D = SMax(D, -Open, 0.6f);
			if (FMath::Abs(D) > 2.f)
			{
				return D;
			}
			// Raised braid down the front edges, round the hem and the tops of the cuffs; raised lapel facings.
			const float Edge = FMath::Abs(U) - OpenWidth(Z);
			const float Front = SmoothStep(1.f, 3.f, V);
			D -= 0.28f * Front * SmoothStep(1.35f, 1.f, Edge) * SmoothStep(-0.5f, 0.f, Edge);
			D -= 0.28f * SmoothStep(HemZ + 1.6f, HemZ + 1.2f, Z);
			const float LapelW = LapelWidth(Z);
			if (LapelW > 0.3f)
			{
				D -= 0.3f * Front * SmoothStep(LapelW + 0.2f, LapelW - 0.2f, Edge);
			}
			if (Tag == TCuff)
			{
				D -= 0.25f * CuffBand(P);
			}
			// Folds: deep in the skirt, bunched at the elbows; seams at the armholes, sides and centre back.
			if (Z < SkirtTopZ + 2.f)
			{
				const float Theta = FMath::Atan2(V, U);
				const float Low = SmoothStep(SkirtTopZ, HemZ, Z);
				D += (0.15f + 0.35f * Low) * FMath::Sin(Theta * 11.f + Noise(P * 0.09f) * 4.f);
			}
			for (int32 k = 0; k < 2; ++k)
			{
				const FV Re = P - ArmLA[k];
				const float Dist = Re.Size();
				if (Dist < 10.f)
				{
					D += 0.25f * (1.f - Dist / 10.f) * FMath::Sin((Re | ArmDir[k]) * 1.5f + Noise(P * 0.35f) * 3.f);
				}
				const FV Ru = P - ArmUA[k];
				if (Ru.SizeSquared() < 144.f)
				{
					D += Groove((Ru | ArmUpDir[k]) - 1.5f, 0.25f, 0.1f);
				}
			}
			if (Z > SkirtTopZ && Z < NeckZ && FMath::Abs(U) > 8.f)
			{
				D += Groove(V + 2.f, 0.25f, 0.08f);
			}
			D += Groove(U, 0.25f, 0.08f) * SmoothStep(-1.f, -4.f, V);
			return D + 0.1f * (Fbm(P * 0.2f, 2) - 0.5f);
		};
		Coat.Paint = [=](const FV& P, const FV& N, uint8& Tag)
		{
			if (Tag == TCuff)
			{
				Tag = CuffBand(P) > 0.5f ? TBraid : TCuff;
				return TagColor(Tag);
			}
			const FV R = P - SkirtC;
			const float U = R | L, V = R | F;
			const float Edge = FMath::Abs(U) - OpenWidth(P.Z);
			if ((V > 2.f && Edge < 1.2f && Edge > -0.6f) || P.Z < HemZ + 1.4f)
			{
				Tag = TBraid;
			}
			else if (V > 1.f && LapelWidth(P.Z) > 0.3f && Edge < LapelWidth(P.Z))
			{
				Tag = TCuff; // facing
			}
			else if (P.Z < SkirtTopZ && (N | (L * U + F * V).GetSafeNormal()) < -0.2f)
			{
				Tag = TLining;
			}
			else
			{
				Tag = TCoat;
			}
			return TagColor(Tag);
		};
		// The skirt hangs from the hips and follows the thighs only partly, blending smoothly across the back.
		const int32 BThL = B.Bone(TEXT("thigh_l")), BThR = B.Bone(TEXT("thigh_r"));
		const FRig* RigPtr = &B.Rig;
		Coat.Skin = [=](const FV& P, FSkin& W)
		{
			RigPtr->Weights(P, W, NoHands);
			// Only the skirt itself (the cuffs hang at the same height).
			const FV R = P - SkirtC;
			const float U = R | L, V = R | F;
			const float T = Saturate((P.Z - HemZ) / (SkirtTopZ - HemZ));
			const float Rx = FMath::Lerp(24.f, 17.5f, T), Ry = FMath::Lerp(20.f, 14.f, T);
			const float E = (FMath::Sqrt(FMath::Square(U / Rx) + FMath::Square(V / Ry)) - 1.f) * FMath::Min(Rx, Ry);
			const float Blend = SmoothStep(SkirtTopZ + 6.f, SkirtTopZ - 6.f, P.Z) * SmoothStep(5.f, 1.f, E);
			if (Blend <= 0.f)
			{
				return;
			}
			const float ToLeft = SmoothStep(-9.f, 9.f, U);
			const float Thigh = 0.5f * SmoothStep(SkirtTopZ, HemZ, P.Z);
			FSkin Sk;
			Sk.Add(BPel, 1.f - Thigh);
			Sk.Add(BThL, Thigh * ToLeft);
			Sk.Add(BThR, Thigh * (1.f - ToLeft));
			W.Blend(Sk, Blend);
			W.Finish();
		};
		// The skirt lies outside the shapes' bounds.
		FBox3f CoatBox = Coat.Bounds();
		CoatBox += FBox3f(FV(SkirtC.X, SkirtC.Y, HemZ) - FV(26.f, 26.f, 2.f), FV(SkirtC.X, SkirtC.Y, SkirtTopZ) + FV(26.f, 26.f, 6.f));
		Coat.Box = CoatBox;
		Pieces.Add(MoveTemp(Coat));
	}
	const FPiece CoatPiece = Pieces.Last();
	const FPiece BodyPiece = Pieces[0];

	// --- Gold buttons (domed, rimmed) down both lapels and on the cuffs, pocket flaps, shoe buckles ------------------
	TArray<FPiece> Small;
	auto AddButton = [&](const FPiece& Onto, const FV& Start, const FV& Dir, float Size)
	{
		FV Hit, N;
		if (!ProjectOnto(Onto, Start, Dir, Hit, N))
		{
			UE_LOG(LogProcPirate, Warning, TEXT("A button missed its cloth"));
			return;
		}
		FPiece Btn;
		Btn.Name = TEXT("Button");
		Btn.Cell = 0.06f * Size;
		Btn.Budget = 500;
		Btn.ColorNoise = 0.f;
		const FFrame BFm = NormalFrame(Hit + N * (0.15f * Size), N);
		B.Add(Btn, Ell(BFm, FV(0.85f, 0.85f, 0.4f) * Size, 0.f, TGold));
		B.Add(Btn, Torus(BFm, 0.78f * Size, 0.13f * Size, 0.08f * Size, TGold));
		Btn.Shape = [BFm, Size](const FV& P, float D, uint8& Tag)
		{
			const FV Q = BFm.Local(P) / Size;
			return Q.Z > 0.f ? D + Groove(FMath::Sqrt(Q.X * Q.X + Q.Y * Q.Y) - 0.42f, 0.05f, 0.04f) * Size : D;
		};
		FSkin W;
		Onto.Skin ? Onto.Skin(Hit, W) : B.Rig.Weights(Hit, W);
		Btn.Skin = [W](const FV& P, FSkin& Wt) { Wt = W; };
		Small.Add(MoveTemp(Btn));
	};
	for (int32 S : { 1, -1 })
	{
		for (int32 i = 0; i < 4; ++i)
		{
			const float Z = S4.Z + 6.f - i * 7.5f;
			AddButton(CoatPiece, FV(SkirtC.X, SkirtC.Y, Z) + L * (S * (OpenWidth(Z) + 2.6f)) + F * 45.f, -F, 1.f);
		}
		const int32 k = S > 0 ? 0 : 1;
		const FV Outward = (L * float(S) - ArmDir[k] * ((L * float(S)) | ArmDir[k])).GetSafeNormal();
		for (float T : { 0.6f, 0.75f })
		{
			AddButton(CoatPiece, FMath::Lerp(ArmLA[k], ArmHA[k], T) + Outward * 20.f, -Outward, 0.8f);
		}
	}
	// Pocket flaps on the skirt, hugging the coat's surface, braided round the edge.
	for (int32 S : { 1, -1 })
	{
		const FV Dir = (L * (0.8f * S) + F * 0.6f).GetSafeNormal();
		FV Hit, N;
		if (!ProjectOnto(CoatPiece, FV(SkirtC.X, SkirtC.Y, Pel.Z - 9.f) + Dir * 45.f, -Dir, Hit, N))
		{
			continue;
		}
		FFrame PF;
		PF.O = Hit;
		PF.Z = N;
		PF.X = (Up ^ N).GetSafeNormal();
		PF.Y = N ^ PF.X;
		FPiece Flap;
		Flap.Name = TEXT("Pocket");
		Flap.Cell = 0.18f;
		Flap.Budget = 4000;
		Flap.Sdf = [CoatPiece, PF](const FV& P, uint8& Tag)
		{
			const float Dc = CoatPiece.Eval(P);
			const FV Q = PF.Local(P);
			const float Rect = RoundBox(FV(Q.X, Q.Y, 0.f), FV(6.5f, 3.f, 1.f), 0.8f);
			Tag = TCoat;
			return SMax(FMath::Max(Dc - 0.9f - 0.2f * SmoothStep(-1.f, -0.75f, Rect), -Dc - 0.1f), Rect, 0.3f);
		};
		Flap.Paint = [PF](const FV& P, const FV& Nrm, uint8& Tag)
		{
			const FV Q = PF.Local(P);
			Tag = RoundBox(FV(Q.X, Q.Y, 0.f), FV(6.5f, 3.f, 1.f), 0.8f) > -0.85f ? TBraid : TCoat;
			return TagColor(Tag);
		};
		Flap.Box = FBox3f(Hit - FV(9.f), Hit + FV(9.f));
		FSkin W;
		CoatPiece.Skin(Hit, W);
		Flap.Skin = [W](const FV& P, FSkin& Wt) { Wt = W; };
		Small.Add(MoveTemp(Flap));
	}
	// Buckles on the shoes' insteps.
	auto AddBuckle = [&](const TCHAR* Name, const FPiece& Onto, const FV& Start, const FV& Dir, const FV& Across, const FV& Half)
	{
		FV Hit, N;
		if (!ProjectOnto(Onto, Start, Dir, Hit, N))
		{
			UE_LOG(LogProcPirate, Warning, TEXT("%s missed"), Name);
			return;
		}
		FPiece Bk;
		Bk.Name = Name;
		Bk.Cell = 0.07f;
		Bk.Budget = 3000;
		Bk.ColorNoise = 0.f;
		FFrame BF;
		BF.O = Hit + N * (Half.Z * 0.6f);
		BF.Z = N;
		BF.X = (Across - N * (Across | N)).GetSafeNormal();
		BF.Y = BF.Z ^ BF.X;
		B.Add(Bk, Box(BF, Half, FMath::Min(Half.Z, 0.35f), 0.f, TGold));
		B.Add(Bk, Box(BF, FV(Half.X * 0.62f, Half.Y * 0.55f, Half.Z * 4.f), 0.25f, 0.f, TGold).Cut());
		B.Add(Bk, Cone(BF.World(FV(-Half.X * 0.62f, 0.f, 0.f)), BF.World(FV(Half.X * 0.2f, 0.f, Half.Z * 0.6f)), 0.2f, 0.2f, 0.f, TGold));
		FSkin W;
		Onto.Skin ? Onto.Skin(Hit, W) : B.Rig.Weights(Hit, W);
		Bk.Skin = [W](const FV& P, FSkin& Wt) { Wt = W; };
		Small.Add(MoveTemp(Bk));
	};
	for (int32 S : { 1, -1 })
	{
		const FV FO = B.J(Sd(TEXT("foot"), S)), BA = B.J(Sd(TEXT("ball"), S));
		AddBuckle(TEXT("ShoeBuckle"), BodyPiece, B.Off(FMath::Lerp(FO, BA, 0.5f), 0.f, 0.f, 25.f), -Up, L, FV(1.7f, 1.35f, 0.3f));
	}
	Pieces.Append(MoveTemp(Small));

	// --- Belt (stitched, with holes), buckle and keeper; a pistol pushed into it ------------------------------------
	TArray<FPrim> TorsoBare = TorsoPrims(0.f, false);
	auto TorsoSdf = [TorsoBare](const FV& P) { return EvalPrims(TorsoBare, P); };
	FBox3f TorsoBox(ForceInit);
	for (const FPrim& Pr : TorsoBare)
	{
		TorsoBox += FBox3f(Pr.BC - FV(Pr.BR), Pr.BC + FV(Pr.BR));
	}
	{
		FPiece Probe;
		Probe.Sdf = [=](const FV& P, uint8& Tag) { return TorsoSdf(P) - 1.f; };
		FV Hit, N;
		const bool bFront = ProjectOnto(Probe, FV(SkirtC.X, SkirtC.Y, BeltZ) + F * 45.f, -F, Hit, N);
		TArray<FV> Holes;
		if (bFront)
		{
			for (int32 i = 0; i < 4; ++i)
			{
				FV H, Hn;
				if (ProjectOnto(Probe, Hit + L * (4.4f + 1.7f * i) + F * 20.f, -F, H, Hn))
				{
					Holes.Add(H);
				}
			}
		}
		FPiece Belt;
		Belt.Name = TEXT("Belt");
		Belt.Cell = 0.2f;
		Belt.Budget = 9000;
		Belt.Sdf = [=](const FV& P, uint8& Tag)
		{
			const float Db = TorsoSdf(P);
			Tag = TLeather;
			float D = SMax(FMath::Max(Db - 1.f, -Db - 0.6f), FMath::Abs(P.Z - BeltZ) - 2.6f, 0.5f);
			if (FMath::Abs(D) < 0.6f)
			{
				const FV R = P - SkirtC;
				const float Along = FMath::Atan2(R | F, R | L) * 17.f;
				D += Groove(FMath::Abs(P.Z - BeltZ) - 2.05f, 0.09f, 0.07f) * SmoothStep(-0.3f, 0.3f, FMath::Sin(Along * 2.4f));
				for (const FV& H : Holes)
				{
					D = FMath::Max(D, 0.32f - (P - H).Size());
				}
			}
			return D;
		};
		FBox3f BeltBox = TorsoBox.ExpandBy(2.f);
		BeltBox.Min.Z = BeltZ - 4.f;
		BeltBox.Max.Z = BeltZ + 4.f;
		Belt.Box = BeltBox;
		Pieces.Add(MoveTemp(Belt));

		if (bFront)
		{
			FPiece Buckle;
			Buckle.Name = TEXT("Buckle");
			Buckle.Cell = 0.08f;
			Buckle.Budget = 5000;
			Buckle.ColorNoise = 0.f;
			const FFrame BF = B.Frame(Hit + F * 0.3f);
			B.Add(Buckle, Box(BF, FV(3.4f, 0.45f, 2.7f), 0.35f, 0.f, TGold));
			B.Add(Buckle, Box(BF, FV(2.1f, 2.f, 1.45f), 0.3f, 0.f, TGold).Cut());
			B.Add(Buckle, Cone(BF.World(FV(-2.1f, 0.f, 0.f)), BF.World(FV(0.6f, 0.3f, 0.f)), 0.28f, 0.28f, 0.f, TGold));
			B.Add(Buckle, Box(B.Frame(Hit + F * 0.2f - L * 4.6f), FV(0.55f, 0.45f, 2.85f), 0.2f, 0.f, TLeather));
			// A bevelled, engraved frame.
			Buckle.Shape = [BF](const FV& P, float D, uint8& Tag)
			{
				if (Tag != TGold || FMath::Abs(D) > 0.3f)
				{
					return D;
				}
				const FV Q = BF.Local(P);
				const float Ring = RoundBox(FV(Q.X, Q.Z, 0.f), FV(2.75f, 2.08f, 1.f), 0.3f);
				return Q.Y > 0.f ? D + Groove(Ring, 0.05f, 0.06f) : D;
			};
			FSkin W;
			B.Rig.Weights(Hit, W);
			Buckle.Skin = [W](const FV& P, FSkin& Wt) { Wt = W; };
			Pieces.Add(MoveTemp(Buckle));
		}

		// A flintlock pistol pushed into the belt on the right: brass barrel with bands, ramrod, lock, trigger.
		const FV PDir = (F * 0.85f - L * 0.53f).GetSafeNormal();
		if (ProjectOnto(Probe, FV(SkirtC.X, SkirtC.Y, BeltZ) + PDir * 45.f, -PDir, Hit, N))
		{
			FPiece Gun;
			Gun.Name = TEXT("Pistol");
			Gun.Cell = 0.11f;
			Gun.ColorNoise = 0.04f;
			Gun.Budget = 10000;
			FFrame GF;
			GF.O = Hit;
			GF.Z = N;
			GF.X = (Up ^ N).GetSafeNormal();
			GF.Y = N ^ GF.X;
			auto G = [&](float X, float Y, float Z) { return GF.World(FV(X, Y, Z)); };
			B.Add(Gun, Cone(G(0.f, 1.f, 0.6f), G(0.f, -13.f, 0.7f), 0.85f, 0.95f, 0.2f, TGold));
			for (float Y : { -3.f, -8.f, -12.6f })
			{
				FFrame RF = GF;
				RF.O = G(0.f, Y, 0.68f);
				RF.Z = GF.Y;
				RF.X = GF.X;
				RF.Y = GF.Z;
				B.Add(Gun, Torus(RF, 0.92f + (Y + 13.f) * -0.006f, 0.14f, 0.06f, TGold));
			}
			B.Add(Gun, Cone(G(0.f, 1.5f, -0.2f), G(0.f, -12.f, -0.1f), 1.15f, 0.95f, 0.3f, TWood));
			B.Add(Gun, Cone(G(0.f, 0.5f, 1.75f), G(0.f, -12.2f, 1.8f), 0.22f, 0.22f, 0.1f, TWood));
			B.Add(Gun, Cone(G(0.f, -12.2f, 1.8f), G(0.f, -12.9f, 1.8f), 0.3f, 0.3f, 0.05f, TGold));
			B.Add(Gun, Box(NormalFrame(G(-0.9f, 2.5f, 0.6f), GF.X), FV(1.1f, 1.8f, 0.3f), 0.2f, 0.2f, TSteel));
			B.Add(Gun, Cone(G(0.f, 3.f, 0.6f), G(0.f, 8.f, 2.4f), 1.25f, 1.45f, 0.5f, TWood));
			B.Add(Gun, Cone(G(0.f, 8.f, 2.4f), G(0.f, 11.5f, 4.4f), 1.45f, 1.7f, 0.5f, TWood));
			B.Add(Gun, Cone(G(0.f, 12.2f, 4.8f), G(0.f, 12.2f, 4.8f), 1.8f, 1.8f, 0.4f, TGold));
			B.Add(Gun, Cone(G(0.f, 3.6f, 1.4f), G(0.f, 4.6f, 2.3f), 0.32f, 0.3f, 0.15f, TSteel));
			B.Add(Gun, Cone(G(0.f, 4.6f, 2.3f), G(0.f, 5.6f, 2.15f), 0.3f, 0.26f, 0.15f, TSteel));
			B.Add(Gun, Box(NormalFrame(G(0.f, 2.f, 1.6f), GF.Y), FV(0.35f, 0.5f, 0.6f), 0.1f, 0.1f, TSteel));
			B.Add(Gun, Cone(G(0.f, 2.2f, 1.3f), G(0.f, 2.6f, 2.f), 0.15f, 0.12f, 0.05f, TSteel));
			FFrame TF;
			TF.O = G(0.f, 2.3f, 2.1f);
			TF.X = GF.Y;
			TF.Y = GF.Z;
			TF.Z = GF.X;
			B.Add(Gun, Torus(TF, 1.1f, 0.18f, 0.2f, TGold));
			// The bore.
			B.Add(Gun, Cone(G(0.f, -14.f, 0.7f), G(0.f, -10.f, 0.68f), 0.38f, 0.38f, 0.05f, TSteel).Cut());
			FSkin W;
			B.Rig.Weights(Hit, W);
			Gun.Skin = [W](const FV& P, FSkin& Wt) { Wt = W; };
			Pieces.Add(MoveTemp(Gun));
		}
	}

	// --- A stitched baldric over the coat, right shoulder to left hip, with a buckle on the chest ---------------------
	TArray<FPrim> CoatTorso = TorsoPrims(CoatGrow, false);
	auto CoatTorsoSdf = [CoatTorso](const FV& P) { return EvalPrims(CoatTorso, P); };
	const FV StrapA = B.Off(FMath::Lerp(B.J(TEXT("clavicle_r")), B.J(TEXT("upperarm_r")), 0.55f), 0.f, 0.f, 7.f);
	const FV StrapB = B.Off(Pel, 16.f, 1.f, -4.f);
	{
		FPiece Strap;
		Strap.Name = TEXT("Baldric");
		Strap.Cell = 0.2f;
		Strap.Budget = 12000;
		const FV Np = ((StrapB - StrapA) ^ F).GetSafeNormal();
		const FV Along = (StrapB - StrapA).GetSafeNormal();
		Strap.Sdf = [=](const FV& P, uint8& Tag)
		{
			const float Dc = CoatTorsoSdf(P);
			Tag = TLeather;
			const float Shell = FMath::Max(Dc - 0.75f, -Dc - 0.15f);
			const float Across = (P - StrapA) | Np;
			const float Band = FMath::Abs(Across) - 2.8f;
			const float ZLim = FMath::Max(StrapB.Z - 6.f - P.Z, P.Z - (StrapA.Z + 6.f));
			float D = SMax(SMax(Shell, Band, 0.25f), ZLim, 0.5f);
			if (FMath::Abs(D) < 0.5f)
			{
				const float Dash = SmoothStep(-0.3f, 0.3f, FMath::Sin(((P - StrapA) | Along) * 2.4f));
				D += Groove(FMath::Abs(Across) - 2.3f, 0.09f, 0.07f) * Dash;
			}
			return D;
		};
		Strap.Box = TorsoBox.ExpandBy(CoatGrow + 2.f);
		Pieces.Add(MoveTemp(Strap));
		FPiece Probe;
		Probe.Sdf = [=](const FV& P, uint8& Tag) { return FMath::Max(CoatTorsoSdf(P) - 0.75f, FMath::Abs((P - StrapA) | Np) - 2.8f); };
		FV Hit, N;
		if (ProjectOnto(Probe, FMath::Lerp(StrapA, StrapB, 0.33f) + F * 40.f, -F, Hit, N))
		{
			FPiece Bk;
			Bk.Name = TEXT("StrapBuckle");
			Bk.Cell = 0.08f;
			Bk.Budget = 4000;
			Bk.ColorNoise = 0.f;
			FFrame BF;
			BF.O = Hit + N * 0.25f;
			BF.Z = N;
			BF.X = (Along - N * (Along | N)).GetSafeNormal();
			BF.Y = BF.Z ^ BF.X;
			B.Add(Bk, Box(BF, FV(2.f, 3.3f, 0.35f), 0.3f, 0.f, TGold));
			B.Add(Bk, Box(BF, FV(1.15f, 2.4f, 1.f), 0.25f, 0.f, TGold).Cut());
			B.Add(Bk, Cone(BF.World(FV(0.f, -2.4f, 0.f)), BF.World(FV(0.f, 0.6f, 0.25f)), 0.22f, 0.22f, 0.f, TGold));
			FSkin W;
			B.Rig.Weights(Hit, W);
			Bk.Skin = [W](const FV& P, FSkin& Wt) { Wt = W; };
			Pieces.Add(MoveTemp(Bk));
		}
	}

	// --- The cutlass: scabbard (leather with brass fittings) and hilt (wire-wrapped grip, cup guard, knuckle bow) -----
	{
		const FV Hip = B.Off(Pel, 21.5f, 3.f, -3.f);
		const FV Ds = (F * -0.62f + Up * -0.74f + L * 0.12f).GetSafeNormal();
		const FV Bend = (Up - Ds * (Up | Ds)).GetSafeNormal();
		const float Len = 66.f;
		auto Curve = [=](float T) { return Hip + Ds * (Len * T) + Bend * (Len * 0.07f * T * T); };

		FPiece Scab;
		Scab.Name = TEXT("Scabbard");
		Scab.Cell = 0.2f;
		Scab.Budget = 8000;
		Scab.ColorNoise = 0.03f;
		for (int32 i = 0; i < 12; ++i)
		{
			const float Ta = i / 12.f, Tb = (i + 1) / 12.f;
			B.Add(Scab, Cone(Curve(Ta), Curve(Tb), FMath::Lerp(1.9f, 1.3f, Ta), FMath::Lerp(1.9f, 1.3f, Tb), 0.3f, Ta >= 0.84f ? TGold : TLeather));
		}
		B.Add(Scab, Cone(Hip - Ds * 0.5f, Curve(0.05f), 2.15f, 2.1f, 0.2f, TGold));
		B.Add(Scab, Cone(Curve(0.43f), Curve(0.47f), 1.85f, 1.82f, 0.15f, TGold));
		B.Add(Scab, Cone(Curve(1.f), Curve(1.f), 1.45f, 1.45f, 0.3f, TGold));
		Scab.Margin = 3.f;
		Scab.Skin = [=](const FV& P, FSkin& W) { W = FSkin::Rigid(BPel); };
		Pieces.Add(MoveTemp(Scab));

		FPiece Hilt;
		Hilt.Name = TEXT("Hilt");
		Hilt.Cell = 0.1f;
		Hilt.Budget = 9000;
		Hilt.ColorNoise = 0.03f;
		const FV Hd2 = -Ds;
		const FV Side = (L - Hd2 * (L | Hd2)).GetSafeNormal();
		const FV Side2 = Hd2 ^ Side;
		B.Add(Hilt, Cone(Hip + Hd2 * 1.f, Hip + Hd2 * 11.5f, 1.3f, 1.1f, 0.4f, TWood));
		B.Add(Hilt, Cone(Hip + Hd2 * 12.4f, Hip + Hd2 * 12.4f, 1.55f, 1.55f, 0.5f, TGold));
		B.Add(Hilt, Torus(NormalFrame(Hip + Hd2 * 11.55f, Hd2), 1.15f, 0.25f, 0.1f, TGold));
		const FV Cc = Hip + Hd2 * 3.8f;
		const FV Q0 = Cc - Hd2 * 0.8f + Side * 3.6f, Q1 = Hip + Hd2 * 6.5f + Side * 3.f, Q2 = Hip + Hd2 * 12.f + Side * 1.f;
		B.Add(Hilt, Cone(Q0, Q1, 0.42f, 0.42f, 0.3f, TGold));
		B.Add(Hilt, Cone(Q1, Q2, 0.42f, 0.42f, 0.3f, TGold));
		B.Add(Hilt, Torus(NormalFrame(Cc - Hd2 * 1.f, Hd2), 3.87f, 0.32f, 0.2f, TGold));
		Hilt.Shape = [=](const FV& P, float D, uint8& Tag)
		{
			// Wire wound round the grip.
			const FV R = P - Hip;
			const float T = R | Hd2;
			if (Tag == TWood && T > 1.3f && T < 11.2f && FMath::Abs(D) < 0.4f)
			{
				const FV Rad = R - Hd2 * T;
				const float Phi = FMath::Atan2(Rad | Side2, Rad | Side);
				D += 0.08f * (0.5f + 0.5f * FMath::Sin(T * 14.f + Phi));
			}
			// A bowl-shaped guard opening towards the grip, pierced with three slots.
			float Cup = FMath::Max(FMath::Abs((P - Cc).Size() - 4.f) - 0.3f, ((P - Cc) | Hd2) + 1.f);
			for (int32 i = 0; i < 3; ++i)
			{
				const float A = (2.f * PI / 3.f) * i + 0.5f;
				const FV SlotC = Cc - Hd2 * 2.4f + (Side * FMath::Cos(A) + Side2 * FMath::Sin(A)) * 3.1f;
				Cup = FMath::Max(Cup, 0.5f - (P - SlotC).Size());
			}
			if (Cup < D)
			{
				Tag = TGold;
			}
			return SMin(D, Cup, 0.4f);
		};
		Hilt.Margin = 5.f;
		Hilt.Skin = [=](const FV& P, FSkin& W) { W = FSkin::Rigid(BPel); };
		Pieces.Add(MoveTemp(Hilt));
	}

	// ---------------------------------------------------------------------------------------------------------
	// Mesh, paint and skin every piece
	// ---------------------------------------------------------------------------------------------------------
	struct FPart
	{
		FPieceMesh M;
		TArray<FColor> C;
		TArray<FSkin> W;
	};
	TArray<FPart> Parts;
	Parts.SetNum(Pieces.Num());
	for (int32 p = 0; p < Pieces.Num(); ++p)
	{
		const double T1 = FPlatformTime::Seconds();
		const FPiece& Pc = Pieces[p];
		FPart& Part = Parts[p];
		Polygonize(Pc, Part.M);
		const int32 NV = Part.M.P.Num();
		Part.C.SetNumUninitialized(NV);
		Part.W.SetNum(NV);
		ParallelFor(NV, [&](int32 v)
		{
			const FV& P = Part.M.P[v];
			uint8 Tag = Part.M.Tag[v];
			FColor C = Pc.Paint ? Pc.Paint(P, Part.M.N[v], Tag) : TagColor(Tag);
			Part.M.Tag[v] = Tag;
			if (Pc.ColorNoise > 0.f)
			{
				const float K = 1.f + Pc.ColorNoise * (2.f * Fbm(P * 0.35f, 3) - 1.f);
				C.R = uint8(FMath::Clamp(FMath::RoundToInt(C.R * K), 0, 255));
				C.G = uint8(FMath::Clamp(FMath::RoundToInt(C.G * K), 0, 255));
				C.B = uint8(FMath::Clamp(FMath::RoundToInt(C.B * K), 0, 255));
			}
			Part.C[v] = C;
			if (Pc.Skin)
			{
				Pc.Skin(P, Part.W[v]);
			}
			else
			{
				B.Rig.Weights(P, Part.W[v]);
			}
		});
		if (Pc.Name != TEXT("Button"))
		{
			UE_LOG(LogProcPirate, Display, TEXT("  %-12s %8d vertices %8d triangles (%.2fs)"), *Pc.Name, NV, Part.M.Idx.Num() / 3, FPlatformTime::Seconds() - T1);
		}
	}

	// Everything together, for ambient occlusion and to find surfaces buried inside other parts.
	TArray<FBox3f> Boxes;
	for (const FPiece& Pc : Pieces)
	{
		Boxes.Add(Pc.Bounds());
	}
	auto SceneSdf = [&](const FV& P, int32 Skip)
	{
		float D = 1e9f;
		for (int32 p = 0; p < Pieces.Num(); ++p)
		{
			if (p == Skip)
			{
				continue;
			}
			const float BoxD = FMath::Sqrt(Boxes[p].ComputeSquaredDistanceToPoint(P));
			if (BoxD >= D)
			{
				continue;
			}
			D = FMath::Min(D, Pieces[p].Eval(P));
		}
		return D;
	};

	const double T2 = FPlatformTime::Seconds();
	int32 Culled = 0;
	for (int32 p = 0; p < Parts.Num(); ++p)
	{
		FPart& Part = Parts[p];
		const int32 NV = Part.M.P.Num();
		TArray<uint8> Buried;
		Buried.SetNumZeroed(NV);
		ParallelFor(NV, [&](int32 v)
		{
			const FV& P = Part.M.P[v];
			const FV& N = Part.M.N[v];
			Buried[v] = SceneSdf(P, p) < -Pieces[p].BuryDepth ? 1 : 0;
			// Ambient occlusion from the distance to everything just above the surface.
			float Occ = 0.f;
			float Weight = 1.f;
			for (int32 i = 1; i <= 5; ++i)
			{
				const float H = 0.35f + 0.55f * i * i;
				const float D = FMath::Min(SceneSdf(P + N * H, INDEX_NONE), H);
				Occ += (H - FMath::Max(D, 0.f)) / H * Weight;
				Weight *= 0.75f;
			}
			const float AO = FMath::Clamp(1.f - 0.3f * Occ, 0.3f, 1.f);
			FColor& C = Part.C[v];
			C.R = uint8(FMath::RoundToInt(C.R * AO));
			C.G = uint8(FMath::RoundToInt(C.G * AO));
			C.B = uint8(FMath::RoundToInt(C.B * AO));
		});
		TArray<uint32> Kept;
		Kept.Reserve(Part.M.Idx.Num());
		for (int32 t = 0; t < Part.M.Idx.Num(); t += 3)
		{
			const uint32 A = Part.M.Idx[t], Bv = Part.M.Idx[t + 1], C = Part.M.Idx[t + 2];
			if (Buried[A] && Buried[Bv] && Buried[C])
			{
				++Culled;
				continue;
			}
			Kept.Add(A);
			Kept.Add(Bv);
			Kept.Add(C);
		}
		Part.M.Idx = MoveTemp(Kept);
		DropSpecks(Part.M);
	}
	UE_LOG(LogProcPirate, Display, TEXT("  occlusion and buried surfaces: %.1fs"), FPlatformTime::Seconds() - T2);

	// Simplify each part to its budget (in parallel), then twice more for the distant LODs.
	const double T3 = FPlatformTime::Seconds();
	auto Simplify = [&](TArray<FPart>& Set, float Fraction, float MaxCost, bool bKeepBorders, bool bLog)
	{
		TArray<int32> Before;
		TArray<float> Worst;
		Before.SetNum(Set.Num());
		Worst.SetNum(Set.Num());
		ParallelFor(Set.Num(), [&](int32 p)
		{
			Before[p] = Set[p].M.Idx.Num() / 3;
			Worst[p] = Decimate(Set[p].M, Set[p].C, FMath::Max(60, FMath::RoundToInt(Pieces[p].Budget * Fraction)), MaxCost, bKeepBorders);
		});
		for (int32 p = 0; p < Set.Num() && bLog; ++p)
		{
			if (Pieces[p].Name != TEXT("Button"))
			{
				UE_LOG(LogProcPirate, Display, TEXT("  %-12s simplified %7d -> %6d triangles (worst cost %.4f)"), *Pieces[p].Name, Before[p], Set[p].M.Idx.Num() / 3, Worst[p]);
			}
		}
	};
	auto Merge = [&](const TArray<FPart>& Set, FMesh& Out)
	{
		Out = FMesh();
		for (const FPart& Part : Set)
		{
			TArray<int32> Remap;
			Remap.Init(INDEX_NONE, Part.M.P.Num());
			for (uint32 I : Part.M.Idx)
			{
				if (Remap[I] == INDEX_NONE)
				{
					Remap[I] = Out.Positions.Num();
					Out.Positions.Add(Part.M.P[I]);
					Out.Normals.Add(Part.M.N[I]);
					Out.Colors.Add(Part.C[I]);
					Out.Surface.Add(TagSurface(Part.M.Tag[I]));
					const FSkin& W = Part.W[I];
					for (int32 k = 0; k < FMesh::MaxInfluences; ++k)
					{
						Out.Bones.Add(k < W.Num ? W.Bone[k] : INDEX_NONE);
						Out.Weights.Add(k < W.Num ? W.W[k] : 0.f);
					}
				}
				Out.Indices.Add(uint32(Remap[I]));
			}
		}
	};
	Simplify(Parts, 1.f, 0.08f, true, true);
	OutLODs.SetNum(3);
	Merge(Parts, OutLODs[0]);
	Simplify(Parts, 0.3f, 1.5f, false, false);
	Merge(Parts, OutLODs[1]);
	Simplify(Parts, 0.1f, 3.f, false, false);
	Merge(Parts, OutLODs[2]);
	UE_LOG(LogProcPirate, Display, TEXT("  simplification: %.1fs"), FPlatformTime::Seconds() - T3);

	const FBox3f Bounds(OutLODs[0].Positions);
	UE_LOG(LogProcPirate, Display, TEXT("Pirate: %d vertices, %d triangles (LOD1 %d, LOD2 %d; %d buried triangles dropped), %d parts, %d rig shapes, bounds %s, %.1fs"),
		OutLODs[0].NumVertices(), OutLODs[0].NumTriangles(), OutLODs[1].NumTriangles(), OutLODs[2].NumTriangles(), Culled, Pieces.Num(), B.Rig.Prims.Num(),
		*Bounds.GetSize().ToString(), FPlatformTime::Seconds() - T0);
	return OutLODs[0].NumTriangles() > 0;
}

// ---------------------------------------------------------------------------------------------------------
// Preview
// ---------------------------------------------------------------------------------------------------------

namespace
{
struct FSheet
{
	int32 W = 0, H = 0;
	TArray<FLinearColor> Px;
	TArray<float> Depth;
};

struct FDraw
{
	const TArray<FV>* P = nullptr;
	const TArray<FV>* N = nullptr;
	const TArray<FColor>* C = nullptr;
	const TArray<uint32>* Idx = nullptr;
};

void DrawPanel(FSheet& S, int32 X0, int32 Y0, int32 PW, int32 PH, const FDraw& M, float YawDeg, const FV& Left, const FV& Fwd, const FBox3f* Focus,
	const TArray<TPair<FV, FV>>* Lines)
{
	const FV Up(0, 0, 1);
	const float Yaw = FMath::DegreesToRadians(YawDeg);
	const FV Cam = Fwd * FMath::Cos(Yaw) + Left * FMath::Sin(Yaw);
	const FV Right = Left * FMath::Cos(Yaw) - Fwd * FMath::Sin(Yaw);
	// Background
	for (int32 y = 0; y < PH; ++y)
	{
		const float T = float(y) / PH;
		const FLinearColor Bg = FMath::Lerp(FLinearColor(0.32f, 0.36f, 0.42f), FLinearColor(0.12f, 0.13f, 0.15f), T);
		for (int32 x = 0; x < PW; ++x)
		{
			S.Px[(Y0 + y) * S.W + X0 + x] = Bg;
			S.Depth[(Y0 + y) * S.W + X0 + x] = -1e30f;
		}
	}
	const TArray<FV>& P = *M.P;
	// Framing
	float MinX = 1e30f, MaxX = -1e30f, MinY = 1e30f, MaxY = -1e30f;
	auto Fit = [&](const FV& Q)
	{
		const float X = Q | Right, Y = Q | Up;
		MinX = FMath::Min(MinX, X); MaxX = FMath::Max(MaxX, X);
		MinY = FMath::Min(MinY, Y); MaxY = FMath::Max(MaxY, Y);
	};
	if (Focus)
	{
		for (int32 c = 0; c < 8; ++c)
		{
			Fit(FV((c & 1) ? Focus->Max.X : Focus->Min.X, (c & 2) ? Focus->Max.Y : Focus->Min.Y, (c & 4) ? Focus->Max.Z : Focus->Min.Z));
		}
	}
	else
	{
		for (const FV& Q : P)
		{
			Fit(Q);
		}
	}
	const float Scale = FMath::Min(PW * 0.92f / FMath::Max(MaxX - MinX, 1.f), PH * 0.95f / FMath::Max(MaxY - MinY, 1.f));
	const float CX = (MinX + MaxX) * 0.5f, CY = (MinY + MaxY) * 0.5f;
	auto Project = [&](const FV& Q, float& SX, float& SY)
	{
		SX = X0 + PW * 0.5f + ((Q | Right) - CX) * Scale;
		SY = Y0 + PH * 0.5f - ((Q | Up) - CY) * Scale;
	};

	// Per-vertex lighting: a key light from the upper left, a fill from the right, sky ambient and a rim.
	const FV Key = (Cam * 0.55f - Right * 0.6f + Up * 0.6f).GetSafeNormal();
	const FV Fill = (Cam * 0.6f + Right * 0.75f + Up * 0.05f).GetSafeNormal();
	const FV Half = (Key + Cam).GetSafeNormal();
	TArray<FLinearColor> Lit;
	Lit.SetNumUninitialized(P.Num());
	ParallelFor(P.Num(), [&](int32 i)
	{
		const FV N = (*M.N)[i];
		const FColor C = (*M.C)[i];
		const FLinearColor A = FLinearColor::FromSRGBColor(FColor(C.R, C.G, C.B, 255));
		const bool bMetal = C.A >= 128;
		const float Rough = FMath::Clamp((bMetal ? C.A - 128 : C.A) / 127.f, 0.05f, 1.f);
		const float Dk = FMath::Max(N | Key, 0.f), Df = FMath::Max(N | Fill, 0.f);
		const float Amb = 0.2f + 0.1f * (N | Up);
		const float Spec = FMath::Pow(FMath::Max(N | Half, 0.f), FMath::Lerp(120.f, 4.f, Rough)) * (1.f - Rough) * Dk;
		const float Rim = FMath::Pow(1.f - FMath::Max(N | Cam, 0.f), 3.f) * 0.15f;
		FLinearColor Out = bMetal ? A * (0.3f * (Dk + Amb) + Spec * 3.f + 0.12f) : A * (Dk * 1.05f + Df * 0.35f + Amb) + FLinearColor::White * (Spec * 0.3f);
		Out += FLinearColor(Rim, Rim, Rim * 1.1f);
		Out.A = 1.f;
		Lit[i] = Out;
	});

	const TArray<uint32>& Idx = *M.Idx;
	for (int32 t = 0; t + 2 < Idx.Num(); t += 3)
	{
		const int32 I0 = Idx[t], I1 = Idx[t + 1], I2 = Idx[t + 2];
		const FV Nf = (P[I2] - P[I0]) ^ (P[I1] - P[I0]);
		const bool bBack = (Nf | Cam) < 0.f;
		float X[3], Y[3], Z[3];
		const int32 I[3] = { I0, I1, I2 };
		for (int32 k = 0; k < 3; ++k)
		{
			Project(P[I[k]], X[k], Y[k]);
			Z[k] = P[I[k]] | Cam;
		}
		const float Area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
		if (FMath::Abs(Area) < 1e-6f)
		{
			continue;
		}
		const int32 BX0 = FMath::Max(X0, FMath::FloorToInt(FMath::Min3(X[0], X[1], X[2])));
		const int32 BX1 = FMath::Min(X0 + PW - 1, FMath::CeilToInt(FMath::Max3(X[0], X[1], X[2])));
		const int32 BY0 = FMath::Max(Y0, FMath::FloorToInt(FMath::Min3(Y[0], Y[1], Y[2])));
		const int32 BY1 = FMath::Min(Y0 + PH - 1, FMath::CeilToInt(FMath::Max3(Y[0], Y[1], Y[2])));
		for (int32 y = BY0; y <= BY1; ++y)
		{
			for (int32 x = BX0; x <= BX1; ++x)
			{
				const float PX = x + 0.5f, PY = y + 0.5f;
				const float W0 = ((X[1] - PX) * (Y[2] - PY) - (X[2] - PX) * (Y[1] - PY)) / Area;
				const float W1 = ((X[2] - PX) * (Y[0] - PY) - (X[0] - PX) * (Y[2] - PY)) / Area;
				const float W2 = 1.f - W0 - W1;
				if (W0 < -1e-4f || W1 < -1e-4f || W2 < -1e-4f)
				{
					continue;
				}
				const float Dz = W0 * Z[0] + W1 * Z[1] + W2 * Z[2];
				float& Db = S.Depth[y * S.W + x];
				if (Dz <= Db)
				{
					continue;
				}
				Db = Dz;
				S.Px[y * S.W + x] = bBack ? FLinearColor(0.9f, 0.f, 0.9f) : Lit[I0] * W0 + Lit[I1] * W1 + Lit[I2] * W2;
			}
		}
	}
	if (Lines)
	{
		for (const TPair<FV, FV>& Ln : *Lines)
		{
			float AX, AY, BX, BY;
			Project(Ln.Key, AX, AY);
			Project(Ln.Value, BX, BY);
			const int32 Steps = FMath::Max(1, FMath::CeilToInt(FMath::Max(FMath::Abs(BX - AX), FMath::Abs(BY - AY))));
			for (int32 s = 0; s <= Steps; ++s)
			{
				const int32 x = FMath::RoundToInt(FMath::Lerp(AX, BX, float(s) / Steps));
				const int32 y = FMath::RoundToInt(FMath::Lerp(AY, BY, float(s) / Steps));
				if (x >= X0 && x < X0 + PW && y >= Y0 && y < Y0 + PH)
				{
					S.Px[y * S.W + x] = FLinearColor(1.f, 0.15f, 0.1f);
				}
			}
		}
	}
}

void SkinPositions(const FMesh& M, const TArray<FTransform>& Rest, const TArray<FTransform>& Pose, TArray<FV>& OutP, TArray<FV>& OutN)
{
	TArray<FTransform> Skin;
	Skin.SetNum(Rest.Num());
	for (int32 b = 0; b < Rest.Num(); ++b)
	{
		Skin[b] = Rest[b].Inverse() * (Pose.IsValidIndex(b) ? Pose[b] : Rest[b]);
	}
	OutP.SetNumUninitialized(M.NumVertices());
	OutN.SetNumUninitialized(M.NumVertices());
	ParallelFor(M.NumVertices(), [&](int32 v)
	{
		FVector Pos(0), Nrm(0);
		for (int32 k = 0; k < FMesh::MaxInfluences; ++k)
		{
			const int32 Bn = M.Bones[v * FMesh::MaxInfluences + k];
			const float W = M.Weights[v * FMesh::MaxInfluences + k];
			if (Bn == INDEX_NONE || W <= 0.f)
			{
				continue;
			}
			Pos += Skin[Bn].TransformPosition(FVector(M.Positions[v])) * W;
			Nrm += Skin[Bn].TransformVector(FVector(M.Normals[v])) * W;
		}
		OutP[v] = FV(Pos);
		OutN[v] = FV(Nrm.GetSafeNormal());
	});
}
} // namespace

void RenderPreview(const FMesh& Mesh, const FReferenceSkeleton& Ref, const TArray<FPreviewPose>& Poses, const FMesh* Reference, const FString& File)
{
	TArray<FTransform> Rest;
	ComponentPose(Ref, Rest);
	FV Left, Fwd;
	BodyAxes(Ref, Rest, Left, Fwd);

	const int32 PW = 380, PH = 620, Cols = 4, Rows = 3;
	FSheet S;
	S.W = PW * Cols;
	S.H = PH * Rows;
	S.Px.SetNum(S.W * S.H);
	S.Depth.SetNum(S.W * S.H);

	TArray<TPair<FV, FV>> Bones;
	for (int32 b = 0; b < Rest.Num(); ++b)
	{
		const int32 Parent = Ref.GetParentIndex(b);
		if (Parent != INDEX_NONE && Parent != 0)
		{
			Bones.Add({ FV(Rest[Parent].GetLocation()), FV(Rest[b].GetLocation()) });
		}
	}
	FDraw Base{ &Mesh.Positions, &Mesh.Normals, &Mesh.Colors, &Mesh.Indices };
	auto Panel = [&](int32 Index, const FDraw& D, float Yaw, const FBox3f* Focus, const TArray<TPair<FV, FV>>* Lines)
	{
		DrawPanel(S, (Index % Cols) * PW, (Index / Cols) * PH, PW, PH, D, Yaw, Left, Fwd, Focus, Lines);
	};
	Panel(0, Base, 0.f, nullptr, nullptr);
	Panel(1, Base, 35.f, nullptr, nullptr);
	Panel(2, Base, 90.f, nullptr, &Bones);
	Panel(3, Base, 180.f, nullptr, nullptr);
	int32 Next = 4;
	if (Reference)
	{
		FDraw RefDraw{ &Reference->Positions, &Reference->Normals, &Reference->Colors, &Reference->Indices };
		Panel(Next++, RefDraw, 0.f, nullptr, &Bones);
		Panel(Next++, RefDraw, 90.f, nullptr, &Bones);
	}
	TArray<TArray<FV>> PosedP, PosedN;
	PosedP.SetNum(Poses.Num());
	PosedN.SetNum(Poses.Num());
	for (int32 i = 0; i < Poses.Num() && Next < 9; ++i)
	{
		SkinPositions(Mesh, Rest, Poses[i].Bones, PosedP[i], PosedN[i]);
		// The most stretched triangles, and what their vertices are skinned to.
		TArray<TPair<float, int32>> Stretch;
		for (int32 t = 0; t + 2 < Mesh.Indices.Num(); t += 3)
		{
			float Ratio = 0.f;
			for (int32 k = 0; k < 3; ++k)
			{
				const uint32 A = Mesh.Indices[t + k], Bv = Mesh.Indices[t + (k + 1) % 3];
				const float R0 = (Mesh.Positions[A] - Mesh.Positions[Bv]).Size();
				const float R1 = (PosedP[i][A] - PosedP[i][Bv]).Size();
				Ratio = FMath::Max(Ratio, (R1 + 0.05f) / (R0 + 0.05f));
			}
			if (Ratio > 2.5f)
			{
				Stretch.Add({ Ratio, t });
			}
		}
		Stretch.Sort([](const TPair<float, int32>& A, const TPair<float, int32>& Bp) { return A.Key > Bp.Key; });
		UE_LOG(LogProcPirate, Display, TEXT("Pose %s: %d triangles stretched over 2.5x"), *Poses[i].Name, Stretch.Num());
		for (int32 j = 0; j < FMath::Min(6, Stretch.Num()); ++j)
		{
			FString Desc;
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 V = Mesh.Indices[Stretch[j].Value + k];
				Desc += FString::Printf(TEXT(" [%s"), *Mesh.Positions[V].ToString());
				for (int32 w = 0; w < FMesh::MaxInfluences; ++w)
				{
					const int32 Bn = Mesh.Bones[V * FMesh::MaxInfluences + w];
					if (Bn != INDEX_NONE)
					{
						Desc += FString::Printf(TEXT(" %s=%.2f"), *Ref.GetBoneName(Bn).ToString(), Mesh.Weights[V * FMesh::MaxInfluences + w]);
					}
				}
				Desc += TEXT("]");
			}
			UE_LOG(LogProcPirate, Display, TEXT("  x%.1f%s"), Stretch[j].Key, *Desc);
		}
		FDraw D{ &PosedP[i], &PosedN[i], &Mesh.Colors, &Mesh.Indices };
		Panel(Next++, D, i % 2 == 0 ? 35.f : -35.f, nullptr, nullptr);
	}
	// Close-ups: the head from the front, from the patch side, and the left hand.
	const int32 HeadI = Ref.FindBoneIndex(TEXT("head"));
	const FV HeadP(Rest[HeadI].GetLocation());
	const FBox3f HeadBox(HeadP + FV(-16.f, -16.f, -9.f), HeadP + FV(16.f, 16.f, 25.f));
	Next = FMath::Max(Next, 9);
	Panel(Next++, Base, 0.f, &HeadBox, nullptr);
	Panel(Next++, Base, -40.f, &HeadBox, nullptr);
	const int32 HandI = Ref.FindBoneIndex(TEXT("hand_l"));
	if (HandI != INDEX_NONE && Next < Cols * Rows)
	{
		const FV HandP(Rest[HandI].GetLocation());
		const FBox3f HandBox(HandP - FV(11.f), HandP + FV(11.f));
		Panel(Next++, Base, 70.f, &HandBox, nullptr);
	}

	auto Save = [](const FSheet& Sh, const FString& Name)
	{
		TArray<FColor> Out;
		Out.SetNumUninitialized(Sh.Px.Num());
		for (int32 i = 0; i < Sh.Px.Num(); ++i)
		{
			FLinearColor C = Sh.Px[i];
			C.R = FMath::Clamp(C.R, 0.f, 1.f);
			C.G = FMath::Clamp(C.G, 0.f, 1.f);
			C.B = FMath::Clamp(C.B, 0.f, 1.f);
			C.A = 1.f;
			Out[i] = C.ToFColor(true);
		}
		FImageUtils::SaveImageByExtension(*Name, FImageView(Out.GetData(), Sh.W, Sh.H));
		UE_LOG(LogProcPirate, Display, TEXT("Wrote %s"), *Name);
	};
	Save(S, File);

	// Close-ups at a higher resolution: the face from the front and the left, a hand, the chest and belt.
	const int32 DW = 900;
	FSheet Detail;
	Detail.W = DW * 2;
	Detail.H = DW * 2;
	Detail.Px.SetNum(Detail.W * Detail.H);
	Detail.Depth.SetNum(Detail.W * Detail.H);
	auto DPanel = [&](int32 Index, float Yaw, const FBox3f& Focus)
	{
		DrawPanel(Detail, (Index % 2) * DW, (Index / 2) * DW, DW, DW, Base, Yaw, Left, Fwd, &Focus, nullptr);
	};
	const FBox3f Face(HeadP + FV(-12.f, -12.f, -5.f), HeadP + FV(12.f, 12.f, 19.f));
	DPanel(0, 0.f, Face);
	DPanel(1, 40.f, Face);
	if (HandI != INDEX_NONE)
	{
		const FV HandP(Rest[HandI].GetLocation());
		DPanel(2, 70.f, FBox3f(HandP - FV(9.f), HandP + FV(9.f)));
	}
	const int32 ChestI = Ref.FindBoneIndex(TEXT("spine_02"));
	if (ChestI != INDEX_NONE)
	{
		const FV ChestP(Rest[ChestI].GetLocation());
		DPanel(3, 15.f, FBox3f(ChestP + FV(-16.f, -16.f, -14.f), ChestP + FV(16.f, 16.f, 22.f)));
	}
	Save(Detail, FPaths::GetBaseFilename(File, false) + TEXT("_Detail.png"));
}

} // namespace ProcPirate

#endif // WITH_EDITOR
