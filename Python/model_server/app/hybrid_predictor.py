# Hybrid Intent 예측: RF가 EXPLORING이라고 해도 규칙 기반 차단 조건을 통과해야 배회로 인정한다.
# RF 학습 라벨은 COMMITTED / EXPLORING 2개 (lost는 COMMITTED로 학습됨). 모델은 바꾸지 않고 출력만 보정한다.
#
# 매 tick 판정:
#   1. RF가 COMMITTED                        → 배회 후보 아님 (exit 디바운스 후 COMMITTED)
#   2. RF가 EXPLORING이고 차단 조건 중 하나  → 즉시 COMMITTED (디바운스 없음)
#        절대 차단 (근방 예외 없음):
#          progress_rate_short < 0            5초 전 시점보다 목표에서 멀어짐
#          backtrack_ratio > progress.backtrack_ratio_max
#          마지막 POI 접근 이후 hybrid.poi_timeout_sec 초 이상 경과 (접근 기록이 없으면 차단)
#        배회 부적합 (OR, 목표 근방이면 건너뜀):
#          yaw_reversal_count ≥ explore.veto_yaw_reversal_min
#          revisit_count ≥ explore.veto_revisit_min
#          stop_ratio > explore.stop_ratio_max
#          근방: 목표 POI 경로거리 ≤ hybrid.near_goal_cm
#   3. RF EXPLORING이고 차단되지 않음        → enter 디바운스 후 EXPLORING
#
# 임계값은 intent_rule_config.json에서 읽는다. 배회 부적합 임계값은 explore 섹션을 공유한다.
# 상태(디바운스 카운터, 마지막 POI 접근 시각)는 세션마다 따로 가진다 (for_session).

from pathlib import Path
import math

from .rule_predictor import DEFAULT_CONFIG, load_rule_config, validate_rule_config, RuleConfigError, _get
from .features import SPEC

COMMITTED, EXPLORING = SPEC["labels"]

HYBRID_SCHEMA = {
    "poi_timeout_sec": "float",
    "near_goal_cm": "float",
}


def validate_hybrid_config(cfg, source: str = "<config>") -> dict:
    sec = cfg.get("hybrid")
    if not isinstance(sec, dict):
        raise RuleConfigError(f"{source}: 'hybrid' 섹션이 없거나 object가 아닙니다")
    for key, kind in HYBRID_SCHEMA.items():
        path = f"hybrid.{key}"
        if key not in sec:
            raise RuleConfigError(f"{source}: '{path}' 값이 없습니다")
        v = sec[key]
        ok = (not isinstance(v, bool)) and isinstance(v, (int, float)) and math.isfinite(v)
        if not ok:
            raise RuleConfigError(f"{source}: '{path}'는 {kind}여야 합니다: {v!r}")
    if sec["poi_timeout_sec"] <= 0:
        raise RuleConfigError(f"{source}: 'hybrid.poi_timeout_sec'는 0보다 커야 합니다")
    if sec["near_goal_cm"] < 0:
        raise RuleConfigError(f"{source}: 'hybrid.near_goal_cm'는 0 이상이어야 합니다")
    return sec


class HybridPredictor:
    def __init__(self, rf, config_path: Path | str = DEFAULT_CONFIG, config: dict | None = None):
        """rf: predict(features, now=None, goal_distance_cm=None) -> 'COMMITTED' | 'EXPLORING' 을 가진 객체."""
        cfg = validate_rule_config(config) if config is not None else load_rule_config(config_path)
        self.hybrid_cfg = validate_hybrid_config(cfg, str(config_path))
        self.rf = rf
        self.explore_cfg = cfg["explore"]
        self.progress_cfg = cfg["progress"]
        self.exploring = False
        self.enter_ticks = 0                         # RF가 EXPLORING이고 차단되지 않은 연속 tick 수
        self.exit_ticks = 0                          # 배회 중 RF가 COMMITTED로 본 연속 tick 수
        self.last_poi_ts: float | None = None        # 마지막으로 다른 POI에 접근한 세션 시각(초)

    # ---- 세션 상태 ----
    def for_session(self) -> "HybridPredictor":
        """RF와 설정은 공유하고 상태(카운터, POI 접근 시각)만 새로 가진 인스턴스 (세션마다 1개)."""
        cfg = {"explore": self.explore_cfg, "progress": self.progress_cfg, "hybrid": self.hybrid_cfg}
        return HybridPredictor(self.rf, config=cfg)

    def reset(self):
        """Goal 변경 시 호출. 디바운스 카운터만 비운다. POI 접근 시각은 Goal과 무관한 세션 이력이므로 유지한다."""
        self.exploring = False
        self.enter_ticks = self.exit_ticks = 0

    # ---- 판정 ----
    def _blocked(self, f: dict, now: float, goal_distance_cm: float | None) -> bool:
        c, p, h = self.explore_cfg, self.progress_cfg, self.hybrid_cfg
        # 절대 차단: 목표 근방이어도 예외 없음
        if _get(f, "progress_rate_short") < 0:
            return True
        if _get(f, "backtrack_ratio") > p["backtrack_ratio_max"]:
            return True
        if self.last_poi_ts is None or now - self.last_poi_ts >= h["poi_timeout_sec"]:
            return True
        # 배회 부적합 (OR): 목표 근방이면 이 조건들은 무시한다
        near_goal = goal_distance_cm is not None and goal_distance_cm <= h["near_goal_cm"]
        if near_goal:
            return False
        return (_get(f, "yaw_reversal_count") >= c["veto_yaw_reversal_min"]
                or _get(f, "revisit_count") >= c["veto_revisit_min"]
                or _get(f, "stop_ratio") > c["stop_ratio_max"])

    def predict(self, features: dict, now: float | None = None, goal_distance_cm: float | None = None) -> str:
        if now is None:
            raise ValueError("HybridPredictor.predict에는 now(세션 시각, 초)가 필요합니다")
        poi_approach = _get(features, "other_poi_approach_rate") >= self.explore_cfg["other_poi_approach_min_cm_s"]
        if poi_approach:
            self.last_poi_ts = now                   # 시간 제한은 접근이 있을 때마다 리셋된다

        rf_exploring = self.rf.predict(features) == EXPLORING
        if not rf_exploring:
            self.enter_ticks = 0
            if self.exploring:
                self.exit_ticks += 1
                if self.exit_ticks >= self.explore_cfg["exit_consecutive_ticks"]:
                    self.exploring, self.exit_ticks = False, 0
        elif self._blocked(features, now, goal_distance_cm):
            self.exploring, self.enter_ticks, self.exit_ticks = False, 0, 0   # 차단은 즉시 COMMITTED
        else:
            self.exit_ticks = 0
            if not self.exploring:
                self.enter_ticks += 1
                if self.enter_ticks >= self.explore_cfg["enter_consecutive_ticks"]:
                    self.exploring, self.enter_ticks = True, 0
        return EXPLORING if self.exploring else COMMITTED
