#include "OceanSailing.h"

#include "OceanShips.h"
#include "OceanShipModels.h"
#include "OceanWeather.h"
#include "OceanSkyCycle.h"
#include "OceanPixelUI.h"
#include "OceanWorldHud.h"
#include "ProceduralOceanWorld.h"
#include "ProcWorldGenerator.h"
#include "OceanWrecks.h"

#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

// ----------------------------------------------------------------------------------------------------
// How fast she sails
// ----------------------------------------------------------------------------------------------------

namespace OceanSailing
{
double SpeedShare(const FOceanShipSpec& S, double OffWindDeg, double WindMS)
{
	const double Beta = FMath::Clamp(FMath::Abs(OffWindDeg), 0.0, 180.0);
	const double Close = FMath::Clamp(double(S.ClosestToWindDeg), 30.0, 85.0);
	bool bSquare = false;
	for (const EOceanShipRig R : S.MastRig)
	{
		bSquare = bSquare || R == EOceanShipRig::Square;
	}
	// Stopped in irons head to wind; picking up as she bears away to her closest; fastest with the wind on her quarter;
	// a little slower again dead before it (a square rig less so than a fore-and-aft one, whose sails blanket each other).
	double F;
	if (Beta < Close - 15.0)
	{
		F = 0.0;
	}
	else if (Beta < Close)
	{
		F = 0.45 * (Beta - (Close - 15.0)) / 15.0;
	}
	else if (Beta < 90.0)
	{
		F = FMath::Lerp(0.45, 0.85, (Beta - Close) / FMath::Max(90.0 - Close, 1.0));
	}
	else if (Beta < 135.0)
	{
		F = FMath::Lerp(0.85, 1.0, (Beta - 90.0) / 45.0);
	}
	else
	{
		F = FMath::Lerp(1.0, bSquare ? 0.9 : 0.78, (Beta - 135.0) / 45.0);
	}
	// Her best in a fresh breeze (about 9 m/s); a little more in a strong one.
	const double G = FMath::Pow(FMath::Clamp(WindMS / 9.0, 0.0, 1.0), 0.7) * (1.0 + 0.15 * FMath::Clamp((WindMS - 9.0) / 6.0, 0.0, 1.0));
	return F * G;
}

double CruiseShare(const FOceanShipSpec& S, const UOceanWeather* Weather, double Yaw)
{
	if (!Weather)
	{
		return 1.0;
	}
	const double Off = FMath::FindDeltaAngleDegrees(Yaw, double(Weather->GetWindToYaw()) + 180.0);
	return FMath::Max(SpeedShare(S, Off, Weather->GetWindSpeed()) / 0.85, 0.33);
}

void PaintChartShip(const AProceduralOceanWorld* World, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer,
	TFunctionRef<FVector2f(double X, double Y)> ToLocal, float Scale)
{
	const AOceanShip* Ship = World ? World->GetPlayerShip() : nullptr;
	if (!Ship)
	{
		return;
	}
	const FVector At = Ship->GetActorLocation();
	const FVector2f Mid = ToLocal(At.X, At.Y);
	const FVector2f Size = FVector2f(Geo.GetLocalSize());
	if (Mid.X < -20.f || Mid.Y < -20.f || Mid.X > Size.X + 20.f || Mid.Y > Size.Y + 20.f)
	{
		return;
	}
	// A hull seen from above, bow the way she heads (yaw 0 is north, up the chart): pointed bow, square stern.
	const float Yaw = FMath::DegreesToRadians(float(Ship->GetHeading()));
	const FVector2f Dir(FMath::Sin(Yaw), -FMath::Cos(Yaw));
	const FVector2f Side(-Dir.Y, Dir.X);
	const float L = FMath::Clamp(Ship->GetSpec().LengthM * 0.28f, 6.f, 13.f) * Scale;
	const float W = L * 0.36f;
	const FVector2f Bow = Mid + Dir * L, Stern = Mid - Dir * L * 0.85f;
	const TArray<FVector2f> Outline = { Bow, Mid + Dir * L * 0.35f + Side * W, Stern + Side * W * 0.8f, Stern - Side * W * 0.8f, Mid + Dir * L * 0.35f - Side * W, Bow };
	FSlateDrawElement::MakeLines(Out, Layer, Geo.ToPaintGeometry(), Outline, ESlateDrawEffect::None, OceanPixelUI::Color::DarkOutline(), false, 4.f);
	for (float T = -0.8f; T <= 0.8f; T += 0.2f)
	{
		const float Half = W * (T > 0.35f ? (1.f - T) / 0.65f : 1.f) * 0.8f;
		TArray<FVector2f> Fill = { Mid + Dir * L * T - Side * Half, Mid + Dir * L * T + Side * Half };
		FSlateDrawElement::MakeLines(Out, Layer + 1, Geo.ToPaintGeometry(), Fill, ESlateDrawEffect::None, OceanPixelUI::Color::Bone(), false, 2.f);
	}
	// Her mast and a pennant streaming with the wind.
	TArray<FVector2f> Mast = { Mid - Side * 1.5f, Mid + Side * 1.5f };
	FSlateDrawElement::MakeLines(Out, Layer + 2, Geo.ToPaintGeometry(), Mast, ESlateDrawEffect::None, OceanPixelUI::Color::DarkOutline(), false, 3.f);
}
}

// ----------------------------------------------------------------------------------------------------
// A ship on the sea: riding the waves, trimming her sails, sailing herself
// ----------------------------------------------------------------------------------------------------

namespace
{
	FVector2D HeadingVector(double YawDeg)
	{
		const double R = FMath::DegreesToRadians(YawDeg);
		return FVector2D(FMath::Cos(R), FMath::Sin(R));
	}

	/** A damped spring towards Target (its natural frequency Omega, rad/s, and damping Zeta), over H seconds. */
	void Spring(double& X, double& V, double Target, double Omega, double Zeta, double H)
	{
		const int32 N = FMath::Clamp(FMath::CeilToInt32(H * 60.0), 1, 8);
		const double Hs = H / N;
		for (int32 i = 0; i < N; ++i)
		{
			V += (Omega * Omega * (Target - X) - 2.0 * Zeta * Omega * V) * Hs;
			X += V * Hs;
		}
	}

	const UOceanWeather* FindWeather(UWorld* W)
	{
		for (TActorIterator<AProceduralOceanWorld> It(W); It; ++It)
		{
			if (const UOceanWeather* Found = It->GetWeather())
			{
				return Found;
			}
		}
		return nullptr;
	}
}

void AOceanShip::Drive(const FVector& At, double InYaw, double InHeel, const UOceanWeather* InWeather, bool bInWaves)
{
	bSailing = false;
	bAlongside = false;
	Pos = FVector2D(At);
	Yaw = FRotator::NormalizeAxis(InYaw);
	Heel = InHeel;
	Weather = InWeather;
	bWaves = bInWaves;
	if (!bPlaced)
	{
		PrevPos = Pos;
		PrevYaw = Yaw;
		Heave = At.Z;
		bPlaced = true;
	}
}

void AOceanShip::StartSailing(const UOceanWeather* InWeather)
{
	if (!bPlaced)
	{
		Pos = PrevPos = FVector2D(GetActorLocation());
		Yaw = PrevYaw = GetActorRotation().Yaw;
		Heave = GetActorLocation().Z;
		bPlaced = true;
	}
	bSailing = true;
	bAlongside = false;
	bWaves = true;
	Heel = 0.0;
	if (InWeather)
	{
		Weather = InWeather;
	}
	Orders.Sail = SailNow <= 2 ? SailNow : 0;
}

void AOceanShip::BringAlongside(const FVector& At, double InYaw)
{
	bAlongside = true;
	AlongsideAt = FVector2D(At);
	AlongsideYaw = InYaw;
}

void AOceanShip::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* W = GetWorld();
	if (!W)
	{
		return;
	}
	if (!bPlaced)
	{
		// (Put out by someone who does not move her: she stays where she was put and rides the waves there.)
		Pos = PrevPos = FVector2D(GetActorLocation());
		Yaw = PrevYaw = GetActorRotation().Yaw;
		Heave = GetActorLocation().Z;
		bPlaced = true;
	}
	if (!Weather.IsValid())
	{
		Weather = FindWeather(W);
	}
	const APlayerController* PC = W->GetFirstPlayerController();
	CamDist = (PC && PC->PlayerCameraManager) ? FVector::Dist2D(PC->PlayerCameraManager->GetCameraLocation(), FVector(Pos, 0.0)) : 0.0;
	// Far off, a few times a second is enough (but never for a ship sailing herself: she would lose her way).
	TickAccum += FMath::Min(double(DeltaSeconds), 0.25);
	if (!bSailing && CamDist > 150000.0 && TickAccum < 0.1)
	{
		return;
	}
	const double H = FMath::Max(TickAccum, 1e-4);
	TickAccum = 0.0;
	if (bSailing)
	{
		UpdateSailing(float(H));
	}
	else
	{
		// Moved by her owner: her way and her turning, from how far she was moved.
		const FVector2D Fw = HeadingVector(Yaw);
		Speed = FMath::Lerp(Speed, FVector2D::DotProduct(Pos - PrevPos, Fw) / H, FMath::Min(H * 2.0, 1.0));
		YawRate = FMath::Lerp(YawRate, FMath::FindDeltaAngleDegrees(PrevYaw, Yaw) / H, FMath::Min(H * 2.0, 1.0));
	}
	PrevPos = Pos;
	PrevYaw = Yaw;
	UpdateRigging(float(H));
	UpdateFloat(float(H));
	SetActorLocationAndRotation(FVector(Pos, Heave), FRotator(Pitch, Yaw, Roll));
}

void AOceanShip::UpdateFloat(float H)
{
	const UOceanWeather* Sea = Weather.Get();
	const FOceanShipSpec& S = GetSpec();
	const double L = S.LengthM * 100.0, B = S.BeamM * 100.0, D = S.DraftM * 100.0;
	double Zt = Sea ? double(Sea->GetTideZ()) : 0.0, Pt = 0.0, Rt = 0.0;
	if (Sea && bWaves && CamDist < 250000.0)
	{
		// The sea under her: a plane fitted through the water at points along and across her hull (a long hull
		// bridges the short waves and rides only the long ones).
		const FVector2D Fw = HeadingVector(Yaw), Rt2(-Fw.Y, Fw.X);
		static const double Along4[] = { -0.4, -0.13, 0.13, 0.4 };
		static const double Along2[] = { -0.4, 0.4 };
		static const double Across3[] = { -0.45, 0.0, 0.45 };
		static const double Across2[] = { -0.45, 0.45 };
		const bool bNear = CamDist < 60000.0;
		const TArrayView<const double> Xs = bNear ? MakeArrayView(Along4) : MakeArrayView(Along2);
		const TArrayView<const double> Ys = bNear ? MakeArrayView(Across3) : MakeArrayView(Across2);
		double Sz = 0.0, Sxz = 0.0, Sxx = 0.0, Syz = 0.0, Syy = 0.0;
		int32 N = 0;
		for (const double Ux : Xs)
		{
			for (const double Uy : Ys)
			{
				const double X = Ux * L, Y = Uy * B;
				const FVector2D P = Pos + Fw * X + Rt2 * Y;
				const double Z = Sea->GetSurfaceAt(P.X, P.Y);
				Sz += Z;
				Sxz += X * Z;
				Sxx += X * X;
				Syz += Y * Z;
				Syy += Y * Y;
				++N;
			}
		}
		Zt = Sz / N;
		// (The points lie evenly about her middle, so these are the least-squares slopes along and across her.)
		// She does not follow all of the slope: the water's push is spread over her, and she is heavy (a boat follows it more).
		const double Follow = OceanShips::IsOpenBoat(Type) ? 0.8 : 0.5;
		Pt = FMath::RadiansToDegrees(FMath::Atan(Sxz / FMath::Max(Sxx, 1.0))) * 0.85;
		Rt = -FMath::RadiansToDegrees(FMath::Atan(Syz / FMath::Max(Syy, 1.0))) * Follow;
	}
	// Leaning over: the wind in her sails, the turn, and whatever her owner asks.
	Rt += WindHeel + Heel;
	// In water too shallow for her she sits on the bottom, upright.
	const double Rest = RestFloorZ + D;
	if (Zt < Rest)
	{
		Zt = Rest;
		Pt *= 0.1;
		Rt *= 0.2;
	}
	// (Eased off towards the most she ever leans, never brought up short.)
	Pt = 14.0 * FMath::Tanh(Pt / 14.0);
	Rt = 24.0 * FMath::Tanh(Rt / 24.0);
	if (!bSettled)
	{
		Heave = Zt;
		Pitch = Pt;
		Roll = Rt;
		HeaveV = PitchV = RollV = 0.0;
		bSettled = true;
		return;
	}
	// Her own periods: heave and pitch from her draft, roll from her beam (a big ship slow, a boat quick and lively),
	// and her roll the least damped.
	const double G = 981.0;
	const double WHeave = FMath::Sqrt(G / (1.2 * FMath::Max(D, 20.0)));
	const double TRoll = 2.31 * FMath::Sqrt(FMath::Max(S.BeamM, 1.0));
	const double WRoll = 2.0 * PI / TRoll;
	Spring(Heave, HeaveV, Zt, WHeave, 0.35, H);
	Spring(Pitch, PitchV, Pt, WHeave * 1.1, 0.55, H);
	Spring(Roll, RollV, Rt, WRoll, 0.3, H);
	if (Heave < Rest)
	{
		Heave = Rest;
		HeaveV = FMath::Max(HeaveV, 0.0);
	}
	Pitch = FMath::Clamp(Pitch, -15.0, 15.0);
	Roll = FMath::Clamp(Roll, -35.0, 35.0);
}

void AOceanShip::UpdateSailing(float H)
{
	const FOceanShipSpec& S = GetSpec();
	const bool bBoat = OceanShips::IsOpenBoat(Type);
	const double Top = S.TopSpeedKnots * 51.44;
	const UOceanWeather* Sea = Weather.Get();
	const double WindMS = Sea ? double(Sea->GetWindSpeed()) : 6.0;
	const double WindFrom = (Sea ? double(Sea->GetWindToYaw()) : 0.0) + 180.0;
	const double Off = FMath::FindDeltaAngleDegrees(Yaw, WindFrom);
	// The sails as asked (furled at anchor and alongside).
	ShowSails((Orders.bAnchor || bAlongside) ? uint8(0) : Orders.Sail);
	static const double SailShare[3] = { 0.0, 0.62, 1.0 };
	const double Share = SailShare[FMath::Min<uint8>(SailNow, 2)];
	double Target = Top * OceanSailing::SpeedShare(S, Off, WindMS) * Share;
	if (bBoat)
	{
		// Her oars (and a longboat's lugsail when the wind serves): half or full strength, whatever the wind.
		const double Oars = Orders.bAnchor ? 0.0 : (Orders.Sail == 0 ? 0.0 : (Orders.Sail == 1 ? 0.5 : 1.0));
		Target = FMath::Max(Target, Top * Oars * (Type == EOceanShipType::Longboat ? 0.75 : 1.0));
	}
	const FVector2D Fw = HeadingVector(Yaw);
	if (Orders.bAnchor)
	{
		if (!bAnchorDown)
		{
			bAnchorDown = true;
			AnchorAt = Pos + Fw * (Speed * 2.0);
		}
		Target = 0.0;
	}
	else
	{
		bAnchorDown = false;
	}
	double TauV = FMath::GetMappedRangeValueClamped(FVector2D(4.0, 50.0), FVector2D(3.0, 16.0), double(S.LengthM));
	if (bBlocked)
	{
		// (Aground, or something in her way: she backs off it.)
		Target = FMath::Min(Target, -40.0);
		TauV = 1.5;
	}
	Speed += (Target - Speed) * (1.0 - FMath::Exp(-H / TauV));
	// Turning: the helm bites only with way on her; she answers slowly, a big ship slower than a small one.
	const double Grip = FMath::Clamp(FMath::Abs(Speed) / FMath::Max(0.45 * Top, 1.0), bBoat ? 0.5 : 0.12, 1.0);
	double WantRate = double(Orders.Helm) * S.TurnDegPerSec * Grip * (Speed < -5.0 ? -1.0 : 1.0);
	if (bAnchorDown)
	{
		// Swinging round to lie head to wind at her cable's end.
		WantRate = FMath::Clamp(Off * 0.05, -1.2, 1.2);
	}
	const double TauY = FMath::GetMappedRangeValueClamped(FVector2D(4.0, 50.0), FVector2D(0.8, 3.5), double(S.LengthM));
	YawRate += (WantRate - YawRate) * (1.0 - FMath::Exp(-H / TauY));
	if (bAlongside)
	{
		// Warped in to lie at the spot, turned to lie along the pier (or the other ship).
		const FVector2D To = AlongsideAt - Pos;
		const double Dist = To.Size();
		const double Step = FMath::Min(Dist, FMath::Clamp(Dist * 0.25, 15.0, 120.0) * H);
		if (Dist > 1.0)
		{
			Pos += To / Dist * Step;
		}
		const double Turn = FMath::FindDeltaAngleDegrees(Yaw, AlongsideYaw);
		Yaw = FRotator::NormalizeAxis(Yaw + FMath::Clamp(Turn, -2.5 * H, 2.5 * H));
		Speed = 0.0;
		YawRate = 0.0;
		return;
	}
	Yaw = FRotator::NormalizeAxis(Yaw + YawRate * H);
	Pos += HeadingVector(Yaw) * (Speed * H);
	if (bAnchorDown)
	{
		// No further from the anchor than her cable lets her.
		const double Cable = FMath::Max(S.LengthM * 150.0, 1500.0);
		const FVector2D Out = Pos - AnchorAt;
		if (Out.Size() > Cable)
		{
			Pos = AnchorAt + Out.GetSafeNormal() * Cable;
		}
	}
}

void AOceanShip::UpdateRigging(float H)
{
	const OceanShipModels::FLayout& Lay = OceanShipModels::Layout(Type);
	const FOceanShipSpec& S = GetSpec();
	const UOceanWeather* Sea = Weather.Get();
	const double WindMS = Sea ? double(Sea->GetWindSpeed()) : 6.0;
	const double WindTo = Sea ? double(Sea->GetWindToYaw()) : 180.0;
	if (!bSailing)
	{
		// The world's ships: everything set, the topsails alone in a gale; furled at anchor or tied up.
		ShowSails(uint8(bFurled ? 0 : (WindMS > 15.0 ? 1 : 2)));
	}
	// The wind she feels: the true wind less her own way through the water.
	const FVector2D True = HeadingVector(WindTo) * (WindMS * 100.0);
	const FVector2D App = True - HeadingVector(Yaw) * Speed;
	const double AppFrom = FMath::RadiansToDegrees(FMath::Atan2(-App.Y, -App.X));
	const double OffApp = FMath::FindDeltaAngleDegrees(Yaw, AppFrom);
	WindNow = App.Size() / 100.0;
	WindOffBow = FMath::FindDeltaAngleDegrees(Yaw, WindTo + 180.0);
	const double SideWind = OffApp >= 0.0 ? 1.0 : -1.0; // + the wind from starboard
	const double Beta = FMath::Abs(OffApp);
	const uint8 Set = FMath::Min<uint8>(SailNow, 2);
	static const double SailShare[3] = { 0.0, 0.62, 1.0 };
	// Heeling to it: most on a reach, in a strong wind, under full sail; a little outward in a turn too.
	{
		bool bSquareRig = false;
		for (const EOceanShipRig R : S.MastRig)
		{
			bSquareRig = bSquareRig || R == EOceanShipRig::Square;
		}
		const double MaxHeel = OceanShips::IsOpenBoat(Type) ? 4.0 : (bSquareRig ? 7.0 : 10.0);
		const double Press = FMath::Clamp(FMath::Square(WindNow / 12.0), 0.0, 1.6) * FMath::Abs(FMath::Sin(FMath::DegreesToRadians(Beta)));
		const double Want = -SideWind * MaxHeel * SailShare[Set] * Press - FMath::Clamp(YawRate * 0.3, -5.0, 5.0);
		WindHeel += (Want - WindHeel) * (1.0 - FMath::Exp(-H / 2.0));
	}
	if (CamDist > 150000.0)
	{
		return; // (too far to see the trim)
	}
	// The sails trimmed to the wind: square yards braced round as it comes forward, booms and lateen yards swung out to
	// leeward (and the sail drawn the other way round for a wind from port).
	for (int32 r = 0; r < Rigs.Num() && r < Lay.NumRigs; ++r)
	{
		UStaticMeshComponent* C = Rigs[r];
		if (!C || !RigAngle.IsValidIndex(r))
		{
			continue;
		}
		const bool bSq = Lay.RigSquare.IsValidIndex(r) && Lay.RigSquare[r];
		double Want = 0.0;
		if (Set > 0)
		{
			Want = bSq ? SideWind * FMath::Clamp((180.0 - Beta) * 0.35, 0.0, 35.0) : SideWind * FMath::Clamp(Beta * 0.5 - 5.0, 5.0, 80.0);
		}
		const double Was = RigAngle[r];
		RigAngle[r] += FMath::Clamp(Want - RigAngle[r], -25.0 * H, 25.0 * H);
		if (FMath::Abs(RigAngle[r] - Was) > 0.05 || !bSettled)
		{
			const double Mirror = (!bSq && RigAngle[r] < 0.0) ? -1.0 : 1.0;
			C->SetRelativeTransform(FTransform(FRotator(0.0, RigAngle[r], 0.0), Lay.RigFoot.IsValidIndex(r) ? Lay.RigFoot[r] : FVector::ZeroVector, FVector(1.0, Mirror, 1.0)));
		}
	}
	if (Headsails)
	{
		const double Mirror = Set > 0 ? SideWind : 1.0;
		if (Mirror != HeadMirror)
		{
			HeadMirror = Mirror;
			Headsails->SetRelativeScale3D(FVector(1.0, Mirror, 1.0));
		}
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (Flag && CamDist < 100000.0)
	{
		// Streaming down the wind she feels, fluttering.
		const double Flutter = FMath::Sin(Now * 6.3 + Pos.X * 1e-3) * 6.0 + FMath::Sin(Now * 2.7) * 4.0;
		Flag->SetRelativeRotation(FRotator(0.0, FMath::FindDeltaAngleDegrees(Yaw, AppFrom) + Flutter, Flutter * 0.5));
	}
	if (Wheel && CamDist < 60000.0)
	{
		const double Helm = bSailing ? double(Orders.Helm) : FMath::Clamp(YawRate / FMath::Max(double(S.TurnDegPerSec), 1.0), -1.0, 1.0);
		const double Want = Lay.bTiller ? -30.0 * Helm : 200.0 * Helm;
		WheelAngle += FMath::Clamp(Want - WheelAngle, -240.0 * H, 240.0 * H);
		Wheel->SetRelativeRotation(Lay.bTiller ? FRotator(0.0, WheelAngle, 0.0) : FRotator(0.0, 0.0, WheelAngle));
	}
}

// ----------------------------------------------------------------------------------------------------
// The player's ship and her helm
// ----------------------------------------------------------------------------------------------------

namespace
{
	constexpr int32 HelmKey = 0x5B0B;
	constexpr int32 HelmNoteKey = 0x5B0C;

	/** "the wind on her starboard quarter", and so on. */
	FString PointOfSail(const AOceanShip& Ship)
	{
		const double Off = Ship.GetWindOffBow();
		const double Beta = FMath::Abs(Off);
		const TCHAR* Side = Off >= 0.0 ? TEXT("starboard") : TEXT("port");
		const double Close = Ship.GetSpec().ClosestToWindDeg;
		if (Beta < Close - 15.0)
		{
			return TEXT("head to wind: in irons");
		}
		if (Beta < Close + 10.0)
		{
			return FString::Printf(TEXT("close-hauled on the %s tack"), Side);
		}
		if (Beta < 110.0)
		{
			return FString::Printf(TEXT("the wind on her %s beam"), Side);
		}
		if (Beta < 165.0)
		{
			return FString::Printf(TEXT("the wind on her %s quarter"), Side);
		}
		return TEXT("running before the wind");
	}

	USpringArmComponent* ArmOf(ACharacter* Char)
	{
		return Char ? Char->FindComponentByClass<USpringArmComponent>() : nullptr;
	}

	/**
	 * Something to step onto close beside a ship lying still (a pier, a quay, another ship's deck), abreast of where
	 * the player stands (Local: in the ship's frame), over the side NearSide (-1 port, 1 starboard).
	 */
	bool FindStepAcross(const AOceanShip& Ship, const ACharacter& Char, const FVector& Local, double NearSide, double Tide, FVector& OutFeet)
	{
		const FOceanShipSpec& S = Ship.GetSpec();
		const double Along = FMath::Clamp(Local.X, -S.LengthM * 40.0, S.LengthM * 30.0);
		FCollisionQueryParams Q(SCENE_QUERY_STAT(OceanShipStepAcross), false, &Ship);
		Q.AddIgnoredActor(&Char);
		for (const double Out : { 120.0, 200.0 })
		{
			FVector From = Ship.GetActorLocation() + FRotator(0.0, Ship.GetHeading(), 0.0).RotateVector(FVector(Along, NearSide * (S.BeamM * 50.0 + Out), 0.0));
			From.Z = Tide + S.FreeboardM * 100.0 + 450.0;
			FHitResult Hit;
			if (Ship.GetWorld()->LineTraceSingleByObjectType(Hit, From, FVector(From.X, From.Y, Tide + 20.0), FCollisionObjectQueryParams(ECC_WorldStatic), Q) && Hit.ImpactNormal.Z > 0.7)
			{
				OutFeet = Hit.ImpactPoint;
				return true;
			}
		}
		return false;
	}
}

bool AProceduralOceanWorld::IsShipSpotTaken(const FVector& At) const
{
	const AOceanShip* Mine = PlayerShip.Get();
	return Mine && FVector::Dist2D(Mine->GetActorLocation(), At) < FMath::Max(3000.0, Mine->GetSpec().LengthM * 100.0);
}

void AProceduralOceanWorld::ForgetPlayerShip()
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (bAtHelm)
	{
		LeaveHelm(PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr);
	}
	if (AOceanShip* Mine = PlayerShip.Get())
	{
		Mine->Destroy();
	}
	for (const TWeakObjectPtr<AOceanShip>& Left : LeftShips)
	{
		if (Left.IsValid())
		{
			Left->Destroy();
		}
	}
	PlayerShip = nullptr;
	LeftShips.Reset();
}

void AProceduralOceanWorld::TakeHelm(AOceanShip* Ship, ACharacter* Char)
{
	if (!Ship || !Char)
	{
		return;
	}
	if (PlayerShip.Get() != Ship)
	{
		// The one sailed before lies at anchor where she is, until she is far astern.
		if (AOceanShip* Old = PlayerShip.Get())
		{
			Old->GetOrders().bAnchor = true;
			Old->GetOrders().Helm = 0.f;
			LeftShips.Add(Old);
		}
		LeftShips.Remove(Ship);
		// Out of the world's own lists: it no longer moves her, nor takes her in behind the player.
		bool bWasAnchored = false, bWasTiedUp = false;
		for (auto It = AnchoredShips.CreateIterator(); It; ++It)
		{
			if (It->Value.Get() == Ship)
			{
				bWasAnchored = true;
				It.RemoveCurrent();
			}
		}
		SailingShips.RemoveAll([Ship](const FSailingShip& S) { return S.Ship.Get() == Ship; });
		ShowShips.RemoveAll([Ship](const TWeakObjectPtr<AOceanShip>& S) { return S.Get() == Ship; });
		MooredShips.RemoveAll([&](const FMooredShip& M)
		{
			if (M.Ship.Get() != Ship)
			{
				return false;
			}
			bWasAnchored = bWasAnchored || M.bAnchored;
			bWasTiedUp = bWasTiedUp || !M.bAnchored;
			return true;
		});
		Ship->StartSailing(Weather);
		FOceanShipOrders& O = Ship->GetOrders();
		O.Helm = 0.f;
		O.bAnchor = bWasAnchored;
		if (bWasTiedUp)
		{
			// Still tied up where she lay: R casts off.
			Ship->BringAlongside(Ship->GetActorLocation(), Ship->GetHeading());
		}
		PlayerShip = Ship;
	}
	bAtHelm = true;
	if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->DisableMovement();
	}
	// Standing at the wheel (or by the tiller), carried with her as she rolls and pitches.
	Char->AttachToComponent(Ship->GetRootComponent(), FAttachmentTransformRules::KeepWorldTransform);
	const double HalfHeight = Char->GetCapsuleComponent() ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0;
	Char->SetActorRelativeLocation(Ship->GetHelmSpot() + FVector(0.0, 0.0, HalfHeight + 3.0));
	Char->SetActorRelativeRotation(FRotator::ZeroRotator);
	// The camera further out, to see her whole.
	if (USpringArmComponent* Arm = ArmOf(Char))
	{
		HelmArmWas = Arm->TargetArmLength;
		Arm->TargetArmLength = FMath::Max(Arm->TargetArmLength, float(FMath::Clamp(Ship->GetSpec().LengthM * 55.0, 450.0, 2600.0)));
	}
	ShowMessage(FString::Printf(TEXT("You have the helm of the %s."), *Ship->GetSpec().Name.ToLower()), EOceanMessage::Good, 2.5f, HelmNoteKey);
}

void AProceduralOceanWorld::LeaveHelm(ACharacter* Char)
{
	bAtHelm = false;
	if (AOceanShip* Mine = PlayerShip.Get())
	{
		Mine->GetOrders().Helm = 0.f;
	}
	if (!Char)
	{
		return;
	}
	Char->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	Char->SetActorRotation(FRotator(0.0, Char->GetActorRotation().Yaw, 0.0));
	if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
	{
		Move->SetMovementMode(MOVE_Falling);
	}
	if (USpringArmComponent* Arm = ArmOf(Char))
	{
		if (HelmArmWas > 0.f)
		{
			Arm->TargetArmLength = HelmArmWas;
		}
	}
	HelmArmWas = -1.f;
}

bool AProceduralOceanWorld::UpdateHelm(APlayerController* PC)
{
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	if (!Char)
	{
		return false;
	}
	UCharacterMovementComponent* Move = Char->GetCharacterMovement();
	AOceanShip* Mine = PlayerShip.Get();
	if (bAtHelm)
	{
		// (Gone from the helm some other way: the ship lost, or the player moved off her.)
		if (!Mine || Char->GetAttachParentActor() != Mine)
		{
			LeaveHelm(Char);
			return false;
		}
		const float Dt = GetWorld()->GetDeltaSeconds();
		FOceanShipOrders& O = Mine->GetOrders();
		// A and D put the helm over, a little at a time; let go, it comes back amidships.
		const float Want = (PC->IsInputKeyDown(EKeys::D) ? 1.f : 0.f) - (PC->IsInputKeyDown(EKeys::A) ? 1.f : 0.f);
		O.Helm = Want != 0.f ? FMath::Clamp(O.Helm + Want * 0.8f * Dt, -1.f, 1.f) : FMath::FInterpConstantTo(O.Helm, 0.f, Dt, 0.6f);
		const FString Name = Mine->GetSpec().Name.ToLower();
		const bool bBoat = OceanShips::IsOpenBoat(Mine->GetShipType());
		if (PC->WasInputKeyJustPressed(EKeys::W))
		{
			if (O.bAnchor)
			{
				ShowMessage(TEXT("The anchor is down: Q weighs it."), EOceanMessage::Warning, 2.5f, HelmNoteKey);
			}
			else
			{
				if (Mine->IsAlongside())
				{
					Mine->StartSailing(Weather);
					O.Sail = 0;
				}
				O.Sail = uint8(FMath::Min(int32(O.Sail) + 1, 2));
				static const TCHAR* Ship3[] = { TEXT("Sails furled."), TEXT("Topsails set (a reefed mainsail)."), TEXT("All sail set.") };
				static const TCHAR* Boat3[] = { TEXT("Oars in."), TEXT("Pulling easy."), TEXT("Pulling hard.") };
				ShowMessage(bBoat ? Boat3[O.Sail] : Ship3[O.Sail], EOceanMessage::Info, 2.f, HelmNoteKey);
			}
		}
		if (PC->WasInputKeyJustPressed(EKeys::S))
		{
			O.Sail = uint8(FMath::Max(int32(O.Sail) - 1, 0));
			static const TCHAR* Ship3[] = { TEXT("Sails furled."), TEXT("Sail shortened to the topsails (a reefed mainsail)."), TEXT("All sail set.") };
			static const TCHAR* Boat3[] = { TEXT("Oars in."), TEXT("Pulling easy."), TEXT("Pulling hard.") };
			ShowMessage(bBoat ? Boat3[O.Sail] : Ship3[O.Sail], EOceanMessage::Info, 2.f, HelmNoteKey);
		}
		if (PC->WasInputKeyJustPressed(EKeys::Q))
		{
			O.bAnchor = !O.bAnchor;
			if (O.bAnchor)
			{
				O.Sail = 0;
			}
			ShowMessage(O.bAnchor ? TEXT("Let go the anchor! She swings round to it, head to wind.") : TEXT("Anchor's aweigh. W sets sail."), EOceanMessage::Info, 2.5f, HelmNoteKey);
		}
		if (PC->WasInputKeyJustPressed(EKeys::R))
		{
			if (Mine->IsAlongside())
			{
				Mine->StartSailing(Weather);
				O.Sail = 0;
				ShowMessage(TEXT("Cast off. W sets sail."), EOceanMessage::Info, 2.5f, HelmNoteKey);
			}
			else
			{
				FVector At;
				double ToYaw = 0.0;
				FString What;
				if (FindAlongside(Mine, At, ToYaw, What))
				{
					O.Sail = 0;
					O.bAnchor = false;
					Mine->BringAlongside(At, ToYaw);
					ShowMessage(FString::Printf(TEXT("Bringing her alongside %s."), *What), EOceanMessage::Good, 2.5f, HelmNoteKey);
				}
				else
				{
					ShowMessage(What.IsEmpty() ? FString(TEXT("Nothing to come alongside: a pier, or a ship at anchor, within 30 m.")) : What, EOceanMessage::Warning, 3.f, HelmNoteKey);
				}
			}
		}
		if (PC->WasInputKeyJustPressed(EKeys::E))
		{
			LeaveHelm(Char);
			ShowMessage(FString::Printf(TEXT("You leave the helm of the %s."), *Name), EOceanMessage::Info, 2.f, HelmNoteKey);
			return true;
		}
		// How she goes, and the keys.
		const double Knots = Mine->GetSpeed() / 51.44;
		FString State;
		if (Mine->IsAlongside())
		{
			State = TEXT("Tied up alongside");
		}
		else if (O.bAnchor)
		{
			State = TEXT("At anchor");
		}
		else if (Mine->IsBlocked())
		{
			State = TEXT("Aground or blocked: steer clear");
		}
		else
		{
			State = FString::Printf(TEXT("%.1f knots"), FMath::Abs(Knots));
			if (Mine->GetShipType() != EOceanShipType::Rowboat) // (which has no sail)
			{
				State += TEXT(", ") + PointOfSail(*Mine);
			}
		}
		// (Short lines: a long one runs over the frame's edge on a small screen.)
		ShowMessage(FString::Printf(TEXT("At the helm of the %s. Wind %.0f knots.\n%s\nA/D steer   W/S %s   Q %s   R %s   E leave"), *Name, Mine->GetWindSpeed() * 1.944, *State,
			bBoat ? TEXT("oars") : TEXT("sail"), O.bAnchor ? TEXT("weigh") : TEXT("anchor"), Mine->IsAlongside() ? TEXT("cast off") : TEXT("alongside")), EOceanMessage::Info, 0.5f, HelmKey);
		return true;
	}
	// On a ship's deck by her wheel (or a boat's tiller): E takes the helm.
	if (!Move || Move->MovementMode != MOVE_Walking)
	{
		return false;
	}
	const UPrimitiveComponent* Base = Cast<UPrimitiveComponent>(Move->GetMovementBaseObject());
	AOceanShip* Under = Base ? Cast<AOceanShip>(Base->GetOwner()) : nullptr;
	const double HalfHeight = Char->GetCapsuleComponent() ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0;
	if (!Under)
	{
		// On a pier beside a ship the player brought alongside: E goes back aboard (the towns' own ships: FindMooredShipFromPier).
		TArray<AOceanShip*> Own;
		Own.Add(Mine);
		for (const TWeakObjectPtr<AOceanShip>& Left : LeftShips)
		{
			Own.Add(Left.Get());
		}
		for (AOceanShip* Ship : Own)
		{
			if (!Ship || !Ship->IsAlongside())
			{
				continue;
			}
			const FOceanShipSpec& S = Ship->GetSpec();
			const FVector Feet = Ship->GetActorTransform().InverseTransformPosition(Char->GetActorLocation() - FVector(0.0, 0.0, HalfHeight));
			if (FMath::Abs(Feet.X) > S.LengthM * 50.0 + 150.0 || FMath::Abs(Feet.Y) > S.BeamM * 50.0 + 400.0 || Feet.Z < -150.0 || Feet.Z > S.FreeboardM * 100.0 + 300.0)
			{
				continue;
			}
			if (PC->WasInputKeyJustPressed(EKeys::E))
			{
				BoardShip(Ship);
				return true;
			}
			ShowMessage(FString::Printf(TEXT("E: climb aboard the %s"), *S.Name.ToLower()), EOceanMessage::Info, 0.5f, HelmKey);
			return false;
		}
		return false;
	}
	if (!Under->HasModel())
	{
		return false;
	}
	const FVector Local = Under->GetActorTransform().InverseTransformPosition(Char->GetActorLocation());
	const FVector Helm = Under->GetHelmSpot();
	const bool bBoat = OceanShips::IsOpenBoat(Under->GetShipType());
	// By the rail of a ship lying still, with a pier (or another ship) beside her: E steps across. Within reach of the helm
	// (in a boat that is everywhere) only when looking out over that side.
	const bool bNearHelm = FVector::Dist2D(Local, Helm) <= (bBoat ? 260.0 : 230.0);
	const double LookOut = FMath::Sin(FMath::DegreesToRadians(PC->GetControlRotation().Yaw - Under->GetHeading()));
	if (!bNearHelm || FMath::Abs(LookOut) > 0.64)
	{
		const double NearSide = (bNearHelm ? LookOut : Local.Y) >= 0.0 ? 1.0 : -1.0;
		FVector Feet;
		if (FMath::Abs(Under->GetSpeed()) < 30.0 && Local.Y * NearSide > Under->GetSpec().BeamM * 50.0 - 240.0
			&& FindStepAcross(*Under, *Char, Local, NearSide, Weather ? double(Weather->GetTideZ()) : 0.0, Feet))
		{
			if (PC->WasInputKeyJustPressed(EKeys::E))
			{
				if (Char->TeleportTo(Feet + FVector(0.0, 0.0, HalfHeight + 5.0), Char->GetActorRotation()))
				{
					Move->StopMovementImmediately();
					Move->SetMovementMode(MOVE_Falling);
				}
				return true;
			}
			ShowMessage(TEXT("E: step across"), EOceanMessage::Info, 0.5f, HelmKey);
			return false;
		}
	}
	if (!bNearHelm)
	{
		return false;
	}
	if (PC->WasInputKeyJustPressed(EKeys::E))
	{
		TakeHelm(Under, Char);
		return true;
	}
	ShowMessage(FString::Printf(TEXT("E: take the %s"), bBoat ? TEXT("tiller") : TEXT("helm")), EOceanMessage::Info, 0.5f, HelmKey);
	return false;
}

bool AProceduralOceanWorld::FindAlongside(const AOceanShip* Ship, FVector& OutAt, double& OutYaw, FString& OutWhat) const
{
	const FOceanShipSpec& S = Ship->GetSpec();
	const FVector At = Ship->GetActorLocation();
	const double Heading = Ship->GetHeading();
	const FVector Fw = FRotator(0.0, Heading, 0.0).Vector(), Rt = FRotator(0.0, Heading + 90.0, 0.0).Vector();
	const double HalfB = S.BeamM * 50.0;
	const double Tide = Weather ? double(Weather->GetTideZ()) : 0.0;
	// A pier or a quay beside her: felt for across the water from both sides, along her length (with a tall
	// probe, that does not slip through between the piles under the deck).
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	FCollisionQueryParams Q(SCENE_QUERY_STAT(OceanShipAlongside), false, Ship);
	if (PC && PC->GetPawn())
	{
		Q.AddIgnoredActor(PC->GetPawn());
	}
	double BestDist = 1e9, BestSide = 0.0;
	for (const double Side : { 1.0, -1.0 })
	{
		int32 Hits = 0;
		double Near = 1e9;
		for (const double T : { -0.3, 0.0, 0.3 })
		{
			FVector From = At + Fw * (S.LengthM * 100.0 * T) + Rt * (Side * (HalfB + 20.0));
			From.Z = Tide + 220.0;
			FHitResult Hit;
			if (GetWorld()->SweepSingleByObjectType(Hit, From, From + Rt * (Side * 3000.0), FQuat::Identity, FCollisionObjectQueryParams(ECC_WorldStatic), FCollisionShape::MakeBox(FVector(10.0, 10.0, 170.0)), Q))
			{
				++Hits;
				Near = FMath::Min(Near, double(Hit.Distance));
			}
		}
		if (Hits >= 2 && Near < BestDist)
		{
			BestDist = Near;
			BestSide = Side;
		}
	}
	// Another ship lying still (at anchor, or tied up) nearer than that, with nothing between: lie beside her.
	const AOceanShip* Best = nullptr;
	double BestGap = FMath::Min(3000.0, BestDist);
	auto Consider = [&](const AOceanShip* Other)
	{
		if (!Other || Other == Ship)
		{
			return;
		}
		const double Gap = FVector::Dist2D(Other->GetActorLocation(), At) - Other->GetSpec().BeamM * 50.0 - HalfB;
		const double Eye = Tide + 250.0;
		FHitResult Between;
		if (Gap < BestGap && !GetWorld()->LineTraceSingleByObjectType(Between, FVector(At.X, At.Y, Eye), FVector(Other->GetActorLocation().X, Other->GetActorLocation().Y, Eye), FCollisionObjectQueryParams(ECC_WorldStatic), Q))
		{
			Best = Other;
			BestGap = Gap;
		}
	};
	for (const TPair<FIntPoint, TWeakObjectPtr<AOceanShip>>& It : AnchoredShips)
	{
		Consider(It.Value.Get());
	}
	for (const FMooredShip& M : MooredShips)
	{
		Consider(M.Ship.Get());
	}
	for (const TWeakObjectPtr<AOceanShip>& Left : LeftShips)
	{
		Consider(Left.Get());
	}
	for (const TWeakObjectPtr<AOceanShip>& Shown : ShowShips)
	{
		Consider(Shown.Get());
	}
	if (Best)
	{
		const double By = Best->GetHeading();
		const FVector Local = FRotator(0.0, By, 0.0).UnrotateVector(At - Best->GetActorLocation());
		const double Side = Local.Y >= 0.0 ? 1.0 : -1.0;
		const double Along = FMath::Clamp(Local.X, -Best->GetSpec().LengthM * 20.0, Best->GetSpec().LengthM * 20.0);
		OutAt = Best->GetActorLocation() + FRotator(0.0, By, 0.0).RotateVector(FVector(Along, Side * (Best->GetSpec().BeamM * 50.0 + HalfB + 70.0), 0.0));
		OutYaw = FMath::Abs(FMath::FindDeltaAngleDegrees(Heading, By)) <= 90.0 ? By : By + 180.0;
		OutWhat = FString::Printf(TEXT("the %s"), *Best->GetSpec().Name.ToLower());
		return true;
	}
	if (BestSide == 0.0)
	{
		return false;
	}
	OutAt = At + Rt * (BestSide * (BestDist - 50.0));
	OutYaw = Heading;
	// (Deep enough there for her.)
	if (Generator.IsValid() && Generator->GetHeight(OutAt.X, OutAt.Y) > Tide - S.DraftM * 100.0 - 30.0)
	{
		OutWhat = TEXT("Too shallow there for her to come alongside.");
		return false;
	}
	OutWhat = TEXT("the pier");
	return true;
}

void AProceduralOceanWorld::UpdateAboard()
{
	// Standing on a deck the player goes with the ship by themself; in the air (a jump, or let go of the wheel) the ship
	// would sail on from under them. So they are carried along with her until they land.
	const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	const UCharacterMovementComponent* Move = Char ? Char->GetCharacterMovement() : nullptr;
	const UPrimitiveComponent* Base = Move ? Cast<UPrimitiveComponent>(Move->GetMovementBaseObject()) : nullptr;
	AOceanShip* On = Base ? Cast<AOceanShip>(Base->GetOwner()) : (bAtHelm ? PlayerShip.Get() : nullptr);
	if (On)
	{
		AboardShip = On;
	}
	else if (!Move || Move->MovementMode != MOVE_Falling)
	{
		AboardShip = nullptr;
	}
	const AOceanShip* Ship = AboardShip.Get();
	if (!Ship)
	{
		return;
	}
	const FTransform Now(FRotator(0.0, Ship->GetHeading(), 0.0), FVector(Ship->GetActorLocation().X, Ship->GetActorLocation().Y, 0.0));
	if (!On)
	{
		const FOceanShipSpec& S = Ship->GetSpec();
		const FVector Local = AboardWas.InverseTransformPosition(Char->GetActorLocation());
		// (Her sides draw in towards the bow and the stern: beside them the player falls past the deck, and into the sea.)
		const double HalfHeight = Char->GetCapsuleComponent() ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0;
		const double FeetZ = Ship->GetActorTransform().InverseTransformPosition(Char->GetActorLocation() - FVector(0.0, 0.0, HalfHeight)).Z;
		const double LowestZ = OceanShipModels::FHull(Ship->GetShipType()).DeckZ(0.5) - 40.0; // (amidships her deck, or a boat's floor, is lowest)
		if (FMath::Abs(Local.X) < S.LengthM * 50.0 && FMath::Abs(Local.Y) < S.BeamM * 50.0 && FeetZ > LowestZ)
		{
			Char->AddActorWorldOffset(Now.TransformPosition(Local) - Char->GetActorLocation(), true);
		}
		else
		{
			AboardShip = nullptr; // (over the side)
		}
	}
	AboardWas = Now;
}

void AProceduralOceanWorld::UpdatePlayerShip(const FVector& View, float DeltaSeconds)
{
	UpdateSailTest();
	UpdateAboard();
	// The ships' windows and lanterns lit as the daylight goes.
	AOceanShip::SetNight(SkyCycle ? 1.f - FMath::SmoothStep(0.04f, 0.4f, SkyCycle->GetDaylight()) : 0.f);
	const double Range = ShipViewDistanceM * 100.0;
	LeftShips.RemoveAll([&](const TWeakObjectPtr<AOceanShip>& Left)
	{
		if (Left.IsValid() && FVector::Dist2D(Left->GetActorLocation(), View) <= Range * 1.2)
		{
			return false;
		}
		if (Left.IsValid())
		{
			Left->Destroy();
		}
		return true;
	});
	AOceanShip* Mine = PlayerShip.Get();
	if (!Mine)
	{
		return;
	}
	if (!bAtHelm && FVector::Dist2D(Mine->GetActorLocation(), View) > Range * 1.2)
	{
		// Left far astern.
		Mine->Destroy();
		PlayerShip = nullptr;
		return;
	}
	if (!Generator.IsValid() || !Mine->IsSailing())
	{
		return;
	}
	// On the bottom where it is too shallow for her; stopped by the shore, rocks or a pier ahead.
	const FOceanShipSpec& S = Mine->GetSpec();
	const FVector At = Mine->GetActorLocation();
	const double Tide = Weather ? double(Weather->GetTideZ()) : 0.0;
	Mine->SetRestingFloor(Generator->GetHeight(At.X, At.Y));
	const FVector Fw = FRotator(0.0, Mine->GetHeading(), 0.0).Vector();
	const double Ahead = S.LengthM * 50.0 + FMath::Max(Mine->GetSpeed(), 0.0) * 1.5 + 150.0;
	const FVector Bow = At + Fw * Ahead;
	const bool bShoal = Generator->GetHeight(Bow.X, Bow.Y) > Tide - S.DraftM * 100.0 + 20.0;
	bool bHit = false;
	if (!bShoal && Mine->GetSpeed() > 10.0)
	{
		FCollisionQueryParams Q(SCENE_QUERY_STAT(OceanShipAhead), false, Mine);
		if (const APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			Q.AddIgnoredActor(PC->GetPawn());
		}
		FVector From = At + Fw * (S.LengthM * 45.0);
		From.Z = Tide + 220.0;
		FHitResult Hit;
		// (As wide as her bows and as tall as a pier, so that she does not slip in among its piles.)
		bHit = GetWorld()->SweepSingleByObjectType(Hit, From, From + Fw * (Mine->GetSpeed() * 1.2 + 300.0), FQuat(FRotator(0.0, Mine->GetHeading(), 0.0)), FCollisionObjectQueryParams(ECC_WorldStatic),
			FCollisionShape::MakeBox(FVector(10.0, S.BeamM * 30.0, 170.0)), Q);
	}
	const bool bWasBlocked = Mine->IsBlocked();
	Mine->SetBlocked(bShoal || bHit);
	if ((bShoal || bHit) && !bWasBlocked && bAtHelm)
	{
		ShowMessage(bShoal ? TEXT("She touches bottom! Steer for deeper water.") : TEXT("Something ahead! She backs off it."), EOceanMessage::Warning, 3.f, HelmNoteKey);
	}
}

// ----------------------------------------------------------------------------------------------------
// The ships' tour stops (-OceanWorldTourOnly=N)
// ----------------------------------------------------------------------------------------------------

namespace
{
	/** Open water along Dir from From: deeper than MinDepthCm there, and at least half that all round within RadiusCm. */
	bool FindOpenWater(const FProcWorldGenerator& Gen, const FVector& From, const FVector& Dir, double MinDepthCm, double RadiusCm, FVector& Out)
	{
		for (double Away = 150000.0; Away < 3000000.0; Away += 25000.0)
		{
			const FVector P = From + Dir * Away;
			bool bOk = Gen.GetHeight(P.X, P.Y) < -MinDepthCm;
			for (int32 k = 0; k < 8 && bOk; ++k)
			{
				const FVector Q = P + FRotator(0.f, k * 45.f, 0.f).Vector() * RadiusCm;
				bOk = Gen.GetHeight(Q.X, Q.Y) < -MinDepthCm * 0.5;
			}
			if (bOk)
			{
				Out = FVector(P.X, P.Y, 0.0);
				return true;
			}
		}
		return false;
	}

	/** The row of ships the N1 and N2 stops show, smallest to biggest: each one's place along the row (cm from its middle). */
	const EOceanShipType RowOrder[] = { EOceanShipType::Rowboat, EOceanShipType::Longboat, EOceanShipType::Sloop, EOceanShipType::Schooner,
		EOceanShipType::Brigantine, EOceanShipType::Frigate, EOceanShipType::Galleon };
	const int32 RowCount = int32(UE_ARRAY_COUNT(RowOrder));
	double RowOffset(int32 Index)
	{
		const double Gap = 1500.0;
		double Total = 0.0, At = 0.0;
		for (int32 i = 0; i < RowCount; ++i)
		{
			const double Len = OceanShips::Spec(RowOrder[i]).LengthM * 100.0;
			if (i == Index)
			{
				At = Total + Len * 0.5;
			}
			Total += Len + (i + 1 < RowCount ? Gap : 0.0);
		}
		return At - Total * 0.5;
	}
}

void AProceduralOceanWorld::BuildShipTourStops(const FVector& Spawn, const FVector& Fwd)
{
	if (!Generator.IsValid())
	{
		return;
	}
	const FProcWorldGenerator& Gen = *Generator;
	auto AddStop = [this](const TCHAR* Name, const FVector& Loc, const FRotator& Rot, EOceanWeather Kind)
	{
		FTourStop S;
		S.Name = Name;
		S.Location = Loc;
		S.Rotation = Rot;
		S.Hour = 11.f;
		S.Weather = int32(Kind);
		TourStops.Add(S);
	};
	FVector Sea;
	if (FindOpenWater(Gen, Spawn, Fwd, 3000.0, 60000.0, Sea))
	{
		// The seven ships in a row (bows to the right) seen from abeam, then close on the frigate and the galleon, in
		// a calm sea and in a gale; then the view from the helm of a brigantine under sail, in fair weather and in the gale.
		TourSeaAt = Sea;
		TourSeaYaw = float(Fwd.Rotation().Yaw);
		const FVector Fw = FRotator(0.f, TourSeaYaw, 0.f).Vector(), Rt = FRotator(0.f, TourSeaYaw + 90.f, 0.f).Vector();
		const FVector Wide = Sea - Fw * 21000.0 + FVector(0, 0, 2200.0);
		const FVector Big = Sea + Rt * (RowOffset(5) + RowOffset(6)) * 0.5;
		const FVector Close = Big - Fw * 7500.0 - Rt * 2500.0 + FVector(0, 0, 500.0);
		const FRotator CloseLook = (Big + FVector(0, 0, 900.0) - Close).Rotation();
		AddStop(TEXT("N1_ShipsCalm"), Wide, FRotator(-5.f, TourSeaYaw, 0.f), EOceanWeather::Clear);
		AddStop(TEXT("N1b_ShipsCalmClose"), Close, CloseLook, EOceanWeather::Clear);
		AddStop(TEXT("N2_ShipsStorm"), Wide, FRotator(-5.f, TourSeaYaw, 0.f), EOceanWeather::Storm);
		AddStop(TEXT("N2b_ShipsStormClose"), Close, CloseLook, EOceanWeather::Storm);
		// (The brigantine is put out half a kilometre beyond the row; her place is the stop's.)
		const FVector HelmAt = Sea + Fw * 50000.0;
		AddStop(TEXT("N3_Helm"), HelmAt, FRotator::ZeroRotator, EOceanWeather::Fair);
		AddStop(TEXT("N3b_HelmStorm"), HelmAt, FRotator::ZeroRotator, EOceanWeather::Storm);
	}
	// The nearest wreck of each kind to the start.
	TArray<OceanWrecks::FSite> Sites;
	const double R = 2500000.0;
	OceanWrecks::GetSites(Gen, FVector2D(Spawn.X - R, Spawn.Y - R), FVector2D(Spawn.X + R, Spawn.Y + R), Sites);
	Sites.Sort([&Spawn](const OceanWrecks::FSite& A, const OceanWrecks::FSite& B)
	{
		return FVector::DistSquared2D(A.Location, Spawn) < FVector::DistSquared2D(B.Location, Spawn);
	});
	{
		// (How many of each kind lie round the start.)
		int32 Kinds[int32(OceanWrecks::EKind::Count)] = {};
		int32 Places[4] = {};
		for (const OceanWrecks::FSite& S : Sites)
		{
			++Kinds[int32(S.Kind)];
			++Places[int32(S.Place)];
		}
		FString Line;
		for (int32 k = 0; k < int32(OceanWrecks::EKind::Count); ++k)
		{
			Line += FString::Printf(TEXT(" %s %d"), OceanWrecks::KindName(OceanWrecks::EKind(k)), Kinds[k]);
		}
		UE_LOG(LogTemp, Display, TEXT("Ship tour: %d wrecks within %.0f km (beach %d, reef %d, floor %d, deep %d):%s"), Sites.Num(), R / 100000.0,
			Places[0], Places[1], Places[2], Places[3], *Line);
	}
	for (int32 k = 0; k < int32(OceanWrecks::EKind::Count); ++k)
	{
		const FString Name = FString::Printf(TEXT("N4%c_Wreck%s"), TCHAR('a' + k), OceanWrecks::KindName(OceanWrecks::EKind(k)));
		const OceanWrecks::FSite* Site = Sites.FindByPredicate([k](const OceanWrecks::FSite& S) { return int32(S.Kind) == k; });
		if (!Site)
		{
			UE_LOG(LogTemp, Display, TEXT("Ship tour: no %s within %.0f km of the start"), *Name, R / 100000.0);
			continue;
		}
		// From her side, a little above her, close enough to see in through the holes (under water but for the beach).
		const FVector Side = FRotator(0.f, Site->Rotation.Yaw + 90.f, 0.f).Vector();
		const bool bBeach = Site->Place == OceanWrecks::EPlace::Beach;
		const double Away = bBeach ? 3000.0 : 2000.0;
		FVector Cam = Site->Location + Side * Away - FRotator(0.f, Site->Rotation.Yaw, 0.f).Vector() * 700.0;
		const double Floor = Gen.GetHeight(Cam.X, Cam.Y);
		Cam.Z = bBeach ? FMath::Max(Floor, 0.0) + 260.0 : FMath::Min(FMath::Max(Floor + 250.0, Site->Location.Z + 450.0), -120.0);
		AddStop(*Name, Cam, (Site->Location + FVector(0, 0, 200.0) - Cam).Rotation(), EOceanWeather::Clear);
		UE_LOG(LogTemp, Display, TEXT("Ship tour: %s (place %d) at %.1f, %.1f km, %.1f m deep, %.1f km from the start"), *Name,
			int32(Site->Place), Site->Location.X / 100000.0, Site->Location.Y / 100000.0, -Site->Location.Z / 100.0,
			FVector::Dist2D(Site->Location, Spawn) / 100000.0);
	}
}

bool AProceduralOceanWorld::StartShipTourStop(APlayerController* PC, const FString& StopName)
{
	if (!TourStops.IsValidIndex(TourIndex) || !GetWorld())
	{
		return false;
	}
	const FTourStop& Stop = TourStops[TourIndex];
	auto PutOut = [this](EOceanShipType ShipType, const FVector& At, double ShipYaw) -> AOceanShip*
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AOceanShip* Ship = GetWorld()->SpawnActor<AOceanShip>(At, FRotator(0.0, ShipYaw, 0.0), Params);
		if (Ship)
		{
			Ship->SetShipType(ShipType);
			TourShips.Add(Ship);
		}
		return Ship;
	};
	if (StopName.StartsWith(TEXT("N1")) || StopName.StartsWith(TEXT("N2")))
	{
		// The row, put out once (they ride the waves where they are put, their sails set).
		if (!TourShips.ContainsByPredicate([](const TWeakObjectPtr<AOceanShip>& S) { return S.IsValid() && !S->IsSailing(); }))
		{
			const FVector Rt = FRotator(0.f, TourSeaYaw + 90.f, 0.f).Vector();
			for (int32 i = 0; i < RowCount; ++i)
			{
				PutOut(RowOrder[i], TourSeaAt + Rt * RowOffset(i), TourSeaYaw + 90.0);
			}
		}
		return false;
	}
	if (StopName.StartsWith(TEXT("N3")))
	{
		// The player at the brigantine's wheel, under all sail with the wind abeam, seen by their own camera.
		ACharacter* Char = Cast<ACharacter>(PC->GetPawn());
		if (!Char)
		{
			return false;
		}
		AOceanShip* Ship = PlayerShip.Get();
		if (!Ship)
		{
			const double WindTo = Weather ? double(Weather->GetWindToYaw()) : 0.0;
			Ship = PutOut(EOceanShipType::Brigantine, FVector(Stop.Location.X, Stop.Location.Y, 0.0), WindTo + 90.0);
		}
		if (!Ship)
		{
			return false;
		}
		if (!bAtHelm)
		{
			TakeHelm(Ship, Char);
		}
		Ship->GetOrders().Sail = 2;
		Ship->GetOrders().bAnchor = false;
		Ship->GetOrders().Helm = 0.f;
		PC->SetControlRotation(FRotator(-12.f, float(Ship->GetHeading()) + 25.f, 0.f));
		PC->SetViewTarget(Char);
		return true;
	}
	return false;
}
