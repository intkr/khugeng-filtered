#pragma once

#include "../GuidanceTelemetryTypes.h"

class KHUGENG_API FDummyTelemetrySender
{
public:
	using FOnComplete = TFunction<void(FGuidanceTelemetryReply)>;

	// Calls OnComplete inline with a simulated reply. The caller controls send timing.
	void Send(const FGuidanceTelemetryFrame& Frame, FOnComplete OnComplete) const;
};
