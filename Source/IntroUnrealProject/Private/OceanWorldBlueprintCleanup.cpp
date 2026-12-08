#include "OceanWorldAssetBuilder.h"

#if WITH_EDITOR

#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_InputKey.h"
#include "K2Node_Variable.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ObjectTools.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/SavePackage.h"
#include "InputCoreTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanWorldCleanup, Log, All);

namespace OceanWorldAssets
{
namespace
{
const TCHAR* CharacterPackage = TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter");
const TCHAR* SprintBarPackage = TEXT("/Game/ThirdPerson/Blueprints/WBP_SprintBar");

const TCHAR* const RemovedFunctions[] = {
	TEXT("StartSprint"), TEXT("StopSprint"), TEXT("EndSprintCooldown"), TEXT("UpdateSprintBar"), TEXT("CreateSprintBar"),
	TEXT("TrackFall"), TEXT("ApplyFallDamage"), TEXT("ApplySprintSpeedOnLanding") };

const TCHAR* const RemovedVariables[] = {
	TEXT("IsSprinting"), TEXT("SprintOnCooldown"), TEXT("SprintCooldownRemaining"), TEXT("SprintBarWidget"), TEXT("SprintTimeLeft"),
	TEXT("Health"), TEXT("MaxHealth"), TEXT("FallApexZ") };

void BackUp(const FString& PackageName)
{
	const FString Source = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	const FString Dest = FPaths::ProjectSavedDir() / TEXT("Backups/HealthSprintRemoval") / FPaths::GetCleanFilename(Source);
	if (IFileManager::Get().FileExists(*Source) && !IFileManager::Get().FileExists(*Dest))
	{
		IFileManager::Get().Copy(*Dest, *Source);
		UE_LOG(LogOceanWorldCleanup, Display, TEXT("Backed up %s to %s"), *Source, *Dest);
	}
}

bool IsRemovedFunction(FName Name)
{
	for (const TCHAR* F : RemovedFunctions)
	{
		if (Name == FName(F))
		{
			return true;
		}
	}
	return false;
}

bool IsRemovedVariable(FName Name)
{
	for (const TCHAR* V : RemovedVariables)
	{
		if (Name == FName(V))
		{
			return true;
		}
	}
	return false;
}

bool HasExecOutputLinks(UEdGraphNode* Node)
{
	for (UEdGraphPin* Pin : Node->Pins)
	{
		if (Pin && Pin->Direction == EGPD_Output && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec && Pin->LinkedTo.Num() > 0)
		{
			return true;
		}
	}
	return false;
}
} // namespace

bool RemoveHealthAndSprint()
{
	BackUp(CharacterPackage);
	BackUp(SprintBarPackage);

	UBlueprint* BP = LoadObject<UBlueprint>(nullptr, *(FString(CharacterPackage) + TEXT(".BP_ThirdPersonCharacter")));
	if (!BP)
	{
		UE_LOG(LogOceanWorldCleanup, Error, TEXT("Could not load %s"), CharacterPackage);
		return false;
	}

	// 1. Event graph: the Shift key, the calls into the sprint / fall damage functions, and "Set Health" in Death.
	UEdGraph* EventGraph = FBlueprintEditorUtils::FindEventGraph(BP);
	if (!EventGraph)
	{
		UE_LOG(LogOceanWorldCleanup, Error, TEXT("No event graph in %s"), *BP->GetName());
		return false;
	}
	TArray<UEdGraphNode*> Doomed;
	UK2Node_CustomEvent* DeathEvent = nullptr;
	UK2Node_CallFunction* Ragdoll = nullptr;
	TArray<UK2Node_Event*> Events;
	for (UEdGraphNode* Node : EventGraph->Nodes)
	{
		if (UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node))
		{
			const FName F = Call->FunctionReference.GetMemberName();
			if (IsRemovedFunction(F))
			{
				Doomed.Add(Node);
			}
			else if (F == TEXT("SetSimulatePhysics"))
			{
				Ragdoll = Call;
			}
		}
		else if (UK2Node_InputKey* Key = Cast<UK2Node_InputKey>(Node))
		{
			if (Key->InputKey == EKeys::LeftShift)
			{
				Doomed.Add(Node);
			}
		}
		else if (UK2Node_Variable* Var = Cast<UK2Node_Variable>(Node))
		{
			if (IsRemovedVariable(Var->GetVarName()))
			{
				Doomed.Add(Node);
			}
		}
		else if (UK2Node_CustomEvent* Custom = Cast<UK2Node_CustomEvent>(Node))
		{
			if (Custom->CustomFunctionName == TEXT("Death"))
			{
				DeathEvent = Custom;
			}
		}
		else if (UK2Node_Event* Event = Cast<UK2Node_Event>(Node))
		{
			Events.Add(Event);
		}
	}
	for (UEdGraphNode* Node : Doomed)
	{
		UE_LOG(LogOceanWorldCleanup, Display, TEXT("Removing event graph node '%s'"), *Node->GetNodeTitle(ENodeTitleType::ListView).ToString());
		FBlueprintEditorUtils::RemoveNode(BP, Node, true);
	}
	// BeginPlay and OnLanded only drove the sprint bar and the fall damage; drop them if nothing is left on them.
	for (UK2Node_Event* Event : Events)
	{
		const FName Name = Event->EventReference.GetMemberName();
		if ((Name == TEXT("ReceiveBeginPlay") || Name == TEXT("OnLanded")) && !HasExecOutputLinks(Event))
		{
			UE_LOG(LogOceanWorldCleanup, Display, TEXT("Removing now-empty event '%s'"), *Event->GetNodeTitle(ENodeTitleType::ListView).ToString());
			FBlueprintEditorUtils::RemoveNode(BP, Event, true);
		}
	}
	// Death still ragdolls the character (death volumes, obstacles and the blob call it), now straight away.
	if (DeathEvent && Ragdoll)
	{
		UEdGraphPin* Then = DeathEvent->FindPin(UEdGraphSchema_K2::PN_Then);
		UEdGraphPin* Exec = Ragdoll->GetExecPin();
		if (Then && Exec && !Then->LinkedTo.Contains(Exec))
		{
			Then->MakeLinkTo(Exec);
			UE_LOG(LogOceanWorldCleanup, Display, TEXT("Death now goes straight to SetSimulatePhysics"));
		}
	}
	else
	{
		UE_LOG(LogOceanWorldCleanup, Warning, TEXT("Death event or its ragdoll call not found; left as is"));
	}

	// 2. The functions themselves.
	TArray<UEdGraph*> Functions = BP->FunctionGraphs;
	for (UEdGraph* Graph : Functions)
	{
		if (Graph && IsRemovedFunction(Graph->GetFName()))
		{
			UE_LOG(LogOceanWorldCleanup, Display, TEXT("Removing function %s"), *Graph->GetName());
			FBlueprintEditorUtils::RemoveGraph(BP, Graph, EGraphRemoveFlags::None);
		}
	}

	// 3. The variables.
	for (const TCHAR* V : RemovedVariables)
	{
		if (FBlueprintEditorUtils::FindNewVariableIndex(BP, FName(V)) != INDEX_NONE)
		{
			UE_LOG(LogOceanWorldCleanup, Display, TEXT("Removing variable %s"), V);
			FBlueprintEditorUtils::RemoveMemberVariable(BP, FName(V));
		}
	}

	// Anything still pointing at what was removed would be a compile error; report it.
	TArray<UEdGraph*> AllGraphs;
	BP->GetAllGraphs(AllGraphs);
	int32 Leftovers = 0;
	for (UEdGraph* Graph : AllGraphs)
	{
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			const UK2Node_Variable* Var = Cast<UK2Node_Variable>(Node);
			const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
			if ((Var && IsRemovedVariable(Var->GetVarName())) || (Call && IsRemovedFunction(Call->FunctionReference.GetMemberName())))
			{
				UE_LOG(LogOceanWorldCleanup, Warning, TEXT("Leftover reference in %s: %s"), *Graph->GetName(), *Node->GetNodeTitle(ENodeTitleType::ListView).ToString());
				++Leftovers;
			}
		}
	}

	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
	FKismetEditorUtilities::CompileBlueprint(BP);
	if (BP->Status == BS_Error)
	{
		UE_LOG(LogOceanWorldCleanup, Error, TEXT("%s failed to compile after the cleanup; not saving (backup in Saved/Backups)"), *BP->GetName());
		return false;
	}
	{
		UPackage* Package = BP->GetOutermost();
		Package->MarkPackageDirty();
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		if (!UPackage::SavePackage(Package, nullptr, *File, Args))
		{
			UE_LOG(LogOceanWorldCleanup, Error, TEXT("Could not save %s"), *File);
			return false;
		}
		UE_LOG(LogOceanWorldCleanup, Display, TEXT("Saved %s (%d leftover references)"), *File, Leftovers);
	}

	// 4. The sprint / health bar widget, unless something else still uses it.
	IAssetRegistry& AR = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	AR.SearchAllAssets(true);
	TArray<FName> Referencers;
	AR.GetReferencers(FName(SprintBarPackage), Referencers);
	Referencers.Remove(FName(CharacterPackage));
	if (Referencers.Num() > 0)
	{
		for (const FName& R : Referencers)
		{
			UE_LOG(LogOceanWorldCleanup, Warning, TEXT("WBP_SprintBar is still used by %s; not deleting it"), *R.ToString());
		}
		return true;
	}
	if (UObject* Bar = LoadObject<UObject>(nullptr, *(FString(SprintBarPackage) + TEXT(".WBP_SprintBar"))))
	{
		const int32 Deleted = ObjectTools::DeleteObjectsUnchecked({ Bar });
		UE_LOG(LogOceanWorldCleanup, Display, TEXT("Deleted WBP_SprintBar (%d object)"), Deleted);
	}
	const FString BarFile = FPackageName::LongPackageNameToFilename(SprintBarPackage, FPackageName::GetAssetPackageExtension());
	if (IFileManager::Get().FileExists(*BarFile))
	{
		IFileManager::Get().Delete(*BarFile, false, true);
		UE_LOG(LogOceanWorldCleanup, Display, TEXT("Removed %s"), *BarFile);
	}
	return true;
}

} // namespace OceanWorldAssets

#endif // WITH_EDITOR
