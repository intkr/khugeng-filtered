// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "HAL/PlatformProcess.h"

#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"

#include "GuidanceNetworkHandler.generated.h"

struct FGuidanceTickResponse;
struct FGuidanceIntentState;
struct FGuidanceLostnessState;
class FJsonObject;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FGuidanceResponseReceived, const FGuidanceTickResponse&, Response);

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

	UPROPERTY()
	FGuidanceResponseReceived GuianceResponseReceived;

private:
	void LaunchServer();
	bool bLaunchAttempted = false;
	void WaitUntilServerIsReady();
	UFUNCTION()
	void OnReadyTimeout();
	void OnHealthRequestComplete(FHttpRequestPtr Request, FHttpResponsePtr Response, bool Connected);
	void OnProcessRequestComplete(FHttpRequestPtr Request, FHttpResponsePtr Response, bool Connected);
	FGuidanceTickResponse ParseResponse(FString Content);
	FGuidanceIntentState ParseIntent(TSharedPtr<FJsonObject> Json);
 	FGuidanceLostnessState ParseLostness(TSharedPtr<FJsonObject> Json);
	TSharedPtr<FJsonObject> GetObjectField(TSharedPtr<FJsonObject> Json, FStringView FieldName);
	FString GetStringField(TSharedPtr<FJsonObject> Json, FStringView FieldName, FString Default = FString());
	bool GetBoolField(TSharedPtr<FJsonObject> Json, FStringView FieldName, bool Default = false);
	int32 GetIntegerField(TSharedPtr<FJsonObject> Json, FStringView FieldName, int32 Default = 0);
	double GetNumberField(TSharedPtr<FJsonObject> Json, FStringView FieldName, double Default = 0.0);
	void SetServerStatusAndStopTimer(EServerStatus Status);
	bool IsServerHealthy(FHttpResponsePtr Response);

	FProcHandle ServerHandle;
	FTimerHandle ReadyHandle;

	const int32 MaximumConnectionAttempts = 20;
	int32 RemainingAttempts;
	EServerStatus ServerStatus = EServerStatus::Failure;
	int32 ServerPort = 8008;
};
