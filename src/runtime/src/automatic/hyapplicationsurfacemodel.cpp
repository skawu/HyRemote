#include "hyapplicationsurfacemodel_p.h"

#include <algorithm>
#include <limits>

namespace HyRemote::Runtime::Automatic {

bool ApplicationSurfaceModel::upsert(SurfaceId id, const QRect &globalGeometry, bool visible)
{
    if (SurfaceRecord *surface = find(id)) {
        const bool layoutChanged = (surface->visible || visible)
            && (surface->globalGeometry != globalGeometry || surface->visible != visible);
        surface->globalGeometry = globalGeometry;
        const bool becameVisible = visible && !surface->visible;
        surface->visible = visible;
        if (becameVisible)
            surface->stackSerial = nextStackSerial();
        return layoutChanged;
    }

    SurfaceRecord surface;
    surface.id = id;
    surface.globalGeometry = globalGeometry;
    surface.visible = visible;
    surface.stackSerial = visible ? nextStackSerial() : 0;
    m_surfaces.push_back(surface);
    return visible && !globalGeometry.isEmpty();
}

void ApplicationSurfaceModel::remove(SurfaceId id)
{
    const auto it = std::remove_if(m_surfaces.begin(), m_surfaces.end(),
                                   [id](const SurfaceRecord &surface) { return surface.id == id; });
    m_surfaces.erase(it, m_surfaces.end());
}

bool ApplicationSurfaceModel::setVisible(SurfaceId id, bool visible)
{
    SurfaceRecord *surface = find(id);
    if (!surface || surface->visible == visible)
        return false;

    surface->visible = visible;
    if (visible)
        surface->stackSerial = nextStackSerial();
    return !surface->globalGeometry.isEmpty();
}

bool ApplicationSurfaceModel::setGeometry(SurfaceId id, const QRect &globalGeometry)
{
    if (SurfaceRecord *surface = find(id)) {
        const bool changed = surface->visible && surface->globalGeometry != globalGeometry;
        surface->globalGeometry = globalGeometry;
        return changed;
    }
    return false;
}

bool ApplicationSurfaceModel::raise(SurfaceId id)
{
    SurfaceRecord *surface = find(id);
    if (!surface || !surface->visible)
        return false;
    const bool changed = !surface->globalGeometry.isEmpty()
        && std::any_of(m_surfaces.cbegin(), m_surfaces.cend(),
            [surface](const SurfaceRecord &other) {
                return other.visible && !other.globalGeometry.isEmpty()
                    && other.stackSerial > surface->stackSerial;
            });
    surface->stackSerial = nextStackSerial();
    return changed;
}

bool ApplicationSurfaceModel::contains(SurfaceId id) const
{
    return find(id) != nullptr;
}

QRect ApplicationSurfaceModel::canvasBounds() const
{
    QRect bounds;
    bool haveVisibleSurface = false;
    for (const SurfaceRecord &surface : m_surfaces) {
        if (!surface.visible || surface.globalGeometry.isEmpty())
            continue;
        if (!haveVisibleSurface) {
            bounds = surface.globalGeometry;
            haveVisibleSurface = true;
        } else {
            bounds = bounds.united(surface.globalGeometry);
        }
    }
    return haveVisibleSurface ? bounds : QRect{};
}

QVector<SurfaceRecord> ApplicationSurfaceModel::visibleBackToFront() const
{
    QVector<SurfaceRecord> visible;
    visible.reserve(m_surfaces.size());
    for (const SurfaceRecord &surface : m_surfaces) {
        if (surface.visible && !surface.globalGeometry.isEmpty())
            visible.push_back(surface);
    }

    std::sort(visible.begin(), visible.end(), [](const SurfaceRecord &left, const SurfaceRecord &right) {
        if (left.stackSerial != right.stackSerial)
            return left.stackSerial < right.stackSerial;
        return left.id < right.id;
    });
    return visible;
}

std::optional<RoutedPoint> ApplicationSurfaceModel::routeCanvasPoint(const QPoint &canvasPosition) const
{
    const QRect bounds = canvasBounds();
    if (bounds.isEmpty() || !QRect(QPoint{0, 0}, bounds.size()).contains(canvasPosition))
        return std::nullopt;

    const QPoint globalPosition = bounds.topLeft() + canvasPosition;
    const QVector<SurfaceRecord> surfaces = visibleBackToFront();
    for (auto it = surfaces.crbegin(); it != surfaces.crend(); ++it) {
        if (!it->globalGeometry.contains(globalPosition))
            continue;
        return RoutedPoint{it->id, globalPosition - it->globalGeometry.topLeft()};
    }
    return std::nullopt;
}

SurfaceRecord *ApplicationSurfaceModel::find(SurfaceId id)
{
    const auto it = std::find_if(m_surfaces.begin(), m_surfaces.end(),
                                 [id](const SurfaceRecord &surface) { return surface.id == id; });
    return it == m_surfaces.end() ? nullptr : &*it;
}

const SurfaceRecord *ApplicationSurfaceModel::find(SurfaceId id) const
{
    const auto it = std::find_if(m_surfaces.cbegin(), m_surfaces.cend(),
                                 [id](const SurfaceRecord &surface) { return surface.id == id; });
    return it == m_surfaces.cend() ? nullptr : &*it;
}

quint64 ApplicationSurfaceModel::nextStackSerial()
{
    if (m_nextStackSerial == std::numeric_limits<quint64>::max()) {
        QVector<SurfaceRecord> ordered = visibleBackToFront();
        quint64 serial = 1;
        for (const SurfaceRecord &entry : ordered) {
            if (SurfaceRecord *surface = find(entry.id))
                surface->stackSerial = serial++;
        }
        m_nextStackSerial = serial;
    }
    return m_nextStackSerial++;
}

}  // namespace HyRemote::Runtime::Automatic
