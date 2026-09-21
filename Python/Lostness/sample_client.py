import asyncio

import httpx


BASE_URL = "http://127.0.0.1:8000"


async def send_telemetry(
    client: httpx.AsyncClient,
    sequence: int,
    timestamp: float,
    tower_distance: float,
    ruins_distance: float,
    region: str,
    speed: float,
    yaw: float,
):
    payload = {
        "session_id": "demo",

        "sequence": sequence,
        "timestamp": timestamp,

        "position": {
            "x": sequence * 100.0,
            "y": 0.0,
            "z": 0.0,
        },

        "speed_cm_s": speed,

        "camera_yaw": yaw,
        "camera_pitch": 0.0,

        "region_id": region,

        "poi_nav_distance_cm": {
            "Tower": tower_distance,
            "Ruins": ruins_distance,
        },
    }

    response = await client.post(
        f"{BASE_URL}/v1/telemetry",
        json=payload,
    )

    data = response.json()

    lostness = data["lostness"]

    print(
        f"[{sequence:02d}] "
        f"goal={lostness['goal_id']} "
        f"score={lostness['lost_score']:.3f} "
        f"lost={lostness['is_lost']} "
        f"reason={lostness['reason']}"
    )


async def main():
    async with httpx.AsyncClient() as client:

        # --------------------------------
        # 1. 처음은 탐험 상태
        # --------------------------------

        await client.post(
            f"{BASE_URL}/v1/intent/state",
            json={
                "session_id": "demo",

                "based_on_sequence": 0,
                "timestamp": 0.0,

                "mode": "EXPLORING",

                "goal_id": None,

                "goal_epoch": 0,
            },
        )

        await send_telemetry(
            client,
            sequence=1,
            timestamp=1.0,

            tower_distance=2000.0,
            ruins_distance=2500.0,

            region="Plaza",

            speed=100.0,
            yaw=0.0,
        )

        # --------------------------------
        # 2. B가 Tower 목표 확정
        # --------------------------------

        await client.post(
            f"{BASE_URL}/v1/intent/state",
            json={
                "session_id": "demo",

                "based_on_sequence": 1,
                "timestamp": 1.0,

                "mode": "COMMITTED",

                "goal_id": "Tower",

                "goal_epoch": 1,
            },
        )

        # --------------------------------
        # 3. 정상 진행
        # --------------------------------

        tower_distance = 1900.0

        for seq in range(2, 10):
            tower_distance -= 120.0

            await send_telemetry(
                client,

                sequence=seq,
                timestamp=float(seq),

                tower_distance=tower_distance,
                ruins_distance=2600.0,

                region=(
                    "RoadA"
                    if seq < 6
                    else "RoadB"
                ),

                speed=150.0,
                yaw=10.0,
            )

        # --------------------------------
        # 4. 일부러 방황
        # --------------------------------

        regions = [
            "Junction",
            "RoadB",
            "Junction",
            "RoadC",
            "Junction",
            "RoadB",
            "Junction",
            "RoadC",
            "Junction",
            "RoadB",
        ]

        for i, region in enumerate(
            regions,
            start=10,
        ):
            # 점점 Tower에서 멀어짐
            tower_distance += 70.0

            await send_telemetry(
                client,

                sequence=i,
                timestamp=float(i),

                tower_distance=tower_distance,
                ruins_distance=2000.0,

                region=region,

                speed=80.0,

                # 좌우 탐색
                yaw=(
                    120.0
                    if i % 2 == 0
                    else -120.0
                ),
            )

        # --------------------------------
        # 5. B가 목표 변경
        # Tower -> Ruins
        # --------------------------------

        goal_change_response = (
            await client.post(
                f"{BASE_URL}/v1/intent/goal-changed",
                json={
                    "session_id": "demo",

                    "based_on_sequence": 19,

                    "timestamp": 19.0,

                    "old_goal_id": "Tower",
                    "new_goal_id": "Ruins",

                    "goal_epoch": 2,
                },
            )
        )

        print(
            "\nGOAL CHANGE:",
            goal_change_response.json(),
            "\n",
        )

        # --------------------------------
        # 6. 다음 tick부터 Ruins 기준
        # Grace period
        # --------------------------------

        for seq in range(20, 27):
            await send_telemetry(
                client,

                sequence=seq,
                timestamp=float(seq),

                tower_distance=1800.0,

                ruins_distance=(
                    1700.0
                    - (seq - 20) * 120.0
                ),

                region="RuinsRoad",

                speed=150.0,
                yaw=20.0,
            )


if __name__ == "__main__":
    asyncio.run(main())