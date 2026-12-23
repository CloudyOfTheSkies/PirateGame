// The surface textures of the settlements' buildings (see OceanBuildingKit.h): plaster, stone, brick, boards, beams,
// thatch, tiles, shingles, cobbles, earth and turf, each worked out point by point as a relief (metres) and a colour (a
// multiplier of the face's own colour), so that it tiles without a seam and its normal map matches.

#include "OceanBuildingKit.h"

#include "Async/ParallelFor.h"
#include "ProcWorldNoise.h"

namespace OceanBuildings
{
namespace
{
	/** A point of a surface: its relief (m), and its colour as a multiplier (sRGB, 1: the face's own colour). */
	struct FPoint
	{
		float H = 0.f;
		FVector3f M = FVector3f(1.f, 1.f, 1.f);
	};

	int32 Wrap(int32 V, int32 P) { return ((V % P) + P) % P; }
	float Rand(int32 X, int32 Y, uint32 Seed) { return FProcNoise::HashToUnit(FProcNoise::Hash(uint32(X), uint32(Y), Seed, 0x7E87u)); }
	float Smooth(float A, float B, float X)
	{
		const float T = FMath::Clamp((X - A) / (B - A), 0.f, 1.f);
		return T * T * (3.f - 2.f * T);
	}

	/** Gradient noise, roughly -1..1, Px by Py cells to the tile (U and V 0..1). */
	float Noise(float U, float V, int32 Px, int32 Py, uint32 Seed)
	{
		const float X = U * Px, Y = V * Py;
		const int32 X0 = FMath::FloorToInt32(X), Y0 = FMath::FloorToInt32(Y);
		const float Fx = X - X0, Fy = Y - Y0;
		auto Corner = [&](int32 Dx, int32 Dy)
		{
			const float A = Rand(Wrap(X0 + Dx, Px), Wrap(Y0 + Dy, Py), Seed) * 6.2831853f;
			return FMath::Cos(A) * (Fx - Dx) + FMath::Sin(A) * (Fy - Dy);
		};
		const float Sx = Fx * Fx * Fx * (Fx * (Fx * 6.f - 15.f) + 10.f), Sy = Fy * Fy * Fy * (Fy * (Fy * 6.f - 15.f) + 10.f);
		return FMath::Lerp(FMath::Lerp(Corner(0, 0), Corner(1, 0), Sx), FMath::Lerp(Corner(0, 1), Corner(1, 1), Sx), Sy) * 1.5f;
	}
	float Fbm(float U, float V, int32 Px, int32 Py, int32 Octaves, uint32 Seed)
	{
		float Sum = 0.f, Amp = 0.5f, Norm = 0.f;
		for (int32 o = 0; o < Octaves; ++o)
		{
			Sum += Noise(U, V, Px << o, Py << o, Seed + uint32(o) * 101u) * Amp;
			Norm += Amp;
			Amp *= 0.5f;
		}
		return Sum / Norm;
	}

	/** Cells round a jittered grid of points: how far to the nearest point and to the edge of its cell (cells), and which it is. */
	struct FCell
	{
		float Near = 8.f, Edge = 8.f, Id = 0.f, Id2 = 0.f;
	};
	FCell Cells(float U, float V, int32 Px, int32 Py, float Jitter, uint32 Seed)
	{
		const float X = U * Px, Y = V * Py;
		const int32 X0 = FMath::FloorToInt32(X), Y0 = FMath::FloorToInt32(Y);
		auto PointAt = [&](int32 Cx, int32 Cy)
		{
			const int32 Wx = Wrap(Cx, Px), Wy = Wrap(Cy, Py);
			return FVector2f(Cx + 0.5f + (Rand(Wx, Wy, Seed) - 0.5f) * Jitter, Cy + 0.5f + (Rand(Wx, Wy, Seed + 7u) - 0.5f) * Jitter);
		};
		const FVector2f Here(X, Y);
		FCell C;
		FVector2f Best(0.f, 0.f);
		int32 Bx = 0, By = 0;
		for (int32 j = -1; j <= 1; ++j)
		{
			for (int32 i = -1; i <= 1; ++i)
			{
				const FVector2f P = PointAt(X0 + i, Y0 + j);
				const float D = (P - Here).SizeSquared();
				if (D < C.Near)
				{
					C.Near = D;
					Best = P;
					Bx = X0 + i;
					By = Y0 + j;
				}
			}
		}
		C.Near = FMath::Sqrt(C.Near);
		for (int32 j = -2; j <= 2; ++j)
		{
			for (int32 i = -2; i <= 2; ++i)
			{
				if (i == 0 && j == 0)
				{
					continue;
				}
				const FVector2f P = PointAt(Bx + i, By + j);
				const FVector2f Across = P - Best;
				if (Across.SizeSquared() > 1e-6f)
				{
					C.Edge = FMath::Min(C.Edge, FVector2f::DotProduct((Best + P) * 0.5f - Here, Across.GetSafeNormal()));
				}
			}
		}
		C.Id = Rand(Wrap(Bx, Px), Wrap(By, Py), Seed + 13u);
		C.Id2 = Rand(Wrap(Bx, Px), Wrap(By, Py), Seed + 29u);
		return C;
	}

	/** A row cut into N pieces of uneven lengths: which piece, how far from its nearer end (0..0.5 of a tile). */
	void Pieces(float U, int32 Row, int32 N, float Jitter, uint32 Seed, int32& Piece, float& EndDist, float& Along)
	{
		const float Off = Rand(Row, 91, Seed);
		const float X = U * N + Off * N;
		auto Cut = [&](int32 k) { return k + (Rand(Wrap(k, N), Row, Seed + 3u) - 0.5f) * Jitter; };
		int32 k = FMath::FloorToInt32(X);
		if (X < Cut(k))
		{
			--k;
		}
		else if (X >= Cut(k + 1))
		{
			++k;
		}
		const float A = Cut(k), B = Cut(k + 1);
		Piece = Wrap(k, N);
		EndDist = FMath::Min(X - A, B - X) / N;
		Along = (X - A) / FMath::Max(B - A, 1e-4f);
	}

	FVector3f Tint(float Warm, float Light) { return FVector3f(Light * (1.f + Warm), Light, Light * (1.f - Warm)); }

	FPoint PlasterAt(float U, float V)
	{
		FPoint P;
		const float Broad = Fbm(U, V, 3, 3, 4, 11u), Trowel = Fbm(U, V, 9, 14, 3, 12u), Grit = Noise(U, V, 260, 260, 13u);
		P.H = Broad * 0.0035f + Trowel * 0.0016f + Grit * 0.0003f;
		float Light = 1.f + Broad * 0.07f + Trowel * 0.05f + Grit * 0.025f;
		// Hairline cracks, here and there.
		const float Wx = Noise(U, V, 12, 12, 14u) * 0.02f, Wy = Noise(U, V, 12, 12, 15u) * 0.02f;
		const FCell C = Cells(U + Wx, V + Wy, 4, 4, 0.9f, 16u);
		const float Crack = (1.f - Smooth(0.f, 0.008f, C.Edge)) * Smooth(0.1f, 0.35f, Noise(U, V, 4, 4, 17u));
		P.H -= Crack * 0.0015f;
		Light *= 1.f - 0.28f * Crack;
		// Damp, patchy stains.
		const float Stain = Smooth(0.15f, 0.6f, Fbm(U, V, 2, 5, 4, 18u));
		P.M = Tint(0.035f * Stain, Light * (1.f - 0.09f * Stain));
		return P;
	}

	FPoint AshlarAt(float U, float V)
	{
		// Dressed blocks in eight courses of 24-36 cm (each course its own height), blocks of uneven lengths, the joints a
		// finger wide; the arrises chipped here and there, rain streaks down the face, lichen in patches.
		FPoint P;
		constexpr int32 NumRows = 8;
		constexpr float RowM = 2.4f / NumRows;
		const float Rows = V * NumRows;
		auto Bed = [](int32 k) { return k + (Rand(Wrap(k, NumRows), 7, 20u) - 0.5f) * 0.4f; };
		int32 Row = FMath::FloorToInt32(Rows);
		if (Rows < Bed(Row))
		{
			--Row;
		}
		else if (Rows >= Bed(Row + 1))
		{
			++Row;
		}
		const float Fy = Rows - Bed(Row), Hc = Bed(Row + 1) - Bed(Row);
		const int32 RowW = Wrap(Row, NumRows);
		int32 Block;
		float End, Along;
		Pieces(U, RowW, 5, 0.75f, 21u, Block, End, Along);
		const float Wob = Noise(U, V, 40, 40, 22u) * 0.0025f;
		const float Edge = FMath::Min(End * 2.4f, FMath::Min(Fy, Hc - Fy) * RowM) + Wob;
		const float Face = Smooth(0.004f, 0.012f, Edge), Round = Smooth(0.004f, 0.03f, Edge);
		// Chips out of the arrises: broken back a little, paler where fresh.
		const float Chip = Smooth(0.3f, 0.65f, Noise(U, V, 55, 55, 28u)) * (1.f - Smooth(0.008f, 0.035f, Edge)) * Face;
		const float Tone = Rand(Block, RowW, 23u), Warm = Rand(Block, RowW, 24u) - 0.5f;
		const float Broad = Fbm(U, V, 8, 8, 4, 25u);
		// The mason's tooling: fine strokes slanting across each block.
		const float Tool = Noise(U + V * ((Block + RowW) % 2 ? 1.f : -1.f), V, 90, 6, 26u);
		const float Pit = Smooth(0.45f, 0.8f, Noise(U, V, 70, 70, 27u));
		P.H = Face * 0.008f + Round * 0.004f + (Broad * 0.0025f + Tool * 0.0009f - Pit * 0.0025f) * Face - Chip * 0.006f;
		float Light = FMath::Lerp(0.6f + 0.06f * Broad, (0.8f + 0.34f * Tone) * (1.f + Broad * 0.12f + Tool * 0.05f - Pit * 0.2f), Face) * FMath::Lerp(0.86f, 1.f, Round);
		Light *= 1.f + 0.12f * Chip;
		// Rain streaks running down from the joints and sills.
		const float Streak = Smooth(0.15f, 0.65f, Noise(U, V, 36, 2, 61u)) * Smooth(-0.1f, 0.5f, Noise(U, V, 6, 3, 62u));
		Light *= 1.f - 0.16f * Streak;
		// Lichen, grey-green and yellow, in blotches on some blocks.
		const FCell Lc = Cells(U, V, 16, 16, 0.9f, 63u);
		const float Lichen = (Lc.Id > 0.62f ? 1.f : 0.f) * (1.f - Smooth(0.12f, 0.3f + 0.15f * Lc.Id2, Lc.Near + Noise(U, V, 90, 90, 64u) * 0.05f)) * Face;
		P.H += Lichen * 0.0006f;
		const FVector3f Stone = Tint(Warm * 0.07f * Face - 0.02f * Streak, Light);
		const FVector3f Moss = Lc.Id2 > 0.5f ? FVector3f(0.97f, 0.96f, 0.82f) : FVector3f(0.86f, 0.92f, 0.8f);
		P.M = Stone * FMath::Lerp(FVector3f(1.f, 1.f, 1.f), Moss, Lichen * 0.55f);
		return P;
	}

	FPoint BrickAt(float U, float V)
	{
		// Flemish bond: long and short bricks by turns, 18 courses of 7.5 cm, pale lime mortar.
		FPoint P;
		const float Rows = V * 18.f;
		const int32 Row = FMath::FloorToInt32(Rows);
		const float Fy = Rows - Row;
		const float X = U * 4.f + (Row % 2 ? 0.5f : 0.f);
		const int32 Unit = FMath::FloorToInt32(X);
		const float Fx = X - Unit;
		const bool bLong = Fx < 0.6667f;
		const float EndM = (bLong ? FMath::Min(Fx, 0.6667f - Fx) : FMath::Min(Fx - 0.6667f, 1.f - Fx)) * 0.3375f;
		const int32 Id = Wrap(Unit, 4) * 2 + (bLong ? 0 : 1);
		const float Edge = FMath::Min(EndM, FMath::Min(Fy, 1.f - Fy) * 0.075f) + Noise(U, V, 60, 60, 31u) * 0.0012f;
		const float Face = Smooth(0.0035f, 0.0075f, Edge);
		const float Tone = Rand(Id, Row, 32u), Warm = Rand(Id, Row, 33u) - 0.5f;
		const float Grain = Fbm(U, V, 40, 40, 3, 34u), Pit = Smooth(0.5f, 0.85f, Noise(U, V, 110, 110, 35u));
		P.H = Face * (0.006f + 0.0025f * (Rand(Id, Row, 36u) - 0.5f)) + Grain * 0.0012f - Pit * 0.0016f * Face;
		// (Some burnt dark in the kiln.)
		const float Burnt = Tone > 0.86f ? 0.62f : 1.f;
		const FVector3f Brick = Tint(Warm * 0.16f, (0.84f + 0.3f * Tone) * Burnt * (1.f + Grain * 0.14f - Pit * 0.22f));
		const FVector3f Mortar = FVector3f(1.2f, 1.9f, 2.f) * (0.9f + Grain * 0.12f); // (grey-white, whatever the brick's red)
		P.M = FMath::Lerp(Mortar, Brick, Face);
		return P;
	}

	FPoint RubbleAt(float U, float V)
	{
		// Field stones of all sizes bedded in mortar.
		FPoint P;
		const float Wx = Noise(U, V, 14, 14, 41u) * 0.012f, Wy = Noise(U, V, 14, 14, 42u) * 0.012f;
		const FCell C = Cells(U + Wx, V + Wy, 7, 11, 0.85f, 43u);
		const float Edge = C.Edge + Noise(U, V, 60, 60, 44u) * 0.02f;
		const float Face = Smooth(0.045f, 0.1f, Edge), Round = Smooth(0.04f, 0.4f, Edge);
		const float Rough = Fbm(U, V, 18, 18, 4, 45u), Grit = Noise(U, V, 160, 160, 46u);
		P.H = Face * 0.012f + Round * 0.022f * (0.6f + 0.8f * C.Id2) + Rough * 0.005f * (0.4f + Face) + Grit * 0.0007f;
		const FVector3f Stone = Tint((C.Id2 - 0.45f) * 0.16f, (0.88f + 0.5f * C.Id) * (1.f + Rough * 0.2f + Grit * 0.05f) * FMath::Lerp(0.8f, 1.f, Round));
		const FVector3f Mortar = Tint(0.05f, 1.f + Rough * 0.1f + Grit * 0.07f) * FMath::Lerp(1.f, 0.72f, Smooth(0.f, 0.06f, Edge));
		P.M = FMath::Lerp(Mortar, Stone, Face);
		return P;
	}

	FPoint PlanksAt(float U, float V)
	{
		// Sawn boards 20 cm wide along U, lapped, with their nails, knots and weathered grain.
		FPoint P;
		const float Rows = V * 12.f;
		const int32 Row = FMath::FloorToInt32(Rows);
		const float Fy = Rows - Row;
		int32 Board;
		float End, Along;
		Pieces(U, Row, 2, 0.35f, 51u, Board, End, Along);
		const uint32 Own = 52u + uint32(Row * 2 + Board) * 17u;
		const float EndM = End * 2.4f, SideM = FMath::Min(Fy, 1.f - Fy) * 0.2f;
		// Knots: the grain bends round them.
		const FVector2f Knot(0.2f + 0.6f * Rand(Row, Board, 53u), 0.3f + 0.4f * Rand(Row, Board, 54u));
		const float Kx = (Along - Knot.X) * 1.2f, Ky = (Fy - Knot.Y) * 0.2f;
		const bool bKnot = Rand(Row, Board, 55u) > 0.35f;
		const float Kd = bKnot ? FMath::Sqrt(Kx * Kx * 0.35f + Ky * Ky) : 1.f;
		const float Bend = bKnot ? FMath::Exp(-Kd * Kd / 0.0012f) : 0.f;
		const float Vg = V + Noise(U, V, 5, 24, Own) * 0.004f + Bend * 0.012f * FMath::Sign(Ky);
		const float Grain = Noise(U, Vg, 5, 190, Own + 1u) * 0.6f + Noise(U, Vg, 9, 420, Own + 2u) * 0.4f;
		const float Rings = Noise(U, Vg, 3, 60, Own + 3u);
		const float In = Smooth(0.f, 0.006f, SideM) * Smooth(0.f, 0.004f, EndM);
		const float Split = Smooth(0.55f, 0.8f, Noise(U, Vg, 4, 120, 56u)) * Smooth(0.2f, 0.f, End * 2.f);
		// (Lapped like clinker: each stands proud at its foot.)
		P.H = In * 0.004f + (1.f - Fy) * 0.006f + Grain * 0.0009f + Rings * 0.0006f - Split * 0.002f;
		float Light = (0.82f + 0.3f * Rand(Row, Board, 57u)) * (1.f + Grain * 0.16f + Rings * 0.1f) * FMath::Lerp(0.42f, 1.f, In) * (1.f - 0.4f * Split);
		Light *= FMath::Lerp(0.82f, 1.f, Smooth(1.f, 0.86f, Fy)); // (in the shade of the board above)
		const float KnotIn = bKnot ? Smooth(0.02f, 0.011f, Kd) : 0.f;
		Light *= 1.f - 0.45f * KnotIn;
		// Nail heads near the ends.
		const float Nx = FMath::Abs(EndM - 0.035f), Ny = FMath::Min(FMath::Abs(Fy - 0.22f), FMath::Abs(Fy - 0.78f)) * 0.2f;
		const float Nail = Smooth(0.006f, 0.0035f, FMath::Sqrt(Nx * Nx + Ny * Ny));
		P.H += Nail * 0.001f;
		Light *= 1.f - 0.6f * Nail;
		P.M = Tint((Rand(Row, Board, 58u) - 0.5f) * 0.08f + KnotIn * 0.08f, Light);
		return P;
	}

	FPoint TimberAt(float U, float V)
	{
		// Hewn beams, the grain along U: the adze's scallops, long checks, weathered ridges.
		FPoint P;
		const float Vg = V + Noise(U, V, 3, 8, 61u) * 0.012f;
		const float Grain = Noise(U, Vg, 4, 170, 62u) * 0.6f + Noise(U, Vg, 7, 380, 63u) * 0.4f;
		const float Rings = Fbm(U, Vg, 2, 26, 3, 64u);
		const FCell Adze = Cells(U, V, 14, 22, 0.7f, 65u);
		const float Check = Smooth(0.5f, 0.72f, Noise(U, Vg, 3, 46, 66u));
		P.H = (0.5f - Adze.Near) * 0.0035f + Grain * 0.0013f + Rings * 0.0014f - Check * 0.006f;
		P.M = Tint(Rings * 0.04f, (1.f + Grain * 0.22f + Rings * 0.16f + (Adze.Id - 0.5f) * 0.06f) * (1.f - 0.55f * Check));
		return P;
	}

	FPoint ThatchAt(float U, float V)
	{
		// Bundles of reed laid in courses up the slope, their cut ends ragged at each course's foot.
		FPoint P;
		// (Combed down smooth: the courses only just show, each at its own height from place to place.)
		const float Rag = Noise(U, V, 70, 5, 71u) * 0.16f + Noise(U, V, 200, 5, 72u) * 0.12f + Noise(U, V, 9, 5, 73u) * 0.34f;
		const float Rows = V * 5.f + Rag;
		const int32 Row = FMath::FloorToInt32(Rows);
		const float Fy = Rows - Row;
		const int32 R = Wrap(Row, 5);
		const float Lean = Noise(U, V, 10, 10, 74u + uint32(R)) * 0.009f;
		const float Us = U + Lean + Noise(U, V, 40, 20, 75u) * 0.002f;
		const float Straw = Noise(Us, V, 230, 8, 76u + uint32(R) * 5u) * 0.55f + Noise(Us, V, 448, 14, 77u + uint32(R) * 5u) * 0.45f;
		const float Bundle = Noise(Us, V, 22, 5, 78u + uint32(R));
		const float Foot = Smooth(0.12f, 0.f, Fy);
		P.H = (1.f - Fy) * 0.012f + Straw * 0.006f + Bundle * 0.009f;
		float Light = (0.97f + Straw * 0.42f + Bundle * 0.12f + (Rand(R, 3, 79u) - 0.5f) * 0.05f) * FMath::Lerp(1.f, 0.87f, Smooth(0.6f, 1.f, Fy));
		Light *= 1.f - 0.16f * Foot * (0.5f + 0.5f * Straw);
		const float Moss = Smooth(0.2f, 0.65f, Fbm(U, V, 3, 3, 4, 80u));
		P.M = Tint(0.03f * Straw, Light) * FMath::Lerp(FVector3f(1.f, 1.f, 1.f), FVector3f(0.8f, 0.9f, 0.76f), Moss * 0.7f);
		return P;
	}

	FPoint TilesAt(float U, float V)
	{
		// Pantiles: six columns, four courses, each rolled, lapping the one below.
		FPoint P;
		const float Rows = V * 4.f;
		const int32 Row = FMath::FloorToInt32(Rows);
		const float Cols = U * 6.f;
		const int32 Col = FMath::FloorToInt32(Cols);
		const float Fx = Cols - Col;
		const float Slip = (Rand(Col, Row, 81u) - 0.5f) * 0.05f;
		const float Fy = FMath::Clamp(Rows - Row + Slip * 0.f, 0.f, 1.f);
		const float Roll = FMath::Pow(FMath::Max(FMath::Sin(Fx * PI), 0.f), 0.7f);
		const float Seam = Smooth(0.f, 0.05f, FMath::Min(Fx, 1.f - Fx));
		const float Clay = Fbm(U, V, 14, 14, 4, 82u), Grit = Noise(U, V, 150, 150, 83u);
		P.H = Roll * 0.032f + (1.f - Fy) * (0.016f + Slip * 0.1f) + Clay * 0.0015f + Grit * 0.0004f;
		float Light = (0.82f + 0.34f * Rand(Col, Row, 84u)) * (1.f + Clay * 0.16f + Grit * 0.05f) * FMath::Lerp(0.55f, 1.f, Seam) * FMath::Lerp(0.78f, 1.06f, Roll);
		Light *= FMath::Lerp(1.f, 0.5f, Smooth(0.88f, 1.f, Fy)) * FMath::Lerp(0.88f, 1.f, Smooth(0.f, 0.06f, Fy));
		const float Lichen = Smooth(0.42f, 0.62f, Fbm(U, V, 11, 11, 3, 85u));
		P.M = FMath::Lerp(Tint((Rand(Col, Row, 86u) - 0.5f) * 0.12f, Light), FVector3f(0.86f, 1.12f, 1.1f) * Light, Lichen * 0.5f);
		return P;
	}

	FPoint ShinglesAt(float U, float V)
	{
		// Split shingles (or slates) of uneven widths, six courses of 22 cm.
		FPoint P;
		const float Rows = V * 6.f;
		const int32 Row = FMath::FloorToInt32(Rows);
		int32 Piece;
		float End, Along;
		Pieces(U, Row, 8, 0.6f, 91u, Piece, End, Along);
		const float Low = (Rand(Piece, Row, 92u) - 0.5f) * 0.1f;
		const float Fy = Rows - Row;
		const float Gap = Smooth(0.0015f, 0.005f, End * 1.32f);
		const float Grain = Noise(U, V, 210, 5, 93u + uint32(Piece)) * 0.7f + Noise(U, V, 60, 8, 94u) * 0.3f;
		const float Broad = Fbm(U, V, 6, 6, 4, 95u);
		P.H = (1.f - Fy) * (0.011f + Low * 0.04f) + Gap * 0.004f + Grain * 0.0009f + (Along - 0.5f) * (Rand(Piece, Row, 96u) - 0.5f) * 0.006f;
		float Light = (0.78f + 0.42f * Rand(Piece, Row, 97u)) * (1.f + Grain * 0.13f + Broad * 0.12f) * FMath::Lerp(0.42f, 1.f, Gap);
		Light *= FMath::Lerp(1.f, 0.55f, Smooth(0.84f, 1.f, Fy)) * FMath::Lerp(0.85f, 1.f, Smooth(0.f, 0.05f, Fy));
		P.M = Tint((Rand(Piece, Row, 98u) - 0.5f) * 0.12f, Light);
		return P;
	}

	FPoint CobblesAt(float U, float V)
	{
		// Rounded beach cobbles 12 to 18 cm across, set close, earth and a little moss in the joints.
		FPoint P;
		const float Wx = Noise(U, V, 20, 20, 101u) * 0.006f, Wy = Noise(U, V, 20, 20, 102u) * 0.006f;
		const FCell C = Cells(U + Wx, V + Wy, 13, 13, 0.62f, 103u);
		const float Edge = C.Edge + Noise(U, V, 80, 80, 104u) * 0.015f;
		const float Face = Smooth(0.05f, 0.11f, Edge);
		const float Dome = FMath::Sqrt(FMath::Clamp(Edge / 0.46f, 0.f, 1.f));
		const float Rough = Fbm(U, V, 30, 30, 4, 105u), Speck = Noise(U, V, 240, 240, 106u);
		const float Earth = Fbm(U, V, 10, 10, 4, 107u);
		P.H = Face * Dome * 0.026f * (0.75f + 0.5f * C.Id2) + Rough * 0.0015f + (1.f - Face) * Earth * 0.002f;
		const FVector3f Stone = Tint((C.Id2 - 0.5f) * 0.13f, (0.74f + 0.44f * C.Id) * (1.f + Rough * 0.16f + Speck * 0.08f) * FMath::Lerp(0.66f, 1.06f, Dome));
		const float Moss = Smooth(0.f, 0.5f, Fbm(U, V, 4, 4, 4, 108u));
		const FVector3f Joint = FMath::Lerp(FVector3f(0.62f, 0.54f, 0.44f), FVector3f(0.46f, 0.52f, 0.32f), Moss) * (0.85f + Earth * 0.3f);
		P.M = FMath::Lerp(Joint, Stone, Face);
		return P;
	}

	FPoint DirtAt(float U, float V)
	{
		// Trodden earth: packed and lumpy, grit and small stones pressed into it, fine dry cracks in places.
		FPoint P;
		const float Broad = Fbm(U, V, 3, 3, 5, 111u), Lumps = Fbm(U, V, 16, 16, 4, 112u), Grit = Noise(U, V, 220, 220, 113u);
		P.H = Broad * 0.012f + Lumps * 0.006f + Grit * 0.0008f;
		float Light = 1.f + Broad * 0.16f + Lumps * 0.2f + Grit * 0.1f;
		const float Wx = Noise(U, V, 24, 24, 114u) * 0.01f;
		const FCell Ck = Cells(U + Wx, V - Wx, 11, 11, 0.9f, 115u);
		const float Crack = (1.f - Smooth(0.f, 0.03f, Ck.Edge)) * Smooth(0.f, 0.4f, Noise(U, V, 3, 3, 116u));
		P.H -= Crack * 0.004f;
		Light *= 1.f - 0.35f * Crack;
		P.M = Tint(Broad * 0.04f, Light);
		for (int32 Layer = 0; Layer < 2; ++Layer)
		{
			const int32 N = Layer == 0 ? 18 : 46;
			const FCell S = Cells(U, V, N, N, 0.95f, 117u + uint32(Layer) * 9u);
			const float R = (Layer == 0 ? 0.16f : 0.2f) + 0.2f * S.Id2;
			if (S.Id > (Layer == 0 ? 0.72f : 0.6f))
			{
				const float D = S.Near / R + Noise(U, V, N * 4, N * 4, 119u) * 0.18f;
				const float In = Smooth(1.f, 0.82f, D);
				const float Dome = FMath::Sqrt(FMath::Clamp(1.f - D * D, 0.f, 1.f));
				P.H += In * Dome * (Layer == 0 ? 0.008f : 0.003f);
				const float Shade = Smooth(1.35f, 1.f, D) * (1.f - In);
				P.M = FMath::Lerp(P.M * (1.f - 0.3f * Shade), Tint((S.Id2 - 0.6f) * 0.1f, (0.95f + 0.5f * S.Id2) * (0.8f + 0.25f * Dome) * (1.f + Grit * 0.08f)), In);
			}
		}
		return P;
	}

	FPoint TurfAt(float U, float V)
	{
		// Grass on a roof: tussocks, blades lying down the slope, dry ones and small weeds among them.
		FPoint P;
		const float Clump = Fbm(U, V, 7, 7, 4, 121u), Broad = Fbm(U, V, 2, 2, 3, 122u);
		const float Us = U + Noise(U, V, 16, 10, 123u) * 0.02f;
		const float Blade = Noise(Us, V, 170, 20, 124u) * 0.55f + Noise(Us + V * 0.15f, V, 300, 34, 125u) * 0.45f;
		const float Dry = Smooth(0.1f, 0.6f, Noise(Us, V, 60, 14, 126u) + Broad * 0.5f);
		P.H = Clump * 0.02f + Blade * 0.009f;
		const float Light = (0.95f + Blade * 0.42f + Clump * 0.3f);
		P.M = FMath::Lerp(FVector3f(0.9f, 1.04f, 0.8f), FVector3f(1.42f, 1.2f, 0.95f), Dry * 0.65f) * Light;
		const FCell Weed = Cells(U, V, 15, 15, 0.9f, 127u);
		if (Weed.Id > 0.93f && Weed.Near < 0.16f)
		{
			P.M = Weed.Id2 > 0.5f ? FVector3f(1.9f, 1.75f, 0.9f) : FVector3f(1.85f, 1.7f, 1.95f);
		}
		return P;
	}

	using FSurface = FPoint (*)(float, float);
	FSurface SurfaceOf(int32 Slice)
	{
		static const FSurface All[SurfaceTextures::NumSlices] = { &PlasterAt, &AshlarAt, &RubbleAt, &PlanksAt, &TimberAt, &ThatchAt, &TilesAt, &ShinglesAt,
			&CobblesAt, &DirtAt, &TurfAt, &BrickAt };
		return All[FMath::Clamp(Slice, 0, SurfaceTextures::NumSlices - 1)];
	}
}

double SurfaceTextures::TileMetres(int32 Slice)
{
	static const double M[NumSlices] = { 2.0, 2.4, 2.0, 2.4, 2.0, 1.6, 1.32, 1.32, 2.0, 2.0, 2.0, 1.35 };
	return M[FMath::Clamp(Slice, 0, NumSlices - 1)];
}

void SurfaceTextures::Bake(int32 Slice, TArray<FColor>& OutColour, TArray<FColor>& OutNormal)
{
	const FSurface F = SurfaceOf(Slice);
	TArray<FPoint> P;
	P.SetNumUninitialized(Size * Size);
	// Four looks at each pixel, so thin joints and straws do not break up.
	ParallelFor(Size, [&](int32 y)
	{
		for (int32 x = 0; x < Size; ++x)
		{
			FPoint Sum;
			Sum.M = FVector3f::ZeroVector;
			for (int32 s = 0; s < 4; ++s)
			{
				const FPoint Q = F((x + 0.25f + 0.5f * (s & 1)) / Size, (y + 0.25f + 0.5f * (s >> 1)) / Size);
				Sum.H += Q.H * 0.25f;
				Sum.M += Q.M * 0.25f;
			}
			P[y * Size + x] = Sum;
		}
	});
	float Lo = 1e9f, Hi = -1e9f;
	for (const FPoint& Q : P)
	{
		Lo = FMath::Min(Lo, Q.H);
		Hi = FMath::Max(Hi, Q.H);
	}
	OutColour.SetNumUninitialized(Size * Size);
	OutNormal.SetNumUninitialized(Size * Size);
	const float PixelM = float(TileMetres(Slice) / Size);
	ParallelFor(Size, [&](int32 y)
	{
		for (int32 x = 0; x < Size; ++x)
		{
			const FPoint& Q = P[y * Size + x];
			auto Byte = [](float V) { return uint8(FMath::Clamp(FMath::RoundToInt32(V * 255.f), 0, 255)); };
			OutColour[y * Size + x] = FColor(Byte(Q.M.X * 0.5f), Byte(Q.M.Y * 0.5f), Byte(Q.M.Z * 0.5f), Byte((Q.H - Lo) / FMath::Max(Hi - Lo, 1e-6f)));
			auto H = [&](int32 X, int32 Y) { return P[Wrap(Y, Size) * Size + Wrap(X, Size)].H; };
			const float Dx = (H(x + 1, y) - H(x - 1, y)) / (2.f * PixelM), Dy = (H(x, y + 1) - H(x, y - 1)) / (2.f * PixelM);
			const FVector3f N = FVector3f(-Dx, -Dy, 1.f).GetSafeNormal();
			OutNormal[y * Size + x] = FColor(Byte(N.X * 0.5f + 0.5f), Byte(N.Y * 0.5f + 0.5f), Byte(N.Z * 0.5f + 0.5f), 255);
		}
	});
}
}
