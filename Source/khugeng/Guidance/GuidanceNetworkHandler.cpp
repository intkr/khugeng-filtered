// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/GuidanceNetworkHandler.h"

#include "Json.h"

#include "GuidanceUtils.h"

void UGuidanceNetworkHandler::StartServer()
{
	bLaunchAttempted = false;
	WaitUntilServerIsReady();
	OnReadyTimeout();
}

void UGuidanceNetworkHandler::LaunchServer()
{
	bLaunchAttempted = true;
	FString URL = TEXT("python");
	FString Parameters = FString::Printf(TEXT("-m uvicorn app.main:app --host 127.0.0.1 --port %d"), ServerPort);
	const FString ServerDirectory = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::ProjectDir(), TEXT("Python/model_server")));

	ServerHandle = FPlatformProcess::CreateProc(*URL, *Parameters, true, true, true, nullptr, 0, *ServerDirectory, nullptr);
	
	if (ServerHandle.IsValid())
	{
		UE_LOG(LogTemp, Log, TEXT("Model server process launched; waiting for health response"));
	}
	else
	{
		UE_LOG(LogTemp, Log, TEXT("server failed to start"));
	}
}

void UGuidanceNetworkHandler::WaitUntilServerIsReady()
{
	ServerStatus = EServerStatus::Waiting;
	RemainingAttempts = MaximumConnectionAttempts;

	FTimerManager& TimerManager = GetWorld()->GetTimerManager();
	FTimerManagerTimerParameters Parameters;
	Parameters.bLoop = true;
	TimerManager.SetTimer(
		ReadyHandle,
		this,
		&UGuidanceNetworkHandler::OnReadyTimeout,
		1.0f,
		Parameters
	);
}

void UGuidanceNetworkHandler::OnReadyTimeout()
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetVerb(TEXT("GET"));
	Request->SetURL(FString::Printf(TEXT("http://127.0.0.1:%d/health"), ServerPort));
	Request->OnProcessRequestComplete().BindUObject(this, &UGuidanceNetworkHandler::OnHealthRequestComplete);
	Request->ProcessRequest();
}

void UGuidanceNetworkHandler::OnHealthRequestComplete(FHttpRequestPtr Request, FHttpResponsePtr Response, bool Connected)
{
	if (ServerStatus != EServerStatus::Waiting)
	{
		// ignore late responses
		return;
	}

	if (IsServerHealthy(Response))
	{
		SetServerStatusAndStopTimer(EServerStatus::Success);
		UE_LOG(LogTemp, Log, TEXT("server started and running on 127.0.0.1:%d"), ServerPort);
	}
	else
	{
		if (!bLaunchAttempted)
		{
			LaunchServer();
		}
		RemainingAttempts--;
		if (RemainingAttempts == 0)
		{
			SetServerStatusAndStopTimer(EServerStatus::Failure);
			StopServer();
			UE_LOG(LogTemp, Log, TEXT("server started, but is not healthy - killing process"));
		}
	}
}

bool UGuidanceNetworkHandler::IsServerHealthy(FHttpResponsePtr Response)
{
	if (!Response.IsValid() || Response->GetResponseCode() != 200)
	{
		return false;
	}

	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Response->GetContentAsString());
	TSharedPtr<FJsonObject> Json;

	if (!FJsonSerializer::Deserialize(Reader, Json))
	{
		return false;
	}

	return GetStringField(Json, TEXT("status")) == FString("ok");
}

void UGuidanceNetworkHandler::SetServerStatusAndStopTimer(EServerStatus Status)
{
	ServerStatus = Status;
	FTimerManager& TimerManager = GetWorld()->GetTimerManager();
	TimerManager.ClearTimer(ReadyHandle);
}

void UGuidanceNetworkHandler::StopServer()
{
	if (ServerHandle.IsValid())
	{
		FPlatformProcess::TerminateProc(ServerHandle, true);
		FPlatformProcess::CloseProc(ServerHandle);
		UE_LOG(LogTemp, Log, TEXT("kill"));
	}
}

void UGuidanceNetworkHandler::PostToServer(FString Content)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetContentAsString(Content);
	Request->SetURL(FString::Printf(TEXT("http://127.0.0.1:%d/v1/telemetry"), ServerPort));
	Request->OnProcessRequestComplete().BindUObject(this, &UGuidanceNetworkHandler::OnProcessRequestComplete);
	Request->ProcessRequest();
}

void UGuidanceNetworkHandler::OnProcessRequestComplete(FHttpRequestPtr Request, FHttpResponsePtr Response, bool Connected)
{
	if (!Connected)
	{
		switch (Request->GetStatus()) {
		case EHttpRequestStatus::Failed:
			UE_LOG(LogTemp, Error, TEXT("Connection failed."));
			break;
		default:
			UE_LOG(LogTemp, Error, TEXT("Request failed, response status %d."), Request->GetStatus());
		}
		return;
	}

	FString Content = Response->GetContentAsString();
	GuianceResponseReceived.Broadcast(ParseResponse(Content));
}

FGuidanceTickResponse UGuidanceNetworkHandler::ParseResponse(FString Content)
{
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Content);
	TSharedPtr<FJsonObject> Json;

	if (!FJsonSerializer::Deserialize(Reader, Json))
	{
		UE_LOG(LogTemp, Log, TEXT("failed"));

		return FGuidanceTickResponse();
	}

	if (!GetBoolField(Json, TEXT("accepted")))
	{
		UE_LOG(LogTemp, Warning, TEXT("not accepted, response seq #%d"), GetIntegerField(Json, TEXT("sequence")));

		return FGuidanceTickResponse();
	}

	FGuidanceTickResponse Response;
	Response.Sequence = GetIntegerField(Json, TEXT("sequence"));
	Response.Intent = ParseIntent(Json->GetObjectField(TEXT("intent")));
	Response.Lostness = ParseLostness(Json->GetObjectField(TEXT("lostness")));
	return Response;
}

FGuidanceIntentState UGuidanceNetworkHandler::ParseIntent(TSharedPtr<FJsonObject> Json)
{
	if (!Json.IsValid())
	{
		return FGuidanceIntentState();
	}

	FGuidanceIntentState State;

	FString Mode = Json->GetStringField(TEXT("mode"));
	if (Mode == TEXT("EXPLORING"))
	{
		State.Mode = EGuidanceIntentMode::Exploring;
	}
	else if (Mode == TEXT("COMMITTED"))
	{
		State.Mode = EGuidanceIntentMode::Committed;
	}

	State.GoalId = GetStringField(Json, TEXT("goal_id"));
	State.GoalEpoch = GetIntegerField(Json, TEXT("goal_epoch"));
	State.bHasGoalId = !State.GoalId.IsEmpty();

	return State;
}

FGuidanceLostnessState UGuidanceNetworkHandler::ParseLostness(TSharedPtr<FJsonObject> Json)
{
	if (!Json.IsValid())
	{
		return FGuidanceLostnessState();
	}

	FGuidanceLostnessState State;

	State.bEnabled = GetBoolField(Json, TEXT("enabled"));
	State.GoalId = GetStringField(Json, TEXT("goal_id"));
	State.bHasGoalId = !State.GoalId.IsEmpty();
	State.GoalEpoch = GetIntegerField(Json, TEXT("goal_epoch"));
	State.LostScore = GetNumberField(Json, TEXT("lost_score"));
	State.bIsLost = GetBoolField(Json, TEXT("is_lost"));
	State.bInGracePeriod = GetBoolField(Json, TEXT("in_grace_period"));
	State.Reason = GetStringField(Json, TEXT("reason"));
	State.bHasReason = !State.Reason.IsEmpty();

	return State;
}

TSharedPtr<FJsonObject> UGuidanceNetworkHandler::GetObjectField(TSharedPtr<FJsonObject> Json, FStringView FieldName)
{
	TSharedPtr<FJsonValue> Value = Json->TryGetField(FieldName);
	return (Value.IsValid() && Value->Type != EJson::Null) ? Value->AsObject() : TSharedPtr<FJsonObject>();
}

FString UGuidanceNetworkHandler::GetStringField(TSharedPtr<FJsonObject> Json, FStringView FieldName, FString Default)
{
	TSharedPtr<FJsonValue> Value = Json->TryGetField(FieldName);
	return (Value.IsValid() && Value->Type != EJson::Null) ? Value->AsString() : Default;
}

bool UGuidanceNetworkHandler::GetBoolField(TSharedPtr<FJsonObject> Json, FStringView FieldName, bool Default)
{
	TSharedPtr<FJsonValue> Value = Json->TryGetField(FieldName);
	return (Value.IsValid() && Value->Type != EJson::Null) ? Value->AsBool() : Default;
}

int32 UGuidanceNetworkHandler::GetIntegerField(TSharedPtr<FJsonObject> Json, FStringView FieldName, int32 Default)
{
	TSharedPtr<FJsonValue> Value = Json->TryGetField(FieldName);
	return (Value.IsValid() && Value->Type != EJson::Null) ? int32(Value->AsNumber()) : Default;
}

double UGuidanceNetworkHandler::GetNumberField(TSharedPtr<FJsonObject> Json, FStringView FieldName, double Default)
{
	TSharedPtr<FJsonValue> Value = Json->TryGetField(FieldName);
	return (Value.IsValid() && Value->Type != EJson::Null) ? Value->AsNumber() : Default;
}
