#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AmbientPopulationSpawner.generated.h"

class AAmbientNPCCharacter;
class AAmbientActivityPoint;
class UArrowComponent;

/** One spawner per level. NPC classes are cycled to produce a reproducible mixed population. */
UCLASS(Blueprintable)
class KHUGENG_API AAmbientPopulationSpawner : public AActor
{
	GENERATED_BODY()
public:
	AAmbientPopulationSpawner();
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Ambient|Population")
	TObjectPtr<UArrowComponent> SpawnArrow;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Population")
	TArray<TSubclassOf<AAmbientNPCCharacter>> NPCClasses;
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Ambient|Population")
	TArray<TObjectPtr<AAmbientActivityPoint>> ActivityPoints;
	// Ground-level TargetPoint actors. Empty = use the spawner's location.
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Ambient|Population")
	TArray<TObjectPtr<AActor>> SpawnPoints;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Population", meta=(ClampMin="1", ClampMax="30"))
	int32 NPCCount = 8;
	// Budget for expensive movement/animation; distant residents stay asleep.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Population", meta=(ClampMin="1", ClampMax="30"))
	int32 MaxActiveNPCs = 8;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Population")
	bool bDistributeAcrossSpawnPoints = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Population", meta=(ClampMin="0.0", Units="cm"))
	float SpawnSpreadRadius = 350.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Population")
	int32 RandomSeed = 12345;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Ambient|Population")
	bool bAutoStart = true;
	UFUNCTION(BlueprintCallable, Category="Ambient|Population")
	void StartSpawning();
	UFUNCTION(BlueprintPure, Category="Ambient|Population")
	int32 GetSpawnedCount() const;
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
private:
	FTimerHandle SpawnTimer;
	FTimerHandle PopulationTimer;
	void UpdatePopulationBudget();
	FRandomStream Random;
	UPROPERTY(Transient)
	TArray<TObjectPtr<AAmbientNPCCharacter>> SpawnedPeople;
	bool bOwnsPopulation = false;
	int32 FailedSpawnAttempts = 0;
	void SpawnNext();
};
