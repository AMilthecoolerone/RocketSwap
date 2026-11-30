"""The saved percentage is relative to the original underglow intensity."""
import math

MAX_BRIGHTNESS = 200.0


def normalize_brightness(value=100.0):
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise ValueError('Choose an underglow brightness between 0% and 200%.')
    return max(0.0, min(MAX_BRIGHTNESS, float(value)))
