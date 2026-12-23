// The species' models (see ProcPlantSpecies): every tree, bush, fern and small plant grown from its data. Included at the
// end of ProcPlantMeshes.cpp, whose helpers (tubes, leaves, the tree and conifer builders) it uses.
//
// Trees are grown at their real height (the foliage scales each one to its age): two forest-grown models (tall, a high
// narrow crown on a long clean trunk), one open-grown (shorter, spreading wide and low) and one young. A big tree has
// far more leaves than any budget allows, so each model is grown to a triangle budget: where it has to thin them, its
// leaves (needles, twigs) come out bigger and fewer, keeping the crown about as full.

#include "ProcPlantSpecies.h"

namespace
{
// ---------------------------------------------------------------------------------------------------------
// Shared
// ---------------------------------------------------------------------------------------------------------

ELeafShape SpLeafShape(EPlantLeaf L)
{
	switch (L)
	{
	case EPlantLeaf::Obovate: return ELeafShape::Obovate;
	case EPlantLeaf::Lobed: return ELeafShape::OakLobed;
	case EPlantLeaf::Palmate: return ELeafShape::Palmate;
	case EPlantLeaf::Serrated: return ELeafShape::Serrated;
	case EPlantLeaf::Lanceolate:
	case EPlantLeaf::Strap:
	case EPlantLeaf::Needle: return ELeafShape::Lanceolate;
	case EPlantLeaf::Deltoid: return ELeafShape::Deltoid;
	case EPlantLeaf::Round: return ELeafShape::Round;
	case EPlantLeaf::Pinnate: return ELeafShape::Pinnate;
	case EPlantLeaf::Spiny: return ELeafShape::Spiny;
	case EPlantLeaf::Scale: return ELeafShape::Scale;
	default: return ELeafShape::Oval;
	}
}

/** A leaf's width over its length. */
float SpLeafAspect(EPlantLeaf L)
{
	switch (L)
	{
	case EPlantLeaf::Obovate: return 0.6f;
	case EPlantLeaf::Lobed: return 0.62f;
	case EPlantLeaf::Palmate: return 0.9f;
	case EPlantLeaf::Serrated: return 0.68f;
	case EPlantLeaf::Lanceolate: return 0.24f;
	case EPlantLeaf::Strap: return 0.12f;
	case EPlantLeaf::Needle: return 0.1f;
	case EPlantLeaf::Deltoid: return 0.95f;
	case EPlantLeaf::Round: return 0.9f;
	case EPlantLeaf::Pinnate: return 0.42f;
	case EPlantLeaf::Spiny: return 0.5f;
	case EPlantLeaf::Scale: return 0.4f;
	default: return 0.55f;
	}
}

uint32 SpSeed(const FPlantSpecies& Sp, int32 Variant)
{
	return GetTypeHash(Sp.Key) * 2654435761u + uint32(Variant) * 40503u + 977u;
}

/** Tags the vertices From..To-1 as one part about Pivot (FProcModelSection::TagRange, with an end). */
void SpTagRange(FSection& S, int32 From, int32 To, const FVector& Pivot, int32 Tag, float Random)
{
	S.UV1.SetNumZeroed(S.Positions.Num());
	S.UV2.SetNumZeroed(S.Positions.Num());
	for (int32 i = FMath::Max(From, 0); i < FMath::Min(To, S.Positions.Num()); ++i)
	{
		S.UV1[i] = FVector2f(float(Pivot.X), float(Pivot.Y));
		S.UV2[i] = FVector2f(float(Pivot.Z), float(Tag) + 0.98f * FMath::Clamp(Random, 0.f, 1.f));
	}
}

/** Budgets thin leaves: fewer stations down each blade, and willow leaves further apart, while it lives. */
struct FSpLeafDetail
{
	float Stations0, Spacing0;
	FSpLeafDetail(float Stations, float Spacing) : Stations0(GLeafStations), Spacing0(GLeafSpacing)
	{
		GLeafStations = Stations;
		GLeafSpacing = Spacing;
	}
	~FSpLeafDetail()
	{
		GLeafStations = Stations0;
		GLeafSpacing = Spacing0;
	}
};

/** A fruit, nut or berry of the species' kind hanging (or lying) at At, its stalk up along Hang (cm). Slot S. */
void SpAddFruit(FSection& S, FProcRandom& Rng, EPlantFruit Kind, const FVector& At, float SizeCm, const FLinearColor& Col, float Sway)
{
	const float R = FMath::Max(SizeCm * 0.5f, 0.35f) * Rng.Range(0.85f, 1.15f);
	const FColor Skin = MakeColor(Vary(Col, Rng, 0.12f, 0.05f), Sway);
	const int32 Detail = R > 2.5f ? 1 : 0;
	switch (Kind)
	{
	case EPlantFruit::Pear:
		AddBlob(S, At - Up * (R * 1.1f), FVector(R, R, R * 0.95f), Detail, Skin);
		AddBlob(S, At - Up * (R * 0.35f), FVector(R * 0.62f, R * 0.62f, R * 0.8f), 0, Skin);
		break;
	case EPlantFruit::Long:
		AddBlob(S, At - Up * (R * 1.6f), FVector(R * 0.4f, R * 0.4f, R * 1.6f), Detail, Skin);
		break;
	case EPlantFruit::Cluster:
	{
		const int32 Count = Rng.RangeInt(4, 9);
		for (int32 i = 0; i < Count; ++i)
		{
			const float Br = R * Rng.Range(0.75f, 1.f);
			AddBlob(S, At - Up * (Br * 1.5f + Rng.Range(0.f, R * 3.f)) + RandomDisk(Rng, R * 1.6f), FVector(Br), 0, MakeColor(Vary(Col, Rng, 0.15f, 0.05f), Sway));
		}
		break;
	}
	case EPlantFruit::Nut:
		AddBlob(S, At - Up * (R * 1.2f), FVector(R * 0.8f, R * 0.8f, R * 1.1f), 0, Skin);
		AddBlob(S, At - Up * (R * 0.45f), FVector(R * 0.85f, R * 0.85f, R * 0.45f), 0, MakeColor(FLinearColor(0.12f, 0.1f, 0.05f), Sway)); // its cup
		break;
	case EPlantFruit::Burr:
		AddBlob(S, At - Up * R, FVector(R), 1, MakeColor(LerpColor(Col, FLinearColor(0.2f, 0.25f, 0.05f), 0.4f), Sway));
		for (int32 i = 0; i < 6; ++i)
		{
			const FVector Dir = RandomUnit(Rng);
			const FVector Tp[2] = { At - Up * R + Dir * (R * 0.8f), At - Up * R + Dir * (R * 1.35f) };
			const float Tr[2] = { R * 0.12f, 0.05f };
			const FColor Tc[2] = { Skin, Skin };
			AddTube(S, Tp, Tr, Tc, 3);
		}
		break;
	case EPlantFruit::Pod:
		AddBlob(S, At - Up * (R * 1.3f), FVector(R * 0.55f, R * 0.55f, R * 1.3f), Detail, Skin);
		break;
	case EPlantFruit::Big:
		AddBlob(S, At - Up * (R * 1.05f), FVector(R, R, R * 1.1f), FMath::Max(Detail, 1), Skin);
		break;
	default:
		AddBlob(S, At - Up * (R * 0.9f), FVector(R, R, R * 0.92f), Detail, Skin);
		break;
	}
}
} // namespace

// ---------------------------------------------------------------------------------------------------------
// The foot of a tree with a trunk of its own (see FTreeStyle::CutZ)
// ---------------------------------------------------------------------------------------------------------

namespace
{
void AddCutTrunk(FProcModel& M, FProcRandom& Rng, FWood& W, TArray<FColor>& C, int32 Sides, const FLinearColor& RootBark, float Buttress, float CutZ)
{
	FSection& S = M.Sections[0];
	// The roots first, to see how high they come up the trunk (the cut stays above them). (AddTreeRoots takes its own copy
	// of the random stream, so it grows the same roots again below.)
	FSection Scratch;
	AddTreeRoots(Scratch, Rng, W.P, W.R, RootBark, Buttress);
	float RootTop = 0.f;
	for (const FVector3f& P : Scratch.Positions)
	{
		RootTop = FMath::Max(RootTop, P.Z);
	}
	const float TopZ = float(W.P.Last().Z);
	// (No higher than 7.5 m: the material draws the foot in from no further than its displacement limit.)
	const float Cut = FMath::Clamp(FMath::Max(CutZ, RootTop + 30.f), 100.f, FMath::Min(TopZ * 0.6f, 750.f));
	// A ring of the trunk exactly at the cut.
	int32 Ci = 1;
	while (Ci < W.P.Num() - 1 && W.P[Ci].Z < Cut)
	{
		++Ci;
	}
	if (FMath::Abs(float(W.P[Ci].Z) - Cut) > 2.f)
	{
		const float t = FMath::Clamp(float((Cut - W.P[Ci - 1].Z) / FMath::Max(W.P[Ci].Z - W.P[Ci - 1].Z, 1.0)), 0.f, 1.f);
		const FVector NewP = FMath::Lerp(W.P[Ci - 1], W.P[Ci], double(t));
		const float NewR = FMath::Lerp(W.R[Ci - 1], W.R[Ci], t);
		const FColor NewC = C[Ci];
		W.P.Insert(NewP, Ci);
		W.R.Insert(NewR, Ci);
		C.Insert(NewC, Ci);
	}
	const int32 First = S.Positions.Num();
	AddLimb(S, W, C, Sides);
	const int32 FootEnd = First + Ci * (Sides + 1); // (AddTube lays the rings down one after another)
	const int32 RootFirst = S.Positions.Num();
	AddTreeRoots(S, Rng, W.P, W.R, RootBark, Buttress);
	const FVector Centre = W.P[Ci];
	const FVector Dir = (W.P[FMath::Min(Ci + 1, W.P.Num() - 1)] - W.P[Ci - 1]).GetSafeNormal();
	const float Rnd = PartRandom(uint32(First), uint32(Ci));
	SpTagRange(S, First, FootEnd, Centre, 4, Rnd);
	SpTagRange(S, RootFirst, S.Positions.Num(), Centre, 4, Rnd);

	FProcModelSocket Sock;
	Sock.Name = TEXT("BoleCut");
	Sock.Location = Centre;
	Sock.Rotation = FQuat::FindBetweenNormals(FVector::UpVector, Dir).Rotator();
	Sock.Scale = FVector(W.R[Ci], FMath::Max(RootTop, 1.f), FMath::Max(Buttress, 0.001f));
	M.Sockets.Add(Sock);
	const FLinearColor Lin = FLinearColor::FromSRGBColor(C[Ci]);
	FProcModelSocket Colour;
	Colour.Name = TEXT("BoleColour");
	Colour.Location = FVector(Lin.R, Lin.G, Lin.B) * 100.0;
	M.Sockets.Add(Colour);
}

/** Fruit, nuts and blossom of a species (FTreeStyle::Fruit 4), out along the leafy twigs (or on the trunk and limbs: cacao). */
void FTreeBuilder::AddSpeciesFruit(FSection& Leaves, const TArray<FSpot>& Spots)
{
	const EPlantFruit Kind = EPlantFruit(St.FruitShape);
	const bool bBlossom = St.PetalCol != FLinearColor::Black;
	const int32 Step = FMath::Max(1, Spots.Num() / 260);
	const FColor Heart = MakeColor(FLinearColor(0.85f, 0.7f, 0.15f), 0.6f);
	const FColor Stalk = MakeColor(FLinearColor(0.10f, 0.12f, 0.03f), 0.6f);
	const float Petal = FMath::Clamp(St.FruitCm * 0.45f, 0.8f, 4.f) * (Kind == EPlantFruit::None ? 1.6f : 1.f);
	for (int32 i = 0; i < Spots.Num(); i += Step)
	{
		const FSpot& Spot = Spots[i];
		if (bBlossom)
		{
			const int32 Flowers = Rng.RangeInt(2, 4);
			for (int32 f = 0; f < Flowers; ++f)
			{
				const FVector At = Spot.P + RandomUnit(Rng) * (Petal * 2.5f);
				const FVector Facing = (RandomUnit(Rng) + Up * 0.6f + Spot.D * 0.3f).GetSafeNormal();
				const int32 First = Leaves.Positions.Num();
				const float Size = Petal * Rng.Range(0.85f, 1.15f);
				AddPetalRing(Leaves, Rng, At, Facing, 5, Size, Size * 0.8f, Vary(St.PetalCol, Rng, 0.06f, 0.04f), 0.25f);
				AddBlob(Leaves, At + Facing * 0.2f, FVector(Size * 0.22f), 0, Heart);
				for (int32 v = First; v < Leaves.Colors.Num(); ++v)
				{
					Leaves.Colors[v].A = 153;
				}
				Leaves.TagRange(First, At, 2, Rng.Unit());
			}
		}
		if (Kind == EPlantFruit::None || Kind == EPlantFruit::Cone || Kind == EPlantFruit::Pod)
		{
			continue;
		}
		const int32 Fruits = Kind == EPlantFruit::Big ? 1 : Rng.RangeInt(1, Kind == EPlantFruit::Cluster ? 1 : 3);
		for (int32 f = 0; f < Fruits; ++f)
		{
			const int32 First = Leaves.Positions.Num();
			const FVector HangAt = Spot.P + RandomDisk(Rng, St.FruitCm * 0.8f);
			const FVector Bottom = HangAt - Up * FMath::Max(St.FruitCm * 0.3f, 1.2f) + RandomDisk(Rng, 0.6f);
			const FVector Tp[2] = { HangAt, Bottom };
			const float Tr[2] = { FMath::Max(0.12f, St.FruitCm * 0.04f), FMath::Max(0.1f, St.FruitCm * 0.03f) };
			const FColor Tc[2] = { Stalk, Stalk };
			AddTube(Leaves, Tp, Tr, Tc, 3);
			SpAddFruit(Leaves, Rng, Kind, Bottom, St.FruitCm, St.FruitCol, 0.65f);
			Leaves.TagRange(First, HangAt, 3, Rng.Unit());
		}
	}
	if (Kind == EPlantFruit::Pod)
	{
		// Pods straight out of the trunk and the big limbs (cacao, jackfruit).
		int32 Pods = 0;
		for (const FNode& N : Nodes)
		{
			if (N.R < Trunk * 0.35f || Rng.Unit() < 0.6f || Pods > 40)
			{
				continue;
			}
			const FVector Side = Horizontal(Rng.Range(0.f, 2.f * PI));
			const FVector At = N.P + Side * (N.R * 0.95f);
			const int32 First = Leaves.Positions.Num();
			SpAddFruit(Leaves, Rng, Kind, At, St.FruitCm, St.FruitCol, 0.1f);
			Leaves.TagRange(First, At, 3, Rng.Unit());
			++Pods;
		}
	}
}

// ---------------------------------------------------------------------------------------------------------
// Broad-leaved trees, pines and dead trees
// ---------------------------------------------------------------------------------------------------------

FProcModel SpBroadleaf(const FPlantSpecies& Sp, int32 Variant, float Density)
{
	const float H = ProcPlantSpecies::ModelHeightCm(Sp, Variant);
	const bool bDead = Sp.Form == EPlantForm::Dead;
	const bool bOpen = Variant == 2;
	const bool bYoung = Variant == 3 && !bDead;
	const float Hm = H / 100.f;
	FTreeStyle St;
	St.Hmin = St.Hmax = H;
	St.Bark = Sp.BarkColor;
	St.BarkPattern = Sp.Bark == EPlantBark::Birch ? 1 : (Sp.Form == EPlantForm::Pine && Sp.Bark == EPlantBark::Plated ? 2 : 0);
	St.Buttress = bYoung ? 0.f : Sp.Buttress;
	const float Stout = bOpen ? 1.2f : (bYoung ? 0.7f : 1.f);
	St.TrunkRadius = Sp.TrunkRatio * (Hm > 20.f ? 0.5f : 0.56f) * Stout; // (the ratio is thickness, this a radius)
	St.Lean = 0.05f;
	St.Wander = 0.02f;
	St.Fork = bOpen ? 0.35f : 0.12f;
	// Grown in the woods a tree reaches up for the light: a high, narrow crown on a long clean trunk. In the open it
	// spreads wide and low.
	const float Width = Sp.CrownWidth * (bOpen ? 1.f : (bYoung ? 0.75f : (Variant == 1 ? 0.58f : 0.66f)));
	St.CrownRadius = 0.5f * Width;
	St.CrownBase = bOpen ? FMath::Max(0.1f, Sp.CrownBase * 0.45f) : (bYoung ? 0.28f : FMath::Min(Sp.CrownBase * (Variant == 1 ? 1.12f : 1.f), 0.7f));
	St.CrownMax = 0.45f;
	St.Round = 0.55f;
	St.TrunkTop = 0.86f;
	St.TrunkTaper = 0.85f;
	St.TrunkEnd = 0.18f;
	St.ElevLow = 24.f;
	St.ElevHigh = 60.f;
	St.LimbMin = 6;
	St.LimbMax = 9;
	switch (Sp.Crown)
	{
	case EPlantCrown::Oval:
		St.CrownMax = 0.42f; St.Round = 0.62f; St.ElevLow = 32.f;
		break;
	case EPlantCrown::Broad:
		St.Round = 0.45f; St.TrunkTop = 0.72f; St.TrunkTaper = 0.62f; St.TrunkEnd = 0.32f; St.ElevLow = 14.f; St.ElevHigh = 55.f;
		St.Fork += 0.15f; St.LimbMin = 5; St.LimbMax = 7; St.Gnarl = 0.35f;
		break;
	case EPlantCrown::Columnar:
		St.CrownMax = 0.4f; St.Round = 0.5f; St.TrunkTop = 0.95f; St.TrunkTaper = 0.95f; St.Lean = 0.02f; St.Wander = 0.008f; St.Fork = 0.f;
		St.LimbMin = 12; St.LimbMax = 16; St.ElevLow = 62.f; St.ElevHigh = 74.f; St.SecMin = 2; St.SecMax = 3; St.CrownBase = FMath::Min(St.CrownBase, 0.12f);
		break;
	case EPlantCrown::Conical:
		St.CrownMax = 0.28f; St.Round = 0.8f; St.TrunkTop = 0.95f; St.TrunkTaper = 0.95f; St.Fork = 0.02f;
		St.LimbMin = 10; St.LimbMax = 14; St.ElevLow = 10.f; St.ElevHigh = 45.f; St.SecMin = 3; St.SecMax = 4;
		break;
	case EPlantCrown::Umbrella:
		St.CrownBase = FMath::Max(St.CrownBase, bYoung ? 0.4f : 0.58f); St.CrownMax = 0.3f; St.Round = 0.32f; St.Squash = 0.4f; St.Fork = 0.6f;
		St.TrunkTop = 0.8f; St.TrunkEnd = 0.36f; St.ElevLow = 28.f; St.ElevHigh = 48.f; St.LimbMin = 5; St.LimbMax = 7; St.Lean = 0.1f;
		break;
	case EPlantCrown::Vase:
		St.CrownMax = 0.65f; St.Round = 0.5f; St.TrunkTop = 0.6f; St.TrunkTaper = 0.6f; St.TrunkEnd = 0.3f; St.ElevLow = 48.f; St.ElevHigh = 72.f; St.Fork = 0.4f;
		break;
	case EPlantCrown::Irregular:
		St.Round = 0.5f; St.Lean = 0.12f; St.Wander = 0.05f; St.Fork = 0.45f; St.TrunkTop = 0.66f; St.TrunkTaper = 0.6f; St.TrunkEnd = 0.32f; St.Gnarl = 0.55f;
		break;
	default:
		break;
	}
	if (Sp.Leaf == EPlantLeaf::Lobed)
	{
		St.Gnarl = FMath::Max(St.Gnarl, 0.45f); // oaks
	}
	if (bOpen)
	{
		St.Gnarl += 0.1f;
	}
	St.LimbStart = FMath::Max(St.CrownBase * 0.92f, 0.06f);
	St.LimbEnd = FMath::Lerp(St.CrownBase, 1.f, 0.55f);
	St.bDeciduous = Sp.LosesLeaves();

	// Leaves: tufts spread over the crown, as many as a crown this big takes, fewer and bigger where the budget thins them.
	const float Rm = St.CrownRadius * Hm, Dm = Hm * (1.f - St.CrownBase);
	const float Area = 2.f * PI * Rm * Dm * 0.8f + PI * Rm * Rm * 0.5f; // m2
	const float LeafScale = FMath::Clamp(FMath::Pow(1.f / FMath::Max(Density, 0.01f), 0.35f), 1.f, 3.5f);
	ELeafShape Shape = SpLeafShape(Sp.Leaf);
	St.TuftR = FMath::Clamp(55.f * FMath::Sqrt(Hm / 10.f), 30.f, 140.f) * FMath::Sqrt(LeafScale);
	St.Tufts = FMath::Max(8, int32(0.55f * Area * FMath::Square(70.f / St.TuftR) * FMath::Min(Density, 1.5f)));
	St.Sprays = 6;
	St.SprayLeaves = Sp.LeafCm < 6.f ? 24 : 18;
	// (Very small leaves are drawn a few to a card: one by one they would not show on a tree.)
	St.LeafLen = FMath::Max(Sp.LeafCm * (Sp.Leaf == EPlantLeaf::Pinnate ? 0.9f : 1.5f), 7.f) * LeafScale;
	St.LeafAspect = SpLeafAspect(Sp.Leaf);
	St.Hang = Sp.Leaf == EPlantLeaf::Lanceolate ? 0.25f : 0.12f;
	if (Sp.Form == EPlantForm::Pine)
	{
		St.Foliage = ETreeFoliage::Needles;
		St.Sprays = 10;
		St.SprayLeaves = FMath::Clamp(int32(56.f * FMath::Sqrt(FMath::Min(Density, 1.f))), 14, 64);
		St.LeafLen = FMath::Max(Sp.LeafCm, 2.f) * FMath::Sqrt(LeafScale);
		St.TuftR *= 0.85f;
	}
	else if (Sp.Form == EPlantForm::Weeping)
	{
		St.Foliage = ETreeFoliage::Weeping;
		St.Hang = 0.5f;
		St.Round = 0.5f;
		St.CrownMax = 0.5f;
	}
	else if (bDead)
	{
		St.Foliage = ETreeFoliage::None;
		St.Tufts = FMath::Max(16, int32(34.f * Hm / 8.f));
		St.TuftR = 45.f * FMath::Sqrt(Hm / 8.f);
		St.Gnarl = 0.35f;
		St.bDeciduous = false;
	}
	if (!bDead && (Sp.HasFruit() || Sp.FlowerColor != FLinearColor::Black) && !bYoung)
	{
		St.Fruit = 4;
		St.FruitShape = int32(Sp.Fruit);
		St.FruitCol = Sp.FruitColor;
		St.FruitCm = Sp.FruitCm * FMath::Min(FMath::Sqrt(LeafScale), 1.5f);
		St.PetalCol = Sp.FlowerColor;
	}
	// The foot of its own: the clean trunk up to under its first limbs (young trees have none).
	if (!bYoung)
	{
		St.CutZ = FMath::Clamp(H * St.LimbStart * 0.82f, 150.f, H * 0.45f);
	}
	TArray<FLinearColor> Tones = { Sp.LeafColor, Sp.LeafColor * FLinearColor(1.12f, 1.08f, 0.95f), Sp.LeafColor * FLinearColor(0.9f, 0.95f, 1.05f) };
	const FSpLeafDetail Detail(Hm > 12.f ? 0.72f : 0.86f, LeafScale);
	return FTreeBuilder(St, Shape, SpSeed(Sp, Variant), Tones).Build();
}

// ---------------------------------------------------------------------------------------------------------
// Spruces, firs, larches, hemlocks, cedars
// ---------------------------------------------------------------------------------------------------------

FProcModel SpConifer(const FPlantSpecies& Sp, int32 Variant, float Density)
{
	const float H = ProcPlantSpecies::ModelHeightCm(Sp, Variant);
	const bool bOpen = Variant == 2, bYoung = Variant == 3;
	FConiferStyle Con;
	Con.Hmin = Con.Hmax = H;
	Con.TrunkRadius = Sp.TrunkRatio * 0.52f * (bOpen ? 1.15f : (bYoung ? 0.8f : 1.f));
	Con.CrownBase = bOpen ? Sp.CrownBase * 0.3f : (bYoung ? 0.06f : Sp.CrownBase * (Variant == 1 ? 1.15f : 1.f));
	Con.CrownRadius = 0.5f * Sp.CrownWidth * (bOpen ? 1.1f : (bYoung ? 0.9f : 0.85f));
	Con.bFlatTop = Sp.Form == EPlantForm::FlatConifer || Sp.Crown == EPlantCrown::Umbrella || Sp.Crown == EPlantCrown::Broad;
	Con.Cone = Sp.Crown == EPlantCrown::Columnar ? 1.3f : (Sp.Crown == EPlantCrown::Oval ? 0.7f : 0.85f);
	const bool bFlatNeedles = !(Sp.Bark == EPlantBark::Scaly || Sp.Leaf == EPlantLeaf::Scale);
	Con.Needles = bFlatNeedles ? ENeedleSet::Flat : ENeedleSet::Brush;
	if (bFlatNeedles)
	{
		Con.ElevLow = 4.f; Con.ElevHigh = 48.f; Con.Droop = 0.06f; Con.TipUp = 0.08f; Con.TwigShare = 0.32f;
	}
	if (Con.bFlatTop)
	{
		Con.ElevLow = 10.f; Con.ElevHigh = 24.f; Con.Droop = 0.12f; Con.TipUp = 0.02f; Con.TwigShare = 0.4f;
		Con.GapLow = 96.f; Con.GapHigh = 50.f; Con.RingLow = 7; Con.RingHigh = 7;
	}
	if (Sp.Habit == EPlantHabit::DeciduousNeedles)
	{
		Con.bDeciduous = true;
		Con.ElevLow = -5.f; Con.Droop = 0.15f; Con.Hang = 40.f;
	}
	Con.Bark = Sp.BarkColor;
	Con.Inner = Sp.LeafColor * 0.85f;
	Con.Outer = Sp.LeafColor * FLinearColor(2.1f, 2.1f, 1.6f);
	Con.Snow = Sp.Key == TEXT("SnowySpruce") ? 0.75f : 0.f;
	// Big trees on a budget: their twigs, needles and the gaps between their whorls grow (about as the square root of the
	// tree's height, and more where the budget is tight).
	const float Sc = FMath::Clamp(FMath::Sqrt(H / 1200.f) / FMath::Sqrt(FMath::Max(Density, 0.02f)), 1.f, 9.f);
	Con.Scale = Sc;
	Con.GapLow *= Sc; Con.GapHigh *= Sc; Con.TwigGap *= Sc; Con.TwigWidth *= Sc; Con.Hang *= Sc;
	Con.NeedleLen = FMath::Max(Sp.LeafCm, 1.2f) * Sc;
	Con.NeedleWidth = 0.4f * FMath::Pow(Sc, 0.75f);
	Con.NeedleGap = (bFlatNeedles ? 1.5f : 2.f) * Sc;
	if (!bYoung)
	{
		Con.CutZ = FMath::Clamp(H * Con.CrownBase * 0.7f, 110.f, FMath::Min(H * 0.35f, 600.f));
	}
	return ConiferTree(Con, SpSeed(Sp, Variant));
}

// ---------------------------------------------------------------------------------------------------------
// Palms and tree ferns: a trunk and a crown of fronds
// ---------------------------------------------------------------------------------------------------------

/** One frond: an arching rib from Top with leaflets (palms: folded in a V) or pinnae (ferns) down both sides. */
void SpAddFrond(FSection& Fronds, FProcRandom& Rng, const FVector& Top, float Yaw, float Elev, float L, float Droop, int32 Leaflets, float LeafMax, float LeafW,
	const FLinearColor& Base, const FLinearColor& TipCol, bool bFern, bool bDead)
{
	const FVector HDir = Horizontal(Yaw);
	auto Rib = [&](float s) { return Top + HDir * (L * s * FMath::Cos(Elev)) + Up * (L * s * FMath::Sin(Elev) - Droop * L * s * s); };
	TArray<FVector> P;
	TArray<float> R;
	TArray<FColor> C;
	for (int32 k = 0; k <= 10; ++k)
	{
		const float s = k / 10.f;
		P.Add(Rib(s));
		R.Add(FMath::Lerp(FMath::Max(L * 0.009f, 1.f), 0.4f, s));
		C.Add(MakeColor(LerpColor(Base * 0.8f, TipCol, s), 0.35f + 0.65f * s));
	}
	AddTube(Fronds, P, R, C, 5);
	for (int32 k = 0; k < Leaflets; ++k)
	{
		const float s = FMath::Lerp(bFern ? 0.08f : 0.12f, 0.97f, float(k) / FMath::Max(Leaflets - 1, 1));
		const FVector Q = Rib(s);
		const FVector T = (Rib(FMath::Min(s + 0.02f, 1.f)) - Rib(FMath::Max(s - 0.02f, 0.f))).GetSafeNormal();
		const FVector Side = FVector::CrossProduct(T, Up).GetSafeNormal();
		const float Len = LeafMax * FMath::Pow(FMath::Sin(PI * (0.08f + 0.92f * s)), bFern ? 0.9f : 0.7f) + LeafMax * 0.1f;
		for (int32 Sign = -1; Sign <= 1; Sign += 2)
		{
			const FVector Dir = (Side * Sign + T * (bFern ? 0.25f : 0.45f) - Up * (bDead ? 0.9f : Rng.Range(0.2f, 0.6f))).GetSafeNormal();
			const FVector TipP = Q + Dir * Len - Up * (Len * 0.1f);
			FVector FaceUp = FVector::CrossProduct(T, Dir).GetSafeNormal();
			FaceUp = FaceUp.Z >= 0 ? FaceUp : -FaceUp;
			const FVector Shade = (FaceUp * 0.6f + Up * 0.5f).GetSafeNormal();
			const float Sway = 0.4f + 0.6f * s;
			const FColor BaseC = MakeColor(LerpColor(Base, TipCol, s * 0.5f), Sway);
			const FColor TipC = MakeColor(LerpColor(Base, TipCol, 0.4f + s * 0.6f), FMath::Min(1.f, Sway + 0.1f));
			const FVector Along = (TipP - Q).GetSafeNormal();
			FVector Face = (FaceUp - Along * FVector::DotProduct(FaceUp, Along)).GetSafeNormal();
			Face = Face.IsNearlyZero() ? AnyPerpendicular(Along) : Face;
			const float LenQ = float(FVector::Dist(Q, TipP));
			if (bFern)
			{
				AddCompoundBlade(Fronds, Q, Along, Face, LenQ, LeafW * 2.2f, 0.08f, Shade, BaseC, TipC);
			}
			else
			{
				AddLeafBlade(Fronds, ELeafShape::Lanceolate, Q, Along, Face, LenQ, LeafW, 0.1f, -0.28f, 0.f, Shade, BaseC, TipC, BaseC);
			}
		}
	}
}

/** A trunk up a gentle curve from the ground to Top (palm rings, or a tree fern's shaggy one); returns the curve's top. */
FVector SpPalmTrunk(FProcModel& M, FProcRandom& Rng, float TrunkH, float R0, float Bend, bool bFern, const FLinearColor& BarkCol)
{
	FSection& Wood = M.Sections[0];
	const FVector BendDir = Horizontal(Rng.Range(0.f, 2.f * PI));
	const FVector P0(0, 0, -50);
	const FVector P1(0, 0, TrunkH * 0.5f);
	const FVector Top = BendDir * (TrunkH * Bend) + Up * TrunkH;
	auto Curve = [&](float t) { return P0 * ((1 - t) * (1 - t)) + P1 * (2 * (1 - t) * t) + Top * (t * t); };
	const int32 Rings = FMath::Clamp(int32(TrunkH / 24.f), 12, 120);
	const float R1 = R0 * (bFern ? 0.85f : 0.72f);
	const FLinearColor Light = Vary(BarkCol, Rng, 0.1f, 0.04f);
	const FLinearColor Dark = Light * (bFern ? 0.55f : 0.62f);
	TArray<FVector> P;
	TArray<float> R;
	TArray<FColor> C;
	for (int32 i = 0; i <= Rings; ++i)
	{
		const float t = float(i) / Rings;
		P.Add(Curve(t));
		float Rad = FMath::Lerp(R0, R1, t) * (bFern ? Rng.Range(0.94f, 1.08f) : (i % 2 == 0 ? 1.07f : 0.97f));
		if (i < 3)
		{
			Rad *= (i == 0 ? 1.7f : (i == 1 ? 1.3f : 1.1f));
		}
		R.Add(Rad);
		C.Add(MakeColor(bFern ? Light * Rng.Range(0.6f, 1.1f) : (i % 2 == 0 ? Light : Dark), t * t * 0.3f));
	}
	AddTube(Wood, P, R, C, 10);
	const FVector Mid = Curve(0.5f);
	FProcModel::FCapsule Lower;
	Lower.Center = CapsuleAlong(FVector::ZeroVector, Mid, Lower.Rotation, Lower.Length);
	Lower.Radius = R0;
	M.Capsules.Add(Lower);
	FProcModel::FCapsule Upper;
	Upper.Center = CapsuleAlong(Mid, Top, Upper.Rotation, Upper.Length);
	Upper.Radius = R1;
	M.Capsules.Add(Upper);
	return Top;
}

FProcModel SpFrondTree(const FPlantSpecies& Sp, int32 Variant, float Density)
{
	const bool bFern = Sp.Form == EPlantForm::TreeFern;
	FProcModel M;
	M.Sections.SetNum(2);
	FProcRandom Rng(SpSeed(Sp, Variant));
	const float H = ProcPlantSpecies::ModelHeightCm(Sp, Variant);
	const bool bYoung = Variant == 3;
	const float FrondL = FMath::Min(Sp.LeafCm * (bYoung ? 0.7f : 1.f) * (Variant == 1 ? 0.9f : 1.f), H * 0.6f);
	const float TrunkH = FMath::Max(H - FrondL * 0.3f, H * 0.45f);
	const float R0 = FMath::Max(Sp.TrunkRatio * H * 0.5f, bFern ? 9.f : 12.f) * (bYoung ? 1.2f : 1.f);
	const float Bend = Sp.bCoast ? Rng.Range(0.05f, 0.2f) : Rng.Range(0.f, 0.04f);
	const FVector Top = SpPalmTrunk(M, Rng, TrunkH, R0, Bend, bFern, Sp.BarkColor);
	FSection& Wood = M.Sections[0];
	FSection& Fronds = M.Sections[1];
	AddBlob(Wood, Top + Up * 6.f, FVector(R0 * 0.9f, R0 * 0.9f, R0 * 1.1f), 1, MakeColor(bFern ? Sp.BarkColor : FLinearColor(0.12f, 0.12f, 0.05f), 0.3f));

	// Fruit under the crown: coconuts, or bunches of dates and palm nuts.
	if (Sp.HasFruit() && !bYoung)
	{
		const int32 Bunches = Sp.Fruit == EPlantFruit::Round ? Rng.RangeInt(4, 8) : Rng.RangeInt(2, 4);
		for (int32 b = 0; b < Bunches; ++b)
		{
			const FVector Hang = Top + Horizontal(Rng.Range(0.f, 2.f * PI)) * (R0 * Rng.Range(1.f, 1.6f)) - Up * Rng.Range(R0 * 0.8f, R0 * 2.f);
			if (Sp.Fruit == EPlantFruit::Cluster)
			{
				for (int32 n = 0; n < 16; ++n)
				{
					const float Fr = Sp.FruitCm * 0.5f * Rng.Range(0.8f, 1.2f);
					AddBlob(Wood, Hang + RandomUnit(Rng) * FVector(14.f, 14.f, 24.f), FVector(Fr, Fr, Fr * 1.3f), 0, MakeColor(Vary(Sp.FruitColor, Rng, 0.2f, 0.08f), 0.3f));
				}
			}
			else
			{
				SpAddFruit(Wood, Rng, Sp.Fruit, Hang, Sp.FruitCm, Sp.FruitColor, 0.3f);
			}
		}
	}

	const bool bDense = Sp.Key == TEXT("DatePalm") || Sp.Key == TEXT("OilPalm");
	const float Thin = FMath::Clamp(Density, 0.3f, 1.f);
	const int32 Living = bFern ? Rng.RangeInt(12, 18) : (bDense ? Rng.RangeInt(20, 26) : Rng.RangeInt(10, 14));
	const int32 Skirt = bDense || bFern ? Rng.RangeInt(5, 9) : 0; // a skirt of dead fronds hanging down
	const float Yaw0 = Rng.Range(0.f, 2.f * PI);
	const FLinearColor Live = Sp.LeafColor;
	const FLinearColor Brown(0.15f, 0.10f, 0.045f);
	for (int32 f = 0; f < Living + Skirt; ++f)
	{
		const bool bSkirt = f >= Living;
		const float Yaw = Yaw0 + 2.f * PI * (f + Rng.Range(-0.2f, 0.2f)) / (bSkirt ? Skirt : Living) + (bSkirt ? 0.3f : 0.f);
		const float Elev = FMath::DegreesToRadians(bSkirt ? Rng.Range(-80.f, -60.f) : (bFern ? Rng.Range(10.f, 55.f) : (bDense ? Rng.Range(15.f, 70.f) : Rng.Range(5.f, 50.f))));
		const float L = FrondL * Rng.Range(0.85f, 1.1f) * (bSkirt ? 0.7f : 1.f);
		const float Droop = bSkirt ? 0.05f : (bFern ? Rng.Range(0.45f, 0.7f) : (bDense ? Rng.Range(0.25f, 0.45f) : Rng.Range(0.5f, 0.85f)));
		const bool bDead = bSkirt || Rng.Unit() < 0.06f;
		const FLinearColor Base = bDead ? Brown : Vary(Live, Rng, 0.15f, 0.08f);
		const FLinearColor TipCol = bDead ? Brown * 1.3f : LerpColor(Base, Base * FLinearColor(1.8f, 1.5f, 1.2f), 0.6f);
		const int32 Leaflets = FMath::Max(8, int32((bFern ? 26 : (bDense ? 30 : 26)) * Thin));
		const float LeafMax = bFern ? L * 0.16f : L * 0.24f;
		const float LeafW = bFern ? L * 0.025f : (bDense ? L * 0.014f : L * 0.02f);
		SpAddFrond(Fronds, Rng, Top, Yaw, Elev, L, Droop, Leaflets, LeafMax, LeafW, Base, TipCol, bFern, bSkirt);
	}
	return M;
}

FProcModel SpFanPalm(const FPlantSpecies& Sp, int32 Variant, float Density)
{
	FProcModel M;
	M.Sections.SetNum(2);
	FProcRandom Rng(SpSeed(Sp, Variant));
	const float H = ProcPlantSpecies::ModelHeightCm(Sp, Variant);
	const float FanR = FMath::Min(Sp.LeafCm, H * 0.4f);
	const float TrunkH = FMath::Max(H - FanR * 1.2f, H * 0.3f);
	const float R0 = FMath::Max(Sp.TrunkRatio * H * 0.5f, 12.f);
	const FVector Top = SpPalmTrunk(M, Rng, TrunkH, R0, Rng.Range(0.f, 0.06f), false, Sp.BarkColor);
	FSection& Fronds = M.Sections[1];
	const int32 Leaves = FMath::Max(10, int32(Rng.RangeInt(18, 26) * FMath::Clamp(Density, 0.4f, 1.f)));
	for (int32 f = 0; f < Leaves; ++f)
	{
		const bool bDead = f >= Leaves - 5;
		const float Yaw = f * 2.39996f + Rng.Range(-0.2f, 0.2f);
		const float Elev = FMath::DegreesToRadians(bDead ? Rng.Range(-75.f, -50.f) : Rng.Range(-5.f, 70.f));
		const FVector Dir = (Horizontal(Yaw) * FMath::Cos(Elev) + Up * FMath::Sin(Elev)).GetSafeNormal();
		const float Stalk = FanR * Rng.Range(0.7f, 1.f);
		const FVector Palm = Top + Dir * Stalk;
		{
			const FVector Tp[2] = { Top, Palm };
			const float Tr[2] = { 2.2f, 1.2f };
			const FColor Tc[2] = { MakeColor(Sp.BarkColor, 0.2f), MakeColor(Sp.LeafColor, 0.5f) };
			AddTube(Fronds, Tp, Tr, Tc, 4);
		}
		// The fan: stiff folded segments spread round the end of the stalk, facing out and up.
		const FVector Out = (Dir + Up * 0.3f).GetSafeNormal();
		const FVector A1 = FVector::CrossProduct(Out, Up).GetSafeNormal();
		const FVector A2 = FVector::CrossProduct(A1, Out).GetSafeNormal();
		const int32 Segs = 16;
		const FLinearColor Col = bDead ? FLinearColor(0.16f, 0.11f, 0.05f) : Vary(Sp.LeafColor, Rng, 0.12f, 0.06f);
		for (int32 k = 0; k < Segs; ++k)
		{
			const float A = FMath::Lerp(-1.75f, 1.75f, float(k) / (Segs - 1));
			const FVector SegDir = (Out * 0.55f + A1 * FMath::Sin(A) + A2 * (FMath::Cos(A) * 0.9f)).GetSafeNormal();
			FVector Face = FVector::CrossProduct(SegDir, A1).GetSafeNormal();
			Face = Face.Z >= 0 ? Face : -Face;
			const float Sway = bDead ? 0.3f : 0.7f;
			AddLeafBlade(Fronds, ELeafShape::Lanceolate, Palm, SegDir, Face, FanR * Rng.Range(0.8f, 1.f), FanR * 0.09f, 0.18f, -0.3f, 0.f, (Face + Up).GetSafeNormal(),
				MakeColor(Col, Sway), MakeColor(Col * 1.15f, Sway), MakeColor(Col, Sway));
		}
	}
	return M;
}

FProcModel SpBanana(const FPlantSpecies& Sp, int32 Variant, float Density)
{
	FProcModel M;
	M.Sections.SetNum(2);
	FSection& Wood = M.Sections[0];
	FSection& Fronds = M.Sections[1];
	FProcRandom Rng(SpSeed(Sp, Variant));
	const float H = ProcPlantSpecies::ModelHeightCm(Sp, Variant);
	const bool bPapaya = Sp.Leaf == EPlantLeaf::Palmate;
	// The stem: a banana's is a false one of leaf sheaths, thick and green-brown; a papaya's a thin trunk marked with old leaf scars.
	const float StemH = bPapaya ? H * 0.85f : H * 0.55f;
	const float R0 = bPapaya ? FMath::Max(H * 0.012f, 6.f) : FMath::Max(H * 0.03f, 8.f);
	TArray<FVector> P;
	TArray<float> R;
	TArray<FColor> C;
	const FVector Drift = RandomDisk(Rng, 0.05f) * StemH;
	for (int32 k = 0; k <= 12; ++k)
	{
		const float t = k / 12.f;
		P.Add(FVector(Drift.X * t * t, Drift.Y * t * t, -30.f + (StemH + 30.f) * t));
		R.Add(R0 * FMath::Lerp(k == 0 ? 1.3f : 1.f, bPapaya ? 0.6f : 0.78f, t));
		C.Add(MakeColor(Vary(Sp.BarkColor, Rng, 0.25f, 0.06f), t * 0.3f));
	}
	AddTube(Wood, P, R, C, 10);
	const FVector Top = P.Last();
	FProcModel::FCapsule Cap;
	Cap.Center = CapsuleAlong(FVector::ZeroVector, Top, Cap.Rotation, Cap.Length);
	Cap.Radius = R0;
	M.Capsules.Add(Cap);

	const int32 Leaves = FMath::Max(6, int32((bPapaya ? Rng.RangeInt(14, 20) : Rng.RangeInt(8, 11)) * FMath::Clamp(Density, 0.5f, 1.f)));
	const float LeafL = FMath::Min(Sp.LeafCm, H * 0.55f) * (Variant == 2 ? 0.75f : 1.f);
	for (int32 f = 0; f < Leaves; ++f)
	{
		const float Yaw = f * 2.39996f + Rng.Range(-0.3f, 0.3f);
		const bool bOld = !bPapaya && f < 2;
		const float Elev = FMath::DegreesToRadians(bOld ? Rng.Range(-70.f, -40.f) : Rng.Range(25.f, 70.f));
		const FVector Dir = (Horizontal(Yaw) * FMath::Cos(Elev) + Up * FMath::Sin(Elev)).GetSafeNormal();
		const float Stalk = bPapaya ? LeafL * Rng.Range(1.1f, 1.5f) : LeafL * 0.2f;
		const FVector Start = Top - Up * Rng.Range(0.f, R0 * 2.f);
		const FVector End = Start + Dir * Stalk + Up * (bPapaya ? -Stalk * 0.15f : 0.f);
		{
			const FVector Tp[2] = { Start, End };
			const float Tr[2] = { bPapaya ? 1.2f : 3.f, bPapaya ? 0.8f : 2.f };
			const FColor Tc[2] = { MakeColor(Sp.LeafColor * 1.3f, 0.3f), MakeColor(Sp.LeafColor * 1.3f, 0.6f) };
			AddTube(Fronds, Tp, Tr, Tc, 4);
		}
		const FLinearColor Col = bOld ? FLinearColor(0.16f, 0.12f, 0.05f) : Vary(Sp.LeafColor, Rng, 0.12f, 0.05f);
		const FVector Along = bPapaya ? (Horizontal(Yaw) - Up * 0.2f).GetSafeNormal() : (Dir * 0.6f + Horizontal(Yaw) * 0.6f - Up * 0.15f).GetSafeNormal();
		FVector Face = Up - Along * FVector::DotProduct(Up, Along);
		Face = Face.IsNearlyZero() ? AnyPerpendicular(Along) : Face.GetSafeNormal();
		if (bPapaya)
		{
			AddLeafBlade(Fronds, ELeafShape::Palmate, End, Along, Face, LeafL, LeafL * 0.95f, 0.15f, 0.2f, 0.f, (Face + Up).GetSafeNormal(),
				MakeColor(Col, 0.7f), MakeColor(Col * 1.15f, 0.8f), MakeColor(Col, 0.6f));
		}
		else
		{
			// A long paddle, its two halves often torn into strips.
			const float W = LeafL * 0.3f;
			if (Rng.Unit() < 0.5f)
			{
				AddLeafBlade(Fronds, ELeafShape::Oval, End, Along, Face, LeafL, W, 0.3f, 0.1f, 0.f, (Face + Up).GetSafeNormal(),
					MakeColor(Col, 0.6f), MakeColor(Col * 1.12f, 0.8f), MakeColor(Col, 0.6f));
			}
			else
			{
				const FVector Side = FVector::CrossProduct(Face, Along).GetSafeNormal();
				const int32 Strips = Rng.RangeInt(3, 5);
				for (int32 k = 0; k < Strips; ++k)
				{
					const float u = (k + 0.5f) / Strips;
					for (int32 Sign = -1; Sign <= 1; Sign += 2)
					{
						const FVector StripDir = (Along + Side * (Sign * 0.35f) - Face * 0.1f).GetSafeNormal();
						AddLeafBlade(Fronds, ELeafShape::Lanceolate, End + Along * (LeafL * u * 0.85f), StripDir, Face, W * 0.5f, LeafL / Strips * 0.9f, 0.2f, 0.f, 0.f,
							(Face + Up).GetSafeNormal(), MakeColor(Col, 0.6f), MakeColor(Col * 1.12f, 0.8f), MakeColor(Col, 0.6f));
					}
				}
				const FVector Tp[2] = { End, End + Along * LeafL };
				const float Tr[2] = { 1.2f, 0.4f };
				const FColor Tc[2] = { MakeColor(Col, 0.6f), MakeColor(Col, 0.8f) };
				AddTube(Fronds, Tp, Tr, Tc, 3);
			}
		}
	}
	// Fruit: a banana's bunch hanging from the top of its stem, a papaya's clustered on the trunk under its leaves.
	if (Variant != 2)
	{
		if (bPapaya)
		{
			const int32 Count = Rng.RangeInt(5, 12);
			for (int32 i = 0; i < Count; ++i)
			{
				const FVector At = Top - Up * Rng.Range(R0, R0 * 6.f) + Horizontal(Rng.Range(0.f, 2.f * PI)) * (R0 * 1.4f);
				SpAddFruit(Wood, Rng, EPlantFruit::Pear, At, Sp.FruitCm, Sp.FruitColor, 0.2f);
			}
		}
		else
		{
			const FVector Hang = Top + Horizontal(Rng.Range(0.f, 2.f * PI)) * (R0 * 1.5f);
			const FVector Bottom = Hang - Up * 110.f;
			const FVector Tp[2] = { Hang, Bottom };
			const float Tr[2] = { 2.5f, 1.5f };
			const FColor Tc[2] = { MakeColor(Sp.BarkColor, 0.3f), MakeColor(Sp.BarkColor, 0.4f) };
			AddTube(Wood, Tp, Tr, Tc, 5);
			AddBlob(Wood, Bottom - Up * 10.f, FVector(6.f, 6.f, 12.f), 1, MakeColor(FLinearColor(0.25f, 0.03f, 0.08f), 0.4f)); // the purple bud
			for (int32 Hand = 0; Hand < 6; ++Hand)
			{
				const FVector Ring = FMath::Lerp(Hang, Bottom, 0.1 + 0.13 * Hand);
				for (int32 k = 0; k < 9; ++k)
				{
					const FVector Out = Horizontal(k * 0.7f + Hand * 0.5f);
					const FVector Base = Ring + Out * 4.f;
					const FVector Tip = Base + (Out * 0.6f + Up * 0.8f).GetSafeNormal() * Sp.FruitCm;
					const FVector Fp[3] = { Base, FMath::Lerp(Base, Tip, 0.5) + Out * 2.f, Tip };
					const float Fr[3] = { 1.2f, 1.8f, 1.f };
					const FColor Fc = MakeColor(Vary(Sp.FruitColor, Rng, 0.1f, 0.04f), 0.4f);
					const FColor Fcs[3] = { Fc, Fc, Fc };
					AddTube(Wood, Fp, Fr, Fcs, 5);
				}
			}
		}
	}
	return M;
}

FProcModel SpBamboo(const FPlantSpecies& Sp, int32 Variant, float Density)
{
	FProcModel M;
	M.Sections.SetNum(2);
	FSection& Wood = M.Sections[0];
	FSection& Leaves = M.Sections[1];
	FProcRandom Rng(SpSeed(Sp, Variant));
	const float H = ProcPlantSpecies::ModelHeightCm(Sp, Variant);
	const int32 Culms = FMath::Max(8, int32(Rng.RangeInt(18, 28) * FMath::Clamp(Density, 0.35f, 1.f)));
	const float ClumpR = H * 0.06f;
	const float LeafScale = FMath::Clamp(FMath::Pow(1.f / FMath::Max(Density, 0.05f), 0.3f), 1.f, 2.5f);
	for (int32 c = 0; c < Culms; ++c)
	{
		const FVector Foot = RandomDisk(Rng, ClumpR) - Up * 20.f;
		const float CH = H * Rng.Range(0.6f, 1.f);
		const float CR = FMath::Max(Sp.TrunkRatio * H * Rng.Range(0.7f, 1.1f), 2.5f);
		const FVector Out = (FVector(Foot.X, Foot.Y, 0.0).GetSafeNormal() + RandomDisk(Rng, 0.4f)).GetSafeNormal();
		const float Arch = Rng.Range(0.06f, 0.22f);
		auto At = [&](float t) { return Foot + Up * (CH * t) + Out * (CH * Arch * t * t); };
		TArray<FVector> P;
		TArray<float> R;
		TArray<FColor> C;
		const int32 Nodes = FMath::Clamp(int32(CH / 40.f), 10, 60);
		for (int32 k = 0; k <= Nodes; ++k)
		{
			const float t = float(k) / Nodes;
			P.Add(At(t));
			R.Add(CR * FMath::Lerp(1.f, 0.35f, t) * (k % 2 == 0 ? 1.06f : 1.f));
			C.Add(MakeColor(k % 2 == 0 ? Sp.BarkColor * 0.75f : Vary(Sp.BarkColor, Rng, 0.1f, 0.05f), t * t * 0.6f));
		}
		AddTube(Wood, P, R, C, 7);
		if (c < 6)
		{
			FProcModel::FCapsule Cap;
			Cap.Center = CapsuleAlong(P[0], At(0.3f), Cap.Rotation, Cap.Length);
			Cap.Radius = CR;
			M.Capsules.Add(Cap);
		}
		FLeafLight Light;
		Light.ShadeCenter = FVector(0, 0, H * 0.7f);
		Light.Sway = 0.7f;
		const int32 Sprays = FMath::Max(4, int32(Nodes * 0.6f * FMath::Clamp(Density, 0.3f, 1.f)));
		for (int32 k = 0; k < Sprays; ++k)
		{
			const float t = Rng.Range(0.4f, 1.f);
			const FVector A = At(t);
			const FVector D = (Horizontal(Rng.Range(0.f, 2.f * PI)) + Out * 0.5f + Up * Rng.Range(-0.2f, 0.4f)).GetSafeNormal();
			Light.Tint = Vary(Sp.LeafColor, Rng, 0.12f, 0.05f);
			Light.Light = FMath::Lerp(0.6f, 1.05f, t);
			AddLeafSpray(Wood, Leaves, Rng, ELeafShape::Lanceolate, A, D, Rng.Range(50.f, 90.f) * FMath::Sqrt(LeafScale), 9, Sp.LeafCm * 1.3f * LeafScale,
				Sp.LeafCm * 1.3f * LeafScale * 0.18f, 0.35f, Sp.BarkColor, Light);
		}
	}
	return M;
}

// ---------------------------------------------------------------------------------------------------------
// Bushes
// ---------------------------------------------------------------------------------------------------------

FProcModel SpBush(const FPlantSpecies& Sp, int32 Variant, float Density)
{
	FProcModel M;
	M.Sections.SetNum(2);
	FSection& Stems = M.Sections[0];
	FSection& Leaves = M.Sections[1];
	FProcRandom Rng(SpSeed(Sp, Variant));
	const float Size = Sp.SizeCm * (Variant == 0 ? 1.f : (Variant == 1 ? 0.8f : 0.6f)) * Rng.Range(0.9f, 1.1f);
	const ELeafShape Shape = SpLeafShape(Sp.Leaf);
	const bool bNeedles = Sp.Leaf == EPlantLeaf::Needle || Sp.Form == EPlantForm::NeedleShrub;
	const float LeafScale = FMath::Clamp(FMath::Pow(1.f / FMath::Max(Density, 0.05f), 0.3f), 1.f, 2.5f);
	const float LeafLen = FMath::Max(Sp.LeafCm, 1.2f) * 1.25f * LeafScale;
	const float Aspect = SpLeafAspect(Sp.Leaf);
	const FLinearColor StemCol = Sp.Form == EPlantForm::Cane ? Sp.LeafColor * FLinearColor(2.f, 1.2f, 1.f) : FLinearColor(0.08f, 0.055f, 0.035f);
	const FLinearColor LeafCol = Vary(Sp.LeafColor, Rng, 0.1f, 0.06f);
	const float Thin = FMath::Clamp(Density, 0.25f, 1.5f);
	TArray<TPair<FVector, FVector>> Spots; // where berries hang and flowers open
	FLeafLight Light;
	Light.ShadeCenter = FVector(0, 0, Size * 0.35f);
	Light.Sway = 0.4f;
	auto Spray = [&](const FVector& A, const FVector& D, float Len)
	{
		Light.Tint = Vary(LeafCol, Rng, 0.12f, 0.06f);
		Light.Light = FMath::Lerp(0.55f, 1.05f, FMath::Clamp(float(A.Z / FMath::Max(Size, 1.f)), 0.f, 1.f));
		if (bNeedles)
		{
			AddNeedleSpray(Stems, Leaves, Rng, A, D, Len, int32(20 * FMath::Sqrt(Thin)) + 6, LeafLen, StemCol, Light);
		}
		else
		{
			AddLeafSpray(Stems, Leaves, Rng, Shape, A, D, Len, FMath::Clamp(int32(Len / (LeafLen * 0.45f)), 4, 16), LeafLen, LeafLen * Aspect, 0.1f, StemCol, Light);
		}
		if (Rng.Unit() < 0.45f)
		{
			Spots.Add({ A + D * (Len * Rng.Range(0.5f, 0.95f)), D });
		}
	};
	auto Stem = [&](const FVector& From, const FVector& Mid, const FVector& To, float R0)
	{
		const TArray<FVector> P = { From, Mid, To };
		const TArray<float> R = { R0, R0 * 0.7f, R0 * 0.3f };
		const TArray<FColor> C = { MakeColor(StemCol, 0.f), MakeColor(StemCol, 0.2f), MakeColor(StemCol, 0.4f) };
		AddTube(Stems, P, R, C, 4);
	};
	switch (Sp.Form)
	{
	case EPlantForm::Cane:
	{
		// Arching canes: up out of the ground, over, and down again, leaves and fruit all along them.
		const int32 Canes = FMath::Max(5, int32(Rng.RangeInt(9, 14) * Thin));
		for (int32 b = 0; b < Canes; ++b)
		{
			const FVector Out = Horizontal(b * 2.39996f + Rng.Range(-0.4f, 0.4f));
			const float Reach = Size * Rng.Range(0.7f, 1.3f);
			const FVector From = RandomDisk(Rng, 10.f) - Up * 8.f;
			const FVector Mid = From + Out * (Reach * 0.4f) + Up * (Size * Rng.Range(0.7f, 1.f));
			const FVector To = From + Out * Reach + Up * (Size * Rng.Range(0.05f, 0.4f));
			Stem(From, Mid, To, 1.2f);
			for (int32 k = 0; k < 7; ++k)
			{
				const float t = FMath::Lerp(0.2f, 1.f, k / 6.f);
				const FVector A = t < 0.5f ? FMath::Lerp(From, Mid, double(t * 2.f)) : FMath::Lerp(Mid, To, double(t * 2.f - 1.f));
				Spray(A, (RandomUnit(Rng) * 0.8f + Out * 0.4f + Up * 0.3f).GetSafeNormal(), Size * Rng.Range(0.15f, 0.25f));
			}
		}
		break;
	}
	case EPlantForm::Dwarf:
	{
		// A low mat of twiggy stems.
		const int32 Twigs = FMath::Max(10, int32(Rng.RangeInt(24, 34) * Thin));
		for (int32 b = 0; b < Twigs; ++b)
		{
			const FVector From = RandomDisk(Rng, Size * 0.9f) - Up * 3.f;
			const FVector D = (Up + RandomDisk(Rng, 0.7f)).GetSafeNormal();
			const float L = Size * Rng.Range(0.7f, 1.2f);
			Stem(From, From + D * (L * 0.5f), From + D * L, 0.5f);
			Spray(From + D * (L * 0.35f), (D + RandomDisk(Rng, 0.5f)).GetSafeNormal(), L * 0.7f);
		}
		break;
	}
	case EPlantForm::TallShrub:
	{
		// A few tall stems from the ground in a vase, branching, leafy in their upper two thirds.
		const int32 Count = Rng.RangeInt(4, 8);
		for (int32 b = 0; b < Count; ++b)
		{
			const FVector Out = Horizontal(b * 2.39996f + Rng.Range(-0.3f, 0.3f));
			const FVector From = RandomDisk(Rng, Size * 0.05f) - Up * 10.f;
			const FVector D = (Up + Out * Rng.Range(0.2f, 0.5f)).GetSafeNormal();
			const float L = Size * Rng.Range(0.85f, 1.05f) / float(FMath::Max(D.Z, 0.5));
			const FVector To = From + D * L;
			Stem(From, FMath::Lerp(From, To, 0.5) + RandomDisk(Rng, Size * 0.03f), To, FMath::Max(Size * 0.012f, 1.5f));
			const int32 Sprays = FMath::Max(4, int32(14 * Thin));
			for (int32 k = 0; k < Sprays; ++k)
			{
				const float t = Rng.Range(0.3f, 1.f);
				const FVector A = FMath::Lerp(From, To, double(t));
				Spray(A, (RandomUnit(Rng) * 0.8f + Out * 0.6f + Up * 0.2f).GetSafeNormal(), Size * Rng.Range(0.18f, 0.3f));
			}
		}
		break;
	}
	default:
	{
		// Shrub and needle shrub: stems fanning out from the ground, leafy twigs all up them.
		const int32 Count = FMath::Max(6, int32(Rng.RangeInt(10, 14) * FMath::Sqrt(Thin)));
		const float Spread = Sp.Form == EPlantForm::NeedleShrub ? 1.5f : 1.f;
		for (int32 b = 0; b < Count; ++b)
		{
			const float Steep = float(b) / Count;
			const FVector Out = Horizontal(b * 2.39996f + Rng.Range(-0.4f, 0.4f));
			const FVector Dir = (Out * FMath::Lerp(1.f, 0.15f, Steep) * Spread + Up * FMath::Lerp(0.5f, 1.f, Steep)).GetSafeNormal();
			const FVector From = RandomDisk(Rng, 8.f) - Up * 10.f;
			const FVector To = From + Dir * FMath::Min(Size * Rng.Range(0.75f, 1.05f) * Spread, (Size + 10.f) / float(FMath::Max(Dir.Z, 0.3)));
			const FVector Mid = FMath::Lerp(From, To, 0.5) + RandomDisk(Rng, 5.f) + Up * 4.f;
			Stem(From, Mid, To, FMath::Clamp(Size * 0.015f, 0.8f, 3.f));
			const int32 Sprays = FMath::Max(3, int32(9 * Thin));
			for (int32 k = 0; k < Sprays; ++k)
			{
				const float t = FMath::Lerp(0.25f, 1.f, float(k) / FMath::Max(Sprays - 1, 1));
				const FVector A = t < 0.5f ? FMath::Lerp(From, Mid, double(t * 2.f)) : FMath::Lerp(Mid, To, double(t * 2.f - 1.f));
				Spray(A, (RandomUnit(Rng) * 0.85f + Out * 0.4f + Up * 0.35f).GetSafeNormal(), Size * Rng.Range(0.22f, 0.36f));
			}
		}
		break;
	}
	}
	if (Sp.LosesLeaves())
	{
		Leaves.TagParts(0, 1, Rng.NextUInt());
	}
	// Flowers, then berries (the material opens and ripens them in their seasons).
	const bool bFlowers = Sp.FlowerColor != FLinearColor::Black;
	const int32 Step = FMath::Max(1, Spots.Num() / 90);
	for (int32 i = 0; i < Spots.Num(); i += Step)
	{
		const FVector At = Spots[i].Key;
		if (bFlowers)
		{
			const int32 First = Leaves.Positions.Num();
			const FVector Facing = (RandomUnit(Rng) + Up * 0.7f).GetSafeNormal();
			const float Petal = FMath::Clamp(Sp.LeafCm * 0.25f, 0.6f, 3.f) * (Sp.Key == TEXT("Hibiscus") || Sp.Key == TEXT("Rhododendron") ? 2.f : 1.f);
			AddPetalRing(Leaves, Rng, At + Up * 1.f, Facing, 5, Petal, Petal * 0.8f, Vary(Sp.FlowerColor, Rng, 0.06f, 0.04f), 0.3f);
			for (int32 v = First; v < Leaves.Colors.Num(); ++v)
			{
				Leaves.Colors[v].A = 140;
			}
			Leaves.TagRange(First, At, 2, Rng.Unit());
		}
		if (Sp.HasFruit())
		{
			const int32 First = Leaves.Positions.Num();
			SpAddFruit(Leaves, Rng, Sp.Fruit, At - Up * 1.f, Sp.FruitCm, Sp.FruitColor, 0.45f);
			Leaves.TagRange(First, At, 3, Rng.Unit());
		}
	}
	return M;
}

// ---------------------------------------------------------------------------------------------------------
// Ferns, flowers, grasses, mosses, ivy, water lilies and fallen leaves (everything in slot 0)
// ---------------------------------------------------------------------------------------------------------

/** A flat thing lying on the ground (leaf litter, ivy, lily pads): faces up, a little curled. */
void SpLyingLeaf(FSection& S, FProcRandom& Rng, ELeafShape Shape, const FVector& At, float Len, float Width, const FLinearColor& Col, float Sway)
{
	const FVector Along = Horizontal(Rng.Range(0.f, 2.f * PI));
	const FVector Face = (Up + RandomDisk(Rng, 0.25f)).GetSafeNormal();
	const FVector AlongF = (Along - Face * FVector::DotProduct(Along, Face)).GetSafeNormal();
	const FColor C0 = MakeColor(Col, Sway), C1 = MakeColor(Col * 1.1f, Sway);
	AddLeafBlade(S, Shape, At, AlongF, Face, Len, Width, Rng.Range(-0.15f, 0.1f), Rng.Range(0.f, 0.3f), 0.f, Face, C0, C1, C0);
}

FProcModel SpGroundPlant(const FPlantSpecies& Sp, int32 Variant, float Density)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(SpSeed(Sp, Variant));
	const float Size = Sp.SizeCm * (Variant == 0 ? 1.f : (Variant == 1 ? 0.8f : 0.65f)) * Rng.Range(0.9f, 1.1f);
	const ELeafShape Shape = SpLeafShape(Sp.Leaf);
	const FLinearColor Col = Vary(Sp.LeafColor, Rng, 0.08f, 0.05f);
	const float Thin = FMath::Clamp(Density, 0.3f, 1.5f);
	const bool bFlowers = Sp.FlowerColor != FLinearColor::Black;
	const FString& Key = Sp.Key;
	auto LeafAt = [&](const FVector& Base, const FVector& Along, float Len, float Width, float Curl, float Sway, const FLinearColor& C)
	{
		FVector Face = Up - Along * FVector::DotProduct(Up, Along);
		Face = Face.IsNearlyZero() ? AnyPerpendicular(Along) : Face.GetSafeNormal();
		Face = RotateAround(Face, Along, Rng.Range(-0.4f, 0.4f));
		AddLeafBlade(S, Shape, Base, Along, Face, Len, Width, Curl, Rng.Range(0.05f, 0.25f), 0.08f, (Face + Up).GetSafeNormal(),
			MakeColor(C, Sway * 0.6f), MakeColor(C * 1.12f, Sway), MakeColor(C * 0.8f, Sway * 0.5f));
	};
	auto StemTube = [&](const FVector& From, const FVector& To, float R, const FLinearColor& C, float Sway)
	{
		const FVector Mid = FMath::Lerp(From, To, 0.5) + RandomDisk(Rng, float(FVector::Dist(From, To)) * 0.05f);
		const FVector Tp[3] = { From, Mid, To };
		const float Tr[3] = { R, R * 0.8f, R * 0.5f };
		const FColor Tc[3] = { MakeColor(C, 0.f), MakeColor(C, Sway * 0.5f), MakeColor(C, Sway) };
		AddTube(S, Tp, Tr, Tc, 3);
	};
	auto Flower = [&](const FVector& At, const FVector& Facing, float PetalLen, int32 Petals, float Cup)
	{
		AddPetalRing(S, Rng, At, Facing, Petals, PetalLen, PetalLen * 0.75f, Vary(Sp.FlowerColor, Rng, 0.06f, 0.04f), Cup);
		AddBlob(S, At + Facing * (PetalLen * 0.1f), FVector(PetalLen * 0.2f), 0, MakeColor(FLinearColor(0.8f, 0.6f, 0.1f), 0.8f));
	};
	switch (Sp.Form)
	{
	case EPlantForm::Fern:
	{
		// A shuttlecock of fronds out of one crown (bracken: a few tall fronds, each a stalk and tiers of flat blades).
		const bool bStrap = Sp.Leaf == EPlantLeaf::Strap;
		const bool bBracken = Key == TEXT("Bracken");
		const int32 Fronds = bBracken ? Rng.RangeInt(3, 5) : FMath::Max(5, int32(Rng.RangeInt(8, 13) * FMath::Sqrt(Thin)));
		for (int32 f = 0; f < Fronds; ++f)
		{
			const float Yaw = f * 2.39996f + Rng.Range(-0.3f, 0.3f);
			const float Elev = FMath::DegreesToRadians(bBracken ? Rng.Range(60.f, 80.f) : Rng.Range(35.f, 70.f));
			const float L = Size * Rng.Range(0.8f, 1.15f) / float(FMath::Max(FMath::Sin(Elev), 0.5f));
			const FVector Dir = (Horizontal(Yaw) * FMath::Cos(Elev) + Up * FMath::Sin(Elev)).GetSafeNormal();
			const FLinearColor C = Vary(Col, Rng, 0.1f, 0.05f);
			if (bStrap)
			{
				LeafAt(FVector::ZeroVector, (Dir + Horizontal(Yaw) * 0.4f).GetSafeNormal(), L, L * 0.16f, 0.25f, 0.6f, C);
				continue;
			}
			const float Droop = bBracken ? 0.05f : Rng.Range(0.25f, 0.45f);
			auto Rib = [&](float s) { return Horizontal(Yaw) * (L * s * FMath::Cos(Elev)) + Up * (L * s * FMath::Sin(Elev) - Droop * L * s * s); };
			StemTube(Rib(0.f) - Up * 2.f, Rib(bBracken ? 0.5f : 0.3f), FMath::Max(Size * 0.006f, 0.25f), C * 0.8f, 0.4f);
			const int32 Pinnae = FMath::Max(7, int32((bBracken ? 9 : 14) * FMath::Sqrt(Thin)));
			for (int32 k = 0; k < Pinnae; ++k)
			{
				const float s = FMath::Lerp(bBracken ? 0.45f : 0.15f, 0.97f, float(k) / (Pinnae - 1));
				const FVector Q = Rib(s);
				const FVector T = (Rib(FMath::Min(s + 0.03f, 1.f)) - Rib(FMath::Max(s - 0.03f, 0.f))).GetSafeNormal();
				const FVector Side = FVector::CrossProduct(T, Up).GetSafeNormal();
				const float Len = L * (bBracken ? 0.32f : 0.22f) * FMath::Pow(FMath::Max(FMath::Sin(PI * FMath::Min(0.15f + s, 1.f)), 0.f), 0.8f) + L * 0.02f;
				for (int32 Sign = -1; Sign <= 1; Sign += 2)
				{
					const FVector Along = (Side * Sign + T * 0.35f - Up * (bBracken ? 0.f : 0.15f)).GetSafeNormal();
					FVector Face = (Up - Along * FVector::DotProduct(Up, Along)).GetSafeNormal();
					Face = Face.IsNearlyZero() ? AnyPerpendicular(Along) : Face;
					const float Sway = 0.4f + 0.5f * s;
					AddCompoundBlade(S, Q, Along, Face, Len, Len * 0.4f, 0.06f, (Face + Up).GetSafeNormal(), MakeColor(C, Sway), MakeColor(C * 1.12f, Sway));
				}
			}
		}
		break;
	}
	case EPlantForm::Herb:
	{
		const bool bTall = Size >= 50.f;
		const bool bStrap = Sp.Leaf == EPlantLeaf::Strap;
		const bool bSpike = Key == TEXT("Foxglove") || Key == TEXT("Asphodel");
		const bool bUmbel = Key == TEXT("CowParsley") || Key == TEXT("WildGarlic");
		const bool bBells = Key == TEXT("Bluebell") || Key == TEXT("LilyOfTheValley");
		const bool bClover = Key == TEXT("WoodSorrel");
		// A clump: several plants together.
		const int32 Plants = Key == TEXT("Nettle") ? Rng.RangeInt(5, 9) : (bTall ? Rng.RangeInt(1, 3) : Rng.RangeInt(3, 7));
		for (int32 p = 0; p < Plants; ++p)
		{
			const FVector Foot = Plants > 1 ? RandomDisk(Rng, Size * 0.45f + 6.f) : FVector::ZeroVector;
			const float PH = Size * Rng.Range(0.75f, 1.15f);
			// Leaves round its foot.
			const int32 Basal = bStrap ? Rng.RangeInt(4, 7) : (bClover ? Rng.RangeInt(4, 8) : Rng.RangeInt(3, 6));
			for (int32 k = 0; k < Basal; ++k)
			{
				const float Yaw = k * 2.39996f + Rng.Range(-0.3f, 0.3f);
				const FVector Along = (Horizontal(Yaw) * (bStrap ? 0.5f : 0.85f) + Up * (bStrap ? 0.85f : 0.35f)).GetSafeNormal();
				const float L = bStrap ? PH * Rng.Range(0.6f, 0.9f) : FMath::Max(Sp.LeafCm, 1.5f) * Rng.Range(0.8f, 1.2f);
				LeafAt(Foot + Up * (bClover ? PH * 0.7f : 0.f), Along, L, L * SpLeafAspect(Sp.Leaf), bStrap ? 0.3f : 0.15f, 0.6f, Col);
				if (bClover)
				{
					StemTube(Foot, Foot + Up * (PH * 0.7f), 0.15f, Col, 0.4f);
				}
			}
			if (!bTall && !bFlowers)
			{
				continue;
			}
			// Its stem, leafy if it is a tall one, and its flowers.
			const int32 StemCount = bTall ? 1 : Rng.RangeInt(1, 3);
			for (int32 q = 0; q < StemCount; ++q)
			{
				const FVector Lean = RandomDisk(Rng, 0.15f) + (bBells ? Horizontal(Rng.Range(0.f, 2.f * PI)) * 0.2f : FVector::ZeroVector);
				const FVector Top = Foot + (Up + Lean).GetSafeNormal() * PH;
				StemTube(Foot - Up * 2.f, Top, FMath::Max(PH * 0.008f, 0.2f), Col * 0.85f, 0.7f);
				if (bTall && !bStrap)
				{
					const int32 Pairs = Rng.RangeInt(3, 6);
					for (int32 k = 0; k < Pairs; ++k)
					{
						const float t = FMath::Lerp(0.15f, bSpike ? 0.5f : 0.85f, float(k) / Pairs);
						const FVector At = FMath::Lerp(Foot, Top, double(t));
						for (int32 Sign = -1; Sign <= 1; Sign += 2)
						{
							const FVector Along = (Horizontal(k * 1.57f + (Sign > 0 ? 0.f : PI)) + Up * 0.3f).GetSafeNormal();
							const float L = FMath::Max(Sp.LeafCm, 2.f) * FMath::Lerp(1.f, 0.55f, t);
							LeafAt(At, Along, L, L * SpLeafAspect(Sp.Leaf), 0.15f, 0.7f, Col);
						}
					}
				}
				if (!bFlowers)
				{
					continue;
				}
				const float Petal = FMath::Clamp(PH * 0.05f, 0.6f, 2.2f);
				if (bSpike)
				{
					for (int32 k = 0; k < 12; ++k)
					{
						const float t = FMath::Lerp(0.55f, 0.98f, k / 11.f);
						const FVector Out = Horizontal(k * 2.39996f);
						Flower(FMath::Lerp(Foot, Top, double(t)) + Out * 1.5f, (Out - Up * 0.4f).GetSafeNormal(), Petal * 1.2f * (1.f - 0.4f * t), 5, 0.7f);
					}
				}
				else if (bUmbel)
				{
					for (int32 k = 0; k < 10; ++k)
					{
						const FVector Ray = (Up + RandomDisk(Rng, 0.9f)).GetSafeNormal();
						const FVector At = Top + Ray * (PH * 0.08f);
						StemTube(Top, At, 0.12f, Col, 0.8f);
						Flower(At, Up, Petal * 0.6f, 5, 0.1f);
					}
				}
				else if (bBells)
				{
					const FVector Arch = Top + Horizontal(Rng.Range(0.f, 2.f * PI)) * (PH * 0.15f);
					for (int32 k = 0; k < 7; ++k)
					{
						const FVector At = FMath::Lerp(Top, Arch, double(k / 6.f)) - Up * (k * 0.8f);
						Flower(At, -Up, Petal * 0.9f, 6, 1.2f);
					}
				}
				else
				{
					Flower(Top, (Up + RandomDisk(Rng, 0.4f)).GetSafeNormal(), Petal * 1.4f, 5, 0.25f);
				}
			}
		}
		break;
	}
	case EPlantForm::Grassy:
	{
		const bool bReed = Key == TEXT("Reeds");
		const bool bRush = Key == TEXT("Bulrush");
		const bool bIris = Key == TEXT("YellowIris");
		const bool bCotton = Key == TEXT("CottonGrass");
		const int32 Blades = FMath::Max(10, int32((bReed ? 26 : 34) * Thin));
		for (int32 i = 0; i < Blades; ++i)
		{
			FBlade B;
			const float Yaw = Rng.Range(0.f, 2.f * PI);
			B.Base = RandomDisk(Rng, Size * (bReed ? 0.25f : 0.18f)) - Up * 3.f;
			B.Lean = Horizontal(Yaw);
			B.Side = Horizontal(Yaw + PI * 0.5f);
			B.Height = Size * Rng.Range(0.55f, 1.f) * (bIris ? 0.8f : 1.f);
			B.Width = FMath::Max(Sp.LeafCm * (bIris ? 0.08f : 0.04f), 0.4f) * Rng.Range(0.8f, 1.2f);
			B.Curve = bIris ? 0.12f : Rng.Range(0.15f, 0.45f);
			B.Segments = 4;
			B.BaseColor = Col * 0.75f;
			B.TipColor = Col * FLinearColor(1.4f, 1.3f, 1.f);
			B.SwayTip = 0.9f;
			AddBlade(S, B);
		}
		// Heads: reed plumes, reedmace cigars, cotton tufts, iris flowers.
		const int32 Heads = bReed ? Rng.RangeInt(5, 9) : (bRush || bCotton || bIris ? Rng.RangeInt(3, 6) : 0);
		for (int32 h = 0; h < Heads; ++h)
		{
			const FVector Foot = RandomDisk(Rng, Size * 0.2f);
			const FVector Top = Foot + (Up + RandomDisk(Rng, 0.12f)).GetSafeNormal() * (Size * Rng.Range(0.9f, 1.15f));
			StemTube(Foot - Up * 3.f, Top, FMath::Max(Size * 0.004f, 0.25f), Col, 0.9f);
			if (bReed)
			{
				for (int32 k = 0; k < 8; ++k)
				{
					FBlade B;
					B.Base = Top - Up * Rng.Range(5.f, 25.f);
					B.Lean = Horizontal(Rng.Range(0.f, 2.f * PI));
					B.Side = FVector::CrossProduct(B.Lean, Up);
					B.Height = Rng.Range(15.f, 25.f);
					B.Width = 2.5f;
					B.Curve = 0.5f;
					B.Segments = 3;
					B.BaseColor = Sp.FlowerColor * 0.4f;
					B.TipColor = Sp.FlowerColor * 0.6f;
					B.SwayBase = 0.9f;
					AddBlade(S, B);
				}
			}
			else if (bRush)
			{
				AddBlob(S, Top - Up * 12.f, FVector(1.6f, 1.6f, 11.f), 1, MakeColor(FLinearColor(0.1f, 0.05f, 0.02f), 0.8f));
			}
			else if (bCotton)
			{
				AddBlob(S, Top, FVector(2.2f, 2.2f, 2.8f), 1, MakeColor(FLinearColor(0.85f, 0.85f, 0.82f), 0.9f));
			}
			else
			{
				Flower(Top, (Up + RandomDisk(Rng, 0.5f)).GetSafeNormal(), 4.f, 3, 0.6f);
			}
		}
		break;
	}
	case EPlantForm::BigLeaf:
	{
		const bool bHeliconia = Key == TEXT("Heliconia");
		const int32 Leaves = FMath::Max(4, int32(Rng.RangeInt(6, 10) * FMath::Sqrt(Thin)));
		for (int32 k = 0; k < Leaves; ++k)
		{
			const float Yaw = k * 2.39996f + Rng.Range(-0.3f, 0.3f);
			const float Stalk = Size * Rng.Range(0.3f, 0.6f);
			const FVector Foot = RandomDisk(Rng, 8.f);
			const FVector End = Foot + (Up * 0.85f + Horizontal(Yaw) * 0.35f).GetSafeNormal() * Stalk;
			StemTube(Foot - Up * 3.f, End, FMath::Max(Size * 0.008f, 0.6f), Col * 0.9f, 0.5f);
			const float L = FMath::Min(Sp.LeafCm, Size * 0.7f) * Rng.Range(0.8f, 1.15f);
			LeafAt(End, (Horizontal(Yaw) + Up * 0.5f).GetSafeNormal(), L, L * SpLeafAspect(Sp.Leaf), 0.3f, 0.7f, Vary(Col, Rng, 0.08f, 0.04f));
		}
		if (bFlowers)
		{
			const FVector Top = Up * (Size * 0.6f);
			StemTube(FVector::ZeroVector, Top, 1.f, Col, 0.6f);
			for (int32 k = 0; k < 8; ++k)
			{
				const FVector At = Top + Up * (k * 6.f);
				const FVector Out = Horizontal(k % 2 ? 0.f : PI);
				if (bHeliconia)
				{
					AddLeafBlade(S, ELeafShape::Lanceolate, At, (Out + Up * 0.5f).GetSafeNormal(), FVector::CrossProduct(Out, Up), 12.f, 4.f, 0.1f, -0.5f, 0.f, Up,
						MakeColor(Sp.FlowerColor, 0.6f), MakeColor(FLinearColor(0.8f, 0.7f, 0.05f), 0.6f), MakeColor(Sp.FlowerColor, 0.6f));
				}
				else
				{
					Flower(At, (Out + Up).GetSafeNormal(), 2.5f, 5, 0.6f);
				}
			}
		}
		break;
	}
	case EPlantForm::Rosette:
	{
		const int32 Leaves = FMath::Max(10, int32(Rng.RangeInt(16, 26) * FMath::Sqrt(Thin)));
		for (int32 k = 0; k < Leaves; ++k)
		{
			const float Yaw = k * 2.39996f;
			const float Rise = FMath::Lerp(0.15f, 1.2f, float(k) / Leaves); // the outer leaves lie out flat, the inner stand up
			const FVector Along = (Horizontal(Yaw) + Up * Rise).GetSafeNormal();
			const float L = Size * FMath::Lerp(0.75f, 0.45f, float(k) / Leaves) * Rng.Range(0.9f, 1.1f);
			const FVector Side = FVector::CrossProduct(Along, Up).GetSafeNormal();
			const FVector Face = FVector::CrossProduct(Side, Along).GetSafeNormal();
			const FLinearColor C = Key == TEXT("Bromeliad") ? LerpColor(Col, FLinearColor(0.35f, 0.02f, 0.03f), 1.f - float(k) / Leaves) : Col;
			AddLeafBlade(S, ELeafShape::Lanceolate, Up * 2.f, Along, Face, L, L * (Key == TEXT("Agave") ? 0.16f : 0.12f), 0.08f, -0.35f, 0.f,
				(Face + Up).GetSafeNormal(), MakeColor(C, 0.1f), MakeColor(C * 1.1f, 0.2f), MakeColor(C, 0.1f));
		}
		if (bFlowers)
		{
			const FVector Top = Up * (Size * (Key == TEXT("Aloe") ? 1.2f : 0.5f));
			StemTube(FVector::ZeroVector, Top, 1.f, Col, 0.3f);
			for (int32 k = 0; k < 10; ++k)
			{
				Flower(Top - Up * (k * 3.f) + Horizontal(k * 2.39996f) * 2.f, -Up, 2.f, 5, 1.f);
			}
		}
		break;
	}
	case EPlantForm::Moss:
	{
		// Cushions of moss (or tufts of lichen) over a patch of ground.
		const bool bLichen = Key == TEXT("Lichen");
		const int32 Cushions = FMath::Max(6, int32(Rng.RangeInt(10, 16) * Thin));
		const float Patch = Size * 9.f;
		for (int32 k = 0; k < Cushions; ++k)
		{
			const float R = Patch * Rng.Range(0.08f, 0.2f);
			const FLinearColor C = Vary(Col, Rng, bLichen ? 0.08f : 0.2f, bLichen ? 0.03f : 0.08f);
			AddBlob(S, RandomDisk(Rng, Patch * 0.5f) - Up * (R * 0.2f), FVector(R, R * Rng.Range(0.7f, 1.f), FMath::Min(R * 0.4f, Size)), bLichen ? 2 : 1,
				MakeColor(C, 0.f));
		}
		break;
	}
	case EPlantForm::Ivy:
	{
		// Runners over the ground, leaves along them facing up.
		const int32 Runners = FMath::Max(3, int32(Rng.RangeInt(5, 8) * Thin));
		const float Patch = 150.f;
		for (int32 r = 0; r < Runners; ++r)
		{
			FVector At = RandomDisk(Rng, Patch * 0.3f) + Up * 1.f;
			float Yaw = Rng.Range(0.f, 2.f * PI);
			for (int32 k = 0; k < 14; ++k)
			{
				Yaw += Rng.Range(-0.5f, 0.5f);
				const FVector Next = At + Horizontal(Yaw) * 9.f;
				StemTube(At, Next, 0.25f, FLinearColor(0.1f, 0.06f, 0.03f), 0.f);
				SpLyingLeaf(S, Rng, ELeafShape::Palmate, Next + Up * Rng.Range(1.f, Size * 0.6f), Sp.LeafCm * Rng.Range(0.8f, 1.3f), Sp.LeafCm * 0.9f,
					Vary(Col, Rng, 0.12f, 0.05f), 0.15f);
				At = Next;
			}
		}
		break;
	}
	case EPlantForm::WaterLily:
	{
		// Round pads floating on the water (Z = 0 is the water's surface), and a few flowers among them.
		const int32 Pads = FMath::Max(5, int32(Rng.RangeInt(8, 14) * Thin));
		for (int32 k = 0; k < Pads; ++k)
		{
			const FVector C0 = RandomDisk(Rng, 90.f) + Up * 1.f;
			const float R = Sp.LeafCm * 0.5f * Rng.Range(0.7f, 1.2f);
			const float Notch = Rng.Range(0.f, 2.f * PI);
			const FLinearColor C = Vary(Col, Rng, 0.12f, 0.05f);
			const int32 Mid = S.AddVertex(C0, Up, FVector2D(0.5, 0.5), MakeColor(C, 0.1f));
			TArray<int32> Rim;
			for (int32 j = 0; j <= 12; ++j)
			{
				const float A = Notch + 0.25f + (2.f * PI - 0.5f) * j / 12.f;
				Rim.Add(S.AddVertex(C0 + Horizontal(A) * R, Up, FVector2D(0.5 + 0.5 * FMath::Cos(A), 0.5 + 0.5 * FMath::Sin(A)), MakeColor(C * 1.1f, 0.15f)));
			}
			for (int32 j = 0; j < 12; ++j)
			{
				S.AddTriFacing(Mid, Rim[j], Rim[j + 1], Up);
			}
		}
		if (bFlowers)
		{
			const int32 Flowers = Rng.RangeInt(1, 3);
			for (int32 k = 0; k < Flowers; ++k)
			{
				const FVector At = RandomDisk(Rng, 70.f) + Up * 4.f;
				Flower(At, Up, 6.f, 8, 0.8f);
				Flower(At + Up * 1.f, Up, 4.5f, 6, 1.2f);
			}
		}
		break;
	}
	case EPlantForm::Litter:
	{
		// Fallen leaves (or needles) over a patch of ground: browns, reds, yellows, some still green, some dark and rotten.
		const bool bNeedles = Sp.Leaf == EPlantLeaf::Needle;
		const float Patch = 160.f;
		const int32 Count = FMath::Max(20, int32((bNeedles ? 220 : 110) * Thin));
		static const FLinearColor Tints[] = { FLinearColor(1.f, 1.f, 1.f), FLinearColor(1.3f, 1.1f, 0.6f), FLinearColor(0.6f, 0.55f, 0.5f),
			FLinearColor(1.4f, 0.7f, 0.5f), FLinearColor(0.8f, 1.2f, 0.7f) };
		for (int32 k = 0; k < Count; ++k)
		{
			const FVector At = RandomDisk(Rng, Patch * 0.5f) + Up * Rng.Range(0.3f, 2.f);
			const FLinearColor C = Vary(Col * Tints[Rng.RangeInt(0, 4)], Rng, 0.2f, 0.06f);
			if (bNeedles)
			{
				AddNeedle(S, At, Horizontal(Rng.Range(0.f, 2.f * PI)), Up, Sp.LeafCm * Rng.Range(0.8f, 1.2f), 0.35f, Up, MakeColor(C, 0.f), MakeColor(C * 1.1f, 0.f));
			}
			else
			{
				const ELeafShape Fallen = k % 3 == 0 ? ELeafShape::OakLobed : (k % 3 == 1 ? ELeafShape::Oval : ELeafShape::Palmate);
				const float L = Sp.LeafCm * Rng.Range(0.7f, 1.3f);
				SpLyingLeaf(S, Rng, Fallen, At, L, L * 0.6f, C, 0.f);
			}
		}
		// A few twigs among them.
		for (int32 k = 0; k < 4; ++k)
		{
			const FVector A = RandomDisk(Rng, Patch * 0.4f) + Up * 0.8f;
			StemTube(A, A + Horizontal(Rng.Range(0.f, 2.f * PI)) * Rng.Range(15.f, 40.f), 0.5f, FLinearColor(0.09f, 0.065f, 0.045f), 0.f);
		}
		break;
	}
	default:
		break;
	}
	// Ferns and herbs that die back in winter: every leaf a part of its own that the seasons draw in.
	if (Sp.LosesLeaves() && Sp.Form != EPlantForm::Litter)
	{
		S.TagParts(0, 1, Rng.NextUInt());
	}
	return M;
}

FProcModel SpBuild(const FPlantSpecies& Sp, int32 Variant, float Density)
{
	switch (Sp.Form)
	{
	case EPlantForm::Broadleaf:
	case EPlantForm::Weeping:
	case EPlantForm::Pine:
	case EPlantForm::Dead: return SpBroadleaf(Sp, Variant, Density);
	case EPlantForm::Spire:
	case EPlantForm::FlatConifer: return SpConifer(Sp, Variant, Density);
	case EPlantForm::Palm:
	case EPlantForm::TreeFern: return SpFrondTree(Sp, Variant, Density);
	case EPlantForm::FanPalm: return SpFanPalm(Sp, Variant, Density);
	case EPlantForm::Banana: return SpBanana(Sp, Variant, Density);
	case EPlantForm::Bamboo: return SpBamboo(Sp, Variant, Density);
	case EPlantForm::Shrub:
	case EPlantForm::TallShrub:
	case EPlantForm::Cane:
	case EPlantForm::Dwarf:
	case EPlantForm::NeedleShrub: return SpBush(Sp, Variant, Density);
	default: return SpGroundPlant(Sp, Variant, Density);
	}
}
} // namespace

int32 ProcPlants::SpeciesTriangleBudget(const FPlantSpecies& Sp, int32 Variant)
{
	switch (Sp.Form)
	{
	case EPlantForm::Dead: return 60000;
	case EPlantForm::Banana: return 40000;
	case EPlantForm::Bamboo: return 90000;
	case EPlantForm::Palm:
	case EPlantForm::FanPalm:
	case EPlantForm::TreeFern: return 60000;
	case EPlantForm::Shrub:
	case EPlantForm::NeedleShrub:
	case EPlantForm::Cane: return Sp.SizeCm >= 250.f ? 40000 : 26000;
	case EPlantForm::TallShrub: return 40000;
	case EPlantForm::Dwarf: return 16000;
	case EPlantForm::Fern: return 12000;
	case EPlantForm::Herb: return 6000;
	case EPlantForm::Grassy: return 6000;
	case EPlantForm::BigLeaf: return 8000;
	case EPlantForm::Rosette: return 5000;
	case EPlantForm::Moss: return 6000;
	case EPlantForm::Ivy: return 8000;
	case EPlantForm::WaterLily: return 5000;
	case EPlantForm::Litter: return 5000;
	default: break;
	}
	if (Variant == 3)
	{
		return 50000;
	}
	return Sp.HeightM >= 15.f ? 190000 : 130000;
}

FProcModel ProcPlants::SpeciesModel(const FPlantSpecies& Sp, int32 Variant, int32 TriangleBudget)
{
	const int32 Budget = TriangleBudget > 0 ? TriangleBudget : SpeciesTriangleBudget(Sp, Variant);
	// Grow it, count its triangles, and grow it again thinner (or fuller) until it fits.
	float Density = 1.f;
	FProcModel M = SpBuild(Sp, Variant, Density);
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		const int32 Tris = M.NumTriangles();
		if (Tris <= Budget * 1.1f && (Tris >= Budget * 0.55f || Density >= 1.5f))
		{
			break;
		}
		Density = FMath::Clamp(Density * float(Budget) / float(FMath::Max(Tris, 1)) * 0.95f, 0.01f, 1.5f);
		M = SpBuild(Sp, Variant, Density);
	}
	return M;
}

FProcModel ProcPlants::SpeciesFallenFruit(const FPlantSpecies& Sp, uint32 Seed)
{
	FProcModel M;
	M.Sections.SetNum(1);
	FSection& S = M.Sections[0];
	FProcRandom Rng(Seed * 2246822519u + GetTypeHash(Sp.Key));
	const int32 Count = Sp.Fruit == EPlantFruit::Big ? Rng.RangeInt(1, 2) : (Sp.Fruit == EPlantFruit::Cluster ? Rng.RangeInt(6, 12) : Rng.RangeInt(3, 7));
	const float Spread = FMath::Clamp(Sp.FruitCm * 6.f, 20.f, 80.f);
	for (int32 i = 0; i < Count; ++i)
	{
		const FVector At = RandomDisk(Rng, Spread) + Up * (Sp.FruitCm * (Sp.Fruit == EPlantFruit::Long ? 0.25f : 0.85f));
		const float R = FMath::Max(Sp.FruitCm * 0.5f, 0.4f) * Rng.Range(0.85f, 1.15f);
		const FLinearColor C = LerpColor(Sp.FruitColor, Sp.FruitColor * FLinearColor(0.6f, 0.5f, 0.4f), Rng.Range(0.f, 0.5f)); // some going brown
		switch (Sp.Fruit)
		{
		case EPlantFruit::Long:
		case EPlantFruit::Pod:
			AddBlob(S, At, FVector(R * 1.6f, R * 0.45f, R * 0.4f), 1, MakeColor(C, 0.f));
			break;
		case EPlantFruit::Nut:
			AddBlob(S, At, FVector(R * 0.8f, R * 0.8f, R * 1.f), 0, MakeColor(C, 0.f));
			break;
		default:
			SpAddFruit(S, Rng, Sp.Fruit == EPlantFruit::Cluster ? EPlantFruit::Round : Sp.Fruit, At + Up * R, Sp.FruitCm, C, 0.f);
			break;
		}
	}
	return M;
}
