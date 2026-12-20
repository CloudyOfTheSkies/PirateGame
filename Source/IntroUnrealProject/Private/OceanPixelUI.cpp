#include "OceanPixelUI.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/UserInterfaceSettings.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"

// The captain's-cabin look: every piece of art is made here in code, at the resolution it is shown (K screen pixels
// per design unit), smooth and anti-aliased, and drawn one texel to one screen pixel so it stays sharp.

namespace OceanPixelUI
{
namespace
{
	const FColor Clear(0, 0, 0, 0);

	// ------------------------------------------------------------------------------------------------
	// Images and textures
	// ------------------------------------------------------------------------------------------------

	struct FImage
	{
		int32 W = 0, H = 0;
		TArray<FColor> P;

		FImage() = default;
		FImage(int32 InW, int32 InH) : W(FMath::Max(InW, 1)), H(FMath::Max(InH, 1)) { P.Init(Clear, W * H); }
		void Set(int32 X, int32 Y, const FColor& C) { if (X >= 0 && Y >= 0 && X < W && Y < H) { P[Y * W + X] = C; } }
		FColor Get(int32 X, int32 Y) const { return (X >= 0 && Y >= 0 && X < W && Y < H) ? P[Y * W + X] : Clear; }
	};

	UTexture2D* MakeTexture(const FImage& Img, const TCHAR* Name, bool bWrap)
	{
		const FName Unique = MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), FName(Name));
		UTexture2D* T = UTexture2D::CreateTransient(Img.W, Img.H, PF_B8G8R8A8, Unique);
		if (!T)
		{
			return nullptr;
		}
		FTexture2DMipMap& Mip = T->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Img.P.GetData(), Img.P.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		T->Filter = TF_Bilinear;
		T->SRGB = true;
		T->LODGroup = TEXTUREGROUP_UI;
		T->AddressX = bWrap ? TA_Wrap : TA_Clamp;
		T->AddressY = bWrap ? TA_Wrap : TA_Clamp;
		T->UpdateResource();
		T->AddToRoot();
		return T;
	}

	/** A brush over a whole image (Box: nine-slice with these margins, as shares of the image). */
	FSlateBrush ImageBrush(UTexture2D* Tex, const FImage& Img, ESlateBrushDrawType::Type DrawAs = ESlateBrushDrawType::Image, const FMargin& Margin = FMargin(0.f),
		ESlateBrushTileType::Type Tiling = ESlateBrushTileType::NoTile)
	{
		FSlateBrush B;
		B.SetResourceObject(Tex);
		B.DrawAs = DrawAs;
		B.Margin = Margin;
		B.Tiling = Tiling;
		B.ImageSize = FVector2D(Img.W, Img.H);
		return B;
	}

	// ------------------------------------------------------------------------------------------------
	// Colour and shape helpers
	// ------------------------------------------------------------------------------------------------

	float Sat(float V) { return FMath::Clamp(V, 0.f, 1.f); }

	FColor Mix(const FColor& A, const FColor& B, float T)
	{
		T = Sat(T);
		auto L = [T](uint8 X, uint8 Y) { return uint8(FMath::RoundToInt32(FMath::Lerp(float(X), float(Y), T))); };
		return FColor(L(A.R, B.R), L(A.G, B.G), L(A.B, B.B), L(A.A, B.A));
	}

	template <int32 N>
	FColor Ramp(const FColor (&Stops)[N], float T)
	{
		const float S = Sat(T) * (N - 1);
		const int32 I = FMath::Min(FMath::FloorToInt32(S), N - 2);
		return Mix(Stops[I], Stops[I + 1], S - I);
	}

	FColor WithAlpha(FColor C, float A)
	{
		C.A = uint8(FMath::RoundToInt32(Sat(A) * float(C.A)));
		return C;
	}

	/** Top over Bottom (straight alpha). */
	FColor Over(const FColor& Top, const FColor& Bottom)
	{
		const float Ta = Top.A / 255.f, Ba = Bottom.A / 255.f;
		const float Oa = Ta + Ba * (1.f - Ta);
		if (Oa <= 0.f)
		{
			return Clear;
		}
		auto Ch = [&](uint8 T, uint8 B) { return uint8(FMath::Clamp(FMath::RoundToInt32((T * Ta + B * Ba * (1.f - Ta)) / Oa), 0, 255)); };
		return FColor(Ch(Top.R, Bottom.R), Ch(Top.G, Bottom.G), Ch(Top.B, Bottom.B), uint8(FMath::RoundToInt32(Oa * 255.f)));
	}

	FColor Shade(const FColor& C, float F)
	{
		auto S = [F](uint8 V) { return uint8(FMath::Clamp(FMath::RoundToInt32(V * F), 0, 255)); };
		return FColor(S(C.R), S(C.G), S(C.B), C.A);
	}

	/** How much of a pixel a shape covers, from its signed distance in pixels (negative inside). */
	float Cover(float DistPx) { return Sat(0.5f - DistPx); }

	uint32 Hash(int32 X, int32 Y, int32 S)
	{
		uint32 H = uint32(X) * 374761393u + uint32(Y) * 668265263u + uint32(S) * 2246822519u;
		H = (H ^ (H >> 13)) * 1274126177u;
		return H ^ (H >> 16);
	}

	float Rand01(int32 X, int32 Y, int32 S) { return float(Hash(X, Y, S) & 0xFFFFFFu) / float(0xFFFFFF); }

	/** Smooth value noise on a lattice that repeats every PeriodX x PeriodY cells (so the image tiles). */
	float Noise(float X, float Y, int32 PeriodX, int32 PeriodY, int32 Seed)
	{
		const int32 X0 = FMath::FloorToInt32(X), Y0 = FMath::FloorToInt32(Y);
		const float Fx = X - X0, Fy = Y - Y0;
		const float Ux = Fx * Fx * (3.f - 2.f * Fx), Uy = Fy * Fy * (3.f - 2.f * Fy);
		auto L = [&](int32 I, int32 J) { return Rand01(((I % PeriodX) + PeriodX) % PeriodX, ((J % PeriodY) + PeriodY) % PeriodY, Seed); };
		return FMath::Lerp(FMath::Lerp(L(X0, Y0), L(X0 + 1, Y0), Ux), FMath::Lerp(L(X0, Y0 + 1), L(X0 + 1, Y0 + 1), Ux), Uy);
	}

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

	/** How lit a rounded shape is at P (0..1): a dome near its edge, flat inside, lit from the top left. */
	float Lit(TFunctionRef<float(const FVector2f&)> Sd, const FVector2f& P, float Px, float Bevel, bool bFromBelow = false)
	{
		const float H = Px * 0.5f;
		const FVector2f G(Sd(P + FVector2f(H, 0.f)) - Sd(P - FVector2f(H, 0.f)), Sd(P + FVector2f(0.f, H)) - Sd(P - FVector2f(0.f, H)));
		const FVector2f N2 = G.GetSafeNormal();
		const float In = Sat(-Sd(P) / FMath::Max(Bevel, 0.001f));
		const FVector N = FVector(N2.X * (1.f - In), N2.Y * (1.f - In), 0.3f + In).GetSafeNormal();
		FVector L = FVector(-0.5f, -0.7f, 0.55f).GetSafeNormal();
		if (bFromBelow)
		{
			L.X = -L.X;
			L.Y = -L.Y;
		}
		return Sat(float(FVector::DotProduct(N, L)));
	}

	// The metals and the wood.
	const FColor BrassStops[] = { FColor(62, 36, 10), FColor(138, 92, 30), FColor(198, 150, 62), FColor(240, 200, 112), FColor(255, 242, 196) };
	const FColor BrassOutline(40, 22, 6);
	const FColor WoodStops[] = { FColor(22, 12, 5), FColor(48, 28, 13), FColor(78, 48, 25), FColor(110, 72, 39), FColor(138, 94, 52) };
	const FColor RopeStops[] = { FColor(44, 28, 12), FColor(100, 72, 38), FColor(160, 124, 76), FColor(210, 180, 126), FColor(236, 214, 168) };

	// ------------------------------------------------------------------------------------------------
	// The art
	// ------------------------------------------------------------------------------------------------

	constexpr int32 WoodBoardPx = 72;

	/** Dark varnished planks, four boards to the tile, with butt joints and nails; it tiles both ways. */
	FImage WoodImage()
	{
		constexpr int32 W = 1024, Boards = 4, BH = WoodBoardPx, H = BH * Boards;
		FImage Img(W, H);
		for (int32 B = 0; B < Boards; ++B)
		{
			const float Tone = (Rand01(B, 7, 11) - 0.5f) * 0.14f;
			const int32 Seam = FMath::FloorToInt32(Rand01(B, 3, 12) * W);
			const float Ph1 = Rand01(B, 1, 13), Ph2 = Rand01(B, 2, 14);
			for (int32 Y = 0; Y < BH; ++Y)
			{
				const int32 Iy = B * BH + Y;
				const float V = (Y + 0.5f) / BH;
				for (int32 X = 0; X < W; ++X)
				{
					const float U = (X + 0.5f) / W;
					// The grain: long wavy lines along the board.
					const float Warp = 0.07f * FMath::Sin(2.f * PI * (U + Ph1)) + 0.03f * FMath::Sin(2.f * PI * (3.f * U + Ph2))
						+ 0.06f * (Noise(X / 32.f, Iy / 18.f, W / 32, H / 18, 21 + B) - 0.5f);
					const float G = (V + Warp) * 6.f + B * 0.37f;
					float Ring = 0.5f + 0.5f * FMath::Sin(2.f * PI * G);
					Ring = Ring * Ring * Ring;
					const float Fine = Noise(X / 16.f, Iy / 2.f, W / 16, H / 2, 31);
					float T = 0.5f + Tone + 0.22f * (Fine - 0.5f) - 0.2f * Ring + 0.12f * (Noise(X / 64.f, Iy / 36.f, W / 64, H / 36, 41) - 0.5f);
					// Varnish: a sheen along the middle of each board.
					T += 0.07f * (1.f - FMath::Abs(V - 0.42f) * 2.f);
					// The board's edges: a dark gap, a lit top edge, a shaded bottom one.
					const float Yp = Y + 0.5f;
					if (Yp < 2.f)
					{
						T = 0.03f;
					}
					else if (Yp < 3.5f)
					{
						T += 0.22f;
					}
					else if (Yp > BH - 3.f)
					{
						T -= 0.16f;
					}
					// The butt joint.
					const int32 Dx = FMath::Abs(((X - Seam) % W + W + W / 2) % W - W / 2);
					if (Dx == 0)
					{
						T = 0.04f;
					}
					else if (Dx == 1)
					{
						T -= 0.18f;
					}
					FColor C = Ramp(WoodStops, T);
					// Two iron nails each side of the joint.
					for (const float Ny : { BH * 0.27f, BH * 0.73f })
					{
						for (const int32 Side : { -6, 6 })
						{
							const float Nx = float(((Seam + Side) % W + W) % W) + 0.5f;
							float Ddx = FMath::Abs((X + 0.5f) - Nx);
							Ddx = FMath::Min(Ddx, W - Ddx);
							const float D = FVector2f(Ddx, Yp - Ny).Size() - 2.3f;
							if (D < 1.f)
							{
								const float Hl = Sat(1.f - FVector2f((X + 0.5f) - Nx + 0.8f, Yp - Ny + 0.8f).Size() / 2.2f);
								C = Over(WithAlpha(Mix(FColor(26, 24, 26), FColor(150, 140, 128), Hl), Cover(D)), C);
							}
						}
					}
					C.A = 255;
					Img.Set(X, Iy, C);
				}
			}
		}
		return Img;
	}

	/** A twisted rope, K pixels per design unit, 5 units thick, running left to right; it tiles along its length. */
	FImage RopeImage(int32 K, bool bVertical)
	{
		const int32 Th = 5 * K;
		const int32 Across = Th + 2;
		const int32 Period = FMath::Max(5, 4 * K);
		const int32 Along = Period * 8;
		FImage Img(bVertical ? Across : Along, bVertical ? Along : Across);
		const float R = Th * 0.5f, Mid = Across * 0.5f;
		for (int32 A = 0; A < Across; ++A)
		{
			const float Ny = (A + 0.5f - Mid) / R; // -1 at the top (left) edge, 1 at the bottom (right)
			const float EdgePx = (1.f - FMath::Abs(Ny)) * R;
			const float Alpha = Sat(EdgePx + 0.5f);
			if (Alpha <= 0.f)
			{
				continue;
			}
			const float Z = FMath::Sqrt(FMath::Max(0.f, 1.f - Ny * Ny));
			for (int32 L = 0; L < Along; ++L)
			{
				const float S = (L + 0.5f + (A + 0.5f - Mid) * 1.1f) / Period;
				const float F = S - FMath::FloorToFloat(S);
				const float Bump = FMath::Sin(PI * F);
				float V = (0.12f + 0.88f * Bump) * (0.35f + 0.65f * Z) + 0.25f * (-Ny) * Z;
				V += 0.07f * (Rand01(L, A, 5) - 0.5f);
				FColor C = Ramp(RopeStops, V);
				C.A = uint8(FMath::RoundToInt32(Alpha * 255.f));
				Img.Set(bVertical ? A : L, bVertical ? L : A, C);
			}
		}
		return Img;
	}

	/** Shades a brass shape (Sd in design units) at the pixel X, Y of an image drawn K pixels per unit. */
	FColor Brass(TFunctionRef<float(const FVector2f&)> Sd, int32 X, int32 Y, int32 K, float Bevel, float Bright, bool bFromBelow, float Outline)
	{
		const float Px = 1.f / K;
		const FVector2f P((X + 0.5f) * Px, (Y + 0.5f) * Px);
		const float D = Sd(P);
		FColor Acc = Clear;
		if (Outline > 0.f)
		{
			Acc = WithAlpha(BrassOutline, Cover((D - Outline) / Px));
		}
		const float A = Cover(D / Px);
		if (A > 0.f)
		{
			const float L = Lit(Sd, P, Px, Bevel, bFromBelow);
			const float Brushed = 0.05f * (Noise(X / float(4 * K), Y * 0.7f, 1 << 20, 1 << 20, 77) - 0.5f);
			Acc = Over(WithAlpha(Ramp(BrassStops, (0.15f + 0.8f * L + Brushed) * Bright), A), Acc);
		}
		return Acc;
	}

	/** A brass bracket over a frame's corner (Corner: 0 top left, 1 top right, 2 bottom left, 3 bottom right), 10 units. */
	FImage BracketImage(int32 K, int32 Corner)
	{
		constexpr float S = 10.f;
		FImage Img(FMath::RoundToInt32(S * K), FMath::RoundToInt32(S * K));
		auto Sd = [Corner](const FVector2f& Q)
		{
			const FVector2f P((Corner & 1) ? S - Q.X : Q.X, (Corner & 2) ? S - Q.Y : Q.Y);
			const float Arm = FMath::Min(SdRoundBox(P, FVector2f(5.f, 2.f), FVector2f(4.5f, 1.55f), 1.2f), SdRoundBox(P, FVector2f(2.f, 5.f), FVector2f(1.55f, 4.5f), 1.2f));
			return SmoothMin(Arm, SdCircle(P, FVector2f(2.4f, 2.4f), 2.1f), 0.8f);
		};
		auto Rivets = [Corner](const FVector2f& Q)
		{
			const FVector2f P((Corner & 1) ? S - Q.X : Q.X, (Corner & 2) ? S - Q.Y : Q.Y);
			return FMath::Min3(SdCircle(P, FVector2f(2.4f, 2.4f), 0.75f), SdCircle(P, FVector2f(7.8f, 2.f), 0.6f), SdCircle(P, FVector2f(2.f, 7.8f), 0.6f));
		};
		for (int32 Y = 0; Y < Img.H; ++Y)
		{
			for (int32 X = 0; X < Img.W; ++X)
			{
				FColor C = Brass(Sd, X, Y, K, 0.7f, 1.f, false, 0.3f);
				const FColor R = Brass(Rivets, X, Y, K, 0.6f, 1.08f, false, 0.18f);
				Img.Set(X, Y, Over(R, C));
			}
		}
		return Img;
	}

	/** A brass plaque (a button), 40 x 16 units, for nine-slicing (margins 4 units). State: 0 plain, 1 hover, 2 pressed. */
	FImage PlaqueImage(int32 K, int32 State)
	{
		constexpr float W = 40.f, H = 16.f;
		FImage Img(FMath::RoundToInt32(W * K), FMath::RoundToInt32(H * K));
		const float Px = 1.f / K;
		const float Bright = State == 1 ? 1.13f : (State == 2 ? 0.84f : 1.f);
		auto Sd = [](const FVector2f& P) { return SdRoundBox(P, FVector2f(W * 0.5f, H * 0.5f), FVector2f(W * 0.5f - 0.3f, H * 0.5f - 0.3f), 2.6f); };
		for (int32 Y = 0; Y < Img.H; ++Y)
		{
			for (int32 X = 0; X < Img.W; ++X)
			{
				const FVector2f P((X + 0.5f) * Px, (Y + 0.5f) * Px);
				const float D = Sd(P);
				FColor C = WithAlpha(BrassOutline, Cover((D - 0.3f) / Px));
				const float A = Cover(D / Px);
				if (A > 0.f)
				{
					FColor Face;
					if (-D < 1.3f)
					{
						// The bevelled rim.
						Face = Ramp(BrassStops, (0.12f + 0.84f * Lit(Sd, P, Px, 1.3f, State == 2)) * Bright);
					}
					else
					{
						// The face: lighter at the top, brushed across.
						const float Brushed = 0.06f * (Noise(X / float(6 * K), Y * 0.8f, 1 << 20, 1 << 20, 91) - 0.5f);
						const float T = FMath::Lerp(0.74f, 0.5f, P.Y / H) + Brushed + (State == 2 ? -0.08f : 0.f);
						Face = Ramp(BrassStops, T * Bright);
					}
					// An engraved line round the face.
					const float G = D + 2.3f;
					if (FMath::Abs(G) < 0.22f)
					{
						Face = Mix(Face, Shade(Face, 0.55f), Cover((FMath::Abs(G) - 0.12f) / Px));
					}
					else if (G < -0.22f && G > -0.6f)
					{
						Face = Mix(Face, Shade(Face, 1.18f), 0.7f);
					}
					C = Over(WithAlpha(Face, A), C);
				}
				Img.Set(X, Y, C);
			}
		}
		return Img;
	}

	/** A brass screw head, 2.4 units across. */
	FImage ScrewImage(int32 K)
	{
		constexpr float S = 2.4f;
		const int32 N = FMath::Max(3, FMath::RoundToInt32(S * K));
		FImage Img(N, N);
		const float Px = S / N;
		auto Sd = [](const FVector2f& P) { return SdCircle(P, FVector2f(S * 0.5f, S * 0.5f), S * 0.5f - 0.15f); };
		for (int32 Y = 0; Y < N; ++Y)
		{
			for (int32 X = 0; X < N; ++X)
			{
				const FVector2f P((X + 0.5f) * Px, (Y + 0.5f) * Px);
				const float D = Sd(P);
				FColor C = WithAlpha(BrassOutline, Cover((D - 0.12f) / Px));
				const float A = Cover(D / Px);
				if (A > 0.f)
				{
					FColor Face = Ramp(BrassStops, 0.15f + 0.85f * Lit(Sd, P, Px, 1.2f));
					// The slot, at a slant.
					const float Slot = FMath::Abs((P.X - S * 0.5f) * 0.6f - (P.Y - S * 0.5f) * 0.8f) - 0.13f;
					Face = Mix(Face, FColor(48, 28, 8), Cover(Slot / Px) * Sat(-D / 0.25f));
					C = Over(WithAlpha(Face, A), C);
				}
				Img.Set(X, Y, C);
			}
		}
		return Img;
	}

	/** A thin brass rim round a dark board (nine-slice, 12 units, margins 4): Log and Scroll frames. */
	FImage RimImage(int32 K)
	{
		constexpr float S = 12.f;
		const int32 N = FMath::RoundToInt32(S * K);
		FImage Img(N, N);
		auto Sd = [](const FVector2f& P)
		{
			const float Outer = SdRoundBox(P, FVector2f(S * 0.5f, S * 0.5f), FVector2f(S * 0.5f - 0.25f, S * 0.5f - 0.25f), 2.6f);
			return FMath::Max(Outer, -(Outer + 1.25f));
		};
		for (int32 Y = 0; Y < N; ++Y)
		{
			for (int32 X = 0; X < N; ++X)
			{
				Img.Set(X, Y, Brass(Sd, X, Y, K, 0.6f, 1.f, false, 0.25f));
			}
		}
		return Img;
	}

	/** A soft blob (white: tinted black it is a drop shadow, tinted gold a glow; nine-slice, margins half the image). */
	FImage ShadowImage()
	{
		constexpr int32 N = 64;
		FImage Img(N, N);
		for (int32 Y = 0; Y < N; ++Y)
		{
			for (int32 X = 0; X < N; ++X)
			{
				const float D = SdRoundBox(FVector2f(X + 0.5f, Y + 0.5f), FVector2f(32.f, 32.f), FVector2f(18.f, 18.f), 6.f);
				const float A = Sat(1.f - (D + 6.f) / 20.f);
				Img.Set(X, Y, FColor(255, 255, 255, uint8(FMath::RoundToInt32(A * A * 255.f))));
			}
		}
		return Img;
	}

	/** Darkness creeping in from the edges of a board (nine-slice, margins 0.45 of the image). */
	FImage InnerShadowImage()
	{
		constexpr int32 N = 64;
		FImage Img(N, N);
		for (int32 Y = 0; Y < N; ++Y)
		{
			for (int32 X = 0; X < N; ++X)
			{
				const float Edge = FMath::Min(FMath::Min(X + 0.5f, N - X - 0.5f), FMath::Min(Y + 0.5f, N - Y - 0.5f));
				const float A = FMath::Square(1.f - Sat(Edge / 26.f));
				Img.Set(X, Y, FColor(0, 0, 0, uint8(FMath::RoundToInt32(A * 255.f))));
			}
		}
		return Img;
	}

	/** A white pill (nine-slice, margins half the image): grooves, fills, swatches and the scroll bar. */
	FImage PillImage()
	{
		constexpr int32 N = 32;
		FImage Img(N, N);
		for (int32 Y = 0; Y < N; ++Y)
		{
			for (int32 X = 0; X < N; ++X)
			{
				const float D = SdCircle(FVector2f(X + 0.5f, Y + 0.5f), FVector2f(16.f, 16.f), 15.5f);
				Img.Set(X, Y, FColor(255, 255, 255, uint8(FMath::RoundToInt32(Cover(D) * 255.f))));
			}
		}
		return Img;
	}

	/** A brass rod standing on end (the scroll bar's thumb), lit as a cylinder. */
	FImage RodImage(bool bHover)
	{
		constexpr int32 W = 16, H = 48;
		FImage Img(W, H);
		auto Sd = [](const FVector2f& P) { return SdRoundBox(P, FVector2f(W * 0.5f, H * 0.5f), FVector2f(W * 0.5f - 1.f, H * 0.5f - 1.f), W * 0.5f - 1.f); };
		for (int32 Y = 0; Y < H; ++Y)
		{
			for (int32 X = 0; X < W; ++X)
			{
				Img.Set(X, Y, Brass(Sd, X, Y, 1, 5.f, bHover ? 1.14f : 1.f, false, 1.f));
			}
		}
		return Img;
	}

	// ------------------------------------------------------------------------------------------------
	// Icons, from distance fields
	// ------------------------------------------------------------------------------------------------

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

	float SdTeeth(const FVector2f& P)
	{
		// The gaps between the teeth and the line between the rows.
		float D = FMath::Abs(P.Y - 11.3f) - 0.12f;
		for (int32 k = -2; k <= 2; ++k)
		{
			D = FMath::Min(D, FMath::Abs(P.X - (8.5f + k * 1.15f)) - 0.12f);
		}
		return FMath::Max(D, SdRoundBox(P, FVector2f(8.5f, 11.3f), FVector2f(2.3f, 0.8f), 0.1f));
	}

	float SdAnchor(const FVector2f& P)
	{
		float D = FMath::Abs(SdCircle(P, FVector2f(6.5f, 2.2f), 1.45f)) - 0.55f;
		D = FMath::Min(D, SdRoundBox(P, FVector2f(6.5f, 5.f), FVector2f(3.9f, 0.55f), 0.4f));
		D = FMath::Min(D, SdCircle(P, FVector2f(2.5f, 5.f), 0.8f));
		D = FMath::Min(D, SdCircle(P, FVector2f(10.5f, 5.f), 0.8f));
		D = FMath::Min(D, SdCapsule(P, FVector2f(6.5f, 3.4f), FVector2f(6.5f, 13.2f), 0.72f));
		const float Arc = FMath::Abs(SdCircle(P, FVector2f(6.5f, 8.4f), 4.7f)) - 0.68f;
		D = FMath::Min(D, FMath::Max(Arc, 9.f - P.Y));
		D = FMath::Min(D, SdTriangle(P, FVector2f(0.5f, 7.f), FVector2f(3.4f, 9.6f), FVector2f(0.9f, 10.6f)));
		D = FMath::Min(D, SdTriangle(P, FVector2f(12.5f, 7.f), FVector2f(12.1f, 10.6f), FVector2f(9.6f, 9.6f)));
		return FMath::Min(D, SdCircle(P, FVector2f(6.5f, 13.3f), 0.95f));
	}

	float SdCross(const FVector2f& P)
	{
		const float Rough = 0.1f * FMath::Sin(P.X * 5.3f + P.Y * 3.1f) + 0.07f * FMath::Sin(P.Y * 7.7f - P.X * 2.3f);
		return FMath::Min(SdCapsule(P, FVector2f(1.8f, 1.8f), FVector2f(9.2f, 9.2f), 1.12f), SdCapsule(P, FVector2f(9.2f, 1.8f), FVector2f(1.8f, 9.2f), 1.12f)) + Rough;
	}

	float SdCoin(const FVector2f& P) { return SdCircle(P, FVector2f(5.5f, 5.5f), 4.9f); }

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

	float SdMoon(const FVector2f& P) { return FMath::Max(SdCircle(P, FVector2f(5.3f, 5.7f), 4.6f), -SdCircle(P, FVector2f(7.5f, 4.2f), 3.9f)); }

	float SdCloud(const FVector2f& P)
	{
		float D = SmoothMin(SdCircle(P, FVector2f(4.6f, 6.6f), 2.9f), SdCircle(P, FVector2f(8.2f, 4.9f), 3.9f), 1.2f);
		D = SmoothMin(D, SdCircle(P, FVector2f(11.4f, 6.9f), 2.7f), 1.2f);
		return SmoothMin(D, SdRoundBox(P, FVector2f(7.8f, 8.2f), FVector2f(6.3f, 1.6f), 1.5f), 0.8f);
	}

	float SdPalmTrunk(const FVector2f& P)
	{
		return FMath::Min(SdCapsule(P, FVector2f(6.2f, 13.f), FVector2f(7.6f, 8.4f), 0.75f), SdCapsule(P, FVector2f(7.6f, 8.4f), FVector2f(7.3f, 4.6f), 0.65f));
	}

	float SdPalmLeaves(const FVector2f& P)
	{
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

	float SdMound(const FVector2f& P) { return FMath::Max(SdEllipse(P, FVector2f(7.f, 15.4f), 6.4f, 2.6f), P.Y - 14.4f); }

	const FColor IconOutline(30, 16, 6);
	const FColor BoneStops[] = { FColor(104, 88, 66), FColor(176, 160, 132), FColor(228, 216, 188), FColor(252, 246, 228) };
	const FColor GoldStops[] = { FColor(112, 66, 10), FColor(186, 126, 26), FColor(236, 186, 56), FColor(255, 226, 120), FColor(255, 248, 214) };
	const FColor RedStops[] = { FColor(96, 16, 10), FColor(160, 34, 22), FColor(216, 66, 40), FColor(246, 126, 92) };
	const FColor CloudStops[] = { FColor(122, 134, 152), FColor(188, 198, 214), FColor(234, 240, 248), FColor(255, 255, 255) };
	const FColor LeafStops[] = { FColor(18, 58, 22), FColor(44, 104, 40), FColor(86, 158, 62), FColor(146, 204, 94) };
	const FColor TrunkStops[] = { FColor(58, 34, 14), FColor(104, 68, 34), FColor(152, 106, 60) };
	const FColor SandStops[] = { FColor(150, 120, 70), FColor(206, 178, 120), FColor(240, 220, 170) };

	FImage IconImage(EIcon Icon, int32 K)
	{
		const FIntPoint Base = BaseIconSize(Icon);
		FImage Img(Base.X * K, Base.Y * K);
		const float Px = 1.f / K;
		const float Ot = FMath::Max(0.38f, 1.1f * Px); // the outline
		for (int32 Y = 0; Y < Img.H; ++Y)
		{
			for (int32 X = 0; X < Img.W; ++X)
			{
				const FVector2f P((X + 0.5f) * Px, (Y + 0.5f) * Px);
				FColor Acc = Clear;
				// A shape over what is there: its outline, then its shaded body.
				auto Put = [&](TFunctionRef<float(const FVector2f&)> Sd, TFunctionRef<FColor(float)> Paint, float Depth)
				{
					const float D = Sd(P);
					if (D - Ot > Px)
					{
						return;
					}
					Acc = Over(WithAlpha(IconOutline, Cover((D - Ot) / Px)), Acc);
					const float A = Cover(D / Px);
					if (A > 0.f)
					{
						Acc = Over(WithAlpha(Paint(0.1f + 0.9f * Lit(Sd, P, Px, Depth)), A), Acc);
					}
				};
				auto Flat = [&](float D, const FColor& C)
				{
					Acc = Over(WithAlpha(C, Cover(D / Px) * (C.A / 255.f)), Acc);
				};
				switch (Icon)
				{
				case EIcon::Skull:
					Put([](const FVector2f& Q) { return SdBones(Q); }, [](float L) { return Ramp(BoneStops, L); }, 0.8f);
					Put([](const FVector2f& Q) { return SdSkull(Q); }, [](float L) { return Ramp(BoneStops, L); }, 2.2f);
					Flat(SdSkullHoles(P), FColor(34, 18, 8));
					Flat(SdTeeth(P), FColor(60, 40, 22));
					break;
				case EIcon::Anchor:
					Put([](const FVector2f& Q) { return SdAnchor(Q); }, [](float L) { return Ramp(GoldStops, L); }, 0.8f);
					break;
				case EIcon::XMark:
					Put([](const FVector2f& Q) { return SdCross(Q); }, [](float L) { return Ramp(RedStops, L); }, 1.1f);
					break;
				case EIcon::Sun:
					Put([](const FVector2f& Q) { return SdSun(Q); }, [](float L) { return Ramp(GoldStops, L); }, 1.6f);
					break;
				case EIcon::Moon:
					Put([](const FVector2f& Q) { return SdMoon(Q); }, [](float L) { return Ramp(BoneStops, L); }, 1.2f);
					break;
				case EIcon::Cloud:
					Put([](const FVector2f& Q) { return SdCloud(Q); }, [](float L) { return Ramp(CloudStops, L); }, 2.2f);
					break;
				case EIcon::Palm:
					Put([](const FVector2f& Q) { return SdMound(Q); }, [](float L) { return Ramp(SandStops, L); }, 1.4f);
					Put([](const FVector2f& Q) { return SdPalmTrunk(Q); }, [&P](float L) { return FMath::Frac(P.Y * 0.9f) < 0.22f ? TrunkStops[0] : Ramp(TrunkStops, L); }, 0.6f);
					Put([](const FVector2f& Q) { return SdPalmLeaves(Q); }, [](float L) { return Ramp(LeafStops, L); }, 0.7f);
					break;
				default:
				{
					Put([](const FVector2f& Q) { return SdCoin(Q); }, [](float L) { return Ramp(GoldStops, L); }, 4.f);
					const float D = SdCoin(P);
					// The groove inside the rim, and a cross struck in the middle (a piece of eight).
					Flat(FMath::Max(FMath::Abs(D + 0.95f) - 0.13f, D), FColor(150, 96, 18, 200));
					const float Cross = FMath::Min(SdRoundBox(P, FVector2f(5.5f, 5.5f), FVector2f(0.45f, 2.4f), 0.15f), SdRoundBox(P, FVector2f(5.5f, 5.5f), FVector2f(2.4f, 0.45f), 0.15f));
					Flat(Cross, FColor(176, 114, 22));
					Flat(FMath::Max(Cross, -SdRoundBox(P - FVector2f(0.25f, 0.25f), FVector2f(5.5f, 5.5f), FVector2f(2.4f, 2.4f), 0.f)), FColor(255, 236, 150, 160));
					// A glint.
					const FVector2f G = P - FVector2f(3.1f, 3.f);
					Flat(FMath::Min(FMath::Abs(G.X) * 3.f + FMath::Abs(G.Y), FMath::Abs(G.Y) * 3.f + FMath::Abs(G.X)) - 1.1f, FColor(255, 255, 240, 230));
					break;
				}
				}
				Img.Set(X, Y, Acc);
			}
		}
		return Img;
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
		FSlateBrush Wood;
		FSlateBrush Shadow;
		FSlateBrush InnerShadow;
		FSlateBrush Pill;
		FSlateBrush Rod, RodHover;
		TMap<int32, FSlateBrush> Ropes;      // K * 2 + vertical
		TMap<int32, FSlateBrush> Brackets;   // K * 4 + corner
		TMap<int32, FSlateBrush> Plaques;    // K * 4 + state
		TMap<int32, FSlateBrush> Screws;     // K
		TMap<int32, FSlateBrush> Rims;       // K
		TMap<int32, FSlateBrush> Icons;      // icon * 1000 + K
	};

	FShared& Shared()
	{
		// (Never deleted: the textures are rooted and the engine is gone by the time statics are.)
		static FShared* S = nullptr;
		if (!S)
		{
			S = new FShared();
			{
				const FImage Img = WoodImage();
				S->Wood = ImageBrush(MakeTexture(Img, TEXT("OceanUIWood"), true), Img, ESlateBrushDrawType::Image, FMargin(0.f), ESlateBrushTileType::Both);
			}
			{
				const FImage Img = ShadowImage();
				S->Shadow = ImageBrush(MakeTexture(Img, TEXT("OceanUIShadow"), false), Img, ESlateBrushDrawType::Box, FMargin(0.5f));
			}
			{
				const FImage Img = InnerShadowImage();
				S->InnerShadow = ImageBrush(MakeTexture(Img, TEXT("OceanUIInnerShadow"), false), Img, ESlateBrushDrawType::Box, FMargin(0.45f));
			}
			{
				const FImage Img = PillImage();
				S->Pill = ImageBrush(MakeTexture(Img, TEXT("OceanUIPill"), false), Img, ESlateBrushDrawType::Box, FMargin(0.5f));
			}
			for (const bool bHover : { false, true })
			{
				const FImage Img = RodImage(bHover);
				(bHover ? S->RodHover : S->Rod) = ImageBrush(MakeTexture(Img, TEXT("OceanUIRod"), false), Img, ESlateBrushDrawType::Box, FMargin(0.f, 0.34f, 0.f, 0.34f));
			}
		}
		return *S;
	}

	const FSlateBrush& GetRope(int32 K, bool bVertical)
	{
		FShared& S = Shared();
		const int32 Key = K * 2 + (bVertical ? 1 : 0);
		if (const FSlateBrush* Found = S.Ropes.Find(Key))
		{
			return *Found;
		}
		const FImage Img = RopeImage(K, bVertical);
		return S.Ropes.Add(Key, ImageBrush(MakeTexture(Img, TEXT("OceanUIRope"), true), Img, ESlateBrushDrawType::Image, FMargin(0.f),
			bVertical ? ESlateBrushTileType::Vertical : ESlateBrushTileType::Horizontal));
	}

	const FSlateBrush& GetBracket(int32 K, int32 Corner)
	{
		FShared& S = Shared();
		const int32 Key = K * 4 + Corner;
		if (const FSlateBrush* Found = S.Brackets.Find(Key))
		{
			return *Found;
		}
		const FImage Img = BracketImage(K, Corner);
		return S.Brackets.Add(Key, ImageBrush(MakeTexture(Img, TEXT("OceanUIBracket"), false), Img));
	}

	const FSlateBrush& GetPlaque(int32 K, int32 State)
	{
		FShared& S = Shared();
		const int32 Key = K * 4 + State;
		if (const FSlateBrush* Found = S.Plaques.Find(Key))
		{
			return *Found;
		}
		const FImage Img = PlaqueImage(K, State);
		return S.Plaques.Add(Key, ImageBrush(MakeTexture(Img, TEXT("OceanUIPlaque"), false), Img, ESlateBrushDrawType::Box, FMargin(4.f / 40.f, 4.f / 16.f)));
	}

	const FSlateBrush& GetScrew(int32 K)
	{
		FShared& S = Shared();
		if (const FSlateBrush* Found = S.Screws.Find(K))
		{
			return *Found;
		}
		const FImage Img = ScrewImage(K);
		return S.Screws.Add(K, ImageBrush(MakeTexture(Img, TEXT("OceanUIScrew"), false), Img));
	}

	const FSlateBrush& GetRim(int32 K)
	{
		FShared& S = Shared();
		if (const FSlateBrush* Found = S.Rims.Find(K))
		{
			return *Found;
		}
		const FImage Img = RimImage(K);
		return S.Rims.Add(K, ImageBrush(MakeTexture(Img, TEXT("OceanUIRim"), false), Img, ESlateBrushDrawType::Box, FMargin(4.f / 12.f)));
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
		return S.Icons.Add(Key, ImageBrush(MakeTexture(Img, TEXT("OceanUIIcon"), false), Img));
	}

	/** Local offset that puts the widget's top left corner on a whole screen pixel. */
	FVector2f SnapOffset(const FGeometry& G)
	{
		const FVector2f Abs = G.GetAbsolutePosition();
		const FVector2f Frac(Abs.X - FMath::RoundToFloat(Abs.X), Abs.Y - FMath::RoundToFloat(Abs.Y));
		return -Frac / FMath::Max(G.Scale, 0.01f);
	}

	/**
	 * Draws Brush over the rectangle (X, Y, W, H) of the widget, F local units per texel. (Slate lays a brush out in its
	 * own local units, so the element is drawn in a space scaled by F: tiles and nine-slice margins come out in texels.)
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

	// ------------------------------------------------------------------------------------------------
	// Fonts
	// ------------------------------------------------------------------------------------------------

	struct FFonts
	{
		FSlateFontInfo Serif, SerifBold, Mono;
	};

	const FFonts& Fonts()
	{
		static FFonts* F = nullptr;
		if (!F)
		{
			F = new FFonts();
			const FString Windows = FPaths::Combine(FPlatformMisc::GetEnvironmentVariable(TEXT("WINDIR")), TEXT("Fonts"));
			const FString EngineFonts = FPaths::EngineContentDir() / TEXT("Slate/Fonts");
			auto Pick = [&](std::initializer_list<const TCHAR*> Names, const TCHAR* Fallback)
			{
				for (const TCHAR* N : Names)
				{
					const FString Path = Windows / N;
					if (!Windows.IsEmpty() && FPaths::FileExists(Path))
					{
						return Path;
					}
				}
				return EngineFonts / Fallback;
			};
			auto Make = [](const FString& Path)
			{
				return FSlateFontInfo(MakeShared<FStandaloneCompositeFont>(NAME_None, Path, EFontHinting::Default, EFontLoadingPolicy::LazyLoad), 10.f);
			};
			F->Serif = Make(Pick({ TEXT("pala.ttf"), TEXT("georgia.ttf"), TEXT("constan.ttf") }, TEXT("Roboto-Regular.ttf")));
			F->SerifBold = Make(Pick({ TEXT("palab.ttf"), TEXT("georgiab.ttf"), TEXT("constanb.ttf") }, TEXT("Roboto-Bold.ttf")));
			F->Mono = Make(EngineFonts / TEXT("DroidSansMono.ttf"));
		}
		return *F;
	}

	TSharedPtr<FSlateFontMeasure> Measurer()
	{
		if (!FSlateApplication::IsInitialized())
		{
			return nullptr;
		}
		return FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	}
} // namespace

// ----------------------------------------------------------------------------------------------------
// The public helpers
// ----------------------------------------------------------------------------------------------------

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

float FontSize(float Scale)
{
	return 5.6f * Scale;
}

FSlateFontInfo Font(float Scale, bool bBold, bool bMono)
{
	const FFonts& F = Fonts();
	FSlateFontInfo Info = bMono ? F.Mono : (bBold ? F.SerifBold : F.Serif);
	Info.Size = FMath::Max(4.f, FontSize(Scale) * (bMono ? 0.86f : 1.f));
	return Info;
}

FMargin FrameBorder(EFrame Frame)
{
	switch (Frame)
	{
	case EFrame::Panel: return FMargin(8.f);
	case EFrame::Log: return FMargin(5.f);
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
	FShared& S = Shared();
	const int32 K = Res(Scale);
	const float F = FinePx();
	const float U = Unit(Scale);
	const FVector2f Size = FVector2f(Geometry.GetLocalSize());
	const FVector2f O = SnapOffset(Geometry);
	const float Alpha = FillTint.A;
	const float WoodTexel = F * Res(1.f);
	auto Shadow = [&](float Grow, float Dy, float A)
	{
		// (The blob's soft edge is half its image: drawn so it fades over Grow * 2.)
		const float E = FMath::Max(Grow, 1.f);
		FSlateBrush B = S.Shadow;
		B.ImageSize = FVector2D(E * 2.f, E * 2.f);
		FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(Size + FVector2f(E * 2.f, E * 2.f), FSlateLayoutTransform(FVector2f(-E, -E + Dy))), &B,
			ESlateDrawEffect::None, FLinearColor(0.f, 0.f, 0.f, A * Alpha));
	};
	switch (Frame)
	{
	case EFrame::Panel:
	{
		const float B = 8.f * U;
		Shadow(B * 0.9f, B * 0.35f, 0.7f);
		// Planks, then shade creeping in from the edges, then the rope, then the brackets.
		DrawArt(Out, Layer, Geometry, S.Wood, O, B * 0.3f, B * 0.3f, Size.X - B * 0.6f, Size.Y - B * 0.6f, WoodTexel, FillTint);
		{
			FSlateBrush In = S.InnerShadow;
			const float E = B * 1.6f;
			In.ImageSize = FVector2D(E / 0.45f, E / 0.45f);
			FSlateDrawElement::MakeBox(Out, Layer + 1, Geometry.ToPaintGeometry(Size - FVector2f(B, B), FSlateLayoutTransform(O + FVector2f(B * 0.5f, B * 0.5f))), &In,
				ESlateDrawEffect::None, FLinearColor(0.f, 0.f, 0.f, 0.75f * Alpha));
		}
		const FSlateBrush& RopeH = GetRope(K, false);
		const FSlateBrush& RopeV = GetRope(K, true);
		const float Across = RopeH.ImageSize.Y * F;
		const float Mid = B * 0.42f;
		const float Ends = B * 0.6f;
		const FLinearColor RopeTint(1.f, 1.f, 1.f, Alpha);
		DrawArt(Out, Layer + 2, Geometry, RopeH, O, Ends, Mid - Across * 0.5f, Size.X - Ends * 2.f, Across, F, RopeTint);
		DrawArt(Out, Layer + 2, Geometry, RopeH, O, Ends, Size.Y - Mid - Across * 0.5f, Size.X - Ends * 2.f, Across, F, RopeTint);
		DrawArt(Out, Layer + 2, Geometry, RopeV, O, Mid - Across * 0.5f, Ends, Across, Size.Y - Ends * 2.f, F, RopeTint);
		DrawArt(Out, Layer + 2, Geometry, RopeV, O, Size.X - Mid - Across * 0.5f, Ends, Across, Size.Y - Ends * 2.f, F, RopeTint);
		for (int32 c = 0; c < 4; ++c)
		{
			const FSlateBrush& Br = GetBracket(K, c);
			const float W = Br.ImageSize.X * F;
			DrawArt(Out, Layer + 3, Geometry, Br, O, (c & 1) ? Size.X - W : 0.f, (c & 2) ? Size.Y - W : 0.f, W, W, F, RopeTint);
		}
		break;
	}
	case EFrame::Log:
	case EFrame::Scroll:
	{
		const bool bScroll = Frame == EFrame::Scroll;
		Shadow(4.f * U, 1.5f * U, bScroll ? 0.6f : 0.45f);
		const FLinearColor WoodTint = bScroll ? FLinearColor(0.85f * FillTint.R, 0.82f * FillTint.G, 0.8f * FillTint.B, 0.95f * Alpha)
			: FLinearColor(0.6f * FillTint.R, 0.57f * FillTint.G, 0.55f * FillTint.B, 0.88f * Alpha);
		DrawArt(Out, Layer, Geometry, S.Wood, O, U, U, Size.X - 2.f * U, Size.Y - 2.f * U, WoodTexel, WoodTint);
		DrawArt(Out, Layer + 1, Geometry, GetRim(K), O, 0.f, 0.f, Size.X, Size.Y, F, FLinearColor(1.f, 1.f, 1.f, Alpha));
		if (bScroll && Size.Y > 7.f * U)
		{
			// A screw at each end.
			const FSlateBrush& Sc = GetScrew(K);
			const float W = Sc.ImageSize.X * F;
			for (const float X : { 3.f * U - W * 0.5f, Size.X - 3.f * U - W * 0.5f })
			{
				DrawArt(Out, Layer + 2, Geometry, Sc, O, FMath::RoundToFloat(X / F) * F, FMath::RoundToFloat((Size.Y - W) * 0.5f / F) * F, W, W, F,
					FLinearColor(1.f, 1.f, 1.f, Alpha));
			}
		}
		break;
	}
	default:
	{
		// A brass plaque: polished (and glowing) under the mouse, pressed in when clicked.
		const int32 State = Frame == EFrame::PlankHover ? 1 : (Frame == EFrame::PlankPressed ? 2 : 0);
		if (State == 1)
		{
			FSlateBrush Glow = S.Shadow;
			const float E = 5.f * U;
			Glow.ImageSize = FVector2D(E * 2.f, E * 2.f);
			FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(Size + FVector2f(E * 2.f, E * 2.f), FSlateLayoutTransform(FVector2f(-E, -E))), &Glow,
				ESlateDrawEffect::None, FLinearColor(1.f, 0.64f, 0.14f, 0.55f * Alpha));
		}
		else
		{
			Shadow(2.5f * U, State == 2 ? 0.3f * U : 1.2f * U, 0.55f);
		}
		DrawArt(Out, Layer + 1, Geometry, GetPlaque(K, State), O, 0.f, 0.f, Size.X, Size.Y, F, FillTint);
		if (Size.Y > 7.f * U && Size.X > 14.f * U)
		{
			const FSlateBrush& Sc = GetScrew(K);
			const float W = Sc.ImageSize.X * F;
			for (const float X : { 2.4f * U - W * 0.5f, Size.X - 2.4f * U - W * 0.5f })
			{
				DrawArt(Out, Layer + 2, Geometry, Sc, O, FMath::RoundToFloat(X / F) * F, FMath::RoundToFloat((Size.Y - W) * 0.5f / F) * F, W, W, F,
					FLinearColor(1.f, 1.f, 1.f, Alpha));
			}
		}
		break;
	}
	}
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
	const FSlateBrush& Rope = GetRope(K, false);
	DrawArt(Out, Layer, Geometry, Rope, SnapOffset(Geometry), 0.f, 0.f, Geometry.GetLocalSize().X, Rope.ImageSize.Y * F, F);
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
		FShared& S = Shared();
		FSlateBrush Groove = S.Pill;
		Groove.TintColor = FSlateColor(FLinearColor(0.f, 0.f, 0.f, 0.45f));
		Groove.ImageSize = FVector2D(14.0, 14.0);
		FSlateBrush Thumb = S.Rod, ThumbHover = S.RodHover;
		Style.SetNormalThumbImage(Thumb).SetHoveredThumbImage(ThumbHover).SetDraggedThumbImage(ThumbHover)
			.SetVerticalBackgroundImage(Groove).SetHorizontalBackgroundImage(Groove)
			.SetVerticalTopSlotImage(FSlateNoResource()).SetVerticalBottomSlotImage(FSlateNoResource())
			.SetHorizontalTopSlotImage(FSlateNoResource()).SetHorizontalBottomSlotImage(FSlateNoResource());
	}
	return Style;
}

TSharedRef<SPixelText> PlaqueLabel(const FString& Text, float Scale, ETextJustify::Type Justify)
{
	return SNew(SPixelText).Text(Text).Scale(Scale).Bold(true).Color(Color::Engraved()).ShadowColor(Color::EngravedLight()).Justification(Justify);
}

void Warm()
{
	if (!IsInGameThread())
	{
		return;
	}
	Shared();
	Fonts();
	ScrollBarStyle();
	const int32 K = Res(4.f);
	GetRope(K, false);
	GetRope(K, true);
	for (int32 c = 0; c < 4; ++c)
	{
		GetBracket(K, c);
	}
	for (int32 s = 0; s < 3; ++s)
	{
		GetPlaque(Res(3.f), s);
		GetPlaque(K, s);
	}
	GetScrew(K);
	GetRim(Res(3.f));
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
	bBold = InArgs._Bold;
	FontInfo = OceanPixelUI::Font(Scale, bBold || OutlineColor.A > 0.f, bMono);
}

void SPixelText::SetText(const FString& InText)
{
	if (InText != Text)
	{
		Text = InText;
		bLayoutValid = false;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

void SPixelText::SetColor(const FLinearColor& InColor)
{
	Color = InColor;
	Invalidate(EInvalidateWidgetReason::Paint);
}

float SPixelText::OutlineSize() const
{
	return OutlineColor.A > 0.f ? FMath::Max(1.f, FMath::RoundToFloat(FontInfo.Size * 0.07f)) : 0.f;
}

float SPixelText::ShadowOffset() const
{
	return ShadowColor.A > 0.f ? FMath::Max(1.f, FMath::RoundToFloat(FontInfo.Size * 0.06f)) : 0.f;
}

float SPixelText::Margin() const
{
	return OutlineSize() + ShadowOffset();
}

void SPixelText::EnsureLayout() const
{
	if (bLayoutValid)
	{
		return;
	}
	const TSharedPtr<FSlateFontMeasure> M = OceanPixelUI::Measurer();
	if (!M.IsValid())
	{
		return;
	}
	bLayoutValid = true;
	Lines.Reset();
	LineHeight = float(M->GetMaxCharacterHeight(FontInfo));
	auto Width = [&M, this](const FString& S) { return S.IsEmpty() ? 0.f : float(M->Measure(S, FontInfo).X); };
	const float Wrap = WrapWidth > 0.f ? FMath::Max(WrapWidth - 2.f * Margin(), 1.f) : 0.f;
	TArray<FString> Paras;
	Text.ParseIntoArray(Paras, TEXT("\n"), false);
	if (Paras.Num() == 0)
	{
		Paras.Add(FString());
	}
	for (FString& P : Paras)
	{
		P.ReplaceInline(TEXT("\r"), TEXT(""));
		if (Wrap <= 0.f || Width(P) <= Wrap)
		{
			Lines.Add({ P, Width(P) });
			continue;
		}
		// Words onto the line while they fit.
		TArray<FString> Words;
		P.ParseIntoArray(Words, TEXT(" "), true);
		FString Cur;
		float CurW = 0.f;
		for (const FString& Word : Words)
		{
			const FString Try = Cur.IsEmpty() ? Word : Cur + TEXT(" ") + Word;
			const float TryW = Width(Try);
			if (!Cur.IsEmpty() && TryW > Wrap)
			{
				Lines.Add({ Cur, CurW });
				Cur = Word;
				CurW = Width(Word);
			}
			else
			{
				Cur = Try;
				CurW = TryW;
			}
		}
		Lines.Add({ Cur, CurW });
	}
	MaxWidth = 0.f;
	for (const FLine& L : Lines)
	{
		MaxWidth = FMath::Max(MaxWidth, L.Width);
	}
}

FVector2D SPixelText::ComputeDesiredSize(float) const
{
	EnsureLayout();
	const float M = Margin();
	return FVector2D(MaxWidth + 2.f * M, FMath::Max(Lines.Num(), 1) * LineHeight + 2.f * M);
}

int32 SPixelText::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	OceanPixelUI::NoteGeometryScale(AllottedGeometry.Scale);
	EnsureLayout();
	const float Opacity = InWidgetStyle.GetColorAndOpacityTint().A;
	FLinearColor Main = Color.Get();
	Main.A *= Opacity;
	FLinearColor Sh = ShadowColor;
	Sh.A *= Opacity;
	FLinearColor Edge = OutlineColor;
	Edge.A *= Opacity;
	const float O = OutlineSize(), S = ShadowOffset(), M = O + S;
	const float Avail = float(AllottedGeometry.GetLocalSize().X) - 2.f * M;
	FSlateFontInfo Outlined = FontInfo;
	if (O > 0.f)
	{
		Outlined.OutlineSettings.OutlineSize = int32(O);
		Outlined.OutlineSettings.OutlineColor = Edge;
	}
	FSlateFontInfo ShadowFont = Outlined;
	ShadowFont.OutlineSettings.OutlineColor = Sh;
	FLinearColor Light = FMath::Lerp(Main, FLinearColor(1.f, 1.f, 0.92f, Main.A), 0.34f);
	Light.A = Main.A;
	for (int32 i = 0; i < Lines.Num(); ++i)
	{
		const FLine& L = Lines[i];
		if (L.Text.IsEmpty())
		{
			continue;
		}
		float X = M;
		if (Justification == ETextJustify::Center)
		{
			X = M + FMath::Max((Avail - L.Width) * 0.5f, 0.f);
		}
		else if (Justification == ETextJustify::Right)
		{
			X = M + FMath::Max(Avail - L.Width, 0.f);
		}
		const float Y = M + i * LineHeight;
		// (Slate moves outlined letters right by their outline: drawn that much to the left, they sit at X.)
		auto Geo = [&](float Px, float Py) { return AllottedGeometry.ToPaintGeometry(FVector2f(L.Width + 2.f * O + 2.f, LineHeight), FSlateLayoutTransform(FVector2f(Px, Py))); };
		if (Sh.A > 0.f)
		{
			FSlateDrawElement::MakeText(OutDrawElements, LayerId, Geo(X - O + S, Y + S), L.Text, ShadowFont, ESlateDrawEffect::None, Sh);
		}
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 1, Geo(X - O, Y), L.Text, Outlined, ESlateDrawEffect::None, Main);
		if (O > 0.f && Edge.A > 0.f)
		{
			// Lit like metal: the upper part of the letters lighter.
			OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry.ToPaintGeometry(FVector2f(L.Width + 2.f * O, LineHeight * 0.5f), FSlateLayoutTransform(FVector2f(X - O, Y)))));
			FSlateDrawElement::MakeText(OutDrawElements, LayerId + 3, Geo(X, Y), L.Text, FontInfo, ESlateDrawEffect::None, Light);
			OutDrawElements.PopClip();
		}
	}
	return LayerId + 3;
}

// ----------------------------------------------------------------------------------------------------
// SPixelTitle
// ----------------------------------------------------------------------------------------------------

namespace
{
	float TitleOutline(const FSlateFontInfo& F) { return FMath::Max(1.f, FMath::RoundToFloat(F.Size * 0.06f)); }
	float TitleShadow(const FSlateFontInfo& F) { return FMath::Max(1.f, FMath::RoundToFloat(F.Size * 0.07f)); }
}

void SPixelTitle::Construct(const FArguments& InArgs)
{
	Text = InArgs._Text;
	Scale = InArgs._Scale;
	bInk = InArgs._Ink;
	FontInfo = OceanPixelUI::Font(Scale * (bInk ? 1.f : 1.12f), true);
	FontInfo.LetterSpacing = bInk ? 20 : 40;
}

void SPixelTitle::SetText(const FString& InText)
{
	if (InText != Text)
	{
		Text = InText;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

FVector2D SPixelTitle::ComputeDesiredSize(float) const
{
	const TSharedPtr<FSlateFontMeasure> M = OceanPixelUI::Measurer();
	if (!M.IsValid())
	{
		return FVector2D(100.0, 40.0);
	}
	const float Pad = TitleOutline(FontInfo) + TitleShadow(FontInfo);
	return FVector2D(float(M->Measure(Text, FontInfo).X) + 2.f * Pad, float(M->GetMaxCharacterHeight(FontInfo)) + 2.f * Pad);
}

int32 SPixelTitle::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace OceanPixelUI;
	NoteGeometryScale(AllottedGeometry.Scale);
	const TSharedPtr<FSlateFontMeasure> M = Measurer();
	if (!M.IsValid() || Text.IsEmpty())
	{
		return LayerId;
	}
	const float A = InWidgetStyle.GetColorAndOpacityTint().A;
	const float O = TitleOutline(FontInfo), S = TitleShadow(FontInfo), Pad = O + S;
	const float W = float(M->Measure(Text, FontInfo).X), H = float(M->GetMaxCharacterHeight(FontInfo));
	auto Geo = [&](float X, float Y) { return AllottedGeometry.ToPaintGeometry(FVector2f(W + 2.f * O + 4.f, H), FSlateLayoutTransform(FVector2f(X, Y))); };
	FLinearColor Shadow(0.f, 0.f, 0.f, 0.7f * A);
	if (bInk)
	{
		FSlateDrawElement::MakeText(OutDrawElements, LayerId, Geo(Pad + S * 0.6f, Pad + S * 0.6f), Text, FontInfo, ESlateDrawEffect::None, Shadow);
		FLinearColor Ink = Color::Ink();
		Ink.A *= A;
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 1, Geo(Pad, Pad), Text, FontInfo, ESlateDrawEffect::None, Ink);
		return LayerId + 1;
	}
	// Carved gold: a deep shadow, a dark outline, the gold, and the light on the upper half of the letters.
	FSlateFontInfo Outlined = FontInfo;
	Outlined.OutlineSettings.OutlineSize = int32(O);
	Outlined.OutlineSettings.OutlineColor = FLinearColor(Color::DarkOutline().R, Color::DarkOutline().G, Color::DarkOutline().B, A);
	FSlateFontInfo ShadowFont = Outlined;
	ShadowFont.OutlineSettings.OutlineColor = Shadow;
	FSlateDrawElement::MakeText(OutDrawElements, LayerId, Geo(Pad - O + S, Pad + S), Text, ShadowFont, ESlateDrawEffect::None, Shadow);
	FLinearColor Gold = Color::Srgb(222, 160, 44);
	Gold.A = A;
	FSlateDrawElement::MakeText(OutDrawElements, LayerId + 1, Geo(Pad - O, Pad), Text, Outlined, ESlateDrawEffect::None, Gold);
	FLinearColor Light = Color::Srgb(255, 226, 128);
	Light.A = A;
	OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry.ToPaintGeometry(FVector2f(W + 4.f, H * 0.52f), FSlateLayoutTransform(FVector2f(Pad, Pad)))));
	FSlateDrawElement::MakeText(OutDrawElements, LayerId + 3, Geo(Pad, Pad), Text, FontInfo, ESlateDrawEffect::None, Light);
	OutDrawElements.PopClip();
	FLinearColor Glint = Color::Srgb(255, 250, 220);
	Glint.A = 0.55f * A;
	OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry.ToPaintGeometry(FVector2f(W + 4.f, H * 0.3f), FSlateLayoutTransform(FVector2f(Pad, Pad)))));
	FSlateDrawElement::MakeText(OutDrawElements, LayerId + 4, Geo(Pad, Pad), Text, FontInfo, ESlateDrawEffect::None, Glint);
	OutDrawElements.PopClip();
	return LayerId + 4;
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
	return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 4, InWidgetStyle, bParentEnabled);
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
	// Pressed in: the label moves down a little.
	const float U = OceanPixelUI::Unit(Scale);
	const FMargin B = OceanPixelUI::FrameBorder(OceanPixelUI::EFrame::Plank);
	const float Push = IsButtonPressed() ? FMath::Max(1.f, 0.4f * U) : 0.f;
	return FMargin((B.Left + Padding.Left) * U, (B.Top + Padding.Top) * U + Push, (B.Right + Padding.Right) * U, (B.Bottom + Padding.Bottom) * U - Push);
}

int32 SPixelButton::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
	int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace OceanPixelUI;
	// A tint brighter than white lights the plaque up (the page that is open, the choice that is made): it glows as if
	// the mouse were on it.
	FLinearColor Fill = Tint.Get();
	const bool bLit = Fill.R > 1.05f;
	const float Opacity = InWidgetStyle.GetColorAndOpacityTint().A;
	if (bLit)
	{
		// A lantern's glow round it, and the brass polished bright.
		Fill = FLinearColor(1.12f, 1.07f, 0.98f, Fill.A);
		FSlateBrush Glow = Shared().Shadow;
		const float E = 7.f * Unit(Scale);
		Glow.ImageSize = FVector2D(E * 2.f, E * 2.f);
		const FVector2f Size = FVector2f(AllottedGeometry.GetLocalSize());
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(Size + FVector2f(E * 2.f, E * 2.f), FSlateLayoutTransform(FVector2f(-E, -E))), &Glow,
			ESlateDrawEffect::None, FLinearColor(1.f, 0.7f, 0.18f, 0.85f * Opacity));
	}
	const EFrame F = IsButtonPressed() ? EFrame::PlankPressed : ((IsButtonHovered() || bLit) ? EFrame::PlankHover : EFrame::Plank);
	Fill.A *= Opacity;
	PaintFrame(F, AllottedGeometry, OutDrawElements, LayerId, Scale, Fill);
	return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 4, InWidgetStyle, bParentEnabled);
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
	return FVector2D(8.0, (5.0 * OceanPixelUI::Res(Scale) + 2.0) * OceanPixelUI::FinePx());
}

// ----------------------------------------------------------------------------------------------------
// SPixelFit
// ----------------------------------------------------------------------------------------------------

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
	return bByWidth ? FVector2D(Versions.GetChildAt(N - 1)->GetDesiredSize().X, Versions.GetChildAt(FMath::Clamp(LastPick, 0, N - 1))->GetDesiredSize().Y)
		: Versions.GetChildAt(0)->GetDesiredSize();
}

// ----------------------------------------------------------------------------------------------------
// SPixelSlider, SPixelSwatch
// ----------------------------------------------------------------------------------------------------

namespace
{
	/** A pill-shaped box (round ends) of a colour. */
	void Pill(FSlateWindowElementList& Out, int32 Layer, const FGeometry& Geo, float X, float Y, float W, float H, const FLinearColor& C)
	{
		if (W <= 0.f || H <= 0.f)
		{
			return;
		}
		FSlateBrush B = OceanPixelUI::Shared().Pill;
		const float R = FMath::Min(W, H);
		B.ImageSize = FVector2D(R, R);
		FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X, Y))), &B, ESlateDrawEffect::None, C);
	}
}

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
	const FVector2f Size = FVector2f(Geo.GetLocalSize());
	const float U = Unit(Scale);
	const float Knob = 11.f * U;
	const float X0 = Knob * 0.5f, X1 = Size.X - Knob * 0.5f;
	const float V = FMath::Clamp(Value.Get(), 0.f, 1.f);
	const float Kx = FMath::Lerp(X0, X1, V);
	const float Th = 4.f * U, Ty = Size.Y * 0.5f - Th * 0.5f;
	// The groove cut in the board (dark, with a light lower lip), brass up to the coin.
	Pill(Out, Layer, Geo, X0 - U, Ty - U, X1 - X0 + 2.f * U, Th + 2.f * U, Color::Srgb(200, 170, 120, 90));
	Pill(Out, Layer + 1, Geo, X0 - U, Ty - U, X1 - X0 + 2.f * U, Th + U, Color::Srgb(12, 6, 2, 230));
	Pill(Out, Layer + 2, Geo, X0, Ty, Kx - X0 + Th * 0.5f, Th, Color::Srgb(214, 160, 58));
	Pill(Out, Layer + 3, Geo, X0 + U * 0.5f, Ty + U * 0.4f, Kx - X0, Th * 0.35f, Color::Srgb(255, 232, 150, 200));
	// Ten notches along it.
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	for (int32 i = 0; i <= 10; ++i)
	{
		const float Nx = FMath::Lerp(X0, X1, i / 10.f);
		const float Nh = (i % 5 == 0 ? 3.f : 2.f) * U;
		FSlateDrawElement::MakeBox(Out, Layer + 1, Geo.ToPaintGeometry(FVector2f(FMath::Max(1.f, U * 0.5f), Nh), FSlateLayoutTransform(FVector2f(Nx, Ty + Th + 2.f * U))), White,
			ESlateDrawEffect::None, Color::FadedInk());
	}
	const FIntPoint Ic = IconSize(EIcon::Coin);
	PaintIcon(EIcon::Coin, Geo, Out, Layer + 4, Scale, FVector2f(Kx - Ic.X * U * 0.5f, Size.Y * 0.5f - Ic.Y * U * 0.5f));
	return Layer + 4;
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
	const float U = Unit(Scale);
	const float S = FMath::Min(float(Geo.GetLocalSize().X), float(Geo.GetLocalSize().Y));
	const bool bOn = Selected.Get(false);
	const bool bHover = IsHovered();
	// A dark rim, a brass (chosen) or dark wood ring, then the colour with light on its top.
	Pill(Out, Layer, Geo, 0.f, 0.f, S, S, Color::DarkOutline());
	Pill(Out, Layer + 1, Geo, U, U, S - 2.f * U, S - 2.f * U, bOn ? Color::Srgb(236, 190, 84) : (bHover ? Color::Srgb(150, 110, 66) : Color::Srgb(86, 58, 32)));
	const float In = 3.f * U;
	Pill(Out, Layer + 2, Geo, In, In, S - 2.f * In, S - 2.f * In, Color::DarkOutline());
	const FLinearColor Lin = FLinearColor::FromSRGBColor(Colour.ToFColor(false));
	Pill(Out, Layer + 3, Geo, In + U * 0.6f, In + U * 0.6f, S - 2.f * In - 1.2f * U, S - 2.f * In - 1.2f * U, Lin);
	FLinearColor Shine = FMath::Lerp(Lin, FLinearColor::White, 0.45f);
	Shine.A = 0.6f;
	Pill(Out, Layer + 4, Geo, In + 1.6f * U, In + 1.2f * U, S - 2.f * In - 3.2f * U, (S - 2.f * In) * 0.28f, Shine);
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
