#include "DummyTelemetrySender.h"

void FDummyTelemetrySender::Send(const FGuidanceTelemetryFrame& Frame, FOnComplete OnComplete) const
{
	if (!OnComplete)
	{
		return;
	}

	FGuidanceTelemetryReply Reply;
	Reply.SessionId = Frame.SessionId;
	Reply.RequestSequence = Frame.Sequence;
	Reply.HttpStatusCode = 200;
	Reply.Body = FString::Printf(
		TEXT("{\"accepted\":true,\"sequence\":%lld,")
		TEXT("\"intent\":{\"mode\":\"EXPLORING\",\"goal_id\":null,\"goal_epoch\":0},")
		TEXT("\"lostness\":{\"enabled\":false,\"goal_id\":null,\"goal_epoch\":0,")
		TEXT("\"lost_score\":0.0,\"is_lost\":false,\"in_grace_period\":false,\"reason\":\"exploring\"}}"),
		static_cast<long long>(Frame.Sequence));

	OnComplete(MoveTemp(Reply));
}
