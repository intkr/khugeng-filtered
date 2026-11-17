// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "HAL/PlatformProcess.h"

#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"

#include "GuidanceNetworkHandler.generated.h"

UENUM()
enum EServerStatus : uint8
{
	Waiting,
	Success,
	Failure
};

/**
 * 
 */
UCLASS()
class KHUGENG_API UGuidanceNetworkHandler : public UObject
{
	GENERATED_BODY()
	
public:
	void StartServer();
	void StopServer();
	void PostToServer(FString Content);

	bool IsServerValid() const { return ServerStatus == EServerStatus::Success; }
private:
	void WaitUntilServerIsReady();
	UFUNCTION()
	void OnReadyTimeout();
	void OnHealthRequestComplete(FHttpRequestPtr Request, FHttpResponsePtr Response, bool Connected);
	void OnProcessRequestComplete(FHttpRequestPtr Request, FHttpResponsePtr Response, bool Connected);
	void SetServerStatusAndStopTimer(EServerStatus Status);

	FProcHandle ServerHandle;
	FTimerHandle ReadyHandle;

	int32 RemainingAttempts;
	EServerStatus ServerStatus;
};
