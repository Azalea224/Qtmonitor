#include "gpuprovider.h"

#include "drmgpuprovider.h"
#include "nvtopgpuprovider.h"

#include <algorithm>
#include <utility>

namespace gpumerge {

GpuSnapshot overlay(const GpuSnapshot &primary, const GpuSnapshot &fallback)
{
    const auto pick = [](double first, double second) {
        return first >= 0.0 ? first : second;
    };

    GpuSnapshot merged = primary;
    merged.busyPercent = pick(primary.busyPercent, fallback.busyPercent);
    merged.videoPercent = pick(primary.videoPercent, fallback.videoPercent);
    merged.temperatureC = pick(primary.temperatureC, fallback.temperatureC);
    merged.powerWatts = pick(primary.powerWatts, fallback.powerWatts);
    merged.clockMhz = pick(primary.clockMhz, fallback.clockMhz);
    merged.fanPercent = pick(primary.fanPercent, fallback.fanPercent);
    // Memory has no "unknown" marker of its own; a zero total is the tell.
    if (primary.memTotalBytes == 0) {
        merged.memTotalBytes = fallback.memTotalBytes;
        merged.memUsedBytes = fallback.memUsedBytes;
    }
    return merged;
}

QVector<GpuDeviceInfo> devices(const QVector<GpuDeviceInfo> &drm,
                               const QVector<GpuDeviceInfo> &nvtop)
{
    QVector<GpuDeviceInfo> merged = drm;
    for (const GpuDeviceInfo &info : nvtop) {
        const auto existing = std::find_if(merged.begin(), merged.end(),
                                           [&info](const GpuDeviceInfo &candidate) {
                                               return candidate.id == info.id;
                                           });
        if (existing == merged.end()) {
            merged.append(info);
            continue;
        }
        GpuDeviceInfo replacement = info;
        if (replacement.memTotalBytes == 0) {
            replacement.memTotalBytes = existing->memTotalBytes;
        }
        *existing = replacement;
    }
    return merged;
}

} // namespace gpumerge

GpuRegistry::GpuRegistry()
    : m_drm(std::make_unique<DrmGpuProvider>())
    , m_nvtop(std::make_unique<NvtopGpuProvider>())
{
    m_nvtop->matchTo(m_drm->devices());
    m_devices = gpumerge::devices(m_drm->devices(), m_nvtop->devices());
}

GpuRegistry::~GpuRegistry() = default;

QVector<GpuSnapshot> GpuRegistry::sample()
{
    // Each card has exactly one source of per-process shares, or a process
    // seen by both backends would count twice. Decided per tick: while nvtop
    // has no fresh reading, its cards go back to the DRM walk.
    m_drm->setProcessExcludedDevices(m_nvtop->measuredIds());

    QHash<QString, GpuSnapshot> drmById;
    const QVector<GpuSnapshot> drmSnapshots = m_drm->sample();
    for (const GpuSnapshot &snapshot : drmSnapshots) {
        drmById.insert(snapshot.id, snapshot);
    }
    QHash<QString, GpuSnapshot> nvtopById;
    const QVector<GpuSnapshot> nvtopSnapshots = m_nvtop->sample();
    for (const GpuSnapshot &snapshot : nvtopSnapshots) {
        nvtopById.insert(snapshot.id, snapshot);
    }

    // In device-list order, one entry per card either backend measured.
    QVector<GpuSnapshot> merged;
    merged.reserve(m_devices.size());
    for (const GpuDeviceInfo &device : std::as_const(m_devices)) {
        const auto drm = drmById.constFind(device.id);
        const auto nvtop = nvtopById.constFind(device.id);
        if (nvtop != nvtopById.cend()) {
            merged.append(drm != drmById.cend() ? gpumerge::overlay(*nvtop, *drm) : *nvtop);
        } else if (drm != drmById.cend()) {
            merged.append(*drm);
        }
    }
    return merged;
}

QHash<int, GpuProcessUsage> GpuRegistry::sampleProcesses()
{
    QHash<int, GpuProcessUsage> merged = m_drm->sampleProcesses();

    const QHash<int, GpuProcessUsage> nvtop = m_nvtop->sampleProcesses();
    for (auto it = nvtop.cbegin(); it != nvtop.cend(); ++it) {
        GpuProcessUsage &slot = merged[it.key()];
        // The backends cover disjoint cards, so a process driving cards on
        // both has its shares added. A negative reading means "that backend
        // could not tell" and contributes nothing, but any measurement at all
        // lifts the entry out of unknown.
        if (it->graphicsPercent >= 0.0) {
            slot.graphicsPercent =
                qMin(100.0, qMax(slot.graphicsPercent, 0.0) + it->graphicsPercent);
        }
        if (it->videoPercent >= 0.0) {
            slot.videoPercent =
                qMin(100.0, qMax(slot.videoPercent, 0.0) + it->videoPercent);
        }
        if (it->memoryBytes >= 0) {
            slot.memoryBytes = qMax<qint64>(slot.memoryBytes, 0) + it->memoryBytes;
        }
    }
    return merged;
}

void GpuRegistry::setProcessSamplingEnabled(bool enabled)
{
    m_drm->setProcessSamplingEnabled(enabled);
    m_nvtop->setProcessSamplingEnabled(enabled);
}
