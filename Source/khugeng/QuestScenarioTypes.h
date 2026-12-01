#pragma once
#include "CoreMinimal.h"
#include "QuestScenarioTypes.generated.h"

class AQuestObjectiveActor;
class AActor;

UENUM(BlueprintType)
enum class EQuestScenarioCondition : uint8
{
	Directed UMETA(DisplayName="Direct travel"),
	Wayfinding UMETA(DisplayName="Wayfinding difficulty (planned, not a lost label)"),
	IntentionalExploration UMETA(DisplayName="Intentional exploration")
};

USTRUCT(BlueprintType)
struct FQuestScenarioStep
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scenario")
	TObjectPtr<AQuestObjectiveActor> Objective = nullptr;
	/** Unique trial ID. Reusing the same landmark in different trials is supported. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scenario")
	FName ScenarioId;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scenario")
	EQuestScenarioCondition Condition = EQuestScenarioCondition::Directed;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scenario", meta=(MultiLine=true))
	FText Instruction;
	/** Optional ordered TargetPoints along an observation/detour route, before the final objective. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scenario")
	TArray<TObjectPtr<AActor>> Waypoints;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scenario", meta=(ClampMin="25"))
	float WaypointRadiusCm = 200.f;
	/** Finish with F6 after the waypoint route; useful for open-ended exploration trials. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scenario")
	bool bManualCompletion = false;
};

inline FString QuestScenarioConditionId(EQuestScenarioCondition Condition)
{
	switch (Condition)
	{
	case EQuestScenarioCondition::Wayfinding: return TEXT("wayfinding");
	case EQuestScenarioCondition::IntentionalExploration: return TEXT("intentional_exploration");
	default: return TEXT("directed");
	}
}
