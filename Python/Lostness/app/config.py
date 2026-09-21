from dataclasses import dataclass


@dataclass(frozen=True)
class Settings:
    # Lostness 계산에 사용할 과거 시간
    WINDOW_SECONDS: float = 20.0

    # 최소한 이만큼 데이터가 쌓여야 판정 시작
    MIN_WINDOW_SECONDS: float = 6.0

    # 목표 변경 직후 Lost 판정을 막는 시간
    GRACE_SECONDS: float = 5.0

    # Unreal 기본 단위 = cm
    STOP_SPEED_CM_S: float = 10.0

    # 이 정도 속도로 목표까지 거리가 감소하면
    # "정상적으로 진행 중"이라고 보는 임시 기준
    GOOD_PROGRESS_CM_S: float = 100.0

    # 1초 사이 목표 거리 변화가 이 값보다 작으면
    # 의미 없는 오차로 간주
    PROGRESS_STEP_EPS_CM: float = 25.0

    # 같은 Region 재방문 N회면 revisit score = 1
    REVISIT_FULL_COUNT: int = 3

    # Window 동안 이 정도 회전하면 camera scan score = 1
    CAMERA_SCAN_FULL_DEG: float = 720.0

    # Lostness 공식 임시 weight
    W_PROGRESS_FAILURE: float = 0.35
    W_REVISIT: float = 0.20
    W_BACKTRACKING: float = 0.20
    W_HESITATION: float = 0.15
    W_CAMERA_SCAN: float = 0.10

    LOST_THRESHOLD: float = 0.65


SETTINGS = Settings()

# L = 0.35P + 0.20R + 0.20B + 0.15H + 0.10C 현재 공식