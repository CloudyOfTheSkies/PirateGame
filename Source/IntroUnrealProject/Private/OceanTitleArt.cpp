#include "OceanTitleArt.h"

namespace OceanTitleArt
{
	// ------------------------------------------------------------------------------------------------
	// The letters, as shapes. A capital is 100 units tall: Y runs from 0 (its top) to 100 (the line it stands on).
	// ------------------------------------------------------------------------------------------------

	constexpr float Thick = 21.f, Thin = 10.f; // strokes
	constexpr float Bar = 9.5f;                // crossbars and the arms of E, F, L, T, Z
	constexpr float Serif = 9.f;               // how far a serif sticks out
	constexpr float Arm = 17.f;                // how far the wedge on the end of an arm hangs

	/** How much of a serif is out at D units from the end of its stroke: a thin slab, then a curve into the stroke. */
	float Flare(float D)
	{
		constexpr float Slab = 3.5f, Bracket = 22.f;
		return D <= Slab ? 1.f : (D < Slab + Bracket ? FMath::Pow(1.f - (D - Slab) / Bracket, 2.4f) : 0.f);
	}

	/** A point being tested against the shapes the letters are made of. */
	struct FPoint
	{
		float X, Y;

		/**
		 * A stroke from (X0, Y0) down to (X1, Y1), W wide, with serifs sticking out to the left and right of its top
		 * (Lt, Rt) and its bottom (Lb, Rb).
		 */
		bool Stem(float X0, float Y0, float X1, float Y1, float W, float Lt, float Rt, float Lb, float Rb) const
		{
			if (Y < Y0 || Y > Y1)
			{
				return false;
			}
			const float C = FMath::Lerp(X0, X1, (Y - Y0) / (Y1 - Y0));
			const float T = Flare(Y - Y0), B = Flare(Y1 - Y);
			return X >= C - 0.5f * W - Lt * T - Lb * B && X <= C + 0.5f * W + Rt * T + Rb * B;
		}

		/** An upright stroke the height of the letter. */
		bool Post(float Cx, float W, float Lt, float Rt, float Lb, float Rb) const { return Stem(Cx, 0.f, Cx, 100.f, W, Lt, Rt, Lb, Rb); }

		bool Box(float X0, float Y0, float X1, float Y1) const { return X >= X0 && X <= X1 && Y >= Y0 && Y <= Y1; }

		/** A bar from X0 (inside the letter) to its tip at X1, Y0 to Y1, with wedges reaching Up and Down from the tip. */
		bool Tip(float X0, float X1, float Y0, float Y1, float Up, float Down) const
		{
			if (X < FMath::Min(X0, X1) || X > FMath::Max(X0, X1))
			{
				return false;
			}
			const float F = Flare(FMath::Abs(X1 - X));
			return Y >= Y0 - Up * F && Y <= Y1 + Down * F;
		}

		bool Ellipse(float Cx, float Cy, float Rx, float Ry, float Lean = 0.f) const
		{
			const float C = FMath::Cos(Lean), S = FMath::Sin(Lean);
			const float U = ((X - Cx) * C - (Y - Cy) * S) / Rx, V = ((X - Cx) * S + (Y - Cy) * C) / Ry;
			return U * U + V * V <= 1.f;
		}

		/** A whole O: thick at the sides, thin at top and bottom, leaning back a little as if drawn with a pen. */
		bool Ring(float Cx, float Rx) const { return Ellipse(Cx, 50.f, Rx, 52.f) && !Ellipse(Cx, 50.f, Rx - Thick - 1.f, 42.f, 0.14f); }

		/** The round part of B, D, P and R: straight from X0 to Xc, then round to X1, from Y0 to Y1. */
		bool Bowl(float X0, float Xc, float X1, float Y0, float Y1) const
		{
			const float M = 0.5f * (Y0 + Y1), R = 0.5f * (Y1 - Y0);
			const bool bOut = X < Xc ? Box(X0, Y0, Xc, Y1) : Ellipse(Xc, M, X1 - Xc, R);
			const bool bIn = X < Xc ? Box(X0, Y0 + Bar, Xc, Y1 - Bar) : Ellipse(Xc, M, FMath::Max(X1 - Xc - Thick, 1.f), R - Bar);
			return bOut && !bIn;
		}

		/** The barb on the end of C, G and S: upright at Xe, Y0 (thick) to Y1 (a point), running into the letter. */
		bool Barb(float Xe, float Y0, float Y1, float Depth) const
		{
			const float T = (Y - Y0) / (Y1 - Y0);
			if (T < 0.f || T > 1.f)
			{
				return false;
			}
			const float In = (Xe - X) * FMath::Sign(Depth);
			return In >= 0.f && In <= 3.f + (FMath::Abs(Depth) - 3.f) * FMath::Pow(1.f - T, 1.7f);
		}

		/** A smooth stroke through points (X, Y, half its width). */
		template <int32 N>
		bool Curve(const float (&P)[N][3]) const
		{
			constexpr int32 Steps = 8;
			float Ax = P[0][0], Ay = P[0][1], Ar = P[0][2];
			for (int32 i = 0; i + 1 < N; ++i)
			{
				const float* P0 = P[FMath::Max(i - 1, 0)];
				const float* P1 = P[i];
				const float* P2 = P[i + 1];
				const float* P3 = P[FMath::Min(i + 2, N - 1)];
				for (int32 s = 1; s <= Steps; ++s)
				{
					const float T = float(s) / Steps;
					float B[3];
					for (int32 k = 0; k < 3; ++k)
					{
						B[k] = 0.5f * (2.f * P1[k] + T * (P2[k] - P0[k] + T * (2.f * P0[k] - 5.f * P1[k] + 4.f * P2[k] - P3[k] + T * (3.f * P1[k] - P0[k] - 3.f * P2[k] + P3[k]))));
					}
					const float Dx = B[0] - Ax, Dy = B[1] - Ay;
					const float H = FMath::Clamp(((X - Ax) * Dx + (Y - Ay) * Dy) / FMath::Max(Dx * Dx + Dy * Dy, 1.e-4f), 0.f, 1.f);
					if (FMath::Square(X - Ax - H * Dx) + FMath::Square(Y - Ay - H * Dy) <= FMath::Square(FMath::Lerp(Ar, B[2], H)))
					{
						return true;
					}
					Ax = B[0];
					Ay = B[1];
					Ar = B[2];
				}
			}
			return false;
		}
	};

	const float CurveS[][3] = { { 60.f, 18.f, 3.f }, { 50.f, 5.f, 4.5f }, { 35.f, 3.f, 5.f }, { 18.f, 11.f, 8.5f }, { 14.f, 25.f, 11.f }, { 23.f, 39.f, 12.f }, { 37.f, 50.f, 12.f },
		{ 51.f, 61.f, 12.f }, { 58.f, 76.f, 11.f }, { 53.f, 90.f, 8.f }, { 37.f, 97.f, 5.f }, { 20.f, 95.f, 4.5f }, { 8.f, 81.f, 3.f } };

	/** Whether the letter C has ink at P. */
	bool HasInk(TCHAR C, const FPoint& P)
	{
		const float X = P.X, Y = P.Y;
		switch (C)
		{
		case TEXT('A'):
			return P.Stem(40.f, -1.f, 80.f, 100.f, 24.f, 8.f, 0.f, 8.f, 8.f) || P.Stem(43.f, 8.f, 15.f, 100.f, Thin, 0.f, 0.f, 9.f, 9.f) || P.Box(25.f, 62.f, 68.f, 71.f);
		case TEXT('B'):
			return P.Post(20.f, Thick, Serif, 0.f, Serif, 0.f) || P.Bowl(20.f, 38.f, 69.f, 0.f, 52.f) || P.Bowl(20.f, 40.f, 76.f, 52.f - Bar, 100.f);
		case TEXT('C'):
			return (P.Ring(46.f, 45.f) && !(X > 60.f && Y > 19.f && Y < 79.f) && X < 80.f) || P.Barb(80.f, 2.f, 36.f, 34.f) || P.Barb(80.f, 95.f, 72.f, 24.f);
		case TEXT('D'):
			return P.Post(20.f, Thick, Serif, 0.f, Serif, 0.f) || P.Bowl(20.f, 40.f, 88.f, 0.f, 100.f);
		case TEXT('E'):
			return P.Post(20.f, Thick, Serif, 0.f, Serif, 0.f) || P.Tip(20.f, 66.f, 0.f, Bar, 0.f, Arm) || P.Tip(20.f, 54.f, 45.f, 45.f + Bar, 9.f, 9.f) ||
				P.Tip(20.f, 70.f, 100.f - Bar, 100.f, Arm + 2.f, 0.f);
		case TEXT('F'):
			return P.Post(20.f, Thick, Serif, 0.f, Serif, Serif + 2.f) || P.Tip(20.f, 66.f, 0.f, Bar, 0.f, Arm) || P.Tip(20.f, 54.f, 47.f, 47.f + Bar, 9.f, 9.f);
		case TEXT('G'):
			return (P.Ring(46.f, 45.f) && !(X > 60.f && Y > 19.f && Y < 60.f) && X < 80.f) || P.Barb(80.f, 2.f, 36.f, 34.f) || P.Stem(72.f, 54.f, 72.f, 92.f, Thick, Serif, Serif, 0.f, 0.f);
		case TEXT('H'):
			return P.Post(20.f, Thick, Serif, Serif, Serif, Serif) || P.Post(78.f, Thick, Serif, Serif, Serif, Serif) || P.Box(20.f, 45.f, 78.f, 45.f + Bar);
		case TEXT('I'):
			return P.Post(20.f, Thick, Serif + 1.f, Serif + 1.f, Serif + 1.f, Serif + 1.f);
		case TEXT('J'):
			return P.Stem(38.f, 0.f, 38.f, 72.f, Thick, Serif + 1.f, Serif, 0.f, 0.f) || (Y > 70.f && X > 4.f && P.Ellipse(18.f, 70.f, 30.5f, 32.f) && !P.Ellipse(18.f, 70.f, 9.5f, 23.f)) ||
				P.Ellipse(10.f, 84.f, 11.f, 11.f);
		case TEXT('K'):
			return P.Post(20.f, Thick, Serif, Serif, Serif, Serif) || P.Stem(70.f, 0.f, 24.f, 62.f, Thin + 1.f, Serif, Serif, 0.f, 0.f) || P.Stem(38.f, 41.f, 78.f, 100.f, 25.f, 0.f, 0.f, 7.f, Serif);
		case TEXT('L'):
			return P.Post(20.f, Thick, Serif, Serif, Serif, 0.f) || P.Tip(20.f, 68.f, 100.f - Bar, 100.f, Arm + 5.f, 0.f);
		case TEXT('M'):
			return P.Post(17.f, Thin, Serif, 0.f, Serif, Serif) || P.Stem(24.f, 0.f, 58.f, 96.f, 23.f, 10.f, 0.f, 0.f, 0.f) || P.Stem(90.f, 0.f, 59.f, 96.f, Thin, 0.f, 0.f, 0.f, 0.f) ||
				P.Post(95.f, Thick, 2.f, Serif, Serif, Serif);
		case TEXT('N'):
			return P.Post(17.f, Thin, Serif, 0.f, Serif, Serif) || P.Stem(24.f, 0.f, 75.f, 101.f, 25.f, 12.f, 0.f, 0.f, 0.f) || P.Post(83.f, Thin, Serif, Serif, 0.f, 0.f);
		case TEXT('O'):
			return P.Ring(48.f, 47.f);
		case TEXT('P'):
			return P.Post(20.f, Thick, Serif, 0.f, Serif, Serif) || P.Bowl(20.f, 40.f, 75.f, 0.f, 57.f);
		case TEXT('Q'):
			return P.Ring(48.f, 47.f) || P.Stem(48.f, 78.f, 86.f, 112.f, 18.f, 0.f, 0.f, 0.f, Serif);
		case TEXT('R'):
			return P.Post(20.f, Thick, Serif, 0.f, Serif, Serif) || P.Bowl(20.f, 40.f, 73.f, 0.f, 54.f) || P.Stem(46.f, 48.f, 78.f, 100.f, 24.f, 0.f, 0.f, 5.f, Serif);
		case TEXT('S'):
			return P.Curve(CurveS) || P.Barb(64.f, 1.f, 34.f, 24.f) || P.Barb(4.f, 99.f, 66.f, -24.f);
		case TEXT('T'):
			return P.Post(42.f, Thick, 0.f, 0.f, Serif + 2.f, Serif + 2.f) || P.Tip(42.f, 2.f, 0.f, Bar, 0.f, Arm + 4.f) || P.Tip(42.f, 82.f, 0.f, Bar, 0.f, Arm + 4.f);
		case TEXT('U'):
			return P.Stem(20.f, 0.f, 20.f, 64.f, Thick, Serif, Serif, 0.f, 0.f) || P.Stem(79.f, 0.f, 79.f, 64.f, Thin, Serif, Serif, 0.f, 0.f) ||
				(Y >= 63.f && P.Ellipse(46.75f, 63.f, 37.25f, 39.f) && !P.Ellipse(52.25f, 63.f, 21.75f, 28.f));
		case TEXT('V'):
			return P.Stem(20.f, 0.f, 49.f, 101.f, 24.f, Serif, Serif, 0.f, 0.f) || P.Stem(81.f, 0.f, 52.f, 101.f, Thin, Serif, Serif, 0.f, 0.f);
		case TEXT('W'):
			return P.Stem(20.f, 0.f, 46.f, 101.f, 23.f, Serif, 5.f, 0.f, 0.f) || P.Stem(70.f, 4.f, 48.f, 101.f, Thin, 0.f, 0.f, 0.f, 0.f) ||
				P.Stem(70.f, 0.f, 95.f, 101.f, 23.f, Serif, 5.f, 0.f, 0.f) || P.Stem(124.f, 0.f, 98.f, 101.f, Thin, Serif, Serif, 0.f, 0.f);
		case TEXT('X'):
			return P.Stem(21.f, 0.f, 75.f, 100.f, 25.f, 7.f, 7.f, 7.f, 7.f) || P.Stem(74.f, 0.f, 17.f, 100.f, Thin, Serif, Serif, Serif, Serif);
		case TEXT('Y'):
			return P.Stem(47.f, 50.f, 47.f, 100.f, Thick, 0.f, 0.f, Serif + 1.f, Serif + 1.f) || P.Stem(20.f, 0.f, 47.f, 60.f, 23.f, Serif, 7.f, 0.f, 0.f) ||
				P.Stem(78.f, 0.f, 50.f, 60.f, Thin, Serif, Serif, 0.f, 0.f);
		case TEXT('Z'):
			return P.Tip(60.f, 6.f, 0.f, Bar, 0.f, Arm) || P.Tip(20.f, 74.f, 100.f - Bar, 100.f, Arm + 2.f, 0.f) || P.Stem(60.f, 0.f, 16.f, 100.f, 26.f, 0.f, 0.f, 0.f, 0.f);
		case TEXT('-'):
			return P.Box(4.f, 46.f, 34.f, 57.f);
		case TEXT('\''):
			return P.Stem(12.f, 0.f, 9.f, 36.f, 14.f - 0.2f * Y, 0.f, 0.f, 0.f, 0.f);
		case TEXT('!'):
			return P.Stem(14.f, 0.f, 14.f, 68.f, 20.f - 0.17f * Y, 0.f, 0.f, 0.f, 0.f) || P.Ellipse(14.f, 89.f, 11.f, 11.f);
		default:
			return false;
		}
	}

	// ------------------------------------------------------------------------------------------------
	// Setting a line of them
	// ------------------------------------------------------------------------------------------------

	/** How much of each pixel is covered (0..1). */
	struct FMask
	{
		int32 W = 0, H = 0;
		TArray<float> C;
		FMask() = default;
		FMask(int32 InW, int32 InH) : W(InW), H(InH) { C.Init(0.f, FMath::Max(W * H, 1)); }
		float Get(int32 X, int32 Y) const { return X >= 0 && Y >= 0 && X < W && Y < H ? C[Y * W + X] : 0.f; }
	};

	/** The mask grown by R pixels all round. */
	FMask Grow(const FMask& In, float R)
	{
		FMask Out(In.W, In.H);
		const int32 N = FMath::CeilToInt32(R);
		for (int32 Dy = -N; Dy <= N; ++Dy)
		{
			for (int32 Dx = -N; Dx <= N; ++Dx)
			{
				const float Weight = FMath::Clamp(R + 0.5f - FMath::Sqrt(float(Dx * Dx + Dy * Dy)), 0.f, 1.f);
				if (Weight <= 0.f)
				{
					continue;
				}
				for (int32 Y = 0; Y < In.H; ++Y)
				{
					for (int32 X = 0; X < In.W; ++X)
					{
						float& O = Out.C[Y * In.W + X];
						O = FMath::Max(O, Weight * In.Get(X + Dx, Y + Dy));
					}
				}
			}
		}
		return Out;
	}

	struct FLetter
	{
		FMask Mask;
		int32 X = 0;    // where the mask goes on the line
		int32 Base = 0; // the row of the mask the letter stands on
		float Cap = 0.f;
		TArray<int32> Left, Right; // the first and last inked column of each row (Left > Right: none)
		int32 InkL = MAX_int32, InkR = -1;
	};

	FLetter MakeLetter(TCHAR C, float Cap)
	{
		constexpr int32 S = 4; // S x S samples a pixel
		FLetter L;
		L.Cap = Cap;
		const float U = 100.f / Cap; // units per pixel
		const int32 Above = FMath::CeilToInt32(0.04f * Cap);
		L.Base = Above + FMath::RoundToInt32(Cap);
		L.Mask = FMask(FMath::CeilToInt32(1.4f * Cap), L.Base + FMath::CeilToInt32(0.16f * Cap));
		for (int32 Y = 0; Y < L.Mask.H; ++Y)
		{
			int32 First = MAX_int32, Last = -1;
			for (int32 X = 0; X < L.Mask.W; ++X)
			{
				auto Sample = [&](int32 k)
				{
					return HasInk(C, FPoint{ (X + (k % S + 0.5f) / S) * U, 100.f + (Y - L.Base + (k / S + 0.5f) / S) * U }) ? 1 : 0;
				};
				// Most pixels are all ink or all paper: their corners tell.
				int32 Hits = Sample(0) + Sample(S - 1) + Sample(S * (S - 1)) + Sample(S * S - 1);
				if (Hits == 4)
				{
					Hits = S * S;
				}
				else if (Hits > 0)
				{
					Hits = 0;
					for (int32 k = 0; k < S * S; ++k)
					{
						Hits += Sample(k);
					}
				}
				L.Mask.C[Y * L.Mask.W + X] = float(Hits) / (S * S);
				if (Hits * 2 >= S * S)
				{
					First = FMath::Min(First, X);
					Last = X;
				}
			}
			L.Left.Add(First);
			L.Right.Add(Last);
			L.InkL = FMath::Min(L.InkL, First);
			L.InkR = FMath::Max(L.InkR, Last);
		}
		return L;
	}

	/** Where B goes after A so that they are Gap pixels apart where they come nearest (but no more than Tuck inside each other). */
	int32 PlaceAfter(const FLetter& A, const FLetter& B, int32 Gap, int32 Tuck)
	{
		const int32 Slack = FMath::CeilToInt32(0.1f * A.Cap); // the letters keep their distance up and down too
		int32 X = A.X + A.InkR - Tuck + Gap - B.InkL;
		for (int32 Yb = 0; Yb < B.Mask.H; ++Yb)
		{
			if (B.Left[Yb] == MAX_int32)
			{
				continue;
			}
			const int32 Ya = Yb - B.Base + A.Base;
			for (int32 Y = FMath::Max(Ya - Slack, 0); Y <= FMath::Min(Ya + Slack, A.Mask.H - 1); ++Y)
			{
				if (A.Right[Y] >= 0)
				{
					X = FMath::Max(X, A.X + A.Right[Y] + 1 + Gap - B.Left[Yb]);
				}
			}
		}
		return X;
	}

	// ------------------------------------------------------------------------------------------------
	// Painting it
	// ------------------------------------------------------------------------------------------------

	struct FPaint
	{
		float R = 0.f, G = 0.f, B = 0.f, A = 0.f;

		void Over(const FVector3f& C, float Alpha)
		{
			const float Na = Alpha + A * (1.f - Alpha);
			if (Na > 0.f)
			{
				const float T = Alpha / Na;
				R = FMath::Lerp(R, C.X, T);
				G = FMath::Lerp(G, C.Y, T);
				B = FMath::Lerp(B, C.Z, T);
			}
			A = Na;
		}

		FColor Color() const
		{
			auto Byte = [](float V) { return uint8(FMath::Clamp(FMath::RoundToInt32(V), 0, 255)); };
			return FColor(Byte(R), Byte(G), Byte(B), Byte(A * 255.f));
		}
	};

	/** Gold from the top of a letter (0) to its foot (1). */
	FVector3f GoldAt(float T)
	{
		const FVector3f Stops[] = { { 255.f, 243.f, 188.f }, { 255.f, 222.f, 112.f }, { 246.f, 190.f, 62.f }, { 220.f, 146.f, 38.f }, { 178.f, 98.f, 24.f } };
		const float P = FMath::Clamp(T, 0.f, 1.f) * 4.f;
		const int32 i = FMath::Min(FMath::FloorToInt32(P), 3);
		return FMath::Lerp(Stops[i], Stops[i + 1], P - i);
	}

	FArt Draw(const FString& Text, int32 K, EStyle Style)
	{
		const bool bGold = Style == EStyle::Gold;
		const float Cap = (bGold ? 8.f : 6.6f) * K;
		const float Small = bGold ? 0.82f : 0.8f; // small capitals
		const int32 Gap = FMath::Max(FMath::RoundToInt32((bGold ? 0.13f : 0.1f) * Cap), 2);
		const int32 Tuck = FMath::RoundToInt32(0.16f * Cap), Space = FMath::RoundToInt32(0.42f * Cap);

		TArray<FLetter> Letters;
		bool bSpace = false;
		int32 Width = 1;
		for (const TCHAR C : Text)
		{
			FLetter L = MakeLetter(FChar::ToUpper(C), FChar::IsLower(C) ? Cap * Small : Cap);
			if (L.InkR < 0)
			{
				bSpace = true;
				continue;
			}
			if (Letters.Num() == 0)
			{
				L.X = -L.InkL;
			}
			else
			{
				const FLetter& Prev = Letters.Last();
				L.X = bSpace ? Prev.X + Prev.InkR + Space - L.InkL : PlaceAfter(Prev, L, Gap, Tuck);
			}
			bSpace = false;
			Width = L.X + L.InkR + 1;
			Letters.Add(MoveTemp(L));
		}

		// The gold letters have an outline (T), stand out from the page (Depth) and cast a shadow on it.
		const float T = bGold ? FMath::Max(0.34f * K, 1.5f) : 0.f;
		const int32 Depth = bGold ? FMath::Max(FMath::RoundToInt32(0.55f * K), 2) : 0;
		const int32 Cast = bGold ? FMath::Max(FMath::RoundToInt32(0.25f * K), 1) : 0;
		const int32 Edge = FMath::CeilToInt32(T) + 1;
		const int32 Base = Edge + FMath::CeilToInt32(1.02f * Cap);
		FArt Art;
		Art.W = Width + 2 * Edge + Depth / 2 + 2 * Cast;
		Art.H = bGold ? Base + FMath::CeilToInt32(0.02f * Cap) + Depth + 2 * Cast + Edge : 9 * K;
		Art.Pixels.Init(FColor(0, 0, 0, 0), Art.W * Art.H);

		// Every letter on the line, and how far down its letter each pixel is.
		FMask Face(Art.W, Art.H), Down(Art.W, Art.H);
		for (const FLetter& L : Letters)
		{
			for (int32 Y = 0; Y < L.Mask.H; ++Y)
			{
				const int32 Ay = Y - L.Base + Base;
				for (int32 X = 0; X < L.Mask.W; ++X)
				{
					const int32 Ax = X + L.X + Edge;
					const float C = L.Mask.Get(X, Y);
					if (C > 0.f && Ax >= 0 && Ay >= 0 && Ax < Art.W && Ay < Art.H)
					{
						const int32 i = Ay * Art.W + Ax;
						Face.C[i] = FMath::Max(Face.C[i], C);
						Down.C[i] = 1.f + (Y + 0.5f - L.Base) / L.Cap;
					}
				}
			}
		}

		TArray<FPaint> Paint;
		Paint.Init(FPaint(), Art.W * Art.H);
		auto Lay = [&](const FMask& M, int32 Dx, int32 Dy, const FVector3f& Color, float Alpha)
		{
			for (int32 Y = 0; Y < Art.H; ++Y)
			{
				for (int32 X = 0; X < Art.W; ++X)
				{
					if (const float C = M.Get(X - Dx, Y - Dy); C > 0.f)
					{
						Paint[Y * Art.W + X].Over(Color, C * Alpha);
					}
				}
			}
		};

		if (bGold)
		{
			// The sides of the letters: the face drawn again and again, down and a little to the right.
			FMask Solid = Face;
			for (int32 d = 1; d <= Depth; ++d)
			{
				for (int32 Y = 0; Y < Art.H; ++Y)
				{
					for (int32 X = 0; X < Art.W; ++X)
					{
						float& S = Solid.C[Y * Art.W + X];
						S = FMath::Max(S, Face.Get(X - d / 2, Y - d));
					}
				}
			}
			const FMask Outline = Grow(Solid, T);
			const FVector3f Dark(34.f, 16.f, 8.f);
			Lay(Outline, 2 * Cast, 2 * Cast, FVector3f(40.f, 22.f, 8.f), 0.16f);
			Lay(Outline, Cast, Cast, FVector3f(40.f, 22.f, 8.f), 0.3f);
			Lay(Outline, 0, 0, Dark, 1.f);
			for (int32 d = Depth; d >= 1; --d)
			{
				Lay(Face, d / 2, d, FMath::Lerp(FVector3f(150.f, 44.f, 26.f), FVector3f(86.f, 20.f, 14.f), float(d) / Depth), 1.f);
			}
			// A dark line between the face and the sides.
			Lay(Grow(Face, FMath::Max(0.14f * K, 0.75f)), 0, 0, Dark, 1.f);
		}

		const int32 Bevel = FMath::Max(FMath::RoundToInt32(0.25f * K), 1);
		for (int32 Y = 0; Y < Art.H; ++Y)
		{
			for (int32 X = 0; X < Art.W; ++X)
			{
				const int32 i = Y * Art.W + X;
				if (Face.C[i] > 0.f)
				{
					FVector3f C;
					if (bGold)
					{
						// Carved: the edges towards the light are bright, the others dark.
						float Lit = 0.f, Shade = 0.f;
						for (int32 b = 1; b <= Bevel; ++b)
						{
							Lit += (1.f - Face.Get(X - b, Y - b)) / Bevel;
							Shade += (1.f - Face.Get(X + b, Y + b)) / Bevel;
						}
						C = FMath::Lerp(GoldAt(Down.C[i]), FVector3f(255.f, 252.f, 226.f), FMath::Clamp(Lit, 0.f, 1.f) * 0.8f);
						C = FMath::Lerp(C, FVector3f(128.f, 66.f, 14.f), FMath::Clamp(Shade, 0.f, 1.f) * 0.6f);
					}
					else
					{
						C = FMath::Lerp(FVector3f(166.f, 34.f, 24.f), FVector3f(120.f, 20.f, 16.f), FMath::Clamp(Down.C[i], 0.f, 1.f));
					}
					Paint[i].Over(C, Face.C[i]);
				}
				Art.Pixels[i] = Paint[i].Color();
			}
		}
		return Art;
	}
}
