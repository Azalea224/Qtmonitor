#include "coregrid.h"

#include <cmath>
#include <limits>

namespace coregrid {

namespace {

// Square cells read best for a 60-second trace that is also a 0–100 % bar.
constexpr double kTargetAspect = 1.0;
// A whole empty row costs as much as being off square by a factor of e, so
// 4 × 8 beats 3 × 11 with one slot short, and 8 × 4 beats 11 × 3.
constexpr double kEmptyRowPenalty = 1.0;
// How much better a new layout must score before the grid switches to it.
constexpr double kHysteresis = 0.1;

} // namespace

double score(int count, int columns, int width, int height, int spacing)
{
    if (count <= 0 || columns <= 0) {
        return std::numeric_limits<double>::infinity();
    }
    const int rows = (count + columns - 1) / columns;
    const double cellWidth = double(width - (columns - 1) * spacing) / columns;
    const double cellHeight = double(height - (rows - 1) * spacing) / rows;
    if (cellWidth <= 0.0 || cellHeight <= 0.0) {
        return std::numeric_limits<double>::infinity();
    }
    const int empty = rows * columns - count;
    return std::fabs(std::log(cellWidth / cellHeight / kTargetAspect))
        + kEmptyRowPenalty * empty / columns;
}

int columnsFor(int count, int width, int height, int spacing, int current)
{
    if (count <= 0) {
        return 1;
    }
    int best = 1;
    double bestScore = std::numeric_limits<double>::infinity();
    for (int columns = 1; columns <= count; ++columns) {
        const double s = score(count, columns, width, height, spacing);
        if (s < bestScore) {
            bestScore = s;
            best = columns;
        }
    }
    if (bestScore == std::numeric_limits<double>::infinity()) {
        // No area yet (the widget has never been shown): a squarish guess.
        return current > 0 ? current : int(std::ceil(std::sqrt(double(count))));
    }
    if (current > 0 && current <= count
        && score(count, current, width, height, spacing) <= bestScore + kHysteresis) {
        return current;
    }
    return best;
}

} // namespace coregrid
