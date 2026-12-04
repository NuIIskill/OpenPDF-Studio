#pragma once

#include <QList>

#include <algorithm>

/// Summary values of a list of measurements.
namespace Statistics {

inline double median(QList<double> values)
{
    if (values.isEmpty()) return 0.0;
    std::sort(values.begin(), values.end());
    return values.at(values.size() / 2);
}

}
