#include "ProcTerrainTour.h"
#include "ProcLandTiles.h"
#include "ProcWorldGenerator.h"

DEFINE_LOG_CATEGORY_STATIC(LogProcTerrainTour, Log, All);

namespace ProcTerrainTour
{
	static FRotator LookAt(const FVector& From, const FVector& To)
	{
		return (To - From).Rotation();
	}

	TArray<FStop> Stops(const FProcWorldGenerator& Gen, const FVector& Spawn)
	{
		TArray<FStop> Out;
		const FProcLandTiles* LT = Gen.GetLandTiles();
		if (!LT)
		{
			return Out;
		}
		const double Sx = Spawn.X * 0.01, Sy = Spawn.Y * 0.01; // m
		auto Ground = [&](double Xm, double Ym) { return Gen.GetHeight(Xm * 100.0, Ym * 100.0); }; // cm
		// The river stretches and lakes of the tiles within 25 km.
		struct FSegAt { FProcRiverSeg S; double X0, Y0; double Dist; };
		TArray<FSegAt> Segs;
		struct FLake { double X = 0, Y = 0, Level = 0; int32 Count = 0; double Dist = 0; };
		TMap<int32, FLake> Lakes;
		const FIntPoint A = FProcLandTiles::TileOf(Sx - 25000.0, Sy - 25000.0), B = FProcLandTiles::TileOf(Sx + 25000.0, Sy + 25000.0);
		for (int32 Ty = A.Y; Ty <= B.Y; ++Ty)
		{
			for (int32 Tx = A.X; Tx <= B.X; ++Tx)
			{
				TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> T = LT->GetTile(FIntPoint(Tx, Ty), 3);
				for (int32 Si : T->OwnSegs)
				{
					const FProcRiverSeg& S = T->Segs[Si];
					const double X = T->X0 + S.P[2].X, Y = T->Y0 + S.P[2].Y;
					Segs.Add({ S, T->X0, T->Y0, FMath::Sqrt(FMath::Square(X - Sx) + FMath::Square(Y - Sy)) });
				}
				for (int32 j = FProcLandTiles::MacPad; j < FProcLandTiles::MacPad + FProcLandTiles::TileNodes; ++j)
				{
					for (int32 i = FProcLandTiles::MacPad; i < FProcLandTiles::MacPad + FProcLandTiles::TileNodes; ++i)
					{
						const int32 k = j * FProcLandTiles::MacN + i;
						if (T->LakeMask[k] > 0.f)
						{
							// (Lakes told apart by their level.)
							FLake& L = Lakes.FindOrAdd(FMath::RoundToInt32(T->LakeLevel[k] * 100.f));
							L.X += T->X0 + (i - FProcLandTiles::MacPad + 0.5) * FProcLandTiles::NodeM;
							L.Y += T->Y0 + (j - FProcLandTiles::MacPad + 0.5) * FProcLandTiles::NodeM;
							L.Level = T->LakeLevel[k];
							L.Count++;
						}
					}
				}
			}
		}
		UE_LOG(LogProcTerrainTour, Display, TEXT("Terrain tour: %d river stretches and %d lakes within 25 km of the start"), Segs.Num(), Lakes.Num());

		// A river near its mouth: the widest within 25 km that runs into the sea, seen from upstream on one bank.
		{
			const FSegAt* Best = nullptr;
			for (const FSegAt& S : Segs)
			{
				if ((S.S.Flags & FProcRiverSeg::FlagIntoSea) && (!Best || S.S.Width > Best->S.Width))
				{
					Best = &S;
				}
			}
			if (Best)
			{
				const FVector2D P0(Best->X0 + Best->S.P[0].X, Best->Y0 + Best->S.P[0].Y), P4(Best->X0 + Best->S.P[4].X, Best->Y0 + Best->S.P[4].Y);
				const FVector2D Dir = (P4 - P0).GetSafeNormal(), Left(-Dir.Y, Dir.X);
				const FVector2D C = P0 - Dir * 140.0 + Left * (Best->S.Width + 25.0);
				const FVector Cam(C.X * 100.0, C.Y * 100.0, FMath::Max(Ground(C.X, C.Y), 0.0) + 2500.0);
				Out.Add({ TEXT("R0_RiverMouth"), Cam, LookAt(Cam, FVector(P4.X * 100.0, P4.Y * 100.0, 0.0)) });
				UE_LOG(LogProcTerrainTour, Display, TEXT("Terrain tour: river mouth %.0f m wide (%.0f km2) at %.1f, %.1f km"), Best->S.Width, Best->S.AreaKm2, P4.X / 1000.0, P4.Y / 1000.0);
			}
		}
		// A stream (2 to 5 m wide) in the hills, from its bank, looking downstream.
		{
			const FSegAt* Best = nullptr;
			for (const FSegAt& S : Segs)
			{
				const double Fall = S.S.Wl[0] - S.S.Wl[4];
				if (S.S.Width > 2.f && S.S.Width < 5.f && S.S.Wl[0] > 20.f && Fall > 0.5 && !(S.S.Flags & FProcRiverSeg::FlagIntoLake) && (!Best || S.Dist < Best->Dist)
					&& Gen.Sample((S.X0 + S.S.P[0].X) * 100.0, (S.Y0 + S.S.P[0].Y) * 100.0).Weight(EProcBiome::Desert) < 0.2f)
				{
					Best = &S;
				}
			}
			if (Best)
			{
				const FVector2D P0(Best->X0 + Best->S.P[0].X, Best->Y0 + Best->S.P[0].Y), P4(Best->X0 + Best->S.P[4].X, Best->Y0 + Best->S.P[4].Y);
				const FVector2D Dir = (P4 - P0).GetSafeNormal(), Left(-Dir.Y, Dir.X);
				const FVector2D C = P0 - Dir * 12.0 + Left * (Best->S.Width * 0.5 + 6.0);
				const FVector Cam(C.X * 100.0, C.Y * 100.0, Ground(C.X, C.Y) + 220.0);
				Out.Add({ TEXT("R1_Stream"), Cam, LookAt(Cam, FVector(P4.X * 100.0, P4.Y * 100.0, Best->S.Wl[4] * 100.0)) });
				UE_LOG(LogProcTerrainTour, Display, TEXT("Terrain tour: stream %.1f m wide at %.1f, %.1f km, water %.1f m"), Best->S.Width, P0.X / 1000.0, P0.Y / 1000.0, Best->S.Wl[0]);
			}
		}
		// The biggest lake, from its shore.
		{
			const FLake* Best = nullptr;
			for (const TPair<int32, FLake>& P : Lakes)
			{
				if (!Best || P.Value.Count > Best->Count)
				{
					Best = &P.Value;
				}
			}
			if (Best)
			{
				const FVector2D Mid(Best->X / Best->Count, Best->Y / Best->Count);
				// Out from the middle until the ground is over the water, then a little further.
				const double R = FMath::Sqrt(Best->Count / PI) * FProcLandTiles::NodeM;
				FVector2D Shore = Mid + FVector2D(R + 60.0, 0.0);
				for (double D = 0.0; D < R * 3.0 + 300.0; D += 10.0)
				{
					const FVector2D Q = Mid + FVector2D(-0.6, 0.8) * D;
					if (Ground(Q.X, Q.Y) > (Best->Level + 0.5) * 100.0)
					{
						Shore = Q + FVector2D(-0.6, 0.8) * 40.0;
						break;
					}
				}
				const FVector Cam(Shore.X * 100.0, Shore.Y * 100.0, Ground(Shore.X, Shore.Y) + 300.0);
				Out.Add({ TEXT("R2_Lake"), Cam, LookAt(Cam, FVector(Mid.X * 100.0, Mid.Y * 100.0, Best->Level * 100.0)) });
				UE_LOG(LogProcTerrainTour, Display, TEXT("Terrain tour: lake of %.2f km2 at %.1f, %.1f km, level %.1f m"), Best->Count * 0.01, Mid.X / 1000.0, Mid.Y / 1000.0, Best->Level);
			}
		}
		// A valley from the air: over a middling river well above the sea, looking down it.
		{
			const FSegAt* Best = nullptr;
			for (const FSegAt& S : Segs)
			{
				if (S.S.Width > 5.f && S.S.Wl[0] > 60.f && (!Best || S.Dist < Best->Dist))
				{
					Best = &S;
				}
			}
			if (Best)
			{
				const FVector2D P0(Best->X0 + Best->S.P[0].X, Best->Y0 + Best->S.P[0].Y), P4(Best->X0 + Best->S.P[4].X, Best->Y0 + Best->S.P[4].Y);
				const FVector2D Dir = (P4 - P0).GetSafeNormal();
				const FVector2D C = P0 - Dir * 600.0;
				const FVector Cam(C.X * 100.0, C.Y * 100.0, Best->S.Wl[0] * 100.0 + 35000.0);
				Out.Add({ TEXT("R3_Valley"), Cam, LookAt(Cam, FVector((P0 + Dir * 1200.0).X * 100.0, (P0 + Dir * 1200.0).Y * 100.0, Best->S.Wl[0] * 100.0 - 4000.0)) });
			}
		}
		// The hills: the nearest hill country, at eye height, and the same from 150 m up.
		{
			FVector2D Best(0, 0);
			double BestD = 1e30;
			for (double R = 1500.0; R < 20000.0 && BestD > 1e29; R += 500.0)
			{
				for (int32 k = 0; k < 48; ++k)
				{
					const double Ang = 2.0 * PI * k / 48.0;
					const FVector2D Q(Sx + R * FMath::Cos(Ang), Sy + R * FMath::Sin(Ang));
					const FProcWorldSample S = Gen.Sample(Q.X * 100.0, Q.Y * 100.0);
					if (S.Weight(EProcBiome::Hills) + S.Weight(EProcBiome::Forest) * S.HillCountry > 0.8f && S.HeightCm > 3000.0)
					{
						Best = Q;
						BestD = R;
						break;
					}
				}
			}
			if (BestD < 1e29)
			{
				const FVector2D Dir = (Best - FVector2D(Sx, Sy)).GetSafeNormal();
				const FVector Cam(Best.X * 100.0, Best.Y * 100.0, Ground(Best.X, Best.Y) + 220.0);
				Out.Add({ TEXT("R4_Hills"), Cam, FRotator(-2.f, float(FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X))), 0.f) });
				const FVector Up(Cam.X - Dir.X * 30000.0, Cam.Y - Dir.Y * 30000.0, Cam.Z + 15000.0);
				Out.Add({ TEXT("R5_HillsAir"), Up, FRotator(-12.f, float(FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X))), 0.f) });
			}
		}
		// Meanders from above: the nearest river at least 5 m wide in wide loops (an oxbow lake by it if there is one near),
		// looked down on from high enough to see a few loops.
		{
			const FSegAt* Best = nullptr;
			double BestScore = 1e30;
			for (const FSegAt& S : Segs)
			{
				if (S.S.Width >= 5.f && FMath::Min(S.S.Omega[0], S.S.Omega[1]) >= 1.4f)
				{
					// (An oxbow counts as 10 km nearer.)
					const double Score = S.Dist - (S.S.OxR > 0.f ? 10000.0 : 0.0);
					if (Score < BestScore)
					{
						Best = &S;
						BestScore = Score;
					}
				}
			}
			if (Best)
			{
				const FVector2D Mid(Best->X0 + Best->S.P[2].X, Best->Y0 + Best->S.P[2].Y), P0(Best->X0 + Best->S.P[0].X, Best->Y0 + Best->S.P[0].Y);
				const FVector2D Dir = (Mid - P0).GetSafeNormal();
				const double Up = FMath::Clamp(Best->S.Lambda[0] * 1.6, 120.0, 900.0);
				const FVector2D C = Mid - Dir * Up * 0.35;
				const FVector Cam(C.X * 100.0, C.Y * 100.0, Best->S.Wl[2] * 100.0 + Up * 100.0);
				Out.Add({ TEXT("R6_Meanders"), Cam, LookAt(Cam, FVector(Mid.X * 100.0, Mid.Y * 100.0, Best->S.Wl[2] * 100.0)) });
				UE_LOG(LogProcTerrainTour, Display, TEXT("Terrain tour: meanders on a river %.1f m wide at %.1f, %.1f km (wavelength %.0f m%s)"), Best->S.Width, Mid.X / 1000.0, Mid.Y / 1000.0, Best->S.Lambda[0],
					Best->S.OxR > 0.f ? TEXT(", oxbow lake beside it") : TEXT(""));
			}
		}
		return Out;
	}
}
