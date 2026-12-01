// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GuidanceUtils.generated.h"

KHUGENG_API DECLARE_LOG_CATEGORY_EXTERN(LogGuidance, Log, All);

UENUM(BlueprintType)
enum class EGuidanceIntentMode : uint8
{
	Exploring,
	Committed
};

USTRUCT(BlueprintType)
struct KHUGENG_API FGuidanceIntentState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	EGuidanceIntentMode Mode = EGuidanceIntentMode::Exploring;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	bool bHasGoalId = false;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	FString GoalId;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	int64 GoalEpoch = 0;
};

USTRUCT(BlueprintType)
struct KHUGENG_API FGuidanceLostnessState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	bool bEnabled = false;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	bool bHasGoalId = false;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	FString GoalId;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	int64 GoalEpoch = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	double LostScore = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	bool bIsLost = false;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	bool bInGracePeriod = false;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	bool bHasReason = false;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	FString Reason;
};

USTRUCT(BlueprintType)
struct KHUGENG_API FGuidanceTickResponse
{
	GENERATED_BODY()

	int64 Sequence = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	FGuidanceIntentState Intent;

	UPROPERTY(BlueprintReadOnly, Category = "Guidance")
	FGuidanceLostnessState Lostness;
};

UENUM(BlueprintType)
enum class EGuidanceType : uint8
{
	Streetlight,
	Bird,
	NPC
};

USTRUCT(BlueprintType)
struct KHUGENG_API FGuidanceAttributes
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double IdealLostScore = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double IdealDistance = 0.0;
};

/**
 * 
 */
class KHUGENG_API GuidanceUtils
{
public:
	GuidanceUtils();
	~GuidanceUtils();
};
