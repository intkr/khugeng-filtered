# Hybrid Intent 예측: RF가 EXPLORING이라고 해도 차단 조건 중 하나라도 걸리면 COMMITTED로 바꾼다.
# RF 학습 라벨은 COMMITTED / EXPLORING 2개 (lost는 COMMITTED로 학습됨). 모델은 바꾸지 않고 출력만 보정한다.
#
# 매 tick 판정:
#   1. RF가 COMMITTED                          → 배회 후보 아님 (exit 디바운스 후 COMMITTED)
#   2. RF가 EXPLORING이고 차단 조건 중 하나    → 즉시 COMMITTED (디바운스 없음)
#        근방 예외: nearest_poi_nav_distance_cm ≤ hybrid.near_goal_cm 이면 차단 조건을 모두 무시
#        차단 조건 (OR):
#          progress_rate_short < 0
#          yaw_reversal_count ≥ explore.veto_yaw_reversal_min
#          stop_ratio > explore.stop_ratio_max
#          no_progress_sec ≥ hybrid.no_progress_max_sec
#          heading_change_deg ≥ hybrid.heading_change_max_deg
#   3. RF EXPLORING이고 차단되지 않음          → enter 디바운스 후 EXPLORING
#
# 임계값은 intent_rule_config.json에서 읽는다. 배회 부적합 임계값은 explore 섹션을 공유한다.
# 상태(디바운스 카운터)는 세션마다 따로 가진다 (for_session).
# now, goal_distance_cm은 다른 predictor와 인터페이스를 맞추기 위해 받지만 판정에는 쓰지 않는다.

from pathlib import Path
import math

from .rule_predictor import DEFAULT_CONFIG, load_rule_config, validate_rule_config, RuleConfigError, _get
from .features import SPEC

COMMITTED, EXPLORING = SPEC["labels"]

HYBRID_SCHEMA = {
    "near_goal_cm": "float",
    "no_progress_max_sec": "float",
    "heading_change_max_deg": "float",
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
    if sec["near_goal_cm"] < 0:
        raise RuleConfigError(f"{source}: 'hybrid.near_goal_cm'는 0 이상이어야 합니다")
    if sec["no_progress_max_sec"] <= 0:
        raise RuleConfigError(f"{source}: 'hybrid.no_progress_max_sec'는 0보다 커야 합니다")
    if sec["heading_change_max_deg"] <= 0:
        raise RuleConfigError(f"{source}: 'hybrid.heading_change_max_deg'는 0보다 커야 합니다")
    return sec


class HybridPredictor:
    def __init__(self, rf, config_path: Path | str = DEFAULT_CONFIG, config: dict | None = None):
        """rf: predict(features) -> 'COMMITTED' | 'EXPLORING' 을 가진 객체."""
        cfg = validate_rule_config(config) if config is not None else load_rule_config(config_path)
        self.hybrid_cfg = validate_hybrid_config(cfg, str(config_path))
        self.rf = rf
        self.explore_cfg = cfg["explore"]
        self.progress_cfg = cfg["progress"]
        self.exploring = False
        self.enter_ticks = 0                         # RF가 EXPLORING이고 차단되지 않은 연속 tick 수
        self.exit_ticks = 0                          # 배회 중 RF가 COMMITTED로 본 연속 tick 수

    # ---- 세션 상태 ----
    def for_session(self) -> "HybridPredictor":
        """RF와 설정은 공유하고 상태(디바운스 카운터)만 새로 가진 인스턴스 (세션마다 1개)."""
        cfg = {"explore": self.explore_cfg, "progress": self.progress_cfg, "hybrid": self.hybrid_cfg}
        return HybridPredictor(self.rf, config=cfg)

    def reset(self):
        """Goal 변경 시 호출. 배회 상태와 디바운스 카운터를 비운다."""
        self.exploring = False
        self.enter_ticks = self.exit_ticks = 0

    # ---- 판정 ----
    def _should_commit(self, f: dict, nearest_poi_nav_distance_cm: float | None) -> bool:
        """차단 조건 중 하나라도 걸리면 True (배회 불인정). 가장 가까운 POI가 근방이면 조건을 무시한다."""
        c, h = self.explore_cfg, self.hybrid_cfg
        if nearest_poi_nav_distance_cm is not None and nearest_poi_nav_distance_cm <= h["near_goal_cm"]:
            return False
        return (_get(f, "progress_rate_short") < 0
                or _get(f, "yaw_reversal_count") >= c["veto_yaw_reversal_min"]
                or _get(f, "stop_ratio") > c["stop_ratio_max"]
                or _get(f, "no_progress_sec") >= h["no_progress_max_sec"]
                or _get(f, "heading_change_deg") >= h["heading_change_max_deg"])

    def predict(self, features: dict, now: float | None = None, goal_distance_cm: float | None = None,
                nearest_poi_nav_distance_cm: float | None = None) -> str:
        rf_exploring = self.rf.predict(features) == EXPLORING
        if not rf_exploring:
            self.enter_ticks = 0
            if self.exploring:
                self.exit_ticks += 1
                if self.exit_ticks >= self.explore_cfg["exit_consecutive_ticks"]:
                    self.exploring, self.exit_ticks = False, 0
        elif self._should_commit(features, nearest_poi_nav_distance_cm):
            self.exploring, self.enter_ticks, self.exit_ticks = False, 0, 0   # 차단은 즉시 COMMITTED
        else:
            self.exit_ticks = 0
            if not self.exploring:
                self.enter_ticks += 1
                if self.enter_ticks >= self.explore_cfg["enter_consecutive_ticks"]:
                    self.exploring, self.enter_ticks = True, 0
        return EXPLORING if self.exploring else COMMITTED
