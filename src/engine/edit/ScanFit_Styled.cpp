#include "engine/edit/ScanFit.hpp"

#include "engine/edit/ScanFitParts.hpp"

#include <QFontMetricsF>

#include <cmath>

using namespace ScanFitParts;
using ScanLine::Scan;

namespace ScanFit {

// The blur of a scan, found with the weight that fits best on the line the
// face covers best: a line in another face fits any blur badly. A few figures
// fit several about as well, and tell it by how soft their strokes show.
double blurOf(const QList<Scan> &scans, const QList<QStringList> &words, const QList<ScanFont::Line> &lines,
              const QFont &regular, const QFont &bold, qreal scale, bool bySoftness)
{
    int reference = -1;
    double covered = -1.0;
    for (int i = 0; i < scans.size(); ++i) {
        if (!scans.at(i).isValid()) continue;
        for (const QFont *face : { &regular, &bold }) {
            const double c = fitLine(scans.at(i), words.at(i), lines.at(i).text, *face, scale).score;
            if (c > covered) { covered = c; reference = i; }
        }
    }
    double sigma = 0.82;
    if (reference < 0) return sigma;
    const Scan &s = scans.at(reference);
    const double scanned = bySoftness ? softOf(s.dark, 1.0f) : 0.0;
    constexpr double kTried[] = { 0.0, 0.82, 1.41, 2.16 };
    double top = -1.0;
    for (const QFont *face : { &regular, &bold }) {
        double soft[4] = {}, gray[4] = {};
        int at = 0;
        for (int k = 0; k < 4; ++k) {
            gray[k] = fitLine(s, words.at(reference), lines.at(reference).text, *face, scale, false, 1.0, kTried[k],
                              nullptr, 0.82, false, nullptr, nullptr, scanned > 0.0 ? &soft[k] : nullptr).score;
            if (scanned > 0.0 ? soft[k] > 0.0 && soft[k] <= scanned : gray[k] > gray[at]) at = k;
        }
        if (gray[at] <= top) continue;
        top = gray[at];
        sigma = kTried[at];
        // Between two blurs tried, as far as the scan's strokes show softer than under the sharper one.
        if (scanned > 0.0 && at < 3 && soft[at] > 0.0 && soft[at + 1] > scanned) {
            const double share = (scanned - soft[at]) / (soft[at + 1] - soft[at]);
            sigma = std::sqrt(kTried[at] * kTried[at] + share * (kTried[at + 1] * kTried[at + 1] - kTried[at] * kTried[at]));
        }
    }
    return sigma;
}

Weighed weigh(const Scan &s, const QStringList &words, const QString &text, const QFont &regular,
              const QFont &bold, qreal scale, double sigma)
{
    Weighed w;
    QList<double> wordGray[2], wordCover[2];
    double cover[2] { 0.0, 0.0 };
    const QFont *faces[2] = { &regular, &bold };
    for (int b = 0; b < 2; ++b) {
        const ScanFont::Fit fit = fitLine(s, words, text, *faces[b], scale, false, 1.0, sigma,
                                          nullptr, 0.82, false, &wordGray[b]);
        w.gray[b] = fit.score;
        w.size[b] = fit.sizePt;
        cover[b] = fitLine(s, words, text, *faces[b], scale, false, 1.0, -1.0, nullptr, 0.82, false, &wordCover[b]).score;
    }
    // Most text is set regular: bold has to fit clearly better.
    // The gray hardly sees how thick the strokes are, the ink they cover
    // does; bold covers more of any scan, so it has to cover clearly more.
    // Small print thickens most on a scan, so the smaller the line, the more.
    w.bias = 0.04 * qMax(1.0, 12.0 / qMax(1.0, w.size[0]));
    w.margin = w.gray[1] - w.gray[0] + 0.3 * (cover[1] - cover[0]) - w.bias;
    const qsizetype n = wordGray[0].size();
    if (wordGray[1].size() == n && wordCover[0].size() == n && wordCover[1].size() == n)
        for (qsizetype k = 0; k < n; ++k)
            w.words.append(wordGray[1].at(k) - wordGray[0].at(k) + 0.3 * (wordCover[1].at(k) - wordCover[0].at(k)) - w.bias);
    return w;
}

QFont faceOf(const QString &family, bool bold, bool kerned)
{
    QFont font(family);
    font.setPixelSize(kRef);
    font.setBold(bold);
    font.setKerning(kerned);
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setStyleStrategy(QFont::NoFontMerging);
    return font;
}

ScanFont::Fit fitStyled(const Scan &s, const QStringList &words, const QString &text, const QFont &regular,
                        const QFont &bold, qreal scale, double sigma, double nearSize, int weight)
{
    constexpr double kUnclear = 0.15, kAgree = 0.035;
    const Weighed w = weigh(s, words, text, regular, bold, scale, sigma);
    double margin = w.margin;
    bool isBold = margin > 0.0;
    // A line with a few words in the other weight is in the weight most of its words fit.
    const qsizetype parted = s.hinted && words.size() >= 4 ? s.words.size() : 0;
    if (parted && w.words.size() == parted) {
        double heavy = 0.0, light = 0.0;
        for (qsizetype k = 0; k < parted; ++k)
            (w.words.at(k) > 0.0 ? heavy : light) += s.words.at(k).second - s.words.at(k).first + 1;
        // Most text is set regular: bold has to be most of the line clearly.
        isBold = heavy > light * 1.25;
        margin = isBold ? std::abs(margin) : -std::abs(margin);
    }
    // A line found bold only by a little, as small print thickened on a
    // scan, is regular where only that weight gives it the size of the lines nearby.
    const auto agrees = [&](double size) { return size > 0.0 && std::abs(std::log(size / nearSize)) < kAgree; };
    if (isBold && nearSize > 0.0 && margin < kUnclear && agrees(w.size[0]) && !agrees(w.size[1])) {
        isBold = false;
        margin = -margin;
    }
    // The weight told from outside, by the ink of the lines nearby, stands.
    if (weight != 0) {
        isBold = weight > 0;
        margin = isBold ? std::abs(margin) : -std::abs(margin);
    }
    // A line printed slanted is matched clearly better by the italic, and
    // its weight is told again between the italics.
    QFont slanted = isBold ? bold : regular;
    slanted.setItalic(true);
    const double graySlanted = fitLine(s, words, text, slanted, scale, false, 1.0, sigma).score;
    const bool isItalic = graySlanted > w.gray[isBold ? 1 : 0] + 0.03 && graySlanted >= kSlantFits;
    double gray = w.gray[isBold ? 1 : 0];
    if (isItalic) {
        QFont italicRegular = regular, italicBold = bold;
        italicRegular.setItalic(true);
        italicBold.setItalic(true);
        const double italicGrayRegular = fitLine(s, words, text, italicRegular, scale, false, 1.0, sigma).score;
        const double italicGrayBold = fitLine(s, words, text, italicBold, scale, false, 1.0, sigma).score;
        margin = italicGrayBold - italicGrayRegular - w.bias
               + 0.3 * (fitLine(s, words, text, italicBold, scale).score - fitLine(s, words, text, italicRegular, scale).score);
        isBold = margin > 0.0;
        gray = isBold ? italicGrayBold : italicGrayRegular;
    }
    QFont face = isBold ? bold : regular;
    face.setItalic(isItalic);
    // Thin ends of strokes fade on a scan, so the words measure a little
    // short: the size is tried a little larger and smaller for the best gray.
    double stretch = 1.0;
    const auto tryStretch = [&](double tried) {
        const double g = fitLine(s, words, text, face, scale, false, tried, sigma).score;
        if (g > gray) { gray = g; stretch = tried; }
    };
    for (const double step : { -0.03, -0.02, -0.01, 0.01, 0.02, 0.03 }) tryStretch(1.0 + step);
    const double coarse = stretch;
    for (const double step : { -0.005, 0.005 }) tryStretch(coarse + step);
    ScanFont::Fit fit = fitLine(s, words, text, face, scale, true, stretch, -1.0, nullptr, sigma, true);
    fit.boldMargin = margin;
    fitLine(s, words, text, face, scale, false, stretch, sigma, &fit.inkGray);
    // A line no weight covers was misread, a letter too few or too many: its width tells no size, how high its letters stand does.
    constexpr double kMisread = 0.45;
    if (gray < kMisread && s.baseline > s.top && fit.sizePt > 0.0) {
        const double rise = -QFontMetricsF(face).tightBoundingRect(text.trimmed()).top();
        const double high = rise > 0.0 ? (s.baseline - s.top + 1) * kRef / (rise * scale) : 0.0;
        if (high > 0.0 && std::abs(std::log(high / fit.sizePt)) > 0.11) fit.sizePt = high;
    }
    return fit;
}

double roundedSize(double size)
{
    // Documents are set in whole points, some in half points; a size that
    // close is taken as meant, the whole point first, so lines set alike
    // do not fall either side of a half.
    const double whole = qRound(size);
    if (std::abs(whole - size) <= qMin(size * 0.025, 0.4)) return whole;
    const double half = qRound(size * 2.0) / 2.0;
    return std::abs(half - size) <= size * 0.012 ? half : size;
}

}
