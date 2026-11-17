// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/GuidanceNetworkHandler.h"

void UGuidanceNetworkHandler::StartServer()
{
	FString URL = TEXT("uvicorn");
	FString Parameters = TEXT("app.main:app --host 127.0.0.1 --port 8003 --reload");
	const FString ServerDirectory = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::ProjectDir(), TEXT("Python/model_server")));

	ServerHandle = FPlatformProcess::CreateProc(*URL, *Parameters, true, true, true, nullptr, 0, *ServerDirectory, nullptr);
	
	if (ServerHandle.IsValid())
	{
		WaitUntilServerIsReady();
	}
	else
	{
		UE_LOG(LogTemp, Log, TEXT("server failed to start"));
	}
}

void UGuidanceNetworkHandler::WaitUntilServerIsReady()
{
	ServerStatus = EServerStatus::Waiting;
	RemainingAttempts = 5;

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
	Request->SetVerb(TEXT("POST"));
	Request->SetURL(TEXT("http://127.0.0.1:8003/health"));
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

	switch (Request->GetStatus())
	{
	case EHttpRequestStatus::Succeeded:
		SetServerStatusAndStopTimer(EServerStatus::Success);
		UE_LOG(LogTemp, Log, TEXT("server started and running on 127.0.0.1:8003"));

	default:
		RemainingAttempts--;
		if (RemainingAttempts == 0)
		{
			SetServerStatusAndStopTimer(EServerStatus::Failure);
			StopServer();
			UE_LOG(LogTemp, Log, TEXT("server started, but is not healthy - killing process"));
		}
	}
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
	Request->SetURL(TEXT("http://127.0.0.1:8003/v1/telemetry"));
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
	UE_LOG(LogTemp, Log, TEXT("%s"), *Content);
}
