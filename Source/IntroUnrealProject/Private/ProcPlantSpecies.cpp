#include "ProcPlantSpecies.h"

#include "ProcWorldGenerator.h"

// The species table. Heights, growth, lifespans, first fruit and stand densities are real ones (typical, not record);
// climates are the mean yearly temperature (C) and wetness (0 desert .. 1 rainforest) of the places they grow wild.

namespace
{
using EF = EPlantForm;
using EH = EPlantHabit;
using EC = EPlantCrown;
using EK = EPlantBark;
using EL = EPlantLeaf;
using EFr = EPlantFruit;
using ELy = EPlantLayer;
namespace ER = EPlantRealm;

// Leaves (linear colours, as the builders take them)
const FLinearColor GDark(0.035f, 0.08f, 0.022f), GMid(0.055f, 0.115f, 0.028f), GFresh(0.085f, 0.155f, 0.032f), GYellow(0.11f, 0.17f, 0.04f);
const FLinearColor GBlue(0.045f, 0.09f, 0.055f), GSilver(0.09f, 0.11f, 0.075f), GGlossy(0.03f, 0.07f, 0.02f), GGrey(0.07f, 0.09f, 0.06f);
const FLinearColor GOlive(0.085f, 0.105f, 0.065f), GRed(0.12f, 0.035f, 0.03f), GBright(0.07f, 0.16f, 0.025f);
const FLinearColor NDark(0.026f, 0.058f, 0.026f), NMid(0.045f, 0.085f, 0.042f), NBlue(0.04f, 0.08f, 0.06f), NYellow(0.07f, 0.11f, 0.04f);
// Bark
const FLinearColor BGrey(0.21f, 0.20f, 0.18f), BDarkGrey(0.11f, 0.105f, 0.095f), BDarkBrown(0.085f, 0.072f, 0.058f), BBrown(0.11f, 0.085f, 0.065f);
const FLinearColor BRed(0.17f, 0.085f, 0.07f), BOrange(0.24f, 0.12f, 0.06f), BWhite(0.70f, 0.68f, 0.63f), BPale(0.27f, 0.26f, 0.23f);
const FLinearColor BBlack(0.045f, 0.04f, 0.035f), BOlive(0.17f, 0.16f, 0.14f), BGreen(0.12f, 0.13f, 0.08f), BSilver(0.30f, 0.29f, 0.27f);
// Fruit and flowers
const FLinearColor CRed(0.55f, 0.05f, 0.03f), CCherry(0.32f, 0.01f, 0.03f), CPurple(0.12f, 0.02f, 0.09f), CYellow(0.6f, 0.45f, 0.04f);
const FLinearColor COrange(0.7f, 0.2f, 0.02f), CGreen(0.12f, 0.2f, 0.03f), CBrown(0.15f, 0.08f, 0.03f), CBlack(0.03f, 0.02f, 0.03f);
const FLinearColor CBlue(0.05f, 0.06f, 0.15f), CWhiteBerry(0.75f, 0.75f, 0.72f), CPink(0.8f, 0.25f, 0.35f), CGreyFruit(0.2f, 0.19f, 0.17f);
const FLinearColor PWhite(0.9f, 0.9f, 0.85f), PPink(0.9f, 0.5f, 0.6f), PPurple(0.35f, 0.1f, 0.6f), PBlue(0.15f, 0.2f, 0.65f);
const FLinearColor PYellow(0.92f, 0.7f, 0.04f), PRed(0.7f, 0.03f, 0.02f), PCream(0.92f, 0.9f, 0.74f), PMagenta(0.75f, 0.05f, 0.45f), POrange(0.9f, 0.35f, 0.02f);

TArray<FPlantSpecies> MakeTable()
{
	TArray<FPlantSpecies> T;
	auto Add = [&T](const TCHAR* Key, const TCHAR* Name) -> FPlantSpecies&
	{
		FPlantSpecies& S = T.AddDefaulted_GetRef();
		S.Key = Key;
		S.Name = Name;
		return S;
	};
	constexpr int32 W = ER::West, A = ER::America, S = ER::Asia, Af = ER::Africa, O = ER::Oceania;

	// =====================================================================================================
	// Trees of the cool and temperate north
	// =====================================================================================================
	Add(TEXT("Oak"), TEXT("English oak")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(5, 16, 0.35f, 1, 0.6f, 0.3f).Grow(30, 45, 700, 40, 150)
		.Shape(EC::Broad, 0.8f, 0.32f, 0.04f).B(EK::Furrowed, BDarkBrown).L(EL::Lobed, 10, GMid).Fr(EFr::Nut, CBrown, 2.5f).Ab(1.3f);
	Add(TEXT("SessileOak"), TEXT("Sessile oak")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(6, 15, 0.4f, 1, 0.4f, 0.35f).Grow(30, 45, 600, 40, 180)
		.Shape(EC::Round, 0.65f, 0.36f, 0.035f).B(EK::Furrowed, BDarkGrey).L(EL::Lobed, 11, GDark).Fr(EFr::Nut, CBrown, 2.5f);
	Add(TEXT("Beech"), TEXT("European beech")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(6, 13, 0.5f, 1, 0.45f, 0.95f).Grow(35, 40, 300, 45, 300)
		.Shape(EC::Oval, 0.6f, 0.4f, 0.03f).B(EK::Smooth, BGrey).L(EL::Oval, 8, GMid).Fr(EFr::Nut, CBrown, 1.5f).Ab(1.6f);
	Add(TEXT("Hornbeam"), TEXT("Hornbeam")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(7, 14, 0.45f, 1, 0.5f, 0.8f).Grow(22, 30, 150, 25, 350)
		.Shape(EC::Oval, 0.65f, 0.35f, 0.03f).B(EK::Smooth, BSilver).L(EL::Serrated, 8, GMid);
	Add(TEXT("Ash"), TEXT("Ash")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(6, 13, 0.5f, 1, 0.65f, 0.45f).Grow(32, 30, 250, 25, 250)
		.Shape(EC::Oval, 0.55f, 0.45f, 0.028f).B(EK::Furrowed, BPale).L(EL::Pinnate, 25, GFresh);
	Add(TEXT("Maple"), TEXT("Sycamore")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(6, 13, 0.5f, 1, 0.5f, 0.6f).Grow(30, 30, 400, 25, 250)
		.Shape(EC::Round, 0.7f, 0.35f, 0.032f).B(EK::Plated, BGrey).L(EL::Palmate, 15, GMid);
	Add(TEXT("NorwayMaple"), TEXT("Norway maple")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(4, 12, 0.45f, 1, 0.45f, 0.7f).Grow(25, 28, 200, 25, 280)
		.Shape(EC::Round, 0.75f, 0.33f, 0.03f).B(EK::Furrowed, BDarkGrey).L(EL::Palmate, 14, GFresh);
	Add(TEXT("FieldMaple"), TEXT("Field maple")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W, 1).Clim(8, 15, 0.4f, 0.9f, 0.45f, 0.6f).Grow(15, 25, 300, 20, 300)
		.Shape(EC::Round, 0.8f, 0.3f, 0.035f).B(EK::Furrowed, BBrown).L(EL::Palmate, 7, GMid);
	Add(TEXT("Lime"), TEXT("Small-leaved lime")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(5, 13, 0.45f, 1, 0.5f, 0.8f).Grow(30, 35, 800, 30, 250)
		.Shape(EC::Oval, 0.55f, 0.3f, 0.032f).B(EK::Furrowed, BDarkGrey).L(EL::Deltoid, 7, GFresh).Fl(PCream);
	Add(TEXT("Elm"), TEXT("Wych elm")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(5, 12, 0.5f, 1, 0.55f, 0.6f).Grow(35, 30, 400, 30, 200)
		.Shape(EC::Vase, 0.75f, 0.35f, 0.03f).B(EK::Furrowed, BBrown).L(EL::Serrated, 14, GDark);
	Add(TEXT("Birch"), TEXT("Silver birch")).F(EF::Broadleaf, EH::Deciduous).In(W | S, 1).Clim(-4, 12, 0.35f, 1, 0.45f, 0.1f).Grow(25, 15, 100, 10, 400)
		.Shape(EC::Oval, 0.4f, 0.4f, 0.018f).B(EK::Birch, BWhite).L(EL::Serrated, 5, GFresh).Ab(1.2f);
	Add(TEXT("DownyBirch"), TEXT("Downy birch")).F(EF::Broadleaf, EH::Deciduous).In(W | S, 1).Clim(-6, 10, 0.55f, 1, 0.75f, 0.15f).Grow(20, 15, 90, 10, 500)
		.Shape(EC::Oval, 0.45f, 0.35f, 0.02f).B(EK::Birch, BWhite).L(EL::Serrated, 5, GMid);
	Add(TEXT("Aspen"), TEXT("Aspen")).F(EF::Broadleaf, EH::Deciduous).In(W | A | S, 1).Clim(-6, 12, 0.4f, 1, 0.55f, 0.1f).Grow(22, 15, 100, 15, 600)
		.Shape(EC::Oval, 0.38f, 0.45f, 0.017f).B(EK::Smooth, BGreen).L(EL::Round, 6, GFresh);
	Add(TEXT("Poplar"), TEXT("Lombardy poplar")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(7, 17, 0.4f, 1, 0.7f, 0.1f).Grow(30, 15, 150, 15, 200)
		.Shape(EC::Columnar, 0.18f, 0.08f, 0.022f).B(EK::Fibrous, BDarkGrey).L(EL::Deltoid, 7, GFresh).Ab(0.4f);
	Add(TEXT("BlackPoplar"), TEXT("Black poplar")).F(EF::Broadleaf, EH::Deciduous).In(W | S, 1).Clim(6, 16, 0.4f, 1, 0.85f, 0.1f).Grow(30, 15, 200, 15, 150)
		.Shape(EC::Broad, 0.75f, 0.35f, 0.04f).B(EK::Furrowed, BDarkGrey).L(EL::Deltoid, 8, GFresh);
	Add(TEXT("Willow"), TEXT("Weeping willow")).F(EF::Weeping, EH::Deciduous).In(W | S, 1).Clim(6, 18, 0.45f, 1, 0.95f, 0.15f).Grow(18, 12, 80, 10, 150)
		.Shape(EC::Round, 0.9f, 0.35f, 0.045f).B(EK::Furrowed, BDarkBrown).L(EL::Lanceolate, 10, GYellow).Ab(0.5f);
	Add(TEXT("WhiteWillow"), TEXT("White willow")).F(EF::Broadleaf, EH::Deciduous).In(W | S, 1).Clim(4, 16, 0.5f, 1, 0.95f, 0.1f).Grow(25, 12, 100, 10, 200)
		.Shape(EC::Round, 0.7f, 0.3f, 0.04f).B(EK::Furrowed, BBrown).L(EL::Lanceolate, 8, GSilver);
	Add(TEXT("Alder"), TEXT("Alder")).F(EF::Broadleaf, EH::Deciduous).In(W | S, 1).Clim(2, 14, 0.5f, 1, 1.f, 0.3f).Grow(25, 18, 120, 15, 500)
		.Shape(EC::Conical, 0.45f, 0.35f, 0.025f).B(EK::Furrowed, BBlack).L(EL::Round, 7, GDark).Fr(EFr::Cone, CBrown, 1.5f);
	Add(TEXT("Rowan"), TEXT("Rowan")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(-4, 12, 0.45f, 1, 0.45f, 0.4f).Grow(12, 12, 100, 10, 300)
		.Shape(EC::Oval, 0.55f, 0.3f, 0.025f).B(EK::Smooth, BGrey).L(EL::Pinnate, 18, GMid).Fr(EFr::Cluster, COrange, 0.9f).Fl(PCream);
	Add(TEXT("Cherry"), TEXT("Wild cherry")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(7, 15, 0.45f, 1, 0.45f, 0.35f).Grow(25, 20, 100, 8, 200)
		.Shape(EC::Oval, 0.55f, 0.35f, 0.028f).B(EK::Smooth, BRed).L(EL::Serrated, 10, GMid).Fr(EFr::Round, CCherry, 1.1f).Fl(PPink).Ab(0.6f);
	Add(TEXT("Apple"), TEXT("Apple")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(4, 16, 0.4f, 0.95f, 0.45f, 0.3f).Grow(9, 12, 100, 6, 150)
		.Shape(EC::Irregular, 1.1f, 0.25f, 0.05f).B(EK::Plated, BBrown).L(EL::Oval, 8, GMid).Fr(EFr::Round, CRed, 3.8f).Fl(PPink).Ab(0.5f);
	Add(TEXT("Pear"), TEXT("Pear")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(6, 17, 0.35f, 0.9f, 0.4f, 0.3f).Grow(15, 15, 150, 7, 120)
		.Shape(EC::Oval, 0.55f, 0.25f, 0.035f).B(EK::Plated, BDarkGrey).L(EL::Oval, 7, GGlossy).Fr(EFr::Pear, CYellow, 4.5f).Fl(PWhite).Ab(0.4f);
	Add(TEXT("Plum"), TEXT("Plum")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(6, 16, 0.4f, 0.95f, 0.45f, 0.3f).Grow(8, 10, 60, 5, 200)
		.Shape(EC::Irregular, 0.9f, 0.25f, 0.04f).B(EK::Smooth, BDarkBrown).L(EL::Oval, 7, GMid).Fr(EFr::Round, CPurple, 2.2f).Fl(PWhite).Ab(0.4f);
	Add(TEXT("Quince"), TEXT("Quince")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(9, 18, 0.4f, 0.9f, 0.4f, 0.3f).Grow(6, 8, 60, 6, 150)
		.Shape(EC::Irregular, 1.0f, 0.25f, 0.045f).B(EK::Plated, BBrown).L(EL::Round, 9, GGrey).Fr(EFr::Pear, CYellow, 5.f).Fl(PPink).Ab(0.3f);
	Add(TEXT("Medlar"), TEXT("Medlar")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W, 1).Clim(8, 17, 0.4f, 0.9f, 0.4f, 0.4f).Grow(6, 9, 70, 6, 150)
		.Shape(EC::Irregular, 1.1f, 0.25f, 0.045f).B(EK::Plated, BGrey).L(EL::Lanceolate, 11, GMid).Fr(EFr::Round, CBrown, 2.8f).Fl(PWhite).Ab(0.3f);
	Add(TEXT("Walnut"), TEXT("Walnut")).F(EF::Broadleaf, EH::Deciduous).In(W | S, 1).Clim(8, 16, 0.4f, 0.9f, 0.45f, 0.25f).Grow(25, 25, 250, 10, 80)
		.Shape(EC::Broad, 0.9f, 0.3f, 0.035f).B(EK::Furrowed, BPale).L(EL::Pinnate, 30, GMid).Fr(EFr::Round, CGreen, 4.f).Ab(0.5f);
	Add(TEXT("SweetChestnut"), TEXT("Sweet chestnut")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(9, 16, 0.5f, 1, 0.35f, 0.5f).Grow(30, 30, 600, 15, 150)
		.Shape(EC::Broad, 0.75f, 0.32f, 0.045f).B(EK::Furrowed, BBrown).L(EL::Serrated, 20, GGlossy).Fr(EFr::Burr, CGreen, 4.5f).Fl(PCream);
	Add(TEXT("HorseChestnut"), TEXT("Horse chestnut")).F(EF::Broadleaf, EH::Deciduous).In(W, 1).Clim(7, 14, 0.45f, 1, 0.45f, 0.5f).Grow(25, 25, 300, 15, 150)
		.Shape(EC::Oval, 0.7f, 0.3f, 0.035f).B(EK::Plated, BBrown).L(EL::Palmate, 22, GMid).Fr(EFr::Burr, CGreen, 5.f).Fl(PWhite).Ab(0.4f);
	Add(TEXT("Hawthorn"), TEXT("Hawthorn")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(5, 16, 0.35f, 0.95f, 0.45f, 0.4f).Grow(10, 15, 250, 8, 300)
		.Shape(EC::Irregular, 0.9f, 0.2f, 0.035f).B(EK::Furrowed, BGrey).L(EL::Palmate, 4, GDark).Fr(EFr::Cluster, CCherry, 1.f).Fl(PWhite).Ab(1.2f);
	Add(TEXT("Yew"), TEXT("Yew")).F(EF::Broadleaf, EH::Needles).Lay(ELy::Understorey).In(W, 1).Clim(6, 14, 0.45f, 1, 0.4f, 1.f).Grow(15, 60, 2000, 30, 400)
		.Shape(EC::Conical, 0.7f, 0.08f, 0.06f).B(EK::Scaly, BRed).L(EL::Scale, 5.f, NDark).Fr(EFr::Cluster, CRed, 0.9f).Ab(0.5f);
	Add(TEXT("Spruce"), TEXT("Norway spruce")).F(EF::Spire, EH::Needles).In(W, 1).Clim(-3, 9, 0.45f, 1, 0.55f, 0.75f).Grow(40, 40, 300, 30, 900)
		.Shape(EC::Conical, 0.32f, 0.1f, 0.022f).B(EK::Scaly, BRed).L(EL::Needle, 2.3f, NDark).Fr(EFr::Cone, CBrown, 14.f).Ab(1.5f);
	Add(TEXT("SnowySpruce"), TEXT("Snow-laden spruce")).F(EF::Spire, EH::Needles).In(W | S, 1).Clim(-9, 1, 0.4f, 1, 0.55f, 0.75f).Grow(25, 50, 300, 30, 900)
		.Shape(EC::Conical, 0.3f, 0.08f, 0.022f).B(EK::Scaly, BRed).L(EL::Needle, 2.3f, NDark).Fr(EFr::Cone, CBrown, 12.f).Ab(0.8f);
	Add(TEXT("Fir"), TEXT("Silver fir")).F(EF::Spire, EH::Needles).In(W, 1).Clim(4, 11, 0.55f, 1, 0.5f, 0.95f).Grow(45, 50, 500, 30, 600)
		.Shape(EC::Conical, 0.28f, 0.08f, 0.024f).B(EK::Smooth, BGrey).L(EL::Needle, 2.8f, NBlue).Fr(EFr::Cone, CBrown, 14.f);
	Add(TEXT("Pine"), TEXT("Scots pine")).F(EF::Pine, EH::Needles).In(W | S, 1).Clim(-5, 14, 0.25f, 1, 0.3f, 0.1f).Grow(30, 30, 400, 15, 600)
		.Shape(EC::Oval, 0.35f, 0.55f, 0.026f).B(EK::Plated, BOrange).L(EL::Needle, 5.5f, NMid).Fr(EFr::Cone, CBrown, 5.f).Ab(1.4f);
	Add(TEXT("Larch"), TEXT("European larch")).F(EF::Spire, EH::DeciduousNeedles).In(W, 1).Clim(-4, 10, 0.45f, 1, 0.45f, 0.1f).Grow(40, 30, 500, 15, 450)
		.Shape(EC::Conical, 0.3f, 0.2f, 0.024f).B(EK::Plated, BRed).L(EL::Needle, 3.f, NYellow).Fr(EFr::Cone, CBrown, 3.5f);
	Add(TEXT("BlackPine"), TEXT("Black pine")).F(EF::Pine, EH::Needles).In(W, 1).Clim(8, 15, 0.3f, 0.9f, 0.3f, 0.2f).Grow(35, 35, 500, 15, 600)
		.Shape(EC::Oval, 0.4f, 0.45f, 0.03f).B(EK::Plated, BDarkGrey).L(EL::Needle, 12.f, NDark).Fr(EFr::Cone, CBrown, 7.f);
	Add(TEXT("ArollaPine"), TEXT("Arolla pine")).F(EF::Pine, EH::Needles).In(W | S, 1).Clim(-5, 5, 0.4f, 1, 0.4f, 0.35f).Grow(25, 60, 800, 50, 300)
		.Shape(EC::Oval, 0.45f, 0.2f, 0.04f).B(EK::Plated, BDarkGrey).L(EL::Needle, 7.f, NBlue).Fr(EFr::Cone, CPurple, 7.f).Ab(0.6f);
	Add(TEXT("Cedar"), TEXT("Cedar of Lebanon")).F(EF::FlatConifer, EH::Needles).In(W, 1).Clim(8, 16, 0.35f, 0.9f, 0.35f, 0.4f).Grow(35, 50, 1000, 40, 200)
		.Shape(EC::Broad, 0.75f, 0.25f, 0.045f).B(EK::Plated, BDarkGrey).L(EL::Needle, 2.5f, NMid).Fr(EFr::Cone, CBrown, 10.f);
	Add(TEXT("AtlasCedar"), TEXT("Atlas cedar")).F(EF::FlatConifer, EH::Needles).In(W | Af, 1).Clim(8, 15, 0.35f, 0.9f, 0.35f, 0.4f).Grow(35, 45, 700, 35, 250)
		.Shape(EC::Conical, 0.55f, 0.2f, 0.04f).B(EK::Plated, BGrey).L(EL::Needle, 2.2f, NBlue).Fr(EFr::Cone, CBrown, 8.f);
	Add(TEXT("Cypress"), TEXT("Italian cypress")).F(EF::Broadleaf, EH::Needles).In(W, 1).Clim(12, 20, 0.2f, 0.8f, 0.3f, 0.3f).Grow(25, 30, 800, 15, 400)
		.Shape(EC::Columnar, 0.16f, 0.04f, 0.022f).B(EK::Fibrous, BRed).L(EL::Scale, 15.f, NDark).Fr(EFr::Cone, CGreyFruit, 3.f).Ab(0.7f);
	Add(TEXT("StonePine"), TEXT("Stone pine")).F(EF::Pine, EH::Needles).In(W, 1).Clim(13, 19, 0.25f, 0.8f, 0.25f, 0.2f).Grow(20, 30, 250, 15, 200)
		.Shape(EC::Umbrella, 1.f, 0.6f, 0.035f).B(EK::Plated, BOrange).L(EL::Needle, 13.f, NMid).Fr(EFr::Cone, CBrown, 12.f);
	Add(TEXT("AleppoPine"), TEXT("Aleppo pine")).F(EF::Pine, EH::Needles).In(W | Af, 1).Clim(14, 21, 0.15f, 0.65f, 0.25f, 0.1f).Grow(20, 25, 150, 10, 300)
		.Shape(EC::Irregular, 0.55f, 0.4f, 0.03f).B(EK::Plated, BGrey).L(EL::Needle, 8.f, NYellow).Fr(EFr::Cone, CBrown, 8.f).Ab(1.2f);
	Add(TEXT("MaritimePine"), TEXT("Maritime pine")).F(EF::Pine, EH::Needles).In(W, 1).Clim(11, 17, 0.45f, 1, 0.2f, 0.15f).Grow(30, 25, 200, 12, 400)
		.Shape(EC::Oval, 0.45f, 0.5f, 0.03f).B(EK::Plated, BRed).L(EL::Needle, 18.f, NMid).Fr(EFr::Cone, CBrown, 14.f);
	Add(TEXT("HolmOak"), TEXT("Holm oak")).F(EF::Broadleaf, EH::Evergreen).In(W | Af, 1).Clim(12, 20, 0.25f, 0.8f, 0.35f, 0.6f).Grow(20, 30, 1000, 15, 400)
		.Shape(EC::Round, 0.85f, 0.25f, 0.045f).B(EK::Furrowed, BDarkGrey).L(EL::Oval, 5, GDark).Fr(EFr::Nut, CBrown, 2.5f).Ab(1.4f);
	Add(TEXT("CorkOak"), TEXT("Cork oak")).F(EF::Broadleaf, EH::Evergreen).In(W | Af, 1).Clim(13, 19, 0.3f, 0.8f, 0.35f, 0.4f).Grow(18, 30, 300, 20, 120)
		.Shape(EC::Broad, 1.f, 0.3f, 0.05f).B(EK::Fibrous, BPale).L(EL::Oval, 5, GGrey).Fr(EFr::Nut, CBrown, 3.f);
	Add(TEXT("Olive"), TEXT("Olive")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(W | Af, 1).Clim(13, 21, 0.15f, 0.7f, 0.3f, 0.2f).Grow(8, 25, 1500, 8, 100)
		.Shape(EC::Irregular, 1.2f, 0.3f, 0.08f).B(EK::Furrowed, BOlive).L(EL::Lanceolate, 6, GOlive).Fr(EFr::Round, CPurple, 1.8f).Fl(PCream).Ab(1.2f);
	Add(TEXT("Carob"), TEXT("Carob")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(W | Af, 1).Clim(16, 23, 0.15f, 0.6f, 0.3f, 0.3f).Grow(12, 25, 500, 8, 120)
		.Shape(EC::Round, 1.f, 0.25f, 0.05f).B(EK::Smooth, BBrown).L(EL::Round, 5, GDark).Fr(EFr::Long, CBrown, 18.f);
	Add(TEXT("Fig"), TEXT("Fig")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(13, 21, 0.2f, 0.8f, 0.35f, 0.3f).Grow(8, 10, 150, 3, 150)
		.Shape(EC::Broad, 1.2f, 0.2f, 0.04f).B(EK::Smooth, BSilver).L(EL::Palmate, 20, GMid).Fr(EFr::Pear, CPurple, 4.f).Ab(0.6f);
	Add(TEXT("Almond"), TEXT("Almond")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(14, 21, 0.15f, 0.65f, 0.3f, 0.2f).Grow(8, 10, 60, 4, 200)
		.Shape(EC::Irregular, 0.9f, 0.25f, 0.04f).B(EK::Furrowed, BDarkBrown).L(EL::Lanceolate, 9, GGrey).Fr(EFr::Nut, CGreen, 3.5f).Fl(PPink).Ab(0.5f);
	Add(TEXT("Pomegranate"), TEXT("Pomegranate")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(14, 23, 0.15f, 0.7f, 0.35f, 0.3f).Grow(6, 8, 100, 3, 200)
		.Shape(EC::Irregular, 0.9f, 0.15f, 0.035f).B(EK::Smooth, BGrey).L(EL::Lanceolate, 6, GGlossy).Fr(EFr::Round, CRed, 4.5f).Fl(PRed).Ab(0.4f);
	Add(TEXT("Orange"), TEXT("Orange")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(W | S | A, 0).Clim(16, 24, 0.3f, 0.9f, 0.4f, 0.35f).Grow(9, 12, 100, 4, 250)
		.Shape(EC::Round, 0.9f, 0.2f, 0.035f).B(EK::Smooth, BGreen).L(EL::Oval, 9, GGlossy).Fr(EFr::Round, COrange, 4.f).Fl(PWhite).Ab(0.5f);
	Add(TEXT("Lemon"), TEXT("Lemon")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(W | S | A, 0).Clim(16, 24, 0.3f, 0.9f, 0.4f, 0.35f).Grow(6, 10, 60, 3, 250)
		.Shape(EC::Round, 1.f, 0.2f, 0.035f).B(EK::Smooth, BGrey).L(EL::Oval, 9, GFresh).Fr(EFr::Long, CYellow, 4.5f).Fl(PWhite).Ab(0.4f);
	Add(TEXT("PlaneTree"), TEXT("Oriental plane")).F(EF::Broadleaf, EH::Deciduous).In(W | S, 1).Clim(10, 17, 0.35f, 0.9f, 0.7f, 0.3f).Grow(30, 25, 2000, 20, 100)
		.Shape(EC::Broad, 0.9f, 0.3f, 0.045f).B(EK::Plated, BPale).L(EL::Palmate, 18, GMid).Fr(EFr::Burr, CBrown, 2.5f).Ab(0.6f);
	Add(TEXT("Laurel"), TEXT("Bay laurel")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(W, 1).Clim(12, 20, 0.35f, 0.9f, 0.45f, 0.7f).Grow(12, 20, 200, 10, 400)
		.Shape(EC::Oval, 0.6f, 0.15f, 0.03f).B(EK::Smooth, BBlack).L(EL::Lanceolate, 9, GGlossy).Fr(EFr::Cluster, CBlack, 1.2f);
	Add(TEXT("StrawberryTree"), TEXT("Strawberry tree")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(W, 1).Clim(12, 19, 0.3f, 0.9f, 0.35f, 0.5f).Grow(9, 15, 150, 8, 300)
		.Shape(EC::Irregular, 0.8f, 0.2f, 0.035f).B(EK::Scaly, BRed).L(EL::Serrated, 8, GGlossy).Fr(EFr::Cluster, CRed, 1.8f).Fl(PWhite);
	Add(TEXT("JudasTree"), TEXT("Judas tree")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(12, 19, 0.25f, 0.8f, 0.35f, 0.35f).Grow(10, 12, 100, 6, 200)
		.Shape(EC::Irregular, 0.9f, 0.2f, 0.035f).B(EK::Smooth, BDarkBrown).L(EL::Round, 9, GBlue).Fr(EFr::Long, CRed, 9.f).Fl(PMagenta).Ab(0.5f);
	Add(TEXT("Mulberry"), TEXT("Black mulberry")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(W | S, 1).Clim(10, 20, 0.3f, 0.9f, 0.45f, 0.4f).Grow(12, 12, 200, 6, 150)
		.Shape(EC::Round, 1.f, 0.2f, 0.04f).B(EK::Furrowed, BOrange).L(EL::Deltoid, 12, GMid).Fr(EFr::Cluster, CBlack, 2.f).Ab(0.4f);
	Add(TEXT("GreekJuniper"), TEXT("Greek juniper")).F(EF::Broadleaf, EH::Needles).In(W | S, 1).Clim(8, 18, 0.15f, 0.6f, 0.25f, 0.3f).Grow(15, 60, 1000, 15, 150)
		.Shape(EC::Irregular, 0.6f, 0.1f, 0.04f).B(EK::Fibrous, BRed).L(EL::Scale, 9.f, NBlue).Fr(EFr::Cluster, CBlue, 0.9f);

	// =====================================================================================================
	// The northern forests (taiga) of Asia and America
	// =====================================================================================================
	Add(TEXT("SiberianLarch"), TEXT("Siberian larch")).F(EF::Spire, EH::DeciduousNeedles).In(S | W, 1).Clim(-10, 3, 0.3f, 0.9f, 0.4f, 0.1f).Grow(40, 35, 500, 15, 500)
		.Shape(EC::Conical, 0.32f, 0.25f, 0.025f).B(EK::Scaly, BRed).L(EL::Needle, 3.f, NYellow).Fr(EFr::Cone, CBrown, 3.5f).Ab(1.4f);
	Add(TEXT("SiberianPine"), TEXT("Siberian pine")).F(EF::Pine, EH::Needles).In(S, 1).Clim(-8, 3, 0.4f, 1, 0.45f, 0.55f).Grow(35, 60, 800, 40, 300)
		.Shape(EC::Oval, 0.45f, 0.2f, 0.035f).B(EK::Plated, BDarkGrey).L(EL::Needle, 8.f, NBlue).Fr(EFr::Cone, CPurple, 8.f);
	Add(TEXT("SiberianFir"), TEXT("Siberian fir")).F(EF::Spire, EH::Needles).In(S, 1).Clim(-8, 3, 0.5f, 1, 0.55f, 0.9f).Grow(30, 35, 200, 30, 900)
		.Shape(EC::Conical, 0.22f, 0.06f, 0.02f).B(EK::Smooth, BGrey).L(EL::Needle, 2.6f, NDark).Fr(EFr::Cone, CBrown, 7.f);
	Add(TEXT("DahurianLarch"), TEXT("Dahurian larch")).F(EF::Spire, EH::DeciduousNeedles).In(S, 1).Clim(-15, -1, 0.25f, 0.9f, 0.6f, 0.1f).Grow(25, 40, 400, 15, 700)
		.Shape(EC::Conical, 0.3f, 0.3f, 0.022f).B(EK::Scaly, BDarkBrown).L(EL::Needle, 2.5f, NYellow).Fr(EFr::Cone, CBrown, 2.5f);
	Add(TEXT("BlackSpruce"), TEXT("Black spruce")).F(EF::Spire, EH::Needles).In(A, 1).Clim(-8, 4, 0.45f, 1, 0.85f, 0.5f).Grow(15, 40, 200, 15, 1500)
		.Shape(EC::Columnar, 0.18f, 0.05f, 0.02f).B(EK::Scaly, BDarkGrey).L(EL::Needle, 1.4f, NDark).Fr(EFr::Cone, CPurple, 2.5f).Ab(1.3f);
	Add(TEXT("WhiteSpruce"), TEXT("White spruce")).F(EF::Spire, EH::Needles).In(A, 1).Clim(-8, 6, 0.35f, 1, 0.5f, 0.55f).Grow(30, 40, 250, 25, 1000)
		.Shape(EC::Conical, 0.28f, 0.08f, 0.022f).B(EK::Scaly, BGrey).L(EL::Needle, 2.f, NBlue).Fr(EFr::Cone, CBrown, 5.f).Ab(1.3f);
	Add(TEXT("BalsamFir"), TEXT("Balsam fir")).F(EF::Spire, EH::Needles).In(A, 1).Clim(-3, 7, 0.55f, 1, 0.6f, 0.9f).Grow(20, 25, 150, 20, 1200)
		.Shape(EC::Conical, 0.25f, 0.06f, 0.02f).B(EK::Smooth, BGrey).L(EL::Needle, 2.2f, NDark).Fr(EFr::Cone, CPurple, 6.f);
	Add(TEXT("JackPine"), TEXT("Jack pine")).F(EF::Pine, EH::Needles).In(A, 1).Clim(-6, 6, 0.3f, 0.9f, 0.2f, 0.1f).Grow(20, 20, 150, 8, 900)
		.Shape(EC::Irregular, 0.35f, 0.45f, 0.022f).B(EK::Scaly, BDarkBrown).L(EL::Needle, 3.f, NYellow).Fr(EFr::Cone, CBrown, 4.f);
	Add(TEXT("Tamarack"), TEXT("Tamarack")).F(EF::Spire, EH::DeciduousNeedles).In(A, 1).Clim(-8, 5, 0.5f, 1, 0.9f, 0.1f).Grow(20, 25, 200, 15, 700)
		.Shape(EC::Conical, 0.3f, 0.3f, 0.02f).B(EK::Scaly, BRed).L(EL::Needle, 2.5f, NYellow).Fr(EFr::Cone, CBrown, 1.8f);
	Add(TEXT("PaperBirch"), TEXT("Paper birch")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(-8, 9, 0.45f, 1, 0.5f, 0.15f).Grow(25, 15, 120, 15, 600)
		.Shape(EC::Oval, 0.45f, 0.35f, 0.02f).B(EK::Birch, BWhite).L(EL::Serrated, 7, GFresh).Ab(1.2f);

	// =====================================================================================================
	// North America
	// =====================================================================================================
	Add(TEXT("SugarMaple"), TEXT("Sugar maple")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(3, 12, 0.55f, 1, 0.5f, 0.95f).Grow(30, 30, 300, 30, 300)
		.Shape(EC::Round, 0.65f, 0.35f, 0.03f).B(EK::Furrowed, BGrey).L(EL::Palmate, 13, GMid).Ab(1.5f);
	Add(TEXT("RedMaple"), TEXT("Red maple")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(4, 17, 0.5f, 1, 0.7f, 0.6f).Grow(25, 20, 150, 8, 350)
		.Shape(EC::Oval, 0.55f, 0.3f, 0.026f).B(EK::Smooth, BSilver).L(EL::Palmate, 9, GFresh).Fl(PRed).Ab(1.2f);
	Add(TEXT("WhiteOak"), TEXT("White oak")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(7, 17, 0.45f, 1, 0.45f, 0.45f).Grow(30, 45, 600, 30, 150)
		.Shape(EC::Broad, 0.85f, 0.32f, 0.04f).B(EK::Plated, BPale).L(EL::Lobed, 15, GMid).Fr(EFr::Nut, CBrown, 2.5f).Ab(1.3f);
	Add(TEXT("RedOak"), TEXT("Northern red oak")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(6, 15, 0.5f, 1, 0.45f, 0.4f).Grow(28, 30, 400, 25, 180)
		.Shape(EC::Round, 0.7f, 0.33f, 0.035f).B(EK::Furrowed, BDarkGrey).L(EL::Lobed, 15, GDark).Fr(EFr::Nut, CBrown, 2.5f).Ab(1.2f);
	Add(TEXT("AmericanElm"), TEXT("American elm")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(3, 18, 0.45f, 1, 0.65f, 0.5f).Grow(30, 25, 300, 15, 150)
		.Shape(EC::Vase, 0.8f, 0.4f, 0.03f).B(EK::Furrowed, BGrey).L(EL::Serrated, 12, GDark);
	Add(TEXT("AmericanBeech"), TEXT("American beech")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(5, 17, 0.55f, 1, 0.5f, 0.95f).Grow(30, 40, 300, 40, 300)
		.Shape(EC::Oval, 0.65f, 0.35f, 0.03f).B(EK::Smooth, BSilver).L(EL::Serrated, 10, GMid).Fr(EFr::Nut, CBrown, 1.5f).Ab(1.2f);
	Add(TEXT("Hickory"), TEXT("Shagbark hickory")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(7, 17, 0.5f, 1, 0.45f, 0.45f).Grow(30, 35, 300, 40, 150)
		.Shape(EC::Oval, 0.5f, 0.4f, 0.03f).B(EK::Fibrous, BGrey).L(EL::Pinnate, 25, GMid).Fr(EFr::Nut, CGreen, 4.f);
	Add(TEXT("BlackWalnut"), TEXT("Black walnut")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(7, 16, 0.5f, 1, 0.55f, 0.2f).Grow(30, 30, 200, 12, 80)
		.Shape(EC::Round, 0.75f, 0.35f, 0.035f).B(EK::Furrowed, BBlack).L(EL::Pinnate, 35, GFresh).Fr(EFr::Round, CGreen, 5.f);
	Add(TEXT("TulipTree"), TEXT("Tulip tree")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(9, 18, 0.55f, 1, 0.55f, 0.3f).Grow(40, 25, 300, 20, 150)
		.Shape(EC::Oval, 0.45f, 0.45f, 0.028f).B(EK::Furrowed, BGrey).L(EL::Palmate, 12, GFresh).Fl(POrange);
	Add(TEXT("Hemlock"), TEXT("Eastern hemlock")).F(EF::Spire, EH::Needles).In(A, 1).Clim(4, 12, 0.6f, 1, 0.55f, 1.f).Grow(30, 60, 600, 20, 700)
		.Shape(EC::Conical, 0.4f, 0.06f, 0.028f).B(EK::Scaly, BBrown).L(EL::Needle, 1.5f, NDark).Fr(EFr::Cone, CBrown, 2.f).Ab(1.2f);
	Add(TEXT("WhitePine"), TEXT("Eastern white pine")).F(EF::Pine, EH::Needles).In(A, 1).Clim(2, 14, 0.45f, 1, 0.4f, 0.4f).Grow(45, 35, 400, 10, 400)
		.Shape(EC::Oval, 0.4f, 0.4f, 0.028f).B(EK::Plated, BDarkGrey).L(EL::Needle, 10.f, NBlue).Fr(EFr::Cone, CBrown, 13.f).Ab(1.2f);
	Add(TEXT("AmericanSycamore"), TEXT("American sycamore")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(8, 19, 0.5f, 1, 0.85f, 0.3f).Grow(35, 25, 300, 10, 100)
		.Shape(EC::Broad, 0.8f, 0.3f, 0.04f).B(EK::Plated, BWhite).L(EL::Palmate, 18, GFresh).Fr(EFr::Burr, CBrown, 2.5f);
	Add(TEXT("BlackCherry"), TEXT("Black cherry")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(5, 16, 0.5f, 1, 0.45f, 0.3f).Grow(25, 20, 200, 10, 200)
		.Shape(EC::Oval, 0.5f, 0.4f, 0.026f).B(EK::Plated, BBlack).L(EL::Lanceolate, 10, GGlossy).Fr(EFr::Cluster, CBlack, 0.9f).Fl(PWhite);
	Add(TEXT("Sassafras"), TEXT("Sassafras")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(A, 1).Clim(8, 18, 0.5f, 1, 0.45f, 0.35f).Grow(18, 15, 100, 10, 300)
		.Shape(EC::Irregular, 0.6f, 0.3f, 0.028f).B(EK::Furrowed, BRed).L(EL::Palmate, 12, GFresh).Fr(EFr::Cluster, CBlue, 1.f);
	Add(TEXT("Dogwood"), TEXT("Flowering dogwood")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(A, 1).Clim(8, 19, 0.5f, 1, 0.45f, 0.9f).Grow(9, 12, 80, 6, 300)
		.Shape(EC::Broad, 1.f, 0.2f, 0.03f).B(EK::Plated, BGrey).L(EL::Oval, 10, GMid).Fr(EFr::Cluster, CRed, 1.f).Fl(PWhite).Ab(1.2f);
	Add(TEXT("Persimmon"), TEXT("American persimmon")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(10, 20, 0.45f, 1, 0.5f, 0.5f).Grow(18, 20, 150, 10, 150)
		.Shape(EC::Oval, 0.55f, 0.3f, 0.028f).B(EK::Plated, BBlack).L(EL::Oval, 12, GGlossy).Fr(EFr::Round, COrange, 3.5f);
	Add(TEXT("Magnolia"), TEXT("Southern magnolia")).F(EF::Broadleaf, EH::Evergreen).In(A, 1).Clim(14, 21, 0.6f, 1, 0.55f, 0.7f).Grow(25, 25, 200, 10, 200)
		.Shape(EC::Oval, 0.6f, 0.15f, 0.03f).B(EK::Smooth, BGrey).L(EL::Oval, 20, GGlossy).Fl(PWhite).Fr(EFr::Pod, CRed, 9.f);
	Add(TEXT("LiveOak"), TEXT("Southern live oak")).F(EF::Broadleaf, EH::Evergreen).In(A, 1).Clim(15, 23, 0.5f, 1, 0.45f, 0.3f).Grow(18, 30, 400, 20, 80)
		.Shape(EC::Broad, 1.6f, 0.25f, 0.06f).B(EK::Furrowed, BDarkGrey).L(EL::Oval, 6, GDark).Fr(EFr::Nut, CBlack, 2.f).Ab(1.3f);
	Add(TEXT("BaldCypress"), TEXT("Bald cypress")).F(EF::Spire, EH::DeciduousNeedles).In(A, 1).Clim(12, 22, 0.6f, 1, 1.f, 0.3f).Grow(35, 35, 1000, 20, 300)
		.Shape(EC::Conical, 0.45f, 0.3f, 0.04f).B(EK::Fibrous, BRed).L(EL::Needle, 1.6f, NYellow).Fr(EFr::Cone, CGreen, 3.f).But(0.5f);
	Add(TEXT("LongleafPine"), TEXT("Longleaf pine")).F(EF::Pine, EH::Needles).In(A, 1).Clim(15, 21, 0.5f, 1, 0.25f, 0.1f).Grow(35, 40, 300, 20, 250)
		.Shape(EC::Oval, 0.35f, 0.6f, 0.026f).B(EK::Plated, BOrange).L(EL::Needle, 30.f, NMid).Fr(EFr::Cone, CBrown, 20.f).Ab(1.3f);
	Add(TEXT("LoblollyPine"), TEXT("Loblolly pine")).F(EF::Pine, EH::Needles).In(A, 1).Clim(14, 21, 0.55f, 1, 0.5f, 0.3f).Grow(35, 25, 150, 10, 600)
		.Shape(EC::Oval, 0.4f, 0.5f, 0.028f).B(EK::Plated, BRed).L(EL::Needle, 18.f, NYellow).Fr(EFr::Cone, CBrown, 9.f).Ab(1.2f);
	Add(TEXT("Sweetgum"), TEXT("Sweetgum")).F(EF::Broadleaf, EH::Deciduous).In(A, 1).Clim(12, 21, 0.55f, 1, 0.6f, 0.35f).Grow(30, 20, 300, 20, 250)
		.Shape(EC::Conical, 0.5f, 0.3f, 0.028f).B(EK::Furrowed, BDarkGrey).L(EL::Palmate, 12, GGlossy).Fr(EFr::Burr, CBrown, 3.f);
	Add(TEXT("DouglasFir"), TEXT("Douglas fir")).F(EF::Spire, EH::Needles).In(A, 1).Clim(6, 13, 0.55f, 1, 0.5f, 0.5f).Grow(60, 40, 700, 15, 400)
		.Shape(EC::Conical, 0.28f, 0.25f, 0.025f).B(EK::Furrowed, BRed).L(EL::Needle, 2.5f, NMid).Fr(EFr::Cone, CBrown, 8.f).Ab(1.5f);
	Add(TEXT("WesternRedCedar"), TEXT("Western red cedar")).F(EF::Spire, EH::Needles).In(A, 1).Clim(6, 12, 0.7f, 1, 0.7f, 0.95f).Grow(50, 50, 1000, 20, 400)
		.Shape(EC::Conical, 0.35f, 0.1f, 0.035f).B(EK::Fibrous, BRed).L(EL::Scale, 2.f, NMid).Fr(EFr::Cone, CBrown, 1.2f).But(0.3f);
	Add(TEXT("Redwood"), TEXT("Coast redwood")).F(EF::Spire, EH::Needles).In(A, 1).Clim(10, 15, 0.75f, 1, 0.6f, 0.7f).Grow(85, 50, 2000, 15, 300)
		.Shape(EC::Conical, 0.18f, 0.35f, 0.035f).B(EK::Fibrous, BRed).L(EL::Needle, 2.f, NDark).Fr(EFr::Cone, CBrown, 2.5f).But(0.4f);
	Add(TEXT("GiantSequoia"), TEXT("Giant sequoia")).F(EF::Spire, EH::Needles).In(A, 1).Clim(5, 12, 0.45f, 0.9f, 0.45f, 0.3f).Grow(80, 60, 3000, 20, 50)
		.Shape(EC::Conical, 0.22f, 0.35f, 0.07f).B(EK::Fibrous, BOrange).L(EL::Scale, 1.5f, NBlue).Fr(EFr::Cone, CBrown, 6.f).But(0.5f).Ab(0.3f);
	Add(TEXT("SitkaSpruce"), TEXT("Sitka spruce")).F(EF::Spire, EH::Needles).In(A, 1).Clim(5, 11, 0.8f, 1, 0.6f, 0.6f).Grow(60, 45, 700, 25, 400)
		.Shape(EC::Conical, 0.3f, 0.15f, 0.028f).B(EK::Scaly, BGrey).L(EL::Needle, 2.2f, NBlue).Fr(EFr::Cone, CBrown, 8.f);
	Add(TEXT("PonderosaPine"), TEXT("Ponderosa pine")).F(EF::Pine, EH::Needles).In(A, 1).Clim(4, 12, 0.2f, 0.65f, 0.3f, 0.15f).Grow(40, 40, 600, 15, 200)
		.Shape(EC::Oval, 0.35f, 0.55f, 0.03f).B(EK::Plated, BOrange).L(EL::Needle, 20.f, NYellow).Fr(EFr::Cone, CBrown, 11.f).Ab(1.5f);
	Add(TEXT("RedCedar"), TEXT("Eastern red cedar")).F(EF::Broadleaf, EH::Needles).In(A, 1).Clim(6, 20, 0.3f, 0.9f, 0.3f, 0.2f).Grow(15, 30, 300, 10, 500)
		.Shape(EC::Conical, 0.35f, 0.05f, 0.025f).B(EK::Fibrous, BRed).L(EL::Scale, 9.f, NDark).Fr(EFr::Cluster, CBlue, 0.8f);
	Add(TEXT("Mesquite"), TEXT("Mesquite")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(A, 1).Clim(15, 25, 0.05f, 0.45f, 0.2f, 0.1f).Grow(9, 15, 200, 8, 150)
		.Shape(EC::Umbrella, 1.2f, 0.3f, 0.04f).B(EK::Furrowed, BDarkBrown).L(EL::Pinnate, 8, GOlive).Fr(EFr::Long, CYellow, 15.f).Ab(1.4f);
	Add(TEXT("Palmetto"), TEXT("Cabbage palmetto")).F(EF::FanPalm, EH::Evergreen).In(A, 1).Clim(17, 25, 0.5f, 1, 0.6f, 0.4f).Grow(15, 30, 100, 10, 300)
		.Shape(EC::Round, 0.4f, 0.85f, 0.02f).B(EK::Palm, BGrey).L(EL::Strap, 150, GMid).Fr(EFr::Cluster, CBlack, 1.f);

	// =====================================================================================================
	// East Asia
	// =====================================================================================================
	Add(TEXT("JapaneseMaple"), TEXT("Japanese maple")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(S, 1).Clim(8, 17, 0.6f, 1, 0.5f, 0.8f).Grow(8, 15, 100, 10, 300)
		.Shape(EC::Broad, 1.2f, 0.2f, 0.03f).B(EK::Smooth, BGrey).L(EL::Palmate, 7, GRed).Ab(1.2f);
	Add(TEXT("Ginkgo"), TEXT("Ginkgo")).F(EF::Broadleaf, EH::Deciduous).In(S, 1).Clim(8, 18, 0.5f, 1, 0.5f, 0.3f).Grow(30, 40, 2000, 25, 150)
		.Shape(EC::Irregular, 0.5f, 0.3f, 0.03f).B(EK::Furrowed, BGrey).L(EL::Deltoid, 7, GFresh).Fr(EFr::Round, CYellow, 2.f).Ab(0.4f);
	Add(TEXT("Camphor"), TEXT("Camphor tree")).F(EF::Broadleaf, EH::Evergreen).In(S, 1).Clim(15, 22, 0.6f, 1, 0.5f, 0.55f).Grow(25, 25, 1000, 10, 200)
		.Shape(EC::Broad, 0.9f, 0.25f, 0.04f).B(EK::Furrowed, BBrown).L(EL::Oval, 9, GGlossy).Fr(EFr::Cluster, CBlack, 0.8f).Ab(1.3f);
	Add(TEXT("Sugi"), TEXT("Japanese cedar")).F(EF::Spire, EH::Needles).In(S, 1).Clim(10, 16, 0.7f, 1, 0.55f, 0.6f).Grow(50, 45, 2000, 15, 500)
		.Shape(EC::Columnar, 0.22f, 0.25f, 0.03f).B(EK::Fibrous, BRed).L(EL::Scale, 1.2f, NDark).Fr(EFr::Cone, CBrown, 2.f).Ab(1.3f);
	Add(TEXT("RedPine"), TEXT("Japanese red pine")).F(EF::Pine, EH::Needles).In(S, 1).Clim(8, 16, 0.5f, 1, 0.3f, 0.2f).Grow(30, 30, 300, 15, 500)
		.Shape(EC::Irregular, 0.5f, 0.45f, 0.028f).B(EK::Plated, BRed).L(EL::Needle, 10.f, NMid).Fr(EFr::Cone, CBrown, 5.f);
	Add(TEXT("ChineseFir"), TEXT("China fir")).F(EF::Spire, EH::Needles).In(S, 1).Clim(15, 22, 0.65f, 1, 0.5f, 0.5f).Grow(30, 30, 300, 15, 600)
		.Shape(EC::Conical, 0.3f, 0.15f, 0.025f).B(EK::Fibrous, BBrown).L(EL::Needle, 5.f, NBlue).Fr(EFr::Cone, CBrown, 4.f);
	Add(TEXT("Zelkova"), TEXT("Keyaki")).F(EF::Broadleaf, EH::Deciduous).In(S, 1).Clim(8, 17, 0.55f, 1, 0.5f, 0.45f).Grow(30, 30, 1000, 20, 150)
		.Shape(EC::Vase, 0.85f, 0.25f, 0.035f).B(EK::Plated, BGrey).L(EL::Serrated, 8, GMid);
	Add(TEXT("KoreanPine"), TEXT("Korean pine")).F(EF::Pine, EH::Needles).In(S, 1).Clim(0, 8, 0.5f, 1, 0.45f, 0.6f).Grow(35, 50, 500, 30, 300)
		.Shape(EC::Oval, 0.45f, 0.3f, 0.032f).B(EK::Plated, BDarkGrey).L(EL::Needle, 10.f, NBlue).Fr(EFr::Cone, CBrown, 13.f);
	Add(TEXT("MongolianOak"), TEXT("Mongolian oak")).F(EF::Broadleaf, EH::Deciduous).In(S, 1).Clim(-2, 10, 0.45f, 1, 0.45f, 0.35f).Grow(25, 40, 400, 30, 200)
		.Shape(EC::Round, 0.7f, 0.35f, 0.035f).B(EK::Furrowed, BDarkGrey).L(EL::Lobed, 14, GMid).Fr(EFr::Nut, CBrown, 2.2f).Ab(1.2f);
	Add(TEXT("Bamboo"), TEXT("Giant bamboo")).F(EF::Bamboo, EH::Evergreen).Lay(ELy::Understorey).In(S | Af | A, 0).Clim(13, 28, 0.6f, 1, 0.6f, 0.5f).Grow(18, 2, 60, 40, 3000)
		.Shape(EC::Columnar, 0.35f, 0.4f, 0.006f).B(EK::Smooth, BGreen).L(EL::Lanceolate, 18, GFresh).Ab(0.6f);

	// =====================================================================================================
	// The tropics
	// =====================================================================================================
	Add(TEXT("Kapok"), TEXT("Kapok")).F(EF::Broadleaf, EH::Evergreen).In(A | Af, 0).Clim(22, 30, 0.55f, 1, 0.5f, 0.2f).Grow(60, 30, 300, 10, 12)
		.Shape(EC::Umbrella, 0.8f, 0.66f, 0.022f).B(EK::Smooth, BSilver).L(EL::Palmate, 18, GMid).Fr(EFr::Long, CBrown, 14.f).But(1.f).Ab(0.5f);
	Add(TEXT("Mahogany"), TEXT("Mahogany")).F(EF::Broadleaf, EH::Evergreen).In(A, 0).Clim(22, 30, 0.5f, 1, 0.45f, 0.5f).Grow(40, 30, 350, 15, 50)
		.Shape(EC::Round, 0.7f, 0.5f, 0.026f).B(EK::Scaly, BRed).L(EL::Pinnate, 25, GGlossy).Fr(EFr::Pear, CBrown, 10.f).But(0.75f).Ab(1.3f);
	Add(TEXT("SpanishCedar"), TEXT("Spanish cedar")).F(EF::Broadleaf, EH::Deciduous).In(A, 0).Clim(21, 30, 0.45f, 1, 0.4f, 0.3f).Grow(35, 25, 200, 12, 60)
		.Shape(EC::Oval, 0.6f, 0.45f, 0.028f).B(EK::Furrowed, BBrown).L(EL::Pinnate, 30, GFresh).Fr(EFr::Pear, CBrown, 3.f);
	Add(TEXT("Logwood"), TEXT("Logwood")).F(EF::Broadleaf, EH::Deciduous).Lay(ELy::Understorey).In(A, 0).Clim(22, 30, 0.25f, 0.75f, 0.45f, 0.3f).Grow(10, 12, 100, 6, 300)
		.Shape(EC::Irregular, 0.9f, 0.2f, 0.05f).B(EK::Fibrous, BDarkBrown).L(EL::Pinnate, 6, GDark).Fl(PYellow).Ab(1.2f);
	Add(TEXT("LignumVitae"), TEXT("Lignum vitae")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(A, 0).Clim(22, 30, 0.2f, 0.7f, 0.3f, 0.4f).Grow(9, 40, 500, 10, 200)
		.Shape(EC::Round, 0.9f, 0.25f, 0.045f).B(EK::Smooth, BOlive).L(EL::Pinnate, 6, GDark).Fl(PBlue).Fr(EFr::Round, COrange, 1.5f);
	Add(TEXT("Manchineel"), TEXT("Manchineel")).F(EF::Broadleaf, EH::Evergreen).In(A, 0).Clim(23, 30, 0.35f, 1, 0.5f, 0.2f).Grow(15, 15, 150, 8, 150)
		.Shape(EC::Round, 0.9f, 0.25f, 0.04f).B(EK::Furrowed, BGrey).L(EL::Oval, 8, GGlossy).Fr(EFr::Round, CGreen, 4.f).Coast();
	Add(TEXT("Calabash"), TEXT("Calabash tree")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(A, 0).Clim(22, 30, 0.35f, 0.9f, 0.45f, 0.3f).Grow(9, 12, 100, 6, 150)
		.Shape(EC::Broad, 1.1f, 0.2f, 0.04f).B(EK::Furrowed, BBrown).L(EL::Lanceolate, 8, GMid).Fr(EFr::Big, CGreen, 22.f);
	Add(TEXT("RoyalPalm"), TEXT("Royal palm")).F(EF::Palm, EH::Evergreen).In(A, 0).Clim(22, 30, 0.5f, 1, 0.6f, 0.3f).Grow(25, 20, 100, 8, 150)
		.Shape(EC::Round, 0.35f, 0.8f, 0.022f).B(EK::Smooth, BSilver).L(EL::Pinnate, 300, GMid).Fr(EFr::Cluster, CPurple, 1.f).Ab(0.8f);
	Add(TEXT("CoconutPalm"), TEXT("Coconut palm")).F(EF::Palm, EH::Evergreen).In(ER::All, 0).Clim(21, 30, 0.35f, 1, 0.5f, 0.2f).Grow(22, 15, 90, 6, 180)
		.Shape(EC::Round, 0.4f, 0.85f, 0.018f).B(EK::Palm, BBrown).L(EL::Pinnate, 400, GBright).Fr(EFr::Round, CGreen, 12.f).Coast().Ab(2.f);
	Add(TEXT("DatePalm"), TEXT("Date palm")).F(EF::Palm, EH::Evergreen).In(W | Af | S, 0).Clim(18, 29, 0.0f, 0.4f, 0.7f, 0.2f).Grow(20, 20, 150, 6, 150)
		.Shape(EC::Round, 0.45f, 0.85f, 0.025f).B(EK::Palm, BBrown).L(EL::Pinnate, 350, GBlue).Fr(EFr::Cluster, COrange, 2.5f);
	Add(TEXT("OilPalm"), TEXT("Oil palm")).F(EF::Palm, EH::Evergreen).In(Af, 0).Clim(22, 30, 0.6f, 1, 0.6f, 0.3f).Grow(20, 15, 100, 4, 150)
		.Shape(EC::Round, 0.5f, 0.75f, 0.03f).B(EK::Palm, BDarkBrown).L(EL::Pinnate, 450, GDark).Fr(EFr::Cluster, COrange, 3.f).Ab(1.2f);
	Add(TEXT("Breadfruit"), TEXT("Breadfruit")).F(EF::Broadleaf, EH::Evergreen).In(O | S, 0).Clim(22, 30, 0.6f, 1, 0.5f, 0.4f).Grow(20, 15, 80, 5, 150)
		.Shape(EC::Round, 0.75f, 0.25f, 0.032f).B(EK::Smooth, BGrey).L(EL::Palmate, 45, GGlossy).Fr(EFr::Big, CGreen, 18.f);
	Add(TEXT("Mango"), TEXT("Mango")).F(EF::Broadleaf, EH::Evergreen).In(S, 0).Clim(21, 30, 0.4f, 1, 0.45f, 0.4f).Grow(30, 25, 300, 6, 100)
		.Shape(EC::Round, 0.85f, 0.25f, 0.035f).B(EK::Furrowed, BDarkGrey).L(EL::Lanceolate, 25, GGlossy).Fr(EFr::Pear, COrange, 10.f).Ab(1.2f);
	Add(TEXT("Cacao"), TEXT("Cacao")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(A, 0).Clim(21, 30, 0.7f, 1, 0.5f, 0.9f).Grow(7, 6, 60, 3, 1000)
		.Shape(EC::Irregular, 0.8f, 0.2f, 0.035f).B(EK::Smooth, BBrown).L(EL::Oval, 25, GDark).Fr(EFr::Pod, COrange, 18.f).Ab(1.3f);
	Add(TEXT("Banana"), TEXT("Banana and plantain")).F(EF::Banana, EH::Evergreen).Lay(ELy::Understorey).In(S | Af | O | A, 0).Clim(20, 30, 0.6f, 1, 0.6f, 0.5f).Grow(5, 1, 12, 1, 1500)
		.Shape(EC::Round, 0.9f, 0.6f, 0.04f).B(EK::Smooth, BGreen).L(EL::Strap, 200, GBright).Fr(EFr::Long, CGreen, 18.f).Ab(1.2f);
	Add(TEXT("Papaya"), TEXT("Papaya")).F(EF::Banana, EH::Evergreen).Lay(ELy::Understorey).In(A, 0).Clim(21, 30, 0.5f, 1, 0.5f, 0.3f).Grow(6, 2, 15, 1, 800)
		.Shape(EC::Round, 0.5f, 0.75f, 0.03f).B(EK::Smooth, BGreen).L(EL::Palmate, 60, GMid).Fr(EFr::Pear, COrange, 15.f).Ab(0.6f);
	Add(TEXT("Avocado"), TEXT("Avocado")).F(EF::Broadleaf, EH::Evergreen).In(A, 0).Clim(17, 27, 0.5f, 1, 0.45f, 0.45f).Grow(20, 15, 400, 5, 150)
		.Shape(EC::Round, 0.7f, 0.2f, 0.03f).B(EK::Furrowed, BDarkBrown).L(EL::Oval, 15, GDark).Fr(EFr::Pear, CGreen, 9.f).Ab(0.8f);
	Add(TEXT("Guava"), TEXT("Guava")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(A, 0).Clim(20, 30, 0.4f, 1, 0.45f, 0.4f).Grow(8, 8, 40, 3, 300)
		.Shape(EC::Irregular, 0.9f, 0.15f, 0.03f).B(EK::Smooth, BOrange).L(EL::Oval, 10, GMid).Fr(EFr::Round, CYellow, 5.f).Fl(PWhite).Ab(0.8f);
	Add(TEXT("Cashew"), TEXT("Cashew")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(A | S, 0).Clim(21, 30, 0.3f, 0.85f, 0.4f, 0.3f).Grow(12, 10, 60, 3, 200)
		.Shape(EC::Broad, 1.2f, 0.2f, 0.035f).B(EK::Furrowed, BBrown).L(EL::Obovate, 15, GGlossy).Fr(EFr::Pear, CRed, 7.f).Ab(0.6f);
	Add(TEXT("Tamarind"), TEXT("Tamarind")).F(EF::Broadleaf, EH::Evergreen).In(Af | S, 0).Clim(20, 30, 0.25f, 0.8f, 0.4f, 0.3f).Grow(25, 30, 200, 10, 100)
		.Shape(EC::Broad, 0.9f, 0.3f, 0.04f).B(EK::Furrowed, BDarkGrey).L(EL::Pinnate, 12, GMid).Fr(EFr::Long, CBrown, 12.f).Ab(1.2f);
	Add(TEXT("Baobab"), TEXT("Baobab")).F(EF::Broadleaf, EH::Deciduous).In(Af | O, 0).Clim(20, 30, 0.1f, 0.5f, 0.3f, 0.05f).Grow(20, 60, 2000, 25, 10)
		.Shape(EC::Umbrella, 1.f, 0.55f, 0.14f).B(EK::Smooth, BSilver).L(EL::Palmate, 10, GMid).Fr(EFr::Pear, CGreyFruit, 15.f).Ab(0.7f);
	Add(TEXT("Acacia"), TEXT("Umbrella thorn")).F(EF::Broadleaf, EH::Evergreen).In(Af | S, 0).Clim(18, 30, 0.08f, 0.55f, 0.3f, 0.1f).Grow(12, 15, 150, 5, 80)
		.Shape(EC::Umbrella, 1.4f, 0.6f, 0.035f).B(EK::Furrowed, BDarkBrown).L(EL::Pinnate, 6, GOlive).Fr(EFr::Long, CBrown, 8.f).Ab(2.f);
	Add(TEXT("Teak"), TEXT("Teak")).F(EF::Broadleaf, EH::Deciduous).In(S, 0).Clim(21, 30, 0.4f, 0.85f, 0.45f, 0.3f).Grow(35, 25, 300, 20, 200)
		.Shape(EC::Oval, 0.6f, 0.45f, 0.028f).B(EK::Fibrous, BGrey).L(EL::Oval, 40, GMid).Fl(PCream).Ab(1.2f);
	Add(TEXT("Banyan"), TEXT("Banyan")).F(EF::Broadleaf, EH::Evergreen).In(S, 0).Clim(21, 30, 0.45f, 1, 0.5f, 0.4f).Grow(25, 30, 500, 10, 20)
		.Shape(EC::Broad, 2.f, 0.25f, 0.08f).B(EK::Smooth, BGrey).L(EL::Oval, 18, GGlossy).Fr(EFr::Cluster, CRed, 1.5f).But(0.8f).Ab(0.6f);
	Add(TEXT("BrazilNut"), TEXT("Brazil nut")).F(EF::Broadleaf, EH::Deciduous).In(A, 0).Clim(24, 30, 0.65f, 1, 0.45f, 0.3f).Grow(50, 50, 800, 15, 3)
		.Shape(EC::Umbrella, 0.6f, 0.65f, 0.03f).B(EK::Furrowed, BGrey).L(EL::Oval, 30, GMid).Fr(EFr::Big, CBrown, 13.f).But(0.6f).Ab(0.4f);
	Add(TEXT("Ebony"), TEXT("Ebony")).F(EF::Broadleaf, EH::Evergreen).In(Af | S, 0).Clim(22, 30, 0.6f, 1, 0.5f, 0.8f).Grow(25, 40, 300, 15, 150)
		.Shape(EC::Oval, 0.5f, 0.35f, 0.03f).B(EK::Smooth, BBlack).L(EL::Oval, 10, GGlossy).Fr(EFr::Round, CYellow, 3.f);
	Add(TEXT("Clove"), TEXT("Clove")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(S, 0).Clim(23, 30, 0.7f, 1, 0.5f, 0.5f).Grow(12, 15, 100, 6, 300)
		.Shape(EC::Conical, 0.5f, 0.15f, 0.028f).B(EK::Smooth, BGrey).L(EL::Lanceolate, 10, GGlossy).Fl(PPink).Ab(0.5f);
	Add(TEXT("Nutmeg"), TEXT("Nutmeg")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(S, 0).Clim(23, 30, 0.7f, 1, 0.5f, 0.7f).Grow(15, 15, 100, 7, 300)
		.Shape(EC::Conical, 0.55f, 0.15f, 0.028f).B(EK::Smooth, BGrey).L(EL::Oval, 10, GGlossy).Fr(EFr::Pear, CYellow, 5.f).Ab(0.5f);
	Add(TEXT("Cinnamon"), TEXT("Cinnamon")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(S, 0).Clim(23, 30, 0.65f, 1, 0.5f, 0.6f).Grow(12, 10, 100, 5, 400)
		.Shape(EC::Oval, 0.6f, 0.15f, 0.028f).B(EK::Smooth, BRed).L(EL::Oval, 12, GRed).Fr(EFr::Cluster, CPurple, 1.2f).Ab(0.6f);
	Add(TEXT("Jackfruit"), TEXT("Jackfruit")).F(EF::Broadleaf, EH::Evergreen).In(S, 0).Clim(22, 30, 0.6f, 1, 0.5f, 0.5f).Grow(20, 15, 100, 5, 150)
		.Shape(EC::Round, 0.7f, 0.25f, 0.032f).B(EK::Furrowed, BBrown).L(EL::Oval, 15, GGlossy).Fr(EFr::Pod, CGreen, 35.f).Ab(0.8f);
	Add(TEXT("Lychee"), TEXT("Lychee")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(S, 0).Clim(19, 26, 0.6f, 1, 0.5f, 0.4f).Grow(15, 15, 200, 6, 200)
		.Shape(EC::Round, 1.f, 0.2f, 0.032f).B(EK::Smooth, BGrey).L(EL::Lanceolate, 10, GGlossy).Fr(EFr::Cluster, CRed, 3.f).Ab(0.5f);
	Add(TEXT("Sapodilla"), TEXT("Sapodilla")).F(EF::Broadleaf, EH::Evergreen).In(A, 0).Clim(22, 30, 0.5f, 1, 0.45f, 0.45f).Grow(20, 20, 150, 6, 200)
		.Shape(EC::Round, 0.7f, 0.25f, 0.032f).B(EK::Furrowed, BDarkBrown).L(EL::Oval, 10, GGlossy).Fr(EFr::Round, CBrown, 6.f);
	Add(TEXT("Dipterocarp"), TEXT("Meranti")).F(EF::Broadleaf, EH::Evergreen).In(S, 0).Clim(23, 30, 0.7f, 1, 0.5f, 0.5f).Grow(60, 35, 400, 30, 30)
		.Shape(EC::Umbrella, 0.55f, 0.65f, 0.025f).B(EK::Furrowed, BBrown).L(EL::Oval, 12, GGlossy).But(0.8f).Ab(1.5f);
	Add(TEXT("AfricanMahogany"), TEXT("African mahogany")).F(EF::Broadleaf, EH::Evergreen).In(Af, 0).Clim(22, 29, 0.45f, 1, 0.5f, 0.4f).Grow(40, 30, 300, 20, 40)
		.Shape(EC::Round, 0.65f, 0.55f, 0.028f).B(EK::Plated, BGrey).L(EL::Oval, 10, GGlossy).Fr(EFr::Round, CBrown, 6.f).But(0.5f).Ab(1.3f);
	Add(TEXT("Iroko"), TEXT("Iroko")).F(EF::Broadleaf, EH::Deciduous).In(Af, 0).Clim(22, 30, 0.5f, 1, 0.5f, 0.3f).Grow(50, 35, 500, 20, 20)
		.Shape(EC::Umbrella, 0.6f, 0.6f, 0.03f).B(EK::Furrowed, BGrey).L(EL::Oval, 15, GMid).But(0.4f);
	Add(TEXT("Mangrove"), TEXT("Red mangrove")).F(EF::Broadleaf, EH::Evergreen).In(ER::All, 0).Clim(22, 30, 0.35f, 1, 1.f, 0.2f).Grow(10, 12, 100, 5, 1000)
		.Shape(EC::Round, 0.9f, 0.3f, 0.035f).B(EK::Smooth, BGrey).L(EL::Oval, 10, GGlossy).But(1.f).Coast().Ab(1.5f);
	Add(TEXT("SeaGrape"), TEXT("Sea grape")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(A, 0).Clim(22, 30, 0.3f, 1, 0.3f, 0.2f).Grow(8, 10, 100, 5, 300)
		.Shape(EC::Irregular, 1.2f, 0.1f, 0.035f).B(EK::Smooth, BPale).L(EL::Round, 20, GMid).Fr(EFr::Cluster, CPurple, 1.8f).Coast();
	Add(TEXT("Casuarina"), TEXT("Beach she-oak")).F(EF::Pine, EH::Needles).In(O | S | Af, 0).Clim(18, 30, 0.35f, 1, 0.25f, 0.2f).Grow(25, 15, 100, 5, 400)
		.Shape(EC::Conical, 0.4f, 0.3f, 0.022f).B(EK::Furrowed, BDarkBrown).L(EL::Needle, 18.f, NMid).Fr(EFr::Cone, CBrown, 1.5f).Coast();
	Add(TEXT("Pandanus"), TEXT("Screw pine")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(O | S | Af, 0).Clim(22, 30, 0.4f, 1, 0.5f, 0.3f).Grow(8, 10, 80, 5, 300)
		.Shape(EC::Irregular, 0.9f, 0.45f, 0.03f).B(EK::Palm, BBrown).L(EL::Strap, 90, GMid).Fr(EFr::Big, COrange, 18.f).But(0.8f).Coast();
	Add(TEXT("DragonTree"), TEXT("Dragon tree")).F(EF::Broadleaf, EH::Evergreen).In(W | Af, 0).Clim(16, 23, 0.1f, 0.55f, 0.3f, 0.2f).Grow(12, 60, 650, 30, 50)
		.Shape(EC::Umbrella, 1.f, 0.4f, 0.06f).B(EK::Smooth, BSilver).L(EL::Strap, 50, GBlue).Ab(0.4f);
	Add(TEXT("Argan"), TEXT("Argan")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(W | Af, 0).Clim(16, 22, 0.1f, 0.4f, 0.25f, 0.2f).Grow(8, 30, 200, 6, 100)
		.Shape(EC::Irregular, 1.3f, 0.15f, 0.05f).B(EK::Furrowed, BDarkBrown).L(EL::Lanceolate, 3, GDark).Fr(EFr::Round, CYellow, 3.f);
	Add(TEXT("Jacaranda"), TEXT("Jacaranda")).F(EF::Broadleaf, EH::Deciduous).In(A, -1).Clim(17, 25, 0.4f, 0.9f, 0.45f, 0.3f).Grow(15, 12, 100, 8, 200)
		.Shape(EC::Umbrella, 1.f, 0.35f, 0.03f).B(EK::Furrowed, BBrown).L(EL::Pinnate, 30, GFresh).Fl(PPurple);
	Add(TEXT("Rubber"), TEXT("Para rubber")).F(EF::Broadleaf, EH::Deciduous).In(A, 0).Clim(23, 30, 0.7f, 1, 0.5f, 0.6f).Grow(30, 20, 100, 7, 300)
		.Shape(EC::Oval, 0.5f, 0.45f, 0.026f).B(EK::Smooth, BGrey).L(EL::Oval, 15, GGlossy).Fr(EFr::Round, CBrown, 4.f);

	// =====================================================================================================
	// The southern lands
	// =====================================================================================================
	Add(TEXT("NorfolkPine"), TEXT("Norfolk Island pine")).F(EF::Spire, EH::Needles).In(O, 0).Clim(16, 23, 0.5f, 1, 0.5f, 0.4f).Grow(50, 30, 300, 15, 200)
		.Shape(EC::Conical, 0.28f, 0.15f, 0.022f).B(EK::Scaly, BBrown).L(EL::Scale, 1.f, NMid).Fr(EFr::Cone, CBrown, 12.f).Coast();
	Add(TEXT("MonkeyPuzzle"), TEXT("Monkey puzzle")).F(EF::Pine, EH::Needles).In(A, -1).Clim(6, 12, 0.55f, 1, 0.4f, 0.3f).Grow(40, 60, 1000, 40, 200)
		.Shape(EC::Umbrella, 0.5f, 0.55f, 0.032f).B(EK::Plated, BGrey).L(EL::Needle, 4.f, NDark).Fr(EFr::Cone, CBrown, 15.f).Ab(1.3f);
	Add(TEXT("Kauri"), TEXT("Kauri")).F(EF::Broadleaf, EH::Evergreen).In(O, -1).Clim(13, 18, 0.7f, 1, 0.45f, 0.4f).Grow(50, 70, 2000, 40, 100)
		.Shape(EC::Broad, 0.6f, 0.6f, 0.055f).B(EK::Plated, BSilver).L(EL::Lanceolate, 6, GBlue).Fr(EFr::Cone, CGreen, 7.f).Ab(1.2f);
	Add(TEXT("SouthernBeech"), TEXT("Southern beech")).F(EF::Broadleaf, EH::Evergreen).In(A | O, -1).Clim(3, 12, 0.6f, 1, 0.5f, 0.8f).Grow(35, 30, 400, 20, 500)
		.Shape(EC::Oval, 0.6f, 0.35f, 0.03f).B(EK::Smooth, BDarkGrey).L(EL::Round, 3, GDark).Ab(1.6f);
	Add(TEXT("Lenga"), TEXT("Lenga beech")).F(EF::Broadleaf, EH::Deciduous).In(A, -1).Clim(0, 8, 0.55f, 1, 0.5f, 0.6f).Grow(28, 30, 300, 20, 600)
		.Shape(EC::Oval, 0.55f, 0.35f, 0.028f).B(EK::Smooth, BGrey).L(EL::Serrated, 3.5f, GMid).Ab(1.4f);
	Add(TEXT("BlueGum"), TEXT("Blue gum")).F(EF::Broadleaf, EH::Evergreen).In(O, 0).Clim(10, 22, 0.35f, 1, 0.5f, 0.1f).Grow(55, 15, 400, 5, 250)
		.Shape(EC::Irregular, 0.45f, 0.45f, 0.028f).B(EK::Plated, BWhite).L(EL::Lanceolate, 18, GBlue).Fl(PCream).Ab(1.5f);
	Add(TEXT("RiverRedGum"), TEXT("River red gum")).F(EF::Broadleaf, EH::Evergreen).In(O, 0).Clim(14, 26, 0.2f, 0.8f, 0.85f, 0.1f).Grow(35, 20, 500, 8, 100)
		.Shape(EC::Broad, 0.9f, 0.3f, 0.045f).B(EK::Plated, BPale).L(EL::Lanceolate, 15, GGrey).Fl(PCream).Ab(1.2f);
	Add(TEXT("Podocarp"), TEXT("Yellowwood")).F(EF::Broadleaf, EH::Needles).In(Af | O, -1).Clim(10, 20, 0.65f, 1, 0.5f, 0.8f).Grow(30, 50, 800, 25, 300)
		.Shape(EC::Oval, 0.5f, 0.3f, 0.035f).B(EK::Fibrous, BBrown).L(EL::Lanceolate, 4, GDark).Fr(EFr::Round, CPurple, 1.5f);
	Add(TEXT("TreeFern"), TEXT("Tree fern")).F(EF::TreeFern, EH::Evergreen).Lay(ELy::Understorey).In(O | A | Af | S, 0).Clim(9, 24, 0.75f, 1, 0.65f, 0.9f).Grow(8, 20, 300, 10, 500)
		.Shape(EC::Round, 0.6f, 0.8f, 0.03f).B(EK::Fibrous, BDarkBrown).L(EL::Pinnate, 250, GFresh).Ab(1.3f);
	Add(TEXT("SilverTree"), TEXT("Silver tree")).F(EF::Broadleaf, EH::Evergreen).Lay(ELy::Understorey).In(Af, -1).Clim(13, 19, 0.35f, 0.8f, 0.35f, 0.2f).Grow(10, 12, 80, 6, 300)
		.Shape(EC::Conical, 0.5f, 0.2f, 0.03f).B(EK::Smooth, BGrey).L(EL::Lanceolate, 12, GSilver);

	Add(TEXT("Coihue"), TEXT("Coigue beech")).F(EF::Broadleaf, EH::Evergreen).In(A, -1).Clim(5, 12, 0.55f, 1, 0.55f, 0.6f).Grow(38, 35, 500, 20, 400)
		.Shape(EC::Oval, 0.6f, 0.4f, 0.032f).B(EK::Furrowed, BDarkGrey).L(EL::Serrated, 3, GDark).Ab(1.3f);
	Add(TEXT("Rauli"), TEXT("Rauli beech")).F(EF::Broadleaf, EH::Deciduous).In(A, -1).Clim(7, 13, 0.6f, 1, 0.5f, 0.55f).Grow(35, 30, 400, 20, 350)
		.Shape(EC::Oval, 0.55f, 0.4f, 0.03f).B(EK::Furrowed, BBrown).L(EL::Oval, 7, GMid);
	Add(TEXT("Alerce"), TEXT("Alerce")).F(EF::Spire, EH::Needles).In(A, -1).Clim(6, 11, 0.7f, 1, 0.7f, 0.4f).Grow(45, 120, 3000, 40, 250)
		.Shape(EC::Conical, 0.3f, 0.35f, 0.045f).B(EK::Fibrous, BRed).L(EL::Scale, 0.5f, NMid).Fr(EFr::Cone, CBrown, 1.f);
	Add(TEXT("CordilleranCypress"), TEXT("Cordilleran cypress")).F(EF::Spire, EH::Needles).In(A, -1).Clim(5, 13, 0.25f, 0.7f, 0.3f, 0.15f).Grow(20, 45, 600, 20, 300)
		.Shape(EC::Conical, 0.35f, 0.15f, 0.032f).B(EK::Fibrous, BBrown).L(EL::Scale, 0.6f, NYellow).Fr(EFr::Cone, CBrown, 1.f);
	Add(TEXT("Nire"), TEXT("Antarctic beech")).F(EF::Broadleaf, EH::Deciduous).In(A, -1).Clim(-3, 8, 0.25f, 1, 0.6f, 0.2f).Grow(12, 30, 200, 15, 500)
		.Shape(EC::Irregular, 0.6f, 0.3f, 0.03f).B(EK::Furrowed, BDarkGrey).L(EL::Serrated, 2.5f, GMid).Ab(0.9f);
	Add(TEXT("ParanaPine"), TEXT("Parana pine")).F(EF::Pine, EH::Needles).In(A, -1).Clim(13, 20, 0.55f, 1, 0.45f, 0.25f).Grow(35, 40, 400, 20, 200)
		.Shape(EC::Umbrella, 0.55f, 0.65f, 0.028f).B(EK::Plated, BBrown).L(EL::Needle, 5.f, NDark).Fr(EFr::Cone, CBrown, 18.f).Ab(1.3f);
	Add(TEXT("Espino"), TEXT("Espino")).F(EF::Broadleaf, EH::Deciduous).In(A, -1).Clim(10, 22, 0.1f, 0.45f, 0.35f, 0.05f).Grow(6, 15, 100, 6, 150)
		.Shape(EC::Umbrella, 1.1f, 0.35f, 0.045f).B(EK::Furrowed, BDarkBrown).L(EL::Pinnate, 5, GGrey).Fr(EFr::Long, CBrown, 7.f).Fl(PYellow);
	Add(TEXT("Algarrobo"), TEXT("Algarrobo")).F(EF::Broadleaf, EH::Deciduous).In(A, 0).Clim(13, 25, 0.04f, 0.35f, 0.3f, 0.05f).Grow(10, 20, 300, 8, 90)
		.Shape(EC::Broad, 1.1f, 0.3f, 0.05f).B(EK::Furrowed, BDarkBrown).L(EL::Pinnate, 8, GOlive).Fr(EFr::Long, CBrown, 16.f);
	Add(TEXT("Ombu"), TEXT("Ombu")).F(EF::Broadleaf, EH::Evergreen).In(A, -1).Clim(13, 20, 0.3f, 0.7f, 0.5f, 0.1f).Grow(14, 15, 300, 10, 20)
		.Shape(EC::Broad, 1.3f, 0.25f, 0.09f).B(EK::Smooth, BPale).L(EL::Oval, 12, GGlossy).But(0.6f).Ab(0.4f);
	Add(TEXT("Quebracho"), TEXT("Red quebracho")).F(EF::Broadleaf, EH::Evergreen).In(A, -1).Clim(18, 27, 0.22f, 0.6f, 0.45f, 0.2f).Grow(20, 40, 300, 20, 200)
		.Shape(EC::Irregular, 0.6f, 0.45f, 0.03f).B(EK::Plated, BDarkBrown).L(EL::Lanceolate, 5, GDark).Ab(1.3f);
	Add(TEXT("CamelThorn"), TEXT("Camel thorn")).F(EF::Broadleaf, EH::Evergreen).In(Af, -1).Clim(14, 24, 0.04f, 0.4f, 0.25f, 0.05f).Grow(12, 25, 250, 10, 60)
		.Shape(EC::Umbrella, 1.2f, 0.45f, 0.045f).B(EK::Furrowed, BDarkBrown).L(EL::Pinnate, 5, GGrey).Fr(EFr::Long, CGreyFruit, 9.f).Fl(PYellow);
	Add(TEXT("SweetThorn"), TEXT("Sweet thorn")).F(EF::Broadleaf, EH::Deciduous).In(Af, -1).Clim(10, 24, 0.15f, 0.6f, 0.45f, 0.1f).Grow(10, 10, 80, 5, 250)
		.Shape(EC::Round, 0.9f, 0.3f, 0.035f).B(EK::Furrowed, BDarkBrown).L(EL::Pinnate, 6, GMid).Fr(EFr::Long, CBrown, 10.f).Fl(PYellow);
	Add(TEXT("Marula"), TEXT("Marula")).F(EF::Broadleaf, EH::Deciduous).In(Af, 0).Clim(18, 27, 0.25f, 0.65f, 0.35f, 0.1f).Grow(15, 15, 200, 8, 60)
		.Shape(EC::Round, 0.9f, 0.3f, 0.045f).B(EK::Plated, BGrey).L(EL::Pinnate, 20, GFresh).Fr(EFr::Round, CYellow, 4.f);
	Add(TEXT("MountainCedar"), TEXT("Mountain cedar")).F(EF::Spire, EH::Needles).In(Af, -1).Clim(6, 16, 0.35f, 0.8f, 0.35f, 0.15f).Grow(20, 40, 500, 20, 300)
		.Shape(EC::Conical, 0.45f, 0.2f, 0.035f).B(EK::Fibrous, BGrey).L(EL::Scale, 0.8f, NBlue).Fr(EFr::Cone, CBrown, 2.f);
	Add(TEXT("AfricanJuniper"), TEXT("African juniper")).F(EF::Spire, EH::Needles).In(Af, 0).Clim(8, 18, 0.3f, 0.75f, 0.45f, 0.3f).Grow(30, 45, 500, 20, 350)
		.Shape(EC::Conical, 0.4f, 0.3f, 0.032f).B(EK::Fibrous, BRed).L(EL::Scale, 0.8f, NMid).Fr(EFr::Cluster, CBlue, 0.6f);
	Add(TEXT("SnowGum"), TEXT("Snow gum")).F(EF::Broadleaf, EH::Evergreen).In(O, -1).Clim(1, 10, 0.35f, 1, 0.45f, 0.15f).Grow(12, 25, 400, 10, 400)
		.Shape(EC::Irregular, 0.75f, 0.35f, 0.035f).B(EK::Smooth, BPale).L(EL::Lanceolate, 9, GBlue).Fl(PWhite).Ab(1.2f);
	Add(TEXT("MountainAsh"), TEXT("Mountain ash")).F(EF::Broadleaf, EH::Evergreen).In(O, -1).Clim(8, 15, 0.6f, 1, 0.55f, 0.1f).Grow(75, 20, 450, 15, 200)
		.Shape(EC::Irregular, 0.3f, 0.65f, 0.025f).B(EK::Smooth, BPale).L(EL::Lanceolate, 14, GBlue).Fl(PCream).Ab(1.4f);
	Add(TEXT("Coolabah"), TEXT("Coolabah")).F(EF::Broadleaf, EH::Evergreen).In(O, -1).Clim(18, 28, 0.04f, 0.4f, 0.6f, 0.05f).Grow(14, 25, 400, 10, 60)
		.Shape(EC::Broad, 1.f, 0.3f, 0.045f).B(EK::Furrowed, BGrey).L(EL::Lanceolate, 12, GGrey).Fl(PCream);
	Add(TEXT("Jarrah"), TEXT("Jarrah")).F(EF::Broadleaf, EH::Evergreen).In(O, -1).Clim(14, 21, 0.35f, 0.7f, 0.3f, 0.2f).Grow(35, 40, 800, 15, 300)
		.Shape(EC::Irregular, 0.5f, 0.45f, 0.032f).B(EK::Fibrous, BRed).L(EL::Lanceolate, 10, GDark).Fl(PWhite).Ab(1.2f);
	Add(TEXT("Karri"), TEXT("Karri")).F(EF::Broadleaf, EH::Evergreen).In(O, -1).Clim(13, 19, 0.6f, 0.95f, 0.5f, 0.2f).Grow(60, 25, 400, 15, 200)
		.Shape(EC::Irregular, 0.35f, 0.6f, 0.028f).B(EK::Smooth, BOrange).L(EL::Lanceolate, 11, GDark).Fl(PCream);
	Add(TEXT("Rimu"), TEXT("Rimu")).F(EF::Spire, EH::Needles).In(O, -1).Clim(7, 14, 0.7f, 1, 0.55f, 0.7f).Grow(40, 80, 900, 30, 300)
		.Shape(EC::Irregular, 0.4f, 0.4f, 0.032f).B(EK::Scaly, BDarkBrown).L(EL::Scale, 0.4f, NYellow).Ab(1.3f);
	Add(TEXT("Totara"), TEXT("Totara")).F(EF::Broadleaf, EH::Needles).In(O, -1).Clim(8, 15, 0.5f, 0.9f, 0.45f, 0.4f).Grow(28, 60, 900, 25, 300)
		.Shape(EC::Oval, 0.6f, 0.3f, 0.045f).B(EK::Fibrous, BBrown).L(EL::Lanceolate, 2.5f, NYellow).Fr(EFr::Round, CRed, 1.f);
	Add(TEXT("CypressPine"), TEXT("Cypress pine")).F(EF::Spire, EH::Needles).In(O, 0).Clim(14, 24, 0.12f, 0.5f, 0.2f, 0.15f).Grow(16, 30, 200, 10, 500)
		.Shape(EC::Conical, 0.35f, 0.2f, 0.03f).B(EK::Furrowed, BDarkGrey).L(EL::Scale, 0.4f, NBlue).Fr(EFr::Cone, CBrown, 2.f);

	// A dead tree (not a species: a few stand in every wood).
	Add(TEXT("DeadTree"), TEXT("Dead tree")).F(EF::Dead, EH::Deciduous).In(ER::All, 0).Clim(-10, 30, 0.f, 1, 0.5f, 0.5f).Grow(14, 30, 30, 999, 5)
		.Shape(EC::Round, 0.6f, 0.3f, 0.037f).B(EK::Fibrous, BSilver).Ab(0.05f).bHidden = true;

	// =====================================================================================================
	// Bushes
	// =====================================================================================================
	auto Bush = [&](const TCHAR* Key, const TCHAR* Name, EPlantForm Form, EPlantHabit Habit, int32 Realms, float Tmin, float Tmax, float Wmin, float Wmax,
		float Soil, float Shade, float Cm) -> FPlantSpecies&
	{
		FPlantSpecies& B = Add(Key, Name).F(Form, Habit).Lay(ELy::Shrub).In(Realms, 0).Clim(Tmin, Tmax, Wmin, Wmax, Soil, Shade);
		B.SizeCm = Cm;
		B.HeightM = Cm * 0.01f;
		B.HalfYears = 3.f;
		B.LifeYears = 40.f;
		B.FruitYears = 3.f;
		return B;
	};
	Bush(TEXT("Bramble"), TEXT("Bramble (blackberry)"), EF::Cane, EH::Deciduous, W | A, 4, 18, 0.4f, 1, 0.5f, 0.6f, 150).L(EL::Serrated, 7, GDark).Fr(EFr::Cluster, CBlack, 1.6f).Fl(PWhite).Ab(2.f);
	Bush(TEXT("Raspberry"), TEXT("Raspberry"), EF::Cane, EH::Deciduous, W | A | S, -2, 15, 0.45f, 1, 0.5f, 0.4f, 160).L(EL::Serrated, 8, GMid).Fr(EFr::Cluster, CRed, 1.6f).Fl(PWhite).Ab(1.2f);
	Bush(TEXT("Bilberry"), TEXT("Bilberry"), EF::Dwarf, EH::Deciduous, W | S, -6, 12, 0.45f, 1, 0.45f, 0.75f, 40).L(EL::Oval, 2.5f, GFresh).Fr(EFr::Cluster, CBlue, 0.8f).Fl(PPink).Ab(2.f);
	Bush(TEXT("Lingonberry"), TEXT("Lingonberry"), EF::Dwarf, EH::Evergreen, W | S | A, -10, 8, 0.35f, 1, 0.35f, 0.6f, 25).L(EL::Oval, 1.8f, GGlossy).Fr(EFr::Cluster, CRed, 0.8f).Fl(PPink).Ab(1.6f);
	Bush(TEXT("Crowberry"), TEXT("Crowberry"), EF::Dwarf, EH::Needles, W | S | A, -12, 6, 0.4f, 1, 0.5f, 0.2f, 20).L(EL::Needle, 0.6f, NDark).Fr(EFr::Cluster, CBlack, 0.6f).Ab(1.4f);
	Bush(TEXT("Bearberry"), TEXT("Bearberry"), EF::Dwarf, EH::Evergreen, W | S | A, -12, 8, 0.2f, 0.9f, 0.25f, 0.2f, 15).L(EL::Obovate, 2.f, GGlossy).Fr(EFr::Cluster, CRed, 0.9f).Fl(PWhite);
	Bush(TEXT("Cranberry"), TEXT("Cranberry"), EF::Dwarf, EH::Evergreen, W | S | A, -8, 10, 0.55f, 1, 1.f, 0.2f, 15).L(EL::Oval, 1.f, GDark).Fr(EFr::Cluster, CRed, 1.1f).Fl(PPink);
	Bush(TEXT("Elder"), TEXT("Elder"), EF::TallShrub, EH::Deciduous, W | S, 4, 16, 0.45f, 1, 0.55f, 0.5f, 450).L(EL::Pinnate, 22, GMid).Fr(EFr::Cluster, CBlack, 0.7f).Fl(PCream).Ab(1.4f);
	Bush(TEXT("RedElder"), TEXT("Red-berried elder"), EF::TallShrub, EH::Deciduous, W | A | S, -2, 12, 0.5f, 1, 0.5f, 0.5f, 350).L(EL::Pinnate, 18, GFresh).Fr(EFr::Cluster, CRed, 0.6f).Fl(PCream);
	Bush(TEXT("Juniper"), TEXT("Common juniper"), EF::NeedleShrub, EH::Needles, W | A | S, -10, 14, 0.2f, 1, 0.3f, 0.2f, 180).L(EL::Needle, 1.4f, NBlue).Fr(EFr::Cluster, CBlue, 0.8f).Ab(1.2f);
	Bush(TEXT("Holly"), TEXT("Holly"), EF::TallShrub, EH::Evergreen, W, 7, 15, 0.55f, 1, 0.45f, 0.95f, 400).L(EL::Spiny, 7, GGlossy).Fr(EFr::Cluster, CRed, 0.9f).Ab(1.5f);
	Bush(TEXT("Gooseberry"), TEXT("Gooseberry"), EF::Shrub, EH::Deciduous, W | S, 2, 14, 0.45f, 1, 0.5f, 0.5f, 110).L(EL::Palmate, 4, GMid).Fr(EFr::Round, CGreen, 1.8f);
	Bush(TEXT("Redcurrant"), TEXT("Redcurrant"), EF::Shrub, EH::Deciduous, W | S, 0, 14, 0.5f, 1, 0.6f, 0.5f, 130).L(EL::Palmate, 6, GFresh).Fr(EFr::Cluster, CRed, 0.8f);
	Bush(TEXT("Blackcurrant"), TEXT("Blackcurrant"), EF::Shrub, EH::Deciduous, W | S, -2, 13, 0.5f, 1, 0.65f, 0.5f, 140).L(EL::Palmate, 7, GMid).Fr(EFr::Cluster, CBlack, 0.9f);
	Bush(TEXT("Blackthorn"), TEXT("Blackthorn (sloe)"), EF::Shrub, EH::Deciduous, W, 5, 16, 0.35f, 1, 0.5f, 0.3f, 300).L(EL::Oval, 3.5f, GDark).Fr(EFr::Round, CBlue, 1.3f).Fl(PWhite).Ab(1.5f);
	Bush(TEXT("DogRose"), TEXT("Dog rose"), EF::Cane, EH::Deciduous, W | S, 4, 17, 0.35f, 1, 0.45f, 0.35f, 200).L(EL::Pinnate, 8, GMid).Fr(EFr::Pear, CRed, 1.8f).Fl(PPink).Ab(1.2f);
	Bush(TEXT("GuelderRose"), TEXT("Guelder rose"), EF::TallShrub, EH::Deciduous, W | S, 2, 14, 0.5f, 1, 0.75f, 0.5f, 350).L(EL::Palmate, 9, GMid).Fr(EFr::Cluster, CRed, 0.9f).Fl(PWhite);
	Bush(TEXT("Spindle"), TEXT("Spindle"), EF::TallShrub, EH::Deciduous, W | S, 6, 15, 0.45f, 1, 0.5f, 0.55f, 350).L(EL::Lanceolate, 7, GMid).Fr(EFr::Cluster, CPink, 1.2f);
	Bush(TEXT("Barberry"), TEXT("Barberry"), EF::Shrub, EH::Deciduous, W | S, 4, 16, 0.3f, 0.9f, 0.4f, 0.4f, 200).L(EL::Obovate, 3.5f, GMid).Fr(EFr::Cluster, CRed, 0.9f).Fl(PYellow);
	Bush(TEXT("SeaBuckthorn"), TEXT("Sea buckthorn"), EF::Shrub, EH::Deciduous, W | S, 0, 14, 0.2f, 0.9f, 0.3f, 0.1f, 250).L(EL::Lanceolate, 6, GSilver).Fr(EFr::Cluster, COrange, 0.8f).Coast();
	Bush(TEXT("Hazel"), TEXT("Hazel"), EF::TallShrub, EH::Deciduous, W | S, 3, 15, 0.45f, 1, 0.5f, 0.7f, 550).L(EL::Round, 9, GMid).Fr(EFr::Nut, CBrown, 1.8f).Ab(2.f);
	Bush(TEXT("Box"), TEXT("Box"), EF::Shrub, EH::Evergreen, W, 8, 18, 0.35f, 0.9f, 0.35f, 0.9f, 250).L(EL::Oval, 2.f, GGlossy);
	Bush(TEXT("Privet"), TEXT("Wild privet"), EF::Shrub, EH::Evergreen, W, 7, 18, 0.35f, 1, 0.45f, 0.5f, 250).L(EL::Lanceolate, 5, GDark).Fr(EFr::Cluster, CBlack, 0.7f).Fl(PWhite);
	Bush(TEXT("CherryLaurel"), TEXT("Cherry laurel"), EF::TallShrub, EH::Evergreen, W, 9, 18, 0.5f, 1, 0.5f, 0.85f, 400).L(EL::Oval, 14, GGlossy).Fr(EFr::Cluster, CBlack, 1.f).Fl(PWhite);
	Bush(TEXT("Rhododendron"), TEXT("Rhododendron"), EF::Shrub, EH::Evergreen, W | S, 7, 16, 0.65f, 1, 0.55f, 0.75f, 300).L(EL::Lanceolate, 14, GDark).Fl(PPurple).Ab(1.2f);
	Bush(TEXT("Heather"), TEXT("Heather"), EF::Dwarf, EH::Needles, W, -4, 13, 0.4f, 1, 0.4f, 0.1f, 45).L(EL::Needle, 0.5f, NMid).Fl(PMagenta).Ab(2.f);
	Bush(TEXT("Gorse"), TEXT("Gorse"), EF::Shrub, EH::Needles, W, 7, 15, 0.4f, 1, 0.3f, 0.1f, 180).L(EL::Needle, 2.f, NDark).Fl(PYellow).Ab(1.4f);
	Bush(TEXT("Broom"), TEXT("Broom"), EF::Shrub, EH::Evergreen, W, 7, 16, 0.35f, 1, 0.3f, 0.1f, 200).L(EL::Lanceolate, 1.5f, GBright).Fl(PYellow);
	Bush(TEXT("Lavender"), TEXT("Lavender"), EF::Dwarf, EH::Evergreen, W, 12, 20, 0.15f, 0.65f, 0.25f, 0.1f, 60).L(EL::Lanceolate, 4, GSilver).Fl(PPurple).Ab(1.2f);
	Bush(TEXT("Rosemary"), TEXT("Rosemary"), EF::Shrub, EH::Needles, W, 13, 21, 0.15f, 0.65f, 0.25f, 0.15f, 120).L(EL::Needle, 2.5f, NBlue).Fl(PBlue).Ab(1.2f);
	Bush(TEXT("Myrtle"), TEXT("Myrtle"), EF::Shrub, EH::Evergreen, W, 14, 21, 0.25f, 0.8f, 0.4f, 0.4f, 250).L(EL::Lanceolate, 3.5f, GGlossy).Fr(EFr::Cluster, CBlack, 1.f).Fl(PWhite);
	Bush(TEXT("Mastic"), TEXT("Mastic"), EF::Shrub, EH::Evergreen, W | Af, 15, 22, 0.15f, 0.7f, 0.3f, 0.35f, 220).L(EL::Pinnate, 6, GDark).Fr(EFr::Cluster, CRed, 0.5f).Ab(1.5f);
	Bush(TEXT("KermesOak"), TEXT("Kermes oak"), EF::Shrub, EH::Evergreen, W, 13, 20, 0.15f, 0.7f, 0.25f, 0.3f, 180).L(EL::Spiny, 3, GDark).Fr(EFr::Nut, CBrown, 2.f).Ab(1.3f);
	Bush(TEXT("RockRose"), TEXT("Rock rose"), EF::Shrub, EH::Evergreen, W, 13, 21, 0.12f, 0.65f, 0.2f, 0.1f, 90).L(EL::Lanceolate, 5, GGrey).Fl(PPink).Ab(1.3f);
	Bush(TEXT("Oleander"), TEXT("Oleander"), EF::Shrub, EH::Evergreen, W | S, 15, 24, 0.1f, 0.7f, 0.8f, 0.2f, 300).L(EL::Lanceolate, 14, GDark).Fl(PPink);
	Bush(TEXT("Tamarisk"), TEXT("Tamarisk"), EF::Shrub, EH::Needles, W | S | Af, 12, 26, 0.05f, 0.6f, 0.8f, 0.1f, 350).L(EL::Scale, 3.f, GGrey).Fl(PPink);
	Bush(TEXT("Coffee"), TEXT("Coffee"), EF::Shrub, EH::Evergreen, Af | S | A, 18, 26, 0.6f, 1, 0.5f, 0.85f, 300).L(EL::Oval, 12, GGlossy).Fr(EFr::Cluster, CRed, 1.2f).Fl(PWhite).Ab(1.2f);
	Bush(TEXT("Hibiscus"), TEXT("Sea hibiscus"), EF::Shrub, EH::Evergreen, S | O | A | Af, 20, 30, 0.45f, 1, 0.6f, 0.3f, 300).L(EL::Round, 14, GMid).Fl(PRed).Coast();
	Bush(TEXT("Lantana"), TEXT("Lantana"), EF::Shrub, EH::Evergreen, A, 18, 30, 0.3f, 1, 0.45f, 0.2f, 150).L(EL::Serrated, 6, GMid).Fr(EFr::Cluster, CBlack, 0.6f).Fl(POrange).Ab(1.4f);
	Bush(TEXT("Bougainvillea"), TEXT("Bougainvillea"), EF::Cane, EH::Evergreen, A, 19, 30, 0.3f, 0.9f, 0.4f, 0.2f, 250).L(EL::Oval, 7, GMid).Fl(PMagenta);
	Bush(TEXT("Cocoplum"), TEXT("Cocoplum"), EF::Shrub, EH::Evergreen, A | Af, 22, 30, 0.4f, 1, 0.5f, 0.3f, 250).L(EL::Round, 6, GGlossy).Fr(EFr::Round, CPurple, 2.5f).Coast();
	Bush(TEXT("Acerola"), TEXT("Barbados cherry"), EF::Shrub, EH::Evergreen, A, 21, 30, 0.35f, 1, 0.45f, 0.4f, 280).L(EL::Oval, 6, GGlossy).Fr(EFr::Round, CRed, 1.8f).Fl(PPink);
	Bush(TEXT("Creosote"), TEXT("Creosote bush"), EF::Shrub, EH::Evergreen, A, 14, 25, 0.0f, 0.3f, 0.2f, 0.05f, 180).L(EL::Oval, 1.f, GOlive).Fl(PYellow).Ab(2.f);
	Bush(TEXT("Sagebrush"), TEXT("Sagebrush"), EF::Shrub, EH::Evergreen, A, 4, 15, 0.08f, 0.45f, 0.25f, 0.05f, 110).L(EL::Lanceolate, 3, GSilver).Ab(2.f);
	Bush(TEXT("Saltbush"), TEXT("Saltbush"), EF::Shrub, EH::Evergreen, O | Af | A, 14, 26, 0.0f, 0.35f, 0.2f, 0.05f, 120).L(EL::Oval, 3, GSilver).Ab(1.5f);
	Bush(TEXT("DwarfBirch"), TEXT("Dwarf birch"), EF::Dwarf, EH::Deciduous, W | S | A, -14, 4, 0.4f, 1, 0.7f, 0.1f, 60).L(EL::Round, 1.5f, GMid).Ab(1.6f);
	Bush(TEXT("ArcticWillow"), TEXT("Dwarf willow"), EF::Dwarf, EH::Deciduous, W | S | A, -16, 3, 0.35f, 1, 0.6f, 0.05f, 20).L(EL::Oval, 1.5f, GFresh).Ab(1.4f);
	Bush(TEXT("Snowberry"), TEXT("Snowberry"), EF::Shrub, EH::Deciduous, A, 3, 14, 0.4f, 1, 0.45f, 0.6f, 150).L(EL::Round, 4, GBlue).Fr(EFr::Cluster, CWhiteBerry, 1.2f);
	Bush(TEXT("Serviceberry"), TEXT("Saskatoon"), EF::TallShrub, EH::Deciduous, A, -2, 14, 0.35f, 1, 0.45f, 0.4f, 400).L(EL::Round, 4, GMid).Fr(EFr::Cluster, CPurple, 1.f).Fl(PWhite);
	Bush(TEXT("Huckleberry"), TEXT("Huckleberry"), EF::Shrub, EH::Deciduous, A, 2, 12, 0.5f, 1, 0.45f, 0.7f, 120).L(EL::Oval, 3.5f, GMid).Fr(EFr::Cluster, CBlue, 0.9f).Ab(1.4f);
	Bush(TEXT("Salmonberry"), TEXT("Salmonberry"), EF::Cane, EH::Deciduous, A, 5, 12, 0.75f, 1, 0.7f, 0.6f, 200).L(EL::Serrated, 8, GFresh).Fr(EFr::Cluster, COrange, 1.8f).Fl(PMagenta);
	Bush(TEXT("RedDogwood"), TEXT("Common dogwood"), EF::Shrub, EH::Deciduous, W | S, 5, 15, 0.45f, 1, 0.55f, 0.45f, 300).L(EL::Oval, 7, GMid).Fr(EFr::Cluster, CBlack, 0.7f).Fl(PWhite);
	Bush(TEXT("TeaBush"), TEXT("Tea"), EF::Shrub, EH::Evergreen, S, 14, 24, 0.65f, 1, 0.5f, 0.6f, 200).L(EL::Serrated, 8, GGlossy).Fl(PWhite);
	Bush(TEXT("Manuka"), TEXT("Manuka"), EF::Shrub, EH::Needles, O, 9, 20, 0.45f, 1, 0.5f, 0.15f, 300).L(EL::Needle, 1.f, NMid).Fl(PWhite).Ab(1.4f);
	Bush(TEXT("Protea"), TEXT("King protea"), EF::Shrub, EH::Evergreen, Af, 12, 20, 0.2f, 0.75f, 0.3f, 0.1f, 120).L(EL::Oval, 9, GGrey).Fl(PPink).Ab(1.2f);

	// =====================================================================================================
	// Ferns, flowers, grasses, mosses and fallen leaves
	// =====================================================================================================
	auto Ground = [&](const TCHAR* Key, const TCHAR* Name, EPlantForm Form, EPlantHabit Habit, int32 Realms, float Tmin, float Tmax, float Wmin, float Wmax,
		float Soil, float Shade) -> FPlantSpecies&
	{
		FPlantSpecies& G = Add(Key, Name).F(Form, Habit).Lay(ELy::Ground).In(Realms, 0).Clim(Tmin, Tmax, Wmin, Wmax, Soil, Shade);
		G.HalfYears = 1.f;
		G.LifeYears = 20.f;
		G.FruitYears = 1.f;
		return G;
	};
	Ground(TEXT("Bracken"), TEXT("Bracken"), EF::Fern, EH::Deciduous, ER::All, 2, 24, 0.45f, 1, 0.4f, 0.4f).L(EL::Pinnate, 90, GFresh).Small(110, 9, 3, 30, 0.5f);
	Ground(TEXT("MaleFern"), TEXT("Male fern"), EF::Fern, EH::Deciduous, W | S | A, 2, 16, 0.5f, 1, 0.55f, 0.85f).L(EL::Pinnate, 70, GMid).Small(80, 4, 3, 20, 0.6f);
	Ground(TEXT("LadyFern"), TEXT("Lady fern"), EF::Fern, EH::Deciduous, W | S | A, 0, 16, 0.55f, 1, 0.7f, 0.85f).L(EL::Pinnate, 60, GFresh).Small(70, 4, 3, 15, 0.5f);
	Ground(TEXT("HartsTongue"), TEXT("Hart's-tongue fern"), EF::Fern, EH::Evergreen, W, 6, 16, 0.6f, 1, 0.6f, 0.9f).L(EL::Strap, 35, GGlossy).Small(35, 2.5f, 0, 12, 0.4f);
	Ground(TEXT("RoyalFern"), TEXT("Royal fern"), EF::Fern, EH::Deciduous, ER::All, 4, 22, 0.6f, 1, 0.95f, 0.5f).L(EL::Pinnate, 100, GMid).Small(120, 2, 3, 15, 0.4f);
	Ground(TEXT("SwordFern"), TEXT("Sword fern"), EF::Fern, EH::Evergreen, A | O, 5, 20, 0.65f, 1, 0.55f, 0.9f).L(EL::Pinnate, 80, GDark).Small(90, 4, 0, 18, 0.55f);
	Ground(TEXT("Bluebell"), TEXT("Bluebells"), EF::Herb, EH::Deciduous, W, 7, 13, 0.55f, 1, 0.5f, 0.85f).L(EL::Strap, 30, GDark).Fl(PBlue).Small(35, 30, 1, 25, 0.45f);
	Ground(TEXT("WildGarlic"), TEXT("Wild garlic"), EF::Herb, EH::Deciduous, W | S, 5, 14, 0.6f, 1, 0.7f, 0.85f).L(EL::Oval, 22, GBright).Fl(PWhite).Small(35, 30, 1, 18, 0.35f);
	Ground(TEXT("WoodAnemone"), TEXT("Wood anemone"), EF::Herb, EH::Deciduous, W | S, 2, 13, 0.5f, 1, 0.5f, 0.8f).L(EL::Palmate, 5, GMid).Fl(PWhite).Small(18, 30, 1, 15, 0.45f);
	Ground(TEXT("Primrose"), TEXT("Primroses"), EF::Herb, EH::Evergreen, W, 6, 15, 0.55f, 1, 0.55f, 0.6f).L(EL::Obovate, 12, GFresh).Fl(PCream).Small(15, 6, 1, 10, 0.4f);
	Ground(TEXT("WoodSorrel"), TEXT("Wood sorrel"), EF::Herb, EH::Evergreen, W | S | A, 0, 15, 0.55f, 1, 0.55f, 0.95f).L(EL::Round, 2, GFresh).Fl(PWhite).Small(10, 25, 0, 10, 0.5f);
	Ground(TEXT("Foxglove"), TEXT("Foxgloves"), EF::Herb, EH::Deciduous, W, 6, 15, 0.5f, 1, 0.45f, 0.4f).L(EL::Oval, 20, GGrey).Fl(PMagenta).Small(120, 2.5f, 2, 20, 0.35f);
	Ground(TEXT("Nettle"), TEXT("Stinging nettles"), EF::Herb, EH::Deciduous, W | S | A, 2, 18, 0.5f, 1, 0.65f, 0.4f).L(EL::Serrated, 8, GDark).Small(90, 12, 3, 12, 0.35f);
	Ground(TEXT("CowParsley"), TEXT("Cow parsley"), EF::Herb, EH::Deciduous, W | S, 4, 15, 0.45f, 1, 0.5f, 0.3f).L(EL::Pinnate, 25, GFresh).Fl(PWhite).Small(100, 8, 2, 18, 0.4f);
	Ground(TEXT("RedCampion"), TEXT("Red campion"), EF::Herb, EH::Deciduous, W, 4, 15, 0.5f, 1, 0.5f, 0.45f).L(EL::Oval, 8, GMid).Fl(PMagenta).Small(60, 5, 2, 12, 0.35f);
	Ground(TEXT("LilyOfTheValley"), TEXT("Lily of the valley"), EF::Herb, EH::Deciduous, W | S, 0, 13, 0.45f, 1, 0.45f, 0.8f).L(EL::Oval, 15, GDark).Fl(PWhite).Small(20, 15, 1, 12, 0.3f);
	Ground(TEXT("Moss"), TEXT("Moss"), EF::Moss, EH::Evergreen, ER::All, -12, 28, 0.5f, 1, 0.6f, 0.95f).L(EL::Round, 1, GBright).Small(10, 18, 0, 10, 0.55f).Ab(1.5f);
	Ground(TEXT("Ivy"), TEXT("Ivy"), EF::Ivy, EH::Evergreen, W | S, 6, 18, 0.5f, 1, 0.5f, 0.95f).L(EL::Palmate, 6, GDark).Small(12, 10, 0, 20, 0.5f);
	Ground(TEXT("Reeds"), TEXT("Common reed"), EF::Grassy, EH::Deciduous, ER::All, -2, 28, 0.2f, 1, 1.f, 0.05f).L(EL::Strap, 40, GMid).Fl(PPurple).Small(250, 40, 3, 0, 0.5f);
	Ground(TEXT("Bulrush"), TEXT("Reedmace"), EF::Grassy, EH::Deciduous, W | A | S, 2, 26, 0.3f, 1, 1.f, 0.05f).L(EL::Strap, 90, GMid).Fr(EFr::Long, CBrown, 15.f).Small(200, 20, 3, 0, 0.5f);
	Ground(TEXT("Sedge"), TEXT("Sedges"), EF::Grassy, EH::Evergreen, ER::All, -10, 26, 0.45f, 1, 0.85f, 0.6f).L(EL::Strap, 50, GDark).Small(60, 15, 0, 15, 0.5f);
	Ground(TEXT("YellowIris"), TEXT("Yellow flag"), EF::Grassy, EH::Deciduous, W | S, 4, 18, 0.45f, 1, 1.f, 0.2f).L(EL::Strap, 70, GBlue).Fl(PYellow).Small(90, 10, 2, 8, 0.4f);
	Ground(TEXT("MarshMarigold"), TEXT("Marsh marigold"), EF::Herb, EH::Deciduous, W | S | A, -6, 14, 0.5f, 1, 1.f, 0.3f).L(EL::Round, 9, GGlossy).Fl(PYellow).Small(30, 10, 1, 8, 0.4f);
	Ground(TEXT("WaterLily"), TEXT("Water lilies"), EF::WaterLily, EH::Deciduous, ER::All, 2, 30, 0.3f, 1, 1.f, 0.f).L(EL::Round, 25, GMid).Fl(PWhite).Small(5, 20, 2, 12, 0.5f);
	Ground(TEXT("CottonGrass"), TEXT("Cotton grass"), EF::Grassy, EH::Deciduous, W | S | A, -14, 8, 0.45f, 1, 0.95f, 0.05f).L(EL::Strap, 30, GMid).Fl(PWhite).Small(40, 25, 2, 12, 0.5f).Ab(1.5f);
	Ground(TEXT("Lichen"), TEXT("Reindeer lichen"), EF::Moss, EH::Evergreen, W | S | A, -16, 4, 0.2f, 1, 0.3f, 0.3f).L(EL::Round, 1, GSilver).Small(8, 25, 0, 14, 0.6f).Ab(1.5f);
	Ground(TEXT("ArcticPoppy"), TEXT("Arctic poppies"), EF::Herb, EH::Deciduous, W | S | A, -16, 2, 0.2f, 1, 0.4f, 0.05f).L(EL::Palmate, 4, GGrey).Fl(PYellow).Small(15, 5, 2, 8, 0.3f);
	Ground(TEXT("Gentian"), TEXT("Gentians"), EF::Herb, EH::Evergreen, W | S, -6, 6, 0.4f, 1, 0.45f, 0.1f).L(EL::Oval, 3, GDark).Fl(PBlue).Small(10, 6, 2, 8, 0.3f);
	Ground(TEXT("Asphodel"), TEXT("Asphodels"), EF::Herb, EH::Deciduous, W, 12, 20, 0.15f, 0.7f, 0.3f, 0.1f).L(EL::Strap, 35, GBlue).Fl(PWhite).Small(90, 6, 1, 20, 0.4f);
	Ground(TEXT("Acanthus"), TEXT("Bear's breeches"), EF::BigLeaf, EH::Deciduous, W, 12, 20, 0.2f, 0.8f, 0.45f, 0.6f).L(EL::Lobed, 45, GGlossy).Fl(PPurple).Small(100, 3, 2, 12, 0.3f);
	Ground(TEXT("Thyme"), TEXT("Wild thyme"), EF::Herb, EH::Evergreen, W, 9, 20, 0.12f, 0.7f, 0.25f, 0.05f).L(EL::Oval, 0.8f, GGrey).Fl(PMagenta).Small(8, 12, 2, 10, 0.4f);
	Ground(TEXT("Agave"), TEXT("Agave"), EF::Rosette, EH::Evergreen, A, 14, 28, 0.0f, 0.4f, 0.2f, 0.05f).L(EL::Strap, 120, GBlue).Small(140, 1.f, 0, 25, 0.4f);
	Ground(TEXT("Aloe"), TEXT("Aloe"), EF::Rosette, EH::Evergreen, Af | W, 16, 28, 0.0f, 0.45f, 0.2f, 0.1f).L(EL::Strap, 50, GOlive).Fl(POrange).Small(70, 2.f, 0, 20, 0.4f);
	Ground(TEXT("Heliconia"), TEXT("Heliconia"), EF::BigLeaf, EH::Evergreen, A | O, 21, 30, 0.7f, 1, 0.6f, 0.6f).L(EL::Oval, 120, GGlossy).Fl(PRed).Small(250, 2.5f, 0, 18, 0.45f);
	Ground(TEXT("WildGinger"), TEXT("Wild ginger"), EF::BigLeaf, EH::Evergreen, S | O | Af, 21, 30, 0.7f, 1, 0.6f, 0.75f).L(EL::Lanceolate, 50, GMid).Fl(PRed).Small(180, 3, 0, 15, 0.45f);
	Ground(TEXT("Philodendron"), TEXT("Arum lilies"), EF::BigLeaf, EH::Evergreen, A | S | Af, 22, 30, 0.75f, 1, 0.6f, 0.95f).L(EL::Deltoid, 60, GGlossy).Small(120, 3.5f, 0, 14, 0.5f);
	Ground(TEXT("Bromeliad"), TEXT("Bromeliads"), EF::Rosette, EH::Evergreen, A, 20, 30, 0.6f, 1, 0.5f, 0.7f).L(EL::Strap, 40, GRed).Fl(PRed).Small(45, 5, 0, 12, 0.4f);
	Ground(TEXT("LeafLitter"), TEXT("Fallen leaves"), EF::Litter, EH::Deciduous, ER::All, -6, 30, 0.3f, 1, 0.5f, 1.f).L(EL::Oval, 8, FLinearColor(0.20f, 0.075f, 0.025f)).Small(3, 28, 0, 8, 0.6f);
	Ground(TEXT("NeedleLitter"), TEXT("Fallen needles"), EF::Litter, EH::Needles, ER::All, -14, 24, 0.2f, 1, 0.5f, 1.f).L(EL::Needle, 4, FLinearColor(0.17f, 0.085f, 0.035f)).Small(2, 28, 0, 8, 0.6f);
	Ground(TEXT("TropicalLitter"), TEXT("Fallen rainforest leaves"), EF::Litter, EH::Evergreen, ER::All, 20, 32, 0.55f, 1, 0.5f, 1.f).L(EL::Oval, 20, FLinearColor(0.16f, 0.09f, 0.035f)).Small(4, 22, 0, 8, 0.6f);
	return T;
}

const TMap<FString, int32>& KeyMap()
{
	static const TMap<FString, int32> Map = []()
	{
		TMap<FString, int32> M;
		const TArray<FPlantSpecies>& All = ProcPlantSpecies::All();
		for (int32 i = 0; i < All.Num(); ++i)
		{
			M.Add(All[i].Key, i);
		}
		return M;
	}();
	return Map;
}

float SoftBand(float V, float Lo, float Hi, float Soft)
{
	return FMath::SmoothStep(Lo - Soft, Lo + Soft, V) * (1.f - FMath::SmoothStep(Hi - Soft, Hi + Soft, V));
}
} // namespace

const TArray<FPlantSpecies>& ProcPlantSpecies::All()
{
	static const TArray<FPlantSpecies> Table = MakeTable();
	return Table;
}

const FPlantSpecies* ProcPlantSpecies::Find(const FString& Key)
{
	const int32* I = KeyMap().Find(Key);
	return I ? &All()[*I] : nullptr;
}

int32 ProcPlantSpecies::IndexOf(const FString& Key)
{
	const int32* I = KeyMap().Find(Key);
	return I ? *I : INDEX_NONE;
}

float ProcPlantSpecies::HeightAt(const FPlantSpecies& S, float AgeYears)
{
	// A Chapman-Richards curve: (1 - e^(-t / T))^1.5 is a half at t = T, 0.93 at 3T.
	const float T = FMath::Max(S.HalfYears, 0.1f);
	return S.HeightM * FMath::Pow(1.f - FMath::Exp(-FMath::Max(AgeYears, 0.f) / T), 1.5f);
}

float ProcPlantSpecies::AgeAtHeight(const FPlantSpecies& S, float HeightM)
{
	const float F = FMath::Clamp(HeightM / FMath::Max(S.HeightM, 0.1f), 0.f, 0.999f);
	return -FMath::Max(S.HalfYears, 0.1f) * FMath::Loge(1.f - FMath::Pow(F, 1.f / 1.5f));
}

void ProcPlantSpecies::RealmsAt(const FProcWorldGenerator& Gen, double Xcm, double Ycm, float Out[EPlantRealm::Count])
{
	// Which regions are there at all: the north has Europe's, America's and Asia's floras, the tropics America's, Africa's,
	// Asia's and the Pacific's, the south America's, Africa's and Australasia's (blended over five degrees). Europe's
	// stops short of the tropics' warmth, and Africa's short of the far south's cold: they have no trees for them.
	const float Lat = float(Gen.GetLatitudeDeg(Xcm));
	const float North = FMath::SmoothStep(20.f, 26.f, Lat);
	const float South = FMath::SmoothStep(20.f, 26.f, -Lat);
	const float Tropic = 1.f - North - South;
	const float Allowed[EPlantRealm::Count] = { North * FMath::SmoothStep(27.f, 33.f, Lat), North + Tropic + South, North + Tropic, (Tropic + South) * (1.f - FMath::SmoothStep(36.f, 46.f, -Lat)), Tropic + South };
	// Each region's flora over a great stretch of the world (a slow noise, some 2000 km across), the start's in Europe's.
	const FProcNoise& N = Gen.GetNoise();
	const double S = 1.0 / 200000000.0;
	float W[EPlantRealm::Count];
	float Sum = 0.f;
	const double StartKm = FMath::Sqrt(Xcm * Xcm + Ycm * Ycm) * 1e-5;
	for (int32 r = 0; r < EPlantRealm::Count; ++r)
	{
		const float V = N.Fbm2(Xcm * S + 31.7 * r + 5.1, Ycm * S * 0.5 - 17.3 * r + 2.2, 2);
		W[r] = Allowed[r] * FMath::Exp(V * 6.f);
		if (r == 0)
		{
			W[r] *= 1.f + 30.f * float(FMath::Exp(-StartKm * StartKm / (1800.0 * 1800.0)));
		}
		Sum += W[r];
	}
	for (int32 r = 0; r < EPlantRealm::Count; ++r)
	{
		Out[r] = Sum > 0.f ? W[r] / Sum : (r == 0 ? 1.f : 0.f);
	}
}

FPlantClimate ProcPlantSpecies::ClimateAt(const FProcWorldGenerator& Gen, const FProcWorldSample& Smp)
{
	FPlantClimate C;
	C.HeightM = float(Smp.HeightCm * 0.01);
	C.TempC = Gen.MeanTempC(Smp.Xcm, FMath::Max(C.HeightM, 0.f));
	C.Wet = FMath::Clamp(1.f - Smp.Dryness, 0.f, 1.f);
	// The ground: wetter in a wet climate, wettest by rivers and lakes and in the low flats by the sea; dry on sand.
	C.Soil = FMath::Clamp(0.2f + 0.45f * C.Wet + 2.f * Smp.WaterBed + 0.5f * Smp.Lake - 0.35f * Smp.Sand, 0.f, 1.f);
	C.bCoast = Smp.Weight(EProcBiome::Beach) > 0.15f || (C.HeightM < 6.f && Smp.Landness < 0.08f);
	C.bSouth = Gen.GetLatitudeDeg(Smp.Xcm) < 0.0;
	RealmsAt(Gen, Smp.Xcm, Smp.Ycm, C.Realm);
	return C;
}

FPlantClimate ProcPlantSpecies::RoughClimateAt(const FProcWorldGenerator& Gen, double Xcm, double Ycm, float HeightM, float Dryness)
{
	FPlantClimate C;
	C.HeightM = HeightM;
	C.TempC = Gen.MeanTempC(Xcm, FMath::Max(HeightM, 0.f));
	C.Wet = FMath::Clamp(1.f - Dryness, 0.f, 1.f);
	C.Soil = 0.2f + 0.45f * C.Wet;
	C.bSouth = Gen.GetLatitudeDeg(Xcm) < 0.0;
	RealmsAt(Gen, Xcm, Ycm, C.Realm);
	return C;
}

float ProcPlantSpecies::Fit(const FPlantSpecies& S, const FPlantClimate& C)
{
	if ((S.Hemi > 0 && C.bSouth) || (S.Hemi < 0 && !C.bSouth) || (S.bCoast && !C.bCoast))
	{
		return 0.f;
	}
	float Realm = 0.f;
	for (int32 r = 0; r < EPlantRealm::Count; ++r)
	{
		Realm += (S.Realms & (1 << r)) ? C.Realm[r] : 0.f;
	}
	if (Realm <= 0.01f)
	{
		return 0.f;
	}
	// Temperature and rain, best in the middle of the range and falling off at its edges; the ground it likes.
	const float Temp = SoftBand(C.TempC, S.MinTempC, S.MaxTempC, 1.f);
	const float Wet = SoftBand(C.Wet, S.MinWet, S.MaxWet, 0.06f);
	const float Mid = (S.MinTempC + S.MaxTempC) * 0.5f, Half = FMath::Max((S.MaxTempC - S.MinTempC) * 0.5f, 1.f);
	const float Centre = 1.f - 0.45f * FMath::Square(FMath::Clamp((C.TempC - Mid) / Half, -1.f, 1.f));
	const float Width = 0.2f + 0.7f * (1.f - FMath::Abs(S.Soil - 0.5f) * 2.f);
	const float SoilFit = FMath::Exp(-FMath::Square((C.Soil - S.Soil) / Width));
	return Temp * Wet * Centre * FMath::Clamp(SoilFit, 0.f, 1.f) * FMath::Min(Realm * 1.5f, 1.f);
}

EPlantZone ProcPlantSpecies::ZoneOf(const FPlantClimate& C)
{
	if (C.TempC < -10.f)
	{
		return EPlantZone::IceAndRock;
	}
	if (C.TempC < -4.f)
	{
		return EPlantZone::Tundra;
	}
	if (C.Wet < 0.18f && C.TempC > 8.f)
	{
		return EPlantZone::Desert;
	}
	if (C.TempC < 3.5f)
	{
		return C.HeightM > 1500.f ? EPlantZone::Alpine : EPlantZone::Boreal;
	}
	if (C.TempC < 7.f)
	{
		return EPlantZone::ColdMixed;
	}
	if (C.TempC < 13.f)
	{
		return C.Wet > 0.8f ? EPlantZone::TemperateRain : EPlantZone::Temperate;
	}
	if (C.TempC < 22.f)
	{
		if (C.Wet < 0.55f)
		{
			return EPlantZone::Mediterranean;
		}
		return C.Wet > 0.8f && C.TempC < 15.f ? EPlantZone::TemperateRain : (C.TempC < 15.f ? EPlantZone::Temperate : EPlantZone::Subtropical);
	}
	return C.Wet < 0.5f ? EPlantZone::Savanna : EPlantZone::TropicalRain;
}

const TCHAR* ProcPlantSpecies::ZoneName(EPlantZone Z)
{
	switch (Z)
	{
	case EPlantZone::IceAndRock: return TEXT("Ice and bare rock");
	case EPlantZone::Tundra: return TEXT("Tundra");
	case EPlantZone::Boreal: return TEXT("Northern pine and spruce forest");
	case EPlantZone::ColdMixed: return TEXT("Cold mixed forest");
	case EPlantZone::Temperate: return TEXT("Broad-leaved woods");
	case EPlantZone::TemperateRain: return TEXT("Temperate rainforest");
	case EPlantZone::Mediterranean: return TEXT("Dry evergreen woods and scrub");
	case EPlantZone::Subtropical: return TEXT("Warm evergreen forest");
	case EPlantZone::Savanna: return TEXT("Dry tropical woods and savanna");
	case EPlantZone::TropicalRain: return TEXT("Tropical rainforest");
	case EPlantZone::Desert: return TEXT("Desert");
	case EPlantZone::Alpine: return TEXT("Mountain forest and alpine meadows");
	default: return TEXT("");
	}
}

FColor ProcPlantSpecies::ZoneColor(EPlantZone Z)
{
	switch (Z)
	{
	case EPlantZone::IceAndRock: return FColor(232, 236, 240);
	case EPlantZone::Tundra: return FColor(170, 176, 150);
	case EPlantZone::Boreal: return FColor(36, 82, 70);
	case EPlantZone::ColdMixed: return FColor(64, 110, 76);
	case EPlantZone::Temperate: return FColor(96, 150, 58);
	case EPlantZone::TemperateRain: return FColor(40, 120, 96);
	case EPlantZone::Mediterranean: return FColor(164, 156, 74);
	case EPlantZone::Subtropical: return FColor(70, 140, 40);
	case EPlantZone::Savanna: return FColor(196, 164, 80);
	case EPlantZone::TropicalRain: return FColor(24, 104, 32);
	case EPlantZone::Desert: return FColor(228, 200, 140);
	case EPlantZone::Alpine: return FColor(128, 120, 132);
	default: return FColor::Black;
	}
}

int32 ProcPlantSpecies::RainMm(float Wet, float TempC)
{
	const float Mm = 80.f + 2200.f * FMath::Pow(FMath::Clamp(Wet, 0.f, 1.f), 1.6f) * FMath::Lerp(0.8f, 1.35f, FMath::Clamp((TempC - 10.f) / 16.f, 0.f, 1.f));
	return FMath::RoundToInt32(Mm / 50.f) * 50;
}

void ProcPlantSpecies::SpeciesAt(const FPlantClimate& C, TArray<TPair<int32, float>>& Out, float MinFit)
{
	const TArray<FPlantSpecies>& Sp = All();
	for (int32 i = 0; i < Sp.Num(); ++i)
	{
		if (Sp[i].bHidden)
		{
			continue;
		}
		const float F = Fit(Sp[i], C);
		if (F >= MinFit)
		{
			Out.Add({ i, F * FMath::Max(Sp[i].Abundance, 0.2f) });
		}
	}
	Out.Sort([](const TPair<int32, float>& A, const TPair<int32, float>& B) { return A.Value > B.Value; });
}

FString ProcPlantSpecies::BarkMaterial(const FPlantSpecies& S)
{
	switch (S.Bark)
	{
	case EPlantBark::Smooth: return TEXT("MI_OW_Bark_Smooth");
	case EPlantBark::Plated: return TEXT("MI_OW_Bark_Plated");
	case EPlantBark::Scaly: return TEXT("MI_OW_Bark_Scaly");
	case EPlantBark::Fibrous: return S.Form == EPlantForm::Dead ? TEXT("MI_OW_Bark_Dead") : TEXT("MI_OW_Bark_Fibrous");
	case EPlantBark::Birch: return TEXT("MI_OW_Bark_Birch");
	case EPlantBark::Palm: return TEXT("MI_OW_Bark_Palm");
	default: return TEXT("MI_OW_Bark");
	}
}

FString ProcPlantSpecies::LeafMaterial(const FPlantSpecies& S)
{
	const bool bFruit = S.HasFruit() || S.FlowerColor != FLinearColor::Black;
	switch (S.Form)
	{
	case EPlantForm::Palm:
	case EPlantForm::FanPalm:
	case EPlantForm::TreeFern:
	case EPlantForm::Banana:
		return TEXT("MI_OW_Fronds");
	case EPlantForm::Bamboo:
		return TEXT("MI_OW_TreeLeaves_Narrow");
	case EPlantForm::Dead:
		return TEXT("MI_OW_TreeLeaves");
	default:
		break;
	}
	if (S.Layer == EPlantLayer::Ground)
	{
		// Small plants, by how they go with the seasons (M_OW_Vegetation's SeasonKind; FlowerTime early or late).
		switch (S.Form)
		{
		case EPlantForm::Fern: return S.LosesLeaves() ? TEXT("MI_OW_Ground_FernDeciduous") : TEXT("MI_OW_Ground_Fern");
		case EPlantForm::Grassy: return TEXT("MI_OW_Ground_Grassy");
		case EPlantForm::Moss: return TEXT("MI_OW_Ground_Moss");
		case EPlantForm::Ivy: return TEXT("MI_OW_Ground_Ivy");
		case EPlantForm::WaterLily: return TEXT("MI_OW_Ground_WaterLily");
		case EPlantForm::Litter: return TEXT("MI_OW_Ground_Litter");
		default:
			return S.Bloom == 1 ? TEXT("MI_OW_Ground_Spring") : (S.Bloom == 2 ? TEXT("MI_OW_Ground_Summer") : (S.Bloom == 3 || S.LosesLeaves() ? TEXT("MI_OW_Ground_Herb") : TEXT("MI_OW_Ground_Evergreen")));
		}
	}
	if (S.Layer == EPlantLayer::Shrub)
	{
		// Bushes: deciduous or evergreen, with their berries or not (the seasons' kinds 4 and 8 show blossom and fruit).
		if (S.IsConifer())
		{
			return bFruit ? TEXT("MI_OW_BushNeedles_Berry") : TEXT("MI_OW_BushNeedles");
		}
		if (S.LosesLeaves())
		{
			return bFruit ? TEXT("MI_OW_BushLeaves_Berry") : TEXT("MI_OW_BushLeaves_Plain");
		}
		return bFruit ? TEXT("MI_OW_BushLeaves_EvergreenBerry") : TEXT("MI_OW_BushLeaves_Evergreen");
	}
	switch (S.Habit)
	{
	case EPlantHabit::Needles:
		return S.Leaf == EPlantLeaf::Scale ? TEXT("MI_OW_TreeLeaves_Scale") : (bFruit && S.Fruit != EPlantFruit::Cone ? TEXT("MI_OW_TreeNeedles_Berry") : TEXT("MI_OW_TreeNeedles"));
	case EPlantHabit::DeciduousNeedles:
		return TEXT("MI_OW_TreeNeedles_Deciduous");
	case EPlantHabit::Evergreen:
		if (bFruit)
		{
			return S.Leaf == EPlantLeaf::Lanceolate && S.LeafColor == GOlive ? TEXT("MI_OW_TreeLeaves_Olive") : TEXT("MI_OW_TreeLeaves_EvergreenFruit");
		}
		return S.Leaf == EPlantLeaf::Lanceolate || S.Leaf == EPlantLeaf::Strap ? TEXT("MI_OW_TreeLeaves_Narrow") : TEXT("MI_OW_TreeLeaves_Canopy");
	default:
		if (bFruit)
		{
			return S.Leaf == EPlantLeaf::Palmate ? TEXT("MI_OW_TreeLeaves_FruitPalmate") : TEXT("MI_OW_TreeLeaves_Fruit");
		}
		return S.Leaf == EPlantLeaf::Palmate ? TEXT("MI_OW_TreeLeaves_Palmate") : (S.Leaf == EPlantLeaf::Lanceolate ? TEXT("MI_OW_TreeLeaves_Willow") : TEXT("MI_OW_TreeLeaves"));
	}
}

int32 ProcPlantSpecies::NumModels(const FPlantSpecies& S)
{
	if (S.IsTree())
	{
		switch (S.Form)
		{
		case EPlantForm::Dead: return 3;
		case EPlantForm::Banana:
		case EPlantForm::Bamboo: return 3;
		default: return 4;
		}
	}
	if (S.Layer == EPlantLayer::Shrub)
	{
		return 3;
	}
	return 3;
}

FString ProcPlantSpecies::ModelName(const FPlantSpecies& S, int32 Variant)
{
	return S.IsTree() ? FString::Printf(TEXT("SM_OW_Tree_%s_%02d"), *S.Key, Variant) : FString::Printf(TEXT("SM_OW_Plant_%s_%02d"), *S.Key, Variant);
}

float ProcPlantSpecies::ModelHeightCm(const FPlantSpecies& S, int32 Variant)
{
	if (!S.IsTree())
	{
		return FMath::Max(S.SizeCm, 1.f);
	}
	if (S.Form == EPlantForm::Banana || S.Form == EPlantForm::Bamboo || S.Form == EPlantForm::Dead)
	{
		static const float K[] = { 1.f, 0.85f, 0.7f };
		return S.HeightM * 100.f * K[FMath::Clamp(Variant, 0, 2)];
	}
	// (Two grown in the woods, one in the open a little shorter and much wider, and one young.)
	switch (Variant)
	{
	case 0: return S.HeightM * 100.f;
	case 1: return S.HeightM * 92.f;
	case 2: return S.HeightM * 82.f;
	default: return FMath::Min(YoungModelM, S.HeightM * 0.6f) * 100.f;
	}
}
