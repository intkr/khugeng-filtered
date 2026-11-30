// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "LinearMovementGuidance.h"
#include "StreetlightGuidance.h"

#include "GuidanceSubsystem.generated.h"

class ACharacter;
class USplineComponent;
class USphereComponent;
class UStreetlightGraph;
class AStreetlightGuidance;
class ALinearMovementGuidance;
class AQuestActor;
class AQuestObjectiveActor;
class UGuidanceNetworkHandler;

struct FGuidanceTickResponse;

UENUM(BlueprintType)
enum EGuidanceSpawnMode : uint8
{
	ScoreBased,
	Randomized
};

USTRUCT(BlueprintType)
struct FStreetlightGuidanceMetaParameters // name sucks ass
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool LimitLightsPerRequest = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 MaxLightsPerRequest = 5;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float GuideLifetime = 10.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AnimationDelay = 1.0f;
};

UCLASS()
class KHUGENG_API UGuidanceSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	void Initialize(FSubsystemCollectionBase& Collection) override;
	void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Load Spawnpoints for Streetlight Guidance"))
	void LoadStreetlightSpawnpoints(const TArray<USplineComponent*>& Splines, const TArray<FVector>& Locations);
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Load Guidance Classes"))
	void LoadGuidanceClasses(const TArray<TSubclassOf<ALinearMovementGuidance>>& BirdTypes, const TArray<TSubclassOf<ACharacter>>& NPCTypes);
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Connect To Quest Actor"))
	void ConnectToQuestActor(AQuestActor* Actor);
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Set Streetlight Parameters"))
	void SetStreetlightParameters(FStreetlightGuidanceParameters Parameters, FStreetlightGuidanceMetaParameters MetaParameters);
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Set Streetlight Parameters"))
	void SetGuidanceAttributes(EGuidanceType Type, FGuidanceAttributes Attribute);
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Set Guidance Spawn Mode"))
	void SetGuidanceSpawnMode(EGuidanceSpawnMode Mode);
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Set Randomized Spawn Parameters"))
	void SetRandomizedSpawnParameters(float SpawnChance, float SpawnInterval);

	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Provide Environmental Guidance (Birds)"))
	void ProvideBirdGuidance(FVector Location, FVector Destination, FLinearMovementGuidanceParameters Parameters);
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Provide Environmental Guidance (Streetlights)"))
	void ProvideLightGuidance(FVector Location, FVector Destination, FVector Offset = FVector(0.0, 0.0, 359.0));
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Provide Environmental Guidance (NPC)"))
	void ProvideNPCGuidance(FVector Location, FVector Destination, double DestinationRadius);

	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Get Current Objective Location"))
	FVector GetObjectiveLocation() const;

	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Start Python Server"))
	void StartPythonServer();
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Stop Python Server"))
	void StopPythonServer();
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Send Sample to Python Server"))
	void SendSampleToPythonServer();

	UFUNCTION()
	void HandleGuideResponse(const FGuidanceTickResponse& Response);

private:
	void DisableSpawnMode(EGuidanceSpawnMode Mode);
	void EnableSpawnMode(EGuidanceSpawnMode Mode);
	void SetRandomSpawnTimer();

	bool IsObjectiveValid() const;
	bool IsObjectiveWithinProximity(FVector Location, float ObjectiveRadiusMultiplier = 2.0f) const;
	float GetObjectiveRadius() const;

	void SpawnStreetlights(TArray<FVector>& SpawnLocations, FVector Offset) const;

	FVector GetSpawnCandidate(FVector Location, FVector Forward) const;
	FVector ProjectToNavMesh(FVector Location, double Radius) const;
	FVector GetHalfHeight(TSubclassOf<ACharacter> Character) const;
	void OrderActorToMove(ACharacter* Actor, FVector Destination, double Radius);

	void LogResponse(const FGuidanceTickResponse& Response);
	bool CanHandleResponse(const FGuidanceTickResponse& Response);
	FVector GetPlayerLocation() const;
	void UpdateLastGuideTime();

	void DecideGuidanceSpawnByRandom();

	void InitializePythonServer();
	FString GeneratePostContent();

	void ProvideGuidance(FVector Location, FVector Destination, EGuidanceType Type);
	EGuidanceType ChooseType(const FGuidanceTickResponse& Response);

	UPROPERTY()
	TObjectPtr<UStreetlightGraph> StreetlightGraph;

	UPROPERTY()
	TArray<TSubclassOf<ALinearMovementGuidance>> BirdClasses;

	UPROPERTY()
	TArray<TSubclassOf<ACharacter>> NPCClasses;

	UPROPERTY()
	TObjectPtr<AQuestActor> QuestActor;

	UPROPERTY()
	TObjectPtr<UGuidanceNetworkHandler> NetworkHandler;

	// arbitrary light parameters
	UPROPERTY()
	FStreetlightGuidanceParameters LightParameters = FStreetlightGuidanceParameters();

	UPROPERTY()
	FStreetlightGuidanceMetaParameters LightMetaParameters = FStreetlightGuidanceMetaParameters();
	
	// npc parameters
	const double SearchDistance = 1200.0;

	// network properties
	FTimerHandle SampleHandle;
	float SampleFrequency = 2.0f;

	// response parameters
	const double MinimumGuideInterval = 10.0;
	const double MinimumResponseLogInterval = 0.5;
	double LastGuideTime = 0.0;
	double LastResponseLogTime = 0.0;

	// randomized guidance stuff
	FTimerHandle RandomizedGuidanceHandle;
	/*
	0.1%
	-> 50% chance of success for ~700 attempts
	   25% chance of success for ~300 attempts

	expected mean with a 0.25s interval is about 4 minutes
	*/
	float RandomSpawnChance = 0.001f;
	float RandomSpawnInterval = 0.25f;

	UPROPERTY()
	TMap<EGuidanceType, FGuidanceAttributes> Attributes;

	EGuidanceSpawnMode SpawnMode = EGuidanceSpawnMode::ScoreBased;
};
