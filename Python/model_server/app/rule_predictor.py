# 규칙 기반 Intent 예측 (RQ1에서 RF와 비교용). IntentPredictor와 같은 predict(features: dict) -> str
# 임계값은 intent_rule_config.json에만 둔다 (파일럿 보정 시 코드 수정 없이 파일만 바꿈).
#
# 출력은 세션 mode 값(COMMITTED / EXPLORING)을 그대로 쓴다. EXPLORING = 의도적 배회.
# 디바운스 카운터는 세션 단위 상태다. main의 predictor는 모든 세션이 공유하므로
# Session이 for_session()으로 자기 인스턴스를 받아 보관하고, change_goal()에서 reset()을 호출한다.

from pathlib import Path
import json, math

from .features import SPEC

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_CONFIG = ROOT / "intent_rule_config.json"

COMMITTED, EXPLORING = SPEC["labels"]
assert (COMMITTED, EXPLORING) == ("COMMITTED", "EXPLORING"), SPEC["labels"]

# 섹션 → 키 → 타입 ("float"는 int도 허용, bool은 둘 다 거부)
CONFIG_SCHEMA = {
    "explore": {
        "other_poi_approach_min_cm_s": "float",
        "path_straightness_min": "float",
        "stop_ratio_max": "float",
        "veto_yaw_reversal_min": "int",
        "veto_revisit_min": "int",
        "enter_consecutive_ticks": "int",
        "exit_consecutive_ticks": "int",
    },
    "progress": {
        "progress_rate_min_cm_s": "float",
        "backtrack_ratio_max": "float",
    },
}


class RuleConfigError(ValueError):
    pass


def validate_rule_config(cfg, source: str = "<config>") -> dict:
    if not isinstance(cfg, dict):
        raise RuleConfigError(f"{source}: 최상위는 object여야 합니다")
    for section, keys in CONFIG_SCHEMA.items():
        sec = cfg.get(section)
        if not isinstance(sec, dict):
            raise RuleConfigError(f"{source}: '{section}' 섹션이 없거나 object가 아닙니다")
        for key, kind in keys.items():
            path = f"{section}.{key}"
            if key not in sec:
                raise RuleConfigError(f"{source}: '{path}' 값이 없습니다")
            v = sec[key]
            ok = (not isinstance(v, bool)) and (
                isinstance(v, int) if kind == "int" else isinstance(v, (int, float)) and math.isfinite(v))
            if not ok:
                raise RuleConfigError(f"{source}: '{path}'는 {kind}여야 합니다: {v!r}")
    for key in ("enter_consecutive_ticks", "exit_consecutive_ticks"):
        if cfg["explore"][key] < 1:
            raise RuleConfigError(f"{source}: 'explore.{key}'는 1 이상이어야 합니다")
    return cfg


def load_rule_config(path: Path | str = DEFAULT_CONFIG) -> dict:
    path = Path(path)
    try:
        cfg = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        raise RuleConfigError(f"규칙 설정 파일이 없습니다: {path}") from None
    except json.JSONDecodeError as e:
        raise RuleConfigError(f"{path}: JSON 형식 오류: {e}") from None
    return validate_rule_config(cfg, str(path))


def _get(features: dict, name: str) -> float:
    """이름으로 피처를 읽는다. 누락·None·NaN은 0.0 (compute_features와 같은 규칙)."""
    v = features.get(name)
    if v is None:
        return 0.0
    v = float(v)
    return 0.0 if math.isnan(v) else v


class RuleBasedPredictor:
    def __init__(self, config_path: Path | str = DEFAULT_CONFIG, config: dict | None = None):
        cfg = validate_rule_config(config) if config is not None else load_rule_config(config_path)
        self.explore_cfg = cfg["explore"]
        self.progress_cfg = cfg["progress"]
        self.exploring = False                       # 현재 디바운스된 판정
        self.enter_ticks = 0                         # COMMITTED 중 1·2번 조건을 연속으로 통과한 tick 수
        self.exit_ticks = 0                          # EXPLORING 중 1·2번 조건을 연속으로 못 통과한 tick 수

    # ---- 세션 상태 ----
    def for_session(self) -> "RuleBasedPredictor":
        """설정을 공유하고 카운터만 새로 가진 인스턴스 (세션마다 1개)."""
        return RuleBasedPredictor(config={"explore": self.explore_cfg, "progress": self.progress_cfg})

    def reset(self):
        self.exploring = False
        self.enter_ticks = self.exit_ticks = 0

    # ---- 판정 ----
    def _explore_conditions(self, f: dict) -> list[bool]:
        c = self.explore_cfg
        return [
            _get(f, "other_poi_approach_rate") >= c["other_poi_approach_min_cm_s"],
            _get(f, "path_straightness") >= c["path_straightness_min"],
            _get(f, "stop_ratio") <= c["stop_ratio_max"],
        ]

    def _vetoed(self, f: dict) -> bool:
        c = self.explore_cfg
        return (_get(f, "yaw_reversal_count") >= c["veto_yaw_reversal_min"]
                or _get(f, "revisit_count") >= c["veto_revisit_min"])

    def is_explore_candidate(self, f: dict) -> bool:
        """결정 리스트 1번(배회 후보) AND NOT 2번(거부권)."""
        return all(self._explore_conditions(f)) and not self._vetoed(f)

    def predict(self, features: dict, now: float | None = None, goal_distance_cm: float | None = None,
                nearest_poi_nav_distance_cm: float | None = None) -> str:   # 인터페이스 통일용 (미사용)
        # 결정 리스트 (위에서부터 순서대로):
        #   1. 배회 후보   2. 거부권(veto)이면 1번 취소   3. 목표 진행   4. 기본값 COMMITTED
        # 우선순위: 1·2를 통과하면 3번 목표 진행 조건보다 배회가 우선한다.
        #   3번은 배회 후보가 없을 때만 의미가 있다.
        # 디바운스: 진입은 enter_consecutive_ticks, 해제는 exit_consecutive_ticks tick 연속 필요.
        #   해제 직후 Lostness가 grace·warm-up부터 다시 시작하므로 한 tick 흔들림으로 풀리지 않게 한다.
        c = self.explore_cfg
        if self.is_explore_candidate(features):
            self.exit_ticks = 0
            if not self.exploring:
                self.enter_ticks += 1
                if self.enter_ticks >= c["enter_consecutive_ticks"]:
                    self.exploring, self.enter_ticks = True, 0
        else:
            self.enter_ticks = 0
            if self.exploring:
                self.exit_ticks += 1
                if self.exit_ticks >= c["exit_consecutive_ticks"]:
                    self.exploring, self.exit_ticks = False, 0
        if self.exploring:
            return EXPLORING

        p = self.progress_cfg
        if (_get(features, "progress_rate") > p["progress_rate_min_cm_s"]
                and _get(features, "backtrack_ratio") <= p["backtrack_ratio_max"]):
            return COMMITTED                         # 3. 목표 진행
        return COMMITTED                             # 4. 기본값: 길 잃음 판단은 Lostness(C)의 몫

    def score(self, features: dict) -> float:
        """배회 점수 0~1 (AUC 비교용, 디바운스 상태와 무관). 거부권이면 0, 아니면 1번 조건 통과 비율."""
        if self._vetoed(features):
            return 0.0
        conds = self._explore_conditions(features)
        return sum(conds) / len(conds)
