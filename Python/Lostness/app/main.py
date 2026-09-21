from fastapi import FastAPI
from fastapi.responses import ORJSONResponse

from app.runtime import registry
from app.schemas import (
    GoalChangedEvent,
    IntentMode,
    IntentState,
    IntentUpdateAck,
    RuntimeStateResponse,
    TelemetryFrame,
    TickResponse,
)


app = FastAPI(
    title="Lostness MVP Server",
    default_response_class=ORJSONResponse,
)


@app.get("/health")
async def health():
    return {
        "status": "ok"
    }


# ------------------------------------------------
# A -> Server
# ------------------------------------------------

@app.post(
    "/v1/telemetry",
    response_model=TickResponse,
)
async def telemetry(
    frame: TelemetryFrame,
):
    runtime = await registry.get(
        frame.session_id
    )

    async with runtime.lock:

        # 동일하거나 과거 frame이면
        # 재계산하지 않는다.
        if (
            frame.sequence
            <= runtime.last_telemetry_sequence
        ):
            if runtime.latest_result is None:
                # 최초부터 잘못된 sequence가 온 특수상황
                result = runtime.engine.update(
                    frame,
                    runtime.intent,
                )

                runtime.latest_result = result

            return TickResponse(
                accepted=False,

                sequence=frame.sequence,

                intent=runtime.intent,

                lostness=runtime.latest_result,
            )

        runtime.last_telemetry_sequence = (
            frame.sequence
        )

        result = runtime.engine.update(
            frame,
            runtime.intent,
        )

        runtime.latest_result = result

        return TickResponse(
            accepted=True,

            sequence=frame.sequence,

            intent=runtime.intent,

            lostness=result,
        )


# ------------------------------------------------
# B -> Server
# 일반 Intent 업데이트
# ------------------------------------------------

@app.post(
    "/v1/intent/state",
    response_model=IntentUpdateAck,
)
async def update_intent(
    state: IntentState,
):
    runtime = await registry.get(
        state.session_id
    )

    async with runtime.lock:

        # LLM 비동기 응답이 순서 뒤집혀서
        # 과거 추론 결과가 늦게 도착한 경우 폐기
        if (
            state.based_on_sequence
            < runtime.intent.based_on_sequence
        ):
            return IntentUpdateAck(
                accepted=False,
                current=runtime.intent,
            )

        runtime.intent = state

        runtime.engine.on_intent_state(
            state,
            state.timestamp,
        )

        return IntentUpdateAck(
            accepted=True,
            current=runtime.intent,
        )


# ------------------------------------------------
# B -> Server
# Goal Changed 이벤트
# ------------------------------------------------

@app.post(
    "/v1/intent/goal-changed",
    response_model=IntentUpdateAck,
)
async def goal_changed(
    event: GoalChangedEvent,
):
    runtime = await registry.get(
        event.session_id
    )

    async with runtime.lock:

        # 오래된 LLM 응답이면 폐기
        if (
            event.based_on_sequence
            < runtime.intent.based_on_sequence
        ):
            return IntentUpdateAck(
                accepted=False,
                current=runtime.intent,
            )

        new_state = IntentState(
            session_id=event.session_id,

            based_on_sequence=(
                event.based_on_sequence
            ),

            timestamp=event.timestamp,

            mode=IntentMode.COMMITTED,

            goal_id=event.new_goal_id,

            goal_epoch=event.goal_epoch,
        )

        runtime.intent = new_state

        # Goal window를 즉시 reset
        runtime.engine.on_intent_state(
            new_state,
            event.timestamp,
        )

        return IntentUpdateAck(
            accepted=True,
            current=runtime.intent,
        )


# ------------------------------------------------
# 디버그 상태 확인
# ------------------------------------------------

@app.get(
    "/v1/state/{session_id}",
    response_model=RuntimeStateResponse,
)
async def get_state(
    session_id: str,
):
    runtime = await registry.get(
        session_id
    )

    async with runtime.lock:
        return RuntimeStateResponse(
            session_id=session_id,

            last_telemetry_sequence=(
                runtime.last_telemetry_sequence
            ),

            intent=runtime.intent,

            lostness=runtime.latest_result,
        )


# ------------------------------------------------
# 세션 초기화
# ------------------------------------------------

@app.post(
    "/v1/session/{session_id}/reset"
)
async def reset_session(
    session_id: str,
):
    await registry.reset(session_id)

    return {
        "status": "reset",
        "session_id": session_id,
    }