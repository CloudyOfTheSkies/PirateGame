// The plants' own material collection (included in OceanWorldAssetBuilder.cpp's anonymous namespace, before the vegetation
// material that reads it).

/** MPC_OW_Plants: what the plants' material needs from the game besides the weather (see OceanNearTrunks.h). */
UMaterialParameterCollection* GPlants = nullptr;

UMaterialParameterCollection* BuildPlantCollection()
{
	UMaterialParameterCollection* C = CreateOrLoad<UMaterialParameterCollection>(FString(MaterialDir) / TEXT("MPC_OW_Plants"));
	C->PreEditChange(nullptr);
	auto Scalar = [C](const TCHAR* Name, float Default)
	{
		FCollectionScalarParameter* P = C->ScalarParameters.FindByPredicate([Name](const FCollectionScalarParameter& X) { return X.ParameterName == Name; });
		if (!P)
		{
			P = &C->ScalarParameters.AddDefaulted_GetRef();
			P->ParameterName = Name;
			P->Id = FGuid::NewGuid();
		}
		P->DefaultValue = Default;
	};
	// How far from the camera (cm) every tree with a trunk of its own has it up (0: none yet): nearer than this a tree's
	// model draws its foot in and its own trunk shows (OceanNearTrunks).
	Scalar(TEXT("TrunkReady"), 0.f);
	C->PostEditChange();
	SaveAsset(C);
	return C;
}

/** A value from the plants' collection (or, before it exists, a constant 0). */
UMaterialExpression* PlantParam(FGraph& G, const TCHAR* Name)
{
	if (GPlants)
	{
		const FGuid Id = GPlants->GetParameterId(Name);
		if (Id.IsValid())
		{
			auto* P = G.Add<UMaterialExpressionCollectionParameter>();
			P->Collection = GPlants;
			P->ParameterName = Name;
			P->ParameterId = Id;
			return P;
		}
	}
	auto* K = G.Add<UMaterialExpressionConstant>();
	K->R = 0.f;
	return K;
}
