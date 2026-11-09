#pragma once

#include "CoreMinimal.h"
#include "GuidanceResponseProcessor.generated.h"

struct FGuidanceTelemetryReply;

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

// Use on the game thread. Give each new telemetry session a unique ID.
class KHUGENG_API FGuidanceResponseProcessor
{
public:
	void BeginSession(const FString& SessionId);

	// A rejected reply leaves both OutResponse and the latest snapshot untouched.
	bool TryProcessReply(const FGuidanceTelemetryReply& Reply, FGuidanceTickResponse& OutResponse);

	const TOptional<FGuidanceTickResponse>& GetLatestResponse() const { return LatestResponse; }

private:
	TOptional<FString> ActiveSessionId;
	TOptional<FGuidanceTickResponse> LatestResponse;
};
