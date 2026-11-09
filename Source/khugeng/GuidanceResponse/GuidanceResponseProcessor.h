#pragma once

#include "CoreMinimal.h"

#include "GuidanceTelemetryTypes.h"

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
