// The sailing test run, in three parts that can run side by side, each a minute or two:
//  -OceanWorldSailTest=Pier  boards a ship at the start village's pier, steps ashore and back, takes the helm with the
//                            real keys, casts off and comes alongside again;
//  -OceanWorldSailTest=Sea   a brigantine on each point of sailing, steering, then standing, walking and jumping on her
//                            deck while she sails;
//  -OceanWorldSailTest=Gale  one of each kind in a gale with the player on deck, then anchoring, and rowing a boat.
// Logs what it measured ("Sail test: PASS/FAIL ..."), saves a few pictures into Screenshots/OceanSail, and quits.

#include "ProceduralOceanWorld.h"
#include "OceanShips.h"
#include "OceanWeather.h"
#include "ProcWorldGenerator.h"

#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanSailTest, Log, All);

namespace
{
	/** The points of sailing tried (degrees between the bow and the wind): before it, on the quarter, abeam, close-hauled, in irons. */
	const double PointsOff[] = { 178.0, 135.0, 90.0, 66.0, 10.0 };

	/** Where the test is, and what it is measuring. */
	struct FSailTest
	{
		int32 Step = 0;
		double Since = 0.0;
		int32 Tries = 0;
		double SeaAt = -1.0;
		TWeakObjectPtr<AOceanShip> Ship, Boat;
		TArray<TWeakObjectPtr<AOceanShip>> Fleet;
		FVector LocalWas = FVector::ZeroVector, Berth = FVector::ZeroVector, Sea = FVector::ZeroVector;
		TArray<FKey> Down;
		FVector2D PitchRange[8], RollRange[8], HeaveRange[8];
		int32 Ticks = 0, OffDeck = 0;
		double YawWas = 0.0;
		int32 Passed = 0, Failed = 0;

		void Check(bool bOk, const FString& What)
		{
			(bOk ? Passed : Failed)++;
			UE_LOG(LogOceanSailTest, Display, TEXT("Sail test: %s %s"), bOk ? TEXT("PASS") : TEXT("FAIL"), *What);
		}
		void Next(double Now, int32 To = -1)
		{
			Step = To >= 0 ? To : Step + 1;
			Since = Now;
			Tries = 0;
		}
	};
	FSailTest GSail;

	void Key(APlayerController* PC, const FKey& K, bool bPress)
	{
		FViewport* View = (GEngine && GEngine->GameViewport) ? GEngine->GameViewport->Viewport : nullptr;
		PC->InputKey(FInputKeyEventArgs(View, FInputDeviceId::CreateFromInternalId(0), K, bPress ? IE_Pressed : IE_Released, uint64(0)));
	}
	/** Pressed now, let go at the next tick. */
	void Tap(APlayerController* PC, const FKey& K)
	{
		Key(PC, K, true);
		GSail.Down.Add(K);
	}
	void Hold(APlayerController* PC, const FKey& K, bool bHold)
	{
		if (PC->IsInputKeyDown(K) != bHold)
		{
			Key(PC, K, bHold);
		}
	}
	void Shot(const TCHAR* Name)
	{
		FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("Screenshots/OceanSail") / Name + TEXT(".png"), true, false);
	}
	const AOceanShip* DeckUnder(const ACharacter* Char)
	{
		const UCharacterMovementComponent* Move = Char->GetCharacterMovement();
		const UPrimitiveComponent* Base = Move ? Cast<UPrimitiveComponent>(Move->GetMovementBaseObject()) : nullptr;
		return Base ? Cast<AOceanShip>(Base->GetOwner()) : nullptr;
	}
}

void AProceduralOceanWorld::UpdateSailTest()
{
	static const FString Part = []()
	{
		FString Which;
		FParse::Value(FCommandLine::Get(), TEXT("OceanWorldSailTest="), Which);
		return Which;
	}();
	APlayerController* PC = !Part.IsEmpty() && GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	if (!Char || !Weather || !Generator.IsValid())
	{
		return;
	}
	FSailTest& T = GSail;
	const double Now = GetWorld()->GetTimeSeconds();
	const double In = Now - T.Since;
	for (const FKey& K : T.Down)
	{
		Key(PC, K, false);
	}
	T.Down.Reset();
	const double HalfHeight = Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const FVector Feet = Char->GetActorLocation() - FVector(0.0, 0.0, HalfHeight);
	AOceanShip* Ship = T.Ship.Get();
	if (T.Step > 0 && T.Step != 10 && T.Step < 100 && !Ship)
	{
		T.Check(false, FString::Printf(TEXT("the ship is gone at step %d"), T.Step));
		T.Step = 100;
	}
	const FVector Local = Ship ? Ship->GetActorTransform().InverseTransformPosition(Feet) : Feet;
	const FString Name = Ship ? Ship->GetSpec().Name : FString();
	auto Put = [&](const FVector& At)
	{
		// (A place on the ship, by her own frame.)
		Char->GetCharacterMovement()->StopMovementImmediately();
		Char->TeleportTo(Ship->GetActorTransform().TransformPosition(At + FVector(0.0, 0.0, HalfHeight + 8.0)), FRotator(0.0, Ship->GetHeading(), 0.0));
		Char->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
		PC->SetControlRotation(FRotator(-10.0, Ship->GetHeading(), 0.0));
	};
	// (A pier's deck, or the like, beside a tied-up ship.)
	auto HasPier = [&](const AOceanShip* Tied)
	{
		for (const double Side : { -1.0, 1.0 })
		{
			const FVector P = Tied->GetActorLocation() + FRotator(0.0, Tied->GetHeading(), 0.0).RotateVector(FVector(0.0, Side * (Tied->GetSpec().BeamM * 50.0 + 150.0), 0.0));
			FHitResult Hit;
			FCollisionQueryParams Q(SCENE_QUERY_STAT(OceanSailTestPier), false, Tied);
			if (GetWorld()->LineTraceSingleByObjectType(Hit, P + FVector(0.0, 0.0, 700.0), P, FCollisionObjectQueryParams(ECC_WorldStatic), Q) && Hit.ImpactPoint.Z > Weather->GetTideZ() + 60.0)
			{
				return true;
			}
		}
		return false;
	};
	auto PutOut = [&](EOceanShipType Kind, const FVector& At, double ShipYaw)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AOceanShip* New = GetWorld()->SpawnActor<AOceanShip>(At, FRotator(0.0, ShipYaw, 0.0), Params);
		if (New)
		{
			New->SetShipType(Kind);
		}
		return New;
	};

	switch (T.Step)
	{
	case 0: // The world comes up, and the village's boats are put out.
		if (Part != TEXT("Pier"))
		{
			if (In > 12.0)
			{
				T.Next(Now, 10);
			}
			break;
		}
		if (In > 15.0)
		{
			double Best = 1e30;
			for (const FMooredShip& M : MooredShips)
			{
				// (One tied up at a pier, not a boat drawn up on the beach.)
				const double D = M.Ship.IsValid() ? FVector::Dist2D(M.Ship->GetActorLocation(), Feet) + (HasPier(M.Ship.Get()) ? 0.0 : 1e7) : 1e30;
				if (!M.bAnchored && D < Best)
				{
					Best = D;
					T.Ship = M.Ship;
				}
			}
			if (T.Ship.IsValid() || In > 90.0)
			{
				T.Check(T.Ship.IsValid(), FString::Printf(TEXT("a ship tied up at the pier near the start (%d moored)"), MooredShips.Num()));
				if (T.Ship.IsValid())
				{
					T.Berth = T.Ship->GetActorLocation();
					BoardShip(T.Ship.Get());
				}
				T.Next(Now, T.Ship.IsValid() ? 1 : 100);
			}
		}
		break;
	case 1: // Aboard her; to the rail on one side, then the other, and E across to the pier.
		if (In > 3.0)
		{
			T.Check(DeckUnder(Char) == Ship, FString::Printf(TEXT("standing aboard the moored %s (feet %.0f cm above her waterline)"), *Name, Local.Z));
			Shot(TEXT("S1_Moored"));
			T.Next(Now);
		}
		break;
	case 2:
		if (In > 1.0)
		{
			static const double Alongs[] = { 0.0, 0.15, -0.15 };
			const double Side = (T.Tries % 2) ? -1.0 : 1.0;
			Put(FVector(Ship->GetSpec().LengthM * 100.0 * Alongs[(T.Tries / 2) % 3], Side * (Ship->GetSpec().BeamM * 50.0 - 110.0), Local.Z + 40.0));
			PC->SetControlRotation(FRotator(-10.0, Ship->GetHeading() + Side * 90.0, 0.0));
			const int32 Was = T.Tries + 1;
			T.Next(Now);
			T.Tries = Was;
		}
		break;
	case 3:
		if (In > 1.5)
		{
			Tap(PC, EKeys::E);
			const int32 Was = T.Tries;
			T.Next(Now);
			T.Tries = Was;
		}
		break;
	case 4:
		if (In > 1.5)
		{
			const bool bAshore = DeckUnder(Char) != Ship && Char->GetCharacterMovement()->MovementMode == MOVE_Walking && Feet.Z > Weather->GetTideZ() + 20.0;
			if (!bAshore && T.Tries < 6)
			{
				if (DeckUnder(Char) != Ship)
				{
					BoardShip(Ship);
				}
				const int32 Was = T.Tries;
				T.Next(Now, 2);
				T.Tries = Was;
				break;
			}
			T.Check(bAshore, FString::Printf(TEXT("E at the rail steps across to the pier (try %d; feet %.0f cm above the tide)"), T.Tries, Feet.Z - Weather->GetTideZ()));
			Shot(TEXT("S2_Pier"));
			if (bAshore)
			{
				Tap(PC, EKeys::E);
			}
			else
			{
				BoardShip(Ship);
			}
			T.Next(Now);
		}
		break;
	case 5: // And back aboard; to the helm.
		if (In > 2.5)
		{
			T.Check(DeckUnder(Char) == Ship, TEXT("E on the pier climbs aboard again"));
			Put(Ship->GetHelmSpot());
			T.Next(Now);
		}
		break;
	case 6:
		if (In > 1.5)
		{
			T.Check(DeckUnder(Char) == Ship, FString::Printf(TEXT("standing at the %s's helm (%.0f cm from the spot)"), *Name, FVector::Dist2D(Local, Ship->GetHelmSpot())));
			Tap(PC, EKeys::E);
			T.Next(Now);
		}
		break;
	case 7: // Cast off, and alongside again with R.
		if (In > 1.5)
		{
			T.Check(bAtHelm && PlayerShip.Get() == Ship && Ship->IsAlongside(), TEXT("E takes the helm, still tied up"));
			Shot(TEXT("S3_HelmAtPier"));
			Tap(PC, EKeys::R);
			T.Next(Now);
		}
		break;
	case 8:
		if (In > 2.0)
		{
			T.Check(!Ship->IsAlongside(), TEXT("R casts off"));
			Tap(PC, EKeys::R);
			T.Next(Now);
		}
		break;
	case 9:
		if (In > 12.0)
		{
			T.Check(Ship->IsAlongside(), FString::Printf(TEXT("R comes alongside again (%.1f m from her berth)"), FVector::Dist2D(Ship->GetActorLocation(), T.Berth) / 100.0));
			T.Next(Now, 100);
		}
		break;
	case 10: // Out to sea, on a brigantine.
		if (In > 1.5)
		{
			float SpawnYaw = 0.f;
			const FVector Spawn = Generator->FindSpawnPoint(SpawnYaw);
			const FVector Out = FRotator(0.f, SpawnYaw, 0.f).Vector();
			for (double Away = 200000.0; Away < 3000000.0; Away += 25000.0)
			{
				const FVector P = Spawn + Out * Away;
				bool bDeep = Generator->GetHeight(P.X, P.Y) < -2500.0;
				for (int32 k = 0; k < 8 && bDeep; ++k)
				{
					const FVector Q = P + FRotator(0.f, k * 45.f, 0.f).Vector() * 150000.0;
					bDeep = Generator->GetHeight(Q.X, Q.Y) < -1200.0;
				}
				if (bDeep)
				{
					T.Sea = FVector(P.X, P.Y, 0.0);
					break;
				}
			}
			Weather->SetWeather(EOceanWeather::Fair, true);
			T.Ship = PutOut(EOceanShipType::Brigantine, T.Sea, Weather->GetWindToYaw() + 45.0);
			T.Next(Now);
		}
		break;
	case 11:
		if (In > 1.0 && T.Tries == 0)
		{
			T.Tries = 1;
			BoardShip(Ship);
		}
		if (In > 10.0)
		{
			T.Check(DeckUnder(Char) == Ship, FString::Printf(TEXT("aboard the %s at sea"), *Name));
			if (Part == TEXT("Gale"))
			{
				// The gale, with one of each kind round her.
				Weather->SetWeather(EOceanWeather::Storm, true);
				for (int32 i = 0; i < int32(EOceanShipType::Count); ++i)
				{
					T.Fleet.Add(PutOut(EOceanShipType(i), T.Sea + FRotator(0.0, i * 51.0, 0.0).Vector() * 14000.0, Weather->GetWindToYaw() + 60.0));
				}
				T.Next(Now, 35);
				break;
			}
			Put(Ship->GetHelmSpot());
			T.Next(Now);
		}
		break;
	case 12:
		if (In > 1.5)
		{
			Tap(PC, EKeys::E);
			T.Next(Now);
		}
		break;
	case 13:
		if (In > 1.0 && T.Tries == 0)
		{
			T.Tries = 1;
			T.Check(bAtHelm, TEXT("E takes the helm at sea"));
			Ship->GetOrders().Sail = 0;
			Tap(PC, EKeys::W);
		}
		if (In > 2.0 && T.Tries == 1)
		{
			T.Tries = 2;
			Tap(PC, EKeys::W);
		}
		if (In > 3.0)
		{
			T.Check(Ship->GetSailSet() == 2, TEXT("W twice sets all sail"));
			T.Next(Now, 20);
		}
		break;
	case 20: // One ship on each point of sailing, all at once; the player's own steered meanwhile, hard over to starboard.
		if (T.Fleet.Num() == 0)
		{
			for (int32 i = 0; i < UE_ARRAY_COUNT(PointsOff); ++i)
			{
				const double Heading = Weather->GetWindToYaw() + 180.0 - PointsOff[i];
				AOceanShip* One = PutOut(EOceanShipType::Brigantine, T.Sea + FVector(0.0, (i + 1) * 20000.0, 0.0), Heading);
				if (One)
				{
					One->StartSailing(Weather);
					One->GetOrders().Sail = 2;
				}
				T.Fleet.Add(One);
			}
			T.YawWas = Ship->GetHeading();
			Hold(PC, EKeys::D, true);
		}
		if (In > 12.0 && T.Tries == 0)
		{
			T.Tries = 1;
			Hold(PC, EKeys::D, false);
			const double Turned = FMath::FindDeltaAngleDegrees(T.YawWas, Ship->GetHeading());
			T.Check(Turned > 5.0 && Turned < 120.0, FString::Printf(TEXT("D held 12 s turns her %.0f deg to starboard (%.1f deg/s now)"), Turned, Ship->GetTurnRate()));
			Shot(TEXT("S4_Helm"));
		}
		if (In > 45.0)
		{
			double Knots[UE_ARRAY_COUNT(PointsOff)] = {};
			for (int32 i = 0; i < T.Fleet.Num(); ++i)
			{
				if (const AOceanShip* One = T.Fleet[i].Get())
				{
					Knots[i] = One->GetSpeed() / 51.44;
					UE_LOG(LogOceanSailTest, Display, TEXT("Sail test: wind %.0f deg off her bow (put at %.0f): %.1f knots of her %.0f, wind felt %.1f m/s, heel %.1f"), One->GetWindOffBow(), PointsOff[i],
						Knots[i], One->GetSpec().TopSpeedKnots, One->GetWindSpeed(), One->GetActorRotation().Roll);
				}
			}
			T.Check(Knots[1] > Knots[0] && Knots[1] > Knots[2] && Knots[2] > Knots[3] && Knots[3] > Knots[4], TEXT("fastest on the quarter, slower on the beam, slower still close-hauled"));
			T.Check(Knots[4] < 0.1 * Ship->GetSpec().TopSpeedKnots, TEXT("she stalls head to wind"));
			Tap(PC, EKeys::E);
			T.Next(Now, 31);
		}
		break;
	case 31:
		if (In > 2.0)
		{
			T.Check(!bAtHelm && DeckUnder(Char) == Ship, FString::Printf(TEXT("E leaves the helm, standing on deck at %.1f knots"), Ship->GetSpeed() / 51.44));
			T.LocalWas = Local;
			T.Next(Now);
		}
		break;
	case 32:
		if (In > 10.0)
		{
			T.Check(DeckUnder(Char) == Ship && FVector::Dist(Local, T.LocalWas) < 25.0, FString::Printf(TEXT("standing still she carries the player with her (%.1f cm off in 10 s)"), FVector::Dist(Local, T.LocalWas)));
			T.LocalWas = Local;
			T.Next(Now);
		}
		break;
	case 33: // Walking forward up the deck beside the wheel.
		Char->AddMovementInput(FRotator(0.0, Ship->GetHeading() + (In < 0.7 ? 80.0 : 0.0), 0.0).Vector(), 1.f);
		if (In > 2.2)
		{
			T.Check(DeckUnder(Char) == Ship, FString::Printf(TEXT("walking on the moving deck (%.1f m forward, %.1f m across)"), (Local.X - T.LocalWas.X) / 100.0, (Local.Y - T.LocalWas.Y) / 100.0));
			Shot(TEXT("S6_OnDeck"));
			T.Next(Now);
		}
		break;
	case 34:
		if (In > 1.0 && T.Tries == 0)
		{
			T.Tries = 1;
			T.LocalWas = Local;
			Char->Jump();
		}
		if (In > 3.5)
		{
			Char->StopJumping();
			T.Check(DeckUnder(Char) == Ship && FVector::Dist2D(Local, T.LocalWas) < 40.0, FString::Printf(TEXT("a jump lands back where it began (%.0f cm off)"), FVector::Dist2D(Local, T.LocalWas)));
			T.Next(Now, 50);
		}
		break;
	case 50: // Over the side, where her stern is narrower than she is amidships: into the sea, not through it.
		if (T.Tries == 0)
		{
			T.Tries = 1;
			Put(FVector(Ship->GetSpec().LengthM * -49.0, Ship->GetSpec().BeamM * 47.0, Ship->GetSpec().FreeboardM * 100.0 + 60.0));
		}
		else if (T.SeaAt < 0.0 && Char->GetCharacterMovement()->MovementMode == MOVE_Swimming)
		{
			T.SeaAt = FMath::Max(Weather->GetSurfaceAt(Feet.X, Feet.Y) - Feet.Z, 0.0);
		}
		if (In > 5.0)
		{
			T.Check(Char->GetCharacterMovement()->MovementMode == MOVE_Swimming && T.SeaAt >= 0.0 && T.SeaAt < 250.0, FString::Printf(TEXT("over the side the sea catches the player (movement %d, feet %.0f cm under when they began to swim)"),
				int32(Char->GetCharacterMovement()->MovementMode.GetValue()), T.SeaAt));
			T.Next(Now, 100);
		}
		break;
	case 35:
		if (In < 10.0)
		{
			for (int32 i = 0; i < 8; ++i)
			{
				T.PitchRange[i] = T.RollRange[i] = T.HeaveRange[i] = FVector2D(1e9, -1e9);
			}
			break;
		}
		for (int32 i = 0; i < T.Fleet.Num(); ++i)
		{
			if (const AOceanShip* F = T.Fleet[i].Get())
			{
				auto Grow = [](FVector2D& R, double V) { R.X = FMath::Min(R.X, V); R.Y = FMath::Max(R.Y, V); };
				Grow(T.PitchRange[i], F->GetActorRotation().Pitch);
				Grow(T.RollRange[i], F->GetActorRotation().Roll);
				Grow(T.HeaveRange[i], F->GetActorLocation().Z);
			}
		}
		++T.Ticks;
		if (DeckUnder(Char) != Ship)
		{
			++T.OffDeck;
			if (T.OffDeck % 20 == 1)
			{
				UE_LOG(LogOceanSailTest, Display, TEXT("Sail test: off the deck: movement %d, feet %.0f, %.0f, %.0f in her frame, the sea %.0f above them"), int32(Char->GetCharacterMovement()->MovementMode.GetValue()),
					Local.X, Local.Y, Local.Z, Weather->GetSurfaceAt(Feet.X, Feet.Y) - Feet.Z);
			}
		}
		if (In > 40.0)
		{
			for (int32 i = 0; i < T.Fleet.Num(); ++i)
			{
				UE_LOG(LogOceanSailTest, Display, TEXT("Sail test: %s in the gale: pitch %.1f..%.1f, roll %.1f..%.1f, heave %.0f..%.0f cm (waves %.1f m)"), *OceanShips::Spec(EOceanShipType(i)).Name,
					T.PitchRange[i].X, T.PitchRange[i].Y, T.RollRange[i].X, T.RollRange[i].Y, T.HeaveRange[i].X, T.HeaveRange[i].Y, Weather->GetWaveHeightM());
			}
			{
				double Most = 0.0;
				for (int32 i = 0; i < T.Fleet.Num(); ++i)
				{
					Most = FMath::Max3(Most, -T.RollRange[i].X, T.RollRange[i].Y);
				}
				T.Check(Most > 8.0 && Most < 30.0, FString::Printf(TEXT("they roll hard but not wildly (%.0f deg at most)"), Most));
			}
			T.Check(DeckUnder(Char) == Ship && T.OffDeck * 25 < T.Ticks, FString::Printf(TEXT("still aboard after 30 s of the gale (off the deck %d of %d ticks)"), T.OffDeck, T.Ticks));
			Put(Ship->GetHelmSpot());
			T.Next(Now);
		}
		break;
	case 36:
		if (In > 1.5)
		{
			Tap(PC, EKeys::E);
			T.Next(Now);
		}
		break;
	case 37:
		if (In > 1.0 && T.Tries == 0)
		{
			T.Tries = 1;
			T.Check(bAtHelm, TEXT("E takes the helm in the gale"));
			Shot(TEXT("S7_Gale"));
			Tap(PC, EKeys::Q);
		}
		if (In > 25.0)
		{
			T.Check(FMath::Abs(Ship->GetSpeed()) < 30.0 && Ship->GetSailSet() == 0, FString::Printf(TEXT("Q anchors her: %.2f knots, wind %.0f deg off her bow"), Ship->GetSpeed() / 51.44, Ship->GetWindOffBow()));
			Shot(TEXT("S8_Anchored"));
			Tap(PC, EKeys::E);
			Weather->SetWeather(EOceanWeather::Fair, true);
			T.Next(Now);
		}
		break;
	case 38: // A rowing boat.
		if (In > 3.0)
		{
			T.Boat = T.Fleet.IsValidIndex(int32(EOceanShipType::Rowboat)) ? T.Fleet[int32(EOceanShipType::Rowboat)] : nullptr;
			T.Ship = T.Boat;
			if (T.Boat.IsValid())
			{
				BoardShip(T.Boat.Get());
			}
			T.Next(Now);
		}
		break;
	case 39:
		if (In > 3.0)
		{
			T.Check(DeckUnder(Char) == Ship, TEXT("aboard the rowing boat"));
			Put(Ship->GetHelmSpot());
			T.Next(Now);
		}
		break;
	case 40:
		if (In > 1.5)
		{
			Tap(PC, EKeys::E);
			T.Next(Now);
		}
		break;
	case 41:
		if (In > 1.0 && T.Tries == 0)
		{
			T.Tries = 1;
			T.Check(bAtHelm && PlayerShip.Get() == Ship, TEXT("E takes her tiller"));
			Ship->GetOrders().Sail = 1;
			Tap(PC, EKeys::W);
		}
		if (In > 12.0)
		{
			T.Check(Ship->GetSpeed() > 50.0, FString::Printf(TEXT("W rows her: %.1f knots"), Ship->GetSpeed() / 51.44));
			Shot(TEXT("S9_Rowboat"));
			T.Next(Now, 100);
		}
		break;
	default:
		if (In > 2.0 && T.Step == 100)
		{
			T.Step = 101;
			UE_LOG(LogOceanSailTest, Display, TEXT("Sail test finished: %d passed, %d failed"), T.Passed, T.Failed);
			PC->ConsoleCommand(TEXT("quit"));
		}
		break;
	}
}
