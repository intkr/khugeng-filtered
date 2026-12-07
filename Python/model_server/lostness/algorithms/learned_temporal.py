from .learned_model import LearnedModelAlgorithm


class LearnedTemporalAlgorithm(LearnedModelAlgorithm):
    """Nonlinear Random Forest classifier over consecutive past feature windows."""

    expected_methods = ("temporal_forest",)
