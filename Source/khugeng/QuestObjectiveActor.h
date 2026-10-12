// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "QuestObjectiveActor.generated.h"

class USceneComponent;
class USphereComponent;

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
};
