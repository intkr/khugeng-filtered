#pragma once

#include "Async/Future.h"
#include "Subsystems/WorldSubsystem.h"
#include "../GuidanceResponseProcessor.h"
#include "../GuidanceTelemetryTypes.h"
#include "GuidanceNetworkTestSubsystem.generated.h"

// Play-in-Editor integration harness for the local Python model server.
UCLASS()
class UGuidanceNetworkTestSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	// Receives a complete JSON frame sharing the CSV session/sequence; pending frames coalesce to the latest.
	void SendSample(const FString& Sample, const FString& SampleSessionId, int64 SampleSequence);

private:
	enum class EPhase : uint8
	{
		Stopped,
		CheckingServer,
		SendingTelemetry
	};

	void CheckServer(double Now);
	void HandleReply(FGuidanceTelemetryReply Reply, double Now);
	void SendSample(double Now);
	bool StartServer();

	EPhase Phase = EPhase::Stopped;
	FProcHandle OwnedServer;
	TFuture<FGuidanceTelemetryReply> PendingRequest;
	FGuidanceResponseProcessor Processor;
	FString SessionId;
	FString DuplicateBody;
	FString PendingLiveBody, PendingLiveSessionId;
	int64 PendingLiveSequence = 0;
	int32 Port = 18080;
	int64 NextSequence = 0;
	double StartDeadline = 0.0;
	double NextAction = 0.0;
	bool bTriedLaunch = false;
	bool bDuplicatePending = false;
	bool bDuplicateAttempted = false;
	bool bDuplicatePassed = false;
	bool bExitAfterSmokeTest = false;
};
