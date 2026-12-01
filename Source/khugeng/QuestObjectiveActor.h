// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "QuestObjectiveActor.generated.h"

class USceneComponent;
class USphereComponent;
class APawn;
class UArrowComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FQuestObjectiveCompletedSignature, AQuestObjectiveActor*, Objective);

/** A placeable quest destination that completes when the player enters its radius. */
UCLASS(Blueprintable)
class KHUGENG_API AQuestObjectiveActor : public AActor
{
	GENERATED_BODY()

public:
	AQuestObjectiveActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Quest|Components")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Quest|Components")
	TObjectPtr<USphereComponent> CompletionSphere;


	/** Place this arrow on reachable ground (e.g. cafe entrance), separately from the completion sphere. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Quest|Navigation")
	TObjectPtr<UArrowComponent> NavigationGoal;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Navigation")
	bool bUseNavigationGoal = false;
	/** Small local projection only; never silently search an entire landmark for a different destination. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Navigation")
	FVector NavigationProjectionExtent = FVector(100,100,250);
	UFUNCTION(BlueprintPure, Category="Quest|Navigation")
	FVector GetNavigationGoalLocation() const;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest")
	FName ObjectiveId = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest")
	FText ObjectiveName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest")
	bool bCompleteOnPlayerOverlap = true;

	UPROPERTY(BlueprintReadOnly, Category="Quest")
	bool bIsActive = false;

	UPROPERTY(BlueprintReadOnly, Category="Quest")
	bool bIsCompleted = false;

	UPROPERTY(BlueprintAssignable, Category="Quest")
	FQuestObjectiveCompletedSignature OnObjectiveCompleted;

	UFUNCTION(BlueprintCallable, Category="Quest")
	void SetObjectiveActive(bool bNewActive);

	UFUNCTION(BlueprintCallable, Category="Quest")
	void CompleteObjective();

	UFUNCTION(BlueprintCallable, Category="Quest")
	void ResetObjective();

	/** Resolve a reachable NavMesh point in the fixed completion volume (cached at 1 Hz). */
	UFUNCTION(BlueprintCallable, Category="Quest|Navigation")
	bool FindReachableNavigationGoal(APawn* Player, FVector& GoalLocation, double& PathDistanceCm, bool bForceRefresh = false) const;
	/** Status of the last range-path query, including a bounded downward start projection. */
	UFUNCTION(BlueprintPure, Category="Quest|Navigation")
	FString GetNavigationPathStatus() const { return CachedNavigationStatus; }
	bool IsPlayerWithinCompletionRange(const APawn* Player) const;
	static bool TrimPathToSphere(const TArray<FVector>& Points, const FVector& Center, double Radius, FVector& Entry, double& Distance);

protected:
	virtual void BeginPlay() override;

	UFUNCTION()
	void HandleCompletionSphereOverlap(
		UPrimitiveComponent* OverlappedComponent,
		AActor* OtherActor,
		UPrimitiveComponent* OtherComponent,
		int32 OtherBodyIndex,
		bool bFromSweep,
		const FHitResult& SweepResult);
private:
	mutable TWeakObjectPtr<APawn> CachedNavigationPlayer;
	mutable FVector CachedRangeCenter = FVector::ZeroVector;
	mutable double CachedRangeRadius = -1;
	mutable double LastNavigationResolveTime = -1;
	mutable FVector CachedNavigationGoal = FVector::ZeroVector;
	mutable double CachedRangePathDistance = -1;
	mutable FString CachedNavigationStatus = TEXT("not_queried");
};
