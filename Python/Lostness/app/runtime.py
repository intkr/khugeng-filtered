import asyncio

from app.lostness import LostnessEngine
from app.schemas import (
    IntentMode,
    IntentState,
    LostnessResult,
)


class SessionRuntime:
    def __init__(self, session_id: str):
        self.session_id = session_id

        self.lock = asyncio.Lock()

        self.intent = IntentState(
            session_id=session_id,

            based_on_sequence=-1,

            timestamp=0.0,

            mode=IntentMode.EXPLORING,

            goal_id=None,

            goal_epoch=0,
        )

        self.engine = LostnessEngine()

        self.last_telemetry_sequence = -1

        self.latest_result: (
            LostnessResult | None
        ) = None


class RuntimeRegistry:
    def __init__(self):
        self._sessions: dict[
            str,
            SessionRuntime,
        ] = {}

        self._lock = asyncio.Lock()

    async def get(
        self,
        session_id: str,
    ) -> SessionRuntime:

        async with self._lock:
            runtime = self._sessions.get(
                session_id
            )

            if runtime is None:
                runtime = SessionRuntime(
                    session_id
                )

                self._sessions[
                    session_id
                ] = runtime

            return runtime

    async def reset(
        self,
        session_id: str,
    ):
        async with self._lock:
            self._sessions.pop(
                session_id,
                None,
            )


registry = RuntimeRegistry()