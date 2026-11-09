#pragma once

#include "CoreMinimal.h"
#include "GuidanceTelemetryTypes.generated.h"

struct FGuidanceTelemetryFrame
{
	FString SessionId;
	int64 Sequence = 0;
	double TimestampSeconds = 0.0;
	FVector PositionCm = FVector::ZeroVector;
	FVector VelocityCmPerSecond = FVector::ZeroVector;
	double CameraYawDegrees = 0.0;
	double CameraPitchDegrees = 0.0;
	FString RegionId;
	TMap<FString, double> PoiNavDistanceCm;
};

// The session ID and sequence describe the outgoing request.
struct FGuidanceTelemetryReply
{
	FString SessionId;
	int64 RequestSequence = 0;
	int32 HttpStatusCode = 0;
	FString Body;
};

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
