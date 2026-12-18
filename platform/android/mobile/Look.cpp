#include "Look.hpp"

#include "app/AppConfig.hpp"

#include <QCoreApplication>
#include <QSettings>
#include <QSize>
#ifdef Q_OS_ANDROID
#  include <QJniObject>
#endif

namespace {

const QString kKey = QStringLiteral("mobile/look");

constexpr int kStackedBelow = 700;
// A phone on its side has no height to give away.
constexpr int kStackedFrom = 500;
// Points the desktop's bars need next to each other and on top of each other.
constexpr int kDesktopSide = 720;

#ifdef Q_OS_ANDROID
// The scale nearest to the density at which the screen is a whole number of points
// each way. Otherwise Android stretches the picture by a pixel, a seam in the text.
double wholePointScale(double density, int width, int height)
{
    if (density <= 0 || width <= 0 || height <= 0) return 1.0;
    const int about = qRound(width / density);
    const auto off = [&](int points) {
        const double scale = double(width) / points;
        return qAbs(height - qRound(height / scale) * scale);
    };
    for (int step = 0; step <= about / 25; ++step)
        for (const int points : { about - step, about + step })
            if (off(points) < 0.4) return double(width) / points;
    return double(width) / about;
}
#endif

}

Look *Look::instance()
{
    static Look look;
    return &look;
}

Look::Look()
    : m_choice(Choice(qBound(0, AppConfig::store().value(kKey, 0).toInt(), 2)))
{
}

void Look::choose(Choice choice)
{
    if (choice == m_choice) return;
    m_choice = choice;
    AppConfig::store().setValue(kKey, int(choice));
    Q_EMIT changed();
}

bool Look::stacked(const QSize &window) const
{
    if (m_choice == Desktop) return false;
    if (window.width() < kStackedBelow) return true;
    return m_choice == Phone && window.height() >= kStackedFrom;
}

double Look::scale() const
{
#ifdef Q_OS_ANDROID
    const QJniObject metrics("android/util/DisplayMetrics");
    QJniObject(QNativeInterface::QAndroidApplication::context())
        .callObjectMethod("getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;",
                          QJniObject::fromString(QStringLiteral("window")).object<jstring>())
        .callObjectMethod("getDefaultDisplay", "()Landroid/view/Display;")
        .callMethod<void>("getRealMetrics", "(Landroid/util/DisplayMetrics;)V", metrics.object());
    const int width  = metrics.getField<jint>("widthPixels");
    const int height = metrics.getField<jint>("heightPixels");
    double density = metrics.getField<jfloat>("density");
    if (m_choice == Desktop) density = qMin(density, double(qMin(width, height)) / kDesktopSide);
    return wholePointScale(density, width, height);
#else
    return qEnvironmentVariable("QT_SCALE_FACTOR", QStringLiteral("1")).toDouble();
#endif
}
