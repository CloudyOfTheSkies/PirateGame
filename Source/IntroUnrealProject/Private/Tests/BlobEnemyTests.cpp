//// Headless tests for ABlobEnemy. Run with:
////   UnrealEditor-Cmd.exe <project> -ExecCmds="Automation RunTests IntroUnrealProject.BlobEnemy; Quit" -nullrhi -unattended -nosound
//#include "Misc/AutomationTest.h"
//
//#if WITH_DEV_AUTOMATION_TESTS
//
//#include "BlobEnemy.h"
//#include "BlobSquishWave.h"
//#include "Components/SphereComponent.h"
//#include "Components/StaticMeshComponent.h"
//#include "Materials/MaterialInstanceDynamic.h"
//#include "Engine/Engine.h"
//#include "Engine/StaticMesh.h"
//#include "Engine/StaticMeshActor.h"
//#include "Engine/World.h"
//#include "GameFramework/DefaultPawn.h"
//#include "GameFramework/PlayerController.h"
//#include "GameFramework/WorldSettings.h"
//
//namespace BlobTest
//{
//	constexpr float Dt = 1.f / 60.f;
//
//	/** A throwaway game world with floors, an optional player and blobs, ticked by hand. */
//	struct FTestWorld
//	{
//		UWorld* World = nullptr;
//
//		FTestWorld()
//		{
//			World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("BlobTestWorld"));
//			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
//			Context.SetCurrentWorld(World);
//			World->InitializeActorsForPlay(FURL());
//			World->GetWorldSettings()->NotifyBeginPlay(); // actors spawned from now on get BeginPlay
//		}
//
//		~FTestWorld()
//		{
//			World->EndPlay(EEndPlayReason::Quit);
//			GEngine->DestroyWorldContext(World);
//			World->DestroyWorld(false);
//		}
//
//		/** A flat box whose top surface is at Center.Z. */
//		AStaticMeshActor* AddFloor(const FVector& Center, float SizeX, float SizeY)
//		{
//			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
//			FActorSpawnParameters Params;
//			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
//			AStaticMeshActor* Floor = World->SpawnActor<AStaticMeshActor>(Center - FVector(0.f, 0.f, 10.f), FRotator::ZeroRotator, Params);
//			UStaticMeshComponent* Mesh = Floor->GetStaticMeshComponent();
//			Mesh->SetMobility(EComponentMobility::Movable);
//			Mesh->SetStaticMesh(Cube);
//			Mesh->SetCollisionProfileName(TEXT("BlockAll"));
//			Floor->SetActorScale3D(FVector(SizeX / 100.f, SizeY / 100.f, 0.2f));
//			return Floor;
//		}
//
//		APawn* AddPlayer(const FVector& Location)
//		{
//			FActorSpawnParameters Params;
//			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
//			APlayerController* PC = World->SpawnActor<APlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
//			ADefaultPawn* Pawn = World->SpawnActor<ADefaultPawn>(Location, FRotator::ZeroRotator, Params);
//			Pawn->GetCollisionComponent()->SetGenerateOverlapEvents(true); // like the real character's capsule
//			PC->Possess(Pawn);
//			return Pawn;
//		}
//
//		ABlobEnemy* AddBlob(const FVector& Location, TFunctionRef<void(ABlobEnemy&)> Setup, const FRotator& Rotation = FRotator::ZeroRotator)
//		{
//			ABlobEnemy* Blob = World->SpawnActorDeferred<ABlobEnemy>(ABlobEnemy::StaticClass(), FTransform(Rotation, Location), nullptr, nullptr,
//				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
//			Setup(*Blob);
//			Blob->FinishSpawning(FTransform(Rotation, Location));
//			return Blob;
//		}
//
//		/** Ticks the world for Seconds, calling PerFrame after each tick. Stops early if PerFrame returns false. */
//		void Run(float Seconds, TFunctionRef<bool()> PerFrame)
//		{
//			const int32 Frames = FMath::CeilToInt(Seconds / Dt);
//			for (int32 i = 0; i < Frames; ++i)
//			{
//				++GFrameCounter; // tick functions only run once per engine frame
//				World->Tick(LEVELTICK_All, Dt);
//				if (!PerFrame())
//				{
//					return;
//				}
//			}
//		}
//	};
//
//	static float FeetZ(const ABlobEnemy* Blob) { return Blob->GetActorLocation().Z - Blob->BlobRadius; }
//}
//
//IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlobEnemyLookTest, "IntroUnrealProject.BlobEnemy.Look",
//	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
//bool FBlobEnemyLookTest::RunTest(const FString& Parameters)
//{
//	BlobTest::FTestWorld W;
//	W.AddFloor(FVector::ZeroVector, 3000.f, 3000.f);
//
//	TSet<uint32> DistinctColors;
//	for (int32 i = 0; i < 8; ++i)
//	{
//		ABlobEnemy* Blob = W.AddBlob(FVector(i * 200.f - 700.f, 0.f, 300.f), [](ABlobEnemy&) {});
//		const FLinearColor C = Blob->GetCurrentColor();
//		const float Max = FMath::Max3(C.R, C.G, C.B);
//		const float Min = FMath::Min3(C.R, C.G, C.B);
//		TestTrue(FString::Printf(TEXT("blob %d colour is bright (max channel %.2f)"), i, Max), Max >= 0.99f);
//		TestTrue(FString::Printf(TEXT("blob %d colour is saturated (min %.2f / max %.2f)"), i, Min, Max), Min <= 0.3f * Max);
//		DistinctColors.Add(C.ToFColor(true).DWColor());
//
//		// The colour must actually reach the body's material.
//		UMaterialInstanceDynamic* BodyMID = Cast<UMaterialInstanceDynamic>(Blob->GetBody()->GetMaterial(0));
//		if (TestNotNull(TEXT("body has a dynamic material"), BodyMID))
//		{
//			TArray<FMaterialParameterInfo> Infos;
//			TArray<FGuid> Ids;
//			BodyMID->GetAllVectorParameterInfo(Infos, Ids);
//			TestTrue(TEXT("body material has a Color parameter"), Infos.ContainsByPredicate([](const FMaterialParameterInfo& I) { return I.Name == TEXT("Color"); }));
//			TestTrue(TEXT("body material shows the blob's colour"), BodyMID->K2_GetVectorParameterValue(TEXT("Color")).Equals(C, 0.01f));
//		}
//		UMaterialInstanceDynamic* EyeMID = Cast<UMaterialInstanceDynamic>(Blob->GetEye(0)->GetMaterial(0));
//		const FLinearColor EyeColor = EyeMID ? EyeMID->K2_GetVectorParameterValue(TEXT("Color")) : FLinearColor::White;
//		const float EyeBrightest = FMath::Max3(EyeColor.R, EyeColor.G, EyeColor.B); // GetMax() would include alpha
//		TestTrue(FString::Printf(TEXT("eyes are dark (brightest channel %.3f)"), EyeBrightest), EyeMID && EyeBrightest < 0.05f);
//		TestTrue(TEXT("both eyes share the dark material"), EyeMID && Blob->GetEye(1)->GetMaterial(0) == EyeMID);
//
//		TestTrue(TEXT("body mesh"), Blob->GetBody()->GetStaticMesh() != nullptr);
//		TestTrue(TEXT("left eye mesh"), Blob->GetEye(0)->GetStaticMesh() != nullptr);
//		TestTrue(TEXT("right eye mesh"), Blob->GetEye(1)->GetStaticMesh() != nullptr);
//		TestTrue(TEXT("eyes are much smaller than the body"),
//			Blob->GetEye(0)->GetRelativeScale3D().X < Blob->GetBody()->GetRelativeScale3D().X * 0.3f);
//		TestTrue(TEXT("eyes sit on the front of the body"), Blob->GetEye(0)->GetRelativeLocation().X > Blob->BlobRadius * 0.6f);
//		TestTrue(TEXT("one eye left, one right"),
//			Blob->GetEye(0)->GetRelativeLocation().Y < 0.f && Blob->GetEye(1)->GetRelativeLocation().Y > 0.f);
//		TestTrue(FString::Printf(TEXT("settled onto the floor (feet z %.1f)"), BlobTest::FeetZ(Blob)), FMath::Abs(BlobTest::FeetZ(Blob)) < 1.f);
//	}
//	TestTrue(FString::Printf(TEXT("colours are random (%d distinct of 8)"), DistinctColors.Num()), DistinctColors.Num() >= 6);
//	return true;
//}
//
//IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlobEnemyWanderTest, "IntroUnrealProject.BlobEnemy.WanderAndAnimate",
//	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
//bool FBlobEnemyWanderTest::RunTest(const FString& Parameters)
//{
//	BlobTest::FTestWorld W;
//	W.AddFloor(FVector::ZeroVector, 4000.f, 4000.f);
//	W.AddPlayer(FVector(-1800.f, 0.f, 60.f)); // far away and behind: never seen
//
//	ABlobEnemy* Blob = W.AddBlob(FVector(0.f, 0.f, 200.f), [](ABlobEnemy&) {});
//	const FVector Home = Blob->GetActorLocation();
//	const FVector BaseEye = Blob->GetEye(0)->GetRelativeScale3D();
//
//	float MinSquashZ = 1.f, MaxStretchZ = 1.f, MinEyeOpen = 1.f, MaxFromHome = 0.f, LowestFeet = 1e9f, MaxAirZ = -1e9f;
//	bool bLeftWander = false;
//	W.Run(12.f, [&]() {
//		const float Z = Blob->GetSquashPivot()->GetRelativeScale3D().Z;
//		MinSquashZ = FMath::Min(MinSquashZ, Z);
//		MaxStretchZ = FMath::Max(MaxStretchZ, Z);
//		MinEyeOpen = FMath::Min(MinEyeOpen, Blob->GetEye(0)->GetRelativeScale3D().Z / BaseEye.Z);
//		MaxFromHome = FMath::Max(MaxFromHome, FVector::Dist2D(Blob->GetActorLocation(), Home));
//		LowestFeet = FMath::Min(LowestFeet, BlobTest::FeetZ(Blob));
//		MaxAirZ = FMath::Max(MaxAirZ, BlobTest::FeetZ(Blob));
//		bLeftWander |= Blob->GetBlobState() != EBlobState::Wander;
//		return true;
//	});
//
//	AddInfo(FString::Printf(TEXT("lands=%d squishes=%d maxFromHome=%.0f squashZ=%.2f stretchZ=%.2f eyeOpenMin=%.2f peak=%.0f"),
//		Blob->GetLandCount(), Blob->GetSquishPlayCount(), MaxFromHome, MinSquashZ, MaxStretchZ, MinEyeOpen, MaxAirZ));
//	TestFalse(TEXT("kept wandering (player never in view)"), bLeftWander);
//	TestTrue(TEXT("hopped several times"), Blob->GetLandCount() >= 6);
//	TestTrue(TEXT("squish on every take-off and landing"), Blob->GetSquishPlayCount() >= 2 * Blob->GetLandCount());
//	TestTrue(TEXT("actually wandered"), MaxFromHome > 100.f);
//	TestTrue(TEXT("stayed near home"), MaxFromHome <= Blob->WanderRadius + 200.f);
//	TestTrue(TEXT("left the ground when hopping"), MaxAirZ > 40.f);
//	TestTrue(TEXT("never sank into the floor"), LowestFeet > -1.f);
//	TestTrue(TEXT("squashes on landing"), MinSquashZ < 0.85f);
//	TestTrue(TEXT("stretches in the air"), MaxStretchZ > 1.12f);
//	TestTrue(TEXT("blinked (eyes squeezed shut)"), MinEyeOpen < 0.4f);
//	return true;
//}
//
//IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlobEnemySightTest, "IntroUnrealProject.BlobEnemy.FieldOfView",
//	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
//bool FBlobEnemySightTest::RunTest(const FString& Parameters)
//{
//	BlobTest::FTestWorld W;
//	W.AddFloor(FVector::ZeroVector, 4000.f, 4000.f);
//	APawn* Player = W.AddPlayer(FVector(-600.f, 0.f, 60.f)); // behind, in range, outside the view cone
//
//	ABlobEnemy* Blob = W.AddBlob(FVector(0.f, 0.f, 100.f), [](ABlobEnemy& B) { B.WanderRadius = 0.f; }); // hops in place, facing +X
//
//	bool bChasedEarly = false;
//	W.Run(3.f, [&]() { bChasedEarly |= Blob->GetBlobState() == EBlobState::Chase; return true; });
//	TestFalse(TEXT("does not see a player behind it"), bChasedEarly);
//
//	Player->SetActorLocation(FVector(900.f, 150.f, 60.f)); // in front
//	float SpottedAfter = -1.f, T = 0.f;
//	W.Run(1.f, [&]() { T += BlobTest::Dt; if (Blob->GetBlobState() == EBlobState::Chase) { SpottedAfter = T; return false; } return true; });
//	TestTrue(FString::Printf(TEXT("spots a player in front (after %.2fs)"), SpottedAfter), SpottedAfter >= 0.f);
//
//	Player->SetActorLocation(FVector(-5000.f, 0.f, 60.f)); // run far away
//	bool bGaveUp = false;
//	W.Run(2.f, [&]() { bGaveUp |= Blob->GetBlobState() == EBlobState::Wander; return !bGaveUp; });
//	TestTrue(TEXT("gives up when the player gets far away"), bGaveUp);
//
//	Player->SetActorLocation(Blob->GetActorLocation() - Blob->GetActorForwardVector() * 180.f + FVector(0.f, 0.f, 15.f)); // right behind it
//	bool bNoticed = false;
//	W.Run(0.5f, [&]() { bNoticed |= Blob->GetBlobState() == EBlobState::Chase; return !bNoticed; });
//	TestTrue(TEXT("notices a player right next to it even from behind"), bNoticed);
//	return true;
//}
//
//IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlobEnemyChaseTest, "IntroUnrealProject.BlobEnemy.ChaseAndTouch",
//	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
//bool FBlobEnemyChaseTest::RunTest(const FString& Parameters)
//{
//	BlobTest::FTestWorld W;
//	W.AddFloor(FVector::ZeroVector, 4000.f, 4000.f);
//	APawn* Player = W.AddPlayer(FVector(1000.f, 300.f, 60.f));
//
//	ABlobEnemy* Blob = W.AddBlob(FVector(0.f, 0.f, 100.f), [](ABlobEnemy&) {});
//	AActor* Touched = nullptr;
//	Blob->OnTouchedPlayerNative.AddLambda([&](ABlobEnemy*, AActor* Who) { Touched = Who; });
//
//	const float StartDist = FVector::Dist2D(Blob->GetActorLocation(), Player->GetActorLocation());
//	float T = 0.f;
//	W.Run(15.f, [&]() { T += BlobTest::Dt; return Touched == nullptr; });
//	AddInfo(FString::Printf(TEXT("touched after %.2fs from %.0fcm away; blob ended %.0fcm from player, state=%d, lands=%d"), T, StartDist,
//		FVector::Dist2D(Blob->GetActorLocation(), Player->GetActorLocation()), int32(Blob->GetBlobState()), Blob->GetLandCount()));
//	TestTrue(TEXT("chased and touched the player"), Touched == Player);
//	TestTrue(TEXT("faster than wandering (avg speed > 150cm/s)"), Touched && StartDist / T > 150.f);
//	return true;
//}
//
//IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlobEnemyStartChaseTest, "IntroUnrealProject.BlobEnemy.StartChasing",
//	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
//bool FBlobEnemyStartChaseTest::RunTest(const FString& Parameters)
//{
//	BlobTest::FTestWorld W;
//	W.AddFloor(FVector::ZeroVector, 8000.f, 8000.f);
//	APawn* Player = W.AddPlayer(FVector(-3000.f, 0.f, 60.f)); // behind and far beyond sight range
//
//	ABlobEnemy* Blob = W.AddBlob(FVector(0.f, 0.f, 100.f), [](ABlobEnemy& B) { B.StartBehavior = EBlobStartBehavior::Chase; });
//	TestTrue(TEXT("starts in Chase"), Blob->GetBlobState() == EBlobState::Chase);
//
//	const float StartDist = FVector::Dist2D(Blob->GetActorLocation(), Player->GetActorLocation());
//	bool bEverWandered = false;
//	W.Run(5.f, [&]() { bEverWandered |= Blob->GetBlobState() != EBlobState::Chase; return true; });
//	const float EndDist = FVector::Dist2D(Blob->GetActorLocation(), Player->GetActorLocation());
//	AddInfo(FString::Printf(TEXT("distance %.0f -> %.0f"), StartDist, EndDist));
//	TestFalse(TEXT("never gives up"), bEverWandered);
//	TestTrue(TEXT("closed in on the player"), EndDist < StartDist - 800.f);
//	return true;
//}
//
//IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlobEnemyLedgeTest, "IntroUnrealProject.BlobEnemy.LedgesAndGaps",
//	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
//bool FBlobEnemyLedgeTest::RunTest(const FString& Parameters)
//{
//	// Wandering on a small platform in the sky: never hops off.
//	{
//		BlobTest::FTestWorld W;
//		W.AddFloor(FVector(0.f, 0.f, 3000.f), 400.f, 400.f);
//		ABlobEnemy* Blob = W.AddBlob(FVector(0.f, 0.f, 3100.f), [](ABlobEnemy&) {});
//		float Lowest = 1e9f, Outermost = 0.f;
//		W.Run(20.f, [&]() {
//			Lowest = FMath::Min(Lowest, BlobTest::FeetZ(Blob));
//			const FVector At = Blob->GetActorLocation();
//			Outermost = FMath::Max3(Outermost, static_cast<float>(FMath::Abs(At.X)), static_cast<float>(FMath::Abs(At.Y)));
//			return true;
//		});
//		AddInfo(FString::Printf(TEXT("small platform: lands=%d lowest feet z=%.1f centre at most %.0fcm from middle (edge at 200)"), Blob->GetLandCount(), Lowest, Outermost));
//		TestTrue(TEXT("kept hopping"), Blob->GetLandCount() >= 8);
//		TestTrue(TEXT("never fell off the platform"), Lowest > 2999.f);
//		TestTrue(TEXT("whole body always on the platform"), Outermost <= 200.f - Blob->BlobRadius);
//		TestTrue(TEXT("kept its edge margin"), Outermost <= 200.f - Blob->EdgeMargin + 1.f);
//	}
//	// The player waits on a platform too far away to leap to: the blob comes right up to the edge and stops there.
//	{
//		BlobTest::FTestWorld W;
//		W.AddFloor(FVector(0.f, 0.f, 3000.f), 600.f, 600.f);    // x -300..300
//		W.AddFloor(FVector(1600.f, 0.f, 3000.f), 600.f, 600.f); // x 1300..1900 (gap 1000)
//		W.AddPlayer(FVector(1500.f, 0.f, 3060.f));
//		ABlobEnemy* Blob = W.AddBlob(FVector(-200.f, 0.f, 3100.f), [](ABlobEnemy& B) { B.StartBehavior = EBlobStartBehavior::Chase; });
//		float Lowest = 1e9f, FurthestX = -1e9f;
//		W.Run(12.f, [&]() {
//			Lowest = FMath::Min(Lowest, BlobTest::FeetZ(Blob));
//			FurthestX = FMath::Max(FurthestX, static_cast<float>(Blob->GetActorLocation().X));
//			return true;
//		});
//		AddInfo(FString::Printf(TEXT("unreachable: lowest feet z=%.1f furthest x=%.0f (edge at 300), lands=%d"), Lowest, FurthestX, Blob->GetLandCount()));
//		TestTrue(TEXT("never jumped off after an unreachable player"), Lowest > 2999.f);
//		TestTrue(TEXT("stopped short of the edge"), FurthestX <= 300.f - Blob->EdgeMargin + 1.f);
//		TestTrue(TEXT("came right up to the edge"), FurthestX >= 300.f - Blob->EdgeMargin - 40.f);
//		TestTrue(TEXT("still chasing (waiting at the edge)"), Blob->GetBlobState() == EBlobState::Chase);
//	}
//	// Chasing across a 2.5m gap between two platforms (like the obstacle course).
//	{
//		BlobTest::FTestWorld W;
//		W.AddFloor(FVector(0.f, 0.f, 3000.f), 600.f, 600.f);   // x -300..300
//		W.AddFloor(FVector(850.f, 0.f, 3000.f), 600.f, 600.f); // x 550..1150 (gap 250)
//		APawn* Player = W.AddPlayer(FVector(950.f, 0.f, 3060.f));
//		ABlobEnemy* Blob = W.AddBlob(FVector(-200.f, 0.f, 3100.f), [](ABlobEnemy& B) { B.StartBehavior = EBlobStartBehavior::Chase; });
//		AActor* Touched = nullptr;
//		Blob->OnTouchedPlayerNative.AddLambda([&](ABlobEnemy*, AActor* Who) { Touched = Who; });
//		float Lowest = 1e9f;
//		W.Run(12.f, [&]() { Lowest = FMath::Min(Lowest, BlobTest::FeetZ(Blob)); return Touched == nullptr; });
//		AddInfo(FString::Printf(TEXT("gap: touched=%d lowest feet z=%.1f blob ended at x=%.0f (player x=950)"), Touched != nullptr, Lowest, Blob->GetActorLocation().X));
//		TestTrue(TEXT("made it onto the far platform"), Blob->GetActorLocation().X > 550.f);
//		TestTrue(TEXT("leapt the gap and reached the player"), Touched == Player);
//		TestTrue(TEXT("never fell into the gap"), Lowest > 2999.f);
//	}
//	return true;
//}
//
//IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlobEnemySquishSoundTest, "IntroUnrealProject.BlobEnemy.SquishSound",
//	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
//bool FBlobEnemySquishSoundTest::RunTest(const FString& Parameters)
//{
//	// Renders every squish through the same sound generator the audio mixer uses.
//	constexpr int32 BlockSize = 1024;
//	float LandingCrossings = 0.f, TakeOffCrossings = 0.f;
//	for (const bool bLanding : { true, false })
//	{
//		for (int32 Variant = 0; Variant < 3; ++Variant)
//		{
//			const FString Name = FString::Printf(TEXT("%s squish %d"), bLanding ? TEXT("landing") : TEXT("take-off"), Variant);
//			UBlobSquishWave* Wave = UBlobSquishWave::CreateSquish(GetTransientPackage(), bLanding, Variant);
//			if (!TestNotNull(*Name, Wave))
//			{
//				continue;
//			}
//			const float ExpectedLength = bLanding ? 0.28f : 0.18f;
//			TestTrue(FString::Printf(TEXT("%s lasts %.3fs"), *Name, Wave->Duration), FMath::IsNearlyEqual(Wave->Duration, ExpectedLength, 0.01f));
//			TestFalse(Name + TEXT(" is a one-shot"), Wave->IsLooping());
//			TestEqual(Name + TEXT(" is mono"), Wave->NumChannels, 1);
//			TestEqual(Name + TEXT(" sample rate"), Wave->GetSampleRateForCurrentPlatform(), static_cast<float>(UBlobSquishWave::SquishSampleRate));
//
//			FSoundGeneratorInitParams Params;
//			Params.SampleRate = 48000.f;
//			Params.NumChannels = 1;
//			Params.NumFramesPerCallback = BlockSize;
//			ISoundGeneratorPtr Generator = Wave->CreateSoundGenerator(Params);
//			if (!TestTrue(Name + TEXT(" has a sound generator"), Generator.IsValid()))
//			{
//				continue;
//			}
//
//			TArray<float> Block;
//			Block.SetNumZeroed(BlockSize);
//			TArray<float> Rendered;
//			int32 Calls = 0;
//			while (!Generator->IsFinished() && Calls < 100)
//			{
//				const int32 Written = Generator->GetNextBuffer(Block.GetData(), BlockSize);
//				Rendered.Append(Block.GetData(), FMath::Clamp(Written, 0, BlockSize));
//				++Calls;
//			}
//			const int32 ExpectedCalls = FMath::DivideAndRoundUp(Wave->GetSamples().Num(), BlockSize);
//			TestTrue(FString::Printf(TEXT("%s finishes by itself, freeing its voice (%d blocks, expected %d)"), *Name, Calls, ExpectedCalls),
//				Generator->IsFinished() && Calls == ExpectedCalls);
//
//			float Peak = 0.f;
//			int32 Crossings = 0;
//			for (int32 i = 0; i < Wave->GetSamples().Num() && i < Rendered.Num(); ++i)
//			{
//				Peak = FMath::Max(Peak, FMath::Abs(Rendered[i]));
//				Crossings += (i > 0 && (Rendered[i - 1] < 0.f) != (Rendered[i] < 0.f)) ? 1 : 0;
//			}
//			(bLanding ? LandingCrossings : TakeOffCrossings) += static_cast<float>(Crossings) / Wave->Duration;
//			TestTrue(FString::Printf(TEXT("%s is audible (peak %.2f)"), *Name, Peak), Peak > 0.15f);
//			TestTrue(FString::Printf(TEXT("%s does not clip (peak %.2f)"), *Name, Peak), Peak < 0.9f);
//			TestTrue(Name + TEXT(" ends without a click"), FMath::Abs(Wave->GetSamples().Last()) < 0.01f);
//
//			Generator->GetNextBuffer(Block.GetData(), BlockSize);
//			TestTrue(Name + TEXT(" is silent once finished"), !Block.ContainsByPredicate([](float S) { return S != 0.f; }));
//		}
//	}
//	AddInfo(FString::Printf(TEXT("squish pitch (zero crossings/s): landing %.0f, take-off %.0f"), LandingCrossings / 3.f, TakeOffCrossings / 3.f));
//	TestTrue(TEXT("take-off squishes are higher than landings"), TakeOffCrossings > LandingCrossings);
//	return true;
//}
//
//IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlobEnemyAlertSoundTest, "IntroUnrealProject.BlobEnemy.AlertSound",
//	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
//bool FBlobEnemyAlertSoundTest::RunTest(const FString& Parameters)
//{
//	constexpr int32 Rate = UBlobSquishWave::SquishSampleRate;
//	constexpr int32 BlockSize = 1024;
//
//	// Zero crossings per second and RMS level between two times (seconds).
//	auto Crossings = [](const TArray<float>& S, float From, float To)
//	{
//		int32 Count = 0;
//		const int32 A = FMath::Max(1, FMath::FloorToInt(From * Rate)), B = FMath::Min(S.Num(), FMath::FloorToInt(To * Rate));
//		for (int32 i = A; i < B; ++i) { Count += (S[i - 1] < 0.f) != (S[i] < 0.f) ? 1 : 0; }
//		return Count / (To - From);
//	};
//	auto Rms = [](const TArray<float>& S, float From, float To)
//	{
//		double Sum = 0.0;
//		const int32 A = FMath::FloorToInt(From * Rate), B = FMath::Min(S.Num(), FMath::FloorToInt(To * Rate));
//		for (int32 i = A; i < B; ++i) { Sum += S[i] * S[i]; }
//		return static_cast<float>(FMath::Sqrt(Sum / FMath::Max(1, B - A)));
//	};
//
//	for (int32 Variant = 0; Variant < 2; ++Variant)
//	{
//		const FString Name = FString::Printf(TEXT("alert %d"), Variant);
//		UBlobSquishWave* Wave = UBlobSquishWave::CreateAlert(GetTransientPackage(), Variant);
//		if (!TestNotNull(*Name, Wave))
//		{
//			continue;
//		}
//		TestTrue(FString::Printf(TEXT("%s lasts %.3fs"), *Name, Wave->Duration), FMath::IsNearlyEqual(Wave->Duration, UBlobSquishWave::AlertLength, 0.01f));
//		TestFalse(Name + TEXT(" is a one-shot"), Wave->IsLooping());
//		TestEqual(Name + TEXT(" is mono"), Wave->NumChannels, 1);
//
//		// Render it exactly as the audio mixer would.
//		FSoundGeneratorInitParams Params;
//		Params.SampleRate = 48000.f;
//		Params.NumChannels = 1;
//		Params.NumFramesPerCallback = BlockSize;
//		ISoundGeneratorPtr Generator = Wave->CreateSoundGenerator(Params);
//		if (!TestTrue(Name + TEXT(" has a sound generator"), Generator.IsValid()))
//		{
//			continue;
//		}
//		TArray<float> Block, Rendered;
//		Block.SetNumZeroed(BlockSize);
//		int32 Calls = 0;
//		while (!Generator->IsFinished() && Calls < 100)
//		{
//			Rendered.Append(Block.GetData(), FMath::Clamp(Generator->GetNextBuffer(Block.GetData(), BlockSize), 0, BlockSize));
//			++Calls;
//		}
//		TestTrue(FString::Printf(TEXT("%s finishes by itself (%d blocks)"), *Name, Calls),
//			Generator->IsFinished() && Calls == FMath::DivideAndRoundUp(Wave->GetSamples().Num(), BlockSize));
//		Rendered.SetNum(Wave->GetSamples().Num());
//
//		float Peak = 0.f;
//		for (const float S : Rendered) { Peak = FMath::Max(Peak, FMath::Abs(S)); }
//		const float FirstBlip = Rms(Rendered, 0.02f, 0.10f), Gap = Rms(Rendered, 0.135f, 0.148f), SecondBlip = Rms(Rendered, 0.18f, 0.30f);
//		const float EarlyPitch = Crossings(Rendered, 0.16f, 0.21f), LatePitch = Crossings(Rendered, 0.30f, 0.39f);
//		AddInfo(FString::Printf(TEXT("%s: peak %.2f, rms blip1 %.3f gap %.3f blip2 %.3f, pitch (crossings/s) %.0f -> %.0f"),
//			*Name, Peak, FirstBlip, Gap, SecondBlip, EarlyPitch, LatePitch));
//
//		TestTrue(FString::Printf(TEXT("%s is audible (peak %.2f)"), *Name, Peak), Peak > 0.2f);
//		TestTrue(FString::Printf(TEXT("%s does not clip (peak %.2f)"), *Name, Peak), Peak < 0.9f);
//		TestTrue(Name + TEXT(" ends without a click"), FMath::Abs(Rendered.Last()) < 0.01f);
//		TestTrue(Name + TEXT(" is two separate blips (quiet gap between them)"), Gap < 0.3f * FMath::Min(FirstBlip, SecondBlip));
//		TestTrue(Name + TEXT(": second blip is the louder one"), SecondBlip > FirstBlip);
//		TestTrue(Name + TEXT(" slides upward like a surprised chirp"), LatePitch > EarlyPitch * 1.3f);
//	}
//
//	// Different from the squishes: higher than a landing.
//	UBlobSquishWave* Landing = UBlobSquishWave::CreateSquish(GetTransientPackage(), true, 1);
//	UBlobSquishWave* Alert = UBlobSquishWave::CreateAlert(GetTransientPackage(), 0);
//	TestTrue(TEXT("alert is higher-pitched than a landing squish"),
//		Crossings(Alert->GetSamples(), 0.f, UBlobSquishWave::AlertLength) > Crossings(Landing->GetSamples(), 0.f, 0.28f));
//	return true;
//}
//
//IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlobEnemyAlertOnSpottingTest, "IntroUnrealProject.BlobEnemy.AlertOnSpotting",
//	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
//bool FBlobEnemyAlertOnSpottingTest::RunTest(const FString& Parameters)
//{
//	BlobTest::FTestWorld W;
//	W.AddFloor(FVector::ZeroVector, 4000.f, 4000.f);
//	APawn* Player = W.AddPlayer(FVector(-600.f, 0.f, 60.f)); // behind it: not seen
//	ABlobEnemy* Blob = W.AddBlob(FVector(0.f, 0.f, 100.f), [](ABlobEnemy& B) { B.WanderRadius = 0.f; });
//
//	W.Run(2.f, [&]() { return true; });
//	TestEqual(TEXT("silent while it hasn't seen the player"), Blob->GetAlertPlayCount(), 0);
//
//	Player->SetActorLocation(FVector(900.f, 150.f, 60.f)); // in front
//	W.Run(1.f, [&]() { return Blob->GetBlobState() != EBlobState::Chase; });
//	TestTrue(TEXT("spotted the player"), Blob->GetBlobState() == EBlobState::Chase);
//	TestEqual(TEXT("one alert the moment it spots the player"), Blob->GetAlertPlayCount(), 1);
//
//	W.Run(1.f, [&]() { return true; });
//	TestEqual(TEXT("no repeat alerts while chasing"), Blob->GetAlertPlayCount(), 1);
//
//	// Lose it and spot it again straight away: inside the cooldown, so no second alert.
//	Player->SetActorLocation(FVector(-5000.f, 0.f, 60.f));
//	W.Run(0.5f, [&]() { return Blob->GetBlobState() != EBlobState::Wander; });
//	Player->SetActorLocation(Blob->GetActorLocation() + Blob->GetActorForwardVector() * 150.f + FVector(0.f, 0.f, 15.f));
//	W.Run(0.5f, [&]() { return Blob->GetBlobState() != EBlobState::Chase; });
//	TestTrue(TEXT("re-spotted the player"), Blob->GetBlobState() == EBlobState::Chase);
//	TestEqual(TEXT("no alert spam when re-spotted within the cooldown"), Blob->GetAlertPlayCount(), 1);
//
//	// Lose it, wait past the cooldown, spot it again: alerts again.
//	Player->SetActorLocation(FVector(-5000.f, 0.f, 60.f));
//	W.Run(Blob->AlertCooldown + 0.5f, [&]() { return true; });
//	TestTrue(TEXT("gave up again"), Blob->GetBlobState() == EBlobState::Wander);
//	Player->SetActorLocation(Blob->GetActorLocation() + Blob->GetActorForwardVector() * 150.f + FVector(0.f, 0.f, 15.f));
//	W.Run(0.5f, [&]() { return Blob->GetBlobState() != EBlobState::Chase; });
//	TestEqual(TEXT("alerts again after the cooldown"), Blob->GetAlertPlayCount(), 2);
//	return true;
//}
//
//#endif // WITH_DEV_AUTOMATION_TESTS
