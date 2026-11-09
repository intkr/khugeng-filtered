#include "GuidanceResponseDebugDisplay.h"

#include "../GuidanceResponseProcessor.h"
#include "Engine/Engine.h"

namespace
{
	constexpr uint64 GuidanceResponseMessageKey = 0x47524453;

	FString FormatOptionalText(bool bHasValue, const FString& Value)
	{
		return bHasValue ? FString::Printf(TEXT("\"%s\""), *Value) : FString(TEXT("<none>"));
	}
}

FString FGuidanceResponseDebugDisplay::FormatSnapshot(const FGuidanceTickResponse& Response)
{
	const FGuidanceIntentState& Intent = Response.Intent;
	const FGuidanceLostnessState& Lostness = Response.Lostness;
	const TCHAR* Mode = Intent.Mode == EGuidanceIntentMode::Committed ? TEXT("COMMITTED") : TEXT("EXPLORING");

	return FString::Printf(
		TEXT("Updated sequence=%lld\n")
		TEXT("Intent: mode=%s hasGoal=%d goal=%s epoch=%lld\n")
		TEXT("Lostness: enabled=%d isLost=%d grace=%d score=%.6f\n")
		TEXT("Lostness: hasGoal=%d goal=%s epoch=%lld hasReason=%d reason=%s"),
		Response.Sequence,
		Mode, Intent.bHasGoalId, *FormatOptionalText(Intent.bHasGoalId, Intent.GoalId), Intent.GoalEpoch,
		Lostness.bEnabled, Lostness.bIsLost, Lostness.bInGracePeriod, Lostness.LostScore,
		Lostness.bHasGoalId, *FormatOptionalText(Lostness.bHasGoalId, Lostness.GoalId), Lostness.GoalEpoch,
		Lostness.bHasReason, *FormatOptionalText(Lostness.bHasReason, Lostness.Reason));
}

void FGuidanceResponseDebugDisplay::Show(const FString& Message)
{
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(GuidanceResponseMessageKey, MAX_flt, FColor::Cyan,
			TEXT("[Guidance Network] Final validated response\n") + Message);
	}
}

void FGuidanceResponseDebugDisplay::Clear()
{
	if (GEngine)
	{
		GEngine->RemoveOnScreenDebugMessage(GuidanceResponseMessageKey);
	}
}
