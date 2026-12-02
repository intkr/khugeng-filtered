from .learned_model import LearnedModelAlgorithm


class LearnedWeightedAlgorithm(LearnedModelAlgorithm):
    """Hybrid RMS formula with data-fitted nonnegative normalized weights."""

    expected_methods = ("weights",)
