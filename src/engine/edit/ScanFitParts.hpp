#pragma once

#include <QtGlobal>

/// What the parts of ScanFit share: the reference size, the italic threshold and the softness measure.
namespace ScanFitParts {

constexpr int kRef = 256;
// The italic is taken only where it covers the scan fairly well: on a line no
// face covers, one fits a little better by chance.
constexpr double kSlantFits = 0.55;

// How soft strokes show: what is darker than a quarter of the ink against what is darker than three quarters.
template <typename Values>
double softOf(const Values &values, float level)
{
    qsizetype faint = 0, full = 0;
    for (const float v : values) {
        faint += v > level * 0.25f;
        full += v > level * 0.75f;
    }
    return full > 0 ? double(faint) / double(full) : 0.0;
}

}
