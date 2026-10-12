// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "QuestActor.generated.h"

class AQuestObjectiveActor;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FQuestSimpleSignature);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FQuestObjectiveChangedSignature, AQuestObjectiveActor*, Objective);

/** Runs an ordered list of objective actors and updates player telemetry automatically. */
UCLASS(Blueprintable)
class KHUGENG_API AQuestActor : public AActor
{
	GENERATED_BODY()

public:
	AQuestActor();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest")
	FName QuestId = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest")
	FText QuestName;

	/** Objectives are completed in array order. Assign level instances here. */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Quest")
	TArray<TObjectPtr<AQuestObjectiveActor>> Objectives;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest")
	bool bAutoStart = true;

	UPROPERTY(BlueprintReadOnly, Category="Quest")
	bool bQuestActive = false;

	UPROPERTY(BlueprintReadOnly, Category="Quest")
	bool bQuestCompleted = false;

	UPROPERTY(BlueprintReadOnly, Category="Quest")
	int32 CurrentObjectiveIndex = INDEX_NONE;

	UPROPERTY(BlueprintAssignable, Category="Quest")
	FQuestSimpleSignature OnQuestStarted;

	UPROPERTY(BlueprintAssignable, Category="Quest")
	FQuestObjectiveChangedSignature OnObjectiveChanged;

	UPROPERTY(BlueprintAssignable, Category="Quest")
	FQuestSimpleSignature OnQuestCompleted;

	UFUNCTION(BlueprintCallable, Category="Quest")
	void StartQuest();

	UFUNCTION(BlueprintCallable, Category="Quest")
	void CompleteQuest();

	UFUNCTION(BlueprintCallable, Category="Quest")
	void ResetQuest();

	UFUNCTION(BlueprintPure, Category="Quest")
	AQuestObjectiveActor* GetCurrentObjective() const;

protected:
	virtual void BeginPlay() override;

	UFUNCTION()
	void HandleObjectiveCompleted(AQuestObjectiveActor* CompletedObjective);

private:
	void ActivateCurrentObjective();
	FString GetTelemetryQuestName() const;
};
