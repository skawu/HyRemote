#include "hywatermarkcompositor_p.h"

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QRectF>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace HyRemote::detail {

namespace {

qreal devicePixelRatioOf(const WatermarkFrameView &frame)
{
    return std::isfinite(frame.devicePixelRatio) && frame.devicePixelRatio > 0.0 ? frame.devicePixelRatio : 1.0;
}

int watermarkPixelSize(const WatermarkPolicy &policy, qreal devicePixelRatio)
{
    // The policy is expressed in points, the frame in device pixels: 96 dpi is the reference, so a 16 pt
    // watermark keeps the same physical size on a 1x and a 2x target instead of shrinking on the high-DPI one.
    const qreal pixels = static_cast<qreal>(policy.fontPointSize) * (96.0 / 72.0) * devicePixelRatio;
    return std::max(1, static_cast<int>(std::lround(pixels)));
}

QFont watermarkFont(const WatermarkPolicy &policy, qreal devicePixelRatio)
{
    QFont font;
    font.setFamilies(watermarkFontFamilyCandidates());
    font.setPixelSize(watermarkPixelSize(policy, devicePixelRatio));
    font.setBold(true);
    return font;
}

QColor watermarkColor(const WatermarkPolicy &policy)
{
    return QColor(static_cast<int>((policy.colorRgb >> 16) & 0xFFU),
                  static_cast<int>((policy.colorRgb >> 8) & 0xFFU),
                  static_cast<int>(policy.colorRgb & 0xFFU));
}

qreal cornerWatermarkMargin(const QSizeF &size)
{
    return std::max<qreal>(8.0, std::min(size.width(), size.height()) * 0.02);
}

bool cornerWatermarkFits(const QFontMetricsF &metrics, const QSizeF &size, const QString &text,
                         WatermarkPosition position)
{
    const qreal advance = metrics.horizontalAdvance(text);
    const qreal margin = cornerWatermarkMargin(size);
    // The placement reserves the margin on BOTH sides, not only enough space for a naked glyph run.
    if (advance + 2.0 * margin > size.width() || metrics.height() + 2.0 * margin > size.height())
        return false;

    const bool right = position == WatermarkPosition::BottomRight || position == WatermarkPosition::TopRight;
    const bool bottom = position == WatermarkPosition::BottomLeft || position == WatermarkPosition::BottomRight;
    const qreal x = right ? size.width() - margin - advance : margin;
    const qreal baseline = bottom ? size.height() - margin - metrics.descent() : margin + metrics.ascent();
    // Font bearings can extend beyond horizontalAdvance(). Check actual painted ink bounds too, or a
    // glyph can still be clipped while nominal advance/height fit.
    const QRectF ink = metrics.boundingRect(text).translated(x, baseline);
    return ink.left() >= 0.0 && ink.top() >= 0.0
           && ink.right() <= size.width() && ink.bottom() <= size.height();
}

void drawCornerWatermark(QPainter &painter, const QSizeF &size, const QString &text, WatermarkPosition position)
{
    const QFontMetricsF metrics = painter.fontMetrics();
    const qreal advance = metrics.horizontalAdvance(text);
    const qreal margin = cornerWatermarkMargin(size);

    qreal x = 0.0;
    qreal baseline = 0.0;
    switch (position) {
    case WatermarkPosition::BottomRight:
        x = size.width() - margin - advance;
        baseline = size.height() - margin - metrics.descent();
        break;
    case WatermarkPosition::BottomLeft:
        x = margin;
        baseline = size.height() - margin - metrics.descent();
        break;
    case WatermarkPosition::TopRight:
        x = size.width() - margin - advance;
        baseline = margin + metrics.ascent();
        break;
    case WatermarkPosition::TopLeft:
        x = margin;
        baseline = margin + metrics.ascent();
        break;
    case WatermarkPosition::Tiled:
        // Rendered by the tiled pass below; a single pass is never asked for this position.
        return;
    }

    painter.drawText(QPointF(std::max<qreal>(0.0, x), baseline), text);
}

void drawTiledWatermark(QPainter &painter, const QSizeF &size, const QString &text)
{
    const QFontMetricsF metrics = painter.fontMetrics();
    const qreal advance = metrics.horizontalAdvance(text);
    if (advance <= 0.0)
        return;

    // A regular grid: the operator asked for a visible repeating watermark, not for a decorative rotation, and a
    // predictable layout is what the pixel tests can pin.
    const qreal stepX = std::max<qreal>(advance * 1.6, 24.0);
    const qreal stepY = std::max<qreal>(metrics.height() * 2.5, 24.0);
    for (qreal y = stepY * 0.5; y < size.height() + stepY * 0.5; y += stepY) {
        for (qreal x = 0.0; x < size.width(); x += stepX)
            painter.drawText(QPointF(x, y), text);
    }
}

}  // namespace

// Both the existing compositor and the protected-frame path share the same
// actual painting and fit checks. The protected path already owns its bytes.
static bool paintWatermark(const WatermarkPolicy &policy, const WatermarkFrameView &frame,
                           uchar *destination, QString &error)
{
    QImage image(destination, frame.width, frame.height, frame.stride,
                 frame.premultiplied ? QImage::Format_RGBA8888_Premultiplied : QImage::Format_RGBA8888);
    if (image.isNull()) {
        error = QStringLiteral("the compositor could not wrap the frame buffer");
        return false;
    }

    QPainter painter(&image);
    if (!painter.isActive()) {
        error = QStringLiteral("the compositor could not start painting");
        return false;
    }
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setFont(watermarkFont(policy, devicePixelRatioOf(frame)));
    painter.setPen(watermarkColor(policy));
    painter.setOpacity(policy.opacity);

    // A clipped watermark is a silently degraded watermark: part of the operator's text would be missing without
    // anyone being told. Refuse instead of eliding, scaling or truncating, and let the caller surface the reason.
    const QSizeF size(image.width(), image.height());
    const QFontMetricsF metrics = painter.fontMetrics();
    if (metrics.horizontalAdvance(policy.text) > size.width()
        || metrics.height() > size.height()
        || (policy.position != WatermarkPosition::Tiled
            && !cornerWatermarkFits(metrics, size, policy.text, policy.position))) {
        painter.end();
        error = QStringLiteral("the watermark text does not fit a %1x%2 frame at %3 points")
                    .arg(image.width())
                    .arg(image.height())
                    .arg(policy.fontPointSize);
        return false;
    }

    if (policy.position == WatermarkPosition::Tiled)
        drawTiledWatermark(painter, size, policy.text);
    else
        drawCornerWatermark(painter, size, policy.text, policy.position);

    painter.end();
    return true;
}

bool composeWatermark(const WatermarkPolicy &policy, const WatermarkFrameView &frame,
                      QByteArray &destination, QString &error)
{
    if (!policy.enabled)
        return false;

    if (!frame.rgba || frame.width <= 0 || frame.height <= 0
        || static_cast<qsizetype>(frame.width) > std::numeric_limits<qsizetype>::max() / 4
        || frame.stride < static_cast<qsizetype>(frame.width) * 4) {
        error = QStringLiteral("the frame view cannot be watermarked (missing or malformed RGBA plane)");
        return false;
    }
    if (frame.stride > static_cast<qsizetype>(1) << 24 || frame.height > (1 << 16)
        || frame.stride > std::numeric_limits<qsizetype>::max() / frame.height) {
        error = QStringLiteral("the frame view is too large to watermark within the protocol baseline");
        return false;
    }

    const qsizetype total = frame.stride * frame.height;
    destination.resize(total);
    if (destination.size() != total) {
        error = QStringLiteral("the compositor could not allocate the watermarked frame");
        return false;
    }
    for (int row = 0; row < frame.height; ++row) {
        std::memcpy(destination.data() + static_cast<qsizetype>(row) * frame.stride,
                    frame.rgba + static_cast<qsizetype>(row) * frame.stride,
                    static_cast<std::size_t>(frame.stride));
    }

    if (!paintWatermark(policy, frame, reinterpret_cast<uchar *>(destination.data()), error)) {
        destination.clear();
        return false;
    }
    return true;
}

bool paintOwnedOpaqueWatermark(const WatermarkPolicy &policy, uchar *pixels, std::size_t bytes,
                               int width, int height, double devicePixelRatio, QString &error)
{
    // Private protected-frame caller owns tight RGBA. No source pixels or row
    // padding are held across this entry point, and no second copy is needed.
    const auto maxBytes = static_cast<qsizetype>(std::numeric_limits<qsizetype>::max());
    if (!policy.enabled || !pixels || width <= 0 || height <= 0
        || static_cast<qsizetype>(width) > maxBytes / 4
        || static_cast<qsizetype>(width) * 4 > maxBytes / height
        || bytes != static_cast<std::size_t>(static_cast<qsizetype>(width) * 4 * height)
        || !std::isfinite(devicePixelRatio) || devicePixelRatio <= 0.0) {
        error = QStringLiteral("the owned protected frame is not tight opaque RGBA");
        return false;
    }
    const WatermarkFrameView view{nullptr, static_cast<qsizetype>(width) * 4,
                                  width, height, false, devicePixelRatio};
    return paintWatermark(policy, view, pixels, error);
}

}  // namespace HyRemote::detail
