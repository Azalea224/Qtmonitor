#pragma once

// Column count for the CPU page's grid of per-processor graphs.
//
// The count is chosen from the space the grid actually has, not from the
// thread count alone: a fixed 8 columns turned 32 threads into 60×300 px
// slivers in a tall window and left an orphan row of 4 under 16 cells on a
// 20-thread machine. Every column count is scored by how far its cells are
// from square, plus a penalty for the empty slots its last row leaves.
//
// QtCore-free on purpose so the tests can drive it with plain numbers.
namespace coregrid {

// How far a layout of `columns` is from ideal; lower is better. Infinity
// when the cells would have no area.
double score(int count, int columns, int width, int height, int spacing);

// The best column count for `count` cells in a width × height area. With a
// `current` count above zero, it is kept unless another beats it by a clear
// margin, so a resize of a few pixels (or a scroll bar coming and going)
// cannot make the grid flip back and forth.
int columnsFor(int count, int width, int height, int spacing, int current = 0);

} // namespace coregrid
