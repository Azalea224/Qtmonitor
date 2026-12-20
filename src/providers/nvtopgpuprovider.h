#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVector>

#include "gpuprovider.h"

class QProcess;

// Parsing and device matching for nvtop's machine-readable output, kept free
// of QProcess so the tests can drive it from fixtures.
namespace nvtop {

struct Device {
    QString name;
    // The card's PCI address ("0000:01:00.0"), which nvtop prints from
    // version 4 on; empty from older ones and for devices that have none.
    QString pci;
    // snapshot.id is left empty: identity is assigned by matchDevices()
    // against the DRM backend's cards.
    GpuSnapshot snapshot;
    QHash<int, GpuProcessUsage> processes;
};

// Parses one document as printed by `nvtop -s` or by each iteration of
// `nvtop -l`, in either of nvtop's two formats:
//
//  - up to nvtop 3, an array of devices. Every value is a string with a unit
//    suffix ("52C", "40W", "3%", "1155MHz", byte counts) or null;
//  - from nvtop 4, an object {"nvtop_snapshot_format_version": 1, "devices":
//    [...]}. Values are plain numbers in SI base units (millikelvin, hertz,
//    milliwatts, bytes, percent), and a value that was not measured has no
//    key at all.
//
// Null and absent both map to the -1 that means "not measured", while a zero
// stays a measured zero. Returns false on anything else, including a format
// version this code does not know.
bool parse(const QByteArray &json, QVector<Device> &out);

// Maps each nvtop device to the id of a DRM card, by index; an empty string
// means nvtop sees a card the DRM backend does not and has no address for.
//
// A device that came with its PCI address (`pciAddresses`, by the same
// index; nvtop 4) takes the card with that address, or keeps the address as
// its id when the DRM backend lists no such card. The others are matched by
// name. nvtop names come from the driver's marketing string ("NVIDIA GeForce
// RTX 3090 Ti") and DRM names from pci.ids ("GA102 [GeForce RTX 3090 Ti]"),
// so they rarely match outright. Vendor decides first — from the device name
// on the nvtop side and from the bound driver on the DRM side — then shared
// name words, then the order the cards were listed in, which is what
// separates two identical cards.
QVector<QString> matchDevices(const QVector<QString> &nvtopNames,
                              const QVector<GpuDeviceInfo> &drmDevices,
                              const QVector<QString> &pciAddresses = {});

// Extracts every complete document from a byte stream produced by
// `nvtop -l`, leaving any trailing partial one in `buffer`.
//
// nvtop 4 writes a JSON text sequence: each record between two record
// separators (0x1E). Up to nvtop 3 the arrays simply follow one another,
// each opening and closing with a bare "[" / "]" line, which nothing nested
// ever produces.
QVector<QByteArray> takeDocuments(QByteArray &buffer);

// Per-process use over the first `deviceCount` devices: a process using
// several cards has its shares added (and saturated) and its memory summed.
QHash<int, GpuProcessUsage> mergeProcesses(const QVector<Device> &devices, int deviceCount);

} // namespace nvtop

// GPU backend driven by nvtop, which covers NVIDIA (through NVML), AMD,
// Intel and several others behind one output format. It is the primary
// source: GpuRegistry lets its readings win field by field and has the DRM
// backend fill whatever nvtop leaves unmeasured.
//
// One long-lived `nvtop -l` process streams a JSON document per second. That
// costs ~1.5% of a core, against ~13% for spawning `nvtop -s` every tick
// (each run spends ~0.13 s of system time sampling the hardware), and it
// keeps the GUI thread off any blocking call after startup.
class NvtopGpuProvider final : public QObject, public IGpuProvider
{
    Q_OBJECT

public:
    explicit NvtopGpuProvider(QObject *parent = nullptr);
    ~NvtopGpuProvider() override;

    // Assigns PCI ids by matching against the DRM backend's cards. Must be
    // called before devices() is meaningful; cards nvtop sees but DRM does
    // not are kept under their own address, or under a synthetic "nvtop:N"
    // id when nvtop printed none.
    void matchTo(const QVector<GpuDeviceInfo> &drmDevices);

    // Ids of the cards this backend currently has fresh readings for. Empty
    // while nvtop is stalled or restarting, so the DRM backend takes the
    // per-process shares back for that time instead of reporting zeros.
    QSet<QString> measuredIds() const;

    bool isAvailable() const override;
    QVector<GpuDeviceInfo> devices() const override;
    QVector<GpuSnapshot> sample() override;
    QHash<int, GpuProcessUsage> sampleProcesses() override;
    void setProcessSamplingEnabled(bool enabled) override;

private:
    void startProcess();
    void readOutput();
    void applyDocument(const QVector<nvtop::Device> &devices);
    bool isFresh() const;

    QProcess *m_process = nullptr;
    QByteArray m_buffer;
    QElapsedTimer m_lastDocument;
    QElapsedTimer m_lastStart;

    QVector<QString> m_names;          // by nvtop index, from the first run
    QVector<QString> m_pciAddresses;   // by nvtop index; empty where unknown
    QVector<quint64> m_memTotals;      // by nvtop index
    QVector<QString> m_ids;            // by nvtop index, after matchTo()
    QVector<GpuDeviceInfo> m_devices;
    QVector<GpuSnapshot> m_snapshots;  // by nvtop index, ids not yet set
    QHash<int, GpuProcessUsage> m_processUsage;

    int m_loopFailures = 0;
    bool m_documentSinceStart = false;
    bool m_snapshotMode = false;
    bool m_processSamplingEnabled = false;
};
