#pragma once

#include "CoreMinimal.h"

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
