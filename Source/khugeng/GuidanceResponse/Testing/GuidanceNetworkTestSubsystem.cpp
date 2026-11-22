#include "GuidanceNetworkTestSubsystem.h"

#include "Engine/World.h"

#include "Guidance/GuidanceSubsystem.h"
#if PLATFORM_WINDOWS && WITH_EDITOR
#include "GuidanceResponseDebugDisplay.h"

#include "Async/Async.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Windows/WindowsHWrapper.h"
THIRD_PARTY_INCLUDES_START
#include <winhttp.h>
THIRD_PARTY_INCLUDES_END
#pragma comment(lib, "winhttp.lib")

DEFINE_LOG_CATEGORY_STATIC(LogGuidanceNetworkTest, Log, All);

namespace
{
	constexpr double SampleInterval2 = 1.0;
	constexpr double StartupTimeout = 15.0;
	constexpr int32 HttpTimeoutMs = 2000;
	constexpr int32 MaxResponseBytes = 64 * 1024;

	TWeakObjectPtr<UGuidanceNetworkTestSubsystem> ActiveHarness;

	// Runs on a worker thread. Captures only request data, so a late reply cannot touch a stopped PIE world.
	FGuidanceTelemetryReply SendLoopbackRequest(
		int32 Port, const TCHAR* Path, FString Body, FString SessionId = {}, int64 Sequence = 0)
	{
		FGuidanceTelemetryReply Reply;
		Reply.SessionId = MoveTemp(SessionId);
		Reply.RequestSequence = Sequence;

		HINTERNET Session = WinHttpOpen(L"GuidanceNetworkTest", WINHTTP_ACCESS_TYPE_NO_PROXY,
			WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		if (!Session)
		{
			return Reply;
		}
		ON_SCOPE_EXIT { WinHttpCloseHandle(Session); };
		WinHttpSetTimeouts(Session, HttpTimeoutMs, HttpTimeoutMs, HttpTimeoutMs, HttpTimeoutMs);

		HINTERNET Connection = WinHttpConnect(Session, L"127.0.0.1", static_cast<INTERNET_PORT>(Port), 0);
		if (!Connection)
		{
			return Reply;
		}
		ON_SCOPE_EXIT { WinHttpCloseHandle(Connection); };

		const bool bPost = !Body.IsEmpty();
		HINTERNET Request = WinHttpOpenRequest(Connection, bPost ? L"POST" : L"GET", Path,
			nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
		if (!Request)
		{
			return Reply;
		}
		ON_SCOPE_EXIT { WinHttpCloseHandle(Request); };
		DWORD DisabledFeatures = WINHTTP_DISABLE_REDIRECTS;
		WinHttpSetOption(Request, WINHTTP_OPTION_DISABLE_FEATURE, &DisabledFeatures, sizeof(DisabledFeatures));

		const FTCHARToUTF8 Payload(*Body);
		const wchar_t* Headers = bPost ? L"Content-Type: application/json\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS;
		void* RequestData = bPost ? const_cast<ANSICHAR*>(Payload.Get()) : WINHTTP_NO_REQUEST_DATA;
		const DWORD RequestBytes = bPost ? Payload.Length() : 0;
		if (!WinHttpSendRequest(Request, Headers, bPost ? DWORD(-1) : 0,
			RequestData, RequestBytes, RequestBytes, 0) || !WinHttpReceiveResponse(Request, nullptr))
		{
			return Reply;
		}

		DWORD Status = 0;
		DWORD StatusSize = sizeof(Status);
		if (!WinHttpQueryHeaders(Request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
			WINHTTP_HEADER_NAME_BY_INDEX, &Status, &StatusSize, WINHTTP_NO_HEADER_INDEX))
		{
			return Reply;
		}

		TArray<ANSICHAR> Bytes;
		ANSICHAR Buffer[4096];
		for (;;)
		{
			DWORD Read = 0;
			if (!WinHttpReadData(Request, Buffer, sizeof(Buffer), &Read) ||
				Bytes.Num() + static_cast<int32>(Read) > MaxResponseBytes)
			{
				return Reply;
			}
			if (Read == 0)
			{
				break;
			}
			Bytes.Append(Buffer, static_cast<int32>(Read));
		}

		if (!Bytes.IsEmpty())
		{
			const FUTF8ToTCHAR Decoded(Bytes.GetData(), Bytes.Num());
			Reply.Body = FString(Decoded.Length(), Decoded.Get());
		}
		Reply.HttpStatusCode = static_cast<int32>(Status);
		return Reply;
	}

	FString MakeSampleBody(const FString& SessionId, int64 Sequence, double Timestamp, const APawn& Pawn)
	{
		const FVector Position = Pawn.GetActorLocation();
		const FVector Velocity = Pawn.GetVelocity();
		const FRotator View = Pawn.GetViewRotation();
		const double MockGoalDistance = FMath::Max(1000.0, 100000.0 - static_cast<double>(Sequence) * 150.0);
		// The GUID and fixed labels need no JSON escaping. The POI and distance are test fixtures.
		return FString::Printf(
			TEXT("{\"session_id\":\"%s\",\"sequence\":%lld,\"timestamp\":%.6f,")
			TEXT("\"position\":{\"x\":%.6f,\"y\":%.6f,\"z\":%.6f},")
			TEXT("\"velocity_cm_s\":{\"x\":%.6f,\"y\":%.6f,\"z\":%.6f},")
			TEXT("\"camera_yaw\":%.6f,\"camera_pitch\":%.6f,")
			TEXT("\"region_id\":\"NetworkTestRegion\",\"poi_nav_distance_cm\":{\"NetworkTestGoal\":%.6f}}"),
			*SessionId, static_cast<long long>(Sequence), Timestamp, Position.X, Position.Y, Position.Z,
			Velocity.X, Velocity.Y, Velocity.Z, View.Yaw, View.Pitch, MockGoalDistance);
	}
}
#endif

bool UGuidanceNetworkTestSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if PLATFORM_WINDOWS && WITH_EDITOR
	const UWorld* World = Cast<UWorld>(Outer);
	return Super::ShouldCreateSubsystem(Outer) && World && !IsRunningDedicatedServer() &&
		(World->WorldType == EWorldType::PIE ||
			(World->WorldType == EWorldType::Game && FParse::Param(FCommandLine::Get(), TEXT("GuidanceNetworkTest"))));
#else
	return false;
#endif
}

void UGuidanceNetworkTestSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
#if PLATFORM_WINDOWS && WITH_EDITOR
	if (InWorld.GetNetMode() == NM_DedicatedServer || ActiveHarness.IsValid())
	{
		return;
	}

	FParse::Value(FCommandLine::Get(), TEXT("GuidanceTestPort="), Port);
	if (Port < 1 || Port > 65535)
	{
		UE_LOG(LogGuidanceNetworkTest, Error, TEXT("GuidanceTestPort must be between 1 and 65535."));
		return;
	}
	ActiveHarness = this;
	bExitAfterSmokeTest = InWorld.WorldType == EWorldType::Game &&
		FParse::Param(FCommandLine::Get(), TEXT("GuidanceNetworkSmoke"));
	SessionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	Processor.BeginSession(SessionId);
	Phase = EPhase::CheckingServer;
	FGuidanceResponseDebugDisplay::Show(TEXT("Waiting for Python and the first validated response..."));
	CheckServer(FPlatformTime::Seconds());
#endif
}

void UGuidanceNetworkTestSubsystem::Deinitialize()
{
#if PLATFORM_WINDOWS && WITH_EDITOR
	Phase = EPhase::Stopped;
	if (OwnedServer.IsValid())
	{
		FPlatformProcess::TerminateProc(OwnedServer);
		FPlatformProcess::CloseProc(OwnedServer);
	}
	if (ActiveHarness.Get() == this)
	{
		FGuidanceResponseDebugDisplay::Clear();
		ActiveHarness.Reset();
	}
#endif
	Super::Deinitialize();
}

TStatId UGuidanceNetworkTestSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGuidanceNetworkTestSubsystem, STATGROUP_Tickables);
}

void UGuidanceNetworkTestSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
#if PLATFORM_WINDOWS && WITH_EDITOR
	if (Phase == EPhase::Stopped)
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	if (PendingRequest.IsValid())
	{
		if (PendingRequest.IsReady())
		{
			HandleReply(PendingRequest.Get(), Now);
			PendingRequest.Reset();
		}
		return;
	}
	if (Now < NextAction)
	{
		return;
	}
	if (Phase == EPhase::CheckingServer)
	{
		CheckServer(Now);
	}
	else
	{
		SendSample(Now);
	}
#endif
}

#if PLATFORM_WINDOWS && WITH_EDITOR
void UGuidanceNetworkTestSubsystem::CheckServer(double Now)
{
	if (bTriedLaunch && (Now >= StartDeadline || !FPlatformProcess::IsProcRunning(OwnedServer)))
	{
		UE_LOG(LogGuidanceNetworkTest, Error, TEXT("Python server did not become ready on port %d. Check Python and server dependencies."), Port);
		FGuidanceResponseDebugDisplay::Show(TEXT("Python was not ready. See LogGuidanceNetworkTest."));
		Phase = EPhase::Stopped;
		return;
	}
	PendingRequest = Async(EAsyncExecution::ThreadPool, [TestPort = Port]
	{
		return SendLoopbackRequest(TestPort, TEXT("/health"), {});
	});
}

bool UGuidanceNetworkTestSubsystem::StartServer()
{
	UE_LOG(LogGuidanceNetworkTest, Log, TEXT("Attempting server boot"));

	const FString ServerDirectory = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::ProjectDir(), TEXT("Python/model_server")));
	FString PythonExecutable;
	if (!FParse::Value(FCommandLine::Get(), TEXT("GuidanceTestPython="), PythonExecutable))
	{
		PythonExecutable = TEXT("python.exe");
	}

	// Run the real API and Lostness runtime using the server's built-in rule predictor.
	const FString Args = FString::Printf(
		TEXT("-B -c \"import os; os.environ['INTENT_SOURCE']='model'; os.environ['INTENT_MODEL']='rule'; ")
		TEXT("import uvicorn; uvicorn.run('app.main:app', host='127.0.0.1', port=%d, log_level='warning')\""), Port);
	OwnedServer = FPlatformProcess::CreateProc(*PythonExecutable, *Args,
		false, true, true, nullptr, 0, *ServerDirectory, nullptr);
	if (!OwnedServer.IsValid())
	{
		UE_LOG(LogGuidanceNetworkTest, Error, TEXT("Could not launch %s. Set -GuidanceTestPython to the Python executable."), *PythonExecutable);
		return false;
	}
	UE_LOG(LogGuidanceNetworkTest, Display, TEXT("Started Python server on 127.0.0.1:%d."), Port);
	return true;
}

void UGuidanceNetworkTestSubsystem::HandleReply(FGuidanceTelemetryReply Reply, double Now)
{
	if (Phase == EPhase::CheckingServer)
	{
		if (Reply.HttpStatusCode == 200 && Reply.Body.Contains(TEXT("\"status\":\"ok\"")))
		{
			Phase = EPhase::SendingTelemetry;
			NextAction = Now;
			UE_LOG(LogGuidanceNetworkTest, Display, TEXT("Python ready. Telemetry session %s."), *SessionId);
		}
		else
		{
			if (!bTriedLaunch)
			{
				bTriedLaunch = true;
				if (!StartServer())
				{
					FGuidanceResponseDebugDisplay::Show(TEXT("Python could not start. See LogGuidanceNetworkTest."));
					Phase = EPhase::Stopped;
					return;
				}
				StartDeadline = FPlatformTime::Seconds() + StartupTimeout;
			}
			NextAction = Now + 0.25;
		}
		return;
	}

	FGuidanceTickResponse Result;
	const bool bUpdated = Processor.TryProcessReply(Reply, Result);
	if (bDuplicatePending)
	{
		const bool bServerRejected = Reply.HttpStatusCode == 200 &&
			Reply.Body.Contains(TEXT("\"accepted\":false"));
		if (bServerRejected && !bUpdated)
		{
			bDuplicatePassed = true;
			UE_LOG(LogGuidanceNetworkTest, Display, TEXT("Duplicate probe passed for sequence %lld."), Reply.RequestSequence);
		}
		else
		{
			UE_LOG(LogGuidanceNetworkTest, Warning, TEXT("Duplicate probe failed for sequence %lld (HTTP %d): %s"),
				Reply.RequestSequence, Reply.HttpStatusCode, *Reply.Body);
		}
		bDuplicatePending = false;
		DuplicateBody.Reset();
		return;
	}
	if (!bUpdated)
	{
		UE_LOG(LogGuidanceNetworkTest, Warning, TEXT("Reply discarded for sequence %lld (HTTP %d): %s"),
			Reply.RequestSequence, Reply.HttpStatusCode, *Reply.Body);
		return;
	}

	UGuidanceSubsystem* GuidanceSubsystem = GetWorld()->GetSubsystem<UGuidanceSubsystem>();
	if (GuidanceSubsystem)
	{
		GuidanceSubsystem->HandleGuideResponse(Result);
	}

	const FString Snapshot = FGuidanceResponseDebugDisplay::FormatSnapshot(Result);
	FGuidanceResponseDebugDisplay::Show(Snapshot);
	UE_LOG(LogGuidanceNetworkTest, Display, TEXT("%s"), *Snapshot.Replace(TEXT("\n"), TEXT(" | ")));
	if (bExitAfterSmokeTest && !bDuplicateAttempted)
	{
		bDuplicateAttempted = true;
		bDuplicatePending = true;
	}
	if (bExitAfterSmokeTest && bDuplicatePassed && Result.Lostness.bEnabled)
	{
		FPlatformMisc::RequestExit(false);
	}
}

void UGuidanceNetworkTestSubsystem::SendSample(double Now)
{
	if (!bExitAfterSmokeTest)
	{
		if (PendingLiveBody.IsEmpty()) return;
		if (SessionId != PendingLiveSessionId)
		{
			SessionId = PendingLiveSessionId;
			Processor.BeginSession(SessionId);
		}
		const int64 Sequence = PendingLiveSequence;
		FString Body = MoveTemp(PendingLiveBody);
		PendingLiveBody.Reset();
		PendingRequest = Async(EAsyncExecution::ThreadPool,
			[TestPort = Port, Id = SessionId, Sequence, Body = MoveTemp(Body)]() mutable
			{
				return SendLoopbackRequest(TestPort, TEXT("/v1/telemetry"), MoveTemp(Body), MoveTemp(Id), Sequence);
			});
		return;
	}
	const APlayerController* Controller = GetWorld()->GetFirstPlayerController();
	const APawn* Pawn = Controller && Controller->IsLocalController() ? Controller->GetPawn() : nullptr;
	if (!Pawn)
	{
		return;
	}

	const int64 Sequence = bDuplicatePending ? NextSequence - 1 : NextSequence++;
	FString Body = bDuplicatePending ? DuplicateBody :
		MakeSampleBody(SessionId, Sequence, GetWorld()->GetTimeSeconds(), *Pawn);
	if (!bDuplicateAttempted)
	{
		DuplicateBody = Body;
	}
	NextAction = Now + SampleInterval2;
	PendingRequest = Async(EAsyncExecution::ThreadPool,
		[TestPort = Port, Id = SessionId, Sequence, Body = MoveTemp(Body)]() mutable
		{
			return SendLoopbackRequest(TestPort, TEXT("/v1/telemetry"), MoveTemp(Body), MoveTemp(Id), Sequence);
		});
}


#endif

void UGuidanceNetworkTestSubsystem::SendSample(const FString& Sample, const FString& SampleSessionId, int64 SampleSequence)
{
#if PLATFORM_WINDOWS && WITH_EDITOR
	if (Phase == EPhase::Stopped || bExitAfterSmokeTest) return;
	// Never overwrite an in-flight future. Slow servers receive the latest frame;
	// CSV keeps all samples and sequence gaps make transport omissions visible.
	PendingLiveBody = Sample;
	PendingLiveSessionId = SampleSessionId;
	PendingLiveSequence = SampleSequence;
#endif
}
