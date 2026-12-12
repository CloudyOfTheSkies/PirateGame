#include "OceanPixelUI.h"

#include "OceanTitleArt.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/UserInterfaceSettings.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"

// Everything here is drawn in fine pixels: one art pixel per screen pixel (two on a 4K screen). The sizes callers
// ask for (Scale) are the old chunky sizes; the art is made at that size with Res(Scale) times as many pixels.

namespace OceanPixelUI
{
namespace
{
	// ------------------------------------------------------------------------------------------------
	// The font's design: 5 x 7 capitals and digits, lower case with descenders, 9 rows in all. Each glyph is its
	// rows separated by '|', '#' = ink; the width is the first row's. It is drawn 2, 3 or 4 times finer than this,
	// smoothed with the Scale2x / Scale3x pixel-art scalers (round curves and clean diagonals instead of steps).
	// ------------------------------------------------------------------------------------------------

	constexpr int32 GlyphH = 9;
	constexpr int32 LineGap = 2;
	constexpr int32 AtlasCols = 16, AtlasRows = 6;

	constexpr int32 NumGlyphs = 96; // ASCII 32..126, then the degree sign

	const TCHAR* const GlyphRows[NumGlyphs] = {
		TEXT("...|...|...|...|...|...|..."),                                   // space
		TEXT("#|#|#|#|#|.|#"),                                                 // !
		TEXT("#.#|#.#|...|...|...|...|..."),                                   // "
		TEXT(".#.#.|.#.#.|#####|.#.#.|#####|.#.#.|.#.#."),                     // #
		TEXT("..#..|.####|#.#..|.###.|..#.#|####.|..#.."),                     // $
		TEXT("##...|##..#|...#.|..#..|.#...|#..##|...##"),                     // %
		TEXT(".##..|#..#.|#.#..|.#...|#.#.#|#..#.|.##.#"),                     // &
		TEXT("#|#|.|.|.|.|."),                                                 // '
		TEXT(".#|#.|#.|#.|#.|#.|.#"),                                          // (
		TEXT("#.|.#|.#|.#|.#|.#|#."),                                          // )
		TEXT(".....|#.#.#|.###.|#####|.###.|#.#.#|....."),                     // *
		TEXT(".....|..#..|..#..|#####|..#..|..#..|....."),                     // +
		TEXT("..|..|..|..|..|.#|.#|#."),                                       // ,
		TEXT("....|....|....|####|....|....|...."),                            // -
		TEXT(".|.|.|.|.|.|#"),                                                 // .
		TEXT("....#|....#|...#.|..#..|.#...|#....|#...."),                     // /
		TEXT(".###.|#...#|#..##|#.#.#|##..#|#...#|.###."),                     // 0
		TEXT(".#.|##.|.#.|.#.|.#.|.#.|###"),                                   // 1
		TEXT(".###.|#...#|....#|...#.|..#..|.#...|#####"),                     // 2
		TEXT("####.|....#|....#|.###.|....#|....#|####."),                     // 3
		TEXT("...#.|..##.|.#.#.|#..#.|#####|...#.|...#."),                     // 4
		TEXT("#####|#....|####.|....#|....#|#...#|.###."),                     // 5
		TEXT("..##.|.#...|#....|####.|#...#|#...#|.###."),                     // 6
		TEXT("#####|....#|...#.|..#..|.#...|.#...|.#..."),                     // 7
		TEXT(".###.|#...#|#...#|.###.|#...#|#...#|.###."),                     // 8
		TEXT(".###.|#...#|#...#|.####|....#|...#.|.##.."),                     // 9
		TEXT(".|.|#|.|.|#|."),                                                 // :
		TEXT("..|..|.#|..|..|.#|.#|#."),                                       // ;
		TEXT("...#|..#.|.#..|#...|.#..|..#.|...#"),                            // <
		TEXT("....|....|####|....|####|....|...."),                            // =
		TEXT("#...|.#..|..#.|...#|..#.|.#..|#..."),                            // >
		TEXT(".###.|#...#|....#|...#.|..#..|.....|..#.."),                     // ?
		TEXT(".###.|#...#|#.###|#.#.#|#.###|#....|.###."),                     // @
		TEXT(".###.|#...#|#...#|#####|#...#|#...#|#...#"),                     // A
		TEXT("####.|#...#|#...#|####.|#...#|#...#|####."),                     // B
		TEXT(".###.|#...#|#....|#....|#....|#...#|.###."),                     // C
		TEXT("####.|#...#|#...#|#...#|#...#|#...#|####."),                     // D
		TEXT("#####|#....|#....|####.|#....|#....|#####"),                     // E
		TEXT("#####|#....|#....|####.|#....|#....|#...."),                     // F
		TEXT(".###.|#...#|#....|#.###|#...#|#...#|.####"),                     // G
		TEXT("#...#|#...#|#...#|#####|#...#|#...#|#...#"),                     // H
		TEXT("###|.#.|.#.|.#.|.#.|.#.|###"),                                   // I
		TEXT("..###|...#.|...#.|...#.|...#.|#..#.|.##.."),                     // J
		TEXT("#...#|#..#.|#.#..|##...|#.#..|#..#.|#...#"),                     // K
		TEXT("#....|#....|#....|#....|#....|#....|#####"),                     // L
		TEXT("#...#|##.##|#.#.#|#.#.#|#...#|#...#|#...#"),                     // M
		TEXT("#...#|#...#|##..#|#.#.#|#..##|#...#|#...#"),                     // N
		TEXT(".###.|#...#|#...#|#...#|#...#|#...#|.###."),                     // O
		TEXT("####.|#...#|#...#|####.|#....|#....|#...."),                     // P
		TEXT(".###.|#...#|#...#|#...#|#.#.#|#..#.|.##.#"),                     // Q
		TEXT("####.|#...#|#...#|####.|#.#..|#..#.|#...#"),                     // R
		TEXT(".####|#....|#....|.###.|....#|....#|####."),                     // S
		TEXT("#####|..#..|..#..|..#..|..#..|..#..|..#.."),                     // T
		TEXT("#...#|#...#|#...#|#...#|#...#|#...#|.###."),                     // U
		TEXT("#...#|#...#|#...#|#...#|#...#|.#.#.|..#.."),                     // V
		TEXT("#...#|#...#|#...#|#.#.#|#.#.#|#.#.#|.#.#."),                     // W
		TEXT("#...#|#...#|.#.#.|..#..|.#.#.|#...#|#...#"),                     // X
		TEXT("#...#|#...#|.#.#.|..#..|..#..|..#..|..#.."),                     // Y
		TEXT("#####|....#|...#.|..#..|.#...|#....|#####"),                     // Z
		TEXT("##|#.|#.|#.|#.|#.|##"),                                          // [
		TEXT("#....|#....|.#...|..#..|...#.|....#|....#"),                     // backslash
		TEXT("##|.#|.#|.#|.#|.#|##"),                                          // ]
		TEXT("..#..|.#.#.|#...#|.....|.....|.....|....."),                     // ^
		TEXT(".....|.....|.....|.....|.....|.....|.....|#####"),               // _
		TEXT("#.|.#|..|..|..|..|.."),                                          // `
		TEXT(".....|.....|.###.|....#|.####|#...#|.####"),                     // a
		TEXT("#....|#....|####.|#...#|#...#|#...#|####."),                     // b
		TEXT(".....|.....|.###.|#....|#....|#...#|.###."),                     // c
		TEXT("....#|....#|.####|#...#|#...#|#...#|.####"),                     // d
		TEXT(".....|.....|.###.|#...#|#####|#....|.###."),                     // e
		TEXT("..##|.#..|####|.#..|.#..|.#..|.#.."),                            // f
		TEXT(".....|.....|.####|#...#|#...#|#...#|.####|....#|.###."),         // g
		TEXT("#....|#....|####.|#...#|#...#|#...#|#...#"),                     // h
		TEXT(".#.|...|##.|.#.|.#.|.#.|###"),                                   // i
		TEXT("...#|....|..##|...#|...#|...#|...#|#..#|.##."),                  // j
		TEXT("#...|#...|#..#|#.#.|##..|#.#.|#..#"),                            // k
		TEXT("##.|.#.|.#.|.#.|.#.|.#.|###"),                                   // l
		TEXT(".....|.....|##.#.|#.#.#|#.#.#|#.#.#|#.#.#"),                     // m
		TEXT(".....|.....|####.|#...#|#...#|#...#|#...#"),                     // n
		TEXT(".....|.....|.###.|#...#|#...#|#...#|.###."),                     // o
		TEXT(".....|.....|####.|#...#|#...#|#...#|####.|#....|#...."),         // p
		TEXT(".....|.....|.####|#...#|#...#|#...#|.####|....#|....#"),         // q
		TEXT(".....|.....|#.##.|##..#|#....|#....|#...."),                     // r
		TEXT(".....|.....|.####|#....|.###.|....#|####."),                     // s
		TEXT(".#..|.#..|####|.#..|.#..|.#..|..##"),                            // t
		TEXT(".....|.....|#...#|#...#|#...#|#...#|.####"),                     // u
		TEXT(".....|.....|#...#|#...#|#...#|.#.#.|..#.."),                     // v
		TEXT(".....|.....|#...#|#...#|#.#.#|#.#.#|.#.#."),                     // w
		TEXT(".....|.....|#...#|.#.#.|..#..|.#.#.|#...#"),                     // x
		TEXT(".....|.....|#...#|#...#|#...#|#...#|.####|....#|.###."),         // y
		TEXT(".....|.....|#####|...#.|..#..|.#...|#####"),                     // z
		TEXT("..#|.#.|.#.|#..|.#.|.#.|..#"),                                   // {
		TEXT("#|#|#|#|#|#|#"),                                                 // |
		TEXT("#..|.#.|.#.|..#|.#.|.#.|#.."),                                   // }
		TEXT(".....|.....|.#...|#.#.#|...#.|.....|....."),                     // ~
		TEXT(".#.|#.#|.#.|...|...|...|..."),                                   // degree sign
	};

	int32 GlyphIndex(TCHAR C)
	{
		if (C == TCHAR(0xB0))
		{
			return 95; // the degree sign
		}
		return (C >= 32 && C < 127) ? C - 32 : int32('?') - 32;
	}

	// ------------------------------------------------------------------------------------------------
	// Palette
	// ------------------------------------------------------------------------------------------------

	const FColor Clear(0, 0, 0, 0);
	const FColor Outline(30, 16, 8);
	const FColor HoleColor(34, 20, 12);
	const FColor WoodRamp[8] = { FColor(44, 25, 11), FColor(66, 39, 17), FColor(90, 55, 25), FColor(116, 72, 34), FColor(142, 92, 46), FColor(170, 116, 62),
		FColor(198, 144, 84), FColor(224, 174, 112) };
	const FColor GoldRamp[6] = { FColor(96, 58, 14), FColor(150, 100, 24), FColor(204, 150, 40), FColor(236, 188, 62), FColor(252, 222, 118), FColor(255, 247, 200) };
	const FColor ParchRamp[6] = { FColor(170, 132, 84), FColor(198, 166, 116), FColor(218, 194, 148), FColor(232, 214, 172), FColor(242, 228, 192), FColor(250, 240, 214) };
	const FColor BoneRamp[5] = { FColor(96, 82, 62), FColor(150, 136, 110), FColor(200, 188, 160), FColor(234, 226, 202), FColor(252, 248, 234) };
	const FColor RedRamp[5] = { FColor(84, 14, 10), FColor(130, 22, 14), FColor(182, 38, 26), FColor(222, 66, 44), FColor(248, 122, 92) };
	const FColor RopeRamp[5] = { FColor(82, 56, 28), FColor(122, 88, 48), FColor(162, 124, 74), FColor(200, 162, 104), FColor(234, 202, 142) };
	const FColor LeafRamp[5] = { FColor(18, 52, 22), FColor(34, 92, 36), FColor(62, 140, 52), FColor(112, 186, 70), FColor(180, 226, 120) };
	const FColor CloudRamp[5] = { FColor(104, 118, 140), FColor(150, 164, 184), FColor(196, 206, 220), FColor(230, 236, 244), FColor(252, 253, 255) };
	const FColor IronRamp[4] = { FColor(34, 30, 28), FColor(76, 70, 66), FColor(120, 114, 108), FColor(184, 180, 172) };

	/** Ordered-dither threshold (4 x 4 Bayer matrix), the classic pixel-art way to blend two shades. */
	float Bayer4(int32 X, int32 Y)
	{
		static const int32 M[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
		return (M[(Y & 3) * 4 + (X & 3)] + 0.5f) / 16.f;
	}

	/** A shade from a ramp (V = 0 darkest .. 1 lightest), optionally dithered between neighbouring shades. */
	template <int32 N>
	FColor Pick(const FColor (&Ramp)[N], float V, int32 X = 0, int32 Y = 0, bool bDither = false)
	{
		const float F = FMath::Clamp(V, 0.f, 1.f) * (N - 1);
		int32 I = FMath::FloorToInt32(F);
		if (F - I > (bDither ? Bayer4(X, Y) : 0.5f))
		{
			++I;
		}
		return Ramp[FMath::Clamp(I, 0, N - 1)];
	}

	FColor WithAlpha(const FColor& C, float A)
	{
		return FColor(C.R, C.G, C.B, uint8(FMath::Clamp(A, 0.f, 255.f)));
	}

	/** Src over Dst. */
	FColor Over(const FColor& Dst, const FColor& Src)
	{
		const float A = Src.A / 255.f, Da = Dst.A / 255.f;
		const float Oa = A + Da * (1.f - A);
		if (Oa <= 0.f)
		{
			return Clear;
		}
		auto Ch = [&](uint8 S, uint8 D) { return uint8(FMath::Clamp((S * A + D * Da * (1.f - A)) / Oa, 0.f, 255.f)); };
		return FColor(Ch(Src.R, Dst.R), Ch(Src.G, Dst.G), Ch(Src.B, Dst.B), uint8(Oa * 255.f + 0.5f));
	}

	uint32 PixHash(int32 X, int32 Y, uint32 Salt)
	{
		uint32 H = uint32(X) * 374761393u + uint32(Y) * 668265263u + Salt * 2246822519u;
		H = (H ^ (H >> 13)) * 1274126177u;
		return H ^ (H >> 16);
	}

	float Hash01(int32 X, int32 Y, uint32 Salt)
	{
		return float(PixHash(X, Y, Salt) & 0xFFFFFFu) / float(0x1000000);
	}

	int32 Wrap(int32 V, int32 N)
	{
		return ((V % N) + N) % N;
	}

	/** Smooth value noise along a line, repeating every Period (a multiple of Step, the lattice spacing). -1..1 */
	float Noise1(float S, int32 Step, int32 Period, uint32 Salt)
	{
		const int32 Cells = FMath::Max(1, Period / Step);
		const float X = S / Step;
		const int32 X0 = FMath::FloorToInt32(X);
		const float F = X - X0;
		const float U = F * F * (3.f - 2.f * F);
		return FMath::Lerp(Hash01(Wrap(X0, Cells), 0, Salt), Hash01(Wrap(X0 + 1, Cells), 0, Salt), U) * 2.f - 1.f;
	}

	/** Smooth value noise on a plane, repeating every PeriodX by PeriodY. -1..1 */
	float Noise2(float X, float Y, int32 Step, int32 PeriodX, int32 PeriodY, uint32 Salt)
	{
		const int32 Cx = FMath::Max(1, PeriodX / Step), Cy = FMath::Max(1, PeriodY / Step);
		const float Fx = X / Step, Fy = Y / Step;
		const int32 X0 = FMath::FloorToInt32(Fx), Y0 = FMath::FloorToInt32(Fy);
		float Tx = Fx - X0, Ty = Fy - Y0;
		Tx = Tx * Tx * (3.f - 2.f * Tx);
		Ty = Ty * Ty * (3.f - 2.f * Ty);
		auto H = [&](int32 I, int32 J) { return Hash01(Wrap(I, Cx), Wrap(J, Cy), Salt); };
		return FMath::Lerp(FMath::Lerp(H(X0, Y0), H(X0 + 1, Y0), Tx), FMath::Lerp(H(X0, Y0 + 1), H(X0 + 1, Y0 + 1), Tx), Ty) * 2.f - 1.f;
	}

	float Fbm2(float X, float Y, int32 Step, int32 PeriodX, int32 PeriodY, uint32 Salt, int32 Octaves)
	{
		float Sum = 0.f, Amp = 1.f, Norm = 0.f;
		for (int32 o = 0; o < Octaves && Step >= 1; ++o)
		{
			Sum += Noise2(X, Y, Step, PeriodX, PeriodY, Salt + o * 101u) * Amp;
			Norm += Amp;
			Amp *= 0.5f;
			Step /= 2;
		}
		return Norm > 0.f ? Sum / Norm : 0.f;
	}

	// ------------------------------------------------------------------------------------------------
	// Images, textures and brushes
	// ------------------------------------------------------------------------------------------------

	struct FImage
	{
		int32 W = 0, H = 0;
		TArray<FColor> P;
		FImage() = default;
		FImage(int32 InW, int32 InH) : W(FMath::Max(InW, 1)), H(FMath::Max(InH, 1)) { P.Init(Clear, W * H); }
		bool In(int32 X, int32 Y) const { return X >= 0 && Y >= 0 && X < W && Y < H; }
		void Set(int32 X, int32 Y, const FColor& C) { if (In(X, Y)) { P[Y * W + X] = C; } }
		FColor Get(int32 X, int32 Y) const { return In(X, Y) ? P[Y * W + X] : Clear; }
	};

	UTexture2D* MakeTexture(const FImage& Img, const FString& Name)
	{
		const FName Unique = MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), FName(*Name));
		UTexture2D* T = UTexture2D::CreateTransient(Img.W, Img.H, PF_B8G8R8A8, Unique);
		if (!T)
		{
			return nullptr;
		}
		FTexture2DMipMap& Mip = T->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Img.P.GetData(), Img.P.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		// Square, sharp pixels.
		T->Filter = TF_Nearest;
		T->SRGB = true;
		T->LODGroup = TEXTUREGROUP_Pixels2D;
		T->AddressX = TA_Wrap;
		T->AddressY = TA_Wrap;
		T->UpdateResource();
		T->AddToRoot();
		return T;
	}

	FSlateBrush ImageBrush(UTexture2D* Tex, const FImage& Img, ESlateBrushTileType::Type Tiling = ESlateBrushTileType::NoTile)
	{
		FSlateBrush B;
		B.SetResourceObject(Tex);
		B.DrawAs = ESlateBrushDrawType::Image;
		B.Tiling = Tiling;
		B.ImageSize = FVector2D(Img.W, Img.H);
		return B;
	}

	// ------------------------------------------------------------------------------------------------
	// Wood, parchment and rope
	// ------------------------------------------------------------------------------------------------

	/** Grain along a board: wavy streaks of darker and lighter wood and the odd fleck. -1 (dark) .. 1 (light). */
	float BoardGrain(int32 Salt, int32 D, int32 S, int32 Period, int32 Step)
	{
		const float Phase = 2.f * PI * S / Period;
		const float Row = D + 1.3f * FMath::Sin(Phase * 2.f + Salt * 1.7f) + 0.6f * FMath::Sin(Phase * 5.f + D * 0.37f);
		const int32 Ri = FMath::FloorToInt32(Row);
		const float N = Noise1(float(S), Step, Period, uint32(Ri * 131 + Salt * 17 + 5));
		float G = 0.f;
		if (N > 0.4f)
		{
			G = -1.f;
		}
		else if (N < -0.62f)
		{
			G = 0.7f;
		}
		if (Hash01(S, D, 991u + uint32(Salt)) < 0.03f)
		{
			G -= 0.6f;
		}
		return G;
	}

	/** Parchment that tiles: mottled, with fibres and specks. */
	FImage ParchmentImage()
	{
		constexpr int32 S = 128;
		FImage Img(S, S);
		for (int32 Y = 0; Y < S; ++Y)
		{
			for (int32 X = 0; X < S; ++X)
			{
				float V = 0.66f + 0.2f * Fbm2(float(X), float(Y), 32, S, S, 11u, 3) + 0.05f * Noise2(float(X), float(Y), 4, S, S, 23u);
				// Fibres: short streaks running across.
				if (Noise1(float(X), 8, S, uint32(Y * 7 + 3)) > 0.62f)
				{
					V -= 0.1f;
				}
				const float H = Hash01(X, Y, 5u);
				if (H < 0.004f)
				{
					V = 0.08f; // a speck of dirt
				}
				else if (H > 0.996f)
				{
					V += 0.15f;
				}
				Img.Set(X, Y, Pick(ParchRamp, V, X, Y, true));
			}
		}
		return Img;
	}

	/** Board height of the planks for art K times finer than the old design. */
	int32 PlankBoardHeight(int32 K)
	{
		return FMath::Max(6, FMath::RoundToInt32(7.5f * K));
	}

	/** Two rows of planks that tile, with butt joints, nails and knots. */
	FImage PlanksImage(int32 K)
	{
		const int32 Bh = PlankBoardHeight(K);
		constexpr int32 W = 128;
		FImage Img(W, Bh * 2);
		for (int32 Y = 0; Y < Bh * 2; ++Y)
		{
			const int32 Bi = Y / Bh, Yb = Y % Bh;
			const int32 Joint = Bi == 0 ? 37 : 101;
			for (int32 X = 0; X < W; ++X)
			{
				float V;
				if (Yb == 0)
				{
					V = 0.74f; // the top edge of a board catches the light
				}
				else if (Yb == Bh - 1)
				{
					V = 0.02f; // the gap below it
				}
				else if (Yb == Bh - 2)
				{
					V = 0.3f;
				}
				else
				{
					V = (Bi == 0 ? 0.54f : 0.47f) + 0.17f * BoardGrain(Bi + 3, Yb, X, W, 8);
					// A knot.
					const float Kx = (Bi == 0 ? 84.f : 22.f), Ky = Bh * 0.5f;
					const float Kd = FMath::Square((X + 0.5f - Kx) / (1.6f * K)) + FMath::Square((Yb + 0.5f - Ky) / (0.8f * K));
					if (Kd < 1.f)
					{
						V = Kd < 0.35f ? 0.1f : 0.26f;
					}
				}
				if (Yb < Bh - 1)
				{
					if (X == Joint)
					{
						V = 0.04f; // the end of a board
					}
					else if (X == Joint + 1)
					{
						V = FMath::Max(V, 0.68f);
					}
				}
				Img.Set(X, Y, Pick(WoodRamp, V, X, Y));
			}
			// Nails either side of the joint.
			const int32 Nr = FMath::Max(1, K / 2);
			for (const int32 Nx : { Joint - 2 - Nr, Joint + 3 + Nr })
			{
				for (const int32 Ny : { Bi * Bh + Bh / 4, Bi * Bh + (Bh * 3) / 4 - 1 })
				{
					for (int32 Dy = -Nr; Dy <= Nr; ++Dy)
					{
						for (int32 Dx = -Nr; Dx <= Nr; ++Dx)
						{
							if (Dx * Dx + Dy * Dy <= Nr * Nr + (Nr > 1 ? 1 : 0))
							{
								const bool bLit = Dx < 0 && Dy < 0;
								Img.Set(Wrap(Nx + Dx, W), Ny + Dy, bLit ? IronRamp[3] : (Dx + Dy > 0 ? IronRamp[0] : IronRamp[1]));
							}
						}
					}
				}
			}
		}
		return Img;
	}

	/** The dark, see-through board behind the debug screen. */
	FImage LogBoardImage()
	{
		constexpr int32 W = 128, Bh = 16;
		FImage Img(W, Bh * 2);
		for (int32 Y = 0; Y < Bh * 2; ++Y)
		{
			const int32 Bi = Y / Bh, Yb = Y % Bh;
			for (int32 X = 0; X < W; ++X)
			{
				float V = 0.5f + 0.35f * BoardGrain(Bi + 7, Yb, X, W, 8);
				if (Yb == Bh - 1)
				{
					V = 0.f;
				}
				else if (Yb == 0)
				{
					V = 0.8f;
				}
				const FColor Dark(16, 10, 6), Light(46, 31, 19);
				const float T = FMath::Clamp(V, 0.f, 1.f);
				Img.Set(X, Y, FColor(uint8(FMath::Lerp(float(Dark.R), float(Light.R), T)), uint8(FMath::Lerp(float(Dark.G), float(Light.G), T)),
					uint8(FMath::Lerp(float(Dark.B), float(Light.B), T)), uint8(FMath::Lerp(214.f, 188.f, T))));
			}
		}
		return Img;
	}

	/** Twisted three-strand rope that tiles along its length, H pixels thick. */
	FImage RopeImage(int32 K)
	{
		const int32 H = 5 * K;
		const int32 P = 2 * K + 1; // pixels per strand along the rope
		const int32 W = P * 4;
		FImage Img(W, H);
		for (int32 Y = 0; Y < H; ++Y)
		{
			for (int32 X = 0; X < W; ++X)
			{
				const float Yc = (Y + 0.5f) / H;
				const float Ph = (X + Y * 0.9f) / P;
				const float F = Ph - FMath::FloorToFloat(Ph);
				const float Half = 0.36f + 0.08f * FMath::Sin(PI * F);
				const float Dy = FMath::Abs(Yc - 0.5f);
				if (Dy > Half + 1.f / H)
				{
					continue;
				}
				if (Dy > Half)
				{
					Img.Set(X, Y, Outline);
					continue;
				}
				float V = (0.15f + 0.85f * FMath::Sin(PI * F)) * (1.15f - 0.6f * Yc);
				if (F < 0.12f)
				{
					V = 0.02f; // the groove between two strands
				}
				Img.Set(X, Y, Pick(RopeRamp, V));
			}
		}
		return Img;
	}

	// ------------------------------------------------------------------------------------------------
	// Frames: each is drawn as a virtual frame one edge tile long on every side, then cut into a corner
	// texture (all four corners) and four edge textures that tile along their length.
	// ------------------------------------------------------------------------------------------------

	struct FFrameArt
	{
		FSlateBrush Corner;
		FSlateBrush Edge[4]; // top, bottom, left, right
		FSlateBrush Fill;
		FIntPoint CornerSize = FIntPoint(1, 1);
		int32 Border[4] = { 0, 0, 0, 0 }; // left, top, right, bottom (fine pixels)
		int32 EdgeTile = 1;
		FIntPoint FillSize = FIntPoint(1, 1);
		FMargin FillInset; // fine pixels
	};

	FFrameArt BuildFrameArt(const FString& Name, int32 Lb, int32 Tb, int32 Rb, int32 Bb, int32 E, TFunctionRef<FColor(int32, int32, int32, int32)> Pixel,
		const FImage& FillImg, UTexture2D* FillTex, const FMargin& FillInset)
	{
		const int32 VW = Lb + E + Rb, VH = Tb + E + Bb;
		FImage V(VW, VH);
		for (int32 Y = 0; Y < VH; ++Y)
		{
			for (int32 X = 0; X < VW; ++X)
			{
				if (X < Lb || X >= Lb + E || Y < Tb || Y >= Tb + E)
				{
					V.Set(X, Y, Pixel(X, Y, VW, VH));
				}
			}
		}
		FImage Corner(Lb + Rb, Tb + Bb), Top(E, Tb), Bottom(E, Bb), Left(Lb, E), Right(Rb, E);
		for (int32 Y = 0; Y < Tb + Bb; ++Y)
		{
			for (int32 X = 0; X < Lb + Rb; ++X)
			{
				Corner.Set(X, Y, V.Get(X < Lb ? X : VW - Rb + (X - Lb), Y < Tb ? Y : VH - Bb + (Y - Tb)));
			}
		}
		for (int32 X = 0; X < E; ++X)
		{
			for (int32 Y = 0; Y < Tb; ++Y) { Top.Set(X, Y, V.Get(Lb + X, Y)); }
			for (int32 Y = 0; Y < Bb; ++Y) { Bottom.Set(X, Y, V.Get(Lb + X, VH - Bb + Y)); }
		}
		for (int32 Y = 0; Y < E; ++Y)
		{
			for (int32 X = 0; X < Lb; ++X) { Left.Set(X, Y, V.Get(X, Tb + Y)); }
			for (int32 X = 0; X < Rb; ++X) { Right.Set(X, Y, V.Get(VW - Rb + X, Tb + Y)); }
		}
		FFrameArt A;
		A.Corner = ImageBrush(MakeTexture(Corner, Name + TEXT("_Corners")), Corner);
		A.Edge[0] = ImageBrush(MakeTexture(Top, Name + TEXT("_Top")), Top, ESlateBrushTileType::Horizontal);
		A.Edge[1] = ImageBrush(MakeTexture(Bottom, Name + TEXT("_Bottom")), Bottom, ESlateBrushTileType::Horizontal);
		A.Edge[2] = ImageBrush(MakeTexture(Left, Name + TEXT("_Left")), Left, ESlateBrushTileType::Vertical);
		A.Edge[3] = ImageBrush(MakeTexture(Right, Name + TEXT("_Right")), Right, ESlateBrushTileType::Vertical);
		A.Fill = ImageBrush(FillTex, FillImg, ESlateBrushTileType::Both);
		A.CornerSize = FIntPoint(Lb + Rb, Tb + Bb);
		A.Border[0] = Lb;
		A.Border[1] = Tb;
		A.Border[2] = Rb;
		A.Border[3] = Bb;
		A.EdgeTile = E;
		A.FillSize = FIntPoint(FillImg.W, FillImg.H);
		A.FillInset = FillInset;
		return A;
	}

	/** The gold bracket over a corner of the menu frame (U, V: from the corner's two outer edges). */
	bool CornerPlate(int32 U, int32 V, int32 B)
	{
		if (U < 0 || V < 0 || U >= B || V >= B)
		{
			return false;
		}
		const int32 Aw = FMath::Max(3, FMath::RoundToInt32(B * 0.44f));
		const float Mid = (1 + Aw) * 0.5f;
		auto Arm = [&](int32 Along, int32 Across)
		{
			return Across >= 1 && Across <= Aw && Along >= 1 && Along + 0.5f <= (B - 1.5f) - FMath::Abs(Across - Mid) * 1.1f;
		};
		return Arm(U, V) || Arm(V, U);
	}

	/**
	 * The wooden frame of the menu: a moulding with a rounded outer edge, a flat face with grain, a groove and a bead,
	 * mitred at the corners under gold brackets with rivets; it casts a soft shadow onto what it frames.
	 */
	FColor PanelPixel(int32 X, int32 Y, int32 VW, int32 VH, int32 K, int32 E)
	{
		const int32 B = 8 * K;
		const int32 DL = X, DR = VW - 1 - X, DT = Y, DB = VH - 1 - Y;
		const int32 U = FMath::Min(DL, DR), V = FMath::Min(DT, DB);
		const int32 InnerLine = B - K - 1;
		auto Plate = [&](int32 Px, int32 Py)
		{
			return Px >= 0 && Py >= 0 && Px < VW && Py < VH && CornerPlate(FMath::Min(Px, VW - 1 - Px), FMath::Min(Py, VH - 1 - Py), B);
		};
		if (U < B && V < B)
		{
			if (Plate(X, Y))
			{
				const bool Up = Plate(X, Y - 1), Lf = Plate(X - 1, Y), Dn = Plate(X, Y + 1), Rt = Plate(X + 1, Y);
				FColor C;
				if (!Up && !Lf)
				{
					C = GoldRamp[5];
				}
				else if (!Up || !Lf)
				{
					C = GoldRamp[4];
				}
				else if (!Dn || !Rt)
				{
					C = GoldRamp[1];
				}
				else if (!Plate(X, Y + 2) || !Plate(X + 2, Y))
				{
					C = GoldRamp[2];
				}
				else
				{
					C = Pick(GoldRamp, 0.7f - 0.32f * float(U + V) / (2.f * B), X, Y, true);
				}
				// Rivets: domed, lit from the top left.
				const int32 Aw = FMath::Max(3, FMath::RoundToInt32(B * 0.44f));
				const float Mid = (1 + Aw) * 0.5f;
				const float Rr = FMath::Max(1.2f, K * 0.9f);
				const FVector2f Rivets[3] = { FVector2f(Mid, Mid), FVector2f(B - 2.f - Aw * 0.8f, Mid), FVector2f(Mid, B - 2.f - Aw * 0.8f) };
				for (const FVector2f& Rv : Rivets)
				{
					const float Du = U + 0.5f - Rv.X, Dv = V + 0.5f - Rv.Y;
					const float Dist = FMath::Sqrt(Du * Du + Dv * Dv);
					if (Dist <= Rr)
					{
						const float Dx = DL <= DR ? Du : -Du, Dy = DT <= DB ? Dv : -Dv; // as seen on screen
						C = Dist > Rr - 0.85f ? GoldRamp[0] : (Dx + Dy < -Rr * 0.25f ? GoldRamp[5] : GoldRamp[3]);
					}
				}
				return C;
			}
			for (int32 Dy = -1; Dy <= 1; ++Dy)
			{
				for (int32 Dx = -1; Dx <= 1; ++Dx)
				{
					if ((Dx || Dy) && Plate(X + Dx, Y + Dy))
					{
						return Outline;
					}
				}
			}
		}
		// The board this pixel is on (the nearer edge), and where along it.
		int32 Side, D, S;
		if (V < U || (V == U && (U < 1 || U >= InnerLine)))
		{
			Side = DT <= DB ? 0 : 1;
			D = V;
			S = X - B;
		}
		else if (U < V)
		{
			Side = DL <= DR ? 2 : 3;
			D = U;
			S = Y - B;
		}
		else
		{
			return WoodRamp[0]; // the mitre joint
		}
		S = Wrap(S, E);
		const float Lit = Side == 0 ? 1.f : (Side == 2 ? 0.6f : (Side == 3 ? -0.6f : -1.f)); // light from the top left
		const int32 BevelEnd = 1 + K;
		const int32 BeadStart = InnerLine - (K + 1);
		const int32 Groove = BeadStart - 2;
		if (D <= 0 || D == InnerLine)
		{
			return Outline;
		}
		if (D > InnerLine)
		{
			// The frame's shadow on the parchment, below the top board and right of the left one.
			if (Lit <= 0.f)
			{
				return Clear;
			}
			return FColor(20, 10, 4, uint8(FMath::Clamp((1.f - float(D - InnerLine - 1) / FMath::Max(K, 1)) * 130.f * Lit, 0.f, 255.f)));
		}
		const float G = BoardGrain(Side, D, S, E, 6);
		float Val;
		if (D < BevelEnd)
		{
			const float T = (D - 0.5f) / K; // 0 outside .. 1 inside
			Val = 0.55f + 0.42f * Lit * (1.f - T) + 0.08f * G;
		}
		else if (D < Groove)
		{
			const float T = float(D - BevelEnd) / FMath::Max(Groove - BevelEnd, 1);
			Val = 0.52f + 0.1f * Lit - 0.07f * T + 0.2f * G;
			// A knot in each board.
			const float Kx = Wrap(int32(E * 0.62f) + Side * 23, E) + 0.5f, Ky = (BevelEnd + Groove) * 0.5f;
			const float Kd = FMath::Square((S + 0.5f - Kx) / (2.2f * K)) + FMath::Square((D + 0.5f - Ky) / FMath::Max(0.9f * K, 1.f));
			if (Kd < 1.f)
			{
				Val = Kd < 0.3f ? 0.08f : 0.24f;
			}
		}
		else if (D == Groove)
		{
			Val = 0.04f;
		}
		else if (D == Groove + 1)
		{
			Val = 0.5f + 0.32f * Lit;
		}
		else
		{
			const float T = (D - BeadStart + 0.5f) / FMath::Max(InnerLine - BeadStart, 1); // across the bead
			Val = 0.5f + 0.4f * Lit * (1.f - 2.f * T) + 0.08f * G;
		}
		return Pick(WoodRamp, Val, X, Y);
	}

	/**
	 * A wooden plank button's edge (the planks themselves are its fill): rounded corners, a bevel of light and shade
	 * laid over the paint, and an iron nail in each corner. Kind 0 normal, 1 under the mouse (gold), 2 pressed in.
	 */
	FColor PlankPixel(int32 X, int32 Y, int32 VW, int32 VH, int32 K, int32 Kind)
	{
		const int32 B = 3 * K;
		const int32 Rr = FMath::Min(5, K + 2);
		const int32 DL = X, DR = VW - 1 - X, DT = Y, DB = VH - 1 - Y;
		const int32 Ux = FMath::Min(DL, DR), Uy = FMath::Min(DT, DB);
		int32 D;
		FVector2f Nrm; // outward, on screen
		if (Ux < Rr && Uy < Rr)
		{
			const float Cx = Rr - (Ux + 0.5f), Cy = Rr - (Uy + 0.5f);
			const float R = FMath::Sqrt(Cx * Cx + Cy * Cy);
			if (R > Rr)
			{
				return Clear;
			}
			D = FMath::FloorToInt32(Rr - R);
			Nrm = FVector2f(DL <= DR ? -Cx : Cx, DT <= DB ? -Cy : Cy).GetSafeNormal();
		}
		else if (Ux < Uy)
		{
			D = Ux;
			Nrm = FVector2f(DL <= DR ? -1.f : 1.f, 0.f);
		}
		else
		{
			D = Uy;
			Nrm = FVector2f(0.f, DT <= DB ? -1.f : 1.f);
		}
		float Lit = -0.7071f * (Nrm.X + Nrm.Y);
		if (Kind == 2)
		{
			Lit = -Lit;
		}
		if (D == 0)
		{
			return Kind == 1 ? GoldRamp[3] : Outline;
		}
		const int32 BevelW = FMath::Max(1, K - 1);
		if (D <= BevelW)
		{
			const float Fade = 1.f - float(D - 1) / (BevelW + 0.5f);
			if (Kind == 1 && Lit > 0.f)
			{
				return WithAlpha(GoldRamp[5], 210.f * Fade);
			}
			if (Lit > 0.15f)
			{
				return FColor(255, 240, 210, uint8(FMath::Clamp(125.f * Lit * Fade, 0.f, 255.f)));
			}
			if (Lit < -0.15f)
			{
				return FColor(20, 8, 2, uint8(FMath::Clamp(-155.f * Lit * Fade, 0.f, 255.f)));
			}
			return Clear;
		}
		// A nail in each corner.
		const float Cn = B * 0.58f;
		const float Rn = FMath::Max(1.2f, K * 0.6f);
		const float Du = Ux + 0.5f - Cn, Dv = Uy + 0.5f - Cn;
		const float Dn = FMath::Sqrt(Du * Du + Dv * Dv);
		if (Dn <= Rn)
		{
			const float Dx = DL <= DR ? Du : -Du, Dy = DT <= DB ? Dv : -Dv;
			if (Dn > Rn - 0.8f)
			{
				return IronRamp[0];
			}
			return Dx + Dy < 0.f ? IronRamp[3] : IronRamp[2];
		}
		return Clear;
	}

	/** A parchment scroll: rolled ends left and right (capped at the top), torn top and bottom edges. */
	FColor ScrollPixel(int32 X, int32 Y, int32 VW, int32 VH, int32 K, int32 E)
	{
		const int32 Lw = 6 * K, Tb = 3 * K;
		const bool bLeft = X < Lw, bRight = X >= VW - Lw;
		const int32 Rw = Lw - 1; // the roll; the last column towards the sheet is the sheet's
		const int32 Xi = bLeft ? X : X - (VW - Lw);
		const int32 C = bLeft ? Xi : Xi - 1; // across the roll
		const bool bSheetColumn = (bLeft && C >= Rw) || (bRight && C < 0) || (!bLeft && !bRight);
		auto TornEdge = [&](int32 Row, uint32 Salt)
		{
			// Row = distance from the outer edge.
			const int32 S = Wrap(X - Lw, E);
			const int32 Ed = FMath::Clamp(FMath::RoundToInt32(K * (Noise1(float(S), 4, E, Salt) * 0.5f + 0.5f)), 0, K);
			if (Row < Ed)
			{
				return Clear;
			}
			if (Row == Ed)
			{
				return FColor(122, 86, 48);
			}
			if (Row == Ed + 1)
			{
				return ParchRamp[1];
			}
			return Row < K ? ParchRamp[3] : Clear;
		};
		if (bSheetColumn)
		{
			if (Y < Tb)
			{
				return TornEdge(Y, 71u);
			}
			if (Y >= VH - Tb)
			{
				return TornEdge(VH - 1 - Y, 73u);
			}
			return Clear;
		}
		// The roll: a cylinder standing up, lit from the left. It ends in a cap at the top and a rounded end below.
		const float Ex = Rw * 0.5f;
		const float Ry = FMath::Max(1.2f, Tb * 0.42f);
		const float CapY = Tb * 0.58f, FootY = VH - 1 - Tb * 0.58f + 0.5f;
		auto InRoll = [&](int32 Cc, int32 Yy)
		{
			if (Cc < 0 || Cc >= Rw || Yy < 0 || Yy >= VH)
			{
				return false;
			}
			const float Dx = (Cc + 0.5f - Ex) / Ex;
			if (Yy + 0.5f < CapY)
			{
				return Dx * Dx + FMath::Square((Yy + 0.5f - CapY) / Ry) <= 1.f;
			}
			if (Yy + 0.5f > FootY)
			{
				return Dx * Dx + FMath::Square((Yy + 0.5f - FootY) / Ry) <= 1.f;
			}
			return true;
		};
		if (!InRoll(C, Y))
		{
			return (InRoll(C - 1, Y) || InRoll(C + 1, Y) || InRoll(C, Y - 1) || InRoll(C, Y + 1)) ? Outline : Clear;
		}
		const bool bOuter = bLeft ? C == 0 : C == Rw - 1;
		if (bOuter)
		{
			return Outline;
		}
		// The end of the roll, seen from above: the paper wound round itself.
		if (Y + 0.5f < CapY + Ry * 0.35f)
		{
			const float Dx = (C + 0.5f - Ex) / Ex, Dy = (Y + 0.5f - CapY) / Ry;
			const float Rad = FMath::Sqrt(Dx * Dx + Dy * Dy);
			if (Rad < 0.92f)
			{
				return Rad > 0.45f && Rad < 0.62f ? ParchRamp[0] : (Rad < 0.25f ? ParchRamp[0] : ParchRamp[2]);
			}
		}
		const bool bJunction = bLeft ? C == Rw - 1 : C == 0;
		if (bJunction)
		{
			return ParchRamp[0];
		}
		const float U = (C + 0.5f) / Rw;
		float Val = 0.3f + 0.75f * (1.f - FMath::Abs(U - 0.36f) * 1.7f);
		if (FMath::Abs(U - 0.74f) < 0.5f / Rw)
		{
			Val -= 0.25f; // the edge of the sheet wound round the roll
		}
		return Pick(ParchRamp, Val, X, Y, true);
	}

	// ------------------------------------------------------------------------------------------------
	// Icons, drawn from distance fields at the size they are shown, shaded and outlined like pixel art
	// ------------------------------------------------------------------------------------------------

	float SdCircle(const FVector2f& P, const FVector2f& C, float R) { return (P - C).Size() - R; }

	float SdEllipse(const FVector2f& P, const FVector2f& C, float Rx, float Ry)
	{
		const FVector2f Q((P.X - C.X) / Rx, (P.Y - C.Y) / Ry);
		return (Q.Size() - 1.f) * FMath::Min(Rx, Ry);
	}

	float SdCapsule(const FVector2f& P, const FVector2f& A, const FVector2f& B, float R)
	{
		const FVector2f Pa = P - A, Ba = B - A;
		const float H = FMath::Clamp(FVector2f::DotProduct(Pa, Ba) / FVector2f::DotProduct(Ba, Ba), 0.f, 1.f);
		return (Pa - Ba * H).Size() - R;
	}

	float SdRoundBox(const FVector2f& P, const FVector2f& C, const FVector2f& Half, float R)
	{
		const float Dx = FMath::Abs(P.X - C.X) - Half.X + R, Dy = FMath::Abs(P.Y - C.Y) - Half.Y + R;
		return FVector2f(FMath::Max(Dx, 0.f), FMath::Max(Dy, 0.f)).Size() + FMath::Min(FMath::Max(Dx, Dy), 0.f) - R;
	}

	float SdTriangle(const FVector2f& P, const FVector2f& A, const FVector2f& B, const FVector2f& C)
	{
		const FVector2f E0 = B - A, E1 = C - B, E2 = A - C;
		const FVector2f V0 = P - A, V1 = P - B, V2 = P - C;
		const FVector2f Q0 = V0 - E0 * FMath::Clamp(FVector2f::DotProduct(V0, E0) / FVector2f::DotProduct(E0, E0), 0.f, 1.f);
		const FVector2f Q1 = V1 - E1 * FMath::Clamp(FVector2f::DotProduct(V1, E1) / FVector2f::DotProduct(E1, E1), 0.f, 1.f);
		const FVector2f Q2 = V2 - E2 * FMath::Clamp(FVector2f::DotProduct(V2, E2) / FVector2f::DotProduct(E2, E2), 0.f, 1.f);
		const float S = FMath::Sign(E0.X * E2.Y - E0.Y * E2.X);
		const float Dx = FMath::Min3(FVector2f::DotProduct(Q0, Q0), FVector2f::DotProduct(Q1, Q1), FVector2f::DotProduct(Q2, Q2));
		const float Dy = FMath::Min3(S * (V0.X * E0.Y - V0.Y * E0.X), S * (V1.X * E1.Y - V1.Y * E1.X), S * (V2.X * E2.Y - V2.Y * E2.X));
		return -FMath::Sqrt(Dx) * FMath::Sign(Dy);
	}

	float SmoothMin(float A, float B, float K)
	{
		const float H = FMath::Max(K - FMath::Abs(A - B), 0.f) / K;
		return FMath::Min(A, B) - H * H * K * 0.25f;
	}

	/** A rounded shape's shade at P: a dome lit from the top left. Px = one screen pixel in the shape's units. */
	template <int32 N>
	FColor ShadeSd(TFunctionRef<float(const FVector2f&)> Sd, const FVector2f& P, float Px, const FColor (&Ramp)[N], float Depth, int32 X, int32 Y)
	{
		const float H = Px * 0.5f;
		const FVector2f G(Sd(P + FVector2f(H, 0.f)) - Sd(P - FVector2f(H, 0.f)), Sd(P + FVector2f(0.f, H)) - Sd(P - FVector2f(0.f, H)));
		const FVector2f N2 = G.GetSafeNormal();
		const float Inside = FMath::Clamp(-Sd(P) / Depth, 0.f, 1.f);
		const FVector Nrm = FVector(N2.X * (1.f - Inside), N2.Y * (1.f - Inside), 0.3f + Inside).GetSafeNormal();
		const FVector L = FVector(-0.55f, -0.65f, 0.52f).GetSafeNormal();
		const float V = 0.1f + 0.9f * FMath::Max(float(FVector::DotProduct(Nrm, L)), 0.f);
		return Pick(Ramp, V, X, Y, true);
	}

	FIntPoint BaseIconSize(EIcon Icon)
	{
		switch (Icon)
		{
		case EIcon::Skull: return FIntPoint(17, 17);
		case EIcon::Anchor: return FIntPoint(13, 15);
		case EIcon::Cloud: return FIntPoint(15, 11);
		case EIcon::Palm: return FIntPoint(15, 15);
		default: return FIntPoint(11, 11);
		}
	}

	float SdSkull(const FVector2f& P)
	{
		return SmoothMin(SdCircle(P, FVector2f(8.5f, 6.2f), 5.f), SdRoundBox(P, FVector2f(8.5f, 10.3f), FVector2f(2.9f, 1.9f), 1.1f), 1.4f);
	}

	float SdBones(const FVector2f& P)
	{
		const FVector2f Ends[4] = { FVector2f(2.6f, 10.2f), FVector2f(14.4f, 15.4f), FVector2f(14.4f, 10.2f), FVector2f(2.6f, 15.4f) };
		float D = FMath::Min(SdCapsule(P, Ends[0], Ends[1], 0.7f), SdCapsule(P, Ends[2], Ends[3], 0.7f));
		for (int32 i = 0; i < 4; ++i)
		{
			// Knobbly ends: two bumps either side of the bone's end.
			const FVector2f Other = Ends[i ^ 1];
			const FVector2f Dir = (Ends[i] - Other).GetSafeNormal();
			const FVector2f Perp(-Dir.Y, Dir.X);
			D = FMath::Min(D, SdCircle(P, Ends[i] + Dir * 0.3f + Perp * 0.62f, 0.78f));
			D = FMath::Min(D, SdCircle(P, Ends[i] + Dir * 0.3f - Perp * 0.62f, 0.78f));
		}
		return D;
	}

	float SdSkullHoles(const FVector2f& P)
	{
		return FMath::Min3(SdEllipse(P, FVector2f(6.6f, 6.9f), 1.45f, 1.35f), SdEllipse(P, FVector2f(10.4f, 6.9f), 1.45f, 1.35f), SdEllipse(P, FVector2f(8.5f, 9.15f), 0.55f, 0.8f));
	}

	float SdAnchor(const FVector2f& P)
	{
		float D = FMath::Abs(SdCircle(P, FVector2f(6.5f, 2.2f), 1.45f)) - 0.55f;               // the ring
		D = FMath::Min(D, SdRoundBox(P, FVector2f(6.5f, 5.f), FVector2f(3.9f, 0.55f), 0.4f));   // the stock
		D = FMath::Min(D, SdCircle(P, FVector2f(2.5f, 5.f), 0.8f));
		D = FMath::Min(D, SdCircle(P, FVector2f(10.5f, 5.f), 0.8f));
		D = FMath::Min(D, SdCapsule(P, FVector2f(6.5f, 3.4f), FVector2f(6.5f, 13.2f), 0.72f)); // the shank
		const float Arc = FMath::Abs(SdCircle(P, FVector2f(6.5f, 8.4f), 4.7f)) - 0.68f;        // the arms
		D = FMath::Min(D, FMath::Max(Arc, 9.f - P.Y));
		D = FMath::Min(D, SdTriangle(P, FVector2f(0.5f, 7.f), FVector2f(3.4f, 9.6f), FVector2f(0.9f, 10.6f))); // the flukes
		D = FMath::Min(D, SdTriangle(P, FVector2f(12.5f, 7.f), FVector2f(12.1f, 10.6f), FVector2f(9.6f, 9.6f)));
		return FMath::Min(D, SdCircle(P, FVector2f(6.5f, 13.3f), 0.95f));                     // the crown
	}

	float SdCross(const FVector2f& P)
	{
		// Two brush strokes with ragged edges.
		const float Rough = 0.14f * FMath::Sin(P.X * 5.3f + P.Y * 3.1f) + 0.1f * FMath::Sin(P.Y * 7.7f - P.X * 2.3f);
		return FMath::Min(SdCapsule(P, FVector2f(1.8f, 1.8f), FVector2f(9.2f, 9.2f), 1.12f), SdCapsule(P, FVector2f(9.2f, 1.8f), FVector2f(1.8f, 9.2f), 1.12f)) + Rough;
	}

	float SdCoin(const FVector2f& P)
	{
		return SdCircle(P, FVector2f(5.5f, 5.5f), 4.9f);
	}

	float SdSun(const FVector2f& P)
	{
		float D = SdCircle(P, FVector2f(5.5f, 5.5f), 2.75f);
		for (int32 k = 0; k < 8; ++k)
		{
			const float A = k * PI / 4.f;
			const FVector2f Dir(FMath::Cos(A), FMath::Sin(A));
			const FVector2f Perp(-Dir.Y, Dir.X);
			const FVector2f C(5.5f, 5.5f);
			D = FMath::Min(D, SdTriangle(P, C + Dir * 5.3f, C + Dir * 3.4f + Perp * 0.9f, C + Dir * 3.4f - Perp * 0.9f));
		}
		return D;
	}

	float SdMoon(const FVector2f& P)
	{
		// A crescent: a disc with a smaller one bitten out of its upper right.
		return FMath::Max(SdCircle(P, FVector2f(5.3f, 5.7f), 4.6f), -SdCircle(P, FVector2f(7.5f, 4.2f), 3.9f));
	}

	float SdCloud(const FVector2f& P)
	{
		// Three puffs on a flat bottom.
		float D = SmoothMin(SdCircle(P, FVector2f(4.6f, 6.6f), 2.9f), SdCircle(P, FVector2f(8.2f, 4.9f), 3.9f), 1.2f);
		D = SmoothMin(D, SdCircle(P, FVector2f(11.4f, 6.9f), 2.7f), 1.2f);
		D = SmoothMin(D, SdRoundBox(P, FVector2f(7.8f, 8.2f), FVector2f(6.3f, 1.6f), 1.5f), 0.8f);
		return D;
	}

	float SdPalmTrunk(const FVector2f& P)
	{
		// A trunk leaning to the right, standing in a sandy mound.
		return FMath::Min(SdCapsule(P, FVector2f(6.2f, 13.f), FVector2f(7.6f, 8.4f), 0.75f), SdCapsule(P, FVector2f(7.6f, 8.4f), FVector2f(7.3f, 4.6f), 0.65f));
	}

	float SdPalmLeaves(const FVector2f& P)
	{
		// Five drooping fronds from the crown.
		const FVector2f Crown(7.3f, 4.2f);
		const FVector2f Tips[5] = { FVector2f(1.2f, 6.2f), FVector2f(3.f, 1.4f), FVector2f(8.6f, 0.8f), FVector2f(13.4f, 2.6f), FVector2f(13.6f, 7.f) };
		float D = SdCircle(P, Crown, 1.1f);
		for (const FVector2f& Tip : Tips)
		{
			const FVector2f Mid = (Crown + Tip) * 0.5f + FVector2f(0.f, -1.1f);
			D = FMath::Min(D, FMath::Min(SdCapsule(P, Crown, Mid, 0.75f), SdCapsule(P, Mid, Tip, 0.45f)));
		}
		return D;
	}

	float SdMound(const FVector2f& P)
	{
		return FMath::Max(SdEllipse(P, FVector2f(7.f, 15.4f), 6.4f, 2.6f), P.Y - 14.4f);
	}

	FImage IconImage(EIcon Icon, int32 K)
	{
		const FIntPoint Base = BaseIconSize(Icon);
		FImage Img(Base.X * K, Base.Y * K);
		const float Px = 1.f / K;                       // one pixel in the design's units
		const float Ot = (K >= 3 ? 1.7f : 0.95f) * Px;  // outline width
		for (int32 Y = 0; Y < Img.H; ++Y)
		{
			for (int32 X = 0; X < Img.W; ++X)
			{
				const FVector2f P((X + 0.5f) * Px, (Y + 0.5f) * Px);
				FColor C = Clear;
				switch (Icon)
				{
				case EIcon::Skull:
				{
					const float Sk = SdSkull(P);
					if (Sk < 0.f)
					{
						bool bHole = SdSkullHoles(P) < 0.f;
						// Teeth: gaps across the jaw and the line between the upper and lower teeth.
						if (P.Y > 10.5f && P.Y < 12.1f && FMath::Abs(P.X - 8.5f) < 2.3f)
						{
							const int32 Step = FMath::Max(2, FMath::RoundToInt32(1.15f * K));
							if (Wrap(X - FMath::RoundToInt32(8.5f * K), Step) == 0 || Y == FMath::RoundToInt32(11.3f * K))
							{
								bHole = true;
							}
						}
						C = bHole ? HoleColor : ShadeSd([](const FVector2f& Q) { return SdSkull(Q); }, P, Px, BoneRamp, 2.2f, X, Y);
					}
					else if (Sk < Ot)
					{
						C = Outline;
					}
					else
					{
						const float Bn = SdBones(P);
						C = Bn < 0.f ? ShadeSd([](const FVector2f& Q) { return SdBones(Q); }, P, Px, BoneRamp, 0.8f, X, Y) : (Bn < Ot ? Outline : Clear);
					}
					break;
				}
				case EIcon::Anchor:
				{
					const float D = SdAnchor(P);
					C = D < 0.f ? ShadeSd([](const FVector2f& Q) { return SdAnchor(Q); }, P, Px, GoldRamp, 0.8f, X, Y) : (D < Ot ? Outline : Clear);
					break;
				}
				case EIcon::XMark:
				{
					const float D = SdCross(P);
					C = D < 0.f ? ShadeSd([](const FVector2f& Q) { return SdCross(Q); }, P, Px, RedRamp, 1.1f, X, Y) : (D < Ot ? Outline : Clear);
					break;
				}
				case EIcon::Sun:
				{
					const float D = SdSun(P);
					C = D < 0.f ? ShadeSd([](const FVector2f& Q) { return SdSun(Q); }, P, Px, GoldRamp, 1.6f, X, Y) : (D < Ot ? Outline : Clear);
					break;
				}
				case EIcon::Moon:
				{
					const float D = SdMoon(P);
					C = D < 0.f ? ShadeSd([](const FVector2f& Q) { return SdMoon(Q); }, P, Px, BoneRamp, 1.2f, X, Y) : (D < Ot ? Outline : Clear);
					break;
				}
				case EIcon::Cloud:
				{
					const float D = SdCloud(P);
					C = D < 0.f ? ShadeSd([](const FVector2f& Q) { return SdCloud(Q); }, P, Px, CloudRamp, 2.2f, X, Y) : (D < Ot ? Outline : Clear);
					break;
				}
				case EIcon::Palm:
				{
					// Leaves over the trunk over the mound, each with its own outline.
					const float Lv = SdPalmLeaves(P), Tr = SdPalmTrunk(P), Md = SdMound(P);
					if (Lv < 0.f)
					{
						C = ShadeSd([](const FVector2f& Q) { return SdPalmLeaves(Q); }, P, Px, LeafRamp, 0.7f, X, Y);
					}
					else if (Lv < Ot)
					{
						C = Outline;
					}
					else if (Tr < 0.f)
					{
						// Rings round the trunk.
						const bool bRing = FMath::Frac(P.Y * 0.9f) < 0.22f;
						C = bRing ? WoodRamp[1] : ShadeSd([](const FVector2f& Q) { return SdPalmTrunk(Q); }, P, Px, WoodRamp, 0.6f, X, Y);
					}
					else if (Tr < Ot)
					{
						C = Outline;
					}
					else if (Md < 0.f)
					{
						C = ShadeSd([](const FVector2f& Q) { return SdMound(Q); }, P, Px, ParchRamp, 1.4f, X, Y);
					}
					else if (Md < Ot)
					{
						C = Outline;
					}
					break;
				}
				default:
				{
					const float D = SdCoin(P);
					if (D < 0.f)
					{
						C = ShadeSd([](const FVector2f& Q) { return SdCoin(Q); }, P, Px, GoldRamp, 4.f, X, Y);
						if (-D > 0.85f && -D < 0.85f + Px)
						{
							C = GoldRamp[1]; // the groove inside the rim
						}
						// A cross struck in the middle (a piece of eight): sunk in, its lower right edge lit.
						auto InCross = [](const FVector2f& Q)
						{
							return (FMath::Abs(Q.X - 5.5f) < 0.5f && FMath::Abs(Q.Y - 5.5f) < 2.5f) || (FMath::Abs(Q.Y - 5.5f) < 0.5f && FMath::Abs(Q.X - 5.5f) < 2.5f);
						};
						if (InCross(P))
						{
							C = InCross(P - FVector2f(Px, Px)) ? GoldRamp[2] : GoldRamp[1];
						}
						else if (InCross(P - FVector2f(Px, Px)))
						{
							C = GoldRamp[5];
						}
					}
					else if (D < Ot)
					{
						C = Outline;
					}
					// A glint.
					const float Gx = FMath::Abs(P.X - 3.f), Gy = FMath::Abs(P.Y - 2.9f);
					if ((Gx < 0.5f * Px + 0.01f && Gy < 1.5f) || (Gy < 0.5f * Px + 0.01f && Gx < 1.5f))
					{
						C = (Gx + Gy < 0.6f) ? FColor(255, 255, 255) : GoldRamp[5];
					}
					break;
				}
				}
				Img.Set(X, Y, C);
			}
		}
		return Img;
	}

	// ------------------------------------------------------------------------------------------------
	// The font at 2, 3 and 4 times the design's resolution
	// ------------------------------------------------------------------------------------------------

	struct FBits
	{
		int32 W = 0, H = 0;
		TArray<uint8> B;
		FBits() = default;
		FBits(int32 InW, int32 InH) : W(InW), H(InH) { B.Init(0, FMath::Max(W * H, 1)); }
		bool Get(int32 X, int32 Y) const { return X >= 0 && Y >= 0 && X < W && Y < H && B[Y * W + X] != 0; }
		void Set(int32 X, int32 Y, bool V) { if (X >= 0 && Y >= 0 && X < W && Y < H) { B[Y * W + X] = V ? 1 : 0; } }
	};

	/** The glyphs as drawn in the design (built once). */
	const TArray<FBits>& BaseGlyphs()
	{
		static TArray<FBits>* Glyphs = nullptr;
		if (!Glyphs)
		{
			Glyphs = new TArray<FBits>();
			for (int32 i = 0; i < NumGlyphs; ++i)
			{
				TArray<FString> Rows;
				FString(GlyphRows[i]).ParseIntoArray(Rows, TEXT("|"), false);
				FBits G(Rows.Num() > 0 ? Rows[0].Len() : 3, GlyphH);
				for (int32 r = 0; r < Rows.Num() && r < GlyphH; ++r)
				{
					for (int32 c = 0; c < Rows[r].Len() && c < G.W; ++c)
					{
						G.Set(c, r, Rows[r][c] == TEXT('#'));
					}
				}
				Glyphs->Add(MoveTemp(G));
			}
		}
		return *Glyphs;
	}

	/**
	 * The corners of straight stems, which the smoothing must leave square: the left side of B, D, E, F, P and R, the
	 * foot of L, b, d, u... Rounded, a D reads as an O and a B as an 8. A corner pixel has ink on one side across and
	 * one side up or down, and the stem it turns from is at least 3 pixels long (shorter turns, as in 7, Z or e, are
	 * curves and still get rounded).
	 */
	FBits SquareCorners(const FBits& In)
	{
		FBits O(In.W, In.H);
		for (int32 Y = 0; Y < In.H; ++Y)
		{
			for (int32 X = 0; X < In.W; ++X)
			{
				const bool Up = In.Get(X, Y - 1), Down = In.Get(X, Y + 1), Left = In.Get(X - 1, Y), Right = In.Get(X + 1, Y);
				if (!In.Get(X, Y) || Up == Down || Left == Right)
				{
					continue;
				}
				const int32 Dy = Down ? 1 : -1;
				int32 Run = 1;
				while (In.Get(X, Y + Run * Dy))
				{
					++Run;
				}
				O.Set(X, Y, Run >= 3);
			}
		}
		return O;
	}

	/** Scale2x (EPX): twice the pixels, with corners rounded and diagonals smoothed (except the Keep pixels' corners). */
	FBits Scale2x(const FBits& In, const FBits* Keep = nullptr)
	{
		FBits O(In.W * 2, In.H * 2);
		for (int32 Y = 0; Y < In.H; ++Y)
		{
			for (int32 X = 0; X < In.W; ++X)
			{
				const bool E = In.Get(X, Y), A = In.Get(X, Y - 1), B = In.Get(X + 1, Y), C = In.Get(X - 1, Y), D = In.Get(X, Y + 1);
				if (Keep && Keep->Get(X, Y))
				{
					O.Set(2 * X, 2 * Y, E);
					O.Set(2 * X + 1, 2 * Y, E);
					O.Set(2 * X, 2 * Y + 1, E);
					O.Set(2 * X + 1, 2 * Y + 1, E);
					continue;
				}
				O.Set(2 * X, 2 * Y, (C == A && C != D && A != B) ? A : E);
				O.Set(2 * X + 1, 2 * Y, (A == B && A != C && B != D) ? B : E);
				O.Set(2 * X, 2 * Y + 1, (D == C && D != B && C != A) ? C : E);
				O.Set(2 * X + 1, 2 * Y + 1, (B == D && B != A && D != C) ? D : E);
			}
		}
		return O;
	}

	/** Scale3x (AdvMAME3x), except the Keep pixels' corners. */
	FBits Scale3x(const FBits& In, const FBits* Keep = nullptr)
	{
		FBits O(In.W * 3, In.H * 3);
		for (int32 Y = 0; Y < In.H; ++Y)
		{
			for (int32 X = 0; X < In.W; ++X)
			{
				const bool A = In.Get(X - 1, Y - 1), B = In.Get(X, Y - 1), C = In.Get(X + 1, Y - 1);
				const bool D = In.Get(X - 1, Y), E = In.Get(X, Y), F = In.Get(X + 1, Y);
				const bool G = In.Get(X - 1, Y + 1), H = In.Get(X, Y + 1), I = In.Get(X + 1, Y + 1);
				bool Px[9] = { E, E, E, E, E, E, E, E, E };
				if (B != H && D != F && !(Keep && Keep->Get(X, Y)))
				{
					Px[0] = D == B ? D : E;
					Px[1] = ((D == B && E != C) || (B == F && E != A)) ? B : E;
					Px[2] = B == F ? F : E;
					Px[3] = ((D == B && E != G) || (D == H && E != A)) ? D : E;
					Px[5] = ((B == F && E != I) || (H == F && E != C)) ? F : E;
					Px[6] = D == H ? D : E;
					Px[7] = ((D == H && E != I) || (H == F && E != G)) ? H : E;
					Px[8] = H == F ? F : E;
				}
				for (int32 k = 0; k < 9; ++k)
				{
					O.Set(3 * X + k % 3, 3 * Y + k / 3, Px[k]);
				}
			}
		}
		return O;
	}

	FBits Upscale(const FBits& In, int32 R)
	{
		// The stem corners are kept square in the design's pixels; 4x smooths the result once more, which only takes
		// one fine pixel off those corners.
		const FBits Keep = SquareCorners(In);
		switch (R)
		{
		case 2: return Scale2x(In, &Keep);
		case 3: return Scale3x(In, &Keep);
		case 4: return Scale2x(Scale2x(In, &Keep));
		default: return In;
		}
	}

	/** Outline / shadow thickness of text drawn R times finer than the design. */
	int32 OutlineT(int32 R)
	{
		return R >= 3 ? 2 : 1;
	}

	struct FFont
	{
		int32 R = 1, T = 1, CellW = 1, CellH = 1;
		FSlateBrush Fill[NumGlyphs];
		FSlateBrush Edge[NumGlyphs]; // the glyph grown by T all round, for outlines
	};

	const FFont& GetFont(int32 R)
	{
		static TMap<int32, FFont*>* Fonts = new TMap<int32, FFont*>();
		if (FFont* const* Found = Fonts->Find(R))
		{
			return **Found;
		}
		FFont* F = new FFont();
		Fonts->Add(R, F);
		F->R = R;
		F->T = OutlineT(R);
		const int32 T = F->T;
		F->CellW = 6 * R + 2 * T + 1;
		F->CellH = GlyphH * R + 2 * T + 1;
		FImage FillImg(F->CellW * AtlasCols, F->CellH * AtlasRows), EdgeImg(F->CellW * AtlasCols, F->CellH * AtlasRows);
		TArray<int32> Widths;
		for (int32 i = 0; i < NumGlyphs; ++i)
		{
			const FBits Big = Upscale(BaseGlyphs()[i], R);
			Widths.Add(Big.W);
			const int32 X0 = (i % AtlasCols) * F->CellW + T, Y0 = (i / AtlasCols) * F->CellH + T;
			for (int32 Y = -T; Y < Big.H + T; ++Y)
			{
				for (int32 X = -T; X < Big.W + T; ++X)
				{
					if (Big.Get(X, Y))
					{
						FillImg.Set(X0 + X, Y0 + Y, FColor::White);
					}
					bool bNear = false;
					for (int32 Dy = -T; Dy <= T && !bNear; ++Dy)
					{
						for (int32 Dx = -T; Dx <= T && !bNear; ++Dx)
						{
							bNear = Dx * Dx + Dy * Dy <= T * T + 1 && Big.Get(X + Dx, Y + Dy);
						}
					}
					if (bNear)
					{
						EdgeImg.Set(X0 + X, Y0 + Y, FColor::White);
					}
				}
			}
		}
		UTexture2D* FillTex = MakeTexture(FillImg, FString::Printf(TEXT("OceanPixelFont%d"), R));
		UTexture2D* EdgeTex = MakeTexture(EdgeImg, FString::Printf(TEXT("OceanPixelFontOutline%d"), R));
		for (int32 i = 0; i < NumGlyphs; ++i)
		{
			const float X0 = float((i % AtlasCols) * F->CellW), Y0 = float((i / AtlasCols) * F->CellH);
			const FBox2f Uv(FVector2f(X0 / FillImg.W, Y0 / FillImg.H), FVector2f((X0 + Widths[i] + 2 * T) / FillImg.W, (Y0 + GlyphH * R + 2 * T) / FillImg.H));
			F->Fill[i] = ImageBrush(FillTex, FillImg);
			F->Fill[i].SetUVRegion(Uv);
			F->Edge[i] = ImageBrush(EdgeTex, EdgeImg);
			F->Edge[i].SetUVRegion(Uv);
		}
		return *F;
	}

	// ------------------------------------------------------------------------------------------------
	// Caches
	// ------------------------------------------------------------------------------------------------

	float GGeometryScale = 0.f;

	float CurrentDpi()
	{
		float D = GGeometryScale;
		if (D <= 0.f)
		{
			// Nothing painted yet: work it out from the game's screen size the way the engine's DPI curve does.
			D = 1.f;
			if (GEngine && GEngine->GameViewport)
			{
				FVector2D Size;
				GEngine->GameViewport->GetViewportSize(Size);
				if (Size.X > 0.0 && Size.Y > 0.0)
				{
					D = GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(int32(Size.X), int32(Size.Y)));
				}
			}
		}
		return FMath::Max(D, 0.1f);
	}

	struct FShared
	{
		UTexture2D* ParchTex = nullptr;
		FImage ParchImg;
		UTexture2D* LogTex = nullptr;
		FImage LogImg;
		TMap<int32, FFrameArt> Frames;
		TMap<int32, FSlateBrush> Icons;
		TMap<int32, FSlateBrush> Ropes;
		TMap<uint32, FSlateBrush> Titles;
	};

	FShared& Shared()
	{
		static FShared* S = nullptr;
		if (!S)
		{
			S = new FShared();
			S->ParchImg = ParchmentImage();
			S->ParchTex = MakeTexture(S->ParchImg, TEXT("OceanPixelParchment"));
			S->LogImg = LogBoardImage();
			S->LogTex = MakeTexture(S->LogImg, TEXT("OceanPixelLogBoard"));
		}
		return *S;
	}

	const FFrameArt& GetFrameArt(EFrame Frame, int32 K)
	{
		FShared& S = Shared();
		const int32 Key = int32(Frame) * 1000 + K;
		if (const FFrameArt* Found = S.Frames.Find(Key))
		{
			return *Found;
		}
		const FString Name = FString::Printf(TEXT("OceanPixelFrame%d_%d"), int32(Frame), K);
		FFrameArt Art;
		switch (Frame)
		{
		case EFrame::Panel:
		case EFrame::Log:
		{
			const int32 B = 8 * K;
			const int32 E = 96;
			const float Inset = float(B - K - 1);
			const bool bLog = Frame == EFrame::Log;
			Art = BuildFrameArt(Name, B, B, B, B, E, [K, E](int32 X, int32 Y, int32 VW, int32 VH) { return PanelPixel(X, Y, VW, VH, K, E); },
				bLog ? S.LogImg : S.ParchImg, bLog ? S.LogTex : S.ParchTex, FMargin(Inset));
			break;
		}
		case EFrame::Plank:
		case EFrame::PlankHover:
		case EFrame::PlankPressed:
		{
			// The planks under every kind of button are the same, made once per size.
			const FFrameArt* Normal = Frame == EFrame::Plank ? nullptr : &GetFrameArt(EFrame::Plank, K);
			const int32 Kind = int32(Frame) - int32(EFrame::Plank);
			const int32 B = 3 * K;
			FImage PlankImg;
			UTexture2D* PlankTex = nullptr;
			if (Normal)
			{
				PlankImg = FImage(Normal->FillSize.X, Normal->FillSize.Y);
				PlankTex = Cast<UTexture2D>(Normal->Fill.GetResourceObject());
			}
			else
			{
				PlankImg = PlanksImage(K);
				PlankTex = MakeTexture(PlankImg, FString::Printf(TEXT("OceanPixelPlanks%d"), K));
			}
			Art = BuildFrameArt(Name, B, B, B, B, 48, [K, Kind](int32 X, int32 Y, int32 VW, int32 VH) { return PlankPixel(X, Y, VW, VH, K, Kind); },
				PlankImg, PlankTex, FMargin(1.f));
			break;
		}
		default: // Scroll
		{
			const int32 Lw = 6 * K, Tb = 3 * K;
			const int32 E = 48;
			Art = BuildFrameArt(Name, Lw, Tb, Lw, Tb, E, [K, E](int32 X, int32 Y, int32 VW, int32 VH) { return ScrollPixel(X, Y, VW, VH, K, E); },
				S.ParchImg, S.ParchTex, FMargin(float(Lw - 1), float(K), float(Lw - 1), float(K)));
			break;
		}
		}
		return S.Frames.Add(Key, Art);
	}

	const FSlateBrush& GetIcon(EIcon Icon, int32 K)
	{
		FShared& S = Shared();
		const int32 Key = int32(Icon) * 1000 + K;
		if (const FSlateBrush* Found = S.Icons.Find(Key))
		{
			return *Found;
		}
		const FImage Img = IconImage(Icon, K);
		return S.Icons.Add(Key, ImageBrush(MakeTexture(Img, FString::Printf(TEXT("OceanPixelIcon%d_%d"), int32(Icon), K)), Img));
	}

	const FSlateBrush& GetRope(int32 K)
	{
		FShared& S = Shared();
		if (const FSlateBrush* Found = S.Ropes.Find(K))
		{
			return *Found;
		}
		const FImage Img = RopeImage(K);
		return S.Ropes.Add(K, ImageBrush(MakeTexture(Img, FString::Printf(TEXT("OceanPixelRope%d"), K)), Img, ESlateBrushTileType::Horizontal));
	}

	/** A line of title lettering, made once for each text, size and style. */
	const FSlateBrush& GetTitle(const FString& Text, int32 K, bool bInk)
	{
		FShared& S = Shared();
		const uint32 Key = FCrc::StrCrc32(*FString::Printf(TEXT("%d %d %s"), K, bInk ? 1 : 0, *Text));
		if (const FSlateBrush* Found = S.Titles.Find(Key))
		{
			return *Found;
		}
		OceanTitleArt::FArt Art = OceanTitleArt::Draw(Text, K, bInk ? OceanTitleArt::EStyle::Ink : OceanTitleArt::EStyle::Gold);
		FImage Img(Art.W, Art.H);
		Img.P = MoveTemp(Art.Pixels);
		return S.Titles.Add(Key, ImageBrush(MakeTexture(Img, TEXT("OceanPixelTitle")), Img));
	}

	/** Local offset that puts the widget's top left corner on a whole screen pixel (so no art pixel is split). */
	FVector2f SnapOffset(const FGeometry& G)
	{
		const FVector2f Abs = G.GetAbsolutePosition();
		const FVector2f Frac(Abs.X - FMath::RoundToFloat(Abs.X), Abs.Y - FMath::RoundToFloat(Abs.Y));
		return -Frac / FMath::Max(G.Scale, 0.01f);
	}

	/**
	 * Draws Brush over the rectangle (X, Y, W, H) of the widget, F local units per texel. (Slate tiles a brush once per
	 * texel per local unit whatever its ImageSize, so the element is drawn in a space scaled by F.)
	 */
	void DrawArt(FSlateWindowElementList& Out, int32 Layer, const FGeometry& Geometry, const FSlateBrush& Brush, const FVector2f& Origin, float X, float Y, float W, float H,
		float F, const FLinearColor& Tint = FLinearColor::White)
	{
		if (W <= 0.f || H <= 0.f || F <= 0.f)
		{
			return;
		}
		FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(FVector2f(W / F, H / F), FSlateLayoutTransform(F, Origin + FVector2f(X, Y))), &Brush,
			ESlateDrawEffect::None, Tint);
	}

	/** Text drawn R times finer than the design, G local units per text pixel. */
	void TextMetrics(float Scale, int32& OutR, float& OutG)
	{
		// The finest font (R) and the whole number of fine pixels per font pixel (G) that come nearest the size asked
		// for (exactly, when they can).
		const int32 K = Res(Scale);
		int32 R = 1, Gp = K, BestErr = MAX_int32;
		for (const int32 Cand : { 4, 3, 2 })
		{
			if (Cand > K)
			{
				continue;
			}
			const int32 G = FMath::Max(1, FMath::RoundToInt32(float(K) / Cand));
			const int32 Err = FMath::Abs(Cand * G - K);
			if (Err < BestErr)
			{
				BestErr = Err;
				R = Cand;
				Gp = G;
			}
		}
		OutR = R;
		OutG = FinePx() * float(Gp);
	}
} // namespace

float FinePx()
{
	const float D = CurrentDpi();
	return FMath::Max(1.f, FMath::RoundToFloat(D)) / D;
}

int32 Res(float Scale)
{
	const float D = CurrentDpi();
	return FMath::Max(1, FMath::RoundToInt32(Scale * D / FMath::Max(1.f, FMath::RoundToFloat(D))));
}

float Unit(float Scale)
{
	return Res(Scale) * FinePx();
}

void NoteGeometryScale(float Scale)
{
	if (Scale > 0.f)
	{
		GGeometryScale = Scale;
	}
}

FMargin FrameBorder(EFrame Frame)
{
	switch (Frame)
	{
	case EFrame::Panel:
	case EFrame::Log: return FMargin(8.f);
	case EFrame::Scroll: return FMargin(6.f, 3.f);
	default: return FMargin(3.f);
	}
}

void PaintFrame(EFrame Frame, const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale, const FLinearColor& FillTint)
{
	if (!IsInGameThread())
	{
		return;
	}
	NoteGeometryScale(Geometry.Scale);
	const int32 K = Res(Scale);
	const FFrameArt& Art = GetFrameArt(Frame, K);
	const float F = FinePx();
	const FVector2f Size = FVector2f(Geometry.GetLocalSize());
	const FVector2f O = SnapOffset(Geometry);
	const FMargin& In = Art.FillInset;
	DrawArt(Out, Layer, Geometry, Art.Fill, O, In.Left * F, In.Top * F, Size.X - (In.Left + In.Right) * F, Size.Y - (In.Top + In.Bottom) * F, F, FillTint);

	const float L = Art.Border[0] * F, T = Art.Border[1] * F, R = Art.Border[2] * F, B = Art.Border[3] * F;
	const float Cw = float(Art.CornerSize.X), Ch = float(Art.CornerSize.Y);
	const float Lu = Art.Border[0] / Cw, Tv = Art.Border[1] / Ch;
	auto Corner = [&](float X, float Y, float W, float H, float U0, float V0, float U1, float V1)
	{
		FSlateBrush Piece = Art.Corner;
		Piece.SetUVRegion(FBox2f(FVector2f(U0, V0), FVector2f(U1, V1)));
		DrawArt(Out, Layer + 1, Geometry, Piece, O, X, Y, W, H, F);
	};
	Corner(0.f, 0.f, L, T, 0.f, 0.f, Lu, Tv);
	Corner(Size.X - R, 0.f, R, T, Lu, 0.f, 1.f, Tv);
	Corner(0.f, Size.Y - B, L, B, 0.f, Tv, Lu, 1.f);
	Corner(Size.X - R, Size.Y - B, R, B, Lu, Tv, 1.f, 1.f);
	DrawArt(Out, Layer + 1, Geometry, Art.Edge[0], O, L, 0.f, Size.X - L - R, T, F);
	DrawArt(Out, Layer + 1, Geometry, Art.Edge[1], O, L, Size.Y - B, Size.X - L - R, B, F);
	DrawArt(Out, Layer + 1, Geometry, Art.Edge[2], O, 0.f, T, L, Size.Y - T - B, F);
	DrawArt(Out, Layer + 1, Geometry, Art.Edge[3], O, Size.X - R, T, R, Size.Y - T - B, F);
}

FIntPoint IconSize(EIcon Icon)
{
	return BaseIconSize(Icon);
}

void PaintIcon(EIcon Icon, const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale, const FVector2f& TopLeft, const FLinearColor& Tint)
{
	if (!IsInGameThread())
	{
		return;
	}
	NoteGeometryScale(Geometry.Scale);
	const int32 K = Res(Scale);
	const float F = FinePx();
	const FIntPoint S = BaseIconSize(Icon);
	DrawArt(Out, Layer, Geometry, GetIcon(Icon, K), SnapOffset(Geometry), TopLeft.X, TopLeft.Y, S.X * K * F, S.Y * K * F, F, Tint);
}

void PaintRope(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale)
{
	if (!IsInGameThread())
	{
		return;
	}
	NoteGeometryScale(Geometry.Scale);
	const int32 K = Res(Scale);
	const float F = FinePx();
	DrawArt(Out, Layer, Geometry, GetRope(K), SnapOffset(Geometry), 0.f, 0.f, Geometry.GetLocalSize().X, 5 * K * F, F);
}

const FButtonStyle& InvisibleButtonStyle()
{
	static const FButtonStyle Style = []()
	{
		FButtonStyle S;
		S.SetNormal(FSlateNoResource());
		S.SetHovered(FSlateNoResource());
		S.SetPressed(FSlateNoResource());
		S.SetDisabled(FSlateNoResource());
		S.SetNormalPadding(FMargin(0.f));
		S.SetPressedPadding(FMargin(0.f));
		return S;
	}();
	return Style;
}

const FScrollBarStyle& ScrollBarStyle()
{
	static FScrollBarStyle Style;
	static bool bMade = false;
	if (!bMade && IsInGameThread())
	{
		bMade = true;
		Style = FCoreStyle::Get().GetWidgetStyle<FScrollBarStyle>("ScrollBar");
		// A wooden peg (a little plank standing on end) in a dark groove.
		auto Peg = [](bool bHover)
		{
			constexpr int32 W = 12, H = 36;
			FImage Img(W, H);
			for (int32 Y = 0; Y < H; ++Y)
			{
				for (int32 X = 0; X < W; ++X)
				{
					const FColor Edge = PlankPixel(X, Y, W, H, 2, bHover ? 1 : 0);
					const bool bInside = !(Edge.A == 0 && (X == 0 || Y == 0 || X == W - 1 || Y == H - 1));
					const FColor Wood = bInside ? Pick(WoodRamp, 0.5f + 0.15f * BoardGrain(9, X, Y, H, 6) + (bHover ? 0.12f : 0.f), X, Y) : Clear;
					Img.Set(X, Y, Over(Wood, Edge));
				}
			}
			FSlateBrush B = ImageBrush(MakeTexture(Img, bHover ? TEXT("OceanPixelPegHover") : TEXT("OceanPixelPeg")), Img);
			B.DrawAs = ESlateBrushDrawType::Box;
			B.Margin = FMargin(0.f, 1.f / 3.f, 0.f, 1.f / 3.f);
			return B;
		};
		const FSlateBrush Thumb = Peg(false), ThumbHover = Peg(true);
		FSlateBrush Groove = ImageBrush(Shared().LogTex, Shared().LogImg, ESlateBrushTileType::Both);
		Style.SetNormalThumbImage(Thumb).SetHoveredThumbImage(ThumbHover).SetDraggedThumbImage(ThumbHover)
			.SetVerticalBackgroundImage(Groove).SetHorizontalBackgroundImage(Groove)
			.SetVerticalTopSlotImage(FSlateNoResource()).SetVerticalBottomSlotImage(FSlateNoResource())
			.SetHorizontalTopSlotImage(FSlateNoResource()).SetHorizontalBottomSlotImage(FSlateNoResource());
	}
	return Style;
}
} // namespace OceanPixelUI

// ----------------------------------------------------------------------------------------------------
// SPixelText
// ----------------------------------------------------------------------------------------------------

void SPixelText::Construct(const FArguments& InArgs)
{
	Text = InArgs._Text;
	Scale = InArgs._Scale;
	Color = InArgs._Color;
	ShadowColor = InArgs._ShadowColor;
	OutlineColor = InArgs._OutlineColor;
	Justification = InArgs._Justification;
	WrapWidth = InArgs._WrapWidth;
	bMono = InArgs._Mono;
}

void SPixelText::SetText(const FString& InText)
{
	if (InText != Text)
	{
		Text = InText;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

void SPixelText::SetColor(const FLinearColor& InColor)
{
	Color = InColor;
	Invalidate(EInvalidateWidgetReason::Paint);
}

int32 SPixelText::Advance(TCHAR C, int32 R) const
{
	using namespace OceanPixelUI;
	if (bMono)
	{
		return 6 * R;
	}
	// Outlined letters (titles) get extra room so their outlines do not run together.
	return (BaseGlyphs()[GlyphIndex(C)].W + 1) * R + (OutlineColor.A > 0.f ? OutlineT(R) : 0);
}

int32 SPixelText::Margin(int32 R) const
{
	return (OutlineColor.A > 0.f || ShadowColor.A > 0.f) ? OceanPixelUI::OutlineT(R) : 0;
}

void SPixelText::Layout(int32 R, int32 WrapPx, TArray<FLine>& Out) const
{
	Out.Reset();
	const int32 N = Text.Len();
	auto Measure = [this, R](int32 Start, int32 Len)
	{
		int32 W = 0;
		for (int32 k = 0; k < Len; ++k)
		{
			W += Advance(Text[Start + k], R);
		}
		return FMath::Max(W - R, 0);
	};
	int32 P0 = 0;
	while (P0 <= N)
	{
		int32 P1 = P0;
		while (P1 < N && Text[P1] != TEXT('\n'))
		{
			++P1;
		}
		// One paragraph [P0, P1): lines no wider than WrapPx, broken at spaces.
		int32 S = P0;
		do
		{
			int32 W = 0, E = S, Break = -1;
			while (E < P1)
			{
				const int32 Adv = Advance(Text[E], R);
				if (WrapPx > 0 && E > S && W + Adv - R > WrapPx)
				{
					break;
				}
				if (Text[E] == TEXT(' '))
				{
					Break = E;
				}
				W += Adv;
				++E;
			}
			if (E < P1 && Break > S)
			{
				E = Break;
			}
			FLine L;
			L.Start = S;
			L.Len = E - S;
			L.Width = Measure(S, E - S);
			Out.Add(L);
			S = E;
			while (S < P1 && E < P1 && Text[S] == TEXT(' '))
			{
				++S;
			}
		} while (S < P1);
		P0 = P1 + 1;
	}
}

FVector2D SPixelText::ComputeDesiredSize(float) const
{
	using namespace OceanPixelUI;
	int32 R;
	float G;
	TextMetrics(Scale, R, G);
	const int32 M = Margin(R);
	const int32 WrapPx = WrapWidth > 0.f ? FMath::Max(1, FMath::FloorToInt(WrapWidth / G) - 2 * M) : 0;
	TArray<FLine> Lines;
	Layout(R, WrapPx, Lines);
	int32 W = 0;
	for (const FLine& L : Lines)
	{
		W = FMath::Max(W, L.Width);
	}
	const int32 H = Lines.Num() * GlyphH * R + FMath::Max(Lines.Num() - 1, 0) * LineGap * R;
	return FVector2D((W + 2 * M) * G, (H + 2 * M) * G);
}

int32 SPixelText::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace OceanPixelUI;
	if (!IsInGameThread())
	{
		return LayerId;
	}
	NoteGeometryScale(AllottedGeometry.Scale);
	int32 R;
	float G;
	TextMetrics(Scale, R, G);
	const FFont& Font = GetFont(R);
	const int32 T = Font.T;
	const int32 M = Margin(R);
	const int32 AvailPx = FMath::FloorToInt(float(AllottedGeometry.GetLocalSize().X) / G) - 2 * M;
	const int32 WrapPx = WrapWidth > 0.f ? FMath::Max(1, FMath::FloorToInt(WrapWidth / G) - 2 * M) : 0;
	TArray<FLine> Lines;
	Layout(R, WrapPx, Lines);
	const FVector2f Origin = SnapOffset(AllottedGeometry);

	const float Opacity = InWidgetStyle.GetColorAndOpacityTint().A;
	FLinearColor Main = Color.Get();
	Main.A *= Opacity;
	FLinearColor Shadow = ShadowColor;
	Shadow.A *= Opacity;
	FLinearColor Edge = OutlineColor;
	Edge.A *= Opacity;
	// Outlined titles are shaded like metal: lighter at the top of each letter, darker at the bottom.
	const bool bShade = Edge.A > 0.f;
	FLinearColor Light = Main +(FLinearColor(1.f, 1.f, 1.f, Main.A) - Main) * 0.38f;
	Light.A = Main.A;
	FLinearColor Dark = Main * 0.55f;
	Dark.A = Main.A;
	const int32 TopRows = FMath::RoundToInt32(2.5f * R), BottomRow = FMath::RoundToInt32(5.3f * R), CapRows = 7 * R;

	auto Cell = [&](const FSlateBrush& Brush, int32 Glyph, int32 Px, int32 Py, int32 Row0, int32 Rows, int32 Layer, const FLinearColor& Tint)
	{
		// Px, Py: where the glyph's ink box starts (text pixels); Row0 / Rows: a band of rows of the cell, or all of it.
		const int32 W = BaseGlyphs()[Glyph].W * R + 2 * T;
		const int32 CellRows = GlyphH * R + 2 * T;
		const int32 R0 = Rows > 0 ? T + Row0 : 0;
		const int32 Rn = Rows > 0 ? Rows : CellRows;
		FSlateBrush Piece = Brush;
		const FBox2f& Full = Brush.GetUVRegion();
		const float Vh = Full.Max.Y - Full.Min.Y;
		Piece.SetUVRegion(FBox2f(FVector2f(Full.Min.X, Full.Min.Y + Vh * R0 / CellRows), FVector2f(Full.Max.X, Full.Min.Y + Vh * (R0 + Rn) / CellRows)));
		DrawArt(OutDrawElements, Layer, AllottedGeometry, Piece, Origin, (Px - T) * G, (Py - T + R0) * G, W * G, Rn * G, G, Tint);
	};

	for (int32 li = 0; li < Lines.Num(); ++li)
	{
		const FLine& L = Lines[li];
		int32 X = M;
		if (Justification == ETextJustify::Center)
		{
			X = M + FMath::Max((AvailPx - L.Width) / 2, 0);
		}
		else if (Justification == ETextJustify::Right)
		{
			X = M + FMath::Max(AvailPx - L.Width, 0);
		}
		const int32 Y = M + li * (GlyphH + LineGap) * R;
		for (int32 k = 0; k < L.Len; ++k)
		{
			const TCHAR C = Text[L.Start + k];
			const int32 Gi = GlyphIndex(C);
			if (C != TEXT(' '))
			{
				const int32 Gx = X + (bMono ? FMath::Max((5 - BaseGlyphs()[Gi].W) * R / 2, 0) : 0);
				if (Shadow.A > 0.f)
				{
					Cell(Edge.A > 0.f ? Font.Edge[Gi] : Font.Fill[Gi], Gi, Gx + T, Y + T, 0, 0, LayerId, Shadow);
				}
				if (Edge.A > 0.f)
				{
					Cell(Font.Edge[Gi], Gi, Gx, Y, 0, 0, LayerId, Edge);
				}
				Cell(Font.Fill[Gi], Gi, Gx, Y, 0, 0, LayerId + 1, Main);
				if (bShade)
				{
					Cell(Font.Fill[Gi], Gi, Gx, Y, 0, TopRows, LayerId + 2, Light);
					Cell(Font.Fill[Gi], Gi, Gx, Y, BottomRow, CapRows - BottomRow, LayerId + 2, Dark);
				}
			}
			X += Advance(C, R);
		}
	}
	return LayerId + 2;
}

// ----------------------------------------------------------------------------------------------------
// SPixelTitle
// ----------------------------------------------------------------------------------------------------

FVector2D SPixelTitle::ComputeDesiredSize(float) const
{
	using namespace OceanPixelUI;
	if (!IsInGameThread())
	{
		return FVector2D::ZeroVector;
	}
	return FVector2D(GetTitle(Text, Res(Scale), bInk).GetImageSize()) * FinePx();
}

int32 SPixelTitle::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace OceanPixelUI;
	if (!IsInGameThread())
	{
		return LayerId;
	}
	NoteGeometryScale(AllottedGeometry.Scale);
	const FSlateBrush& Brush = GetTitle(Text, Res(Scale), bInk);
	const float F = FinePx();
	const FVector2f Size = Brush.GetImageSize() * F;
	DrawArt(OutDrawElements, LayerId, AllottedGeometry, Brush, SnapOffset(AllottedGeometry), 0.f, 0.f, Size.X, Size.Y, F,
		FLinearColor(1.f, 1.f, 1.f, InWidgetStyle.GetColorAndOpacityTint().A));
	return LayerId;
}

// ----------------------------------------------------------------------------------------------------
// SPixelFrame, SPixelButton, SPixelIcon, SPixelRope
// ----------------------------------------------------------------------------------------------------

void SPixelFrame::Construct(const FArguments& InArgs)
{
	Frame = InArgs._Frame;
	Scale = InArgs._Scale;
	FillTint = InArgs._FillTint;
	Padding = InArgs._Padding;
	ChildSlot.Padding(TAttribute<FMargin>::CreateSP(this, &SPixelFrame::GetPadding))
	[
		InArgs._Content.Widget
	];
}

FMargin SPixelFrame::GetPadding() const
{
	const float U = OceanPixelUI::Unit(Scale);
	const FMargin B = OceanPixelUI::FrameBorder(Frame);
	return FMargin((B.Left + Padding.Left) * U, (B.Top + Padding.Top) * U, (B.Right + Padding.Right) * U, (B.Bottom + Padding.Bottom) * U);
}

int32 SPixelFrame::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	FLinearColor Tint = FillTint;
	Tint.A *= InWidgetStyle.GetColorAndOpacityTint().A;
	OceanPixelUI::PaintFrame(Frame, AllottedGeometry, OutDrawElements, LayerId, Scale, Tint);
	return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 2, InWidgetStyle, bParentEnabled);
}

void SPixelButton::Construct(const FArguments& InArgs)
{
	Scale = InArgs._Scale;
	Tint = InArgs._Tint;
	Padding = InArgs._Padding;
	ChildSlot
	[
		SAssignNew(Button, SButton)
		.ButtonStyle(&OceanPixelUI::InvisibleButtonStyle())
		.ContentPadding(TAttribute<FMargin>::CreateSP(this, &SPixelButton::GetContentPadding))
		.OnClicked(InArgs._OnClicked)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Center)
		[
			InArgs._Content.Widget
		]
	];
}

bool SPixelButton::IsButtonHovered() const
{
	return Button.IsValid() && Button->IsHovered();
}

bool SPixelButton::IsButtonPressed() const
{
	return Button.IsValid() && Button->IsPressed();
}

FMargin SPixelButton::GetContentPadding() const
{
	// Pressed in: the label moves down and right a little.
	const float U = OceanPixelUI::Unit(Scale);
	const FMargin B = OceanPixelUI::FrameBorder(OceanPixelUI::EFrame::Plank);
	const float Push = IsButtonPressed() ? FMath::Max(1, OceanPixelUI::Res(Scale) / 2) * OceanPixelUI::FinePx() : 0.f;
	return FMargin((B.Left + Padding.Left) * U + Push, (B.Top + Padding.Top) * U + Push, (B.Right + Padding.Right) * U - Push, (B.Bottom + Padding.Bottom) * U - Push);
}

int32 SPixelButton::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace OceanPixelUI;
	const EFrame F = IsButtonPressed() ? EFrame::PlankPressed : (IsButtonHovered() ? EFrame::PlankHover : EFrame::Plank);
	FLinearColor Fill = Tint.Get();
	if (IsButtonPressed())
	{
		Fill *= 0.78f;
	}
	else if (IsButtonHovered())
	{
		Fill *= 1.12f;
	}
	Fill.A = Tint.Get().A * InWidgetStyle.GetColorAndOpacityTint().A;
	PaintFrame(F, AllottedGeometry, OutDrawElements, LayerId, Scale, Fill);
	return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 2, InWidgetStyle, bParentEnabled);
}

void SPixelIcon::SetIcon(OceanPixelUI::EIcon InIcon)
{
	if (InIcon != Icon)
	{
		Icon = InIcon;
		Invalidate(EInvalidateWidgetReason::LayoutAndVolatility);
	}
}

int32 SPixelIcon::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	OceanPixelUI::PaintIcon(Icon, AllottedGeometry, OutDrawElements, LayerId, Scale, FVector2f(0.f, 0.f), FLinearColor(1.f, 1.f, 1.f, InWidgetStyle.GetColorAndOpacityTint().A));
	return LayerId;
}

FVector2D SPixelIcon::ComputeDesiredSize(float) const
{
	const float U = OceanPixelUI::Unit(Scale);
	const FIntPoint S = OceanPixelUI::IconSize(Icon);
	return FVector2D(S.X * U, S.Y * U);
}

int32 SPixelRope::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	OceanPixelUI::PaintRope(AllottedGeometry, OutDrawElements, LayerId, Scale);
	return LayerId;
}

FVector2D SPixelRope::ComputeDesiredSize(float) const
{
	return FVector2D(8.0, 5.0 * OceanPixelUI::Unit(Scale));
}

SPixelFit::SPixelFit()
	: Versions(this)
{
}

void SPixelFit::Construct(const FArguments& InArgs, const TArray<TSharedRef<SWidget>>& InVersions)
{
	bByWidth = InArgs._ByWidth;
	for (const TSharedRef<SWidget>& V : InVersions)
	{
		Versions.Add(V);
	}
}

void SPixelFit::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	const int32 N = Versions.Num();
	if (N == 0)
	{
		return;
	}
	// (Every version has its desired size: the prepass measures all of a panel's children.)
	const FVector2D Size = AllottedGeometry.GetLocalSize();
	int32 Pick = N - 1;
	for (int32 i = 0; i < N; ++i)
	{
		const FVector2D Wants = Versions.GetChildAt(i)->GetDesiredSize();
		if (bByWidth ? Wants.X <= Size.X + 0.5 : Wants.Y <= Size.Y + 0.5)
		{
			Pick = i;
			break;
		}
	}
	LastPick = Pick;
	const TSharedRef<const SWidget> Chosen = Versions.GetChildAt(Pick);
	const TSharedRef<SWidget> Child = ConstCastSharedRef<SWidget>(Chosen);
	ArrangedChildren.AddWidget(Child->GetVisibility(),
		AllottedGeometry.MakeChild(Child, FVector2D(0.0, 0.0), bByWidth ? Size : FVector2D(Size.X, Child->GetDesiredSize().Y)));
}

FVector2D SPixelFit::ComputeDesiredSize(float) const
{
	const int32 N = Versions.Num();
	if (N == 0)
	{
		return FVector2D::ZeroVector;
	}
	// By width, the height of the version shown last time (the smaller ones are lower), and no more width than the narrowest needs.
	return bByWidth ? FVector2D(Versions.GetChildAt(N - 1)->GetDesiredSize().X, Versions.GetChildAt(FMath::Clamp(LastPick, 0, N - 1))->GetDesiredSize().Y)
		: Versions.GetChildAt(0)->GetDesiredSize();
}


// ----------------------------------------------------------------------------------------------------
// SPixelSlider, SPixelSwatch
// ----------------------------------------------------------------------------------------------------

void SPixelSlider::Construct(const FArguments& InArgs)
{
	Value = InArgs._Value;
	OnChanged = InArgs._OnChanged;
	Scale = InArgs._Scale;
}

FVector2D SPixelSlider::ComputeDesiredSize(float) const
{
	return FVector2D(200.0, 14.0 * OceanPixelUI::Unit(Scale));
}

int32 SPixelSlider::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Cull, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle& Style, bool bParentEnabled) const
{
	using namespace OceanPixelUI;
	NoteGeometryScale(Geo.Scale);
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	const FVector2f Size = FVector2f(Geo.GetLocalSize());
	const float U = Unit(Scale);
	const float Knob = 11.f * U;
	const float X0 = Knob * 0.5f, X1 = Size.X - Knob * 0.5f;
	const float V = FMath::Clamp(Value.Get(), 0.f, 1.f);
	const float Kx = FMath::Lerp(X0, X1, V);
	const float Ty = Size.Y * 0.5f - 2.f * U, Th = 4.f * U;
	auto Box = [&](float X, float Y, float W, float H, const FLinearColor& C, int32 L)
	{
		FSlateDrawElement::MakeBox(Out, L, Geo.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X, Y))), White, ESlateDrawEffect::None, C);
	};
	// The groove (dark, with a light lower lip), gold up to the coin.
	Box(X0 - U, Ty - U, X1 - X0 + 2.f * U, Th + 2.f * U, Color::DarkOutline(), Layer);
	Box(X0, Ty, X1 - X0, Th, Color::Srgb(70, 44, 22), Layer + 1);
	Box(X0, Ty + Th - U, X1 - X0, U, Color::Srgb(120, 84, 48), Layer + 1);
	Box(X0, Ty, Kx - X0, Th, Color::Srgb(236, 188, 62), Layer + 2);
	Box(X0, Ty, Kx - X0, U, Color::Srgb(255, 236, 150), Layer + 2);
	// Ten notches along it.
	for (int32 i = 0; i <= 10; ++i)
	{
		Box(FMath::RoundToFloat(FMath::Lerp(X0, X1, i / 10.f)), Ty + Th + 2.f * U, U, (i % 5 == 0 ? 3.f : 2.f) * U, Color::FadedInk(), Layer + 1);
	}
	const FIntPoint Ic = IconSize(EIcon::Coin);
	PaintIcon(EIcon::Coin, Geo, Out, Layer + 3, Scale, FVector2f(Kx - Ic.X * U * 0.5f, Size.Y * 0.5f - Ic.Y * U * 0.5f));
	return Layer + 3;
}

FReply SPixelSlider::OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& E)
{
	if (E.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	bDragging = true;
	SetFrom(Geo, E);
	return FReply::Handled().CaptureMouse(SharedThis(this));
}

FReply SPixelSlider::OnMouseMove(const FGeometry& Geo, const FPointerEvent& E)
{
	if (bDragging && HasMouseCapture())
	{
		SetFrom(Geo, E);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SPixelSlider::OnMouseButtonUp(const FGeometry& Geo, const FPointerEvent& E)
{
	if (bDragging)
	{
		bDragging = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

FCursorReply SPixelSlider::OnCursorQuery(const FGeometry&, const FPointerEvent&) const
{
	return FCursorReply::Cursor(EMouseCursor::Hand);
}

void SPixelSlider::SetFrom(const FGeometry& Geo, const FPointerEvent& E)
{
	const float U = OceanPixelUI::Unit(Scale);
	const float Knob = 11.f * U;
	const float W = float(Geo.GetLocalSize().X);
	const float X = float(Geo.AbsoluteToLocal(E.GetScreenSpacePosition()).X);
	const float V = FMath::Clamp((X - Knob * 0.5f) / FMath::Max(W - Knob, 1.f), 0.f, 1.f);
	if (OnChanged)
	{
		OnChanged(V);
	}
}

void SPixelSwatch::Construct(const FArguments& InArgs)
{
	Colour = InArgs._Colour;
	Selected = InArgs._Selected;
	OnClicked = InArgs._OnClicked;
	Scale = InArgs._Scale;
}

FVector2D SPixelSwatch::ComputeDesiredSize(float) const
{
	const float U = OceanPixelUI::Unit(Scale);
	return FVector2D(14.0 * U, 14.0 * U);
}

int32 SPixelSwatch::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Cull, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle& Style, bool bParentEnabled) const
{
	using namespace OceanPixelUI;
	NoteGeometryScale(Geo.Scale);
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	const float U = Unit(Scale);
	const float S = FMath::Min(float(Geo.GetLocalSize().X), float(Geo.GetLocalSize().Y));
	auto Box = [&](float X, float Y, float W, float H, const FLinearColor& C, int32 L)
	{
		FSlateDrawElement::MakeBox(Out, L, Geo.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X, Y))), White, ESlateDrawEffect::None, C);
	};
	const bool bOn = Selected.Get(false);
	const bool bHover = IsHovered();
	// Dark outline, a wooden (or gold, when chosen) frame two pixels wide, then the colour with a light top edge.
	Box(0.f, 0.f, S, S, Color::DarkOutline(), Layer);
	const FLinearColor Frame = bOn ? Color::Gold() : (bHover ? Color::Srgb(196, 150, 96) : Color::Srgb(132, 92, 52));
	Box(U, U, S - 2.f * U, S - 2.f * U, Frame, Layer + 1);
	if (bOn)
	{
		Box(U, U, S - 2.f * U, U, Color::Srgb(255, 236, 150), Layer + 2);
	}
	const float In = 3.f * U;
	Box(In, In, S - 2.f * In, S - 2.f * In, Color::DarkOutline(), Layer + 2);
	const FLinearColor Lin = FLinearColor::FromSRGBColor(Colour.ToFColor(false));
	Box(In + U, In + U, S - 2.f * In - 2.f * U, S - 2.f * In - 2.f * U, Lin, Layer + 3);
	Box(In + U, In + U, S - 2.f * In - 2.f * U, U, FMath::Lerp(Lin, FLinearColor::White, 0.35f), Layer + 4);
	return Layer + 4;
}

FReply SPixelSwatch::OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& E)
{
	if (E.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	if (OnClicked)
	{
		OnClicked();
	}
	return FReply::Handled();
}

FCursorReply SPixelSwatch::OnCursorQuery(const FGeometry&, const FPointerEvent&) const
{
	return FCursorReply::Cursor(EMouseCursor::Hand);
}
