"""Build the projection for one tile of a camera view with an upper-left image origin."""
import numpy as np


def tile_projection(view_projection, column, row, tiles_per_axis):
    """Return a column-vector projection retaining the parent's clip-space depth and W."""
    if (any(type(value) is not int for value in (column, row, tiles_per_axis))
            or not 0 <= column < tiles_per_axis or not 0 <= row < tiles_per_axis):
        raise ValueError("Expected integer tile coordinates inside the grid")
    source = np.asarray(view_projection, dtype=float)
    if source.shape != (4, 4) or not np.isfinite(source).all():
        raise ValueError("Expected a finite 4 by 4 view-projection matrix")
    result = source.copy()
    result[0] = tiles_per_axis * source[0] + (tiles_per_axis - 2 * column - 1) * source[3]
    result[1] = tiles_per_axis * source[1] + (2 * row + 1 - tiles_per_axis) * source[3]
    return result
