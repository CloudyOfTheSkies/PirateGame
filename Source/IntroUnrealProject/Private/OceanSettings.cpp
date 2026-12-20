// The menu's Game and Player settings (FOceanSettings in OceanWorldSave.h): putting them on the game.

#include "ProceduralOceanWorld.h"
#include "OceanSkyCycle.h"
#include "OceanWeather.h"
#include "OceanWorldSave.h"
#include "AudioDevice.h"
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "Widgets/SWindow.h"

namespace
{
	/** The template's look mappings: the mouse's and the gamepad's. */
	const TCHAR* const LookContexts[] = { TEXT("/Game/Input/IMC_MouseLook.IMC_MouseLook"), TEXT("/Game/Input/IMC_Default.IMC_Default") };
	/** The modifiers the settings put on them are named so (and taken off again by the name). */
	const TCHAR* const SettingsPrefix = TEXT("OceanSettings_");

	bool IsLookAction(const UInputAction* Action)
	{
		return Action && (Action->GetName() == TEXT("IA_MouseLook") || Action->GetName() == TEXT("IA_Look"));
	}

	/** Takes the settings' own modifiers off every look mapping (true if there were any). */
	bool StripLookModifiers()
	{
		bool bAny = false;
		for (const TCHAR* Path : LookContexts)
		{
			UInputMappingContext* Context = LoadObject<UInputMappingContext>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (!Context)
			{
				continue;
			}
			for (int32 i = 0; i < Context->GetMappings().Num(); ++i)
			{
				FEnhancedActionKeyMapping& Mapping = Context->GetMapping(i);
				if (IsLookAction(Mapping.Action))
				{
					bAny |= Mapping.Modifiers.RemoveAll([](const TObjectPtr<UInputModifier>& M) { return M && M->GetName().StartsWith(SettingsPrefix); }) > 0;
				}
			}
		}
		return bAny;
	}
}

void AProceduralOceanWorld::ApplySettings(const FOceanSettings& InSettings, bool bSave)
{
	GameSettings = InSettings;
	FOceanSettings& S = GameSettings;
	S.Brightness = FMath::Clamp(S.Brightness, 1.4f, 3.2f);
	S.DayLengthMinutes = FMath::Clamp(S.DayLengthMinutes, 5.f, 24.f * 60.f);
	S.WeatherMode = FMath::Clamp(S.WeatherMode, 0, int32(EOceanWeather::Count));
	S.AutosaveMinutes = FMath::Clamp(S.AutosaveMinutes, 0, 60);
	S.MasterVolume = FMath::Clamp(S.MasterVolume, 0.f, 1.f);
	S.MouseSensitivity = FMath::Clamp(S.MouseSensitivity, 0.1f, 5.f);
	S.FieldOfView = FMath::Clamp(S.FieldOfView, 50.f, 120.f);
	S.CameraDistance = FMath::Clamp(S.CameraDistance, 0.3f, 2.5f);
	S.GameName = S.GameName.TrimStartAndEnd().Left(32);

	UWorld* W = GetWorld();
	if (W && W->IsGameWorld())
	{
		// Brightness and motion blur.
		if (GEngine)
		{
			GEngine->DisplayGamma = S.Brightness;
		}
		if (IConsoleVariable* Blur = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlurQuality")))
		{
			Blur->Set(S.bMotionBlur ? 4 : 0, ECVF_SetByGameSetting);
		}
		// The day's length and the clock.
		if (SkyCycle)
		{
			SkyCycle->DayLengthMinutes = S.DayLengthMinutes;
			SkyCycle->b24HourClock = S.bClock24;
		}
		// The weather: changing by itself, or always the one chosen (the tours keep theirs).
		if (Weather && !bTourActive && !bPerfTest && !bGallery)
		{
			Weather->bRunning = S.WeatherMode == 0;
			if (S.WeatherMode > 0 && S.WeatherMode != AppliedWeatherMode)
			{
				Weather->SetWeather(EOceanWeather(S.WeatherMode - 1), false);
			}
			AppliedWeatherMode = S.WeatherMode;
		}
		// The frame counter (Unreal's own "stat fps", which goes on and off).
		if (S.bShowFps != bFpsShown && GEngine)
		{
			GEngine->Exec(W, TEXT("stat fps"));
			bFpsShown = S.bShowFps;
		}
		// The volume of everything.
		if (FAudioDeviceHandle Device = W->GetAudioDevice())
		{
			Device->SetTransientPrimaryVolume(S.MasterVolume);
		}
		ApplyPlayerViewSettings();
		// The game's name on the window (playing in the editor, the window is the editor's).
		if (!GIsEditor)
		{
			if (UGameViewportClient* VP = W->GetGameViewport())
			{
				if (const TSharedPtr<SWindow> Window = VP->GetWindow())
				{
					Window->SetTitle(FText::FromString(S.GameName.IsEmpty() ? FString(TEXT("Ocean World")) : S.GameName));
				}
			}
		}
	}
	if (bSave)
	{
		// (In the background: a slider sends a change every frame it moves.)
		UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load();
		Save->Settings = S;
		Save->SaveInBackground();
	}
}

void AProceduralOceanWorld::ApplyPlayerViewSettings()
{
	UWorld* W = GetWorld();
	APlayerController* PC = W ? W->GetFirstPlayerController() : nullptr;
	if (!PC)
	{
		return;
	}
	const FOceanSettings& S = GameSettings;
	if (APawn* Pawn = PC->GetPawn())
	{
		ViewSettingsPawn = Pawn;
		if (UCameraComponent* Camera = Pawn->FindComponentByClass<UCameraComponent>())
		{
			Camera->SetFieldOfView(S.FieldOfView);
		}
		// How far behind the camera rides: a share of the pawn's own (the way out of tree crowns goes from there).
		if (USpringArmComponent* Arm = Pawn->FindComponentByClass<USpringArmComponent>())
		{
			const USpringArmComponent* Own = Cast<USpringArmComponent>(Arm->GetArchetype());
			const float Base = Own && Own->TargetArmLength > 1.f ? Own->TargetArmLength : 400.f;
			Arm->TargetArmLength = Base * S.CameraDistance;
		}
	}
	// The mouse and the stick: a scalar for the sensitivity and a negate on the up and down for invert look, on the look
	// mappings, which the input system then copies for the player.
	bool bChanged = StripLookModifiers();
	for (const TCHAR* Path : LookContexts)
	{
		UInputMappingContext* Context = LoadObject<UInputMappingContext>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Context)
		{
			continue;
		}
		for (int32 i = 0; i < Context->GetMappings().Num(); ++i)
		{
			FEnhancedActionKeyMapping& Mapping = Context->GetMapping(i);
			if (!IsLookAction(Mapping.Action))
			{
				continue;
			}
			if (!FMath::IsNearlyEqual(S.MouseSensitivity, 1.f, 0.01f))
			{
				UInputModifierScalar* Scale = NewObject<UInputModifierScalar>(Context,
					MakeUniqueObjectName(Context, UInputModifierScalar::StaticClass(), FName(*(FString(SettingsPrefix) + TEXT("Sensitivity")))), RF_Transient);
				Scale->Scalar = FVector(S.MouseSensitivity, S.MouseSensitivity, 1.0);
				Mapping.Modifiers.Add(Scale);
				bChanged = true;
			}
			if (S.bInvertLook)
			{
				UInputModifierNegate* Invert = NewObject<UInputModifierNegate>(Context,
					MakeUniqueObjectName(Context, UInputModifierNegate::StaticClass(), FName(*(FString(SettingsPrefix) + TEXT("Invert")))), RF_Transient);
				Invert->bX = false;
				Invert->bY = true;
				Invert->bZ = false;
				Mapping.Modifiers.Add(Invert);
				bChanged = true;
			}
		}
	}
	if (bChanged)
	{
		if (UEnhancedInputLocalPlayerSubsystem* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()))
		{
			FModifyContextOptions Options;
			Options.bForceImmediately = true;
			Options.bIgnoreAllPressedKeysUntilRelease = false;
			Input->RequestRebuildControlMappings(Options);
		}
	}
}

void AProceduralOceanWorld::RemoveLookSettings()
{
	StripLookModifiers();
}

void AProceduralOceanWorld::SetPlayerName(const FString& NewName)
{
	FString Name = NewName.TrimStartAndEnd().Left(24);
	if (Name.IsEmpty())
	{
		Name = TEXT("Captain");
	}
	if (Name.Equals(PlayerName, ESearchCase::CaseSensitive))
	{
		return;
	}
	// Admin in this world under the old name: still so under the new one.
	for (FString& A : Admins)
	{
		if (A.Equals(PlayerName, ESearchCase::IgnoreCase))
		{
			A = Name;
		}
	}
	PlayerName = Name;
	UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load();
	Save->PlayerName = Name;
	Save->SaveInBackground();
	// (This world's admins are kept with it the next time it is saved: the menu does that when it opens or closes.)
}

void AProceduralOceanWorld::SetAdminWorld(bool bOn)
{
	bAdminWorld = bOn;
	// Whoever switches it on is an admin here (they made the world, or own the save it is in).
	if (bOn && !Admins.ContainsByPredicate([this](const FString& A) { return A.Equals(PlayerName, ESearchCase::IgnoreCase); }))
	{
		Admins.Add(PlayerName);
	}
	SaveProgress(true);
	ShowMessage(bOn ? FString(TEXT("Admin rights on: / commands, and teleporting from the chart (M).")) : FString(TEXT("Admin rights off for this voyage.")),
		EOceanMessage::Info, 4.f);
}
